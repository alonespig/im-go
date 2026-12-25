package middleware

import (
	"context"
	"strings"

	"github.com/gin-gonic/gin"

	"goim/internal/api/response"
	"goim/internal/service"
	"goim/pkg/errcode"
)

const (
	// ContextUserIDKey is the Gin context key holding the authenticated user ID.
	ContextUserIDKey = "auth.user_id"
	// ContextSessionIDKey is the Gin context key holding the authenticated
	// session (sid) ID.
	ContextSessionIDKey = "auth.session_id"
)

// Authenticator verifies an access token and returns the request principal.
// It is implemented by the auth service.
type Authenticator interface {
	Authenticate(ctx context.Context, accessToken string) (service.Principal, error)
}

// Auth requires a valid Bearer access token. On success the user and session
// IDs are stored in the Gin context for handlers; otherwise the request is
// rejected with the matching error code and never reaches the handler.
func Auth(authenticator Authenticator) gin.HandlerFunc {
	return func(c *gin.Context) {
		token, ok := bearerToken(c.GetHeader("Authorization"))
		if !ok || authenticator == nil {
			response.Fail(c, errcode.ErrUnauthenticated)
			c.Abort()
			return
		}
		principal, err := authenticator.Authenticate(c.Request.Context(), token)
		if err != nil {
			response.Fail(c, err)
			c.Abort()
			return
		}
		c.Set(ContextUserIDKey, principal.UserID)
		c.Set(ContextSessionIDKey, principal.SessionID)
		c.Next()
	}
}

// bearerToken extracts the token from an "Authorization: Bearer <token>"
// header. The scheme is matched case-insensitively; surrounding whitespace is
// ignored, but a token containing whitespace is rejected.
func bearerToken(header string) (string, bool) {
	parts := strings.Fields(header)
	if len(parts) != 2 || !strings.EqualFold(parts[0], "Bearer") || parts[1] == "" {
		return "", false
	}
	return parts[1], true
}

// CurrentUserID returns the authenticated user ID set by Auth.
func CurrentUserID(c *gin.Context) (uint64, bool) {
	return contextID(c, ContextUserIDKey)
}

// CurrentSessionID returns the authenticated session ID set by Auth.
func CurrentSessionID(c *gin.Context) (uint64, bool) {
	return contextID(c, ContextSessionIDKey)
}

func contextID(c *gin.Context, key string) (uint64, bool) {
	if c == nil {
		return 0, false
	}
	value, ok := c.Get(key)
	if !ok {
		return 0, false
	}
	id, ok := value.(uint64)
	if !ok || id == 0 {
		return 0, false
	}
	return id, true
}
