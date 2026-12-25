package service

import (
	"context"
	"errors"
	"strings"
	"testing"

	"goim/internal/model"
	"goim/pkg/errcode"
)

func TestMeReturnsActiveUser(t *testing.T) {
	users := newFakeUserStore()
	user := users.seed(model.User{Username: "alice", Nickname: "Alice", Status: model.UserStatusActive})
	svc := NewUserService(users)

	got, err := svc.Me(context.Background(), user.ID)
	if err != nil {
		t.Fatalf("me: %v", err)
	}
	if got == nil || got.ID != user.ID || got.Username != "alice" {
		t.Fatalf("me returned %+v, want user %d", got, user.ID)
	}
}

func TestMeRejectsMissingIdentity(t *testing.T) {
	svc := NewUserService(newFakeUserStore())
	_, err := svc.Me(context.Background(), 0)
	assertAppError(t, err, errcode.ErrUnauthenticated)
}

func TestMeMapsNotFound(t *testing.T) {
	svc := NewUserService(newFakeUserStore())
	_, err := svc.Me(context.Background(), 404)
	assertAppError(t, err, errcode.ErrUserNotFound)
}

func TestMePropagatesStoreErrors(t *testing.T) {
	storeErr := errors.New("db down")
	users := newFakeUserStore()
	users.errFindByID = storeErr
	svc := NewUserService(users)
	_, err := svc.Me(context.Background(), 1)
	if !errors.Is(err, storeErr) {
		t.Fatalf("expected store error, got %v", err)
	}
}

func TestSearchComputesOffsetAndPassesTrimmedKeyword(t *testing.T) {
	users := newFakeUserStore()
	for _, name := range []string{"alice", "alice2", "alice3", "bob"} {
		users.seed(model.User{Username: name, Nickname: name, Status: model.UserStatusActive})
	}
	disabled := users.seed(model.User{Username: "alice-disabled", Nickname: "alice", Status: model.UserStatusActive})
	disabledUser, _ := users.FindByID(context.Background(), disabled.ID)
	disabledUser.Status = model.UserStatusDisabled
	users.seed(*disabledUser)

	svc := NewUserService(users)
	got, total, err := svc.Search(context.Background(), "  alice  ", 2, 2)
	if err != nil {
		t.Fatalf("search: %v", err)
	}
	if users.searchKeyword != "alice" {
		t.Fatalf("keyword = %q, want trimmed %q", users.searchKeyword, "alice")
	}
	if users.searchOffset != 2 || users.searchLimit != 2 {
		t.Fatalf("offset/limit = %d/%d, want 2/2", users.searchOffset, users.searchLimit)
	}
	if total != 3 {
		t.Fatalf("total = %d, want 3 (disabled users excluded)", total)
	}
	if len(got) != 1 || got[0].Username != "alice3" {
		t.Fatalf("page 2 = %+v, want only alice3", got)
	}
}

func TestSearchValidation(t *testing.T) {
	cases := []struct {
		name     string
		keyword  string
		page     int
		pageSize int
	}{
		{name: "empty keyword", keyword: "", page: 1, pageSize: 20},
		{name: "blank keyword", keyword: "   ", page: 1, pageSize: 20},
		{name: "keyword too long", keyword: strings.Repeat("a", 65), page: 1, pageSize: 20},
		{name: "zero page", keyword: "alice", page: 0, pageSize: 20},
		{name: "negative page", keyword: "alice", page: -1, pageSize: 20},
		{name: "page too large", keyword: "alice", page: MaxPageNumber + 1, pageSize: 20},
		{name: "zero page size", keyword: "alice", page: 1, pageSize: 0},
		{name: "page size too large", keyword: "alice", page: 1, pageSize: MaxPageSize + 1},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			users := newFakeUserStore()
			svc := NewUserService(users)
			_, _, err := svc.Search(context.Background(), tc.keyword, tc.page, tc.pageSize)
			assertAppError(t, err, errcode.ErrInvalidParams)
			if users.searchCalls != 0 {
				t.Fatalf("invalid search must not reach the store")
			}
		})
	}
}

func TestSearchAcceptsBoundaryValues(t *testing.T) {
	users := newFakeUserStore()
	svc := NewUserService(users)
	keyword := strings.Repeat("a", MaxSearchKeywordLen)
	items, total, err := svc.Search(context.Background(), keyword, MaxPageNumber, MaxPageSize)
	if err != nil {
		t.Fatalf("boundary search: %v", err)
	}
	if users.searchKeyword != keyword {
		t.Fatalf("keyword was altered")
	}
	if users.searchLimit != MaxPageSize {
		t.Fatalf("limit = %d, want %d", users.searchLimit, MaxPageSize)
	}
	if items == nil {
		t.Fatalf("empty result must be a non-nil slice")
	}
	if total != 0 {
		t.Fatalf("total = %d, want 0", total)
	}
}

func TestSearchPropagatesStoreErrors(t *testing.T) {
	storeErr := errors.New("db down")
	users := newFakeUserStore()
	users.errSearch = storeErr
	svc := NewUserService(users)
	_, _, err := svc.Search(context.Background(), "alice", 1, 20)
	if !errors.Is(err, storeErr) {
		t.Fatalf("expected store error, got %v", err)
	}
}
