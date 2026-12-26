package service

import (
	"context"
	"errors"
	"strings"
	"time"
	"unicode/utf8"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

const (
	MaxGroupMembers = 100
	maxGroupNameLen = 64
)

// GroupService 实现群创建、成员加入边界、移除/退出与角色管理。
type GroupService struct {
	objects ObjectStore
	groups  repository.GroupRepository
	tx      repository.Transactor
	now     func() time.Time
}

// NewGroupService 装配群组服务。
func NewGroupService(groups repository.GroupRepository, tx repository.Transactor) *GroupService {
	return &GroupService{groups: groups, tx: tx, now: time.Now}
}

// SetObjectStore 绑定群头像与个人头像共用的对象存储。
func (s *GroupService) SetObjectStore(objects ObjectStore) {
	s.objects = objects
}

// Create 创建群聊并把群主与初始成员在同一事务中写入，成员总数不超过 100。
func (s *GroupService) Create(ctx context.Context, ownerID uint64, name string, memberIDs []uint64) (*model.Conversation, error) {
	return s.CreateWithAvatar(ctx, ownerID, name, memberIDs, nil)
}

// CreateWithAvatar 创建群聊并保存可选的自定义头像。对象存储操作不占用数据库事务。
func (s *GroupService) CreateWithAvatar(ctx context.Context, ownerID uint64, name string, memberIDs []uint64, avatar []byte) (*model.Conversation, error) {
	if ownerID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	name = strings.TrimSpace(name)
	if name == "" || utf8.RuneCountInString(name) > maxGroupNameLen {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("群名称必须为 1–64 个字符"))
	}
	members, err := validateNewMembers(ownerID, memberIDs)
	if err != nil {
		return nil, err
	}
	if len(members) == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("群聊至少需要邀请一名成员"))
	}
	if len(members)+1 > MaxGroupMembers {
		return nil, errcode.ErrGroupFull
	}
	var key *string
	if avatar != nil {
		stored, err := storeAvatar(ctx, s.objects, "groups", avatar)
		if err != nil {
			return nil, err
		}
		key = &stored
	}
	var conversation *model.Conversation
	err = s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		if err := s.requireFriends(txCtx, ownerID, members); err != nil {
			return err
		}
		now := s.now().UTC()
		owner := ownerID
		conversation = &model.Conversation{
			Type: model.ConversationTypeGroup, Name: &name, OwnerID: &owner, AvatarKey: key,
			NextSeq: 1, CreatedAt: now, UpdatedAt: now,
		}
		if err := s.groups.CreateGroup(txCtx, conversation); err != nil {
			return err
		}
		if err := s.groups.CreateMember(txCtx, &model.ConversationMember{
			ConversationID: conversation.ID, UserID: ownerID, Role: model.MemberRoleOwner,
			JoinedSeq: 0, LastDeliveredSeq: 0, LastReadSeq: 0, JoinedAt: now, UpdatedAt: now,
		}); err != nil {
			return err
		}
		for _, memberID := range members {
			if err := s.groups.CreateMember(txCtx, &model.ConversationMember{
				ConversationID: conversation.ID, UserID: memberID, Role: model.MemberRoleMember,
				JoinedSeq: 0, LastDeliveredSeq: 0, LastReadSeq: 0, JoinedAt: now, UpdatedAt: now,
			}); err != nil {
				return err
			}
		}
		return nil
	})
	if err != nil {
		if key != nil {
			removeAvatar(s.objects, *key)
		}
		return nil, err
	}
	return conversation, nil
}

// Avatar 读取当前群成员有权访问的头像，未设置时由客户端使用成员拼图。
func (s *GroupService) Avatar(ctx context.Context, id, userID uint64) (*AvatarDownload, error) {
	group, err := s.groups.FindGroupForMember(ctx, id, userID)
	if errors.Is(err, repository.ErrNotFound) {
		return nil, errcode.ErrGroupNotMember
	}
	if err != nil {
		return nil, err
	}
	if group.AvatarKey == nil || *group.AvatarKey == "" || s.objects == nil {
		return nil, errcode.ErrFileNotFound
	}
	reader, size, mime, err := s.objects.Open(ctx, *group.AvatarKey)
	if err != nil {
		return nil, errcode.ErrFileNotFound.Wrap(err)
	}
	return &AvatarDownload{Reader: reader, Size: size, Mime: mime}, nil
}

// Invite 由群主或管理员邀请成员；新成员 joined_seq 设置为当前 next_seq-1，只能看到之后的消息。
func (s *GroupService) Invite(ctx context.Context, conversationID, actorID uint64, memberIDs []uint64) error {
	members, err := validateNewMembers(actorID, memberIDs)
	if err != nil {
		return err
	}
	if len(members) == 0 {
		return errcode.ErrGroupInvalidMember
	}
	return s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		conversation, err := s.lockGroup(txCtx, conversationID)
		if err != nil {
			return err
		}
		actor, err := s.currentMember(txCtx, conversationID, actorID)
		if err != nil {
			return err
		}
		if actor.Role != model.MemberRoleOwner && actor.Role != model.MemberRoleAdmin {
			return errcode.ErrGroupForbidden
		}
		current, err := s.groups.ListMembers(txCtx, conversationID)
		if err != nil {
			return err
		}
		currentByUser := make(map[uint64]model.ConversationMember, len(current))
		for _, detail := range current {
			currentByUser[detail.Member.UserID] = detail.Member
		}
		newIDs := make([]uint64, 0, len(members))
		for _, id := range members {
			if _, exists := currentByUser[id]; !exists {
				newIDs = append(newIDs, id)
			}
		}
		if len(currentByUser)+len(newIDs) > MaxGroupMembers {
			return errcode.ErrGroupFull
		}
		if err := s.requireFriends(txCtx, actorID, newIDs); err != nil {
			return err
		}
		now := s.now().UTC()
		for _, memberID := range newIDs {
			joinedSeq := conversation.NextSeq - 1
			existing, findErr := s.groups.FindMemberForUpdate(txCtx, conversationID, memberID)
			if findErr == nil {
				if existing.IsCurrent() {
					continue
				}
				if err := s.groups.RejoinMember(txCtx, &model.ConversationMember{
					ConversationID: conversationID, UserID: memberID, Role: model.MemberRoleMember,
					JoinedSeq: joinedSeq, LastDeliveredSeq: joinedSeq, LastReadSeq: joinedSeq,
					JoinedAt: now, UpdatedAt: now,
				}); err != nil {
					return err
				}
			} else if errors.Is(findErr, repository.ErrNotFound) {
				if err := s.groups.CreateMember(txCtx, &model.ConversationMember{
					ConversationID: conversationID, UserID: memberID, Role: model.MemberRoleMember,
					JoinedSeq: joinedSeq, LastDeliveredSeq: joinedSeq, LastReadSeq: joinedSeq,
					JoinedAt: now, UpdatedAt: now,
				}); err != nil {
					return err
				}
			} else {
				return findErr
			}
		}
		return nil
	})
}

// RemoveOrLeave 处理退群或移除：群主不能直接退出，管理员不能移除群主/同级，普通成员不能移除他人。
func (s *GroupService) RemoveOrLeave(ctx context.Context, conversationID, actorID, targetID uint64) error {
	if actorID == 0 {
		return errcode.ErrUnauthenticated
	}
	if targetID == 0 {
		return errcode.ErrGroupInvalidMember
	}
	return s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		conversation, err := s.lockGroup(txCtx, conversationID)
		if err != nil {
			return err
		}
		actor, err := s.currentMember(txCtx, conversationID, actorID)
		if err != nil {
			return err
		}
		target, err := s.groups.FindMemberForUpdate(txCtx, conversationID, targetID)
		if err != nil || !target.IsCurrent() {
			if errors.Is(err, repository.ErrNotFound) || err == nil {
				return errcode.ErrGroupNotMember
			}
			return err
		}
		if actorID == targetID {
			if actor.Role == model.MemberRoleOwner {
				return errcode.ErrGroupOwnerCannotLeave
			}
		} else {
			if actor.Role != model.MemberRoleOwner && actor.Role != model.MemberRoleAdmin {
				return errcode.ErrGroupForbidden
			}
			if target.Role == model.MemberRoleOwner || actor.Role == model.MemberRoleAdmin && target.Role != model.MemberRoleMember {
				return errcode.ErrGroupForbidden
			}
		}
		return s.groups.SetMemberLeft(txCtx, conversationID, targetID, conversation.NextSeq-1, s.now().UTC())
	})
}

// SetRole 允许群主设置或取消管理员；群主自身和普通成员不能调用。
func (s *GroupService) SetRole(ctx context.Context, conversationID, actorID, targetID uint64, role int8) error {
	if role != model.MemberRoleMember && role != model.MemberRoleAdmin {
		return errcode.ErrInvalidParams.Wrap(errors.New("role 只能是 0（成员）或 1（管理员）"))
	}
	return s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		if _, err := s.lockGroup(txCtx, conversationID); err != nil {
			return err
		}
		actor, err := s.currentMember(txCtx, conversationID, actorID)
		if err != nil {
			return err
		}
		if actor.Role != model.MemberRoleOwner {
			return errcode.ErrGroupForbidden
		}
		target, err := s.groups.FindMemberForUpdate(txCtx, conversationID, targetID)
		if err != nil || !target.IsCurrent() {
			if errors.Is(err, repository.ErrNotFound) || err == nil {
				return errcode.ErrGroupNotMember
			}
			return err
		}
		if target.Role == model.MemberRoleOwner {
			return errcode.ErrGroupForbidden
		}
		return s.groups.SetMemberRole(txCtx, conversationID, targetID, role, s.now().UTC())
	})
}

// ListMembers 仅当前成员可查看群成员公开资料与角色。
func (s *GroupService) ListMembers(ctx context.Context, conversationID, userID uint64) ([]repository.GroupMemberDetails, error) {
	if _, err := s.currentMember(ctx, conversationID, userID); err != nil {
		return nil, err
	}
	return s.groups.ListMembers(ctx, conversationID)
}

func (s *GroupService) requireFriends(ctx context.Context, actorID uint64, ids []uint64) error {
	ok, err := s.groups.LockActiveFriends(ctx, actorID, ids)
	if err != nil {
		return err
	}
	if !ok {
		return errcode.ErrNotFriends
	}
	return nil
}

func validateNewMembers(excludeID uint64, memberIDs []uint64) ([]uint64, error) {
	if len(memberIDs) >= MaxGroupMembers {
		return nil, errcode.ErrGroupFull
	}
	seen := make(map[uint64]bool, len(memberIDs))
	result := make([]uint64, 0, len(memberIDs))
	for _, memberID := range memberIDs {
		if memberID == 0 || memberID == excludeID || seen[memberID] {
			return nil, errcode.ErrGroupInvalidMember
		}
		seen[memberID] = true
		result = append(result, memberID)
	}
	return result, nil
}

func (s *GroupService) lockGroup(ctx context.Context, conversationID uint64) (*model.Conversation, error) {
	conversation, err := s.groups.LockConversation(ctx, conversationID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrConversationNotFound.Wrap(err)
		}
		return nil, err
	}
	if conversation.Type != model.ConversationTypeGroup {
		return nil, errcode.ErrInvalidConversationType
	}
	return conversation, nil
}

func (s *GroupService) currentMember(ctx context.Context, conversationID, userID uint64) (*model.ConversationMember, error) {
	member, err := s.groups.FindMember(ctx, conversationID, userID)
	if err != nil || !member.IsCurrent() {
		if errors.Is(err, repository.ErrNotFound) || err == nil {
			return nil, errcode.ErrGroupNotMember
		}
		return nil, err
	}
	return member, nil
}
