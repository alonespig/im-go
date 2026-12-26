package service

import (
	"bytes"
	"context"
	"errors"
	"io"
	"strings"
	"testing"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

type fakeAttachmentRepository struct {
	nextID  uint64
	items   map[uint64]model.Attachment
	deleted int
}

func newFakeAttachmentRepository() *fakeAttachmentRepository {
	return &fakeAttachmentRepository{items: make(map[uint64]model.Attachment)}
}
func (r *fakeAttachmentRepository) Create(_ context.Context, attachment *model.Attachment) error {
	r.nextID++
	attachment.ID = r.nextID
	r.items[attachment.ID] = *attachment
	return nil
}
func (r *fakeAttachmentRepository) MarkReady(_ context.Context, id, uploaderID uint64) error {
	item, ok := r.items[id]
	if !ok || item.UploaderID != uploaderID {
		return repository.ErrNotFound
	}
	item.Status = model.AttachmentStatusReady
	r.items[id] = item
	return nil
}
func (r *fakeAttachmentRepository) DeletePending(_ context.Context, id, _ uint64) error {
	r.deleted++
	delete(r.items, id)
	return nil
}
func (r *fakeAttachmentRepository) FindByID(_ context.Context, id uint64) (*model.Attachment, error) {
	item, ok := r.items[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &item, nil
}
func (r *fakeAttachmentRepository) FindBoundByMessageIDs(_ context.Context, messageIDs []uint64) (map[uint64]*model.Attachment, error) {
	result := make(map[uint64]*model.Attachment, len(messageIDs))
	for _, messageID := range messageIDs {
		for _, item := range r.items {
			if item.Status == model.AttachmentStatusBound && item.MessageID != nil && *item.MessageID == messageID {
				copied := item
				result[messageID] = &copied
				break
			}
		}
	}
	return result, nil
}
func (r *fakeAttachmentRepository) LockReady(ctx context.Context, id uint64) (*model.Attachment, error) {
	return r.FindByID(ctx, id)
}
func (r *fakeAttachmentRepository) BindMessage(_ context.Context, id, uploaderID, messageID uint64) error {
	item, ok := r.items[id]
	if !ok || item.UploaderID != uploaderID || item.Status != model.AttachmentStatusReady {
		return repository.ErrNotFound
	}
	item.MessageID = &messageID
	item.Status = model.AttachmentStatusBound
	r.items[id] = item
	return nil
}

type fakeObjectStore struct {
	objects map[string][]byte
	types   map[string]string
	putErr  error
}

func newFakeObjectStore() *fakeObjectStore {
	return &fakeObjectStore{objects: make(map[string][]byte), types: make(map[string]string)}
}
func (s *fakeObjectStore) Put(_ context.Context, key string, reader io.Reader, _ int64, mime string) error {
	if s.putErr != nil {
		return s.putErr
	}
	content, err := io.ReadAll(reader)
	if err != nil {
		return err
	}
	s.objects[key] = content
	s.types[key] = mime
	return nil
}
func (s *fakeObjectStore) Open(_ context.Context, key string) (io.ReadCloser, int64, string, error) {
	content, ok := s.objects[key]
	if !ok {
		return nil, 0, "", errors.New("not found")
	}
	return io.NopCloser(bytes.NewReader(content)), int64(len(content)), s.types[key], nil
}
func (s *fakeObjectStore) Remove(_ context.Context, key string) error {
	delete(s.objects, key)
	return nil
}

func TestFileUploadBindAndAuthorizedDownload(t *testing.T) {
	messageService, messages, conversations, _, sender, peer := newMessageFixture()
	attachments := newFakeAttachmentRepository()
	objects := newFakeObjectStore()
	fileService := NewFileService(attachments, messages, conversations, objects)
	messageService.SetAttachmentRepository(attachments)
	ctx := context.Background()

	attachment, err := fileService.Upload(ctx, sender, "hello.txt", "text/plain", strings.NewReader("hello world"))
	if err != nil {
		t.Fatalf("upload: %v", err)
	}
	if attachment.Status != model.AttachmentStatusReady || attachment.SHA256 == "" || attachment.SizeBytes != 11 {
		t.Fatalf("附件元数据不正确: %+v", attachment)
	}
	if _, err := fileService.Download(ctx, peer, attachment.ID); !errors.Is(err, errcode.ErrFileForbidden) {
		t.Fatalf("未绑定对象只能上传者下载，实际=%v", err)
	}
	sent, err := messageService.Send(ctx, sender, MessageSendInput{
		ClientMsgID: "550e8400-e29b-41d4-a716-446655440100", ConversationID: 1,
		MsgType: model.MessageTypeFile, Content: model.JSON(`{"attachment_id":"1"}`),
	})
	if err != nil || sent.Message == nil {
		t.Fatalf("发送文件消息失败: result=%+v err=%v", sent, err)
	}
	if attachments.items[attachment.ID].Status != model.AttachmentStatusBound {
		t.Fatal("消息事务未绑定附件")
	}
	if sent.Message.Attachment == nil || sent.Message.Attachment.FileName != "hello.txt" ||
		sent.Message.Attachment.Mime != "text/plain" || sent.Message.Attachment.SizeBytes != 11 {
		t.Fatalf("发送结果缺少授权附件元数据: %+v", sent.Message.Attachment)
	}
	history, err := messageService.History(ctx, peer, 1, nil, nil, 10)
	if err != nil || len(history.Items) != 1 || history.Items[0].Attachment == nil {
		t.Fatalf("历史读取缺少授权附件元数据: page=%+v err=%v", history, err)
	}
	if history.Items[0].Attachment.FileName != "hello.txt" || history.Items[0].Attachment.Mime != "text/plain" {
		t.Fatalf("历史附件元数据不正确: %+v", history.Items[0].Attachment)
	}
	download, err := fileService.Download(ctx, peer, attachment.ID)
	if err != nil {
		t.Fatalf("会话成员下载失败: %v", err)
	}
	content, _ := io.ReadAll(download.Reader)
	_ = download.Reader.Close()
	if string(content) != "hello world" {
		t.Fatalf("下载内容不一致: %q", content)
	}
	if _, err := fileService.Download(ctx, 99, attachment.ID); !errors.Is(err, errcode.ErrFileForbidden) {
		t.Fatalf("非成员不得下载已绑定文件，实际=%v", err)
	}
	retry, err := messageService.Send(ctx, sender, MessageSendInput{
		ClientMsgID: "550e8400-e29b-41d4-a716-446655440100", ConversationID: 1,
		MsgType: model.MessageTypeFile, Content: model.JSON(`{"attachment_id":"1"}`),
	})
	if err != nil || !retry.Duplicate {
		t.Fatalf("已绑定附件消息幂等重试失败: result=%+v err=%v", retry, err)
	}
	if retry.Message.Attachment == nil || retry.Message.Attachment.ID != attachment.ID {
		t.Fatalf("幂等重试缺少附件元数据: %+v", retry.Message.Attachment)
	}
}

func TestFileUploadCompensatesObjectStoreFailure(t *testing.T) {
	attachments := newFakeAttachmentRepository()
	objects := newFakeObjectStore()
	objects.putErr = errors.New("minio unavailable")
	fileService := NewFileService(attachments, newFakeMessageRepository(), newFakeConversationRepository(), objects)
	if _, err := fileService.Upload(context.Background(), 10, "a.txt", "text/plain", strings.NewReader("data")); !errors.Is(err, errcode.ErrFileUploadFailed) {
		t.Fatalf("对象存储失败应返回上传失败，实际=%v", err)
	}
	if len(attachments.items) != 0 || attachments.deleted != 1 {
		t.Fatalf("上传失败后应补偿删除 pending 元数据: items=%d deleted=%d", len(attachments.items), attachments.deleted)
	}
}
