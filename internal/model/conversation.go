package model

import "time"

// Conversation type values (column conversations.type).
const (
	ConversationTypeDirect int8 = 1
	ConversationTypeGroup  int8 = 2
)

// Conversation member role values (column conversation_members.role).
const (
	MemberRoleMember int8 = 0
	MemberRoleAdmin  int8 = 1
	MemberRoleOwner  int8 = 2
)

// Conversation maps the conversations table.
type Conversation struct {
	ID            uint64     `gorm:"column:id;primaryKey;autoIncrement"`
	Type          int8       `gorm:"column:type"`
	Name          *string    `gorm:"column:name"`
	AvatarKey     *string    `gorm:"column:avatar_key"`
	OwnerID       *uint64    `gorm:"column:owner_id"`
	NextSeq       int64      `gorm:"column:next_seq"`
	LastMessageID *uint64    `gorm:"column:last_message_id"`
	LastMessageAt *time.Time `gorm:"column:last_message_at"`
	CreatedAt     time.Time  `gorm:"column:created_at"`
	UpdatedAt     time.Time  `gorm:"column:updated_at"`
}

// TableName returns the physical table name.
func (Conversation) TableName() string { return "conversations" }

// DirectPair maps the direct_pairs table: one direct conversation per
// unordered user pair.
type DirectPair struct {
	UserLowID      uint64 `gorm:"column:user_low_id;primaryKey"`
	UserHighID     uint64 `gorm:"column:user_high_id;primaryKey"`
	ConversationID uint64 `gorm:"column:conversation_id"`
}

// TableName returns the physical table name.
func (DirectPair) TableName() string { return "direct_pairs" }

// ConversationMember maps the conversation_members table. LeftSeq is nil for
// current members; cursors satisfy JoinedSeq <= LastReadSeq <= LastDeliveredSeq.
type ConversationMember struct {
	ConversationID   uint64    `gorm:"column:conversation_id;primaryKey"`
	UserID           uint64    `gorm:"column:user_id;primaryKey"`
	Role             int8      `gorm:"column:role"`
	JoinedSeq        int64     `gorm:"column:joined_seq"`
	LeftSeq          *int64    `gorm:"column:left_seq"`
	LastDeliveredSeq int64     `gorm:"column:last_delivered_seq"`
	LastReadSeq      int64     `gorm:"column:last_read_seq"`
	Mute             int8      `gorm:"column:mute"`
	JoinedAt         time.Time `gorm:"column:joined_at"`
	UpdatedAt        time.Time `gorm:"column:updated_at"`
}

// TableName returns the physical table name.
func (ConversationMember) TableName() string { return "conversation_members" }

// IsCurrent reports whether the member has not left the conversation.
func (m *ConversationMember) IsCurrent() bool { return m.LeftSeq == nil }
