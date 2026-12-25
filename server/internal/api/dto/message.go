package dto

import (
	"encoding/json"
	"time"
)

// MessageResponse 是历史补拉与实时推送共用的消息结构，ID 与 seq 均为十进制字符串。
type MessageResponse struct {
	ID             string          `json:"id"`
	ConversationID string          `json:"conversation_id"`
	SenderID       string          `json:"sender_id"`
	ClientMsgID    string          `json:"client_msg_id"`
	Seq            string          `json:"seq"`
	MsgType        int8            `json:"msg_type"`
	Content        json.RawMessage `json:"content"`
	CreatedAt      time.Time       `json:"created_at"`
}
