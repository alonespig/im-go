package im

import (
	"testing"
)

func TestHubReplacesOldConnectionAndIsolatesSlowClient(t *testing.T) {
	hub := NewHub()
	oldClient := NewClient(hub, 10, "old", nil)
	newClient := NewClient(hub, 20, "new", nil)
	replacement := NewClient(hub, 10, "replacement", nil)
	hub.Register(oldClient)
	hub.Register(newClient)
	hub.Register(replacement)

	select {
	case <-oldClient.done:
	default:
		t.Fatal("同用户新连接注册后应关闭旧连接")
	}
	hub.Unregister(oldClient)
	if hub.ConnectionCount() != 2 {
		t.Fatalf("旧连接退出不得删除新连接，当前连接数=%d", hub.ConnectionCount())
	}

	for i := 0; i < sendQueueSize; i++ {
		if !hub.Send(20, []byte{byte(i)}) {
			t.Fatalf("队列未满时第 %d 次投递不应失败", i)
		}
	}
	if hub.Send(20, []byte("overflow")) {
		t.Fatal("队列满时投递必须快速失败")
	}
	select {
	case <-newClient.done:
	default:
		t.Fatal("慢客户端队列溢出后应被关闭")
	}
	if hub.ConnectionCount() != 1 {
		t.Fatalf("关闭后的连接应由读循环注销，当前仍注册计数=%d", hub.ConnectionCount())
	}

	hub.Close()
	if replacement.TrySend([]byte("x")) {
		t.Fatal("Hub 关闭后连接不应继续接受发送")
	}
	hub.Unregister(replacement)
	if hub.ConnectionCount() != 0 {
		t.Fatalf("Hub 关闭后连接数应为 0，实际=%d", hub.ConnectionCount())
	}
}
