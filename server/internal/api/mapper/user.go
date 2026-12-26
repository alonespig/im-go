// Package mapper converts business models to DTOs. Mappers build DTOs only:
// they never touch Gin, the database or expose private ORM fields.
package mapper

import (
	"encoding/json"
	"strconv"

	"goim/internal/api/dto"
	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
)

// ToMessageResponse 将权威消息实体转换为实时协议和历史接口共用的 DTO。
func ToMessageResponse(message model.Message) dto.MessageResponse {
	content := json.RawMessage(message.Content)
	if len(content) == 0 || !json.Valid(content) {
		content = json.RawMessage(`{}`)
	}
	response := dto.MessageResponse{
		ID:             strconv.FormatUint(message.ID, 10),
		ConversationID: strconv.FormatUint(message.ConversationID, 10),
		SenderID:       strconv.FormatUint(message.SenderID, 10),
		ClientMsgID:    message.ClientMsgID,
		Seq:            strconv.FormatInt(message.Seq, 10),
		MsgType:        message.MsgType,
		Content:        content,
		CreatedAt:      message.CreatedAt.UTC(),
	}
	if message.Attachment != nil && message.Attachment.MessageID != nil &&
		*message.Attachment.MessageID == message.ID &&
		message.Attachment.Status == model.AttachmentStatusBound {
		response.Attachment = &dto.MessageAttachmentDetail{
			ID:       strconv.FormatUint(message.Attachment.ID, 10),
			FileName: message.Attachment.FileName,
			Mime:     message.Attachment.Mime,
			Size:     strconv.FormatInt(message.Attachment.SizeBytes, 10),
		}
	}
	return response
}

// ToMessageResponses 批量转换消息并保证空列表编码为 []。
func ToMessageResponses(messages []model.Message) []dto.MessageResponse {
	responses := make([]dto.MessageResponse, 0, len(messages))
	for _, message := range messages {
		responses = append(responses, ToMessageResponse(message))
	}
	return responses
}

// ToFriendRequestResponse 将好友申请记录转换为不泄露内部信息的 DTO。
func ToFriendRequestResponse(details repository.FriendRequestDetails) dto.FriendRequestResponse {
	request := details.Request
	response := dto.FriendRequestResponse{
		ID:          strconv.FormatUint(request.ID, 10),
		RequesterID: strconv.FormatUint(request.RequesterID, 10),
		TargetID:    strconv.FormatUint(request.TargetID, 10),
		Remark:      request.Remark,
		Status:      request.Status,
		CreatedAt:   request.CreatedAt.UTC(),
		UpdatedAt:   request.UpdatedAt.UTC(),
	}
	if details.Requester != nil {
		requester := ToUserResponse(*details.Requester)
		response.Requester = &requester
	}
	if details.Target != nil {
		target := ToUserResponse(*details.Target)
		response.Target = &target
	}
	return response
}

// ToFriendRequestResponses 批量转换好友申请记录并保证空列表编码为 []。
func ToFriendRequestResponses(details []repository.FriendRequestDetails) []dto.FriendRequestResponse {
	responses := make([]dto.FriendRequestResponse, 0, len(details))
	for _, detail := range details {
		responses = append(responses, ToFriendRequestResponse(detail))
	}
	return responses
}

// ToDirectConversationResponse 将单聊聚合结果转换为当前用户视角的会话 DTO。
func ToDirectConversationResponse(result *service.DirectConversation) dto.ConversationResponse {
	if result == nil || result.Conversation == nil || result.Member == nil {
		return dto.ConversationResponse{}
	}
	conversation := result.Conversation
	member := result.Member
	response := dto.ConversationResponse{
		ID:            strconv.FormatUint(conversation.ID, 10),
		Type:          conversation.Type,
		Name:          conversation.Name,
		AvatarKey:     conversation.AvatarKey,
		JoinedSeq:     strconv.FormatInt(member.JoinedSeq, 10),
		LastSeq:       strconv.FormatInt(conversation.NextSeq-1, 10),
		LastReadSeq:   strconv.FormatInt(member.LastReadSeq, 10),
		UnreadCount:   "0",
		LastMessageAt: conversation.LastMessageAt,
		CreatedAt:     conversation.CreatedAt.UTC(),
		UpdatedAt:     conversation.UpdatedAt.UTC(),
	}
	if conversation.OwnerID != nil {
		owner := strconv.FormatUint(*conversation.OwnerID, 10)
		response.OwnerID = &owner
	}
	if conversation.LastMessageID != nil {
		messageID := strconv.FormatUint(*conversation.LastMessageID, 10)
		response.LastMessageID = &messageID
	}
	if result.Peer != nil {
		response.Peer = ToUserResponse(*result.Peer)
	}
	return response
}

// ToConversationSummaryResponse 转换当前用户会话摘要，包含最后一条消息与未读数。
func ToConversationSummaryResponse(summary repository.ConversationSummary) dto.ConversationResponse {
	if summary.Conversation == nil || summary.Member == nil {
		return dto.ConversationResponse{}
	}
	response := ToDirectConversationResponse(&service.DirectConversation{
		Conversation: summary.Conversation,
		Member:       summary.Member,
		Peer:         summary.Peer,
	})
	response.UnreadCount = strconv.FormatInt(summary.UnreadCount, 10)
	if summary.LastMessage != nil {
		message := ToMessageResponse(*summary.LastMessage)
		response.LastMessage = &message
	}
	return response
}

// ToConversationSummaryResponses 批量转换会话摘要并保证空数组编码为 []。
func ToConversationSummaryResponses(summaries []repository.ConversationSummary) []dto.ConversationResponse {
	responses := make([]dto.ConversationResponse, 0, len(summaries))
	for _, summary := range summaries {
		responses = append(responses, ToConversationSummaryResponse(summary))
	}
	return responses
}

// ToUserResponse converts a user model to its public DTO.
func ToUserResponse(user model.User) dto.UserResponse {
	return dto.UserResponse{
		ID:        strconv.FormatUint(user.ID, 10),
		Username:  user.Username,
		Nickname:  user.Nickname,
		AvatarKey: user.AvatarKey,
		Status:    user.Status,
		CreatedAt: user.CreatedAt.UTC(),
		UpdatedAt: user.UpdatedAt.UTC(),
	}
}

// ToUserResponses converts a slice of users, always returning a non-nil slice
// so JSON encodes an empty list as [].
func ToUserResponses(users []model.User) []dto.UserResponse {
	out := make([]dto.UserResponse, 0, len(users))
	for _, u := range users {
		out = append(out, ToUserResponse(u))
	}
	return out
}

// ToLoginResponse converts a login result to its DTO.
func ToLoginResponse(result *service.LoginResult) dto.LoginResponse {
	if result == nil {
		return dto.LoginResponse{}
	}
	resp := dto.LoginResponse{
		AccessToken:  result.AccessToken,
		RefreshToken: result.RefreshToken,
		ExpiresAt:    result.ExpiresAt.UTC(),
	}
	if result.User != nil {
		resp.User = ToUserResponse(*result.User)
	}
	return resp
}

// ToTokenResponse converts a refreshed token pair to its DTO.
func ToTokenResponse(pair *service.TokenPair) dto.TokenResponse {
	if pair == nil {
		return dto.TokenResponse{}
	}
	return dto.TokenResponse{
		AccessToken:  pair.AccessToken,
		RefreshToken: pair.RefreshToken,
		ExpiresAt:    pair.ExpiresAt.UTC(),
	}
}

// ToGroupMemberResponses 将群成员与公开资料转换为 DTO，不暴露内部游标和 ORM 字段。
func ToGroupMemberResponses(details []repository.GroupMemberDetails) []dto.GroupMemberResponse {
	responses := make([]dto.GroupMemberResponse, 0, len(details))
	for _, detail := range details {
		responses = append(responses, dto.GroupMemberResponse{
			UserID:    strconv.FormatUint(detail.Member.UserID, 10),
			Username:  detail.User.Username,
			Nickname:  detail.User.Nickname,
			AvatarKey: detail.User.AvatarKey,
			Role:      detail.Member.Role,
			JoinedSeq: strconv.FormatInt(detail.Member.JoinedSeq, 10),
		})
	}
	return responses
}

// ToAttachmentResponse 转换附件公开元数据。
func ToAttachmentResponse(attachment model.Attachment) dto.AttachmentResponse {
	return dto.AttachmentResponse{
		ID: strconv.FormatUint(attachment.ID, 10), FileName: attachment.FileName,
		Mime: attachment.Mime, Size: strconv.FormatInt(attachment.SizeBytes, 10),
		SHA256: attachment.SHA256, Status: attachment.Status, CreatedAt: attachment.CreatedAt.UTC(),
	}
}
