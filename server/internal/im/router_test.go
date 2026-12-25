package im

import (
	"context"
	"testing"
	"time"

	"github.com/alicebob/miniredis/v2"
	goredis "github.com/redis/go-redis/v9"

	redisstore "goim/internal/infrastructure/redis"
)

func TestRouterReplacesConnectionKicksOldNodeAndDispatchesByConnID(t *testing.T) {
	server := miniredis.RunT(t)
	rdb := goredis.NewClient(&goredis.Options{Addr: server.Addr()})
	t.Cleanup(func() { _ = rdb.Close() })
	store := &redisstore.Client{RDB: rdb}
	ctx, cancel := context.WithCancel(context.Background())

	hub1 := NewHub()
	hub2 := NewHub()
	router1 := NewRouter(store, hub1, "node-01", "node-01-instance")
	router2 := NewRouter(store, hub2, "node-02", "node-02-instance")
	router1.SetNotificationEncoder(func(context.Context, redisstore.Notification) []byte {
		return []byte(`{"type":"message.push"}`)
	})
	router2.SetNotificationEncoder(func(context.Context, redisstore.Notification) []byte {
		return []byte(`{"type":"message.push"}`)
	})
	if err := router1.Start(ctx); err != nil {
		t.Fatalf("start router1: %v", err)
	}
	if err := router2.Start(ctx); err != nil {
		t.Fatalf("start router2: %v", err)
	}

	oldClient := NewClient(hub1, 1, "conn-old", nil)
	if err := router1.Connect(ctx, 1, 101, oldClient); err != nil {
		t.Fatalf("connect old client: %v", err)
	}
	newClient := NewClient(hub2, 1, "conn-new", nil)
	if err := router2.Connect(ctx, 1, 102, newClient); err != nil {
		t.Fatalf("connect new client: %v", err)
	}
	select {
	case <-oldClient.done:
	case <-time.After(2 * time.Second):
		t.Fatal("新连接登录后旧节点连接未被 Pub/Sub 踢除")
	}
	hub1.Unregister(oldClient)
	router1.Disconnect(context.Background(), 1, oldClient)
	route, err := store.GetRoute(ctx, "1")
	if err != nil || route == nil || route.ConnID != "conn-new" || route.NodeID != "node-02" {
		t.Fatalf("旧连接退出不得误删新路由: route=%+v err=%v", route, err)
	}

	if err := store.PublishNotification(ctx, "node-02", redisstore.Notification{
		MessageID: "10", ConversationID: "7", Seq: "1", UserID: "1", ConnID: "conn-new",
	}); err != nil {
		t.Fatalf("publish notification: %v", err)
	}
	select {
	case payload := <-newClient.send:
		if string(payload) != `{"type":"message.push"}` {
			t.Fatalf("unexpected push payload %q", payload)
		}
	case <-time.After(2 * time.Second):
		t.Fatal("目标节点未按 conn_id 投递实时通知")
	}
	// 替换后的旧 conn_id 即使收到延迟通知也不能进入新连接队列。
	if hub2.SendToConnection(1, "conn-new", []byte("x")) {
		select {
		case payload := <-newClient.send:
			if string(payload) != "x" {
				t.Fatalf("unexpected payload %q", payload)
			}
		case <-time.After(time.Second):
			t.Fatal("匹配连接未收到消息")
		}
	} else {
		t.Fatal("匹配 conn_id 应可投递")
	}
	if err := router1.KickSession(ctx, 1, 999); err != nil {
		t.Fatalf("kick wrong session: %v", err)
	}
	select {
	case <-newClient.done:
		t.Fatal("不同 session_id 的踢线不得关闭当前连接")
	default:
	}
	if err := router1.KickSession(ctx, 1, 102); err != nil {
		t.Fatalf("kick revoked session: %v", err)
	}
	select {
	case <-newClient.done:
	case <-time.After(2 * time.Second):
		t.Fatal("吊销对应 session 后实时连接未被关闭")
	}

	cancel()
	hub1.Close()
	hub2.Close()
	hub1.Unregister(oldClient)
	hub2.Unregister(newClient)
	hub1.Wait()
	hub2.Wait()
	router1.Wait()
	router2.Wait()
}
