package dto

// CreateGroupRequest 是创建群聊请求体。
type CreateGroupRequest struct {
	Name      string   `json:"name"`
	Avatar    []byte   `json:"avatar,omitempty"`
	MemberIDs []string `json:"member_ids"`
}

// InviteGroupMembersRequest 是邀请群成员请求体。
type InviteGroupMembersRequest struct {
	MemberIDs []string `json:"member_ids"`
}

// SetGroupRoleRequest 是设置管理员/普通成员请求体。
type SetGroupRoleRequest struct {
	Role int8 `json:"role"`
}

// GroupMemberResponse 是群成员的公开资料、角色与可见边界。
type GroupMemberResponse struct {
	UserID    string  `json:"user_id"`
	Username  string  `json:"username"`
	Nickname  string  `json:"nickname"`
	AvatarKey *string `json:"avatar_key"`
	Role      int8    `json:"role"`
	JoinedSeq string  `json:"joined_seq"`
}
