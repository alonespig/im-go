package repository

import (
	"context"
	"errors"
	"fmt"
	"time"

	"gorm.io/gorm"

	"goim/internal/model"
)

// SessionRepository 定义登录会话的数据访问契约。
type SessionRepository interface {
	Create(ctx context.Context, session *model.UserSession) error
	FindByID(ctx context.Context, id uint64) (*model.UserSession, error)
	FindByRefreshHash(ctx context.Context, refreshHash string) (*model.UserSession, error)
	RotateRefreshHash(ctx context.Context, id uint64, oldHash, newHash string, expiresAt time.Time) (bool, error)
	Revoke(ctx context.Context, id uint64, revokedAt time.Time) error
}

// sessionRepository 是登录会话仓储的 MySQL/GORM 实现。
type sessionRepository struct {
	db *gorm.DB
}

var _ SessionRepository = (*sessionRepository)(nil)

// NewSessionRepository 使用给定数据库连接创建登录会话仓储接口。
func NewSessionRepository(db *gorm.DB) SessionRepository {
	return &sessionRepository{db: db}
}

// Create inserts a new session row.
func (r *sessionRepository) Create(ctx context.Context, session *model.UserSession) error {
	if err := r.db.WithContext(ctx).Create(session).Error; err != nil {
		return mapError("create session", err)
	}
	return nil
}

// FindByID loads a session by primary key.
func (r *sessionRepository) FindByID(ctx context.Context, id uint64) (*model.UserSession, error) {
	var session model.UserSession
	err := r.db.WithContext(ctx).Where("id = ?", id).Take(&session).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find session by id: %w", err)
	}
	return &session, nil
}

// FindByRefreshHash loads a session by the SHA-256 hex digest of its current
// refresh token.
func (r *sessionRepository) FindByRefreshHash(ctx context.Context, refreshHash string) (*model.UserSession, error) {
	var session model.UserSession
	err := r.db.WithContext(ctx).Where("refresh_hash = ?", refreshHash).Take(&session).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find session by refresh hash: %w", err)
	}
	return &session, nil
}

// RotateRefreshHash atomically replaces the stored refresh hash when the old
// hash still matches and the session is active. It reports whether the row was
// updated; a false result means the token was already rotated or revoked.
func (r *sessionRepository) RotateRefreshHash(ctx context.Context, id uint64, oldHash, newHash string, expiresAt time.Time) (bool, error) {
	res := r.db.WithContext(ctx).Model(&model.UserSession{}).
		Where("id = ? AND refresh_hash = ? AND revoked_at IS NULL", id, oldHash).
		Updates(map[string]any{
			"refresh_hash": newHash,
			"expires_at":   expiresAt.UTC(),
		})
	if res.Error != nil {
		return false, mapError("rotate refresh hash", res.Error)
	}
	return res.RowsAffected == 1, nil
}

// Revoke marks a session as revoked. Revoking an already revoked session is a
// no-op.
func (r *sessionRepository) Revoke(ctx context.Context, id uint64, revokedAt time.Time) error {
	res := r.db.WithContext(ctx).Model(&model.UserSession{}).
		Where("id = ? AND revoked_at IS NULL", id).
		Update("revoked_at", revokedAt.UTC())
	if res.Error != nil {
		return fmt.Errorf("revoke session: %w", res.Error)
	}
	return nil
}
