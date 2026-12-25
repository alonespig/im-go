package middleware

import (
	"context"
	"errors"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"

	"github.com/gin-gonic/gin"

	"goim/pkg/errcode"
)

type limiterCall struct {
	key    string
	limit  int
	window time.Duration
}

type fakeLimiter struct {
	allow bool
	err   error
	calls []limiterCall
}

func (f *fakeLimiter) Allow(_ context.Context, key string, limit int, window time.Duration) (bool, error) {
	f.calls = append(f.calls, limiterCall{key: key, limit: limit, window: window})
	if f.err != nil {
		return false, f.err
	}
	return f.allow, nil
}

func newRateLimitEngine(limiter RateLimiter, limit int, window time.Duration, keyFunc func(*gin.Context) string, handlerCalled *bool) *gin.Engine {
	r := gin.New()
	r.Use(RequestID())
	r.GET("/limited", RateLimit(limiter, limit, window, keyFunc), func(c *gin.Context) {
		*handlerCalled = true
		c.Status(http.StatusNoContent)
	})
	return r
}

func TestRateLimitAllowsAndPassesKey(t *testing.T) {
	limiter := &fakeLimiter{allow: true}
	handlerCalled := false
	r := newRateLimitEngine(limiter, 20, time.Minute, func(*gin.Context) string { return "im:rate:7:send" }, &handlerCalled)

	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/limited", nil))

	if w.Code != http.StatusNoContent || !handlerCalled {
		t.Fatalf("allowed request status = %d handler=%v", w.Code, handlerCalled)
	}
	if len(limiter.calls) != 1 {
		t.Fatalf("limiter calls = %d, want 1", len(limiter.calls))
	}
	call := limiter.calls[0]
	if call.key != "im:rate:7:send" || call.limit != 20 || call.window != time.Minute {
		t.Fatalf("limiter call = %+v", call)
	}
}

func TestRateLimitRejectsWhenDenied(t *testing.T) {
	limiter := &fakeLimiter{allow: false}
	handlerCalled := false
	r := newRateLimitEngine(limiter, 5, time.Second, func(*gin.Context) string { return "key" }, &handlerCalled)

	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/limited", nil))

	assertResultError(t, w, http.StatusTooManyRequests, errcode.CodeRateLimited)
	if handlerCalled {
		t.Fatalf("handler must not run when rate limited")
	}
	if len(limiter.calls) != 1 {
		t.Fatalf("limiter calls = %d, want 1", len(limiter.calls))
	}
}

func TestRateLimitFailsOpenWhenLimiterErrors(t *testing.T) {
	limiter := &fakeLimiter{err: errors.New("redis unreachable secret detail")}
	handlerCalled := false
	r := newRateLimitEngine(limiter, 5, time.Minute, func(*gin.Context) string { return "key" }, &handlerCalled)

	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/limited", nil))

	if w.Code != http.StatusNoContent || !handlerCalled {
		t.Fatalf("limiter error must fail open, status = %d handler=%v body=%s", w.Code, handlerCalled, w.Body.String())
	}
}

func TestRateLimitSkipsWhenMisconfigured(t *testing.T) {
	cases := []struct {
		name    string
		limiter RateLimiter
		limit   int
		window  time.Duration
		keyFunc func(*gin.Context) string
	}{
		{name: "nil limiter", limiter: nil, limit: 5, window: time.Minute, keyFunc: func(*gin.Context) string { return "key" }},
		{name: "nil key func", limiter: &fakeLimiter{}, limit: 5, window: time.Minute, keyFunc: nil},
		{name: "zero limit", limiter: &fakeLimiter{}, limit: 0, window: time.Minute, keyFunc: func(*gin.Context) string { return "key" }},
		{name: "negative limit", limiter: &fakeLimiter{}, limit: -1, window: time.Minute, keyFunc: func(*gin.Context) string { return "key" }},
		{name: "zero window", limiter: &fakeLimiter{}, limit: 5, window: 0, keyFunc: func(*gin.Context) string { return "key" }},
		{name: "empty key", limiter: &fakeLimiter{}, limit: 5, window: time.Minute, keyFunc: func(*gin.Context) string { return "" }},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			handlerCalled := false
			r := newRateLimitEngine(tc.limiter, tc.limit, tc.window, tc.keyFunc, &handlerCalled)
			w := httptest.NewRecorder()
			r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/limited", nil))
			if w.Code != http.StatusNoContent || !handlerCalled {
				t.Fatalf("misconfigured limiter must be skipped, status = %d handler=%v", w.Code, handlerCalled)
			}
			if limiter, ok := tc.limiter.(*fakeLimiter); ok && len(limiter.calls) != 0 {
				t.Fatalf("limiter must not be called, got %d calls", len(limiter.calls))
			}
		})
	}
}

func TestClientIPRateLimitKey(t *testing.T) {
	var got string
	r := gin.New()
	if err := r.SetTrustedProxies(nil); err != nil {
		t.Fatalf("SetTrustedProxies: %v", err)
	}
	r.GET("/check", func(c *gin.Context) {
		got = ClientIPRateLimitKey("login")(c)
		c.Status(http.StatusOK)
	})
	req := httptest.NewRequest(http.MethodGet, "/check", nil)
	req.RemoteAddr = "192.0.2.10:4321"
	// Proxy headers must be ignored because no trusted proxies are configured.
	req.Header.Set("X-Forwarded-For", "203.0.113.99")
	req.Header.Set("X-Real-IP", "203.0.113.99")
	w := httptest.NewRecorder()
	r.ServeHTTP(w, req)

	if got != "im:rate:auth:login:192.0.2.10" {
		t.Fatalf("key = %q, want im:rate:auth:login:192.0.2.10", got)
	}
}

func TestUserRateLimitKey(t *testing.T) {
	cases := []struct {
		name  string
		set   bool
		value any
		want  string
	}{
		{name: "no user", set: false, want: ""},
		{name: "valid user", set: true, value: uint64(42), want: "im:rate:42:search"},
		{name: "zero user", set: true, value: uint64(0), want: ""},
		{name: "wrong type", set: true, value: "42", want: ""},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			var got string
			r := gin.New()
			r.GET("/check", func(c *gin.Context) {
				if tc.set {
					c.Set(ContextUserIDKey, tc.value)
				}
				got = UserRateLimitKey("search")(c)
				c.Status(http.StatusOK)
			})
			w := httptest.NewRecorder()
			r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/check", nil))
			if w.Code != http.StatusOK {
				t.Fatalf("status = %d", w.Code)
			}
			if got != tc.want {
				t.Fatalf("key = %q, want %q", got, tc.want)
			}
		})
	}
}
