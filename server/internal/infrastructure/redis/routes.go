package redis

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"time"

	goredis "github.com/redis/go-redis/v9"
)

const routeTTL = 90 * time.Second

// Route 是 Redis 中记录的单用户活动连接。SessionID 使用字符串，避免在 Lua
// 或 JSON 往返时丢失 64 位整数精度。
type Route struct {
	NodeID    string `json:"node_id"`
	ConnID    string `json:"conn_id"`
	SessionID string `json:"session_id"`
}

// Notification 是发给目标节点的轻量实时通知，不携带消息正文。
type Notification struct {
	Type           string `json:"type,omitempty"`
	MessageID      string `json:"message_id"`
	ConversationID string `json:"conversation_id"`
	Seq            string `json:"seq"`
	UserID         string `json:"user_id"`
	ConnID         string `json:"conn_id"`
	ActorID        string `json:"actor_id,omitempty"`
	DeliveredSeq   string `json:"delivered_seq,omitempty"`
	ReadSeq        string `json:"read_seq,omitempty"`
}

// Kick 指定目标节点关闭某个旧连接。
type Kick struct {
	UserID string `json:"user_id"`
	ConnID string `json:"conn_id"`
}

var (
	setRouteScript = goredis.NewScript(`
local old = redis.call('GET', KEYS[1])
redis.call('SET', KEYS[1], ARGV[1], 'PX', ARGV[2])
return old
`)
	renewRouteScript = goredis.NewScript(`
local raw = redis.call('GET', KEYS[1])
if not raw then return 0 end
local ok, route = pcall(cjson.decode, raw)
if not ok or route.conn_id ~= ARGV[1] then return 0 end
redis.call('PEXPIRE', KEYS[1], ARGV[2])
return 1
`)
	deleteRouteScript = goredis.NewScript(`
local raw = redis.call('GET', KEYS[1])
if not raw then return 0 end
local ok, route = pcall(cjson.decode, raw)
if not ok or route.conn_id ~= ARGV[1] then return 0 end
return redis.call('DEL', KEYS[1])
`)
	renewNodeScript = goredis.NewScript(`
if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
return redis.call('PEXPIRE', KEYS[1], ARGV[2])
`)
	deleteNodeScript = goredis.NewScript(`
if redis.call('GET', KEYS[1]) ~= ARGV[1] then return 0 end
return redis.call('DEL', KEYS[1])
`)
)

// RouteKey 返回用户路由键。
func RouteKey(userID string) string { return "im:route:" + userID }

// NodeKey 返回节点存活键。
func NodeKey(nodeID string) string { return "im:node:" + nodeID }

// NotifyChannel 返回目标节点的实时通知频道。
func NotifyChannel(nodeID string) string { return "im:notify:" + nodeID }

// KickChannel 返回目标节点的踢线频道。
func KickChannel(nodeID string) string { return "im:kick:" + nodeID }

// ClaimNode 以 SET NX PX 注册运行时唯一的节点实例。
func (c *Client) ClaimNode(ctx context.Context, nodeID, instanceID string, ttl time.Duration) (bool, error) {
	if ttl <= 0 {
		ttl = routeTTL
	}
	ok, err := c.RDB.SetNX(ctx, NodeKey(nodeID), instanceID, ttl).Result()
	if err != nil {
		return false, fmt.Errorf("claim redis node: %w", err)
	}
	return ok, nil
}

// RenewNode 仅在实例标识仍匹配时续租节点键。
func (c *Client) RenewNode(ctx context.Context, nodeID, instanceID string, ttl time.Duration) (bool, error) {
	if ttl <= 0 {
		ttl = routeTTL
	}
	value, err := renewNodeScript.Run(ctx, c.RDB, []string{NodeKey(nodeID)}, instanceID, ttl.Milliseconds()).Int()
	if err != nil {
		return false, fmt.Errorf("renew redis node: %w", err)
	}
	return value == 1, nil
}

// DeleteNode 仅删除仍由当前实例持有的节点键。
func (c *Client) DeleteNode(ctx context.Context, nodeID, instanceID string) error {
	if err := deleteNodeScript.Run(ctx, c.RDB, []string{NodeKey(nodeID)}, instanceID).Err(); err != nil && !errors.Is(err, goredis.Nil) {
		return fmt.Errorf("delete redis node: %w", err)
	}
	return nil
}

// SetRoute 原子写入新路由并返回被替换的旧路由。
func (c *Client) SetRoute(ctx context.Context, userID string, route Route, ttl time.Duration) (*Route, error) {
	if ttl <= 0 {
		ttl = routeTTL
	}
	encoded, err := json.Marshal(route)
	if err != nil {
		return nil, err
	}
	old, err := setRouteScript.Run(ctx, c.RDB, []string{RouteKey(userID)}, encoded, ttl.Milliseconds()).Text()
	if errors.Is(err, goredis.Nil) || old == "" {
		return nil, nil
	}
	if err != nil {
		return nil, fmt.Errorf("set redis route: %w", err)
	}
	var previous Route
	if err := json.Unmarshal([]byte(old), &previous); err != nil {
		return nil, fmt.Errorf("decode previous redis route: %w", err)
	}
	return &previous, nil
}

// GetRoute 返回当前路由；用户离线时返回 nil, nil。
func (c *Client) GetRoute(ctx context.Context, userID string) (*Route, error) {
	raw, err := c.RDB.Get(ctx, RouteKey(userID)).Bytes()
	if errors.Is(err, goredis.Nil) {
		return nil, nil
	}
	if err != nil {
		return nil, fmt.Errorf("get redis route: %w", err)
	}
	var route Route
	if err := json.Unmarshal(raw, &route); err != nil {
		return nil, fmt.Errorf("decode redis route: %w", err)
	}
	return &route, nil
}

// RenewRoute 仅在 conn_id 仍匹配时续租，旧连接不能延长新连接的路由。
func (c *Client) RenewRoute(ctx context.Context, userID, connID string, ttl time.Duration) (bool, error) {
	value, err := renewRouteScript.Run(ctx, c.RDB, []string{RouteKey(userID)}, connID, ttl.Milliseconds()).Int()
	if err != nil {
		return false, fmt.Errorf("renew redis route: %w", err)
	}
	return value == 1, nil
}

// DeleteRoute 仅在 conn_id 仍匹配时删除，旧连接退出不会误删新路由。
func (c *Client) DeleteRoute(ctx context.Context, userID, connID string) error {
	if err := deleteRouteScript.Run(ctx, c.RDB, []string{RouteKey(userID)}, connID).Err(); err != nil && !errors.Is(err, goredis.Nil) {
		return fmt.Errorf("delete redis route: %w", err)
	}
	return nil
}

// PublishNotification 向目标节点发布轻量通知。
func (c *Client) PublishNotification(ctx context.Context, nodeID string, notification Notification) error {
	payload, err := json.Marshal(notification)
	if err != nil {
		return err
	}
	if err := c.RDB.Publish(ctx, NotifyChannel(nodeID), payload).Err(); err != nil {
		return fmt.Errorf("publish redis notification: %w", err)
	}
	return nil
}

// PublishKick 向目标节点发布旧连接踢除事件。
func (c *Client) PublishKick(ctx context.Context, nodeID string, kick Kick) error {
	payload, err := json.Marshal(kick)
	if err != nil {
		return err
	}
	if err := c.RDB.Publish(ctx, KickChannel(nodeID), payload).Err(); err != nil {
		return fmt.Errorf("publish redis kick: %w", err)
	}
	return nil
}

// Subscribe 订阅一个 Pub/Sub 频道；调用方负责 Close。
func (c *Client) Subscribe(ctx context.Context, channel string) (*goredis.PubSub, error) {
	pubsub := c.RDB.Subscribe(ctx, channel)
	if _, err := pubsub.Receive(ctx); err != nil {
		_ = pubsub.Close()
		return nil, fmt.Errorf("subscribe redis channel %s: %w", channel, err)
	}
	return pubsub, nil
}
