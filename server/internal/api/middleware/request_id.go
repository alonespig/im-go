// Package middleware contains Gin middleware for the HTTP API.
package middleware

import (
	"github.com/gin-gonic/gin"

	"goim/pkg/utils"
)

// RequestID accepts a client X-Request-ID when it is well formed, otherwise
// generates a new one. The final value is stored in the Gin context and
// echoed on every response.
func RequestID() gin.HandlerFunc {
	return func(c *gin.Context) {
		id := c.GetHeader(utils.RequestIDHeader)
		if !utils.ValidRequestID(id) {
			id = utils.NewRequestID()
		}
		c.Set(utils.RequestIDContextKey, id)
		c.Header(utils.RequestIDHeader, id)
		c.Next()
	}
}

// GetRequestID returns the request ID stored by RequestID middleware.
func GetRequestID(c *gin.Context) string {
	if c == nil {
		return ""
	}
	return c.GetString(utils.RequestIDContextKey)
}
