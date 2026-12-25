// Package worker 实现 Outbox 发布与 Kafka 事件分发等后台任务。
package worker

import (
	"context"
	"encoding/json"
	"errors"
	"fmt"
	"math/rand/v2"
	"strconv"
	"time"

	"go.uber.org/zap"

	"goim/internal/repository"
	"goim/pkg/logger"
)

const (
	// EventTypeMessageCreated 是消息入库事件类型。
	EventTypeMessageCreated = "message.created"
	// MaxPublishAttempts 包含首次投递及最多 10 次自动重试。
	MaxPublishAttempts = 11
	defaultScanPeriod  = time.Second
	defaultClaimLimit  = 32
	defaultLease       = 30 * time.Second
)

// MessageCreatedEvent 是 Outbox 与 Kafka 共享的版本化事件结构。
type MessageCreatedEvent struct {
	Version        int    `json:"version"`
	EventID        string `json:"event_id"`
	EventType      string `json:"event_type"`
	MessageID      string `json:"message_id"`
	ConversationID string `json:"conversation_id"`
	Seq            string `json:"seq"`
	CreatedAt      string `json:"created_at"`
}

// ParseMessageCreatedEvent 校验 Kafka payload 的版本、类型与规范十进制 ID。
func ParseMessageCreatedEvent(payload []byte) (MessageCreatedEvent, error) {
	var event MessageCreatedEvent
	if err := json.Unmarshal(payload, &event); err != nil {
		return event, fmt.Errorf("decode message.created event: %w", err)
	}
	if event.Version != 1 || event.EventType != EventTypeMessageCreated || event.EventID == "" {
		return event, errors.New("invalid message.created event metadata")
	}
	for _, raw := range []string{event.MessageID, event.ConversationID, event.Seq} {
		value, err := strconv.ParseUint(raw, 10, 64)
		if err != nil || value == 0 {
			return event, errors.New("invalid message.created event id")
		}
	}
	return event, nil
}

// Publisher 抽象 Kafka 同步生产者，便于故障注入测试。
type Publisher interface {
	Publish(ctx context.Context, key, value []byte) error
}

// OutboxWorker 周期领取并发布待处理 Outbox，按租约 token 完成状态更新。
type OutboxWorker struct {
	outbox     repository.OutboxRepository
	publisher  Publisher
	scanPeriod time.Duration
	claimLimit int
	lease      time.Duration
	now        func() time.Time
	jitter     func() float64
}

// NewOutboxWorker 创建 Outbox Worker。
func NewOutboxWorker(outbox repository.OutboxRepository, publisher Publisher) *OutboxWorker {
	return &OutboxWorker{
		outbox: outbox, publisher: publisher, scanPeriod: defaultScanPeriod,
		claimLimit: defaultClaimLimit, lease: defaultLease, now: time.Now, jitter: rand.Float64,
	}
}

// Run 立即扫描一次，之后按约 1 秒周期运行，并在 context 取消后退出。
func (w *OutboxWorker) Run(ctx context.Context) {
	for {
		if err := w.scan(ctx); err != nil && ctx.Err() == nil {
			logger.L().Warn("outbox scan failed", zap.Error(err))
		}
		timer := time.NewTimer(w.scanPeriod)
		select {
		case <-ctx.Done():
			timer.Stop()
			return
		case <-timer.C:
		}
	}
}

func (w *OutboxWorker) scan(ctx context.Context) error {
	now := w.now().UTC()
	claims, err := w.outbox.ClaimDue(ctx, now, w.lease, w.claimLimit)
	if err != nil {
		return err
	}
	for _, claim := range claims {
		if ctx.Err() != nil {
			return ctx.Err()
		}
		event, parseErr := ParseMessageCreatedEvent(claim.Payload)
		if parseErr != nil {
			_, markErr := w.outbox.MarkRetry(ctx, claim.EventID, claim.ClaimToken, now, true)
			if markErr != nil {
				logger.L().Error("mark malformed outbox failed", zap.String("event_id", claim.EventID), zap.Error(markErr))
			}
			continue
		}
		publishErr := w.publisher.Publish(ctx, []byte(event.ConversationID), claim.Payload)
		if publishErr == nil {
			updated, err := w.outbox.MarkPublished(ctx, claim.EventID, claim.ClaimToken, w.now().UTC())
			if err != nil {
				logger.L().Error("mark outbox published failed",
					zap.String("event_id", claim.EventID),
					zap.String("conversation_id", event.ConversationID),
					zap.Error(err),
				)
			} else if !updated {
				logger.L().Warn("outbox publish lease was lost", zap.String("event_id", claim.EventID))
			}
			continue
		}

		failed := claim.Attempts >= MaxPublishAttempts
		nextRetry := w.now().UTC().Add(BackoffDelay(claim.Attempts, w.jitter()))
		if failed {
			nextRetry = w.now().UTC()
		}
		updated, markErr := w.outbox.MarkRetry(ctx, claim.EventID, claim.ClaimToken, nextRetry, failed)
		logger.L().Warn("outbox publish failed",
			zap.String("event_id", claim.EventID),
			zap.String("conversation_id", event.ConversationID),
			zap.String("message_id", event.MessageID),
			zap.Int("attempts", claim.Attempts),
			zap.Bool("permanent", failed),
			zap.Error(publishErr),
		)
		if markErr != nil {
			logger.L().Error("mark outbox retry failed", zap.String("event_id", claim.EventID), zap.Error(markErr))
		} else if !updated {
			logger.L().Warn("outbox retry lease was lost", zap.String("event_id", claim.EventID))
		}
	}
	return nil
}

// BackoffDelay 返回 1、2、4、8、16、32、60 秒上限加 0–25% 抖动的重试间隔。
func BackoffDelay(attempt int, jitter float64) time.Duration {
	steps := [...]time.Duration{
		time.Second, 2 * time.Second, 4 * time.Second, 8 * time.Second,
		16 * time.Second, 32 * time.Second, 60 * time.Second,
	}
	if attempt < 1 {
		attempt = 1
	}
	index := attempt - 1
	if index >= len(steps) {
		index = len(steps) - 1
	}
	if jitter < 0 {
		jitter = 0
	}
	if jitter > 1 {
		jitter = 1
	}
	return steps[index] + time.Duration(float64(steps[index])*0.25*jitter)
}
