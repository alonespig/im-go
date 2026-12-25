package app_test

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"net"
	"net/http"
	"os"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/alicebob/miniredis/v2"
	mysqldriver "github.com/go-sql-driver/mysql"
	"github.com/gorilla/websocket"
	gormmysql "gorm.io/driver/mysql"
	"gorm.io/gorm"
	gormlogger "gorm.io/gorm/logger"

	"goim/internal/app"
	"goim/pkg/config"
	"goim/pkg/logger"
)

type apiResult struct {
	Code    int             `json:"code"`
	Message string          `json:"message"`
	Data    json.RawMessage `json:"data"`
}

func TestTwoNodesExchangeMessageThroughOutboxKafkaAndRedis(t *testing.T) {
	if err := logger.Init("info", "console", "integration"); err == nil {
		defer func() { _ = logger.Sync() }()
	}
	mysqlDSN := strings.TrimSpace(os.Getenv("GOIM_TEST_MYSQL_DSN"))
	kafkaBrokers := strings.TrimSpace(os.Getenv("GOIM_TEST_KAFKA_BROKERS"))
	if mysqlDSN == "" || kafkaBrokers == "" {
		t.Skip("需要同时设置 GOIM_TEST_MYSQL_DSN 与 GOIM_TEST_KAFKA_BROKERS")
	}
	driverCfg, err := mysqldriver.ParseDSN(mysqlDSN)
	if err != nil {
		t.Fatalf("parse mysql dsn: %v", err)
	}
	if !strings.HasSuffix(driverCfg.DBName, "_test") {
		t.Fatalf("二节点联调只允许使用以 _test 结尾的隔离数据库，实际=%q", driverCfg.DBName)
	}
	driverCfg.ParseTime = true
	driverCfg.Loc = time.UTC
	driverCfg.MultiStatements = true
	db, err := gorm.Open(gormmysql.Open(driverCfg.FormatDSN()), &gorm.Config{Logger: gormlogger.Default.LogMode(gormlogger.Silent)})
	if err != nil {
		t.Fatalf("open test mysql: %v", err)
	}
	sqlDB, _ := db.DB()
	t.Cleanup(func() { _ = sqlDB.Close() })
	schema, err := os.ReadFile(filepath.Join("..", "..", "sql", "init.sql"))
	if err != nil {
		t.Fatalf("read schema: %v", err)
	}
	if err := db.Exec(string(schema)).Error; err != nil {
		t.Fatalf("apply schema: %v", err)
	}

	redisServer := miniredis.RunT(t)
	host, portText, err := net.SplitHostPort(driverCfg.Addr)
	if err != nil {
		t.Fatalf("parse mysql addr: %v", err)
	}
	mysqlPort, _ := strconv.Atoi(portText)
	runID := time.Now().UnixNano()
	groupID := fmt.Sprintf("im-dispatch-test-%d", runID)
	topic := fmt.Sprintf("im.message.created.test-%d", runID)
	makeConfig := func(nodeID string, port int) *config.Config {
		return &config.Config{
			Server: config.ServerConfig{Port: port, Mode: "test", NodeID: nodeID},
			MySQL: config.MySQLConfig{
				Host: host, Port: mysqlPort, Username: driverCfg.User,
				Password: driverCfg.Passwd, Database: driverCfg.DBName,
			},
			Redis: config.RedisConfig{Addr: redisServer.Addr()},
			Kafka: config.KafkaConfig{
				Brokers: strings.Split(kafkaBrokers, ","), Topic: topic, GroupID: groupID,
			},
			Minio: config.MinioConfig{
				Endpoint: "127.0.0.1:9000", AccessKey: "test-only", SecretKey: "test-only", Bucket: "im-files",
			},
			JWT:    config.JWTConfig{Secret: "integration-test-jwt-secret-32-bytes", Expire: time.Hour},
			Logger: config.LoggerConfig{Level: "error", Format: "console"},
		}
	}
	port1, port2 := freePort(t), freePort(t)
	node1, err := app.New(makeConfig("node-01", port1), app.Options{})
	if err != nil {
		t.Fatalf("new node1: %v", err)
	}
	node2, err := app.New(makeConfig("node-02", port2), app.Options{})
	if err != nil {
		_ = node1.Close()
		t.Fatalf("new node2: %v", err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	run1 := make(chan error, 1)
	run2 := make(chan error, 1)
	go func() { run1 <- node1.Run(ctx) }()
	go func() { run2 <- node2.Run(ctx) }()
	defer func() {
		cancel()
		for name, result := range map[string]chan error{"node1": run1, "node2": run2} {
			select {
			case err := <-result:
				if err != nil {
					t.Errorf("%s shutdown: %v", name, err)
				}
			case <-time.After(15 * time.Second):
				t.Errorf("%s 未在 15 秒内停止", name)
			}
		}
	}()
	base1 := fmt.Sprintf("http://127.0.0.1:%d", port1)
	base2 := fmt.Sprintf("http://127.0.0.1:%d", port2)
	waitReady(t, base1)
	waitReady(t, base2)

	prefix := fmt.Sprintf("m4%x", time.Now().UnixNano())
	aliceID := registerUser(t, base1, prefix+"a", "Alice", "correct-horse")
	bobID := registerUser(t, base2, prefix+"b", "Bob", "correct-horse")
	aliceUID, _ := strconv.ParseUint(aliceID, 10, 64)
	bobUID, _ := strconv.ParseUint(bobID, 10, 64)
	t.Cleanup(func() { cleanupM4Users(t, db, aliceUID, bobUID) })
	aliceToken := loginUser(t, base1, prefix+"a", "correct-horse")
	bobToken := loginUser(t, base2, prefix+"b", "correct-horse")

	status, result := requestJSON(t, http.MethodPost, base1, "/api/v1/friends/requests", aliceToken,
		map[string]any{"target_user_id": bobID, "remark": "跨节点测试"})
	if status != http.StatusCreated || result.Code != 0 {
		t.Fatalf("发送好友申请失败: status=%d result=%+v", status, result)
	}
	var friendRequest struct {
		ID string `json:"id"`
	}
	decodeData(t, result.Data, &friendRequest)
	status, result = requestJSON(t, http.MethodPatch, base2, "/api/v1/friends/requests/"+friendRequest.ID, bobToken,
		map[string]any{"action": "accept"})
	if status != http.StatusOK || result.Code != 0 {
		t.Fatalf("接受好友申请失败: status=%d result=%+v", status, result)
	}
	status, result = requestJSON(t, http.MethodPost, base1, "/api/v1/conversations/direct", aliceToken,
		map[string]any{"peer_user_id": bobID})
	if status != http.StatusOK || result.Code != 0 {
		t.Fatalf("创建单聊失败: status=%d result=%+v", status, result)
	}
	var conversation struct {
		ID string `json:"id"`
	}
	decodeData(t, result.Data, &conversation)

	aliceWS := dialWS(t, base1, aliceToken)
	defer aliceWS.Close()
	bobWS := dialWS(t, base2, bobToken)
	defer bobWS.Close()
	if ready := readWSFrame(t, aliceWS); ready["type"] != "auth.ready" {
		t.Fatalf("Alice 未收到 auth.ready: %v", ready)
	} else if ready["data"].(map[string]any)["node_id"] != "node-01" {
		t.Fatalf("Alice node_id 不正确: %v", ready)
	}
	if ready := readWSFrame(t, bobWS); ready["type"] != "auth.ready" {
		t.Fatalf("Bob 未收到 auth.ready: %v", ready)
	} else if ready["data"].(map[string]any)["node_id"] != "node-02" {
		t.Fatalf("Bob node_id 不正确: %v", ready)
	}

	clientMsgID := "550e8400-e29b-41d4-a716-" + fmt.Sprintf("%012x", time.Now().UnixNano())[0:12]
	if err := aliceWS.WriteJSON(map[string]any{
		"v": 1, "type": "message.send", "request_id": "m4-request",
		"data": map[string]any{
			"client_msg_id": clientMsgID, "conversation_id": conversation.ID,
			"msg_type": "text", "content": map[string]any{"text": "来自 node-01 的跨节点消息"},
		},
	}); err != nil {
		t.Fatalf("发送 WebSocket 消息失败: %v", err)
	}
	accepted := readWSFrame(t, aliceWS)
	if accepted["type"] != "message.accepted" || accepted["request_id"] != "m4-request" {
		t.Fatalf("Alice 未收到 accepted: %v", accepted)
	}
	push := readWSFrame(t, bobWS)
	if push["type"] != "message.push" {
		t.Fatalf("Bob 未收到跨节点 push: %v", push)
	}
	pushData := push["data"].(map[string]any)
	if pushData["conversation_id"] != conversation.ID || pushData["content"].(map[string]any)["text"] != "来自 node-01 的跨节点消息" {
		t.Fatalf("跨节点消息内容不正确: %v", pushData)
	}

	deadline := time.Now().Add(8 * time.Second)
	var outboxStatus int
	for time.Now().Before(deadline) {
		if err := db.Table("message_outbox").Where("conversation_id = ?", conversation.ID).Select("status").Scan(&outboxStatus).Error; err != nil {
			t.Fatalf("查询 Outbox 状态失败: %v", err)
		}
		if outboxStatus == 2 {
			break
		}
		time.Sleep(100 * time.Millisecond)
	}
	if outboxStatus != 2 {
		t.Fatalf("Outbox 发布后状态应为 published(2)，实际=%d", outboxStatus)
	}
}

func freePort(t *testing.T) int {
	t.Helper()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatalf("reserve port: %v", err)
	}
	port := listener.Addr().(*net.TCPAddr).Port
	_ = listener.Close()
	return port
}

func waitReady(t *testing.T, base string) {
	t.Helper()
	client := &http.Client{Timeout: 2 * time.Second}
	deadline := time.Now().Add(15 * time.Second)
	for time.Now().Before(deadline) {
		response, err := client.Get(base + "/readyz")
		if err == nil {
			_ = response.Body.Close()
			if response.StatusCode == http.StatusOK {
				return
			}
		}
		time.Sleep(100 * time.Millisecond)
	}
	t.Fatalf("节点 %s 未在 15 秒内就绪", base)
}

func requestJSON(t *testing.T, method, base, path, token string, body any) (int, apiResult) {
	t.Helper()
	var reader *bytes.Reader
	if body == nil {
		reader = bytes.NewReader(nil)
	} else {
		encoded, err := json.Marshal(body)
		if err != nil {
			t.Fatalf("marshal request: %v", err)
		}
		reader = bytes.NewReader(encoded)
	}
	request, err := http.NewRequest(method, base+path, reader)
	if err != nil {
		t.Fatalf("new request: %v", err)
	}
	request.Header.Set("Content-Type", "application/json")
	if token != "" {
		request.Header.Set("Authorization", "Bearer "+token)
	}
	response, err := (&http.Client{Timeout: 5 * time.Second}).Do(request)
	if err != nil {
		t.Fatalf("%s %s: %v", method, path, err)
	}
	defer response.Body.Close()
	var result apiResult
	if err := json.NewDecoder(response.Body).Decode(&result); err != nil {
		t.Fatalf("decode %s %s response: %v", method, path, err)
	}
	return response.StatusCode, result
}

func registerUser(t *testing.T, base, username, nickname, password string) string {
	t.Helper()
	status, result := requestJSON(t, http.MethodPost, base, "/api/v1/auth/register", "",
		map[string]any{"username": username, "password": password, "nickname": nickname})
	if status != http.StatusCreated || result.Code != 0 {
		t.Fatalf("注册 %s 失败: status=%d result=%+v", username, status, result)
	}
	var user struct {
		ID string `json:"id"`
	}
	decodeData(t, result.Data, &user)
	return user.ID
}

func loginUser(t *testing.T, base, username, password string) string {
	t.Helper()
	status, result := requestJSON(t, http.MethodPost, base, "/api/v1/auth/login", "",
		map[string]any{"username": username, "password": password, "device_id": "m4-integration"})
	if status != http.StatusOK || result.Code != 0 {
		t.Fatalf("登录 %s 失败: status=%d result=%+v", username, status, result)
	}
	var login struct {
		AccessToken string `json:"access_token"`
	}
	decodeData(t, result.Data, &login)
	return login.AccessToken
}

func decodeData(t *testing.T, raw json.RawMessage, target any) {
	t.Helper()
	if err := json.Unmarshal(raw, target); err != nil {
		t.Fatalf("decode response data %s: %v", string(raw), err)
	}
}

func dialWS(t *testing.T, base, token string) *websocket.Conn {
	t.Helper()
	url := "ws" + strings.TrimPrefix(base, "http") + "/ws"
	conn, response, err := websocket.DefaultDialer.Dial(url, http.Header{"Authorization": []string{"Bearer " + token}})
	if err != nil {
		if response != nil {
			t.Fatalf("dial ws: %v (HTTP %d)", err, response.StatusCode)
		}
		t.Fatalf("dial ws: %v", err)
	}
	return conn
}

func readWSFrame(t *testing.T, conn *websocket.Conn) map[string]any {
	t.Helper()
	// 两个消费实例加入同一 group 与首次自动建 Topic 可能经历一次 rebalance，留出 30 秒等待窗口。
	_ = conn.SetReadDeadline(time.Now().Add(30 * time.Second))
	var frame map[string]any
	if err := conn.ReadJSON(&frame); err != nil {
		t.Fatalf("读取 WebSocket 帧失败: %v", err)
	}
	return frame
}

func cleanupM4Users(t *testing.T, db *gorm.DB, userIDs ...uint64) {
	t.Helper()
	var conversationIDs []uint64
	if err := db.Table("direct_pairs").Where("user_low_id IN ? OR user_high_id IN ?", userIDs, userIDs).
		Pluck("conversation_id", &conversationIDs).Error; err != nil {
		t.Errorf("cleanup query conversations: %v", err)
	}
	if len(conversationIDs) > 0 {
		_ = db.Exec("DELETE FROM message_outbox WHERE conversation_id IN ?", conversationIDs).Error
		_ = db.Exec("DELETE FROM messages WHERE conversation_id IN ?", conversationIDs).Error
		_ = db.Exec("DELETE FROM conversation_members WHERE conversation_id IN ?", conversationIDs).Error
		_ = db.Exec("DELETE FROM direct_pairs WHERE conversation_id IN ?", conversationIDs).Error
		_ = db.Exec("DELETE FROM conversations WHERE id IN ?", conversationIDs).Error
	}
	_ = db.Exec("DELETE FROM friend_requests WHERE requester_id IN ? OR target_id IN ?", userIDs, userIDs).Error
	_ = db.Exec("DELETE FROM friendships WHERE user_low_id IN ? OR user_high_id IN ?", userIDs, userIDs).Error
	_ = db.Exec("DELETE FROM user_sessions WHERE user_id IN ?", userIDs).Error
	_ = db.Exec("DELETE FROM users WHERE id IN ?", userIDs).Error
}
