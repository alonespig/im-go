package handler

import (
	"net/http"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/service"
	"goim/pkg/errcode"
)

// ConversationHandler 提供会话创建与摘要接口。
type ConversationHandler struct {
	conversations *service.ConversationService
}

// NewConversationHandler 创建会话 HTTP 处理器。
func NewConversationHandler(conversations *service.ConversationService) *ConversationHandler {
	return &ConversationHandler{conversations: conversations}
}

// CreateDirect 获取或创建当前用户与好友的唯一单聊会话。
func (h *ConversationHandler) CreateDirect(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	var req dto.CreateDirectConversationRequest
	if err := bindJSON(c, &req); err != nil {
		response.Fail(c, err)
		return
	}
	peerID, err := parseID(req.PeerUserID, "peer_user_id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	result, err := h.conversations.CreateDirect(c.Request.Context(), userID, peerID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.SuccessStatus(c, http.StatusOK, mapper.ToDirectConversationResponse(result))
}

// List 返回当前用户所有可访问会话摘要，供登录/重连/周期对账。
func (h *ConversationHandler) List(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	summaries, err := h.conversations.List(c.Request.Context(), userID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToConversationSummaryResponses(summaries))
}
