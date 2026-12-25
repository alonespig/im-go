package model

import "time"

// User status values (column users.status).
const (
	UserStatusDisabled int8 = 0
	UserStatusActive   int8 = 1
)

// User maps the users table.
type User struct {
	ID           uint64    `gorm:"column:id;primaryKey;autoIncrement"`
	Username     string    `gorm:"column:username"`
	PasswordHash string    `gorm:"column:password_hash"`
	Nickname     string    `gorm:"column:nickname"`
	AvatarKey    *string   `gorm:"column:avatar_key"`
	Status       int8      `gorm:"column:status"`
	CreatedAt    time.Time `gorm:"column:created_at"`
	UpdatedAt    time.Time `gorm:"column:updated_at"`
}

// TableName returns the physical table name.
func (User) TableName() string { return "users" }

// UserSession maps the user_sessions table. Refresh tokens are stored only as
// their SHA-256 hex digest in RefreshHash.
type UserSession struct {
	ID          uint64     `gorm:"column:id;primaryKey;autoIncrement"`
	UserID      uint64     `gorm:"column:user_id"`
	DeviceID    string     `gorm:"column:device_id"`
	RefreshHash string     `gorm:"column:refresh_hash"`
	ExpiresAt   time.Time  `gorm:"column:expires_at"`
	RevokedAt   *time.Time `gorm:"column:revoked_at"`
	CreatedAt   time.Time  `gorm:"column:created_at"`
}

// TableName returns the physical table name.
func (UserSession) TableName() string { return "user_sessions" }

// IsRevoked reports whether the session has been revoked.
func (s *UserSession) IsRevoked() bool { return s.RevokedAt != nil }
