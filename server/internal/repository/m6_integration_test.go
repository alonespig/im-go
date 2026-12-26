package repository_test

import (
	"context"
	"errors"
	"testing"
	"time"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/errcode"
)

func TestGroupMembershipRoleAndJoinedSequenceBoundaries(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	ctx := context.Background()
	prefix := testPrefix()
	now := time.Now().UTC()
	users := repository.NewUserRepository(db)
	conversations := repository.NewConversationRepository(db)
	friends := repository.NewFriendRepository(db)
	messages := repository.NewMessageRepository(db)
	groups := repository.NewGroupRepository(db)
	tx := repository.NewTransactor(db)

	members := []model.User{
		testUser(prefix, "o", "Owner", model.UserStatusActive, now),
		testUser(prefix, "a", "Admin", model.UserStatusActive, now),
		testUser(prefix, "m", "Member", model.UserStatusActive, now),
		testUser(prefix, "x", "Outsider", model.UserStatusActive, now),
	}
	userIDs := make([]uint64, 0, len(members))
	for i := range members {
		if err := users.Create(ctx, &members[i]); err != nil {
			t.Fatalf("create group test user: %v", err)
		}
		userIDs = append(userIDs, members[i].ID)
	}
	t.Cleanup(func() { cleanupM2Users(t, db, userIDs...) })
	owner, admin, member, outsider := members[0], members[1], members[2], members[3]
	groupService := service.NewGroupService(groups, tx)
	befriend := func(a, b uint64) {
		low, high := model.OrderedUserPair(a, b)
		if err := friends.CreateFriendship(ctx, &model.Friendship{UserLowID: low, UserHighID: high, CreatedAt: now}); err != nil {
			t.Fatal(err)
		}
	}
	befriend(owner.ID, admin.ID)
	if _, err := groupService.Create(ctx, owner.ID, "研发群", []uint64{admin.ID, member.ID}); !errors.Is(err, errcode.ErrNotFriends) {
		t.Fatalf("不能与陌生人建群: %v", err)
	}
	befriend(owner.ID, member.ID)
	conversation, err := groupService.Create(ctx, owner.ID, "研发群", []uint64{admin.ID, member.ID})
	if err != nil {
		t.Fatalf("create group: %v", err)
	}
	memberService := service.NewMessageService(messages, conversations, friends, tx)
	first, err := memberService.Send(ctx, owner.ID, service.MessageSendInput{
		ClientMsgID: uuid.NewString(), ConversationID: conversation.ID,
		MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"邀请前历史"}`),
	})
	if err != nil || first.Message.Seq != 1 {
		t.Fatalf("send first group message: result=%+v err=%v", first, err)
	}
	if err := groupService.SetRole(ctx, conversation.ID, owner.ID, admin.ID, model.MemberRoleAdmin); err != nil {
		t.Fatalf("promote admin: %v", err)
	}
	befriend(owner.ID, outsider.ID)
	if err := groupService.Invite(ctx, conversation.ID, admin.ID, []uint64{outsider.ID}); !errors.Is(err, errcode.ErrNotFriends) {
		t.Fatalf("管理员不能邀请仅与群主互为好友的人: %v", err)
	}
	befriend(admin.ID, outsider.ID)
	if err := groupService.Invite(ctx, conversation.ID, admin.ID, []uint64{outsider.ID}); err != nil {
		t.Fatalf("admin invite outsider: %v", err)
	}
	outsiderMember, err := groups.FindMember(ctx, conversation.ID, outsider.ID)
	if err != nil || outsiderMember.JoinedSeq != 1 || outsiderMember.LastReadSeq != 1 || outsiderMember.LastDeliveredSeq != 1 {
		t.Fatalf("新成员游标必须初始化为 next_seq-1=1: %+v err=%v", outsiderMember, err)
	}
	beforeJoin, err := memberService.History(ctx, outsider.ID, conversation.ID, nil, nil, 20)
	if err != nil || len(beforeJoin.Items) != 0 {
		t.Fatalf("新成员不能看到 joined_seq 之前历史: page=%+v err=%v", beforeJoin, err)
	}
	second, err := memberService.Send(ctx, admin.ID, service.MessageSendInput{
		ClientMsgID: uuid.NewString(), ConversationID: conversation.ID,
		MsgType: model.MessageTypeText, Content: model.JSON(`{"text":"入群后消息"}`),
	})
	if err != nil || second.Message.Seq != 2 {
		t.Fatalf("send second group message: result=%+v err=%v", second, err)
	}
	afterJoin, err := memberService.History(ctx, outsider.ID, conversation.ID, nil, nil, 20)
	if err != nil || len(afterJoin.Items) != 1 || afterJoin.Items[0].Seq != 2 {
		t.Fatalf("新成员应只看到入群后的 seq2: page=%+v err=%v", afterJoin, err)
	}

	if err := groupService.RemoveOrLeave(ctx, conversation.ID, admin.ID, owner.ID); !errors.Is(err, errcode.ErrGroupForbidden) {
		t.Fatalf("管理员不能移除群主，实际=%v", err)
	}
	if err := groupService.RemoveOrLeave(ctx, conversation.ID, member.ID, admin.ID); !errors.Is(err, errcode.ErrGroupForbidden) {
		t.Fatalf("普通成员不能移除管理员，实际=%v", err)
	}
	if err := groupService.RemoveOrLeave(ctx, conversation.ID, owner.ID, owner.ID); !errors.Is(err, errcode.ErrGroupOwnerCannotLeave) {
		t.Fatalf("群主未转让不能退群，实际=%v", err)
	}
	if err := groupService.RemoveOrLeave(ctx, conversation.ID, owner.ID, member.ID); err != nil {
		t.Fatalf("owner remove member: %v", err)
	}
	if _, err := memberService.History(ctx, member.ID, conversation.ID, nil, nil, 20); !errors.Is(err, errcode.ErrNotConversationMember) {
		t.Fatalf("被移除成员不得继续读取历史，实际=%v", err)
	}
	if _, err := groupService.ListMembers(ctx, conversation.ID, outsider.ID); err != nil {
		t.Fatalf("当前成员 outsider 应可查看成员: %v", err)
	}
	// outsider 尚未被移除，此处移出后验证非成员拒绝。
	if err := groupService.RemoveOrLeave(ctx, conversation.ID, owner.ID, outsider.ID); err != nil {
		t.Fatalf("owner remove outsider: %v", err)
	}
	if _, err := groupService.ListMembers(ctx, conversation.ID, outsider.ID); !errors.Is(err, errcode.ErrGroupNotMember) {
		t.Fatalf("非成员不得查看群成员，实际=%v", err)
	}
}
