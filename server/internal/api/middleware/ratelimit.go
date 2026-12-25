package middleware

import (
	"context"
	"strconv"
	"time"

	"github.com/gin-gonic/gin"
	"go.uber.org/zap"

	"goim/internal/api/response"
	"goim/pkg/errcode"
	"goim/pkg/logger"
)

// Rate limiting parameters. They are fixed constants like the other protocol
// parameters in the spec; they are not exposed as configuration items.
const (
	// AuthRateLimitWindow is the fixed window for auth endpoint limits.
	AuthRateLimitWindow = time.Minute
	// RegisterRateLimitPerIP bounds registrations per client address.
	RegisterRateLimitPerIP = 10
	// LoginRateLimitPerIP bounds login attempts per client address.
	LoginRateLimitPerIP = 30
	// RefreshRateLimitPerIP bounds token refresh attempts per client address.
	RefreshRateLimitPerIP = 60

	// SearchRateLimitWindow is the fixed window for user search limits.
	SearchRateLimitWindow = time.Minute
	// SearchRateLimitPerUser bounds searches per authenticated user.
	SearchRateLimitPerUser = 60
)

// RateLimiter is the subset of the Redis client the middleware needs. It is
// implemented by the Redis infrastructure client.
type RateLimiter interface {
	Allow(ctx context.Context, key string, limit int, window time.Duration) (bool, error)
}

// RateLimit limits requests by a key derived from the request. It fails open
// when the limiter is nil or errors, so a Redis outage never takes the API
// down; a denied request gets the rate-limited error (HTTP 429).
func RateLimit(limiter RateLimiter, limit int, window time.Duration, keyFunc func(*gin.Context) string) gin.HandlerFunc {
	return func(c *gin.Context) {
		if limiter == nil || limit <= 0 || window <= 0 || keyFunc == nil {
			c.Next()
			return
		}
		key := keyFunc(c)
		if key == "" {
			c.Next()
			return
		}
		allowed, err := limiter.Allow(c.Request.Context(), key, limit, window)
		if err != nil {
			logger.L().Warn("rate limiter unavailable; failing open",
				zap.String("request_id", GetRequestID(c)),
				zap.String("path", c.Request.URL.Path),
				zap.Error(err),
			)
			c.Next()
			return
		}
		if !allowed {
			response.Fail(c, errcode.ErrRateLimited)
			c.Abort()
			return
		}
		c.Next()
	}
}

// ClientIPRateLimitKey builds a limiter key scoped to the client address.
// Note: the router does not trust proxy headers, so behind Nginx ClientIP is
// the proxy address until trusted proxies are configured for deployment.
func ClientIPRateLimitKey(action string) func(*gin.Context) string {
	return func(c *gin.Context) string {
		return "im:rate:auth:" + action + ":" + c.ClientIP()
	}
}

// UserRateLimitKey builds the spec key im:rate:{uid}:{action} for the
// authenticated user. It returns "" when no user is in context.
func UserRateLimitKey(action string) func(*gin.Context) string {
	return func(c *gin.Context) string {
		uid, ok := CurrentUserID(c)
		if !ok {
			return ""
		}
		return "im:rate:" + strconv.FormatUint(uid, 10) + ":" + action
	}
}
