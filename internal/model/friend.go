package model

import "time"

// Friend request status values (column friend_requests.status).
const (
	FriendRequestPending  int8 = 0
	FriendRequestAccepted int8 = 1
	FriendRequestRejected int8 = 2
	FriendRequestCanceled int8 = 3
)

// FriendRequest maps the friend_requests table. PendingPair is a stored
// generated column in MySQL and is therefore read-only here.
type FriendRequest struct {
	ID          uint64    `gorm:"column:id;primaryKey;autoIncrement"`
	RequesterID uint64    `gorm:"column:requester_id"`
	TargetID    uint64    `gorm:"column:target_id"`
	Remark      string    `gorm:"column:remark"`
	Status      int8      `gorm:"column:status"`
	CreatedAt   time.Time `gorm:"column:created_at"`
	UpdatedAt   time.Time `gorm:"column:updated_at"`
	PendingPair *string   `gorm:"column:pending_pair;->"`
}

// TableName returns the physical table name.
func (FriendRequest) TableName() string { return "friend_requests" }

// Friendship maps the friendships table. Each unordered pair has exactly one
// row with UserLowID < UserHighID.
type Friendship struct {
	UserLowID  uint64    `gorm:"column:user_low_id;primaryKey"`
	UserHighID uint64    `gorm:"column:user_high_id;primaryKey"`
	CreatedAt  time.Time `gorm:"column:created_at"`
}

// TableName returns the physical table name.
func (Friendship) TableName() string { return "friendships" }

// OrderedUserPair returns (low, high) so that low < high.
func OrderedUserPair(a, b uint64) (low, high uint64) {
	if a < b {
		return a, b
	}
	return b, a
}
