package service

import (
	"bytes"
	"context"
	"errors"
	"image"
	_ "image/gif"
	_ "image/jpeg"
	_ "image/png"
	"io"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/google/uuid"
	_ "golang.org/x/image/webp"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

const (
	// MaxPageSize is the largest page_size accepted by list endpoints.
	MaxPageSize = 100
	// MaxPageNumber bounds page to avoid integer overflow in the offset.
	MaxPageNumber = 1_000_000
	// MaxSearchKeywordLen limits user search keywords (in runes).
	MaxSearchKeywordLen = 64
	// MaxAvatarBytes 限制用户头像原始图片大小。
	MaxAvatarBytes = 5 << 20
)

// UserService implements user profile lookup and search.
type UserService struct {
	users   repository.UserRepository
	objects ObjectStore
	now     func() time.Time
}

// NewUserService wires the user service.
func NewUserService(users repository.UserRepository) *UserService {
	return &UserService{users: users, now: time.Now}
}

// SetObjectStore 注入头像对象存储；未注入时头像接口明确返回上传不可用。
func (s *UserService) SetObjectStore(objects ObjectStore) {
	s.objects = objects
}

// AvatarDownload 是鉴权后的头像流。
type AvatarDownload struct {
	Reader io.ReadCloser
	Size   int64
	Mime   string
}

// 限制并行解码数量，避免多张高分辨率图片同时占用过多内存。
var avatarDecoders = make(chan struct{}, 2)

func validateAvatar(ctx context.Context, data []byte) (string, error) {
	if len(data) > MaxAvatarBytes {
		return "", errcode.ErrFileTooLarge
	}
	select {
	case avatarDecoders <- struct{}{}:
		defer func() { <-avatarDecoders }()
	case <-ctx.Done():
		return "", ctx.Err()
	}
	cfg, format, err := image.DecodeConfig(bytes.NewReader(data))
	if err != nil || cfg.Width < 1 || cfg.Height < 1 || cfg.Width > 12000 || cfg.Height > 12000 || cfg.Width*cfg.Height > 40000000 {
		return "", errcode.ErrFileInvalid
	}
	switch format {
	case "jpeg", "png", "gif", "webp":
	default:
		return "", errcode.ErrFileInvalid
	}
	if _, _, err := image.Decode(bytes.NewReader(data)); err != nil {
		return "", errcode.ErrFileInvalid.Wrap(err)
	}
	return format, nil
}

func storeAvatar(ctx context.Context, objects ObjectStore, folder string, data []byte) (string, error) {
	format, err := validateAvatar(ctx, data)
	if err != nil {
		return "", err
	}
	if objects == nil {
		return "", errcode.ErrFileUploadFailed.Wrap(errors.New("头像对象存储未配置"))
	}
	ext := format
	if ext == "jpeg" {
		ext = "jpg"
	}
	key := "avatars/" + folder + "/" + uuid.NewString() + "." + ext
	if err := objects.Put(ctx, key, bytes.NewReader(data), int64(len(data)), "image/"+format); err != nil {
		return "", errcode.ErrFileUploadFailed.Wrap(err)
	}
	return key, nil
}

func removeAvatar(objects ObjectStore, key string) {
	ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
	defer cancel()
	_ = objects.Remove(ctx, key)
}

// UploadAvatar 校验真实图片内容，写入随机对象 Key 并更新用户头像。
func (s *UserService) UploadAvatar(ctx context.Context, userID uint64, declaredMime string, source io.Reader) (*model.User, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	data, err := io.ReadAll(io.LimitReader(source, MaxAvatarBytes+1))
	if err != nil {
		return nil, errcode.ErrFileInvalid.Wrap(err)
	}
	objectKey, err := storeAvatar(ctx, s.objects, strconv.FormatUint(userID, 10), data)
	if err != nil {
		return nil, err
	}
	old, _ := s.users.FindByID(ctx, userID)
	user, err := s.users.UpdateAvatar(ctx, userID, objectKey, s.now().UTC())
	if err != nil {
		removeAvatar(s.objects, objectKey)
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound
		}
		return nil, err
	}
	if old != nil && old.AvatarKey != nil && *old.AvatarKey != "" && *old.AvatarKey != objectKey {
		removeAvatar(s.objects, *old.AvatarKey)
	}
	return user, nil
}

// Avatar 读取指定用户的头像对象；调用方必须已通过登录鉴权。
func (s *UserService) Avatar(ctx context.Context, userID uint64) (*AvatarDownload, error) {
	if s.objects == nil {
		return nil, errcode.ErrFileUploadFailed.Wrap(errors.New("头像对象存储未配置"))
	}
	user, err := s.users.FindByID(ctx, userID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound
		}
		return nil, err
	}
	if user.AvatarKey == nil || strings.TrimSpace(*user.AvatarKey) == "" {
		return nil, errcode.ErrFileNotFound
	}
	reader, size, mime, err := s.objects.Open(ctx, *user.AvatarKey)
	if err != nil {
		return nil, errcode.ErrFileNotFound.Wrap(err)
	}
	return &AvatarDownload{Reader: reader, Size: size, Mime: mime}, nil
}

// Me returns the authenticated user's profile.
func (s *UserService) Me(ctx context.Context, userID uint64) (*model.User, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	user, err := s.users.FindByID(ctx, userID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound
		}
		return nil, err
	}
	return user, nil
}

// Search finds active users whose username or nickname contains keyword.
// Only public profile fields are ever returned by callers via the mapper.
func (s *UserService) Search(ctx context.Context, keyword string, page, pageSize int) ([]model.User, int64, error) {
	keyword = strings.TrimSpace(keyword)
	if keyword == "" || utf8.RuneCountInString(keyword) > MaxSearchKeywordLen {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("q must be 1-64 characters"))
	}
	if page < 1 || page > MaxPageNumber {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("page is out of range"))
	}
	if pageSize < 1 || pageSize > MaxPageSize {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("page_size is out of range"))
	}
	offset := (page - 1) * pageSize
	return s.users.Search(ctx, keyword, offset, pageSize)
}
