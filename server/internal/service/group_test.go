package service

import (
	"context"
	"errors"
	"slices"
	"testing"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

type invitationGroups struct {
	repository.GroupRepository
	actor   uint64
	checked []uint64
}

func (g *invitationGroups) LockActiveFriends(_ context.Context, actor uint64, ids []uint64) (bool, error) {
	g.actor, g.checked = actor, ids
	return false, nil
}
func (*invitationGroups) LockConversation(context.Context, uint64) (*model.Conversation, error) {
	return &model.Conversation{Type: model.ConversationTypeGroup}, nil
}
func (*invitationGroups) FindMember(context.Context, uint64, uint64) (*model.ConversationMember, error) {
	return &model.ConversationMember{Role: model.MemberRoleAdmin}, nil
}
func (*invitationGroups) ListMembers(context.Context, uint64) ([]repository.GroupMemberDetails, error) {
	return []repository.GroupMemberDetails{{Member: model.ConversationMember{UserID: 1}}}, nil
}

func TestGroupRejectsNonFriendsBeforeWriting(t *testing.T) {
	g := &invitationGroups{}
	svc := NewGroupService(g, directTransactor{})
	ctx := context.Background()
	if _, err := svc.Create(ctx, 1, "讨论组", []uint64{2, 3}); !errors.Is(err, errcode.ErrNotFriends) || g.actor != 1 || !slices.Equal(g.checked, []uint64{2, 3}) {
		t.Fatalf("建群必须校验群主和所有被邀请人的关系: %v", err)
	}
	if err := svc.Invite(ctx, 17, 2, []uint64{1, 3}); !errors.Is(err, errcode.ErrNotFriends) || g.actor != 2 || !slices.Equal(g.checked, []uint64{3}) {
		t.Fatalf("邀请只校验管理员与新成员的好友关系: %v", err)
	}
}
