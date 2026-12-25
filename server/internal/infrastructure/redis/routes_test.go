package redis

import (
	"context"
	"encoding/json"
	"testing"
	"time"

	"github.com/alicebob/miniredis/v2"
	goredis "github.com/redis/go-redis/v9"
)

func newMiniRedisClient(t *testing.T) (*miniredis.Miniredis, *Client) {
	t.Helper()
	server := miniredis.RunT(t)
	rdb := goredis.NewClient(&goredis.Options{Addr: server.Addr()})
	t.Cleanup(func() { _ = rdb.Close() })
	return server, &Client{RDB: rdb}
}

func TestRouteLuaOwnershipRenewalAndTTL(t *testing.T) {
	server, client := newMiniRedisClient(t)
	ctx := context.Background()
	first := Route{NodeID: "node-01", ConnID: "c1", SessionID: "101"}
	old, err := client.SetRoute(ctx, "1", first, 90*time.Second)
	if err != nil || old != nil {
		t.Fatalf("首次写入路由失败: old=%+v err=%v", old, err)
	}
	if ok, err := client.RenewRoute(ctx, "1", "wrong", 90*time.Second); err != nil || ok {
		t.Fatalf("错误 conn_id 不得续租: ok=%v err=%v", ok, err)
	}
	second := Route{NodeID: "node-02", ConnID: "c2", SessionID: "102"}
	old, err = client.SetRoute(ctx, "1", second, 90*time.Second)
	if err != nil || old == nil || old.ConnID != "c1" || old.NodeID != "node-01" {
		t.Fatalf("替换路由应返回旧连接: old=%+v err=%v", old, err)
	}
	if ok, _ := client.RenewRoute(ctx, "1", "c1", 90*time.Second); ok {
		t.Fatal("旧连接不得续租新路由")
	}
	if err := client.DeleteRoute(ctx, "1", "c1"); err != nil {
		t.Fatalf("旧连接清理路由失败: %v", err)
	}
	current, err := client.GetRoute(ctx, "1")
	if err != nil || current == nil || current.ConnID != "c2" {
		t.Fatalf("旧连接退出误删了新路由: current=%+v err=%v", current, err)
	}
	if ok, _ := client.RenewRoute(ctx, "1", "c2", 90*time.Second); !ok {
		t.Fatal("当前连接应可续租")
	}
	server.FastForward(91 * time.Second)
	current, err = client.GetRoute(ctx, "1")
	if err != nil || current != nil {
		t.Fatalf("路由应在 TTL 后过期: current=%+v err=%v", current, err)
	}
}

func TestNodeLeasePreventsDuplicateInstance(t *testing.T) {
	server, client := newMiniRedisClient(t)
	ctx := context.Background()
	claimed, err := client.ClaimNode(ctx, "node-01", "instance-a", 90*time.Second)
	if err != nil || !claimed {
		t.Fatalf("首次注册节点失败: claimed=%v err=%v", claimed, err)
	}
	if claimed, _ := client.ClaimNode(ctx, "node-01", "instance-b", 90*time.Second); claimed {
		t.Fatal("活跃同名节点不得被第二实例覆盖")
	}
	if ok, _ := client.RenewNode(ctx, "node-01", "instance-b", 90*time.Second); ok {
		t.Fatal("错误实例不得续租节点")
	}
	if ok, _ := client.RenewNode(ctx, "node-01", "instance-a", 90*time.Second); !ok {
		t.Fatal("持有实例应可续租节点")
	}
	server.FastForward(91 * time.Second)
	if claimed, err := client.ClaimNode(ctx, "node-01", "instance-b", 90*time.Second); err != nil || !claimed {
		t.Fatalf("节点租约过期后应允许新实例接管: claimed=%v err=%v", claimed, err)
	}
}

func TestNotificationAndKickPubSub(t *testing.T) {
	_, client := newMiniRedisClient(t)
	ctx, cancel := context.WithTimeout(context.Background(), 3*time.Second)
	defer cancel()
	notifySub, err := client.Subscribe(ctx, NotifyChannel("node-02"))
	if err != nil {
		t.Fatalf("subscribe notify: %v", err)
	}
	defer notifySub.Close()
	kickSub, err := client.Subscribe(ctx, KickChannel("node-01"))
	if err != nil {
		t.Fatalf("subscribe kick: %v", err)
	}
	defer kickSub.Close()

	notification := Notification{MessageID: "10", ConversationID: "7", Seq: "3", UserID: "2", ConnID: "c2"}
	if err := client.PublishNotification(ctx, "node-02", notification); err != nil {
		t.Fatalf("publish notify: %v", err)
	}
	message, err := notifySub.ReceiveMessage(ctx)
	if err != nil {
		t.Fatalf("receive notify: %v", err)
	}
	decoded, err := decodeNotificationForTest(message.Payload)
	if err != nil || decoded != notification {
		t.Fatalf("通知内容不一致: decoded=%+v err=%v", decoded, err)
	}

	if err := client.PublishKick(ctx, "node-01", Kick{UserID: "2", ConnID: "old"}); err != nil {
		t.Fatalf("publish kick: %v", err)
	}
	kickMessage, err := kickSub.ReceiveMessage(ctx)
	if err != nil {
		t.Fatalf("receive kick: %v", err)
	}
	if kickMessage.Payload == "" {
		t.Fatal("kick 消息为空")
	}
}

func decodeNotificationForTest(payload string) (Notification, error) {
	var notification Notification
	err := json.Unmarshal([]byte(payload), &notification)
	return notification, err
}
