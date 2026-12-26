package repository_test

import (
	"bytes"
	"context"
	"errors"
	"io"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/errcode"
)

type testObjectStore struct{ objects map[string][]byte }

func (s *testObjectStore) Put(_ context.Context, key string, reader io.Reader, _ int64, _ string) error {
	content, err := io.ReadAll(reader)
	if err == nil {
		s.objects[key] = content
	}
	return err
}
func (s *testObjectStore) Open(_ context.Context, key string) (io.ReadCloser, int64, string, error) {
	content, ok := s.objects[key]
	if !ok {
		return nil, 0, "", errors.New("not found")
	}
	return io.NopCloser(bytes.NewReader(content)), int64(len(content)), "text/plain", nil
}
func (s *testObjectStore) Remove(_ context.Context, key string) error {
	delete(s.objects, key)
	return nil
}

func TestAttachmentMetadataTransactionAndDownloadBoundMessage(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	ctx := context.Background()
	prefix := testPrefix()
	now := time.Now().UTC()
	users := repository.NewUserRepository(db)
	friends := repository.NewFriendRepository(db)
	conversations := repository.NewConversationRepository(db)
	messages := repository.NewMessageRepository(db)
	attachments := repository.NewAttachmentRepository(db)
	tx := repository.NewTransactor(db)
	alice := testUser(prefix, "a", "Alice", model.UserStatusActive, now)
	bob := testUser(prefix, "b", "Bob", model.UserStatusActive, now)
	for _, user := range []*model.User{&alice, &bob} {
		if err := users.Create(ctx, user); err != nil {
			t.Fatalf("create user: %v", err)
		}
	}
	t.Cleanup(func() { cleanupM2Users(t, db, alice.ID, bob.ID) })
	request, err := service.NewFriendService(friends, users, tx).SendRequest(ctx, alice.ID, bob.ID, "")
	if err != nil {
		t.Fatalf("friend request: %v", err)
	}
	if _, err := service.NewFriendService(friends, users, tx).Respond(ctx, bob.ID, request.ID, "accept"); err != nil {
		t.Fatalf("accept friend: %v", err)
	}
	conversationService := service.NewConversationService(conversations, friends, users, tx)
	conversationService.SetAttachmentRepository(attachments)
	conversation, err := conversationService.CreateDirect(ctx, alice.ID, bob.ID)
	if err != nil {
		t.Fatalf("create conversation: %v", err)
	}
	messageService := service.NewMessageService(messages, conversations, friends, tx)
	messageService.SetAttachmentRepository(attachments)
	objects := &testObjectStore{objects: make(map[string][]byte)}
	fileService := service.NewFileService(attachments, messages, conversations, objects)
	attachment, err := fileService.Upload(ctx, alice.ID, "../报告.txt", "text/plain", strings.NewReader("attachment-content"))
	if err != nil {
		t.Fatalf("upload: %v", err)
	}
	if attachment.FileName != "报告.txt" || attachment.Status != model.AttachmentStatusReady {
		t.Fatalf("upload metadata invalid: %+v", attachment)
	}
	// 他人不能把上传者附件绑定到自己的消息，失败事务不得改变 ready 状态。
	if _, err := messageService.Send(ctx, bob.ID, service.MessageSendInput{
		ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
		MsgType: model.MessageTypeFile, Content: model.JSON(`{"attachment_id":"` + strconv.FormatUint(attachment.ID, 10) + `"}`),
	}); !errors.Is(err, errcode.ErrFileForbidden) {
		t.Fatalf("他人附件必须拒绝，实际=%v", err)
	}
	stored, _ := attachments.FindByID(ctx, attachment.ID)
	if stored.Status != model.AttachmentStatusReady {
		t.Fatalf("失败发送不得绑定附件: %+v", stored)
	}
	sent, err := messageService.Send(ctx, alice.ID, service.MessageSendInput{
		ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
		MsgType: model.MessageTypeFile, Content: model.JSON(`{"attachment_id":"` + strconv.FormatUint(attachment.ID, 10) + `"}`),
	})
	if err != nil || sent.Message == nil {
		t.Fatalf("send file message: result=%+v err=%v", sent, err)
	}
	stored, _ = attachments.FindByID(ctx, attachment.ID)
	if stored.Status != model.AttachmentStatusBound || stored.MessageID == nil || *stored.MessageID != sent.Message.ID {
		t.Fatalf("attachment not bound in message transaction: %+v", stored)
	}
	history, err := messageService.History(ctx, bob.ID, conversation.Conversation.ID, nil, nil, 10)
	if err != nil || len(history.Items) != 1 || history.Items[0].Attachment == nil {
		t.Fatalf("history must include bound attachment metadata: page=%+v err=%v", history, err)
	}
	if history.Items[0].Attachment.FileName != "报告.txt" || history.Items[0].Attachment.Mime != "text/plain" {
		t.Fatalf("history attachment metadata mismatch: %+v", history.Items[0].Attachment)
	}
	summaries, err := conversationService.List(ctx, bob.ID)
	if err != nil || len(summaries) != 1 || summaries[0].LastMessage == nil ||
		summaries[0].LastMessage.Attachment == nil {
		t.Fatalf("conversation summary must include attachment metadata: %+v err=%v", summaries, err)
	}
	download, err := fileService.Download(ctx, bob.ID, attachment.ID)
	if err != nil {
		t.Fatalf("peer download: %v", err)
	}
	content, _ := io.ReadAll(download.Reader)
	_ = download.Reader.Close()
	if string(content) != "attachment-content" {
		t.Fatalf("download content mismatch: %q", content)
	}
	third := testUser(prefix, "c", "Outsider", model.UserStatusActive, now)
	if err := users.Create(ctx, &third); err != nil {
		t.Fatalf("create outsider: %v", err)
	}
	t.Cleanup(func() { cleanupM2Users(t, db, third.ID) })
	if _, err := fileService.Download(ctx, third.ID, attachment.ID); !errors.Is(err, errcode.ErrFileForbidden) {
		t.Fatalf("outsider download must be forbidden, got %v", err)
	}
	if _, err := messageService.Send(ctx, alice.ID, service.MessageSendInput{
		ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
		MsgType: model.MessageTypeFile, Content: model.JSON(`{"attachment_id":"` + strconv.FormatUint(attachment.ID, 10) + `"}`),
	}); !errors.Is(err, errcode.ErrFileNotReady) {
		t.Fatalf("已绑定附件不得重复绑定，实际=%v", err)
	}
}
