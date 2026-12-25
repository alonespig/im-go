package repository

import (
	"context"
	"database/sql"
	"errors"
	"fmt"
	"sort"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"goim/internal/model"
)

// ConversationRepository 定义会话、单聊映射及成员的持久化契约。
type ConversationRepository interface {
	FindDirect(ctx context.Context, userA, userB uint64) (*model.Conversation, error)
	CreateConversation(ctx context.Context, conversation *model.Conversation) error
	CreateDirectPair(ctx context.Context, pair *model.DirectPair) error
	CreateMember(ctx context.Context, member *model.ConversationMember) error
	FindMember(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error)
	FindConversationByID(ctx context.Context, id uint64) (*model.Conversation, error)
	LockConversationForUpdate(ctx context.Context, id uint64) (*model.Conversation, error)
	AdvanceConversation(ctx context.Context, id uint64, nextSeq int64, messageID uint64, at time.Time) error
	ListCurrentMemberIDs(ctx context.Context, conversationID uint64) ([]uint64, error)
	FindDirectPeerID(ctx context.Context, conversationID, userID uint64) (uint64, error)
	ListAccessible(ctx context.Context, userID uint64) ([]ConversationSummary, error)
	UpdateCursors(ctx context.Context, conversationID, userID uint64, deliveredSeq, readSeq int64, updatedAt time.Time) error
}

// ConversationSummary 是当前用户视角的会话摘要，包含成员游标、单聊对端、最后消息与未读数。
type ConversationSummary struct {
	Conversation *model.Conversation
	Member       *model.ConversationMember
	Peer         *model.User
	LastMessage  *model.Message
	UnreadCount  int64
}

type conversationRepository struct {
	db *gorm.DB
}

var _ ConversationRepository = (*conversationRepository)(nil)

// NewConversationRepository 创建会话仓储。
func NewConversationRepository(db *gorm.DB) ConversationRepository {
	return &conversationRepository{db: db}
}

func (r *conversationRepository) FindDirect(ctx context.Context, userA, userB uint64) (*model.Conversation, error) {
	low, high := model.OrderedUserPair(userA, userB)
	var pair model.DirectPair
	err := databaseFor(ctx, r.db).
		Where("user_low_id = ? AND user_high_id = ?", low, high).
		Take(&pair).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find direct pair: %w", err)
	}
	return r.FindConversationByID(ctx, pair.ConversationID)
}

func (r *conversationRepository) CreateConversation(ctx context.Context, conversation *model.Conversation) error {
	if err := databaseFor(ctx, r.db).Create(conversation).Error; err != nil {
		return mapError("create conversation", err)
	}
	return nil
}

func (r *conversationRepository) CreateDirectPair(ctx context.Context, pair *model.DirectPair) error {
	if err := databaseFor(ctx, r.db).Create(pair).Error; err != nil {
		return mapError("create direct pair", err)
	}
	return nil
}

func (r *conversationRepository) CreateMember(ctx context.Context, member *model.ConversationMember) error {
	if err := databaseFor(ctx, r.db).Create(member).Error; err != nil {
		return mapError("create conversation member", err)
	}
	return nil
}

func (r *conversationRepository) FindMember(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error) {
	var member model.ConversationMember
	err := databaseFor(ctx, r.db).
		Where("conversation_id = ? AND user_id = ?", conversationID, userID).
		Take(&member).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find conversation member: %w", err)
	}
	return &member, nil
}

func (r *conversationRepository) FindConversationByID(ctx context.Context, id uint64) (*model.Conversation, error) {
	var conversation model.Conversation
	err := databaseFor(ctx, r.db).Where("id = ?", id).Take(&conversation).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find conversation: %w", err)
	}
	return &conversation, nil
}

func (r *conversationRepository) LockConversationForUpdate(ctx context.Context, id uint64) (*model.Conversation, error) {
	var conversation model.Conversation
	err := databaseFor(ctx, r.db).
		Clauses(clause.Locking{Strength: "UPDATE"}).
		Where("id = ?", id).
		Take(&conversation).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("lock conversation: %w", err)
	}
	return &conversation, nil
}

func (r *conversationRepository) AdvanceConversation(ctx context.Context, id uint64, nextSeq int64, messageID uint64, at time.Time) error {
	result := databaseFor(ctx, r.db).Model(&model.Conversation{}).
		Where("id = ?", id).
		Updates(map[string]any{
			"next_seq":        nextSeq,
			"last_message_id": messageID,
			"last_message_at": at.UTC(),
			"updated_at":      at.UTC(),
		})
	if result.Error != nil {
		return fmt.Errorf("advance conversation: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}

func (r *conversationRepository) ListCurrentMemberIDs(ctx context.Context, conversationID uint64) ([]uint64, error) {
	var ids []uint64
	if err := databaseFor(ctx, r.db).Model(&model.ConversationMember{}).
		Where("conversation_id = ? AND left_seq IS NULL", conversationID).
		Order("user_id ASC").
		Pluck("user_id", &ids).Error; err != nil {
		return nil, fmt.Errorf("list conversation members: %w", err)
	}
	return ids, nil
}

func (r *conversationRepository) FindDirectPeerID(ctx context.Context, conversationID, userID uint64) (uint64, error) {
	row := databaseFor(ctx, r.db).Table("direct_pairs").
		Select("user_low_id, user_high_id").
		Where("conversation_id = ?", conversationID).
		Row()
	var low, high uint64
	if err := row.Scan(&low, &high); err != nil {
		if errors.Is(err, sql.ErrNoRows) {
			return 0, ErrNotFound
		}
		return 0, fmt.Errorf("scan direct peer: %w", err)
	}
	if low == userID {
		return high, nil
	}
	if high == userID {
		return low, nil
	}
	return 0, ErrNotFound
}

func (r *conversationRepository) ListAccessible(ctx context.Context, userID uint64) ([]ConversationSummary, error) {
	db := databaseFor(ctx, r.db)
	var members []model.ConversationMember
	if err := db.Where("user_id = ? AND left_seq IS NULL", userID).Find(&members).Error; err != nil {
		return nil, fmt.Errorf("list accessible memberships: %w", err)
	}
	if len(members) == 0 {
		return []ConversationSummary{}, nil
	}
	conversationIDs := make([]uint64, 0, len(members))
	for _, member := range members {
		conversationIDs = append(conversationIDs, member.ConversationID)
	}
	var conversations []model.Conversation
	if err := db.Where("id IN ?", conversationIDs).Find(&conversations).Error; err != nil {
		return nil, fmt.Errorf("list accessible conversations: %w", err)
	}
	conversationByID := make(map[uint64]model.Conversation, len(conversations))
	messageIDs := make([]uint64, 0, len(conversations))
	for _, conversation := range conversations {
		conversationByID[conversation.ID] = conversation
		if conversation.LastMessageID != nil {
			messageIDs = append(messageIDs, *conversation.LastMessageID)
		}
	}
	messageByID := make(map[uint64]model.Message, len(messageIDs))
	if len(messageIDs) > 0 {
		var messages []model.Message
		if err := db.Where("id IN ?", messageIDs).Find(&messages).Error; err != nil {
			return nil, fmt.Errorf("load last messages: %w", err)
		}
		for _, message := range messages {
			messageByID[message.ID] = message
		}
	}

	var pairs []model.DirectPair
	if err := db.Where("conversation_id IN ?", conversationIDs).Find(&pairs).Error; err != nil {
		return nil, fmt.Errorf("load direct peers: %w", err)
	}
	peerByConversation := make(map[uint64]uint64, len(pairs))
	peerIDs := make([]uint64, 0, len(pairs))
	for _, pair := range pairs {
		peerID := pair.UserHighID
		if pair.UserHighID == userID {
			peerID = pair.UserLowID
		}
		peerByConversation[pair.ConversationID] = peerID
		peerIDs = append(peerIDs, peerID)
	}
	userByID := make(map[uint64]model.User, len(peerIDs))
	if len(peerIDs) > 0 {
		var peers []model.User
		if err := db.Where("id IN ?", peerIDs).Find(&peers).Error; err != nil {
			return nil, fmt.Errorf("load direct peer users: %w", err)
		}
		for _, peer := range peers {
			userByID[peer.ID] = peer
		}
	}

	summaries := make([]ConversationSummary, 0, len(members))
	for _, member := range members {
		conversation, ok := conversationByID[member.ConversationID]
		if !ok {
			continue
		}
		summary := ConversationSummary{Member: &member}
		conversationCopy := conversation
		summary.Conversation = &conversationCopy
		if messageID := conversation.LastMessageID; messageID != nil {
			if message, exists := messageByID[*messageID]; exists {
				summary.LastMessage = &message
			}
		}
		if peerID, exists := peerByConversation[member.ConversationID]; exists {
			if peer, found := userByID[peerID]; found {
				summary.Peer = &peer
			}
		}
		floor := member.JoinedSeq
		if member.LastReadSeq > floor {
			floor = member.LastReadSeq
		}
		if err := db.Model(&model.Message{}).
			Where("conversation_id = ? AND seq > ? AND sender_id <> ?", member.ConversationID, floor, userID).
			Count(&summary.UnreadCount).Error; err != nil {
			return nil, fmt.Errorf("count conversation unread: %w", err)
		}
		summaries = append(summaries, summary)
	}
	sort.SliceStable(summaries, func(i, j int) bool {
		left := summaries[i].Conversation.UpdatedAt
		right := summaries[j].Conversation.UpdatedAt
		if summaries[i].Conversation.LastMessageAt != nil {
			left = *summaries[i].Conversation.LastMessageAt
		}
		if summaries[j].Conversation.LastMessageAt != nil {
			right = *summaries[j].Conversation.LastMessageAt
		}
		if left.Equal(right) {
			return summaries[i].Conversation.ID > summaries[j].Conversation.ID
		}
		return left.After(right)
	})
	return summaries, nil
}

func (r *conversationRepository) UpdateCursors(ctx context.Context, conversationID, userID uint64, deliveredSeq, readSeq int64, updatedAt time.Time) error {
	result := databaseFor(ctx, r.db).Model(&model.ConversationMember{}).
		Where("conversation_id = ? AND user_id = ? AND left_seq IS NULL", conversationID, userID).
		Updates(map[string]any{
			"last_delivered_seq": deliveredSeq,
			"last_read_seq":      readSeq,
			"updated_at":         updatedAt.UTC(),
		})
	if result.Error != nil {
		return fmt.Errorf("update conversation cursors: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}
