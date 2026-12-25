package service

import (
	"context"
	"errors"
	"sort"
	"testing"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

type fakeMessageRepository struct {
	messages  map[uint64]model.Message
	outboxes  []model.MessageOutbox
	nextMsgID uint64
}

func newFakeMessageRepository() *fakeMessageRepository {
	return &fakeMessageRepository{messages: make(map[uint64]model.Message)}
}

func (r *fakeMessageRepository) FindBySenderClientID(_ context.Context, senderID uint64, clientMsgID string) (*model.Message, error) {
	for _, message := range r.messages {
		if message.SenderID == senderID && message.ClientMsgID == clientMsgID {
			copied := message
			return &copied, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (r *fakeMessageRepository) FindByID(_ context.Context, id uint64) (*model.Message, error) {
	message, ok := r.messages[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &message, nil
}

func (r *fakeMessageRepository) Create(_ context.Context, message *model.Message) error {
	for _, existing := range r.messages {
		if existing.SenderID == message.SenderID && existing.ClientMsgID == message.ClientMsgID {
			return repository.ErrDuplicate
		}
		if existing.ConversationID == message.ConversationID && existing.Seq == message.Seq {
			return repository.ErrDuplicate
		}
	}
	r.nextMsgID++
	message.ID = r.nextMsgID
	r.messages[message.ID] = *message
	return nil
}

func (r *fakeMessageRepository) CreateOutbox(_ context.Context, outbox *model.MessageOutbox) error {
	r.outboxes = append(r.outboxes, *outbox)
	return nil
}

func (r *fakeMessageRepository) ListMessages(_ context.Context, conversationID uint64, joinedSeq int64, afterSeq, beforeSeq *int64, limit int) ([]model.Message, error) {
	rows := make([]model.Message, 0)
	for _, message := range r.messages {
		if message.ConversationID != conversationID || message.Seq <= joinedSeq {
			continue
		}
		if afterSeq != nil && message.Seq <= *afterSeq {
			continue
		}
		if beforeSeq != nil && message.Seq >= *beforeSeq {
			continue
		}
		rows = append(rows, message)
	}
	sort.Slice(rows, func(i, j int) bool {
		if afterSeq != nil {
			return rows[i].Seq < rows[j].Seq
		}
		return rows[i].Seq > rows[j].Seq
	})
	if len(rows) > limit {
		rows = rows[:limit]
	}
	return rows, nil
}

func newMessageFixture() (*MessageService, *fakeMessageRepository, *fakeConversationRepository, *fakeFriendRepository, uint64, uint64) {
	conversations := newFakeConversationRepository()
	conversations.conversations[1] = model.Conversation{ID: 1, Type: model.ConversationTypeDirect, NextSeq: 1}
	conversations.pairs[[2]uint64{10, 20}] = 1
	for _, userID := range []uint64{10, 20} {
		conversations.members[[2]uint64{1, userID}] = model.ConversationMember{
			ConversationID: 1, UserID: userID, Role: model.MemberRoleMember,
		}
	}
	friends := newFakeFriendRepository()
	friends.friends[[2]uint64{10, 20}] = model.Friendship{UserLowID: 10, UserHighID: 20}
	messages := newFakeMessageRepository()
	service := NewMessageService(messages, conversations, friends, directTransactor{})
	return service, messages, conversations, friends, 10, 20
}

func TestSendMessageCommitsSequenceIdempotencyAndOutbox(t *testing.T) {
	svc, messages, conversations, _, sender, _ := newMessageFixture()
	input := MessageSendInput{
		ClientMsgID:    "550e8400-e29b-41d4-a716-446655440000",
		ConversationID: 1, MsgType: model.MessageTypeText,
		Content: model.JSON(`{"text":"你好"}`),
	}

	first, err := svc.Send(context.Background(), sender, input)
	if err != nil {
		t.Fatalf("首次发送失败: %v", err)
	}
	if first.Duplicate || first.Message.ID == 0 || first.Message.Seq != 1 {
		t.Fatalf("首次发送结果不正确: %+v", first)
	}
	if len(first.RecipientIDs) != 2 || len(messages.outboxes) != 1 {
		t.Fatalf("接收成员或 Outbox 数量不正确: recipients=%v outboxes=%d", first.RecipientIDs, len(messages.outboxes))
	}
	if conversations.conversations[1].NextSeq != 2 || len(messages.messages) != 1 {
		t.Fatalf("会话 seq 或消息计数未原子推进: %+v count=%d", conversations.conversations[1], len(messages.messages))
	}
	second, err := svc.Send(context.Background(), sender, input)
	if err != nil {
		t.Fatalf("幂等重试失败: %v", err)
	}
	if !second.Duplicate || second.Message.ID != first.Message.ID || second.Message.Seq != first.Message.Seq {
		t.Fatalf("幂等重试未返回原消息: %+v", second)
	}
	if len(messages.messages) != 1 || len(messages.outboxes) != 1 {
		t.Fatalf("幂等重试产生了重复数据: messages=%d outboxes=%d", len(messages.messages), len(messages.outboxes))
	}

	conflict := input
	conflict.Content = model.JSON(`{"text":"不同正文"}`)
	if _, err := svc.Send(context.Background(), sender, conflict); !errors.Is(err, errcode.ErrMessageIDConflict) {
		t.Fatalf("同 UUID 不同正文应冲突，实际: %v", err)
	}
}

func TestSendMessageRejectsUnauthorizedAndInvalidPayload(t *testing.T) {
	svc, messages, _, friends, sender, _ := newMessageFixture()
	valid := MessageSendInput{
		ClientMsgID:    "550e8400-e29b-41d4-a716-446655440001",
		ConversationID: 1, MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"hello"}`),
	}
	if _, err := svc.Send(context.Background(), 99, valid); !errors.Is(err, errcode.ErrNotConversationMember) {
		t.Fatalf("非成员发送应被拒绝，实际: %v", err)
	}
	delete(friends.friends, [2]uint64{10, 20})
	if _, err := svc.Send(context.Background(), sender, valid); !errors.Is(err, errcode.ErrNotFriends) {
		t.Fatalf("解除好友后新发送应被拒绝，实际: %v", err)
	}
	friends.friends[[2]uint64{10, 20}] = model.Friendship{UserLowID: 10, UserHighID: 20}

	cases := []MessageSendInput{
		{ClientMsgID: "bad", ConversationID: 1, MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"x"}`)},
		{ClientMsgID: "550e8400-e29b-41d4-a716-446655440002", ConversationID: 1, MsgType: model.MessageTypeImage, Content: model.JSON(`{"text":"x"}`)},
		{ClientMsgID: "550e8400-e29b-41d4-a716-446655440003", ConversationID: 1, MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"   "}`)},
		{ClientMsgID: "550e8400-e29b-41d4-a716-446655440004", ConversationID: 1, MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"x","extra":1}`)},
	}
	for _, input := range cases {
		if _, err := svc.Send(context.Background(), sender, input); !errors.Is(err, errcode.ErrMessagePayload) {
			t.Errorf("无效负载 %+v 应返回消息负载错误，实际: %v", input, err)
		}
	}
	if len(messages.messages) != 0 {
		t.Fatal("无效或越权请求不得写入消息")
	}
}

func TestMessageHistoryPagination(t *testing.T) {
	svc, _, conversations, _, sender, _ := newMessageFixture()
	for i, id := range []string{
		"550e8400-e29b-41d4-a716-446655440010",
		"550e8400-e29b-41d4-a716-446655440011",
		"550e8400-e29b-41d4-a716-446655440012",
	} {
		if _, err := svc.Send(context.Background(), sender, MessageSendInput{
			ClientMsgID: id, ConversationID: 1, MsgType: model.MessageTypeText,
			Content: model.JSON(`{"text":"` + string(rune('A'+i)) + `"}`),
		}); err != nil {
			t.Fatalf("准备历史消息失败: %v", err)
		}
	}
	conversations.conversations[1] = func() model.Conversation {
		c := conversations.conversations[1]
		return c
	}()

	latest, err := svc.History(context.Background(), sender, 1, nil, nil, 2)
	if err != nil {
		t.Fatalf("最近历史失败: %v", err)
	}
	if len(latest.Items) != 2 || latest.Items[0].Seq != 2 || latest.Items[1].Seq != 3 || !latest.HasMore || latest.NextSeq != 2 {
		t.Fatalf("最近历史分页不正确: %+v", latest)
	}
	after := int64(1)
	incremental, err := svc.History(context.Background(), sender, 1, &after, nil, 1)
	if err != nil {
		t.Fatalf("增量历史失败: %v", err)
	}
	if len(incremental.Items) != 1 || incremental.Items[0].Seq != 2 || !incremental.HasMore || incremental.NextSeq != 2 {
		t.Fatalf("增量历史分页不正确: %+v", incremental)
	}
	before := int64(3)
	older, err := svc.History(context.Background(), sender, 1, nil, &before, 1)
	if err != nil {
		t.Fatalf("向前历史失败: %v", err)
	}
	if len(older.Items) != 1 || older.Items[0].Seq != 2 || !older.HasMore || older.NextSeq != 2 {
		t.Fatalf("向前历史分页不正确: %+v", older)
	}
}

func TestMessageAckCursorsAreMonotonicAndBounded(t *testing.T) {
	svc, _, _, _, sender, peer := newMessageFixture()
	ctx := context.Background()
	for _, id := range []string{
		"550e8400-e29b-41d4-a716-446655440020",
		"550e8400-e29b-41d4-a716-446655440021",
		"550e8400-e29b-41d4-a716-446655440022",
	} {
		if _, err := svc.Send(ctx, sender, MessageSendInput{
			ClientMsgID: id, ConversationID: 1, MsgType: model.MessageTypeText,
			Content: model.JSON(`{"text":"ack"}`),
		}); err != nil {
			t.Fatalf("prepare message: %v", err)
		}
	}
	delivered, err := svc.Ack(ctx, peer, 1, 2, false)
	if err != nil {
		t.Fatalf("delivered ack: %v", err)
	}
	if delivered.DeliveredSeq != 2 || delivered.ReadSeq != 0 {
		t.Fatalf("送达游标推进不正确: %+v", delivered)
	}
	readOne, err := svc.Ack(ctx, peer, 1, 1, true)
	if err != nil || readOne.ReadSeq != 1 || readOne.DeliveredSeq != 2 {
		t.Fatalf("已读游标推进不正确: %+v err=%v", readOne, err)
	}
	readAll, err := svc.Ack(ctx, peer, 1, 3, true)
	if err != nil || readAll.ReadSeq != 3 || readAll.DeliveredSeq != 3 {
		t.Fatalf("已读应同步满足 delivered>=read: %+v err=%v", readAll, err)
	}
	stale, err := svc.Ack(ctx, peer, 1, 1, false)
	if err != nil || stale.DeliveredSeq != 3 || stale.ReadSeq != 3 {
		t.Fatalf("乱序 ACK 不得降低游标: %+v err=%v", stale, err)
	}
	if _, err := svc.Ack(ctx, peer, 1, 4, false); !errors.Is(err, errcode.ErrInvalidParams) {
		t.Fatalf("超过可见 seq 的 ACK 应被拒绝，实际=%v", err)
	}
	if _, err := svc.Ack(ctx, 99, 1, 1, false); !errors.Is(err, errcode.ErrNotConversationMember) {
		t.Fatalf("非成员 ACK 应被拒绝，实际=%v", err)
	}
}
