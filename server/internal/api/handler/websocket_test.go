package handler

import (
	"context"
	"errors"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/gin-gonic/gin"
	"github.com/gorilla/websocket"

	"goim/internal/im"
	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/errcode"
)

type wsTestState struct {
	mu        sync.Mutex
	nextID    uint64
	messages  []model.Message
	nextSeq   int64
	outboxCnt int
}

type wsMessageStore struct{ state *wsTestState }

func (s *wsMessageStore) FindBySenderClientID(_ context.Context, senderID uint64, clientMsgID string) (*model.Message, error) {
	s.state.mu.Lock()
	defer s.state.mu.Unlock()
	for _, message := range s.state.messages {
		if message.SenderID == senderID && message.ClientMsgID == clientMsgID {
			copied := message
			return &copied, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (s *wsMessageStore) FindByID(_ context.Context, id uint64) (*model.Message, error) {
	s.state.mu.Lock()
	defer s.state.mu.Unlock()
	for _, message := range s.state.messages {
		if message.ID == id {
			copied := message
			return &copied, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (s *wsMessageStore) Create(_ context.Context, message *model.Message) error {
	s.state.mu.Lock()
	defer s.state.mu.Unlock()
	s.state.nextID++
	message.ID = s.state.nextID
	s.state.messages = append(s.state.messages, *message)
	return nil
}

func (s *wsMessageStore) CreateOutbox(context.Context, *model.MessageOutbox) error {
	s.state.mu.Lock()
	defer s.state.mu.Unlock()
	s.state.outboxCnt++
	return nil
}

func (s *wsMessageStore) ListMessages(context.Context, uint64, int64, *int64, *int64, int) ([]model.Message, error) {
	return []model.Message{}, nil
}

type wsConversationStore struct{ state *wsTestState }

func (s *wsConversationStore) FindDirect(context.Context, uint64, uint64) (*model.Conversation, error) {
	return &model.Conversation{ID: 1, Type: model.ConversationTypeDirect, NextSeq: 1}, nil
}
func (s *wsConversationStore) CreateConversation(context.Context, *model.Conversation) error {
	return errors.New("not used")
}
func (s *wsConversationStore) CreateDirectPair(context.Context, *model.DirectPair) error {
	return errors.New("not used")
}
func (s *wsConversationStore) CreateMember(context.Context, *model.ConversationMember) error {
	return errors.New("not used")
}
func (s *wsConversationStore) FindMember(_ context.Context, _ uint64, userID uint64) (*model.ConversationMember, error) {
	if userID != 10 && userID != 20 {
		return nil, repository.ErrNotFound
	}
	return &model.ConversationMember{ConversationID: 1, UserID: userID}, nil
}
func (s *wsConversationStore) FindConversationByID(context.Context, uint64) (*model.Conversation, error) {
	return &model.Conversation{ID: 1, Type: model.ConversationTypeDirect}, nil
}
func (s *wsConversationStore) LockConversationForUpdate(context.Context, uint64) (*model.Conversation, error) {
	s.state.mu.Lock()
	defer s.state.mu.Unlock()
	return &model.Conversation{ID: 1, Type: model.ConversationTypeDirect, NextSeq: s.state.nextSeq}, nil
}
func (s *wsConversationStore) AdvanceConversation(_ context.Context, _ uint64, nextSeq int64, _ uint64, _ time.Time) error {
	s.state.mu.Lock()
	defer s.state.mu.Unlock()
	s.state.nextSeq = nextSeq
	return nil
}
func (s *wsConversationStore) ListCurrentMemberIDs(context.Context, uint64) ([]uint64, error) {
	return []uint64{10, 20}, nil
}
func (s *wsConversationStore) FindDirectPeerID(_ context.Context, _, userID uint64) (uint64, error) {
	if userID == 10 {
		return 20, nil
	}
	return 10, nil
}
func (s *wsConversationStore) ListAccessible(context.Context, uint64) ([]repository.ConversationSummary, error) {
	return nil, nil
}
func (s *wsConversationStore) UpdateCursors(context.Context, uint64, uint64, int64, int64, time.Time) error {
	return nil
}

type wsFriendStore struct{}

func (wsFriendStore) CreateRequest(context.Context, *model.FriendRequest) error { return nil }
func (wsFriendStore) FindRequestForUpdate(context.Context, uint64) (*model.FriendRequest, error) {
	return nil, repository.ErrNotFound
}
func (wsFriendStore) UpdateRequestStatus(context.Context, uint64, int8, time.Time) error {
	return nil
}
func (wsFriendStore) ListRequests(context.Context, uint64, bool, *int8, int, int) ([]repository.FriendRequestDetails, int64, error) {
	return nil, 0, nil
}
func (wsFriendStore) AreFriends(context.Context, uint64, uint64) (bool, error) { return true, nil }
func (wsFriendStore) CreateFriendship(context.Context, *model.Friendship) error {
	return nil
}
func (wsFriendStore) DeleteFriendship(context.Context, uint64, uint64) error { return nil }
func (wsFriendStore) ListFriends(context.Context, uint64, int, int) ([]model.User, int64, error) {
	return nil, 0, nil
}

type wsTransactor struct{}

func (wsTransactor) WithinTransaction(ctx context.Context, fn func(context.Context) error) error {
	return fn(ctx)
}

type wsTokenAuth struct{}

func (wsTokenAuth) Authenticate(_ context.Context, token string) (service.Principal, error) {
	switch token {
	case "alice-token":
		return service.Principal{UserID: 10, SessionID: 100}, nil
	case "bob-token":
		return service.Principal{UserID: 20, SessionID: 200}, nil
	default:
		return service.Principal{}, errcode.ErrTokenInvalid
	}
}

func dialTestWebSocket(t *testing.T, serverURL, token string) *websocket.Conn {
	t.Helper()
	url := "ws" + strings.TrimPrefix(serverURL, "http") + "/ws"
	headers := http.Header{"Authorization": []string{"Bearer " + token}}
	conn, response, err := websocket.DefaultDialer.Dial(url, headers)
	if err != nil {
		if response != nil {
			t.Fatalf("dial websocket: %v (HTTP %d)", err, response.StatusCode)
		}
		t.Fatalf("dial websocket: %v", err)
	}
	return conn
}

func readTestFrame(t *testing.T, conn *websocket.Conn) map[string]any {
	t.Helper()
	_ = conn.SetReadDeadline(time.Now().Add(3 * time.Second))
	var frame map[string]any
	if err := conn.ReadJSON(&frame); err != nil {
		t.Fatalf("读取 WebSocket 帧失败: %v", err)
	}
	return frame
}

func TestWebSocketSendAuthReadyAcceptedAndLocalPush(t *testing.T) {
	gin.SetMode(gin.TestMode)
	state := &wsTestState{nextSeq: 1}
	messages := service.NewMessageService(&wsMessageStore{state}, &wsConversationStore{state}, wsFriendStore{}, wsTransactor{})
	hub := im.NewHub()
	wsHandler := NewWebSocketHandler(hub, wsTokenAuth{}, messages, "node-test", nil, nil)
	engine := gin.New()
	engine.GET("/ws", wsHandler.Handle)
	server := httptest.NewServer(engine)
	defer server.Close()

	alice := dialTestWebSocket(t, server.URL, "alice-token")
	defer alice.Close()
	bob := dialTestWebSocket(t, server.URL, "bob-token")
	defer bob.Close()
	aliceReady := readTestFrame(t, alice)
	bobReady := readTestFrame(t, bob)
	if aliceReady["type"] != "auth.ready" || bobReady["type"] != "auth.ready" {
		t.Fatalf("缺少 auth.ready: alice=%v bob=%v", aliceReady, bobReady)
	}
	if aliceReady["data"].(map[string]any)["node_id"] != "node-test" {
		t.Fatalf("auth.ready 未返回真实 node_id: %v", aliceReady)
	}

	payload := map[string]any{
		"client_msg_id":   "550e8400-e29b-41d4-a716-446655440000",
		"conversation_id": "1", "msg_type": "text", "content": map[string]any{"text": "你好"},
	}
	if err := alice.WriteJSON(map[string]any{
		"v": 1, "type": "message.send", "request_id": "r1", "data": payload,
	}); err != nil {
		t.Fatalf("发送消息帧失败: %v", err)
	}
	accepted := readTestFrame(t, alice)
	if accepted["type"] != "message.accepted" || accepted["request_id"] != "r1" {
		t.Fatalf("未收到对应 accepted: %v", accepted)
	}
	acceptedData := accepted["data"].(map[string]any)
	if acceptedData["seq"] != "1" || acceptedData["message_id"] == "" {
		t.Fatalf("accepted 序号或消息 ID 不正确: %v", acceptedData)
	}
	push := readTestFrame(t, bob)
	if push["type"] != "message.push" {
		t.Fatalf("接收方未收到实时消息: %v", push)
	}
	pushData := push["data"].(map[string]any)
	if pushData["seq"] != "1" || pushData["content"].(map[string]any)["text"] != "你好" {
		t.Fatalf("实时消息内容不正确: %v", pushData)
	}

	if err := alice.WriteJSON(map[string]any{
		"v": 1, "type": "message.send", "request_id": "r2", "data": payload,
	}); err != nil {
		t.Fatalf("重复发送消息帧失败: %v", err)
	}
	duplicate := readTestFrame(t, alice)["data"].(map[string]any)
	if duplicate["message_id"] != acceptedData["message_id"] || duplicate["seq"] != "1" {
		t.Fatalf("幂等重试返回了不同消息: %v", duplicate)
	}
	_ = readTestFrame(t, bob)
	if len(state.messages) != 1 || state.outboxCnt != 1 {
		t.Fatalf("重复发送产生了重复事实: messages=%d outbox=%d", len(state.messages), state.outboxCnt)
	}

	if err := alice.WriteJSON(map[string]any{
		"v": 1, "type": "message.send", "request_id": "r3",
		"data": map[string]any{"client_msg_id": "bad", "conversation_id": "1", "msg_type": "text", "content": map[string]any{"text": "x"}},
	}); err != nil {
		t.Fatalf("发送无效消息帧失败: %v", err)
	}
	protocolError := readTestFrame(t, alice)
	if protocolError["type"] != "error" || protocolError["request_id"] != "r3" {
		t.Fatalf("无效消息应返回关联 error: %v", protocolError)
	}

	if err := alice.WriteJSON(map[string]any{
		"v": 1, "type": "message.delivered", "request_id": "ack1",
		"data": map[string]any{"conversation_id": "1", "through_seq": "1"},
	}); err != nil {
		t.Fatalf("发送 delivered ACK 失败: %v", err)
	}
	aliceReceipt := readTestFrame(t, alice)
	bobReceipt := readTestFrame(t, bob)
	if aliceReceipt["type"] != "receipt.changed" || bobReceipt["type"] != "receipt.changed" {
		t.Fatalf("ACK 后成员未收到 receipt.changed: alice=%v bob=%v", aliceReceipt, bobReceipt)
	}
	receiptData := bobReceipt["data"].(map[string]any)
	if receiptData["delivered_seq"] != "1" || receiptData["read_seq"] != "0" || receiptData["user_id"] != "10" {
		t.Fatalf("receipt.changed 数据不正确: %v", receiptData)
	}
}

func TestWebSocketRejectsMissingOrInvalidToken(t *testing.T) {
	gin.SetMode(gin.TestMode)
	state := &wsTestState{nextSeq: 1}
	messages := service.NewMessageService(&wsMessageStore{state}, &wsConversationStore{state}, wsFriendStore{}, wsTransactor{})
	wsHandler := NewWebSocketHandler(im.NewHub(), wsTokenAuth{}, messages, "node-test", nil, nil)
	engine := gin.New()
	engine.GET("/ws", wsHandler.Handle)
	server := httptest.NewServer(engine)
	defer server.Close()

	url := "ws" + strings.TrimPrefix(server.URL, "http") + "/ws"
	for _, header := range []http.Header{nil, {"Authorization": []string{"Bearer invalid"}}} {
		conn, response, err := websocket.DefaultDialer.Dial(url, header)
		if err == nil {
			conn.Close()
			t.Fatal("无效认证不应升级 WebSocket")
		}
		if response == nil || response.StatusCode != http.StatusUnauthorized {
			t.Fatalf("无效认证应返回 401，实际 response=%v err=%v", response, err)
		}
		response.Body.Close()
	}
}
