package e2e

import (
	"bytes"
	"context"
	"encoding/json"
	"fmt"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"strconv"
	"strings"
	"testing"
	"time"

	mysqldriver "github.com/go-sql-driver/mysql"
	"github.com/google/uuid"
	"github.com/gorilla/websocket"
	goredis "github.com/redis/go-redis/v9"
	gormmysql "gorm.io/driver/mysql"
	"gorm.io/gorm"
	gormlogger "gorm.io/gorm/logger"

	"goim/internal/testutil"
	"goim/pkg/config"
)

type apiEnvelope struct {
	Code int             `json:"code"`
	Data json.RawMessage `json:"data"`
}

func TestSeparateNodeProcessesRecoverOutboxAfterKafkaUnavailable(t *testing.T) {
	if os.Getenv("GOIM_RUN_OS_E2E") != "1" {
		t.Skip("GOIM_RUN_OS_E2E=1 时执行独立进程恢复验收")
	}
	serverRoot, err := filepath.Abs(filepath.Join("..", ".."))
	if err != nil {
		t.Fatal(err)
	}
	cfg, err := config.Load(filepath.Join(serverRoot, "config.yaml"))
	if err != nil {
		t.Fatalf("load server config: %v", err)
	}
	cfg.Minio = testutil.AvatarStore(t)
	driverCfg, err := mysqldriver.ParseDSN(cfg.MySQL.DSN())
	if err != nil {
		t.Fatalf("parse mysql dsn: %v", err)
	}
	runID := fmt.Sprintf("%x", time.Now().UnixNano())
	dbName := "distributed_im_e2e_" + runID
	adminCfg := *driverCfg
	adminCfg.DBName = ""
	adminCfg.MultiStatements = true
	adminDB, err := gorm.Open(gormmysql.Open(adminCfg.FormatDSN()), &gorm.Config{Logger: gormlogger.Default.LogMode(gormlogger.Silent)})
	if err != nil {
		t.Fatalf("open mysql admin: %v", err)
	}
	if err := adminDB.Exec("CREATE DATABASE `" + dbName + "` CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci").Error; err != nil {
		t.Fatalf("create isolated database: %v", err)
	}
	t.Cleanup(func() { _ = adminDB.Exec("DROP DATABASE IF EXISTS `" + dbName + "`").Error })
	testCfg := *cfg
	testCfg.MySQL.Database = dbName
	testCfg.Redis.DB = 15
	testCfg.Kafka.Topic = "im.message.created.os-e2e-" + runID
	testCfg.Kafka.GroupID = "im-dispatch-os-e2e-" + runID
	phaseOneKafka := []string{"127.0.0.1:19099"}
	realKafka := append([]string(nil), cfg.Kafka.Brokers...)
	if override := strings.TrimSpace(os.Getenv("GOIM_TEST_KAFKA_BROKERS")); override != "" {
		realKafka = strings.Split(override, ",")
	}

	dbCfg, _ := mysqldriver.ParseDSN(testCfg.MySQL.DSN())
	dbCfg.MultiStatements = true
	db, err := gorm.Open(gormmysql.Open(dbCfg.FormatDSN()), &gorm.Config{Logger: gormlogger.Default.LogMode(gormlogger.Silent)})
	if err != nil {
		t.Fatalf("open isolated database: %v", err)
	}
	sqlDB, _ := db.DB()
	t.Cleanup(func() { _ = sqlDB.Close() })
	schema, err := os.ReadFile(filepath.Join(serverRoot, "sql", "init.sql"))
	if err != nil {
		t.Fatal(err)
	}
	if err := db.Exec(string(schema)).Error; err != nil {
		t.Fatalf("apply schema: %v", err)
	}
	redisClient := goredis.NewClient(&goredis.Options{Addr: testCfg.Redis.Addr, DB: 15})
	defer redisClient.Close()
	ctx, cancel := context.WithTimeout(context.Background(), 90*time.Second)
	defer cancel()
	if err := redisClient.Ping(ctx).Err(); err != nil {
		t.Fatalf("ping real redis db15: %v", err)
	}
	_ = redisClient.FlushDB(ctx).Err()
	t.Cleanup(func() { _ = redisClient.FlushDB(context.Background()).Err() })

	binaryPath := filepath.Join(serverRoot, "..", "runtime", "goim-os-e2e-"+runID+".exe")
	build := exec.Command("go", "build", "-o", binaryPath, ".")
	build.Dir = serverRoot
	build.Env = append(os.Environ(), "GOCACHE=E:\\GoIM\\runtime\\go-cache")
	if output, err := build.CombinedOutput(); err != nil {
		t.Fatalf("build node binary: %v\n%s", err, output)
	}
	port1, port2 := freePort(t), freePort(t)
	phaseOne := testCfg
	phaseOne.Kafka.Brokers = phaseOneKafka
	node1 := startNode(t, serverRoot, binaryPath, phaseOne, "node-01", port1, runID+"-p1n1")
	node2 := startNode(t, serverRoot, binaryPath, phaseOne, "node-02", port2, runID+"-p1n2")
	base1 := fmt.Sprintf("http://127.0.0.1:%d", port1)
	base2 := fmt.Sprintf("http://127.0.0.1:%d", port2)
	waitReady(t, base1)
	waitReady(t, base2)

	prefix := "e2e" + runID[len(runID)-8:]
	_ = register(t, base1, prefix+"a", "Recovery Alice")
	bobID := register(t, base2, prefix+"b", "Recovery Bob")
	aliceToken := login(t, base1, prefix+"a")
	bobToken := login(t, base2, prefix+"b")
	// 正确向 Bob 发申请并由 Bob 接受。
	_, requestResult := request(t, http.MethodPost, base1, "/api/v1/friends/requests", aliceToken,
		map[string]any{"target_user_id": bobID, "remark": "os-e2e"})
	var friendRequest struct {
		ID string `json:"id"`
	}
	decodeData(t, requestResult.Data, &friendRequest)
	status, _ := request(t, http.MethodPatch, base2, "/api/v1/friends/requests/"+friendRequest.ID, bobToken,
		map[string]any{"action": "accept"})
	if status != http.StatusOK {
		t.Fatalf("accept friend status=%d", status)
	}
	_, convResult := request(t, http.MethodPost, base1, "/api/v1/conversations/direct", aliceToken,
		map[string]any{"peer_user_id": bobID})
	var conversation struct {
		ID string `json:"id"`
	}
	decodeData(t, convResult.Data, &conversation)

	aliceWS := dialWS(t, base1, aliceToken)
	if frame := readWS(t, aliceWS); frame["type"] != "auth.ready" {
		t.Fatalf("missing auth.ready: %v", frame)
	}
	clientMessageID := uuid.NewString()
	writeWS(t, aliceWS, map[string]any{
		"v": 1, "type": "message.send", "request_id": "phase-one",
		"data": map[string]any{"client_msg_id": clientMessageID, "conversation_id": conversation.ID,
			"msg_type": "text", "content": map[string]any{"text": "Kafka 不可用期间提交的消息"}},
	})
	if frame := readWS(t, aliceWS); frame["type"] != "message.accepted" {
		t.Fatalf("message not accepted while kafka unavailable: %v", frame)
	}
	waitFor(t, 12*time.Second, "outbox retry recorded", func() bool {
		var row struct {
			Status   int
			Attempts int
		}
		_ = db.Table("message_outbox").Select("status, attempts").Take(&row).Error
		return row.Status == 0 && row.Attempts >= 1
	})
	_ = aliceWS.Close()
	stopNode(node1)
	stopNode(node2)
	_ = redisClient.FlushDB(ctx).Err() // 模拟崩溃后 lease/route 过期，隔离 DB15 内清理。

	phaseTwo := testCfg
	phaseTwo.Kafka.Brokers = realKafka
	node1 = startNode(t, serverRoot, binaryPath, phaseTwo, "node-01", port1, runID+"-p2n1")
	node2 = startNode(t, serverRoot, binaryPath, phaseTwo, "node-02", port2, runID+"-p2n2")
	waitReady(t, base1)
	waitReady(t, base2)
	waitFor(t, 25*time.Second, "outbox published after kafka recovery", func() bool {
		var status int
		_ = db.Table("message_outbox").Select("status").Take(&status).Error
		return status == 2
	})

	// 消息在接收方离线和通知丢失情况下仍从 MySQL 可恢复。
	bobToken = login(t, base2, prefix+"b")
	_, page := request(t, http.MethodGet, base2, "/api/v1/conversations/"+conversation.ID+"/messages?limit=20", bobToken, nil)
	var history struct {
		Items []struct {
			Seq     string         `json:"seq"`
			Content map[string]any `json:"content"`
		} `json:"items"`
	}
	decodeData(t, page.Data, &history)
	if len(history.Items) != 1 || history.Items[0].Seq != "1" ||
		history.Items[0].Content["text"] != "Kafka 不可用期间提交的消息" {
		t.Fatalf("对账历史未恢复 Kafka 故障期间消息: %+v", history)
	}
	stopNode(node1)
	stopNode(node2)
	_ = os.Remove(binaryPath)
}

type runningNode struct {
	cmd *exec.Cmd
}

func startNode(t *testing.T, serverRoot, binary string, cfg config.Config, nodeID string, port int, name string) runningNode {
	t.Helper()
	dir := filepath.Join(serverRoot, "..", "runtime", "os-e2e", name)
	if err := os.MkdirAll(dir, 0o755); err != nil {
		t.Fatal(err)
	}
	configBytes := []byte(renderConfig(cfg))
	if err := os.WriteFile(filepath.Join(dir, "config.yaml"), configBytes, 0o600); err != nil {
		t.Fatal(err)
	}
	logFile, err := os.OpenFile(filepath.Join(dir, "node.log"), os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o600)
	if err != nil {
		t.Fatal(err)
	}
	cmd := exec.Command(binary, "server", "--node-id", nodeID, "--port", strconv.Itoa(port))
	cmd.Dir = dir
	cmd.Stdout = logFile
	cmd.Stderr = logFile
	if err := cmd.Start(); err != nil {
		_ = logFile.Close()
		t.Fatalf("start %s: %v", nodeID, err)
	}
	t.Cleanup(func() { stopNode(runningNode{cmd: cmd}); _ = logFile.Close() })
	return runningNode{cmd: cmd}
}

func stopNode(node runningNode) {
	if node.cmd == nil || node.cmd.Process == nil {
		return
	}
	if node.cmd.ProcessState == nil {
		_ = node.cmd.Process.Kill()
		_ = node.cmd.Wait()
	}
}

func renderConfig(cfg config.Config) string {
	quote := func(value string) string { return strconv.Quote(value) }
	brokers := make([]string, 0, len(cfg.Kafka.Brokers))
	for _, broker := range cfg.Kafka.Brokers {
		brokers = append(brokers, quote(broker))
	}
	return fmt.Sprintf(`server:
  port: %d
  mode: test
  node_id: %s
mysql:
  host: %s
  port: %d
  username: %s
  password: %s
  database: %s
redis:
  addr: %s
  password: %s
  db: %d
kafka:
  brokers: [%s]
  topic: %s
  group_id: %s
minio:
  endpoint: %s
  access_key: %s
  secret_key: %s
  bucket: %s
  use_ssl: %t
jwt:
  secret: %s
  expire: %s
logger:
  level: warn
  format: console
`, cfg.Server.Port, quote(cfg.Server.NodeID), cfg.MySQL.Host, cfg.MySQL.Port, quote(cfg.MySQL.Username),
		quote(cfg.MySQL.Password), cfg.MySQL.Database, quote(cfg.Redis.Addr), quote(cfg.Redis.Password), cfg.Redis.DB,
		strings.Join(brokers, ", "), quote(cfg.Kafka.Topic), quote(cfg.Kafka.GroupID), quote(cfg.Minio.Endpoint),
		quote(cfg.Minio.AccessKey), quote(cfg.Minio.SecretKey), quote(cfg.Minio.Bucket), cfg.Minio.UseSSL,
		quote(cfg.JWT.Secret), quote(cfg.JWT.Expire.String()))
}

func freePort(t *testing.T) int {
	t.Helper()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	port := listener.Addr().(*net.TCPAddr).Port
	_ = listener.Close()
	return port
}

func waitReady(t *testing.T, base string) {
	t.Helper()
	waitFor(t, 20*time.Second, "node ready "+base, func() bool {
		response, err := (&http.Client{Timeout: time.Second}).Get(base + "/readyz")
		if err != nil {
			return false
		}
		_ = response.Body.Close()
		return response.StatusCode == http.StatusOK
	})
}

func waitFor(t *testing.T, timeout time.Duration, label string, condition func() bool) {
	t.Helper()
	deadline := time.Now().Add(timeout)
	for time.Now().Before(deadline) {
		if condition() {
			return
		}
		time.Sleep(100 * time.Millisecond)
	}
	t.Fatalf("timeout waiting for %s", label)
}

func register(t *testing.T, base, username, nickname string) string {
	t.Helper()
	_, result := request(t, http.MethodPost, base, "/api/v1/auth/register", "",
		map[string]any{"username": username, "password": "RecoveryPass123!", "nickname": nickname, "avatar": testutil.Avatar()})
	var user struct {
		ID string `json:"id"`
	}
	decodeData(t, result.Data, &user)
	return user.ID
}

func login(t *testing.T, base, username string) string {
	t.Helper()
	_, result := request(t, http.MethodPost, base, "/api/v1/auth/login", "",
		map[string]any{"username": username, "password": "RecoveryPass123!", "device_id": "os-e2e"})
	var value struct {
		AccessToken string `json:"access_token"`
	}
	decodeData(t, result.Data, &value)
	return value.AccessToken
}

func request(t *testing.T, method, base, path, token string, body any) (int, apiEnvelope) {
	t.Helper()
	var encoded []byte
	if body != nil {
		encoded, _ = json.Marshal(body)
	}
	req, _ := http.NewRequest(method, base+path, bytes.NewReader(encoded))
	req.Header.Set("Content-Type", "application/json")
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	response, err := (&http.Client{Timeout: 5 * time.Second}).Do(req)
	if err != nil {
		t.Fatalf("%s %s: %v", method, path, err)
	}
	defer response.Body.Close()
	var result apiEnvelope
	if err := json.NewDecoder(response.Body).Decode(&result); err != nil {
		t.Fatal(err)
	}
	return response.StatusCode, result
}

func decodeData(t *testing.T, raw json.RawMessage, target any) {
	if err := json.Unmarshal(raw, target); err != nil {
		t.Fatalf("decode %s: %v", raw, err)
	}
}

func dialWS(t *testing.T, base, token string) *websocket.Conn {
	url := "ws" + strings.TrimPrefix(base, "http") + "/ws"
	conn, _, err := websocket.DefaultDialer.Dial(url, http.Header{"Authorization": []string{"Bearer " + token}})
	if err != nil {
		t.Fatalf("dial ws: %v", err)
	}
	return conn
}

func writeWS(t *testing.T, conn *websocket.Conn, value any) {
	if err := conn.WriteJSON(value); err != nil {
		t.Fatalf("write ws: %v", err)
	}
}

func readWS(t *testing.T, conn *websocket.Conn) map[string]any {
	_ = conn.SetReadDeadline(time.Now().Add(15 * time.Second))
	var frame map[string]any
	if err := conn.ReadJSON(&frame); err != nil {
		t.Fatalf("read ws: %v", err)
	}
	return frame
}
