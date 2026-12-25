package repository

import (
	"context"
	"errors"
	"fmt"

	"gorm.io/gorm"

	"goim/internal/model"
)

// MessageRepository 定义消息与异步 Outbox 的持久化契约。
type MessageRepository interface {
	FindBySenderClientID(ctx context.Context, senderID uint64, clientMsgID string) (*model.Message, error)
	FindByID(ctx context.Context, id uint64) (*model.Message, error)
	Create(ctx context.Context, message *model.Message) error
	CreateOutbox(ctx context.Context, outbox *model.MessageOutbox) error
	ListMessages(ctx context.Context, conversationID uint64, joinedSeq int64, afterSeq, beforeSeq *int64, limit int) ([]model.Message, error)
}

type messageRepository struct {
	db *gorm.DB
}

var _ MessageRepository = (*messageRepository)(nil)

// NewMessageRepository 创建消息仓储。
func NewMessageRepository(db *gorm.DB) MessageRepository {
	return &messageRepository{db: db}
}

func (r *messageRepository) FindBySenderClientID(ctx context.Context, senderID uint64, clientMsgID string) (*model.Message, error) {
	var message model.Message
	err := databaseFor(ctx, r.db).
		Where("sender_id = ? AND client_msg_id = ?", senderID, clientMsgID).
		Take(&message).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find message by client id: %w", err)
	}
	return &message, nil
}

func (r *messageRepository) FindByID(ctx context.Context, id uint64) (*model.Message, error) {
	var message model.Message
	err := databaseFor(ctx, r.db).Where("id = ?", id).Take(&message).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find message by id: %w", err)
	}
	return &message, nil
}

func (r *messageRepository) Create(ctx context.Context, message *model.Message) error {
	if err := databaseFor(ctx, r.db).Create(message).Error; err != nil {
		return mapError("create message", err)
	}
	return nil
}

func (r *messageRepository) CreateOutbox(ctx context.Context, outbox *model.MessageOutbox) error {
	if err := databaseFor(ctx, r.db).Create(outbox).Error; err != nil {
		return mapError("create message outbox", err)
	}
	return nil
}

func (r *messageRepository) ListMessages(ctx context.Context, conversationID uint64, joinedSeq int64, afterSeq, beforeSeq *int64, limit int) ([]model.Message, error) {
	db := databaseFor(ctx, r.db).Model(&model.Message{}).
		Where("conversation_id = ? AND seq > ?", conversationID, joinedSeq)
	if afterSeq != nil {
		db = db.Where("seq > ?", *afterSeq).Order("seq ASC")
	} else {
		if beforeSeq != nil {
			db = db.Where("seq < ?", *beforeSeq)
		}
		db = db.Order("seq DESC")
	}
	var messages []model.Message
	if err := db.Limit(limit).Find(&messages).Error; err != nil {
		return nil, fmt.Errorf("list messages: %w", err)
	}
	return messages, nil
}
