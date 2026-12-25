package im

import (
	"encoding/json"
	"sync"
	"time"

	"github.com/gorilla/websocket"
)

const (
	sendQueueSize = 256
	writeWait     = 10 * time.Second
	pingPeriod    = 30 * time.Second
	pongWait      = 65 * time.Second
	maxPayload    = 32 * 1024
)

// ProtocolVersion 是当前 HTTP/WebSocket 消息包版本。
const ProtocolVersion = 1

// Hub 管理当前节点的一条用户活动连接；跨节点路由由后续 Redis 路由层负责。
type Hub struct {
	mu      sync.RWMutex
	clients map[uint64]*Client
}

// NewHub 创建本地连接中心。
func NewHub() *Hub {
	return &Hub{clients: make(map[uint64]*Client)}
}

// Client 表示一个已升级的 WebSocket 连接，Send 队列同时只有一个写协程消费。
type Client struct {
	hub       *Hub
	userID    uint64
	connID    string
	conn      *websocket.Conn
	send      chan []byte
	done      chan struct{}
	closeOnce sync.Once
}

// NewClient 为已认证连接创建客户端包装。
func NewClient(hub *Hub, userID uint64, connID string, conn *websocket.Conn) *Client {
	return &Client{
		hub: hub, userID: userID, connID: connID, conn: conn,
		send: make(chan []byte, sendQueueSize), done: make(chan struct{}),
	}
}

// ConnID 返回本次 WebSocket 连接的运行时唯一标识。
func (c *Client) ConnID() string {
	return c.connID
}

// Register 以原子方式替换同一用户在本节点的旧连接。
func (h *Hub) Register(client *Client) {
	h.mu.Lock()
	old := h.clients[client.userID]
	h.clients[client.userID] = client
	h.mu.Unlock()
	if old != nil && old != client {
		old.Close()
	}
}

// Unregister 只删除仍指向当前客户端的映射，旧连接退出不能误删新连接。
func (h *Hub) Unregister(client *Client) {
	if client == nil {
		return
	}
	h.mu.Lock()
	if h.clients[client.userID] == client {
		delete(h.clients, client.userID)
	}
	h.mu.Unlock()
}

// Send 非阻塞投递一条编码后的协议帧；队列满或离线返回 false，不阻塞其他用户。
func (h *Hub) Send(userID uint64, payload []byte) bool {
	h.mu.RLock()
	client := h.clients[userID]
	h.mu.RUnlock()
	if client == nil {
		return false
	}
	if !client.TrySend(payload) {
		h.Unregister(client)
		client.Close()
		return false
	}
	return true
}

// SendJSON 将对象编码后投递，调用方在发送路径外持锁时不依赖此方法。
func (h *Hub) SendJSON(userID uint64, value any) bool {
	payload, err := json.Marshal(value)
	if err != nil {
		return false
	}
	return h.Send(userID, payload)
}

// TrySend 尝试把完整帧放入有界队列，永不阻塞调用者。
func (c *Client) TrySend(payload []byte) bool {
	select {
	case <-c.done:
		return false
	default:
	}
	select {
	case c.send <- payload:
		return true
	case <-c.done:
		return false
	default:
		return false
	}
}

// Close 以幂等方式通知写协程退出；网络关闭由唯一写协程负责。
func (c *Client) Close() {
	c.closeOnce.Do(func() { close(c.done) })
}

// WritePump 是连接唯一的正常帧写协程，负责心跳、写超时与关闭握手。
func (c *Client) WritePump() {
	ticker := time.NewTicker(pingPeriod)
	defer ticker.Stop()
	defer c.Close()
	defer c.conn.Close()
	for {
		select {
		case payload := <-c.send:
			if err := c.conn.SetWriteDeadline(time.Now().Add(writeWait)); err != nil {
				return
			}
			if err := c.conn.WriteMessage(websocket.TextMessage, payload); err != nil {
				return
			}
		case <-ticker.C:
			_ = c.conn.SetWriteDeadline(time.Now().Add(writeWait))
			if err := c.conn.WriteControl(websocket.PingMessage, nil, time.Now().Add(writeWait)); err != nil {
				return
			}
		case <-c.done:
			_ = c.conn.WriteControl(websocket.CloseMessage,
				websocket.FormatCloseMessage(websocket.CloseNormalClosure, "connection closed"),
				time.Now().Add(writeWait))
			return
		}
	}
}

// Close 关闭当前节点全部实时连接，用于优雅停止。
func (h *Hub) Close() {
	h.mu.Lock()
	clients := make([]*Client, 0, len(h.clients))
	for _, client := range h.clients {
		clients = append(clients, client)
	}
	clear(h.clients)
	h.mu.Unlock()
	for _, client := range clients {
		client.Close()
	}
}

// ConnectionCount 返回本节点当前连接数，用于观测与测试。
func (h *Hub) ConnectionCount() int {
	h.mu.RLock()
	defer h.mu.RUnlock()
	return len(h.clients)
}
