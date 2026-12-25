package config

import (
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

const validConfig = `server:
  port: 8080
  mode: test
  node_id: node-01
mysql:
  host: 127.0.0.1
  port: 3306
  username: root
  password: "local-test-password"
  database: distributed_im
redis:
  addr: 127.0.0.1:6379
  password: ""
  db: 0
kafka:
  brokers: ["127.0.0.1:9092"]
  topic: im.message.created
  group_id: im-dispatch-v1
minio:
  endpoint: "127.0.0.1:9000"
  access_key: "test-access"
  secret_key: "test-secret"
  bucket: im-files
  use_ssl: false
jwt:
  secret: "0123456789abcdef0123456789abcdef"
  expire: 24h
logger:
  level: debug
  format: console
`

func writeConfig(t *testing.T, content string) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "config.yaml")
	if err := os.WriteFile(path, []byte(content), 0o600); err != nil {
		t.Fatalf("write config: %v", err)
	}
	return path
}

func TestLoadValidConfig(t *testing.T) {
	cfg, err := Load(writeConfig(t, validConfig))
	if err != nil {
		t.Fatalf("Load returned error: %v", err)
	}
	if cfg.Server.NodeID != "node-01" || cfg.Server.Port != 8080 || cfg.Server.Mode != "test" {
		t.Fatalf("unexpected server config: %+v", cfg.Server)
	}
	if cfg.JWT.Expire != 24*time.Hour {
		t.Fatalf("expected 24h expire, got %v", cfg.JWT.Expire)
	}
	if len(cfg.Kafka.Brokers) != 1 || cfg.Kafka.Topic != "im.message.created" {
		t.Fatalf("unexpected kafka config: %+v", cfg.Kafka)
	}
	dsn := cfg.MySQL.DSN()
	if !strings.Contains(dsn, "parseTime=True") || !strings.Contains(dsn, "loc=UTC") {
		t.Fatalf("DSN missing UTC/parseTime options: %q", dsn)
	}
}

func TestLoadRejectsInvalidValues(t *testing.T) {
	cases := []struct {
		name   string
		old    string
		repl   string
		expect string
	}{
		{"port", "port: 8080", "port: 70000", "server.port"},
		{"mode", "mode: test", "mode: staging", "server.mode"},
		{"node id", "node_id: node-01", `node_id: "bad node"`, "server.node_id"},
		{"mysql host", "host: 127.0.0.1", `host: ""`, "mysql.host"},
		{"redis addr", "addr: 127.0.0.1:6379", `addr: ""`, "redis.addr"},
		{"kafka brokers", `brokers: ["127.0.0.1:9092"]`, "brokers: []", "kafka.brokers"},
		{"jwt secret", `secret: "0123456789abcdef0123456789abcdef"`, `secret: "short"`, "jwt.secret"},
		{"jwt expire", "expire: 24h", "expire: 0s", "jwt.expire"},
		{"logger level", "level: debug", "level: trace", "logger.level"},
		{"logger format", "format: console", "format: xml", "logger.format"},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			content := strings.Replace(validConfig, tc.old, tc.repl, 1)
			_, err := Load(writeConfig(t, content))
			if err == nil {
				t.Fatalf("expected error containing %q", tc.expect)
			}
			if !strings.Contains(err.Error(), tc.expect) {
				t.Fatalf("error %q does not contain %q", err.Error(), tc.expect)
			}
			if strings.Contains(err.Error(), "local-test-password") {
				t.Fatalf("error leaked password: %v", err)
			}
		})
	}
}

func TestLoadMissingFile(t *testing.T) {
	if _, err := Load(filepath.Join(t.TempDir(), "missing.yaml")); err == nil {
		t.Fatal("expected error for missing config file")
	}
}
