package handler

import (
	"errors"
	"fmt"
	"net/http"
	"strconv"
	"strings"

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

// parseID 解析网络边界上的正十进制整数字符串，并拒绝零、负数与前导符号。
func parseID(raw, field string) (uint64, error) {
	raw = strings.TrimSpace(raw)
	id, err := strconv.ParseUint(raw, 10, 64)
	if err != nil || id == 0 {
		return 0, errcode.ErrInvalidParams.Wrap(fmt.Errorf("%s 必须是正整数字符串", field))
	}
	return id, nil
}
