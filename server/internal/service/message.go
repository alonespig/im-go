package service

import (
	"bytes"
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"reflect"
	"strconv"
	"strings"
	"time"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

const (
	// MaxTextMessageBytes 是 UTF-8 文本消息内容的最大字节数。
	MaxTextMessageBytes = 8 * 1024
	// DefaultMessagePageSize 和 MaxMessagePageSize 限制单次历史补拉条数。
	DefaultMessagePageSize  = 50
	MaxMessagePageSize      = 100
	eventTypeMessageCreated = "message.created"
)

// MessageSendInput 是 WebSocket 消息发送进入业务层前的已解析输入。
type MessageSendInput struct {
	ClientMsgID    string
	ConversationID uint64
	MsgType        int8
	Content        model.JSON
}

// MessageSendResult 包含已提交消息、幂等标记及当前可见接收成员。
type MessageSendResult struct {
	Message      *model.Message
	RecipientIDs []uint64
	Duplicate    bool
}

// MessageHistoryPage 是会话历史或增量补拉的一页，Items 始终按 seq 升序。
type MessageHistoryPage struct {
	Items   []model.Message
	HasMore bool
	NextSeq int64
}

// AckResult 是持久化并推进游标后的用户级回执状态。
type AckResult struct {
	ConversationID uint64
	ActorID        uint64
	DeliveredSeq   int64
	ReadSeq        int64
	RecipientIDs   []uint64
}

type messageCreatedEvent struct {
	Version        int    `json:"version"`
	EventID        string `json:"event_id"`
	EventType      string `json:"event_type"`
	MessageID      string `json:"message_id"`
	ConversationID string `json:"conversation_id"`
	Seq            string `json:"seq"`
	CreatedAt      string `json:"created_at"`
}

// MessageService 负责消息校验、事务发送、Outbox 同事务写入与历史查询。
type MessageService struct {
	messages      repository.MessageRepository
	conversations repository.ConversationRepository
	friends       repository.FriendRepository
	tx            repository.Transactor
	attachments   repository.AttachmentRepository
	now           func() time.Time
}

// NewMessageService 装配消息服务。
func NewMessageService(messages repository.MessageRepository, conversations repository.ConversationRepository, friends repository.FriendRepository, tx repository.Transactor) *MessageService {
	return &MessageService{messages: messages, conversations: conversations, friends: friends, tx: tx, now: time.Now}
}

// SetAttachmentRepository 注入附件能力；图片/文件消息必须验证并绑定本人 ready 附件。
func (s *MessageService) SetAttachmentRepository(attachments repository.AttachmentRepository) {
	s.attachments = attachments
}

// Send 在单一事务中锁定会话、分配连续 seq、插入消息与 Outbox，并在提交后返回结果。
func (s *MessageService) Send(ctx context.Context, senderID uint64, input MessageSendInput) (*MessageSendResult, error) {
	if senderID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if input.ConversationID == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("conversation_id 必须是正整数字符串"))
	}
	clientMsgID := strings.ToLower(strings.TrimSpace(input.ClientMsgID))
	parsedID, err := uuid.Parse(clientMsgID)
	if err != nil || parsedID.String() != clientMsgID {
		return nil, errcode.ErrMessagePayload.Wrap(errors.New("client_msg_id 必须是规范 UUID"))
	}
	var content model.JSON
	var attachmentID uint64
	switch input.MsgType {
	case model.MessageTypeText:
		content, err = normalizeTextContent(input.Content)
	case model.MessageTypeImage, model.MessageTypeFile:
		if s.attachments == nil {
			return nil, errcode.ErrMessagePayload.Wrap(errors.New("附件服务尚未配置"))
		}
		content, attachmentID, err = normalizeAttachmentContent(input.Content)
	default:
		err = errcode.ErrMessagePayload.Wrap(errors.New("不支持的客户端消息类型"))
	}
	if err != nil {
		return nil, err
	}

	var result *MessageSendResult
	err = s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		conversation, err := s.conversations.LockConversationForUpdate(txCtx, input.ConversationID)
		if err != nil {
			if errors.Is(err, repository.ErrNotFound) {
				return errcode.ErrConversationNotFound.Wrap(err)
			}
			return err
		}
		member, err := s.conversations.FindMember(txCtx, conversation.ID, senderID)
		if err != nil {
			if errors.Is(err, repository.ErrNotFound) {
				return errcode.ErrNotConversationMember.Wrap(err)
			}
			return err
		}
		if !member.IsCurrent() {
			return errcode.ErrNotConversationMember
		}
		if conversation.Type == model.ConversationTypeDirect {
			peerID, err := s.conversations.FindDirectPeerID(txCtx, conversation.ID, senderID)
			if err != nil {
				return err
			}
			friends, err := s.friends.AreFriends(txCtx, senderID, peerID)
			if err != nil {
				return err
			}
			if !friends {
				return errcode.ErrNotFriends
			}
		}
		existing, err := s.messages.FindBySenderClientID(txCtx, senderID, clientMsgID)
		if err == nil {
			if conflict := validateIdempotent(existing, conversation.ID, input.MsgType, content); conflict != nil {
				return conflict
			}
			recipients, err := s.conversations.ListCurrentMemberIDs(txCtx, conversation.ID)
			if err != nil {
				return err
			}
			result = &MessageSendResult{Message: existing, RecipientIDs: recipients, Duplicate: true}
			return nil
		}
		if !errors.Is(err, repository.ErrNotFound) {
			return err
		}
		if attachmentID != 0 {
			attachment, err := s.attachments.LockReady(txCtx, attachmentID)
			if err != nil {
				if errors.Is(err, repository.ErrNotFound) {
					return errcode.ErrFileNotReady.Wrap(err)
				}
				return err
			}
			if attachment.UploaderID != senderID {
				return errcode.ErrFileForbidden
			}
			if attachment.Status != model.AttachmentStatusReady || attachment.MessageID != nil {
				return errcode.ErrFileNotReady
			}
		}

		now := s.now().UTC()
		message := &model.Message{
			ConversationID: conversation.ID,
			SenderID:       senderID,
			ClientMsgID:    clientMsgID,
			Seq:            conversation.NextSeq,
			MsgType:        input.MsgType,
			Content:        content,
			CreatedAt:      now,
		}
		if err := s.messages.Create(txCtx, message); err != nil {
			return err
		}
		if attachmentID != 0 {
			if err := s.attachments.BindMessage(txCtx, attachmentID, senderID, message.ID); err != nil {
				return errcode.ErrFileNotReady.Wrap(err)
			}
		}
		if err := s.conversations.AdvanceConversation(txCtx, conversation.ID, message.Seq+1, message.ID, now); err != nil {
			return err
		}
		eventID := uuid.NewString()
		eventPayload, err := json.Marshal(messageCreatedEvent{
			Version:        1,
			EventID:        eventID,
			EventType:      eventTypeMessageCreated,
			MessageID:      fmt.Sprintf("%d", message.ID),
			ConversationID: fmt.Sprintf("%d", conversation.ID),
			Seq:            fmt.Sprintf("%d", message.Seq),
			CreatedAt:      now.Format(time.RFC3339Nano),
		})
		if err != nil {
			return err
		}
		outbox := &model.MessageOutbox{
			EventID:        eventID,
			MessageID:      message.ID,
			ConversationID: conversation.ID,
			EventType:      eventTypeMessageCreated,
			Payload:        model.JSON(eventPayload),
			Status:         model.OutboxStatusPending,
			Attempts:       0,
			NextRetryAt:    now,
			CreatedAt:      now,
		}
		if err := s.messages.CreateOutbox(txCtx, outbox); err != nil {
			return err
		}
		recipients, err := s.conversations.ListCurrentMemberIDs(txCtx, conversation.ID)
		if err != nil {
			return err
		}
		result = &MessageSendResult{Message: message, RecipientIDs: recipients}
		return nil
	})
	if errors.Is(err, repository.ErrDuplicate) {
		// 并发请求可能使用同一 sender_id + client_msg_id 跨越不同会话；回滚后以权威记录判定幂等或冲突。
		existing, findErr := s.messages.FindBySenderClientID(ctx, senderID, clientMsgID)
		if findErr != nil {
			return nil, err
		}
		if conflict := validateIdempotent(existing, input.ConversationID, input.MsgType, content); conflict != nil {
			return nil, conflict
		}
		recipients, listErr := s.conversations.ListCurrentMemberIDs(ctx, existing.ConversationID)
		if listErr != nil {
			return nil, listErr
		}
		if metadataErr := attachMessageMetadata(ctx, s.attachments, []*model.Message{existing}); metadataErr != nil {
			return nil, metadataErr
		}
		return &MessageSendResult{Message: existing, RecipientIDs: recipients, Duplicate: true}, nil
	}
	if err != nil {
		return nil, err
	}
	if result == nil {
		return nil, errcode.ErrInternal
	}
	if err := attachMessageMetadata(ctx, s.attachments, []*model.Message{result.Message}); err != nil {
		return nil, err
	}
	return result, nil
}

func validateIdempotent(existing *model.Message, conversationID uint64, msgType int8, content model.JSON) error {
	if existing.ConversationID != conversationID || existing.MsgType != msgType || !sameJSONContent(existing.Content, content) {
		return errcode.ErrMessageIDConflict
	}
	return nil
}

// History 返回当前成员可见的消息；after 用于向前增量补拉，before 或缺省用于查询最近历史。
func (s *MessageService) History(ctx context.Context, userID, conversationID uint64, afterSeq, beforeSeq *int64, limit int) (*MessageHistoryPage, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if conversationID == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("conversation_id 必须是正整数字符串"))
	}
	if limit == 0 {
		limit = DefaultMessagePageSize
	}
	if limit < 1 || limit > MaxMessagePageSize {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("limit 必须在 1–100 之间"))
	}
	if afterSeq != nil && beforeSeq != nil {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("after_seq 与 before_seq 不能同时提供"))
	}
	if afterSeq != nil && *afterSeq < 0 || beforeSeq != nil && *beforeSeq < 1 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("消息游标超出允许范围"))
	}
	conversation, err := s.conversations.FindConversationByID(ctx, conversationID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrConversationNotFound.Wrap(err)
		}
		return nil, err
	}
	member, err := s.conversations.FindMember(ctx, conversationID, userID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrNotConversationMember.Wrap(err)
		}
		return nil, err
	}
	if !member.IsCurrent() {
		return nil, errcode.ErrNotConversationMember
	}

	forward := afterSeq != nil
	if afterSeq == nil && beforeSeq == nil {
		initial := conversation.NextSeq
		beforeSeq = &initial
	}
	rows, err := s.messages.ListMessages(ctx, conversationID, member.JoinedSeq, afterSeq, beforeSeq, limit+1)
	if err != nil {
		return nil, err
	}
	hasMore := len(rows) > limit
	if hasMore {
		rows = rows[:limit]
	}
	if !forward {
		for left, right := 0, len(rows)-1; left < right; left, right = left+1, right-1 {
			rows[left], rows[right] = rows[right], rows[left]
		}
	}
	nextSeq := member.JoinedSeq
	if forward && len(rows) > 0 {
		nextSeq = rows[len(rows)-1].Seq
	} else if !forward && len(rows) > 0 {
		nextSeq = rows[0].Seq
	} else if afterSeq != nil {
		nextSeq = *afterSeq
	} else if beforeSeq != nil {
		nextSeq = *beforeSeq - 1
	}
	messagePointers := make([]*model.Message, 0, len(rows))
	for index := range rows {
		messagePointers = append(messagePointers, &rows[index])
	}
	if err := attachMessageMetadata(ctx, s.attachments, messagePointers); err != nil {
		return nil, err
	}
	return &MessageHistoryPage{Items: rows, HasMore: hasMore, NextSeq: nextSeq}, nil
}

// GetVisible 按消息 ID 读取权威消息，并再次校验目标用户当前成员身份与 joined_seq 可见边界。
func (s *MessageService) GetVisible(ctx context.Context, userID, messageID uint64) (*model.Message, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	message, err := s.messages.FindByID(ctx, messageID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrMessageNotFound.Wrap(err)
		}
		return nil, err
	}
	member, err := s.conversations.FindMember(ctx, message.ConversationID, userID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrNotConversationMember.Wrap(err)
		}
		return nil, err
	}
	if !member.IsCurrent() || message.Seq <= member.JoinedSeq {
		return nil, errcode.ErrNotConversationMember
	}
	if err := attachMessageMetadata(ctx, s.attachments, []*model.Message{message}); err != nil {
		return nil, err
	}
	return message, nil
}

// GetForDispatch 读取消费者分发所需的权威消息与当前有效成员，不在 Kafka 事件中信任接收人列表。
func (s *MessageService) GetForDispatch(ctx context.Context, messageID uint64) (*model.Message, []uint64, error) {
	message, err := s.messages.FindByID(ctx, messageID)
	if err != nil {
		return nil, nil, err
	}
	recipients, err := s.conversations.ListCurrentMemberIDs(ctx, message.ConversationID)
	if err != nil {
		return nil, nil, err
	}
	if err := attachMessageMetadata(ctx, s.attachments, []*model.Message{message}); err != nil {
		return nil, nil, err
	}
	return message, recipients, nil
}

// Ack 单调推进当前用户已送达或已读游标；read 同时保证 read <= delivered 的数据库约束。
func (s *MessageService) Ack(ctx context.Context, userID, conversationID uint64, throughSeq int64, read bool) (*AckResult, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if conversationID == 0 || throughSeq < 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("conversation_id 与 through_seq 超出允许范围"))
	}
	var result *AckResult
	err := s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		conversation, err := s.conversations.LockConversationForUpdate(txCtx, conversationID)
		if err != nil {
			if errors.Is(err, repository.ErrNotFound) {
				return errcode.ErrConversationNotFound.Wrap(err)
			}
			return err
		}
		member, err := s.conversations.FindMember(txCtx, conversationID, userID)
		if err != nil {
			if errors.Is(err, repository.ErrNotFound) {
				return errcode.ErrNotConversationMember.Wrap(err)
			}
			return err
		}
		if !member.IsCurrent() {
			return errcode.ErrNotConversationMember
		}
		lastVisible := conversation.NextSeq - 1
		if throughSeq > lastVisible {
			return errcode.ErrInvalidParams.Wrap(errors.New("through_seq 超过会话当前可见序号"))
		}
		delivered := member.LastDeliveredSeq
		readSeq := member.LastReadSeq
		if throughSeq > delivered {
			delivered = throughSeq
		}
		if read && throughSeq > readSeq {
			readSeq = throughSeq
		}
		if readSeq > delivered {
			delivered = readSeq
		}
		if delivered != member.LastDeliveredSeq || readSeq != member.LastReadSeq {
			if err := s.conversations.UpdateCursors(txCtx, conversationID, userID, delivered, readSeq, s.now().UTC()); err != nil {
				if errors.Is(err, repository.ErrNotFound) {
					return errcode.ErrNotConversationMember.Wrap(err)
				}
				return err
			}
		}
		recipients, err := s.conversations.ListCurrentMemberIDs(txCtx, conversationID)
		if err != nil {
			return err
		}
		result = &AckResult{
			ConversationID: conversationID, ActorID: userID, DeliveredSeq: delivered,
			ReadSeq: readSeq, RecipientIDs: recipients,
		}
		return nil
	})
	if err != nil {
		return nil, err
	}
	return result, nil
}

func normalizeTextContent(raw model.JSON) (model.JSON, error) {
	if len(raw) == 0 || !json.Valid(raw) {
		return nil, errcode.ErrMessagePayload.Wrap(errors.New("消息内容必须是 JSON 对象"))
	}
	decoder := json.NewDecoder(bytes.NewReader(raw))
	decoder.DisallowUnknownFields()
	var payload struct {
		Text string `json:"text"`
	}
	if err := decoder.Decode(&payload); err != nil {
		return nil, errcode.ErrMessagePayload.Wrap(err)
	}
	if err := ensureJSONEOF(decoder); err != nil {
		return nil, errcode.ErrMessagePayload.Wrap(err)
	}
	if strings.TrimSpace(payload.Text) == "" {
		return nil, errcode.ErrMessagePayload.Wrap(errors.New("文本消息不能为空"))
	}
	if len(payload.Text) > MaxTextMessageBytes {
		return nil, errcode.ErrMessageTooLarge
	}
	normalized, err := json.Marshal(struct {
		Text string `json:"text"`
	}{Text: payload.Text})
	if err != nil {
		return nil, err
	}
	return model.JSON(normalized), nil
}

func ensureJSONEOF(decoder *json.Decoder) error {
	var extra any
	if err := decoder.Decode(&extra); !errors.Is(err, io.EOF) {
		if err == nil {
			return errors.New("消息内容只能包含一个 JSON 对象")
		}
		return err
	}
	return nil
}

func normalizeAttachmentContent(raw model.JSON) (model.JSON, uint64, error) {
	if len(raw) == 0 || !json.Valid(raw) {
		return nil, 0, errcode.ErrMessagePayload.Wrap(errors.New("附件消息内容必须是 JSON 对象"))
	}
	decoder := json.NewDecoder(bytes.NewReader(raw))
	decoder.DisallowUnknownFields()
	var payload struct {
		AttachmentID string `json:"attachment_id"`
	}
	if err := decoder.Decode(&payload); err != nil || ensureJSONEOF(decoder) != nil {
		return nil, 0, errcode.ErrMessagePayload.Wrap(errors.New("附件消息只允许 attachment_id 字段"))
	}
	id, err := strconv.ParseUint(payload.AttachmentID, 10, 64)
	if err != nil || id == 0 || strconv.FormatUint(id, 10) != payload.AttachmentID {
		return nil, 0, errcode.ErrMessagePayload.Wrap(errors.New("attachment_id 必须是规范正整数字符串"))
	}
	encoded, _ := json.Marshal(struct {
		AttachmentID string `json:"attachment_id"`
	}{AttachmentID: payload.AttachmentID})
	return model.JSON(encoded), id, nil
}

func sameJSONContent(left, right model.JSON) bool {
	var leftValue any
	var rightValue any
	return json.Unmarshal(left, &leftValue) == nil &&
		json.Unmarshal(right, &rightValue) == nil &&
		reflect.DeepEqual(leftValue, rightValue)
}
