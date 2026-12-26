package repository

import (
	"context"
	"errors"
	"fmt"
	"strings"
	"time"

	"gorm.io/gorm"

	"goim/internal/model"
)

// UserRepository 定义用户数据访问契约，业务层只依赖该接口。
type UserRepository interface {
	Create(ctx context.Context, user *model.User) error
	FindByID(ctx context.Context, id uint64) (*model.User, error)
	FindByUsername(ctx context.Context, username string) (*model.User, error)
	Search(ctx context.Context, keyword string, offset, limit int) ([]model.User, int64, error)
	UpdateAvatar(ctx context.Context, id uint64, avatarKey string, updatedAt time.Time) (*model.User, error)
}

func (r *userRepository) UpdateAvatar(ctx context.Context, id uint64, avatarKey string, updatedAt time.Time) (*model.User, error) {
	result := r.db.WithContext(ctx).Model(&model.User{}).
		Where("id = ? AND status = ?", id, model.UserStatusActive).
		Updates(map[string]any{"avatar_key": avatarKey, "updated_at": updatedAt})
	if result.Error != nil {
		return nil, fmt.Errorf("update user avatar: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return nil, ErrNotFound
	}
	return r.FindByID(ctx, id)
}

// userRepository 是用户仓储的 MySQL/GORM 实现，不对包外暴露具体类型。
type userRepository struct {
	db *gorm.DB
}

var _ UserRepository = (*userRepository)(nil)

// NewUserRepository 使用给定数据库连接创建用户仓储接口。
func NewUserRepository(db *gorm.DB) UserRepository {
	return &userRepository{db: db}
}

// Create inserts a new user. A duplicate username yields ErrDuplicate.
func (r *userRepository) Create(ctx context.Context, user *model.User) error {
	if err := r.db.WithContext(ctx).Create(user).Error; err != nil {
		return mapError("create user", err)
	}
	return nil
}

// FindByID loads a user by primary key.
func (r *userRepository) FindByID(ctx context.Context, id uint64) (*model.User, error) {
	var user model.User
	err := r.db.WithContext(ctx).Where("id = ?", id).Take(&user).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find user by id: %w", err)
	}
	return &user, nil
}

// FindByUsername loads a user by exact username.
func (r *userRepository) FindByUsername(ctx context.Context, username string) (*model.User, error) {
	var user model.User
	err := r.db.WithContext(ctx).Where("username = ?", username).Take(&user).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find user by username: %w", err)
	}
	return &user, nil
}

// Search lists active users whose username or nickname matches keyword,
// ordered deterministically by username then id.
func (r *userRepository) Search(ctx context.Context, keyword string, offset, limit int) ([]model.User, int64, error) {
	pattern := "%" + escapeLike(keyword) + "%"
	base := r.db.WithContext(ctx).Model(&model.User{}).
		Where("status = ?", model.UserStatusActive).
		Where("(username LIKE ? OR nickname LIKE ?)", pattern, pattern)

	var total int64
	if err := base.Count(&total).Error; err != nil {
		return nil, 0, fmt.Errorf("count users: %w", err)
	}
	var users []model.User
	if err := base.Order("username ASC, id ASC").Offset(offset).Limit(limit).Find(&users).Error; err != nil {
		return nil, 0, fmt.Errorf("search users: %w", err)
	}
	return users, total, nil
}

// escapeLike escapes LIKE wildcards so user input is matched literally.
func escapeLike(s string) string {
	replacer := strings.NewReplacer(`\`, `\\`, `%`, `\%`, `_`, `\_`)
	return replacer.Replace(s)
}
