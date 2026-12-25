package handler

import (
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/service"
	"goim/pkg/errcode"
)

// MessageHandler 提供会话历史与增量补拉 HTTP 接口。
type MessageHandler struct {
	messages *service.MessageService
}

// NewMessageHandler 创建消息 HTTP 处理器。
func NewMessageHandler(messages *service.MessageService) *MessageHandler {
	return &MessageHandler{messages: messages}
}

// History 处理 GET /conversations/:id/messages，after_seq 与 before_seq 互斥。
func (h *MessageHandler) History(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	conversationID, err := parseID(c.Param("id"), "id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	afterSeq, err := parseOptionalInt64Query(c, "after_seq")
	if err != nil {
		response.Fail(c, err)
		return
	}
	beforeSeq, err := parseOptionalInt64Query(c, "before_seq")
	if err != nil {
		response.Fail(c, err)
		return
	}
	limit, err := parsePositiveQuery(c, "limit", service.DefaultMessagePageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	page, err := h.messages.History(c.Request.Context(), userID, conversationID, afterSeq, beforeSeq, limit)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, response.CursorPage[dto.MessageResponse]{
		Items:   mapper.ToMessageResponses(page.Items),
		HasMore: page.HasMore,
		NextSeq: strconv.FormatInt(page.NextSeq, 10),
	})
}

func parseOptionalInt64Query(c *gin.Context, name string) (*int64, error) {
	raw, present := c.GetQuery(name)
	if !present || strings.TrimSpace(raw) == "" {
		return nil, nil
	}
	value, err := strconv.ParseInt(strings.TrimSpace(raw), 10, 64)
	if err != nil || value < 0 {
		return nil, errcode.ErrInvalidParams.Wrap(err)
	}
	return &value, nil
}
