package repository

import (
	"context"
	"errors"
	"fmt"
	"time"

	"gorm.io/gorm"
	"gorm.io/gorm/clause"

	"goim/internal/model"
)

// FriendRequestDetails 聚合好友申请及双方公开资料，供业务层组装列表响应。
type FriendRequestDetails struct {
	Request   model.FriendRequest
	Requester *model.User
	Target    *model.User
}

// FriendRepository 定义好友关系与申请的持久化契约。
type FriendRepository interface {
	CreateRequest(ctx context.Context, request *model.FriendRequest) error
	FindRequestForUpdate(ctx context.Context, id uint64) (*model.FriendRequest, error)
	UpdateRequestStatus(ctx context.Context, id uint64, status int8, updatedAt time.Time) error
	ListRequests(ctx context.Context, userID uint64, received bool, status *int8, offset, limit int) ([]FriendRequestDetails, int64, error)
	AreFriends(ctx context.Context, userA, userB uint64) (bool, error)
	CreateFriendship(ctx context.Context, friendship *model.Friendship) error
	DeleteFriendship(ctx context.Context, userA, userB uint64) error
	ListFriends(ctx context.Context, userID uint64, offset, limit int) ([]model.User, int64, error)
}

type friendRepository struct {
	db *gorm.DB
}

var _ FriendRepository = (*friendRepository)(nil)

// NewFriendRepository 创建好友仓储。
func NewFriendRepository(db *gorm.DB) FriendRepository {
	return &friendRepository{db: db}
}

func (r *friendRepository) CreateRequest(ctx context.Context, request *model.FriendRequest) error {
	if err := databaseFor(ctx, r.db).Create(request).Error; err != nil {
		return mapError("create friend request", err)
	}
	return nil
}

func (r *friendRepository) FindRequestForUpdate(ctx context.Context, id uint64) (*model.FriendRequest, error) {
	var request model.FriendRequest
	err := databaseFor(ctx, r.db).
		Clauses(clause.Locking{Strength: "UPDATE"}).
		Where("id = ?", id).
		Take(&request).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("lock friend request: %w", err)
	}
	return &request, nil
}

func (r *friendRepository) UpdateRequestStatus(ctx context.Context, id uint64, status int8, updatedAt time.Time) error {
	result := databaseFor(ctx, r.db).Model(&model.FriendRequest{}).
		Where("id = ?", id).
		Updates(map[string]any{"status": status, "updated_at": updatedAt.UTC()})
	if result.Error != nil {
		return fmt.Errorf("update friend request status: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}

func (r *friendRepository) ListRequests(ctx context.Context, userID uint64, received bool, status *int8, offset, limit int) ([]FriendRequestDetails, int64, error) {
	db := databaseFor(ctx, r.db).Model(&model.FriendRequest{})
	if received {
		db = db.Where("target_id = ?", userID)
	} else {
		db = db.Where("requester_id = ?", userID)
	}
	if status != nil {
		db = db.Where("status = ?", *status)
	}
	var total int64
	if err := db.Count(&total).Error; err != nil {
		return nil, 0, fmt.Errorf("count friend requests: %w", err)
	}
	var requests []model.FriendRequest
	if err := db.Order("created_at DESC, id DESC").Offset(offset).Limit(limit).Find(&requests).Error; err != nil {
		return nil, 0, fmt.Errorf("list friend requests: %w", err)
	}

	ids := make([]uint64, 0, len(requests)*2)
	for _, request := range requests {
		ids = append(ids, request.RequesterID, request.TargetID)
	}
	userMap := make(map[uint64]*model.User, len(ids))
	if len(ids) > 0 {
		var users []model.User
		if err := databaseFor(ctx, r.db).Where("id IN ?", ids).Find(&users).Error; err != nil {
			return nil, 0, fmt.Errorf("load friend request users: %w", err)
		}
		for i := range users {
			user := users[i]
			userMap[user.ID] = &user
		}
	}
	details := make([]FriendRequestDetails, 0, len(requests))
	for _, request := range requests {
		details = append(details, FriendRequestDetails{
			Request:   request,
			Requester: userMap[request.RequesterID],
			Target:    userMap[request.TargetID],
		})
	}
	return details, total, nil
}

func (r *friendRepository) AreFriends(ctx context.Context, userA, userB uint64) (bool, error) {
	low, high := model.OrderedUserPair(userA, userB)
	var count int64
	err := databaseFor(ctx, r.db).Model(&model.Friendship{}).
		Where("user_low_id = ? AND user_high_id = ?", low, high).
		Count(&count).Error
	if err != nil {
		return false, fmt.Errorf("check friendship: %w", err)
	}
	return count == 1, nil
}

func (r *friendRepository) CreateFriendship(ctx context.Context, friendship *model.Friendship) error {
	if err := databaseFor(ctx, r.db).Create(friendship).Error; err != nil {
		return mapError("create friendship", err)
	}
	return nil
}

func (r *friendRepository) DeleteFriendship(ctx context.Context, userA, userB uint64) error {
	low, high := model.OrderedUserPair(userA, userB)
	if err := databaseFor(ctx, r.db).
		Where("user_low_id = ? AND user_high_id = ?", low, high).
		Delete(&model.Friendship{}).Error; err != nil {
		return fmt.Errorf("delete friendship: %w", err)
	}
	return nil
}

func (r *friendRepository) ListFriends(ctx context.Context, userID uint64, offset, limit int) ([]model.User, int64, error) {
	db := databaseFor(ctx, r.db).Table("users AS u").
		Joins("JOIN friendships AS f ON (f.user_low_id = ? AND f.user_high_id = u.id) OR (f.user_high_id = ? AND f.user_low_id = u.id)", userID, userID)
	var total int64
	if err := db.Count(&total).Error; err != nil {
		return nil, 0, fmt.Errorf("count friends: %w", err)
	}
	var users []model.User
	if err := db.Select("u.*").Order("u.nickname ASC, u.username ASC, u.id ASC").Offset(offset).Limit(limit).Find(&users).Error; err != nil {
		return nil, 0, fmt.Errorf("list friends: %w", err)
	}
	return users, total, nil
}
