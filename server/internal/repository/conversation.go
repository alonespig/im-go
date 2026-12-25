package repository

import (
	"context"
	"errors"
	"fmt"

	"gorm.io/gorm"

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
