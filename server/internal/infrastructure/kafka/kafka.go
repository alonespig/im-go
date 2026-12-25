// Package kafka 封装消息创建事件的 Kafka 生产与手动提交消费。
package kafka

import (
	"context"
	"errors"
	"fmt"
	"time"

	kafkago "github.com/segmentio/kafka-go"
	"go.uber.org/zap"

	"goim/pkg/config"
	"goim/pkg/logger"
)

const (
	publishTimeout = 8 * time.Second
	retryBackoff   = time.Second
)

// Producer 使用同步 WriteMessages 等待 broker 确认，acks 固定为 all。
type Producer struct {
	writer *kafkago.Writer
}

// NewProducer 创建按 conversation_id 哈希分区并等待全部副本确认的写入器。
func NewProducer(cfg config.KafkaConfig) *Producer {
	return &Producer{writer: &kafkago.Writer{
		Addr:                   kafkago.TCP(cfg.Brokers...),
		Topic:                  cfg.Topic,
		Balancer:               &kafkago.Hash{},
		RequiredAcks:           kafkago.RequireAll,
		Async:                  false,
		AllowAutoTopicCreation: true,
		BatchTimeout:           10 * time.Millisecond,
	}}
}

// Publish 同步发布一条事件；返回 nil 仅表示 broker 已确认写入。
func (p *Producer) Publish(ctx context.Context, key, value []byte) error {
	if p == nil || p.writer == nil {
		return errors.New("kafka producer is not configured")
	}
	publishCtx, cancel := context.WithTimeout(ctx, publishTimeout)
	defer cancel()
	if err := p.writer.WriteMessages(publishCtx, kafkago.Message{Key: key, Value: value}); err != nil {
		return fmt.Errorf("publish kafka message: %w", err)
	}
	return nil
}

// Close 关闭 Kafka 写入器。
func (p *Producer) Close() error {
	if p == nil || p.writer == nil {
		return nil
	}
	return p.writer.Close()
}

// Handler 处理一条 Kafka 记录；只有返回 nil 才提交对应 offset。
type Handler func(ctx context.Context, key, value []byte) error

// Consumer 使用同一消费组手动 FetchMessage 并在业务处理成功后 CommitMessages。
type Consumer struct {
	reader *kafkago.Reader
}

// NewConsumer 创建消费组读取器。
func NewConsumer(cfg config.KafkaConfig) *Consumer {
	return &Consumer{reader: kafkago.NewReader(kafkago.ReaderConfig{
		Brokers:        cfg.Brokers,
		GroupID:        cfg.GroupID,
		Topic:          cfg.Topic,
		MinBytes:       1,
		MaxBytes:       10 << 20,
		MaxWait:        500 * time.Millisecond,
		GroupBalancers: []kafkago.GroupBalancer{kafkago.RangeGroupBalancer{}},
	})}
}

// Consume 串行处理分配给当前实例的分区；暂时错误退避重试同一条记录，绝不跳过未成功记录。
func (c *Consumer) Consume(ctx context.Context, handler Handler) error {
	if c == nil || c.reader == nil {
		return errors.New("kafka consumer is not configured")
	}
	for {
		message, err := c.reader.FetchMessage(ctx)
		if err != nil {
			if ctx.Err() != nil || errors.Is(err, context.Canceled) {
				return nil
			}
			logger.L().Warn("kafka fetch failed", zap.Error(err))
			if err := waitRetry(ctx); err != nil {
				return nil
			}
			continue
		}
		for {
			if err := handler(ctx, message.Key, message.Value); err == nil {
				break
			} else {
				logger.L().Warn("kafka event handling failed",
					zap.Int64("offset", message.Offset),
					zap.String("topic", message.Topic),
					zap.Error(err),
				)
			}
			if err := waitRetry(ctx); err != nil {
				return nil
			}
		}
		if err := c.reader.CommitMessages(ctx, message); err != nil {
			if ctx.Err() != nil {
				return nil
			}
			return fmt.Errorf("commit kafka offset: %w", err)
		}
	}
}

func waitRetry(ctx context.Context) error {
	timer := time.NewTimer(retryBackoff)
	defer timer.Stop()
	select {
	case <-ctx.Done():
		return ctx.Err()
	case <-timer.C:
		return nil
	}
}

// Close 关闭消费者与其网络连接。
func (c *Consumer) Close() error {
	if c == nil || c.reader == nil {
		return nil
	}
	return c.reader.Close()
}
