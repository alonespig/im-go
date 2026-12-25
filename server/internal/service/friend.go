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
	maxFriendRemarkLen = 255
	actionAccept       = "accept"
	actionReject       = "reject"
	actionCancel       = "cancel"
)

// FriendService 实现好友申请、处理、列表与删除等业务规则。
type FriendService struct {
	friends repository.FriendRepository
	users   repository.UserRepository
	tx      repository.Transactor
	now     func() time.Time
}

// NewFriendService 装配好友服务。
func NewFriendService(friends repository.FriendRepository, users repository.UserRepository, tx repository.Transactor) *FriendService {
	return &FriendService{friends: friends, users: users, tx: tx, now: time.Now}
}

// SendRequest 向另一个有效用户发送待处理好友申请。
func (s *FriendService) SendRequest(ctx context.Context, requesterID, targetID uint64, remark string) (*model.FriendRequest, error) {
	if requesterID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if targetID == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("target_user_id 必须是正整数字符串"))
	}
	if requesterID == targetID {
		return nil, errcode.ErrCannotFriendSelf
	}
	remark = strings.TrimSpace(remark)
	if utf8.RuneCountInString(remark) > maxFriendRemarkLen {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("好友申请备注不能超过 255 个字符"))
	}
	target, err := s.users.FindByID(ctx, targetID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound
		}
		return nil, err
	}
	if target.Status != model.UserStatusActive {
		return nil, errcode.ErrUserNotFound
	}

	var request *model.FriendRequest
	err = s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		alreadyFriends, err := s.friends.AreFriends(txCtx, requesterID, targetID)
		if err != nil {
			return err
		}
		if alreadyFriends {
			return errcode.ErrAlreadyFriends
		}
		now := s.now().UTC()
		request = &model.FriendRequest{
			RequesterID: requesterID,
			TargetID:    targetID,
			Remark:      remark,
			Status:      model.FriendRequestPending,
			CreatedAt:   now,
			UpdatedAt:   now,
		}
		if err := s.friends.CreateRequest(txCtx, request); err != nil {
			if errors.Is(err, repository.ErrDuplicate) {
				return errcode.ErrFriendRequestExists.Wrap(err)
			}
			return err
		}
		return nil
	})
	if err != nil {
		return nil, err
	}
	return request, nil
}

// Respond 处理好友申请。接受或拒绝只能由目标用户操作，取消只能由申请人操作。
func (s *FriendService) Respond(ctx context.Context, actorID, requestID uint64, action string) (*model.FriendRequest, error) {
	if actorID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	if requestID == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("申请 ID 必须是正整数字符串"))
	}
	action = strings.ToLower(strings.TrimSpace(action))
	if action != actionAccept && action != actionReject && action != actionCancel {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("action 必须是 accept、reject 或 cancel"))
	}

	var updated *model.FriendRequest
	err := s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		request, err := s.friends.FindRequestForUpdate(txCtx, requestID)
		if err != nil {
			if errors.Is(err, repository.ErrNotFound) {
				return errcode.ErrFriendRequestNotFound.Wrap(err)
			}
			return err
		}
		if request.Status != model.FriendRequestPending {
			return errcode.ErrFriendRequestHandled
		}
		if action == actionCancel {
			if request.RequesterID != actorID {
				return errcode.ErrFriendRequestForbidden
			}
		} else if request.TargetID != actorID {
			return errcode.ErrFriendRequestForbidden
		}

		now := s.now().UTC()
		switch action {
		case actionAccept:
			alreadyFriends, err := s.friends.AreFriends(txCtx, request.RequesterID, request.TargetID)
			if err != nil {
				return err
			}
			if alreadyFriends {
				return errcode.ErrAlreadyFriends
			}
			low, high := model.OrderedUserPair(request.RequesterID, request.TargetID)
			if err := s.friends.CreateFriendship(txCtx, &model.Friendship{
				UserLowID: low, UserHighID: high, CreatedAt: now,
			}); err != nil {
				if errors.Is(err, repository.ErrDuplicate) {
					return errcode.ErrAlreadyFriends.Wrap(err)
				}
				return err
			}
			request.Status = model.FriendRequestAccepted
		case actionReject:
			request.Status = model.FriendRequestRejected
		case actionCancel:
			request.Status = model.FriendRequestCanceled
		}
		if err := s.friends.UpdateRequestStatus(txCtx, request.ID, request.Status, now); err != nil {
			return err
		}
		request.UpdatedAt = now
		updated = request
		return nil
	})
	if err != nil {
		return nil, err
	}
	return updated, nil
}

// ListRequests 返回当前用户收到或发出的好友申请。
func (s *FriendService) ListRequests(ctx context.Context, userID uint64, direction string, status *int8, page, pageSize int) ([]repository.FriendRequestDetails, int64, error) {
	if userID == 0 {
		return nil, 0, errcode.ErrUnauthenticated
	}
	if err := validateListPage(page, pageSize); err != nil {
		return nil, 0, err
	}
	direction = strings.ToLower(strings.TrimSpace(direction))
	if direction == "" {
		direction = "received"
	}
	if direction != "received" && direction != "sent" {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("direction 必须是 received 或 sent"))
	}
	if status != nil && (*status < model.FriendRequestPending || *status > model.FriendRequestCanceled) {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("status 必须是 0、1、2 或 3"))
	}
	return s.friends.ListRequests(ctx, userID, direction == "received", status, (page-1)*pageSize, pageSize)
}

// ListFriends 返回当前用户的好友公开资料。
func (s *FriendService) ListFriends(ctx context.Context, userID uint64, page, pageSize int) ([]model.User, int64, error) {
	if userID == 0 {
		return nil, 0, errcode.ErrUnauthenticated
	}
	if err := validateListPage(page, pageSize); err != nil {
		return nil, 0, err
	}
	return s.friends.ListFriends(ctx, userID, (page-1)*pageSize, pageSize)
}

// RemoveFriend 删除双向好友关系；对已不存在的友关系保持幂等。
func (s *FriendService) RemoveFriend(ctx context.Context, userID, friendID uint64) error {
	if userID == 0 {
		return errcode.ErrUnauthenticated
	}
	if friendID == 0 {
		return errcode.ErrInvalidParams.Wrap(errors.New("user_id 必须是正整数字符串"))
	}
	if userID == friendID {
		return errcode.ErrInvalidParams.Wrap(errors.New("不能删除自己"))
	}
	return s.tx.WithinTransaction(ctx, func(txCtx context.Context) error {
		return s.friends.DeleteFriendship(txCtx, userID, friendID)
	})
}

func validateListPage(page, pageSize int) error {
	if page < 1 || page > MaxPageNumber {
		return errcode.ErrInvalidParams.Wrap(errors.New("page 超出允许范围"))
	}
	if pageSize < 1 || pageSize > MaxPageSize {
		return errcode.ErrInvalidParams.Wrap(errors.New("page_size 超出允许范围"))
	}
	return nil
}
