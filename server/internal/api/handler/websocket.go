package handler

import (
	"context"
	"encoding/json"
	"errors"
	"net/http"
	"net/url"
	"strconv"
	"strings"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/google/uuid"
	"github.com/gorilla/websocket"
	"go.uber.org/zap"

	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/im"
	redisstore "goim/internal/infrastructure/redis"
	"goim/internal/model"
	"goim/internal/service"
	"goim/pkg/errcode"
	"goim/pkg/logger"
)

const (
	maxWebSocketMessageBytes = 32 * 1024
	maxRequestIDLength       = 64
	connectionAuthInterval   = 30 * time.Second
	connectionAuthTimeout    = 3 * time.Second
)

// TokenAuthenticator 验证 WebSocket 握手使用的 access token。
type TokenAuthenticator interface {
	Authenticate(ctx context.Context, accessToken string) (service.Principal, error)
}

// SendRateLimiter 限制单个用户每秒的消息发送次数，具体实现可接入 Redis。
type SendRateLimiter interface {
	Allow(ctx context.Context, key string, limit int, window time.Duration) (bool, error)
}

// WebSocketHandler 处理 /ws 握手、读取业务帧并把已提交消息投递给本节点在线成员。
type WebSocketHandler struct {
	hub           *im.Hub
	authenticator TokenAuthenticator
	messages      *service.MessageService
	nodeID        string
	limiter       SendRateLimiter
	router        *im.Router
	upgrader      websocket.Upgrader
	authInterval  time.Duration
}

// NewWebSocketHandler 创建实时协议处理器。
func NewWebSocketHandler(hub *im.Hub, authenticator TokenAuthenticator, messages *service.MessageService, nodeID string, limiter SendRateLimiter, router *im.Router) *WebSocketHandler {
	return &WebSocketHandler{
		hub: hub, authenticator: authenticator, messages: messages, nodeID: nodeID, limiter: limiter, router: router,
		authInterval: connectionAuthInterval,
		upgrader: websocket.Upgrader{
			ReadBufferSize:  4096,
			WriteBufferSize: 4096,
			CheckOrigin:     sameOriginOrNative,
		},
	}
}

func sameOriginOrNative(request *http.Request) bool {
	origin := request.Header.Get("Origin")
	if origin == "" {
		return true
	}
	parsed, err := url.Parse(origin)
	return err == nil && strings.EqualFold(parsed.Host, request.Host)
}

type clientEnvelope struct {
	Version   int             `json:"v"`
	Type      string          `json:"type"`
	RequestID string          `json:"request_id"`
	Data      json.RawMessage `json:"data"`
}

type serverEnvelope struct {
	Version   int    `json:"v"`
	Type      string `json:"type"`
	RequestID string `json:"request_id,omitempty"`
	Data      any    `json:"data"`
}

type messageSendPayload struct {
	ClientMsgID    string     `json:"client_msg_id"`
	ConversationID string     `json:"conversation_id"`
	MsgType        string     `json:"msg_type"`
	Content        model.JSON `json:"content"`
}

type messageAckPayload struct {
	ConversationID string `json:"conversation_id"`
	ThroughSeq     string `json:"through_seq"`
}

// Handle 校验 Bearer JWT 后升级 WebSocket；认证失败仍返回统一 HTTP JSON 错误。
func (h *WebSocketHandler) Handle(c *gin.Context) {
	token, ok := middleware.BearerToken(c.GetHeader("Authorization"))
	if !ok || h.authenticator == nil {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	principal, err := h.authenticator.Authenticate(c.Request.Context(), token)
	if err != nil {
		response.Fail(c, err)
		return
	}
	if !principal.ExpiresAt.After(time.Now()) {
		response.Fail(c, errcode.ErrTokenExpired)
		return
	}
	conn, err := h.upgrader.Upgrade(c.Writer, c.Request, nil)
	if err != nil {
		return
	}

	client := im.NewClient(h.hub, principal.UserID, uuid.NewString(), conn)
	connCtx, cancelConnection := context.WithDeadline(c.Request.Context(), principal.ExpiresAt)
	defer cancelConnection()
	if h.router != nil {
		if err := h.router.Connect(connCtx, principal.UserID, principal.SessionID, client); err != nil {
			logger.L().Warn("register realtime route failed", zap.String("request_id", c.GetString("request_id")), zap.Error(err))
			_ = conn.WriteControl(websocket.CloseMessage,
				websocket.FormatCloseMessage(websocket.CloseTryAgainLater, "route unavailable"),
				time.Now().Add(time.Second))
			_ = conn.Close()
			return
		}
	} else {
		h.hub.Register(client)
	}
	defer h.hub.Unregister(client)
	defer client.Close()
	if h.router != nil {
		defer h.router.Disconnect(context.Background(), principal.UserID, client)
		go h.router.RunClientHeartbeat(connCtx, principal.UserID, client)
	}
	go client.WritePump()
	// 到期时关闭底层连接以唤醒阻塞的读协程；周期复验覆盖空闲连接与漏通知场景。
	authDone := make(chan struct{})
	go func() {
		defer close(authDone)
		h.monitorConnectionAuth(connCtx, cancelConnection, conn, client, token, principal)
	}()
	defer func() {
		cancelConnection()
		<-authDone
	}()

	h.enqueue(client, "auth.ready", "", map[string]any{
		"uid":         strconv.FormatUint(principal.UserID, 10),
		"node_id":     h.nodeID,
		"conn_id":     client.ConnID(),
		"server_time": time.Now().UTC().Format(time.RFC3339Nano),
	})
	h.readLoop(connCtx, conn, client, token, principal)
}

func (h *WebSocketHandler) validateConnection(ctx context.Context, client *im.Client, token string, principal service.Principal) bool {
	checkCtx, cancel := context.WithTimeout(ctx, connectionAuthTimeout)
	defer cancel()
	if checkCtx.Err() != nil {
		return false
	}
	current, err := h.authenticator.Authenticate(checkCtx, token)
	if err != nil || current.UserID != principal.UserID || current.SessionID != principal.SessionID ||
		!current.ExpiresAt.After(time.Now()) {
		return false
	}
	if h.router != nil {
		owned, err := h.router.OwnsConnection(checkCtx, principal.UserID, principal.SessionID, client)
		if err != nil || !owned {
			return false
		}
	}
	return checkCtx.Err() == nil
}

func (h *WebSocketHandler) monitorConnectionAuth(ctx context.Context, cancel context.CancelFunc, conn *websocket.Conn, client *im.Client, token string, principal service.Principal) {
	ticker := time.NewTicker(h.authInterval)
	defer ticker.Stop()
	defer client.Close()
	defer conn.Close()
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			if !h.validateConnection(ctx, client, token, principal) {
				cancel()
				return
			}
		}
	}
}

func (h *WebSocketHandler) readLoop(ctx context.Context, conn *websocket.Conn, client *im.Client, token string, principal service.Principal) {
	conn.SetReadLimit(maxWebSocketMessageBytes)
	_ = conn.SetReadDeadline(time.Now().Add(65 * time.Second))
	conn.SetPongHandler(func(string) error {
		return conn.SetReadDeadline(time.Now().Add(65 * time.Second))
	})
	for {
		messageType, payload, err := conn.ReadMessage()
		if err != nil {
			return
		}
		if messageType != websocket.TextMessage {
			h.writeProtocolError(client, "", errcode.ErrInvalidParams)
			continue
		}
		var envelope clientEnvelope
		if err := json.Unmarshal(payload, &envelope); err != nil ||
			envelope.Version != im.ProtocolVersion ||
			len(envelope.RequestID) > maxRequestIDLength ||
			strings.TrimSpace(envelope.Type) == "" {
			h.writeProtocolError(client, envelope.RequestID, errcode.ErrInvalidParams)
			continue
		}
		// 业务帧逐次复验，防止会话吊销、用户禁用或路由被替换后仍执行写操作。
		if !h.validateConnection(ctx, client, token, principal) {
			return
		}
		switch envelope.Type {
		case "message.send":
			h.handleMessageSend(ctx, client, principal.UserID, envelope)
		case "message.delivered":
			h.handleMessageAck(ctx, client, principal.UserID, envelope, false)
		case "message.read":
			h.handleMessageAck(ctx, client, principal.UserID, envelope, true)
		default:
			h.writeProtocolError(client, envelope.RequestID, errcode.ErrInvalidParams)
		}
	}
}

func (h *WebSocketHandler) handleMessageAck(connCtx context.Context, client *im.Client, userID uint64, envelope clientEnvelope, read bool) {
	var payload messageAckPayload
	if err := json.Unmarshal(envelope.Data, &payload); err != nil {
		h.writeProtocolError(client, envelope.RequestID, errcode.ErrInvalidParams.Wrap(err))
		return
	}
	conversationID, err := strconv.ParseUint(payload.ConversationID, 10, 64)
	if err != nil || conversationID == 0 {
		h.writeProtocolError(client, envelope.RequestID, errcode.ErrInvalidParams)
		return
	}
	throughSeq, err := strconv.ParseInt(payload.ThroughSeq, 10, 64)
	if err != nil || throughSeq < 0 {
		h.writeProtocolError(client, envelope.RequestID, errcode.ErrInvalidParams)
		return
	}
	ctx, cancel := context.WithTimeout(connCtx, 5*time.Second)
	defer cancel()
	result, err := h.messages.Ack(ctx, userID, conversationID, throughSeq, read)
	if err != nil {
		h.writeProtocolError(client, envelope.RequestID, err)
		return
	}
	notification := redisstore.Notification{
		Type: "receipt.changed", ConversationID: payload.ConversationID,
		ActorID:      strconv.FormatUint(result.ActorID, 10),
		DeliveredSeq: strconv.FormatInt(result.DeliveredSeq, 10),
		ReadSeq:      strconv.FormatInt(result.ReadSeq, 10),
	}
	if h.router != nil {
		if err := h.router.PublishReceipt(ctx, result.RecipientIDs, notification); err != nil {
			logger.L().Warn("publish receipt notification failed",
				zap.Uint64("conversation_id", result.ConversationID),
				zap.Error(err),
			)
		}
	} else {
		receipt := map[string]any{
			"conversation_id": payload.ConversationID,
			"user_id":         notification.ActorID,
			"delivered_seq":   notification.DeliveredSeq,
			"read_seq":        notification.ReadSeq,
		}
		for _, recipientID := range result.RecipientIDs {
			h.hub.SendJSON(recipientID, serverEnvelope{Version: im.ProtocolVersion, Type: "receipt.changed", Data: receipt})
		}
	}
}

func (h *WebSocketHandler) handleMessageSend(connCtx context.Context, client *im.Client, userID uint64, envelope clientEnvelope) {
	ctx, cancel := context.WithTimeout(connCtx, 10*time.Second)
	defer cancel()
	if h.limiter != nil {
		allowed, err := h.limiter.Allow(ctx, "im:rate:"+strconv.FormatUint(userID, 10)+":send", 20, time.Second)
		if err != nil {
			logger.L().Warn("message send rate limiter failed",
				zap.String("request_id", envelope.RequestID),
				zap.Uint64("user_id", userID),
				zap.Error(err),
			)
		} else if !allowed {
			h.writeProtocolError(client, envelope.RequestID, errcode.ErrRateLimited)
			return
		}
	}
	var payload messageSendPayload
	if err := json.Unmarshal(envelope.Data, &payload); err != nil {
		h.writeProtocolError(client, envelope.RequestID, errcode.ErrMessagePayload.Wrap(err))
		return
	}
	conversationID, err := strconv.ParseUint(payload.ConversationID, 10, 64)
	if err != nil || conversationID == 0 {
		h.writeProtocolError(client, envelope.RequestID, errcode.ErrInvalidParams)
		return
	}
	msgType := int8(0)
	switch payload.MsgType {
	case "text":
		msgType = model.MessageTypeText
	case "image":
		msgType = model.MessageTypeImage
	case "file":
		msgType = model.MessageTypeFile
	default:
		h.writeProtocolError(client, envelope.RequestID, errcode.ErrMessagePayload)
		return
	}
	result, err := h.messages.Send(ctx, userID, service.MessageSendInput{
		ClientMsgID: payload.ClientMsgID, ConversationID: conversationID,
		MsgType: msgType, Content: payload.Content,
	})
	if err != nil {
		h.writeProtocolError(client, envelope.RequestID, err)
		return
	}
	message := result.Message
	h.enqueue(client, "message.accepted", envelope.RequestID, map[string]any{
		"client_msg_id":   message.ClientMsgID,
		"conversation_id": strconv.FormatUint(message.ConversationID, 10),
		"message_id":      strconv.FormatUint(message.ID, 10),
		"seq":             strconv.FormatInt(message.Seq, 10),
		"created_at":      message.CreatedAt.UTC().Format(time.RFC3339Nano),
	})
	if h.router == nil {
		// 仅用于不启动 Redis/Kafka 的 M3 单元测试；生产装配始终注入 Router，统一走 Outbox → Kafka 路径。
		push := mapper.ToMessageResponse(*message)
		for _, recipientID := range result.RecipientIDs {
			if recipientID == userID {
				continue
			}
			h.hub.SendJSON(recipientID, serverEnvelope{
				Version: im.ProtocolVersion, Type: "message.push", Data: push,
			})
		}
	}
}

// EncodeNotification 在目标节点按通知中的 message_id 读取权威消息，并重新校验成员可见边界后构造推送帧。
func (h *WebSocketHandler) EncodeNotification(ctx context.Context, notification redisstore.Notification) []byte {
	if notification.Type == "receipt.changed" {
		payload, err := json.Marshal(serverEnvelope{
			Version: im.ProtocolVersion,
			Type:    "receipt.changed",
			Data: map[string]any{
				"conversation_id": notification.ConversationID,
				"user_id":         notification.ActorID,
				"delivered_seq":   notification.DeliveredSeq,
				"read_seq":        notification.ReadSeq,
			},
		})
		if err != nil {
			return nil
		}
		return payload
	}
	userID, userErr := strconv.ParseUint(notification.UserID, 10, 64)
	messageID, messageErr := strconv.ParseUint(notification.MessageID, 10, 64)
	if userErr != nil || messageErr != nil || userID == 0 || messageID == 0 {
		return nil
	}
	message, err := h.messages.GetVisible(ctx, userID, messageID)
	if err != nil {
		return nil
	}
	if strconv.FormatUint(message.ConversationID, 10) != notification.ConversationID ||
		strconv.FormatInt(message.Seq, 10) != notification.Seq {
		return nil
	}
	payload, err := json.Marshal(serverEnvelope{
		Version: im.ProtocolVersion,
		Type:    "message.push",
		Data:    mapper.ToMessageResponse(*message),
	})
	if err != nil {
		return nil
	}
	return payload
}

func (h *WebSocketHandler) enqueue(client *im.Client, messageType, requestID string, data any) {
	payload, err := json.Marshal(serverEnvelope{
		Version: im.ProtocolVersion, Type: messageType, RequestID: requestID, Data: data,
	})
	if err != nil || !client.TrySend(payload) {
		client.Close()
	}
}

func (h *WebSocketHandler) writeProtocolError(client *im.Client, requestID string, err error) {
	code := errcode.CodeInternal
	message := errcode.ErrInternal.Message
	retryable := true
	var appErr *errcode.AppError
	if errors.As(err, &appErr) {
		if appErr.Code == errcode.CodeInternal || appErr.Code == errcode.CodeUnavailable || appErr.Code == errcode.CodeRateLimited {
			code = appErr.Code
			message = appErr.Message
		} else {
			code = appErr.Code
			message = appErr.Message
			retryable = false
		}
	} else if err != nil {
		logger.L().Error("websocket request failed",
			zap.String("request_id", requestID),
			zap.Error(err),
		)
	}
	h.enqueue(client, "error", requestID, map[string]any{
		"code": code, "message": message, "retryable": retryable,
	})
}
