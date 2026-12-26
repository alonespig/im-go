package handler

import (
	"net/http"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/model"
	"goim/internal/service"
	"goim/pkg/errcode"
)

// GroupHandler 提供群创建、成员管理与角色接口。
type GroupHandler struct {
	groups *service.GroupService
}

// NewGroupHandler 创建群组 HTTP 处理器。
func NewGroupHandler(groups *service.GroupService) *GroupHandler {
	return &GroupHandler{groups: groups}
}

// Create 创建群聊并返回会话摘要基础字段。
func (h *GroupHandler) Create(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	var request dto.CreateGroupRequest
	if err := bindJSON(c, &request); err != nil {
		response.Fail(c, err)
		return
	}
	memberIDs, err := parseIDList(request.MemberIDs)
	if err != nil {
		response.Fail(c, err)
		return
	}
	conversation, err := h.groups.CreateWithAvatar(c.Request.Context(), userID, request.Name, memberIDs, request.Avatar)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.SuccessStatus(c, http.StatusCreated, mapper.ToDirectConversationResponse(&service.DirectConversation{
		Conversation: conversation,
		Member: &model.ConversationMember{
			ConversationID: conversation.ID, UserID: userID, Role: model.MemberRoleOwner,
		},
	}))
}

// Avatar 只向当前成员提供自定义群头像。
func (h *GroupHandler) Avatar(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	id, err := parseID(c.Param("id"), "id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	avatar, err := h.groups.Avatar(c.Request.Context(), id, userID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	writeAvatar(c, avatar)
}

// ListMembers 返回群当前成员及角色。
func (h *GroupHandler) ListMembers(c *gin.Context) {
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
	members, err := h.groups.ListMembers(c.Request.Context(), conversationID, userID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToGroupMemberResponses(members))
}

// Invite 邀请成员加入群聊。
func (h *GroupHandler) Invite(c *gin.Context) {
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
	var request dto.InviteGroupMembersRequest
	if err := bindJSON(c, &request); err != nil {
		response.Fail(c, err)
		return
	}
	memberIDs, err := parseIDList(request.MemberIDs)
	if err != nil {
		response.Fail(c, err)
		return
	}
	if err := h.groups.Invite(c.Request.Context(), conversationID, userID, memberIDs); err != nil {
		response.Fail(c, err)
		return
	}
	response.Success[any](c, nil)
}

// Remove 退出或被管理员移除群聊。
func (h *GroupHandler) Remove(c *gin.Context) {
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
	targetID, err := parseID(c.Param("uid"), "uid")
	if err != nil {
		response.Fail(c, err)
		return
	}
	if err := h.groups.RemoveOrLeave(c.Request.Context(), conversationID, userID, targetID); err != nil {
		response.Fail(c, err)
		return
	}
	response.Success[any](c, nil)
}

// SetRole 由群主设置或取消管理员。
func (h *GroupHandler) SetRole(c *gin.Context) {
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
	targetID, err := parseID(c.Param("uid"), "uid")
	if err != nil {
		response.Fail(c, err)
		return
	}
	var request dto.SetGroupRoleRequest
	if err := bindJSON(c, &request); err != nil {
		response.Fail(c, err)
		return
	}
	if err := h.groups.SetRole(c.Request.Context(), conversationID, userID, targetID, request.Role); err != nil {
		response.Fail(c, err)
		return
	}
	response.Success[any](c, nil)
}
