// Package response owns the generic HTTP result envelope and the single
// mapping from business error codes to HTTP status codes.
package response

import (
	"errors"
	"net/http"

	"github.com/gin-gonic/gin"
	"go.uber.org/zap"

	"goim/pkg/errcode"
	"goim/pkg/logger"
	"goim/pkg/utils"
)

// Result is the uniform JSON envelope for every API response.
type Result[T any] struct {
	Code      int    `json:"code"`
	Message   string `json:"message"`
	Data      T      `json:"data"`
	RequestID string `json:"request_id,omitempty"`
}

// PageResult is used for offset-paginated lists.
type PageResult[T any] struct {
	Items    []T   `json:"items"`
	Page     int   `json:"page"`
	PageSize int   `json:"page_size"`
	Total    int64 `json:"total"`
}

// CursorPage is used for incremental message pages. NextSeq is a decimal
// string because all seq values are unsigned 64-bit integers on the wire.
type CursorPage[T any] struct {
	Items   []T    `json:"items"`
	HasMore bool   `json:"has_more"`
	NextSeq string `json:"next_seq"`
}

// codeStatus is the explicit business-code to HTTP-status table. A code that
// is missing here is treated as an unknown internal failure.
var codeStatus = map[int]int{
	errcode.CodeInvalidParams:    http.StatusBadRequest,
	errcode.CodeInternal:         http.StatusInternalServerError,
	errcode.CodeRateLimited:      http.StatusTooManyRequests,
	errcode.CodeUnavailable:      http.StatusServiceUnavailable,
	errcode.CodeRouteNotFound:    http.StatusNotFound,
	errcode.CodeMethodNotAllowed: http.StatusMethodNotAllowed,
	errcode.CodeRequestTooLarge:  http.StatusRequestEntityTooLarge,

	errcode.CodeUnauthenticated: http.StatusUnauthorized,
	errcode.CodeTokenExpired:    http.StatusUnauthorized,
	errcode.CodeForbidden:       http.StatusForbidden,
	errcode.CodeTokenInvalid:    http.StatusUnauthorized,
	errcode.CodeSessionRevoked:  http.StatusUnauthorized,

	errcode.CodeUserNotFound:       http.StatusNotFound,
	errcode.CodeInvalidCredentials: http.StatusUnauthorized,
	errcode.CodeUsernameExists:     http.StatusConflict,
	errcode.CodeUserDisabled:       http.StatusForbidden,

	errcode.CodeNotFriends:             http.StatusForbidden,
	errcode.CodeFriendRequestExists:    http.StatusConflict,
	errcode.CodeFriendRequestNotFound:  http.StatusNotFound,
	errcode.CodeFriendRequestForbidden: http.StatusForbidden,
	errcode.CodeAlreadyFriends:         http.StatusConflict,
	errcode.CodeCannotFriendSelf:       http.StatusBadRequest,
	errcode.CodeFriendRequestHandled:   http.StatusConflict,

	errcode.CodeConversationNotFound:     http.StatusNotFound,
	errcode.CodeNotConversationMember:    http.StatusForbidden,
	errcode.CodeInvalidConversationType:  http.StatusBadRequest,
	errcode.CodeDirectRequiresFriendship: http.StatusForbidden,

	errcode.CodeMessageIDConflict: http.StatusConflict,
	errcode.CodeMessagePayload:    http.StatusBadRequest,
	errcode.CodeMessageNotFound:   http.StatusNotFound,
	errcode.CodeMessageTooLarge:   http.StatusRequestEntityTooLarge,

	errcode.CodeGroupFull:             http.StatusConflict,
	errcode.CodeGroupForbidden:        http.StatusForbidden,
	errcode.CodeGroupOwnerCannotLeave: http.StatusConflict,
	errcode.CodeGroupLimit:            http.StatusConflict,
	errcode.CodeGroupInvalidMember:    http.StatusBadRequest,
	errcode.CodeGroupNotMember:        http.StatusForbidden,

	errcode.CodeFileUploadFailed: http.StatusServiceUnavailable,
	errcode.CodeFileInvalid:      http.StatusBadRequest,
	errcode.CodeFileTooLarge:     http.StatusRequestEntityTooLarge,
	errcode.CodeFileNotFound:     http.StatusNotFound,
	errcode.CodeFileForbidden:    http.StatusForbidden,
	errcode.CodeFileNotReady:     http.StatusConflict,
}

// HTTPStatusForCode returns the HTTP status for a registered business code.
func HTTPStatusForCode(code int) (int, bool) {
	status, ok := codeStatus[code]
	return status, ok
}

// Success writes a 200 response with code 0.
func Success[T any](c *gin.Context, data T) {
	SuccessStatus(c, http.StatusOK, data)
}

// SuccessStatus writes a successful response with an explicit HTTP status
// (for example 201 Created).
func SuccessStatus[T any](c *gin.Context, status int, data T) {
	c.JSON(status, Result[T]{
		Code:      errcode.CodeOK,
		Message:   "ok",
		Data:      data,
		RequestID: requestID(c),
	})
}

// Fail maps err to the response envelope. Known AppError codes keep their
// safe message and HTTP status; everything else becomes the generic internal
// error and the original cause is written only to the internal log.
func Fail(c *gin.Context, err error) {
	rid := requestID(c)
	code := errcode.CodeInternal
	message := errcode.ErrInternal.Message
	status := http.StatusInternalServerError

	var appErr *errcode.AppError
	if errors.As(err, &appErr) {
		if mapped, ok := codeStatus[appErr.Code]; ok && appErr.Message != "" {
			code = appErr.Code
			message = appErr.Message
			status = mapped
		}
	}

	if status >= http.StatusInternalServerError {
		fields := []zap.Field{
			zap.String("request_id", rid),
			zap.Int("code", code),
		}
		if err != nil {
			fields = append(fields, zap.Error(err))
		}
		logger.L().Error("request failed", fields...)
	}

	c.AbortWithStatusJSON(status, Result[any]{
		Code:      code,
		Message:   message,
		Data:      nil,
		RequestID: rid,
	})
}

func requestID(c *gin.Context) string {
	if c == nil {
		return ""
	}
	return c.GetString(utils.RequestIDContextKey)
}
