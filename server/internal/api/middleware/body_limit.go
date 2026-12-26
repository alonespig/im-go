package middleware

import (
	"net/http"

	"github.com/gin-gonic/gin"
)

// MaxJSONBodyBytes 是普通 JSON API 请求体允许的最大字节数。
const MaxJSONBodyBytes int64 = 1 << 20

// MaxRegistrationBytes 为 5 MiB 头像的 Base64 编码与账号字段预留空间。
const MaxRegistrationBytes int64 = 7 << 20

// BodyLimit 使用 http.MaxBytesReader 为后续处理器设置严格的请求体上限。
// 超限错误在读取时返回给处理器，由统一绑定函数映射为 413 业务错误。
func BodyLimit(limit int64) gin.HandlerFunc {
	return func(c *gin.Context) {
		if limit > 0 && c.Request != nil && c.Request.Body != nil {
			c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, limit)
		}
		c.Next()
	}
}
