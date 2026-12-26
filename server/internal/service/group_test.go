package service

import (
	"context"
	"errors"
	"io"
	"slices"
	"testing"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/testutil"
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

type avatarGroupRepo struct {
	invitationGroups
	group *model.Conversation
}

func (r *avatarGroupRepo) LockActiveFriends(context.Context, uint64, []uint64) (bool, error) {
	return true, nil
}
func (r *avatarGroupRepo) CreateGroup(_ context.Context, c *model.Conversation) error {
	c.ID = 42
	r.group = c
	return nil
}
func (r *avatarGroupRepo) CreateMember(context.Context, *model.ConversationMember) error { return nil }
func (r *avatarGroupRepo) FindGroupForMember(_ context.Context, id, uid uint64) (*model.Conversation, error) {
	if id != 42 || uid != 2 {
		return nil, repository.ErrNotFound
	}
	return r.group, nil
}

func TestGroupAvatar(t *testing.T) {
	ctx := context.Background()
	repo := &avatarGroupRepo{}
	svc := NewGroupService(repo, directTransactor{})
	store := newFakeObjectStore()
	svc.SetObjectStore(store)
	create := func(data []byte) error {
		_, err := svc.CreateWithAvatar(ctx, 1, "讨论组", []uint64{2}, data)
		return err
	}
	if err := create(nil); err != nil || repo.group.AvatarKey != nil {
		t.Fatalf("默认头像: %v", err)
	}
	if _, err := svc.Avatar(ctx, 42, 2); !errors.Is(err, errcode.ErrFileNotFound) {
		t.Fatal(err)
	}
	if !errors.Is(create([]byte("bad")), errcode.ErrFileInvalid) || !errors.Is(create(make([]byte, MaxAvatarBytes+1)), errcode.ErrFileTooLarge) {
		t.Fatal("没有拒绝非法头像")
	}
	rejected := NewGroupService(&invitationGroups{}, directTransactor{})
	rejected.SetObjectStore(store)
	if _, err := rejected.CreateWithAvatar(ctx, 1, "讨论组", []uint64{2}, testutil.Avatar()); !errors.Is(err, errcode.ErrNotFriends) || len(store.objects) != 0 {
		t.Fatalf("建群失败后应清理头像: %v", err)
	}
	if err := create(testutil.Avatar()); err != nil || repo.group.AvatarKey == nil {
		t.Fatalf("创建失败: %v", err)
	}
	if _, err := svc.Avatar(ctx, 42, 3); !errors.Is(err, errcode.ErrGroupNotMember) {
		t.Fatal("未拒绝非成员")
	}
	image, err := svc.Avatar(ctx, 42, 2)
	if err != nil {
		t.Fatal(err)
	}
	defer image.Reader.Close()
	data, err := io.ReadAll(image.Reader)
	if err != nil || !slices.Equal(data, testutil.Avatar()) {
		t.Fatalf("群头像内容不一致: %v", err)
	}
}
