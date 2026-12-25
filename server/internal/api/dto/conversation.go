package dto

import "time"

// CreateDirectConversationRequest 是创建单聊会话请求体。
type CreateDirectConversationRequest struct {
	PeerUserID string `json:"peer_user_id"`
}

// ConversationResponse 是当前用户可见的会话摘要，序号和 ID 均为十进制字符串。
type ConversationResponse struct {
	ID            string           `json:"id"`
	Type          int8             `json:"type"`
	Name          *string          `json:"name"`
	AvatarKey     *string          `json:"avatar_key"`
	OwnerID       *string          `json:"owner_id"`
	Peer          UserResponse     `json:"peer"`
	JoinedSeq     string           `json:"joined_seq"`
	LastSeq       string           `json:"last_seq"`
	LastReadSeq   string           `json:"last_read_seq"`
	UnreadCount   string           `json:"unread_count"`
	LastMessageID *string          `json:"last_message_id"`
	LastMessageAt *time.Time       `json:"last_message_at"`
	LastMessage   *MessageResponse `json:"last_message,omitempty"`
	CreatedAt     time.Time        `json:"created_at"`
	UpdatedAt     time.Time        `json:"updated_at"`
}
