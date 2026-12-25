package dto

import "time"

// CreateFriendRequest 是发送好友申请请求体。
type CreateFriendRequest struct {
	TargetUserID string `json:"target_user_id"`
	Remark       string `json:"remark"`
}

// RespondFriendRequest 是处理好友申请请求体。
type RespondFriendRequest struct {
	Action string `json:"action"`
}

// FriendRequestResponse 是好友申请的公开响应结构。
type FriendRequestResponse struct {
	ID          string        `json:"id"`
	RequesterID string        `json:"requester_id"`
	TargetID    string        `json:"target_id"`
	Remark      string        `json:"remark"`
	Status      int8          `json:"status"`
	Requester   *UserResponse `json:"requester,omitempty"`
	Target      *UserResponse `json:"target,omitempty"`
	CreatedAt   time.Time     `json:"created_at"`
	UpdatedAt   time.Time     `json:"updated_at"`
}
