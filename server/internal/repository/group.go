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

// GroupMemberDetails 聚合成员游标、角色与用户公开资料。
type GroupMemberDetails struct {
	Member model.ConversationMember
	User   model.User
}

// GroupRepository 定义群会话与成员边界的持久化契约。
type GroupRepository interface {
	FindGroupForMember(ctx context.Context, conversationID, userID uint64) (*model.Conversation, error)
	LockActiveFriends(ctx context.Context, actorID uint64, ids []uint64) (bool, error)
	LockConversation(ctx context.Context, conversationID uint64) (*model.Conversation, error)
	FindMember(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error)
	FindMemberForUpdate(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error)
	CreateGroup(ctx context.Context, conversation *model.Conversation) error
	CreateMember(ctx context.Context, member *model.ConversationMember) error
	RejoinMember(ctx context.Context, member *model.ConversationMember) error
	SetMemberLeft(ctx context.Context, conversationID, userID uint64, leftSeq int64, updatedAt time.Time) error
	SetMemberRole(ctx context.Context, conversationID, userID uint64, role int8, updatedAt time.Time) error
	ListMembers(ctx context.Context, conversationID uint64) ([]GroupMemberDetails, error)
}

type groupRepository struct {
	db *gorm.DB
}

var _ GroupRepository = (*groupRepository)(nil)

// NewGroupRepository 创建群组仓储。
func NewGroupRepository(db *gorm.DB) GroupRepository {
	return &groupRepository{db: db}
}

// LockActiveFriends 在入群事务中批量校验并锁住好友关系，避免校验与入群之间解除好友。
func (r *groupRepository) LockActiveFriends(ctx context.Context, actorID uint64, ids []uint64) (bool, error) {
	if len(ids) == 0 {
		return true, nil
	}
	var matched []uint64
	err := databaseFor(ctx, r.db).Table("users AS u").
		Joins("JOIN friendships AS f ON (f.user_low_id = ? AND f.user_high_id = u.id) OR (f.user_high_id = ? AND f.user_low_id = u.id)", actorID, actorID).
		Where("u.id IN ? AND u.status = ?", ids, model.UserStatusActive).
		Clauses(clause.Locking{Strength: "SHARE"}).Pluck("u.id", &matched).Error
	if err != nil {
		return false, fmt.Errorf("lock group invitees: %w", err)
	}
	return len(matched) == len(ids), nil
}

// FindGroupForMember 限定群聊类型和有效成员，退出的成员不能继续下载群头像。
func (r *groupRepository) FindGroupForMember(ctx context.Context, conversationID, userID uint64) (*model.Conversation, error) {
	var group model.Conversation
	err := databaseFor(ctx, r.db).Table("conversations AS c").Select("c.*").
		Joins("JOIN conversation_members AS m ON m.conversation_id = c.id").
		Where("c.id = ? AND c.type = ? AND m.user_id = ? AND m.left_seq IS NULL", conversationID, model.ConversationTypeGroup, userID).
		Take(&group).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find group for member: %w", err)
	}
	return &group, nil
}

func (r *groupRepository) LockConversation(ctx context.Context, conversationID uint64) (*model.Conversation, error) {
	var conversation model.Conversation
	err := databaseFor(ctx, r.db).Clauses(clause.Locking{Strength: "UPDATE"}).
		Where("id = ?", conversationID).Take(&conversation).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("lock group conversation: %w", err)
	}
	return &conversation, nil
}

func (r *groupRepository) FindMember(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error) {
	var member model.ConversationMember
	err := databaseFor(ctx, r.db).
		Where("conversation_id = ? AND user_id = ?", conversationID, userID).
		Take(&member).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("find group member: %w", err)
	}
	return &member, nil
}

func (r *groupRepository) FindMemberForUpdate(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error) {
	var member model.ConversationMember
	err := databaseFor(ctx, r.db).Clauses(clause.Locking{Strength: "UPDATE"}).
		Where("conversation_id = ? AND user_id = ?", conversationID, userID).
		Take(&member).Error
	if errors.Is(err, gorm.ErrRecordNotFound) {
		return nil, ErrNotFound
	}
	if err != nil {
		return nil, fmt.Errorf("lock group member: %w", err)
	}
	return &member, nil
}

func (r *groupRepository) CreateGroup(ctx context.Context, conversation *model.Conversation) error {
	if err := databaseFor(ctx, r.db).Create(conversation).Error; err != nil {
		return mapError("create group conversation", err)
	}
	return nil
}

func (r *groupRepository) CreateMember(ctx context.Context, member *model.ConversationMember) error {
	if err := databaseFor(ctx, r.db).Create(member).Error; err != nil {
		return mapError("create group member", err)
	}
	return nil
}

func (r *groupRepository) RejoinMember(ctx context.Context, member *model.ConversationMember) error {
	result := databaseFor(ctx, r.db).Model(&model.ConversationMember{}).
		Where("conversation_id = ? AND user_id = ? AND left_seq IS NOT NULL", member.ConversationID, member.UserID).
		Updates(map[string]any{
			"role":               member.Role,
			"joined_seq":         member.JoinedSeq,
			"left_seq":           nil,
			"last_delivered_seq": member.LastDeliveredSeq,
			"last_read_seq":      member.LastReadSeq,
			"mute":               0,
			"joined_at":          member.JoinedAt,
			"updated_at":         member.UpdatedAt,
		})
	if result.Error != nil {
		return fmt.Errorf("rejoin group member: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}

func (r *groupRepository) SetMemberLeft(ctx context.Context, conversationID, userID uint64, leftSeq int64, updatedAt time.Time) error {
	result := databaseFor(ctx, r.db).Model(&model.ConversationMember{}).
		Where("conversation_id = ? AND user_id = ? AND left_seq IS NULL", conversationID, userID).
		Updates(map[string]any{"left_seq": leftSeq, "updated_at": updatedAt.UTC()})
	if result.Error != nil {
		return fmt.Errorf("remove group member: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}

func (r *groupRepository) SetMemberRole(ctx context.Context, conversationID, userID uint64, role int8, updatedAt time.Time) error {
	result := databaseFor(ctx, r.db).Model(&model.ConversationMember{}).
		Where("conversation_id = ? AND user_id = ? AND left_seq IS NULL", conversationID, userID).
		Updates(map[string]any{"role": role, "updated_at": updatedAt.UTC()})
	if result.Error != nil {
		return fmt.Errorf("update group member role: %w", result.Error)
	}
	if result.RowsAffected != 1 {
		return ErrNotFound
	}
	return nil
}

func (r *groupRepository) ListMembers(ctx context.Context, conversationID uint64) ([]GroupMemberDetails, error) {
	db := databaseFor(ctx, r.db)
	var members []model.ConversationMember
	if err := db.Where("conversation_id = ? AND left_seq IS NULL", conversationID).
		Order("role DESC, joined_at ASC, user_id ASC").Find(&members).Error; err != nil {
		return nil, fmt.Errorf("list group members: %w", err)
	}
	userIDs := make([]uint64, 0, len(members))
	for _, member := range members {
		userIDs = append(userIDs, member.UserID)
	}
	userByID := make(map[uint64]model.User, len(userIDs))
	if len(userIDs) > 0 {
		var users []model.User
		if err := db.Where("id IN ?", userIDs).Find(&users).Error; err != nil {
			return nil, fmt.Errorf("load group member users: %w", err)
		}
		for _, user := range users {
			userByID[user.ID] = user
		}
	}
	details := make([]GroupMemberDetails, 0, len(members))
	for _, member := range members {
		if user, ok := userByID[member.UserID]; ok {
			details = append(details, GroupMemberDetails{Member: member, User: user})
		}
	}
	return details, nil
}
