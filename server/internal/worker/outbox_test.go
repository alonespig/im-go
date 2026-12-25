package worker

import (
	"context"
	"errors"
	"testing"
	"time"

	"goim/internal/repository"
)

type retryRecord struct {
	eventID string
	next    time.Time
	failed  bool
}

type fakeOutboxRepository struct {
	claims    []repository.OutboxClaim
	published []string
	retries   []retryRecord
}

func (r *fakeOutboxRepository) ClaimDue(context.Context, time.Time, time.Duration, int) ([]repository.OutboxClaim, error) {
	claims := r.claims
	r.claims = nil
	return claims, nil
}

func (r *fakeOutboxRepository) MarkPublished(_ context.Context, eventID, _ string, _ time.Time) (bool, error) {
	r.published = append(r.published, eventID)
	return true, nil
}

func (r *fakeOutboxRepository) MarkRetry(_ context.Context, eventID, _ string, next time.Time, failed bool) (bool, error) {
	r.retries = append(r.retries, retryRecord{eventID: eventID, next: next, failed: failed})
	return true, nil
}

type recordingPublisher struct {
	err      error
	keys     []string
	payloads [][]byte
}

func (p *recordingPublisher) Publish(_ context.Context, key, value []byte) error {
	p.keys = append(p.keys, string(key))
	p.payloads = append(p.payloads, append([]byte(nil), value...))
	return p.err
}

func validEventPayload() []byte {
	return []byte(`{"version":1,"event_id":"evt-1","event_type":"message.created","message_id":"10","conversation_id":"7","seq":"3","created_at":"2026-12-26T00:00:00Z"}`)
}

func TestOutboxWorkerPublishesThenMarksClaim(t *testing.T) {
	now := time.Date(2026, 12, 26, 0, 0, 0, 0, time.UTC)
	repo := &fakeOutboxRepository{claims: []repository.OutboxClaim{{
		EventID: "evt-1", ConversationID: 7, Attempts: 1, ClaimToken: "token", Payload: validEventPayload(),
	}}}
	publisher := &recordingPublisher{}
	worker := NewOutboxWorker(repo, publisher)
	worker.now = func() time.Time { return now }
	worker.jitter = func() float64 { return 0 }
	if err := worker.scan(context.Background()); err != nil {
		t.Fatalf("scan: %v", err)
	}
	if len(repo.published) != 1 || repo.published[0] != "evt-1" || len(repo.retries) != 0 {
		t.Fatalf("成功发布状态不正确: published=%v retries=%v", repo.published, repo.retries)
	}
	if len(publisher.keys) != 1 || publisher.keys[0] != "7" {
		t.Fatalf("Kafka key 必须是 conversation_id，实际=%v", publisher.keys)
	}
}

func TestOutboxWorkerBackoffAndPermanentFailure(t *testing.T) {
	now := time.Date(2026, 12, 26, 0, 0, 0, 0, time.UTC)
	repo := &fakeOutboxRepository{claims: []repository.OutboxClaim{
		{EventID: "retry", ConversationID: 7, Attempts: 2, ClaimToken: "t1", Payload: validEventPayload()},
		{EventID: "failed", ConversationID: 7, Attempts: MaxPublishAttempts, ClaimToken: "t2", Payload: validEventPayload()},
	}}
	publisher := &recordingPublisher{err: errors.New("kafka unavailable")}
	worker := NewOutboxWorker(repo, publisher)
	worker.now = func() time.Time { return now }
	worker.jitter = func() float64 { return 0 }
	if err := worker.scan(context.Background()); err != nil {
		t.Fatalf("scan: %v", err)
	}
	if len(repo.retries) != 2 || len(repo.published) != 0 {
		t.Fatalf("失败结果不正确: retries=%v published=%v", repo.retries, repo.published)
	}
	if repo.retries[0].failed || repo.retries[0].next.Sub(now) != 2*time.Second {
		t.Fatalf("第 2 次尝试失败应按 2 秒退避重试: %+v", repo.retries[0])
	}
	if !repo.retries[1].failed || !repo.retries[1].next.Equal(now) {
		t.Fatalf("第 11 次失败应保留为 failed: %+v", repo.retries[1])
	}
}

func TestMalformedEventIsMarkedPermanentWithoutPublishing(t *testing.T) {
	repo := &fakeOutboxRepository{claims: []repository.OutboxClaim{{
		EventID: "bad", Attempts: 1, ClaimToken: "token", Payload: []byte(`{"version":99}`),
	}}}
	publisher := &recordingPublisher{}
	worker := NewOutboxWorker(repo, publisher)
	if err := worker.scan(context.Background()); err != nil {
		t.Fatalf("scan: %v", err)
	}
	if len(publisher.payloads) != 0 || len(repo.retries) != 1 || !repo.retries[0].failed {
		t.Fatalf("永久格式错误不得发布且应标记 failed: publisher=%v retries=%v", publisher.payloads, repo.retries)
	}
}

func TestBackoffDelayCapsBaseAndJitter(t *testing.T) {
	if got := BackoffDelay(1, 0); got != time.Second {
		t.Fatalf("attempt 1 = %v", got)
	}
	if got := BackoffDelay(99, 1); got != 75*time.Second {
		t.Fatalf("最大退避含 25%% 抖动应为 75 秒，实际=%v", got)
	}
}
