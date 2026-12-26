package service

import (
	"context"
	"errors"
	"io"
	"os"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/google/uuid"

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

// UploadAvatar 校验真实图片内容，写入随机对象 Key 并更新用户头像。
func (s *UserService) UploadAvatar(ctx context.Context, userID uint64, declaredMime string, source io.Reader) (*model.User, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if s.objects == nil {
		return nil, errcode.ErrFileUploadFailed.Wrap(errors.New("头像对象存储未配置"))
	}
	temp, err := os.CreateTemp("", "goim-avatar-*")
	if err != nil {
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	tempName := temp.Name()
	defer os.Remove(tempName)
	written, err := io.Copy(temp, io.LimitReader(source, MaxAvatarBytes+1))
	if err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileInvalid.Wrap(err)
	}
	if written == 0 {
		_ = temp.Close()
		return nil, errcode.ErrFileInvalid.Wrap(errors.New("空图片不能作为头像"))
	}
	if written > MaxAvatarBytes {
		_ = temp.Close()
		return nil, errcode.ErrFileTooLarge
	}
	if _, err := temp.Seek(0, io.SeekStart); err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	head := make([]byte, 512)
	n, _ := io.ReadFull(temp, head)
	detected := detectMime(head[:n])
	switch detected {
	case "image/png", "image/jpeg", "image/gif", "image/webp":
	default:
		_ = temp.Close()
		return nil, errcode.ErrFileInvalid.Wrap(errors.New("头像必须是 PNG、JPEG、GIF 或 WebP 图片"))
	}
	if _, err := temp.Seek(0, io.SeekStart); err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	extension := map[string]string{"image/png": "png", "image/jpeg": "jpg", "image/gif": "gif", "image/webp": "webp"}[detected]
	objectKey := "avatars/" + strconv.FormatUint(userID, 10) + "/" + uuid.NewString() + "." + extension
	if err := s.objects.Put(ctx, objectKey, temp, written, detected); err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	_ = temp.Close()
	old, _ := s.users.FindByID(ctx, userID)
	user, err := s.users.UpdateAvatar(ctx, userID, objectKey, s.now().UTC())
	if err != nil {
		_ = s.objects.Remove(context.Background(), objectKey)
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound
		}
		return nil, err
	}
	if old != nil && old.AvatarKey != nil && *old.AvatarKey != "" && *old.AvatarKey != objectKey {
		_ = s.objects.Remove(context.Background(), *old.AvatarKey)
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
