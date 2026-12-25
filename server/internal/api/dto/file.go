package dto

import "time"

// AttachmentResponse 是附件元数据，不泄露对象存储 Key 或凭据。
type AttachmentResponse struct {
	ID        string    `json:"id"`
	FileName  string    `json:"file_name"`
	Mime      string    `json:"mime"`
	Size      string    `json:"size_bytes"`
	SHA256    string    `json:"sha256"`
	Status    int8      `json:"status"`
	CreatedAt time.Time `json:"created_at"`
}
