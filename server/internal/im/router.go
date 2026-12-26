package im

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"strconv"
	"sync"
	"time"

	goredis "github.com/redis/go-redis/v9"
	"go.uber.org/zap"

	redisstore "goim/internal/infrastructure/redis"
	"goim/pkg/logger"
)

const (
	routeTTL           = 90 * time.Second
	routeRenewInterval = 30 * time.Second
)

// NotificationEncoder 在目标节点按权威消息构造待推送帧，返回 nil 表示用户已无权接收或消息不可见。
type NotificationEncoder func(ctx context.Context, notification redisstore.Notification) []byte

// Router 管理节点租约、用户连接的 Redis 路由、通知订阅与旧连接踢除。
type Router struct {
	store      *redisstore.Client
	hub        *Hub
	nodeID     string
	instanceID string

	notifyMu sync.RWMutex
	encode   NotificationEncoder

	wg sync.WaitGroup
}

// NewRouter 创建分布式路由管理器。
func NewRouter(store *redisstore.Client, hub *Hub, nodeID, instanceID string) *Router {
	return &Router{store: store, hub: hub, nodeID: nodeID, instanceID: instanceID}
}

// SetNotificationEncoder 必须在 Start 前设置，用于订阅回调构造完整 message.push。
func (r *Router) SetNotificationEncoder(encoder NotificationEncoder) {
	r.notifyMu.Lock()
	r.encode = encoder
	r.notifyMu.Unlock()
}

// Start 先注册节点并完成两个 Pub/Sub 订阅，再允许节点对外报告就绪。
func (r *Router) Start(ctx context.Context) error {
	claimed, err := r.store.ClaimNode(ctx, r.nodeID, r.instanceID, routeTTL)
	if err != nil {
		return err
	}
	if !claimed {
		return fmt.Errorf("节点 %s 已有活跃实例，拒绝重复启动", r.nodeID)
	}
	cleanup := func() {
		cleanupCtx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
		defer cancel()
		_ = r.store.DeleteNode(cleanupCtx, r.nodeID, r.instanceID)
	}
	notifyPubSub, err := r.store.Subscribe(ctx, redisstore.NotifyChannel(r.nodeID))
	if err != nil {
		cleanup()
		return err
	}
	kickPubSub, err := r.store.Subscribe(ctx, redisstore.KickChannel(r.nodeID))
	if err != nil {
		_ = notifyPubSub.Close()
		cleanup()
		return err
	}

	r.wg.Add(3)
	go func() {
		defer r.wg.Done()
		r.renewNode(ctx)
	}()
	go func() {
		defer r.wg.Done()
		defer notifyPubSub.Close()
		r.consumeNotifications(ctx, notifyPubSub)
	}()
	go func() {
		defer r.wg.Done()
		defer kickPubSub.Close()
		r.consumeKicks(ctx, kickPubSub)
	}()
	return nil
}

func (r *Router) renewNode(ctx context.Context) {
	ticker := time.NewTicker(routeRenewInterval)
	defer ticker.Stop()
	for {
		select {
		case <-ctx.Done():
			cleanupCtx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
			_ = r.store.DeleteNode(cleanupCtx, r.nodeID, r.instanceID)
			cancel()
			return
		case <-ticker.C:
			renewCtx, cancel := context.WithTimeout(ctx, 3*time.Second)
			ok, err := r.store.RenewNode(renewCtx, r.nodeID, r.instanceID, routeTTL)
			cancel()
			if err != nil {
				logger.L().Warn("renew node lease failed", zap.String("node_id", r.nodeID), zap.Error(err))
			} else if !ok {
				logger.L().Error("node lease lost", zap.String("node_id", r.nodeID), zap.String("instance_id", r.instanceID))
			}
		}
	}
}

func (r *Router) consumeNotifications(ctx context.Context, pubsub *goredis.PubSub) {
	stopWatch := closePubSubOnCancel(ctx, pubsub)
	defer stopWatch()
	for {
		message, err := pubsub.ReceiveMessage(ctx)
		if err != nil {
			if ctx.Err() == nil {
				logger.L().Warn("receive redis notification failed", zap.Error(err))
			}
			return
		}
		notification, err := decodeNotification([]byte(message.Payload))
		if err != nil {
			logger.L().Warn("ignore malformed redis notification", zap.Error(err))
			continue
		}
		r.notifyMu.RLock()
		encoder := r.encode
		r.notifyMu.RUnlock()
		if encoder == nil {
			continue
		}
		callCtx, cancel := context.WithTimeout(ctx, 5*time.Second)
		payload := encoder(callCtx, notification)
		cancel()
		if len(payload) == 0 {
			continue
		}
		userID, err := strconv.ParseUint(notification.UserID, 10, 64)
		if err != nil || userID == 0 {
			continue
		}
		if !r.hub.SendToConnection(userID, notification.ConnID, payload) {
			logger.L().Debug("target connection is no longer local",
				zap.String("user_id", notification.UserID),
				zap.String("conn_id", notification.ConnID),
			)
		}
	}
}

func (r *Router) consumeKicks(ctx context.Context, pubsub *goredis.PubSub) {
	stopWatch := closePubSubOnCancel(ctx, pubsub)
	defer stopWatch()
	for {
		message, err := pubsub.ReceiveMessage(ctx)
		if err != nil {
			if ctx.Err() == nil {
				logger.L().Warn("receive redis kick failed", zap.Error(err))
			}
			return
		}
		var kick redisstore.Kick
		if err := json.Unmarshal([]byte(message.Payload), &kick); err != nil {
			logger.L().Warn("ignore malformed redis kick", zap.Error(err))
			continue
		}
		userID, err := strconv.ParseUint(kick.UserID, 10, 64)
		if err != nil || userID == 0 {
			continue
		}
		r.hub.CloseConnection(userID, kick.ConnID)
	}
}

func closePubSubOnCancel(ctx context.Context, pubsub *goredis.PubSub) func() {
	stopped := make(chan struct{})
	go func() {
		select {
		case <-ctx.Done():
			_ = pubsub.Close()
		case <-stopped:
		}
	}()
	return func() { close(stopped) }
}

// Connect 原子替换用户路由并注册本地连接；旧连接在其他节点时通过 Pub/Sub 踢除。
func (r *Router) Connect(ctx context.Context, userID, sessionID uint64, client *Client) error {
	route := redisstore.Route{
		NodeID: r.nodeID, ConnID: client.ConnID(), SessionID: strconv.FormatUint(sessionID, 10),
	}
	old, err := r.store.SetRoute(ctx, strconv.FormatUint(userID, 10), route, routeTTL)
	if err != nil {
		return err
	}
	if !r.hub.Register(client) {
		_ = r.store.DeleteRoute(ctx, strconv.FormatUint(userID, 10), client.ConnID())
		return errors.New("本地 Hub 正在关闭")
	}
	if old != nil && old.NodeID != "" && old.NodeID != r.nodeID {
		kick := redisstore.Kick{UserID: strconv.FormatUint(userID, 10), ConnID: old.ConnID}
		if err := r.store.PublishKick(ctx, old.NodeID, kick); err != nil {
			logger.L().Warn("publish old connection kick failed",
				zap.String("node_id", old.NodeID),
				zap.String("conn_id", old.ConnID),
				zap.Error(err),
			)
		}
	}
	return nil
}

// Disconnect 只在 Redis route 仍指向当前 conn_id 时删除路由。
func (r *Router) Disconnect(ctx context.Context, userID uint64, client *Client) {
	cleanupCtx, cancel := context.WithTimeout(ctx, 2*time.Second)
	defer cancel()
	if err := r.store.DeleteRoute(cleanupCtx, strconv.FormatUint(userID, 10), client.ConnID()); err != nil {
		logger.L().Warn("delete route on disconnect failed",
			zap.String("conn_id", client.ConnID()),
			zap.Error(err),
		)
	}
}

// OwnsConnection 检查当前连接仍持有全局路由，防止漏掉踢线通知的旧连接继续处理业务。
func (r *Router) OwnsConnection(ctx context.Context, userID, sessionID uint64, client *Client) (bool, error) {
	route, err := r.store.GetRoute(ctx, strconv.FormatUint(userID, 10))
	if err != nil || route == nil {
		return false, err
	}
	return route.NodeID == r.nodeID && route.ConnID == client.ConnID() &&
		route.SessionID == strconv.FormatUint(sessionID, 10), nil
}

// KickSession 查询用户当前路由；只有 route.session_id 与吊销会话一致时才向目标节点发布踢线。
func (r *Router) KickSession(ctx context.Context, userID, sessionID uint64) error {
	userKey := strconv.FormatUint(userID, 10)
	route, err := r.store.GetRoute(ctx, userKey)
	if err != nil || route == nil {
		return err
	}
	routeSessionID, err := strconv.ParseUint(route.SessionID, 10, 64)
	if err != nil || routeSessionID != sessionID {
		return nil
	}
	return r.store.PublishKick(ctx, route.NodeID, redisstore.Kick{UserID: userKey, ConnID: route.ConnID})
}

// PublishReceipt 按当前 Redis route 向在线会话成员发布回执变化，离线成员跳过后由同步摘要恢复。
func (r *Router) PublishReceipt(ctx context.Context, recipients []uint64, notification redisstore.Notification) error {
	var errs []error
	for _, userID := range recipients {
		userKey := strconv.FormatUint(userID, 10)
		route, err := r.store.GetRoute(ctx, userKey)
		if err != nil {
			errs = append(errs, err)
			continue
		}
		if route == nil {
			continue
		}
		target := notification
		target.UserID = userKey
		target.ConnID = route.ConnID
		if err := r.store.PublishNotification(ctx, route.NodeID, target); err != nil {
			errs = append(errs, err)
		}
	}
	return errors.Join(errs...)
}

// RunClientHeartbeat 每 30 秒续租当前路由；路由被新 conn_id 替换时主动关闭旧连接。
func (r *Router) RunClientHeartbeat(ctx context.Context, userID uint64, client *Client) {
	ticker := time.NewTicker(routeRenewInterval)
	defer ticker.Stop()
	consecutiveErrors := 0
	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			renewCtx, cancel := context.WithTimeout(ctx, 3*time.Second)
			ok, err := r.store.RenewRoute(renewCtx, strconv.FormatUint(userID, 10), client.ConnID(), routeTTL)
			cancel()
			if err != nil {
				consecutiveErrors++
				logger.L().Warn("renew route failed", zap.String("conn_id", client.ConnID()), zap.Error(err))
				if consecutiveErrors >= 3 {
					client.Close()
					return
				}
				continue
			}
			consecutiveErrors = 0
			if !ok {
				client.Close()
				return
			}
		}
	}
}

// Wait 等待节点续租与订阅清理协程退出。
func (r *Router) Wait() {
	r.wg.Wait()
}

func decodeNotification(payload []byte) (redisstore.Notification, error) {
	var notification redisstore.Notification
	if err := json.Unmarshal(payload, &notification); err != nil {
		return notification, errors.New("decode redis notification")
	}
	return notification, nil
}
