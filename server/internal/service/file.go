package service

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"net/http"
	"os"
	"path/filepath"
	"strings"
	"time"
	"unicode"
	"unicode/utf8"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

const (
	MaxImageBytes = 10 << 20
	MaxFileBytes  = 20 << 20
)

// ObjectStore 抽象附件对象存储；生产实现使用用户自建 MinIO。
type ObjectStore interface {
	Put(ctx context.Context, objectKey string, reader io.Reader, size int64, contentType string) error
	Open(ctx context.Context, objectKey string) (io.ReadCloser, int64, string, error)
	Remove(ctx context.Context, objectKey string) error
}

// Download 返回已通过鉴权的对象流与服务端元数据。
type Download struct {
	Attachment *model.Attachment
	Reader     io.ReadCloser
	Size       int64
	Mime       string
}

// FileService 实现附件上传校验、元数据就绪与鉴权下载。
type FileService struct {
	attachments   repository.AttachmentRepository
	messages      repository.MessageRepository
	conversations repository.ConversationRepository
	objects       ObjectStore
	now           func() time.Time
}

// NewFileService 装配附件服务。
func NewFileService(attachments repository.AttachmentRepository, messages repository.MessageRepository, conversations repository.ConversationRepository, objects ObjectStore) *FileService {
	return &FileService{attachments: attachments, messages: messages, conversations: conversations, objects: objects, now: time.Now}
}

// Upload 将内容写入随机对象 Key，先创建 pending 元数据，再上传对象并标记 ready；任一失败执行补偿，不留下可引用附件。
func (s *FileService) Upload(ctx context.Context, uploaderID uint64, fileName, declaredMime string, source io.Reader) (*model.Attachment, error) {
	if uploaderID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	fileName = sanitizeFileName(fileName)
	if fileName == "" {
		return nil, errcode.ErrFileInvalid.Wrap(errors.New("文件名无效"))
	}
	declaredMime = strings.ToLower(strings.TrimSpace(strings.Split(declaredMime, ";")[0]))
	upperLimit := int64(MaxFileBytes)
	if strings.HasPrefix(declaredMime, "image/") {
		upperLimit = MaxImageBytes
	}
	temp, err := os.CreateTemp("", "goim-upload-*")
	if err != nil {
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	tempName := temp.Name()
	defer os.Remove(tempName)
	hash := sha256.New()
	written, err := io.Copy(io.MultiWriter(temp, hash), io.LimitReader(source, upperLimit+1))
	if err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileInvalid.Wrap(err)
	}
	if written > upperLimit {
		_ = temp.Close()
		return nil, errcode.ErrFileTooLarge
	}
	if written == 0 {
		_ = temp.Close()
		return nil, errcode.ErrFileInvalid.Wrap(errors.New("空文件不能上传"))
	}
	if _, err := temp.Seek(0, io.SeekStart); err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	head := make([]byte, 512)
	n, _ := io.ReadFull(temp, head)
	detected := detectMime(head[:n])
	if _, err := temp.Seek(0, io.SeekStart); err != nil {
		_ = temp.Close()
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	if err := validateMime(declaredMime, detected, written); err != nil {
		_ = temp.Close()
		return nil, err
	}
	now := s.now().UTC()
	attachment := &model.Attachment{
		UploaderID: uploaderID, ObjectKey: uuid.NewString(), FileName: fileName,
		Mime: detected, SizeBytes: written, SHA256: hex.EncodeToString(hash.Sum(nil)),
		Status: model.AttachmentStatusPending, CreatedAt: now,
	}
	if err := s.attachments.Create(ctx, attachment); err != nil {
		_ = temp.Close()
		return nil, err
	}
	putErr := s.objects.Put(ctx, attachment.ObjectKey, temp, written, detected)
	_ = temp.Close()
	if putErr != nil {
		_ = s.attachments.DeletePending(context.Background(), attachment.ID, uploaderID)
		return nil, errcode.ErrFileUploadFailed.Wrap(putErr)
	}
	if err := s.attachments.MarkReady(ctx, attachment.ID, uploaderID); err != nil {
		_ = s.objects.Remove(context.Background(), attachment.ObjectKey)
		_ = s.attachments.DeletePending(context.Background(), attachment.ID, uploaderID)
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	attachment.Status = model.AttachmentStatusReady
	return attachment, nil
}

// Download 校验上传者或已绑定消息的当前会话可见成员身份后打开对象流。
func (s *FileService) Download(ctx context.Context, userID, attachmentID uint64) (*Download, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	attachment, err := s.attachments.FindByID(ctx, attachmentID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrFileNotFound.Wrap(err)
		}
		return nil, err
	}
	switch attachment.Status {
	case model.AttachmentStatusReady:
		if attachment.UploaderID != userID {
			return nil, errcode.ErrFileForbidden
		}
	case model.AttachmentStatusBound:
		if attachment.MessageID == nil {
			return nil, errcode.ErrFileNotReady
		}
		message, err := s.messages.FindByID(ctx, *attachment.MessageID)
		if err != nil {
			return nil, errcode.ErrFileForbidden.Wrap(err)
		}
		member, err := s.conversations.FindMember(ctx, message.ConversationID, userID)
		if err != nil || !member.IsCurrent() || message.Seq <= member.JoinedSeq {
			return nil, errcode.ErrFileForbidden
		}
	default:
		return nil, errcode.ErrFileNotReady
	}
	reader, size, mime, err := s.objects.Open(ctx, attachment.ObjectKey)
	if err != nil {
		return nil, errcode.ErrFileUploadFailed.Wrap(err)
	}
	return &Download{Attachment: attachment, Reader: reader, Size: size, Mime: mime}, nil
}

func sanitizeFileName(raw string) string {
	raw = strings.TrimSpace(strings.ReplaceAll(raw, "\\", "/"))
	name := filepath.Base(raw)
	if name == "." || name == "/" || name == "" || utf8.RuneCountInString(name) > 255 {
		return ""
	}
	for _, r := range name {
		if unicode.IsControl(r) {
			return ""
		}
	}
	return name
}

func detectMime(head []byte) string {
	detected := strings.ToLower(strings.TrimSpace(strings.Split(http.DetectContentType(head), ";")[0]))
	return detected
}

func validateMime(declared, detected string, size int64) error {
	if detected == "image/png" || detected == "image/jpeg" || detected == "image/gif" || detected == "image/webp" {
		if size > MaxImageBytes {
			return errcode.ErrFileTooLarge
		}
		if declared != "" && declared != "application/octet-stream" && !strings.HasPrefix(declared, "image/") {
			return errcode.ErrFileInvalid
		}
		return nil
	}
	if strings.HasPrefix(declared, "image/") {
		return errcode.ErrFileInvalid.Wrap(errors.New("图片声明与实际内容不一致"))
	}
	switch detected {
	case "application/x-dosexec", "application/x-msdownload", "application/x-executable", "application/x-sh":
		return errcode.ErrFileInvalid.Wrap(errors.New("不允许上传可执行文件"))
	default:
		return nil
	}
}
