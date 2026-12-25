package middleware

import (
	"fmt"
	"net/http"
	"runtime/debug"

	"github.com/gin-gonic/gin"

	"goim/internal/api/response"
	"goim/pkg/errcode"
)

// panicError carries the panic value and stack as the internal cause so the
// response package logs the failure exactly once with the stack attached.
type panicError struct {
	value any
	stack []byte
}

func (e *panicError) Error() string {
	return fmt.Sprintf("panic: %v\n%s", e.value, e.stack)
}

// Recovery converts panics into the generic internal error response. Stack
// traces only go to the internal log, never to the client.
func Recovery() gin.HandlerFunc {
	return func(c *gin.Context) {
		defer func() {
			rec := recover()
			if rec == nil {
				return
			}
			if rec == http.ErrAbortHandler {
				panic(rec)
			}
			err := errcode.ErrInternal.Wrap(&panicError{value: rec, stack: debug.Stack()})
			if c.Writer.Written() {
				c.Abort()
				return
			}
			response.Fail(c, err)
		}()
		c.Next()
	}
}
