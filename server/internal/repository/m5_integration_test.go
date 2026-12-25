package repository_test

import (
	"context"
	"fmt"
	"testing"
	"time"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
)

func TestConversationSummaryUnreadAndMonotonicAckCursors(t *testing.T) {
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
	for _, user := range []*model.User{&alice, &bob} {
		if err := users.Create(ctx, user); err != nil {
			t.Fatalf("create user: %v", err)
		}
	}
	t.Cleanup(func() { cleanupM2Users(t, db, alice.ID, bob.ID) })
	friendService := service.NewFriendService(friends, users, tx)
	request, err := friendService.SendRequest(ctx, alice.ID, bob.ID, "")
	if err != nil {
		t.Fatalf("send friend request: %v", err)
	}
	if _, err := friendService.Respond(ctx, bob.ID, request.ID, "accept"); err != nil {
		t.Fatalf("accept friend request: %v", err)
	}
	conversation, err := service.NewConversationService(conversations, friends, users, tx).CreateDirect(ctx, alice.ID, bob.ID)
	if err != nil {
		t.Fatalf("create conversation: %v", err)
	}
	messageService := service.NewMessageService(messages, conversations, friends, tx)
	for i := 0; i < 3; i++ {
		if _, err := messageService.Send(ctx, alice.ID, service.MessageSendInput{
			ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
			MsgType: model.MessageTypeText, Content: model.JSON(fmt.Sprintf(`{"text":"unread %d"}`, i)),
		}); err != nil {
			t.Fatalf("send message: %v", err)
		}
	}

	summaries, err := conversations.ListAccessible(ctx, bob.ID)
	if err != nil {
		t.Fatalf("list bob summaries: %v", err)
	}
	if len(summaries) != 1 {
		t.Fatalf("bob 应有一个可访问会话，实际=%d", len(summaries))
	}
	summary := summaries[0]
	if summary.UnreadCount != 3 || summary.LastMessage == nil || summary.LastMessage.Seq != 3 ||
		summary.Conversation.NextSeq != 4 || summary.Peer == nil || summary.Peer.ID != alice.ID {
		t.Fatalf("bob 会话摘要不正确: %+v", summary)
	}

	if result, err := messageService.Ack(ctx, bob.ID, conversation.Conversation.ID, 2, false); err != nil {
		t.Fatalf("delivered ack: %v", err)
	} else if result.DeliveredSeq != 2 || result.ReadSeq != 0 {
		t.Fatalf("delivered ack 游标不正确: %+v", result)
	}
	member, err := conversations.FindMember(ctx, conversation.Conversation.ID, bob.ID)
	if err != nil || member.LastDeliveredSeq != 2 || member.LastReadSeq != 0 {
		t.Fatalf("送达游标未持久化: %+v err=%v", member, err)
	}
	summaries, _ = conversations.ListAccessible(ctx, bob.ID)
	if summaries[0].UnreadCount != 3 {
		t.Fatalf("仅送达不应清除未读，实际未读=%d", summaries[0].UnreadCount)
	}
	if result, err := messageService.Ack(ctx, bob.ID, conversation.Conversation.ID, 1, true); err != nil {
		t.Fatalf("read ack: %v", err)
	} else if result.ReadSeq != 1 || result.DeliveredSeq != 2 {
		t.Fatalf("已读游标不正确: %+v", result)
	}
	summaries, _ = conversations.ListAccessible(ctx, bob.ID)
	if summaries[0].UnreadCount != 2 {
		t.Fatalf("已读到 seq1 后未读应为 2，实际=%d", summaries[0].UnreadCount)
	}
	if _, err := messageService.Ack(ctx, bob.ID, conversation.Conversation.ID, 3, true); err != nil {
		t.Fatalf("read all ack: %v", err)
	}
	if result, err := messageService.Ack(ctx, bob.ID, conversation.Conversation.ID, 1, false); err != nil {
		t.Fatalf("stale ack: %v", err)
	} else if result.DeliveredSeq != 3 || result.ReadSeq != 3 {
		t.Fatalf("乱序 ACK 降低了游标: %+v", result)
	}
	summaries, _ = conversations.ListAccessible(ctx, bob.ID)
	if summaries[0].UnreadCount != 0 {
		t.Fatalf("已读到最新 seq 后未读应为 0，实际=%d", summaries[0].UnreadCount)
	}
	aliceSummaries, err := conversations.ListAccessible(ctx, alice.ID)
	if err != nil || len(aliceSummaries) != 1 || aliceSummaries[0].UnreadCount != 0 {
		t.Fatalf("发件人自己的消息不应计为未读: %+v err=%v", aliceSummaries, err)
	}
}
