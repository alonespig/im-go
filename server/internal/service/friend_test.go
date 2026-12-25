package service

import (
	"context"
	"errors"
	"testing"
	"time"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

type directTransactor struct{}

func (directTransactor) WithinTransaction(ctx context.Context, fn func(context.Context) error) error {
	return fn(ctx)
}

type fakeFriendRepository struct {
	requests  map[uint64]model.FriendRequest
	friends   map[[2]uint64]model.Friendship
	nextReqID uint64
}

func newFakeFriendRepository() *fakeFriendRepository {
	return &fakeFriendRepository{
		requests: make(map[uint64]model.FriendRequest),
		friends:  make(map[[2]uint64]model.Friendship),
	}
}

func (r *fakeFriendRepository) seedRequest(request model.FriendRequest) model.FriendRequest {
	r.nextReqID++
	request.ID = r.nextReqID
	r.requests[request.ID] = request
	return request
}

func (r *fakeFriendRepository) CreateRequest(_ context.Context, request *model.FriendRequest) error {
	for _, existing := range r.requests {
		if existing.Status == model.FriendRequestPending &&
			((existing.RequesterID == request.RequesterID && existing.TargetID == request.TargetID) ||
				(existing.RequesterID == request.TargetID && existing.TargetID == request.RequesterID)) {
			return repository.ErrDuplicate
		}
	}
	r.nextReqID++
	request.ID = r.nextReqID
	r.requests[request.ID] = *request
	return nil
}

func (r *fakeFriendRepository) FindRequestForUpdate(_ context.Context, id uint64) (*model.FriendRequest, error) {
	request, ok := r.requests[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &request, nil
}

func (r *fakeFriendRepository) UpdateRequestStatus(_ context.Context, id uint64, status int8, updatedAt time.Time) error {
	request, ok := r.requests[id]
	if !ok {
		return repository.ErrNotFound
	}
	request.Status = status
	request.UpdatedAt = updatedAt
	r.requests[id] = request
	return nil
}

func (r *fakeFriendRepository) ListRequests(context.Context, uint64, bool, *int8, int, int) ([]repository.FriendRequestDetails, int64, error) {
	return nil, 0, nil
}

func (r *fakeFriendRepository) AreFriends(_ context.Context, a, b uint64) (bool, error) {
	low, high := model.OrderedUserPair(a, b)
	_, ok := r.friends[[2]uint64{low, high}]
	return ok, nil
}

func (r *fakeFriendRepository) CreateFriendship(_ context.Context, friendship *model.Friendship) error {
	key := [2]uint64{friendship.UserLowID, friendship.UserHighID}
	if _, exists := r.friends[key]; exists {
		return repository.ErrDuplicate
	}
	r.friends[key] = *friendship
	return nil
}

func (r *fakeFriendRepository) DeleteFriendship(_ context.Context, a, b uint64) error {
	low, high := model.OrderedUserPair(a, b)
	delete(r.friends, [2]uint64{low, high})
	return nil
}

func (r *fakeFriendRepository) ListFriends(context.Context, uint64, int, int) ([]model.User, int64, error) {
	return []model.User{}, 0, nil
}

func newFriendFixture(t *testing.T) (*FriendService, *fakeFriendRepository, *fakeUserStore, model.User, model.User) {
	t.Helper()
	users := newFakeUserStore()
	alice := users.seed(model.User{Username: "alice", Nickname: "Alice", Status: model.UserStatusActive})
	bob := users.seed(model.User{Username: "bob", Nickname: "Bob", Status: model.UserStatusActive})
	friends := newFakeFriendRepository()
	service := NewFriendService(friends, users, directTransactor{})
	return service, friends, users, alice, bob
}

func TestFriendRequestLifecycle(t *testing.T) {
	svc, friends, _, alice, bob := newFriendFixture(t)
	ctx := context.Background()

	request, err := svc.SendRequest(ctx, alice.ID, bob.ID, "  你好  ")
	if err != nil {
		t.Fatalf("发送好友申请失败: %v", err)
	}
	if request.Status != model.FriendRequestPending || request.Remark != "你好" || request.ID == 0 {
		t.Fatalf("好友申请字段不正确: %+v", request)
	}
	if _, err := svc.SendRequest(ctx, alice.ID, bob.ID, ""); !errors.Is(err, errcode.ErrFriendRequestExists) {
		t.Fatalf("重复申请应返回冲突，实际: %v", err)
	}
	if _, err := svc.SendRequest(ctx, bob.ID, alice.ID, ""); !errors.Is(err, errcode.ErrFriendRequestExists) {
		t.Fatalf("反向重复申请应返回冲突，实际: %v", err)
	}

	accepted, err := svc.Respond(ctx, bob.ID, request.ID, "accept")
	if err != nil {
		t.Fatalf("接受好友申请失败: %v", err)
	}
	if accepted.Status != model.FriendRequestAccepted {
		t.Fatalf("接受后的状态 = %d", accepted.Status)
	}
	if ok, _ := friends.AreFriends(ctx, alice.ID, bob.ID); !ok {
		t.Fatal("接受好友申请后未创建友关系")
	}
	if _, err := svc.Respond(ctx, bob.ID, request.ID, "reject"); !errors.Is(err, errcode.ErrFriendRequestHandled) {
		t.Fatalf("重复处理应返回已处理冲突，实际: %v", err)
	}
	if _, err := svc.SendRequest(ctx, alice.ID, bob.ID, ""); !errors.Is(err, errcode.ErrAlreadyFriends) {
		t.Fatalf("已是好友时申请应被拒绝，实际: %v", err)
	}
	if err := svc.RemoveFriend(ctx, alice.ID, bob.ID); err != nil {
		t.Fatalf("删除好友失败: %v", err)
	}
	if ok, _ := friends.AreFriends(ctx, alice.ID, bob.ID); ok {
		t.Fatal("删除好友后仍存在友关系")
	}
}

func TestFriendRequestPermissionsAndValidation(t *testing.T) {
	svc, friends, _, alice, bob := newFriendFixture(t)
	ctx := context.Background()
	if _, err := svc.SendRequest(ctx, alice.ID, alice.ID, ""); !errors.Is(err, errcode.ErrCannotFriendSelf) {
		t.Fatalf("向自己申请应被拒绝，实际: %v", err)
	}
	if _, err := svc.SendRequest(ctx, alice.ID, 9999, ""); !errors.Is(err, errcode.ErrUserNotFound) {
		t.Fatalf("向不存在用户申请应返回用户不存在，实际: %v", err)
	}

	request := friends.seedRequest(model.FriendRequest{
		RequesterID: alice.ID, TargetID: bob.ID, Status: model.FriendRequestPending,
	})
	if _, err := svc.Respond(ctx, alice.ID, request.ID, "accept"); !errors.Is(err, errcode.ErrFriendRequestForbidden) {
		t.Fatalf("申请人不能代替目标接受，实际: %v", err)
	}
	if _, err := svc.Respond(ctx, alice.ID, request.ID, "cancel"); err != nil {
		t.Fatalf("申请人取消失败: %v", err)
	}
	if friends.requests[request.ID].Status != model.FriendRequestCanceled {
		t.Fatalf("取消后的状态不正确: %+v", friends.requests[request.ID])
	}
}
