package model

import "time"

// Attachment status values (column attachments.status).
const (
	AttachmentStatusPending int8 = 0
	AttachmentStatusReady   int8 = 1
	AttachmentStatusBound   int8 = 2
	AttachmentStatusDeleted int8 = 3
)

// Attachment maps the attachments table.
type Attachment struct {
	ID         uint64    `gorm:"column:id;primaryKey;autoIncrement"`
	UploaderID uint64    `gorm:"column:uploader_id"`
	MessageID  *uint64   `gorm:"column:message_id"`
	ObjectKey  string    `gorm:"column:object_key"`
	FileName   string    `gorm:"column:file_name"`
	Mime       string    `gorm:"column:mime"`
	SizeBytes  int64     `gorm:"column:size_bytes"`
	SHA256     string    `gorm:"column:sha256"`
	Status     int8      `gorm:"column:status"`
	CreatedAt  time.Time `gorm:"column:created_at"`
}

// TableName returns the physical table name.
func (Attachment) TableName() string { return "attachments" }
