// Package redis owns the process-wide Redis client used for routing, caching,
// rate limiting and node notifications.
package redis

import (
	"context"
	"fmt"
	"time"

	goredis "github.com/redis/go-redis/v9"

	"goim/pkg/config"
)

const (
	dialTimeout  = 5 * time.Second
	readTimeout  = 3 * time.Second
	writeTimeout = 3 * time.Second
	pingTimeout  = 5 * time.Second
)

// allowScript atomically increments the counter and sets the expire on first
// increment, so a crash between INCR and PEXPIRE cannot leave a key forever.
var allowScript = goredis.NewScript(`
local current = redis.call('INCR', KEYS[1])
if current == 1 then
  redis.call('PEXPIRE', KEYS[1], ARGV[1])
end
return current
`)

// Client wraps the go-redis client.
type Client struct {
	RDB *goredis.Client
}

// Open creates the client and verifies connectivity.
func Open(ctx context.Context, cfg config.RedisConfig) (*Client, error) {
	rdb := goredis.NewClient(&goredis.Options{
		Addr:         cfg.Addr,
		Password:     cfg.Password,
		DB:           cfg.DB,
		DialTimeout:  dialTimeout,
		ReadTimeout:  readTimeout,
		WriteTimeout: writeTimeout,
		PoolSize:     20,
		MinIdleConns: 2,
	})
	pingCtx, cancel := context.WithTimeout(ctx, pingTimeout)
	defer cancel()
	if err := rdb.Ping(pingCtx).Err(); err != nil {
		_ = rdb.Close()
		return nil, fmt.Errorf("ping redis: %w", err)
	}
	return &Client{RDB: rdb}, nil
}

// Ping verifies connectivity.
func (c *Client) Ping(ctx context.Context) error {
	pingCtx, cancel := context.WithTimeout(ctx, pingTimeout)
	defer cancel()
	return c.RDB.Ping(pingCtx).Err()
}

// Close releases the connection pool.
func (c *Client) Close() error {
	if c == nil || c.RDB == nil {
		return nil
	}
	return c.RDB.Close()
}

// Allow is a fixed-window limiter: it permits at most limit events per key
// within window. It returns true when the event is allowed.
func (c *Client) Allow(ctx context.Context, key string, limit int, window time.Duration) (bool, error) {
	if c == nil || c.RDB == nil {
		return true, nil
	}
	if limit <= 0 || window <= 0 {
		return true, nil
	}
	count, err := allowScript.Run(ctx, c.RDB, []string{key}, window.Milliseconds()).Int64()
	if err != nil {
		return false, fmt.Errorf("redis rate limit: %w", err)
	}
	return count <= int64(limit), nil
}
