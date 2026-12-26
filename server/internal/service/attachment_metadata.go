package service

import (
	"context"

	"goim/internal/model"
	"goim/internal/repository"
)

// attachMessageMetadata 为读取路径批量补充已绑定附件元数据；仓储为空时保持兼容调用方的纯文本行为。
func attachMessageMetadata(ctx context.Context, attachments repository.AttachmentRepository, messages []*model.Message) error {
	if attachments == nil || len(messages) == 0 {
		return nil
	}
	messageIDs := make([]uint64, 0, len(messages))
	for _, message := range messages {
		if message == nil || message.ID == 0 {
			continue
		}
		if message.MsgType == model.MessageTypeImage || message.MsgType == model.MessageTypeFile {
			messageIDs = append(messageIDs, message.ID)
		}
	}
	if len(messageIDs) == 0 {
		return nil
	}
	metadata, err := attachments.FindBoundByMessageIDs(ctx, messageIDs)
	if err != nil {
		return err
	}
	for _, message := range messages {
		if message == nil {
			continue
		}
		if attachment := metadata[message.ID]; attachment != nil {
			message.Attachment = attachment
		}
	}
	return nil
}
