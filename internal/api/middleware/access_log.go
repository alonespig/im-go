package middleware

import (
	"time"

	"github.com/gin-gonic/gin"
	"go.uber.org/zap"

	"goim/pkg/logger"
)

// AccessLog records method, path, status and latency. Request bodies, query
// strings and authorization headers are intentionally never logged.
func AccessLog() gin.HandlerFunc {
	return func(c *gin.Context) {
		start := time.Now()
		c.Next()

		path := c.Request.URL.Path
		fields := []zap.Field{
			zap.String("request_id", GetRequestID(c)),
			zap.String("method", c.Request.Method),
			zap.String("path", path),
			zap.Int("status", c.Writer.Status()),
			zap.Int64("latency_ms", time.Since(start).Milliseconds()),
			zap.String("client_ip", c.ClientIP()),
		}
		if path == "/healthz" || path == "/readyz" {
			logger.L().Debug("http request", fields...)
			return
		}
		logger.L().Info("http request", fields...)
	}
}
