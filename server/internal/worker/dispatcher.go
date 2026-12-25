package worker

import (
	"context"
	"errors"
	"strconv"

	"go.uber.org/zap"

	redisstore "goim/internal/infrastructure/redis"
	"goim/internal/model"
	"goim/pkg/logger"
)

// MessageLookup 读取 Kafka 事件对应的权威消息与当前有效成员。
type MessageLookup interface {
	GetForDispatch(ctx context.Context, messageID uint64) (*model.Message, []uint64, error)
}

// RouteResolver 读取用户当前实时路由。
type RouteResolver interface {
	GetRoute(ctx context.Context, userID string) (*redisstore.Route, error)
}

// NotificationPublisher 向目标节点发布轻量通知。
type NotificationPublisher interface {
	PublishNotification(ctx context.Context, nodeID string, notification redisstore.Notification) error
}

// Dispatcher 消费 Kafka message.created，查询 MySQL 与 Redis 后向当前目标节点发布通知。
type Dispatcher struct {
	messages MessageLookup
	routes   RouteResolver
	notifier NotificationPublisher
}

// NewDispatcher 创建事件分发器。
func NewDispatcher(messages MessageLookup, routes RouteResolver, notifier NotificationPublisher) *Dispatcher {
	return &Dispatcher{messages: messages, routes: routes, notifier: notifier}
}

// Handle 处理一条 Kafka 记录。格式永久错误记录后返回 nil 以允许提交 offset；数据库/Redis 暂时错误返回非 nil 以重试。
func (d *Dispatcher) Handle(ctx context.Context, _ []byte, value []byte) error {
	event, err := ParseMessageCreatedEvent(value)
	if err != nil {
		logger.L().Error("drop permanently malformed kafka event", zap.Error(err))
		return nil
	}
	messageID, _ := strconv.ParseUint(event.MessageID, 10, 64)
	message, recipients, err := d.messages.GetForDispatch(ctx, messageID)
	if err != nil {
		return err
	}
	if strconv.FormatUint(message.ConversationID, 10) != event.ConversationID ||
		strconv.FormatInt(message.Seq, 10) != event.Seq {
		logger.L().Error("drop kafka event conflicting with authoritative message",
			zap.String("event_id", event.EventID),
			zap.String("message_id", event.MessageID),
		)
		return nil
	}
	for _, userID := range recipients {
		userKey := strconv.FormatUint(userID, 10)
		route, err := d.routes.GetRoute(ctx, userKey)
		if err != nil {
			return err
		}
		if route == nil {
			continue
		}
		if err := d.notifier.PublishNotification(ctx, route.NodeID, redisstore.Notification{
			MessageID: event.MessageID, ConversationID: event.ConversationID,
			Seq: event.Seq, UserID: userKey, ConnID: route.ConnID,
		}); err != nil {
			if errors.Is(err, context.Canceled) {
				return err
			}
			return err
		}
	}
	return nil
}
