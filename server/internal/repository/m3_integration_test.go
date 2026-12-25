package repository_test

import (
	"context"
	"errors"
	"fmt"
	"sync"
	"testing"
	"time"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/errcode"
)

func TestMessageSendConcurrentSequenceIdempotencyAndOutbox(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	ctx := context.Background()
	prefix := testPrefix()
	now := time.Now().UTC()
	users := repository.NewUserRepository(db)
	friends := repository.NewFriendRepository(db)
	conversations := repository.NewConversationRepository(db)
	messages := repository.NewMessageRepository(db)
	tx := repository.NewTransactor(db)

	alice := testUser(prefix, "a", "Alice", model.UserStatusActive, now)
	bob := testUser(prefix, "b", "Bob", model.UserStatusActive, now)
	charlie := testUser(prefix, "c", "Charlie", model.UserStatusActive, now)
	for _, user := range []*model.User{&alice, &bob, &charlie} {
		if err := users.Create(ctx, user); err != nil {
			t.Fatalf("create test user: %v", err)
		}
	}
	t.Cleanup(func() { cleanupM2Users(t, db, alice.ID, bob.ID, charlie.ID) })

	friendService := service.NewFriendService(friends, users, tx)
	request, err := friendService.SendRequest(ctx, alice.ID, bob.ID, "")
	if err != nil {
		t.Fatalf("send friend request: %v", err)
	}
	if _, err := friendService.Respond(ctx, bob.ID, request.ID, "accept"); err != nil {
		t.Fatalf("accept friend request: %v", err)
	}
	conversationService := service.NewConversationService(conversations, friends, users, tx)
	conversation, err := conversationService.CreateDirect(ctx, alice.ID, bob.ID)
	if err != nil {
		t.Fatalf("create direct conversation: %v", err)
	}
	messageService := service.NewMessageService(messages, conversations, friends, tx)

	const total = 20
	results := make(chan *service.MessageSendResult, total)
	errs := make(chan error, total)
	var wg sync.WaitGroup
	for i := 0; i < total; i++ {
		wg.Add(1)
		go func(index int) {
			defer wg.Done()
			result, sendErr := messageService.Send(ctx, alice.ID, service.MessageSendInput{
				ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
				MsgType: model.MessageTypeText, Content: model.JSON(fmt.Sprintf(`{"text":"并发消息 %d"}`, index)),
			})
			if sendErr != nil {
				errs <- sendErr
				return
			}
			results <- result
		}(i)
	}
	wg.Wait()
	close(results)
	close(errs)
	for err := range errs {
		t.Fatalf("并发发送失败: %v", err)
	}
	seenSeq := make(map[int64]bool)
	var first *model.Message
	for result := range results {
		if result.Duplicate {
			t.Fatalf("唯一 UUID 不应被识别为重复: %+v", result.Message)
		}
		if seenSeq[result.Message.Seq] {
			t.Fatalf("并发分配了重复 seq=%d", result.Message.Seq)
		}
		seenSeq[result.Message.Seq] = true
		if first == nil {
			first = result.Message
		}
	}
	for seq := int64(1); seq <= total; seq++ {
		if !seenSeq[seq] {
			t.Fatalf("并发消息 seq 不连续，缺少 %d", seq)
		}
	}
	var storedMessages, storedOutbox int64
	if err := db.Table("messages").Where("conversation_id = ?", conversation.Conversation.ID).Count(&storedMessages).Error; err != nil {
		t.Fatalf("count messages: %v", err)
	}
	if err := db.Table("message_outbox").Where("conversation_id = ?", conversation.Conversation.ID).Count(&storedOutbox).Error; err != nil {
		t.Fatalf("count outbox: %v", err)
	}
	if storedMessages != total || storedOutbox != total {
		t.Fatalf("消息与 Outbox 必须一一对应: messages=%d outbox=%d", storedMessages, storedOutbox)
	}

	// 已提交消息可用同 UUID、同正文重试；不同正文必须冲突。
	retry, err := messageService.Send(ctx, first.SenderID, service.MessageSendInput{
		ClientMsgID: first.ClientMsgID, ConversationID: first.ConversationID,
		MsgType: first.MsgType, Content: first.Content,
	})
	if err != nil || !retry.Duplicate || retry.Message.ID != first.ID {
		t.Fatalf("幂等重试未返回原消息: result=%+v err=%v", retry, err)
	}
	_, err = messageService.Send(ctx, first.SenderID, service.MessageSendInput{
		ClientMsgID: first.ClientMsgID, ConversationID: first.ConversationID,
		MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"冲突正文"}`),
	})
	if !errors.Is(err, errcode.ErrMessageIDConflict) {
		t.Fatalf("同 UUID 不同正文应冲突，实际: %v", err)
	}
	if _, err := messageService.Send(ctx, charlie.ID, service.MessageSendInput{
		ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
		MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"越权"}`),
	}); !errors.Is(err, errcode.ErrNotConversationMember) {
		t.Fatalf("非成员发送必须被拒绝，实际: %v", err)
	}

	page, err := messageService.History(ctx, bob.ID, conversation.Conversation.ID, nil, nil, 7)
	if err != nil {
		t.Fatalf("查询历史失败: %v", err)
	}
	if len(page.Items) != 7 || !page.HasMore || page.Items[0].Seq != total-6 || page.Items[6].Seq != total {
		t.Fatalf("历史第一页不符合最近 7 条升序语义: %+v", page)
	}
}
