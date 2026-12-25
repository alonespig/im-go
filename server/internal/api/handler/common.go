package handler

import (
	"errors"
	"net/http"

	"github.com/gin-gonic/gin"

	"goim/pkg/errcode"
)

// bindJSON 统一解析 JSON 请求体，并将限流大小错误与普通格式错误区分为不同业务码。
func bindJSON(c *gin.Context, dst any) error {
	if err := c.ShouldBindJSON(dst); err != nil {
		var maxBytesErr *http.MaxBytesError
		if errors.As(err, &maxBytesErr) {
			return errcode.ErrRequestTooLarge.Wrap(err)
		}
		return errcode.ErrInvalidParams.Wrap(err)
	}
	return nil
}
