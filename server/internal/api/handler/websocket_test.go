package handler

import (
	"context"
	"errors"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"github.com/alicebob/miniredis/v2"
	"github.com/gin-gonic/gin"
	"github.com/gorilla/websocket"
	goredis "github.com/redis/go-redis/v9"

	"goim/internal/im"
	redisstore "goim/internal/infrastructure/redis"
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
		return service.Principal{UserID: 10, SessionID: 100, ExpiresAt: time.Now().Add(time.Hour)}, nil
	case "bob-token":
		return service.Principal{UserID: 20, SessionID: 200, ExpiresAt: time.Now().Add(time.Hour)}, nil
	default:
		return service.Principal{}, errcode.ErrTokenInvalid
	}
}

type wsLifecycleAuth struct {
	expiresAt time.Time
	revoked   atomic.Bool
}

func (a *wsLifecycleAuth) Authenticate(context.Context, string) (service.Principal, error) {
	if a.revoked.Load() {
		return service.Principal{}, errcode.ErrSessionRevoked
	}
	if !a.expiresAt.After(time.Now()) {
		return service.Principal{}, errcode.ErrTokenExpired
	}
	return service.Principal{UserID: 10, SessionID: 100, ExpiresAt: a.expiresAt}, nil
}

func startLifecycleTestServer(t *testing.T, auth *wsLifecycleAuth, hub *im.Hub, router *im.Router, interval time.Duration) (*httptest.Server, *wsTestState) {
	t.Helper()
	gin.SetMode(gin.TestMode)
	state := &wsTestState{nextSeq: 1}
	messages := service.NewMessageService(&wsMessageStore{state}, &wsConversationStore{state}, wsFriendStore{}, wsTransactor{})
	h := NewWebSocketHandler(hub, auth, messages, "node-test", nil, router)
	h.authInterval = interval
	engine := gin.New()
	engine.GET("/ws", h.Handle)
	server := httptest.NewServer(engine)
	t.Cleanup(server.Close)
	return server, state
}

func assertConnectionClosed(t *testing.T, conn *websocket.Conn) {
	t.Helper()
	_ = conn.SetReadDeadline(time.Now().Add(3 * time.Second))
	if _, _, err := conn.ReadMessage(); err == nil {
		t.Fatal("无效连接仍可收到业务消息")
	} else if timeout, ok := err.(interface{ Timeout() bool }); ok && timeout.Timeout() {
		t.Fatal("无效连接未在截止时间内关闭")
	}
}

func sendLifecycleTestMessage(t *testing.T, conn *websocket.Conn) {
	t.Helper()
	if err := conn.WriteJSON(map[string]any{"v": 1, "type": "message.send", "request_id": "r1", "data": map[string]any{
		"client_msg_id": "550e8400-e29b-41d4-a716-446655440000", "conversation_id": "1", "msg_type": "text", "content": map[string]any{"text": "test"},
	}}); err != nil {
		t.Fatalf("发送测试帧失败: %v", err)
	}
}

func assertNoMessageCommitted(t *testing.T, state *wsTestState) {
	t.Helper()
	state.mu.Lock()
	defer state.mu.Unlock()
	if len(state.messages) != 0 || state.outboxCnt != 0 {
		t.Fatal("无效连接不应写入消息或 Outbox")
	}
}

func TestWebSocketClosesIdleConnectionAtExpiry(t *testing.T) {
	auth := &wsLifecycleAuth{expiresAt: time.Now().Add(500 * time.Millisecond)}
	server, _ := startLifecycleTestServer(t, auth, im.NewHub(), nil, time.Hour)
	conn := dialTestWebSocket(t, server.URL, "alice-token")
	defer conn.Close()
	_ = readTestFrame(t, conn)
	assertConnectionClosed(t, conn)
}

func TestWebSocketRechecksRevokedSessionBeforeWriting(t *testing.T) {
	auth := &wsLifecycleAuth{expiresAt: time.Now().Add(time.Hour)}
	server, state := startLifecycleTestServer(t, auth, im.NewHub(), nil, time.Hour)
	conn := dialTestWebSocket(t, server.URL, "alice-token")
	defer conn.Close()
	_ = readTestFrame(t, conn)
	auth.revoked.Store(true)
	sendLifecycleTestMessage(t, conn)
	assertConnectionClosed(t, conn)
	assertNoMessageCommitted(t, state)
}

func TestWebSocketClosesRevokedIdleSessionWithoutKick(t *testing.T) {
	auth := &wsLifecycleAuth{expiresAt: time.Now().Add(time.Hour)}
	server, _ := startLifecycleTestServer(t, auth, im.NewHub(), nil, 30*time.Millisecond)
	conn := dialTestWebSocket(t, server.URL, "alice-token")
	defer conn.Close()
	_ = readTestFrame(t, conn)
	auth.revoked.Store(true)
	assertConnectionClosed(t, conn)
}

func TestWebSocketRejectsReplacedRouteWithoutKick(t *testing.T) {
	redisServer := miniredis.RunT(t)
	rdb := goredis.NewClient(&goredis.Options{Addr: redisServer.Addr()})
	t.Cleanup(func() { _ = rdb.Close() })
	store := &redisstore.Client{RDB: rdb}
	hub := im.NewHub()
	router := im.NewRouter(store, hub, "node-test", "instance-test")
	ctx, cancel := context.WithCancel(context.Background())
	if err := router.Start(ctx); err != nil {
		cancel()
		t.Fatal(err)
	}
	t.Cleanup(func() { cancel(); router.Wait() })
	auth := &wsLifecycleAuth{expiresAt: time.Now().Add(time.Hour)}
	server, state := startLifecycleTestServer(t, auth, hub, router, time.Hour)
	conn := dialTestWebSocket(t, server.URL, "alice-token")
	defer conn.Close()
	_ = readTestFrame(t, conn)
	// 直接替换权威路由，刻意不发布旧连接踢线通知。
	if _, err := store.SetRoute(ctx, "10", redisstore.Route{NodeID: "other-node", ConnID: "new-conn", SessionID: "101"}, time.Minute); err != nil {
		t.Fatal(err)
	}
	sendLifecycleTestMessage(t, conn)
	assertConnectionClosed(t, conn)
	assertNoMessageCommitted(t, state)
	hub.Wait()
	route, err := store.GetRoute(ctx, "10")
	if err != nil || route == nil || route.ConnID != "new-conn" {
		t.Fatalf("旧连接断开误删新路由: route=%+v err=%v", route, err)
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
