package handler

import (
	"net/http"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/errcode"
)

// FriendHandler 提供好友申请、好友列表与删除接口。
type FriendHandler struct {
	friends *service.FriendService
}

// NewFriendHandler 创建好友 HTTP 处理器。
func NewFriendHandler(friends *service.FriendService) *FriendHandler {
	return &FriendHandler{friends: friends}
}

// SendRequest 处理发送好友申请请求。
func (h *FriendHandler) SendRequest(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	var req dto.CreateFriendRequest
	if err := bindJSON(c, &req); err != nil {
		response.Fail(c, err)
		return
	}
	targetID, err := parseID(req.TargetUserID, "target_user_id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	request, err := h.friends.SendRequest(c.Request.Context(), userID, targetID, req.Remark)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.SuccessStatus(c, http.StatusCreated, mapper.ToFriendRequestResponse(repository.FriendRequestDetails{Request: *request}))
}

// ListRequests 返回当前用户收到或发出的好友申请分页。
func (h *FriendHandler) ListRequests(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	page, err := parsePositiveQuery(c, "page", defaultPage)
	if err != nil {
		response.Fail(c, err)
		return
	}
	pageSize, err := parsePositiveQuery(c, "page_size", defaultPageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	var status *int8
	if raw, present := c.GetQuery("status"); present && strings.TrimSpace(raw) != "" {
		value, parseErr := strconv.ParseInt(strings.TrimSpace(raw), 10, 8)
		if parseErr != nil {
			response.Fail(c, errcode.ErrInvalidParams.Wrap(parseErr))
			return
		}
		converted := int8(value)
		status = &converted
	}
	items, total, err := h.friends.ListRequests(c.Request.Context(), userID, c.Query("direction"), status, page, pageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, response.PageResult[dto.FriendRequestResponse]{
		Items: mapper.ToFriendRequestResponses(items), Page: page, PageSize: pageSize, Total: total,
	})
}

// Respond 接受、拒绝或取消一条好友申请。
func (h *FriendHandler) Respond(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	requestID, err := parseID(c.Param("id"), "id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	var req dto.RespondFriendRequest
	if err := bindJSON(c, &req); err != nil {
		response.Fail(c, err)
		return
	}
	request, err := h.friends.Respond(c.Request.Context(), userID, requestID, req.Action)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToFriendRequestResponse(repository.FriendRequestDetails{Request: *request}))
}

// ListFriends 返回当前用户好友公开资料分页。
func (h *FriendHandler) ListFriends(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	page, err := parsePositiveQuery(c, "page", defaultPage)
	if err != nil {
		response.Fail(c, err)
		return
	}
	pageSize, err := parsePositiveQuery(c, "page_size", defaultPageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	users, total, err := h.friends.ListFriends(c.Request.Context(), userID, page, pageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, response.PageResult[dto.UserResponse]{
		Items: mapper.ToUserResponses(users), Page: page, PageSize: pageSize, Total: total,
	})
}

// RemoveFriend 删除当前用户与指定用户的好友关系。
func (h *FriendHandler) RemoveFriend(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	friendID, err := parseID(c.Param("user_id"), "user_id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	if err := h.friends.RemoveFriend(c.Request.Context(), userID, friendID); err != nil {
		response.Fail(c, err)
		return
	}
	response.Success[any](c, nil)
}
