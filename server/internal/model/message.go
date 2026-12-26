package model

import "time"

// Message type values (column messages.msg_type).
const (
	MessageTypeText   int8 = 1
	MessageTypeImage  int8 = 2
	MessageTypeFile   int8 = 3
	MessageTypeSystem int8 = 4
)

// Message maps the messages table. Deduplication is (sender_id, client_msg_id)
// and ordering within a conversation is seq.
type Message struct {
	ID             uint64    `gorm:"column:id;primaryKey;autoIncrement"`
	ConversationID uint64    `gorm:"column:conversation_id"`
	SenderID       uint64    `gorm:"column:sender_id"`
	ClientMsgID    string    `gorm:"column:client_msg_id"`
	Seq            int64     `gorm:"column:seq"`
	MsgType        int8      `gorm:"column:msg_type"`
	Content        JSON      `gorm:"column:content"`
	CreatedAt      time.Time `gorm:"column:created_at"`
	// Attachment 是读取路径按消息批量补充的授权展示元数据，不映射数据库列。
	Attachment *Attachment `gorm:"-"`
}

// TableName returns the physical table name.
func (Message) TableName() string { return "messages" }

// Outbox status values (column message_outbox.status).
const (
	OutboxStatusPending    int8 = 0
	OutboxStatusPublishing int8 = 1
	OutboxStatusPublished  int8 = 2
	OutboxStatusFailed     int8 = 3
)

// MessageOutbox maps the message_outbox table. One row is inserted in the
// same transaction as its message.
type MessageOutbox struct {
	EventID        string     `gorm:"column:event_id;primaryKey"`
	MessageID      uint64     `gorm:"column:message_id"`
	ConversationID uint64     `gorm:"column:conversation_id"`
	EventType      string     `gorm:"column:event_type"`
	Payload        JSON       `gorm:"column:payload"`
	Status         int8       `gorm:"column:status"`
	Attempts       int        `gorm:"column:attempts"`
	NextRetryAt    time.Time  `gorm:"column:next_retry_at"`
	LeaseUntil     *time.Time `gorm:"column:lease_until"`
	ClaimToken     *string    `gorm:"column:claim_token"`
	CreatedAt      time.Time  `gorm:"column:created_at"`
	PublishedAt    *time.Time `gorm:"column:published_at"`
}

// TableName returns the physical table name.
func (MessageOutbox) TableName() string { return "message_outbox" }
