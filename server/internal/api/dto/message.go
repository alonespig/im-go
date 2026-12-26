package dto

import (
	"encoding/json"
	"time"
)

// MessageResponse 是历史补拉与实时推送共用的消息结构，ID 与 seq 均为十进制字符串。
type MessageResponse struct {
	ID             string                   `json:"id"`
	ConversationID string                   `json:"conversation_id"`
	SenderID       string                   `json:"sender_id"`
	ClientMsgID    string                   `json:"client_msg_id"`
	Seq            string                   `json:"seq"`
	MsgType        int8                     `json:"msg_type"`
	Content        json.RawMessage          `json:"content"`
	Attachment     *MessageAttachmentDetail `json:"attachment,omitempty"`
	CreatedAt      time.Time                `json:"created_at"`
}

// MessageAttachmentDetail 是消息读取响应中可公开的授权附件元数据，不包含对象 Key 或存储凭据。
type MessageAttachmentDetail struct {
	ID       string `json:"id"`
	FileName string `json:"file_name"`
	Mime     string `json:"mime"`
	Size     string `json:"size_bytes"`
}
