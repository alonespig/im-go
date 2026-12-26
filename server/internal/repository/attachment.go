package repository

import (
	"context"
	"errors"
	"fmt"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"goim/internal/model"
)

// AttachmentRepository 定义附件元数据与消息绑定契约。
type AttachmentRepository interface {
	Create(ctx context.Context, attachment *model.Attachment) error
	MarkReady(ctx context.Context, id, uploaderID uint64) error
	DeletePending(ctx context.Context, id, uploaderID uint64) error
	FindByID(ctx context.Context, id uint64) (*model.Attachment, error)
	FindBoundByMessageIDs(ctx context.Context, messageIDs []uint64) (map[uint64]*model.Attachment, error)
	LockReady(ctx context.Context, id uint64) (*model.Attachment, error)
	BindMessage(ctx context.Context, id, uploaderID, messageID uint64) error
}

type attachmentRepository struct {
	db *gorm.DB
}

var _ AttachmentRepository = (*attachmentRepository)(nil)

// NewAttachmentRepository 创建附件仓储。
func NewAttachmentRepository(db *gorm.DB) AttachmentRepository {
	return &attachmentRepository{db: db}
}

func (r *attachmentRepository) Create(ctx context.Context, attachment *model.Attachment) error {
	if err := databaseFor(ctx, r.db).Create(attachment).Error; err != nil {
		return mapError("create attachment", err)
	}
	return nil
}

func (r *attachmentRepository) MarkReady(ctx context.Context, id, uploaderID uint64) error {
	result := databaseFor(ctx, r.db).Model(&model.Attachment{}).
		Where("id = ? AND uploader_id = ? AND status = ?", id, uploaderID, model.AttachmentStatusPending).
		Update("status", model.AttachmentStatusReady)
	if result.Error != nil {
		return fmt.Errorf("mark attachment ready: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}

func (r *attachmentRepository) DeletePending(ctx context.Context, id, uploaderID uint64) error {
	result := databaseFor(ctx, r.db).
		Where("id = ? AND uploader_id = ? AND status = ?", id, uploaderID, model.AttachmentStatusPending).
		Delete(&model.Attachment{})
	if result.Error != nil {
		return fmt.Errorf("delete pending attachment: %w", result.Error)
	}
	return nil
}

func (r *attachmentRepository) FindByID(ctx context.Context, id uint64) (*model.Attachment, error) {
	var attachment model.Attachment
	err := databaseFor(ctx, r.db).Where("id = ?", id).Take(&attachment).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find attachment: %w", err)
	}
	return &attachment, nil
}

// FindBoundByMessageIDs 批量读取已绑定到消息的附件元数据，避免历史响应逐条查询。
func (r *attachmentRepository) FindBoundByMessageIDs(ctx context.Context, messageIDs []uint64) (map[uint64]*model.Attachment, error) {
	result := make(map[uint64]*model.Attachment, len(messageIDs))
	if len(messageIDs) == 0 {
		return result, nil
	}
	var attachments []model.Attachment
	if err := databaseFor(ctx, r.db).
		Where("message_id IN ? AND status = ?", messageIDs, model.AttachmentStatusBound).
		Find(&attachments).Error; err != nil {
		return nil, fmt.Errorf("find bound attachments: %w", err)
	}
	for index := range attachments {
		attachment := attachments[index]
		if attachment.MessageID != nil {
			result[*attachment.MessageID] = &attachment
		}
	}
	return result, nil
}

func (r *attachmentRepository) LockReady(ctx context.Context, id uint64) (*model.Attachment, error) {
	var attachment model.Attachment
	err := databaseFor(ctx, r.db).Clauses(clause.Locking{Strength: "UPDATE"}).
		Where("id = ?", id).Take(&attachment).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("lock attachment: %w", err)
	}
	return &attachment, nil
}

func (r *attachmentRepository) BindMessage(ctx context.Context, id, uploaderID, messageID uint64) error {
	result := databaseFor(ctx, r.db).Model(&model.Attachment{}).
		Where("id = ? AND uploader_id = ? AND status = ? AND message_id IS NULL", id, uploaderID, model.AttachmentStatusReady).
		Updates(map[string]any{"message_id": messageID, "status": model.AttachmentStatusBound})
	if result.Error != nil {
		return fmt.Errorf("bind attachment message: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}
