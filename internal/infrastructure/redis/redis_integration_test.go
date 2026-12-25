// Package redis_test contains integration tests that run against an isolated
// Redis instance. They are skipped unless GOIM_TEST_REDIS_ADDR is set.
package redis_test

import (
	"context"
	"fmt"
	"os"
	"strings"
	"sync"
	"testing"
	"time"

	"goim/internal/infrastructure/redis"
	"goim/pkg/config"
)

const testRedisAddrEnv = "GOIM_TEST_REDIS_ADDR"

func TestRedisRateLimiterIntegration(t *testing.T) {
	addr := strings.TrimSpace(os.Getenv(testRedisAddrEnv))
	if addr == "" {
		t.Skipf("%s is not set; skipping Redis integration test", testRedisAddrEnv)
	}

	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()

	client, err := redis.Open(ctx, config.RedisConfig{Addr: addr})
	if err != nil {
		t.Fatalf("open redis: %v", err)
	}
	t.Cleanup(func() { _ = client.Close() })
	if err := client.Ping(ctx); err != nil {
		t.Fatalf("ping redis: %v", err)
	}

	baseKey := fmt.Sprintf("goim:test:ratelimit:%d", time.Now().UnixNano())
	otherKey := baseKey + ":other"
	disabledKey := baseKey + ":disabled"
	shortKey := baseKey + ":short"
	concurrentKey := baseKey + ":concurrent"
	t.Cleanup(func() {
		cleanupCtx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancel()
		_ = client.RDB.Del(cleanupCtx, baseKey, otherKey, disabledKey, shortKey, concurrentKey).Err()
	})

	// Fixed window: the first two calls are allowed, the third is denied.
	window := time.Second
	for i := 0; i < 2; i++ {
		allowed, err := client.Allow(ctx, baseKey, 2, window)
		if err != nil || !allowed {
			t.Fatalf("allow #%d = (%v, %v), want (true, nil)", i+1, allowed, err)
		}
	}
	allowed, err := client.Allow(ctx, baseKey, 2, window)
	if err != nil || allowed {
		t.Fatalf("allow #3 = (%v, %v), want (false, nil)", allowed, err)
	}
	pttl, err := client.RDB.PTTL(ctx, baseKey).Result()
	if err != nil {
		t.Fatalf("pttl: %v", err)
	}
	if pttl <= 0 || pttl > window {
		t.Fatalf("pttl = %v, want within (0, %v]", pttl, window)
	}

	// A separate key has an independent counter.
	allowed, err = client.Allow(ctx, otherKey, 1, window)
	if err != nil || !allowed {
		t.Fatalf("allow other key = (%v, %v), want (true, nil)", allowed, err)
	}

	// Misconfigured limits are no-ops and must not touch Redis.
	if allowed, err := client.Allow(ctx, disabledKey, 0, window); err != nil || !allowed {
		t.Fatalf("zero limit allow = (%v, %v), want (true, nil)", allowed, err)
	}
	if allowed, err := client.Allow(ctx, disabledKey, 5, 0); err != nil || !allowed {
		t.Fatalf("zero window allow = (%v, %v), want (true, nil)", allowed, err)
	}
	exists, err := client.RDB.Exists(ctx, disabledKey).Result()
	if err != nil || exists != 0 {
		t.Fatalf("misconfigured limits must not create keys, exists=%d err=%v", exists, err)
	}

	// After the window expires the counter resets.
	shortWindow := 250 * time.Millisecond
	allowed, err = client.Allow(ctx, shortKey, 1, shortWindow)
	if err != nil || !allowed {
		t.Fatalf("short window allow #1 = (%v, %v), want (true, nil)", allowed, err)
	}
	allowed, err = client.Allow(ctx, shortKey, 1, shortWindow)
	if err != nil || allowed {
		t.Fatalf("short window allow #2 = (%v, %v), want (false, nil)", allowed, err)
	}
	deadline := time.Now().Add(3 * time.Second)
	for {
		ttl, err := client.RDB.PTTL(ctx, shortKey).Result()
		if err != nil {
			t.Fatalf("pttl after expiry: %v", err)
		}
		if ttl <= 0 {
			break
		}
		if time.Now().After(deadline) {
			t.Fatalf("rate limit key did not expire within 3s (pttl %v)", ttl)
		}
		time.Sleep(20 * time.Millisecond)
	}
	allowed, err = client.Allow(ctx, shortKey, 1, shortWindow)
	if err != nil || !allowed {
		t.Fatalf("allow after window expiry = (%v, %v), want (true, nil)", allowed, err)
	}

	// Concurrent calls must not exceed the limit.
	const (
		limit       = 5
		concurrents = 20
	)
	var wg sync.WaitGroup
	results := make(chan bool, concurrents)
	for i := 0; i < concurrents; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			allowed, err := client.Allow(ctx, concurrentKey, limit, time.Minute)
			if err != nil {
				t.Errorf("concurrent allow: %v", err)
				return
			}
			results <- allowed
		}()
	}
	wg.Wait()
	close(results)
	granted := 0
	for ok := range results {
		if ok {
			granted++
		}
	}
	if granted != limit {
		t.Fatalf("concurrent grants = %d, want exactly %d", granted, limit)
	}
}
