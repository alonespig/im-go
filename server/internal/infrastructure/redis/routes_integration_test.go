package redis

import (
	"context"
	"encoding/json"
	"fmt"
	"os"
	"strings"
	"testing"
	"time"

	"goim/pkg/config"
)

func TestRealRedisRoutesNodeLuaAndPubSub(t *testing.T) {
	addr := strings.TrimSpace(os.Getenv("GOIM_TEST_REDIS_ADDR"))
	if addr == "" {
		t.Skip("GOIM_TEST_REDIS_ADDR is not set")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()
	// 使用隔离 DB 15，避免影响正在运行 GoIM 节点使用的 DB 0。
	client, err := Open(ctx, config.RedisConfig{Addr: addr, DB: 15})
	if err != nil {
		t.Fatalf("open real redis: %v", err)
	}
	defer client.Close()

	runID := fmt.Sprintf("%d", time.Now().UnixNano())
	nodeID := "redis-it-node-" + runID
	userID := "90000000000000" + runID[len(runID)-6:]
	first := Route{NodeID: nodeID, ConnID: "conn-1-" + runID, SessionID: "101"}
	second := Route{NodeID: nodeID, ConnID: "conn-2-" + runID, SessionID: "102"}
	t.Cleanup(func() {
		cleanupCtx, cleanupCancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cleanupCancel()
		_ = client.DeleteNode(cleanupCtx, nodeID, "instance-"+runID)
		_ = client.RDB.Del(cleanupCtx, RouteKey(userID)).Err()
	})

	if claimed, err := client.ClaimNode(ctx, nodeID, "instance-"+runID, 30*time.Second); err != nil || !claimed {
		t.Fatalf("claim real node: claimed=%v err=%v", claimed, err)
	}
	if claimed, err := client.ClaimNode(ctx, nodeID, "duplicate", 30*time.Second); err != nil || claimed {
		t.Fatalf("同名活动节点不得覆盖: claimed=%v err=%v", claimed, err)
	}
	if renewed, err := client.RenewNode(ctx, nodeID, "duplicate", 30*time.Second); err != nil || renewed {
		t.Fatalf("错误实例不得续租节点: renewed=%v err=%v", renewed, err)
	}

	if old, err := client.SetRoute(ctx, userID, first, 30*time.Second); err != nil || old != nil {
		t.Fatalf("set first real route: old=%+v err=%v", old, err)
	}
	if old, err := client.SetRoute(ctx, userID, second, 30*time.Second); err != nil || old == nil || old.ConnID != first.ConnID {
		t.Fatalf("replace real route: old=%+v err=%v", old, err)
	}
	if ok, err := client.RenewRoute(ctx, userID, first.ConnID, 30*time.Second); err != nil || ok {
		t.Fatalf("old conn must not renew: ok=%v err=%v", ok, err)
	}
	if err := client.DeleteRoute(ctx, userID, first.ConnID); err != nil {
		t.Fatalf("stale delete: %v", err)
	}
	current, err := client.GetRoute(ctx, userID)
	if err != nil || current == nil || current.ConnID != second.ConnID {
		t.Fatalf("stale disconnect deleted new route: current=%+v err=%v", current, err)
	}
	if ok, err := client.RenewRoute(ctx, userID, second.ConnID, 30*time.Second); err != nil || !ok {
		t.Fatalf("current conn renew failed: ok=%v err=%v", ok, err)
	}

	pubsub, err := client.Subscribe(ctx, NotifyChannel(nodeID))
	if err != nil {
		t.Fatalf("subscribe real pubsub: %v", err)
	}
	defer pubsub.Close()
	notification := Notification{
		MessageID: "10", ConversationID: "7", Seq: "1",
		UserID: userID, ConnID: second.ConnID,
	}
	if err := client.PublishNotification(ctx, nodeID, notification); err != nil {
		t.Fatalf("publish real notification: %v", err)
	}
	message, err := pubsub.ReceiveMessage(ctx)
	if err != nil {
		t.Fatalf("receive real notification: %v", err)
	}
	var decoded Notification
	err = json.Unmarshal([]byte(message.Payload), &decoded)
	if err != nil || decoded != notification {
		t.Fatalf("real pubsub payload mismatch: decoded=%+v err=%v", decoded, err)
	}
}
