package service

import (
	"context"
	"errors"
	"time"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

// DirectConversation 是一次单聊查询的聚合结果，包含指定用户视角的成员游标。
type DirectConversation struct {
	Conversation *model.Conversation
	Member       *model.ConversationMember
	Peer         *model.User
}

// ConversationService 实现会话创建、成员校验与后续会话查询规则。
type ConversationService struct {
	conversations repository.ConversationRepository
	friends       repository.FriendRepository
	users         repository.UserRepository
	attachments   repository.AttachmentRepository
	tx            repository.Transactor
	now           func() time.Time
}

// NewConversationService 装配会话服务。
func NewConversationService(conversations repository.ConversationRepository, friends repository.FriendRepository, users repository.UserRepository, tx repository.Transactor) *ConversationService {
	return &ConversationService{conversations: conversations, friends: friends, users: users, tx: tx, now: time.Now}
}

// SetAttachmentRepository 注入附件元数据读取能力，用于会话摘要的最后一条附件消息。
func (s *ConversationService) SetAttachmentRepository(attachments repository.AttachmentRepository) {
	s.attachments = attachments
}

// CreateDirect 返回当前用户与好友之间唯一的单聊会话；不存在时在同一事务中创建会话、映射与两名成员。
func (s *ConversationService) CreateDirect(ctx context.Context, userID, peerID uint64) (*DirectConversation, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if peerID == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("peer_user_id 必须是正整数字符串"))
	}
	if userID == peerID {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("不能与自己创建单聊"))
	}
	peer, err := s.users.FindByID(ctx, peerID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound.Wrap(err)
		}
		return nil, err
	}
	if peer.Status != model.UserStatusActive {
		return nil, errcode.ErrUserNotFound
	}

	var conversation *model.Conversation
	var member *model.ConversationMember
	err = s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		alreadyFriends, err := s.friends.AreFriends(txCtx, userID, peerID)
		if err != nil {
			return err
		}
		if !alreadyFriends {
			return errcode.ErrDirectRequiresFriendship
		}
		existing, err := s.conversations.FindDirect(txCtx, userID, peerID)
		if err == nil {
			conversation = existing
			member, err = s.conversations.FindMember(txCtx, existing.ID, userID)
			if err != nil {
				return err
			}
			return nil
		}
		if !errors.Is(err, repository.ErrNotFound) {
			return err
		}

		now := s.now().UTC()
		conversation = &model.Conversation{
			Type:      model.ConversationTypeDirect,
			NextSeq:   1,
			CreatedAt: now,
			UpdatedAt: now,
		}
		if err := s.conversations.CreateConversation(txCtx, conversation); err != nil {
			return err
		}
		low, high := model.OrderedUserPair(userID, peerID)
		if err := s.conversations.CreateDirectPair(txCtx, &model.DirectPair{
			UserLowID: low, UserHighID: high, ConversationID: conversation.ID,
		}); err != nil {
			return err
		}
		member = &model.ConversationMember{
			ConversationID: conversation.ID,
			UserID:         userID,
			Role:           model.MemberRoleMember,
			JoinedSeq:      0,
			LastReadSeq:    0,
			JoinedAt:       now,
			UpdatedAt:      now,
		}
		if err := s.conversations.CreateMember(txCtx, member); err != nil {
			return err
		}
		peerMember := &model.ConversationMember{
			ConversationID: conversation.ID,
			UserID:         peerID,
			Role:           model.MemberRoleMember,
			JoinedSeq:      0,
			LastReadSeq:    0,
			JoinedAt:       now,
			UpdatedAt:      now,
		}
		return s.conversations.CreateMember(txCtx, peerMember)
	})
	if errors.Is(err, repository.ErrDuplicate) {
		// 并发创建同一好友对的请求只有一个提交；其余请求读取已提交的会话。
		conversation, err = s.conversations.FindDirect(ctx, userID, peerID)
		if err == nil {
			member, err = s.conversations.FindMember(ctx, conversation.ID, userID)
		}
	}
	if err != nil {
		return nil, err
	}
	return &DirectConversation{Conversation: conversation, Member: member, Peer: peer}, nil
}

// List 返回当前用户所有 left_seq IS NULL 会话的轻量摘要和未读数。
func (s *ConversationService) List(ctx context.Context, userID uint64) ([]repository.ConversationSummary, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	summaries, err := s.conversations.ListAccessible(ctx, userID)
	if err != nil {
		return nil, err
	}
	messages := make([]*model.Message, 0, len(summaries))
	for index := range summaries {
		if summaries[index].LastMessage != nil {
			messages = append(messages, summaries[index].LastMessage)
		}
	}
	if err := attachMessageMetadata(ctx, s.attachments, messages); err != nil {
		return nil, err
	}
	return summaries, nil
}
