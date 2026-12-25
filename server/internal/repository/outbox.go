package repository

import (
	"context"
	"database/sql"
	"fmt"
	"time"

	"github.com/google/uuid"
	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"goim/internal/model"
)

// OutboxClaim 是已被当前 Worker 通过租约领取的一条待发布事件。
type OutboxClaim struct {
	EventID        string
	MessageID      uint64
	ConversationID uint64
	EventType      string
	Payload        model.JSON
	Attempts       int
	ClaimToken     string
}

// OutboxRepository 定义可租约领取、按 token 完成或重试的 Outbox 数据访问契约。
type OutboxRepository interface {
	ClaimDue(ctx context.Context, now time.Time, lease time.Duration, limit int) ([]OutboxClaim, error)
	MarkPublished(ctx context.Context, eventID, claimToken string, publishedAt time.Time) (bool, error)
	MarkRetry(ctx context.Context, eventID, claimToken string, nextRetryAt time.Time, failed bool) (bool, error)
}

type outboxRepository struct {
	db *gorm.DB
}

var _ OutboxRepository = (*outboxRepository)(nil)

// NewOutboxRepository 创建 Outbox 仓储。
func NewOutboxRepository(db *gorm.DB) OutboxRepository {
	return &outboxRepository{db: db}
}

func (r *outboxRepository) ClaimDue(ctx context.Context, now time.Time, lease time.Duration, limit int) ([]OutboxClaim, error) {
	if limit <= 0 {
		return []OutboxClaim{}, nil
	}
	var claims []OutboxClaim
	err := r.db.WithContext(ctx).Transaction(func(tx *gorm.DB) error {
		var rows []model.MessageOutbox
		if err := tx.Clauses(clause.Locking{Strength: "UPDATE", Options: "SKIP LOCKED"}).
			Where("(status = ? AND next_retry_at <= ?) OR (status = ? AND lease_until IS NOT NULL AND lease_until <= ?)",
				model.OutboxStatusPending, now.UTC(), model.OutboxStatusPublishing, now.UTC()).
			Order("next_retry_at ASC, created_at ASC").
			Limit(limit).
			Find(&rows).Error; err != nil {
			return fmt.Errorf("select due outbox events: %w", err)
		}
		claims = make([]OutboxClaim, 0, len(rows))
		for _, row := range rows {
			token := uuid.NewString()
			attempts := row.Attempts + 1
			leaseUntil := now.UTC().Add(lease)
			updates := map[string]any{
				"status":        model.OutboxStatusPublishing,
				"attempts":      attempts,
				"lease_until":   leaseUntil,
				"claim_token":   token,
				"next_retry_at": now.UTC(),
			}
			result := tx.Model(&model.MessageOutbox{}).
				Where("event_id = ? AND status IN ?", row.EventID, []int8{model.OutboxStatusPending, model.OutboxStatusPublishing}).
				Updates(updates)
			if result.Error != nil {
				return fmt.Errorf("claim outbox event: %w", result.Error)
			}
			if result.RowsAffected != 1 {
				continue
			}
			claims = append(claims, OutboxClaim{
				EventID: row.EventID, MessageID: row.MessageID, ConversationID: row.ConversationID,
				EventType: row.EventType, Payload: append(model.JSON(nil), row.Payload...),
				Attempts: attempts, ClaimToken: token,
			})
		}
		return nil
	}, &sql.TxOptions{Isolation: sql.LevelReadCommitted})
	if err != nil {
		return nil, err
	}
	return claims, nil
}

func (r *outboxRepository) MarkPublished(ctx context.Context, eventID, claimToken string, publishedAt time.Time) (bool, error) {
	result := r.db.WithContext(ctx).Model(&model.MessageOutbox{}).
		Where("event_id = ? AND status = ? AND claim_token = ?", eventID, model.OutboxStatusPublishing, claimToken).
		Updates(map[string]any{
			"status":       model.OutboxStatusPublished,
			"published_at": publishedAt.UTC(),
			"lease_until":  nil,
			"claim_token":  nil,
		})
	if result.Error != nil {
		return false, fmt.Errorf("mark outbox published: %w", result.Error)
	}
	return result.RowsAffected == 1, nil
}

func (r *outboxRepository) MarkRetry(ctx context.Context, eventID, claimToken string, nextRetryAt time.Time, failed bool) (bool, error) {
	status := model.OutboxStatusPending
	if failed {
		status = model.OutboxStatusFailed
	}
	result := r.db.WithContext(ctx).Model(&model.MessageOutbox{}).
		Where("event_id = ? AND status = ? AND claim_token = ?", eventID, model.OutboxStatusPublishing, claimToken).
		Updates(map[string]any{
			"status":        status,
			"next_retry_at": nextRetryAt.UTC(),
			"lease_until":   nil,
			"claim_token":   nil,
		})
	if result.Error != nil {
		return false, fmt.Errorf("mark outbox retry: %w", result.Error)
	}
	return result.RowsAffected == 1, nil
}
