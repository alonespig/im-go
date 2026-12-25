package service

import (
	"context"
	"errors"
	"testing"
	"time"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

type fakeConversationRepository struct {
	conversations map[uint64]model.Conversation
	pairs         map[[2]uint64]uint64
	members       map[[2]uint64]model.ConversationMember
	nextConvID    uint64
}

func newFakeConversationRepository() *fakeConversationRepository {
	return &fakeConversationRepository{
		conversations: make(map[uint64]model.Conversation),
		pairs:         make(map[[2]uint64]uint64),
		members:       make(map[[2]uint64]model.ConversationMember),
	}
}

func (r *fakeConversationRepository) FindDirect(_ context.Context, a, b uint64) (*model.Conversation, error) {
	low, high := model.OrderedUserPair(a, b)
	id, ok := r.pairs[[2]uint64{low, high}]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return r.FindConversationByID(context.Background(), id)
}

func (r *fakeConversationRepository) CreateConversation(_ context.Context, conversation *model.Conversation) error {
	r.nextConvID++
	conversation.ID = r.nextConvID
	r.conversations[conversation.ID] = *conversation
	return nil
}

func (r *fakeConversationRepository) CreateDirectPair(_ context.Context, pair *model.DirectPair) error {
	key := [2]uint64{pair.UserLowID, pair.UserHighID}
	if _, exists := r.pairs[key]; exists {
		return repository.ErrDuplicate
	}
	r.pairs[key] = pair.ConversationID
	return nil
}

func (r *fakeConversationRepository) CreateMember(_ context.Context, member *model.ConversationMember) error {
	key := [2]uint64{member.ConversationID, member.UserID}
	if _, exists := r.members[key]; exists {
		return repository.ErrDuplicate
	}
	r.members[key] = *member
	return nil
}

func (r *fakeConversationRepository) FindMember(_ context.Context, conversationID, userID uint64) (*model.ConversationMember, error) {
	member, ok := r.members[[2]uint64{conversationID, userID}]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &member, nil
}

func (r *fakeConversationRepository) FindConversationByID(_ context.Context, id uint64) (*model.Conversation, error) {
	conversation, ok := r.conversations[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &conversation, nil
}

func (r *fakeConversationRepository) LockConversationForUpdate(ctx context.Context, id uint64) (*model.Conversation, error) {
	return r.FindConversationByID(ctx, id)
}

func (r *fakeConversationRepository) AdvanceConversation(_ context.Context, id uint64, nextSeq int64, messageID uint64, at time.Time) error {
	conversation, ok := r.conversations[id]
	if !ok {
		return repository.ErrNotFound
	}
	messageTime := at.UTC()
	conversation.NextSeq = nextSeq
	conversation.LastMessageID = &messageID
	conversation.LastMessageAt = &messageTime
	conversation.UpdatedAt = messageTime
	r.conversations[id] = conversation
	return nil
}

func (r *fakeConversationRepository) ListCurrentMemberIDs(_ context.Context, conversationID uint64) ([]uint64, error) {
	var ids []uint64
	for key, member := range r.members {
		if key[0] == conversationID && member.IsCurrent() {
			ids = append(ids, member.UserID)
		}
	}
	return ids, nil
}

func (r *fakeConversationRepository) FindDirectPeerID(_ context.Context, conversationID, userID uint64) (uint64, error) {
	for pair, id := range r.pairs {
		if id == conversationID {
			if pair[0] == userID {
				return pair[1], nil
			}
			if pair[1] == userID {
				return pair[0], nil
			}
		}
	}
	return 0, repository.ErrNotFound
}

func (r *fakeConversationRepository) ListAccessible(context.Context, uint64) ([]repository.ConversationSummary, error) {
	return []repository.ConversationSummary{}, nil
}

func (r *fakeConversationRepository) UpdateCursors(_ context.Context, conversationID, userID uint64, deliveredSeq, readSeq int64, updatedAt time.Time) error {
	key := [2]uint64{conversationID, userID}
	member, ok := r.members[key]
	if !ok || !member.IsCurrent() {
		return repository.ErrNotFound
	}
	member.LastDeliveredSeq = deliveredSeq
	member.LastReadSeq = readSeq
	member.UpdatedAt = updatedAt
	r.members[key] = member
	return nil
}

func TestCreateDirectConversationIsUniqueAndInitializesBothMembers(t *testing.T) {
	users := newFakeUserStore()
	alice := users.seed(model.User{Username: "alice", Status: model.UserStatusActive})
	bob := users.seed(model.User{Username: "bob", Status: model.UserStatusActive})
	friends := newFakeFriendRepository()
	conversations := newFakeConversationRepository()
	svc := NewConversationService(conversations, friends, users, directTransactor{})
	ctx := context.Background()

	if _, err := svc.CreateDirect(ctx, alice.ID, bob.ID); !errors.Is(err, errcode.ErrDirectRequiresFriendship) {
		t.Fatalf("非好友创建单聊应被拒绝，实际: %v", err)
	}
	low, high := model.OrderedUserPair(alice.ID, bob.ID)
	friends.friends[[2]uint64{low, high}] = model.Friendship{UserLowID: low, UserHighID: high}

	first, err := svc.CreateDirect(ctx, alice.ID, bob.ID)
	if err != nil {
		t.Fatalf("创建单聊失败: %v", err)
	}
	if first.Conversation.ID == 0 || first.Conversation.NextSeq != 1 || first.Member.UserID != alice.ID {
		t.Fatalf("新单聊初始化不正确: %+v", first)
	}
	if _, ok := conversations.members[[2]uint64{first.Conversation.ID, bob.ID}]; !ok {
		t.Fatal("新单聊缺少对方成员记录")
	}
	second, err := svc.CreateDirect(ctx, bob.ID, alice.ID)
	if err != nil {
		t.Fatalf("重复创建单聊失败: %v", err)
	}
	if second.Conversation.ID != first.Conversation.ID || len(conversations.conversations) != 1 {
		t.Fatalf("好友对必须只有一个单聊，first=%d second=%d count=%d", first.Conversation.ID, second.Conversation.ID, len(conversations.conversations))
	}
}

func TestCreateDirectConversationRejectsSelfAndMissingPeer(t *testing.T) {
	users := newFakeUserStore()
	alice := users.seed(model.User{Username: "alice", Status: model.UserStatusActive})
	svc := NewConversationService(newFakeConversationRepository(), newFakeFriendRepository(), users, directTransactor{})
	if _, err := svc.CreateDirect(context.Background(), alice.ID, alice.ID); !errors.Is(err, errcode.ErrInvalidParams) {
		t.Fatalf("与自己创建单聊应返回参数错误，实际: %v", err)
	}
	if _, err := svc.CreateDirect(context.Background(), alice.ID, 9999); !errors.Is(err, errcode.ErrUserNotFound) {
		t.Fatalf("不存在用户应返回用户不存在，实际: %v", err)
	}
}
