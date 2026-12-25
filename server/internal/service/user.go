package service

import (
	"context"
	"errors"
	"strings"
	"unicode/utf8"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
)

const (
	// MaxPageSize is the largest page_size accepted by list endpoints.
	MaxPageSize = 100
	// MaxPageNumber bounds page to avoid integer overflow in the offset.
	MaxPageNumber = 1_000_000
	// MaxSearchKeywordLen limits user search keywords (in runes).
	MaxSearchKeywordLen = 64
)

// UserService implements user profile lookup and search.
type UserService struct {
	users repository.UserRepository
}

// NewUserService wires the user service.
func NewUserService(users repository.UserRepository) *UserService {
	return &UserService{users: users}
}

// Me returns the authenticated user's profile.
func (s *UserService) Me(ctx context.Context, userID uint64) (*model.User, error) {
	if userID == 0 {
		return nil, errcode.ErrUnauthenticated
	}
	user, err := s.users.FindByID(ctx, userID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrUserNotFound
		}
		return nil, err
	}
	return user, nil
}

// Search finds active users whose username or nickname contains keyword.
// Only public profile fields are ever returned by callers via the mapper.
func (s *UserService) Search(ctx context.Context, keyword string, page, pageSize int) ([]model.User, int64, error) {
	keyword = strings.TrimSpace(keyword)
	if keyword == "" || utf8.RuneCountInString(keyword) > MaxSearchKeywordLen {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("q must be 1-64 characters"))
	}
	if page < 1 || page > MaxPageNumber {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("page is out of range"))
	}
	if pageSize < 1 || pageSize > MaxPageSize {
		return nil, 0, errcode.ErrInvalidParams.Wrap(errors.New("page_size is out of range"))
	}
	offset := (page - 1) * pageSize
	return s.users.Search(ctx, keyword, offset, pageSize)
}
