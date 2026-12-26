package service

import (
	"context"
	"sort"
	"strings"
	"sync"
	"time"

	"goim/internal/model"
	"goim/internal/repository"
)

// fakeUserStore 是测试使用的并发安全内存用户仓储。
type fakeUserStore struct {
	mu sync.Mutex

	users  map[uint64]model.User
	nextID uint64

	errCreate         error
	errFindByID       error
	errFindByUsername error
	errSearch         error

	createDuplicate bool
	createCalls     int
	searchCalls     int
	searchKeyword   string
	searchOffset    int
	searchLimit     int
}

func newFakeUserStore() *fakeUserStore {
	return &fakeUserStore{users: make(map[uint64]model.User)}
}

// seed inserts a user directly, assigning an ID when it is zero.
func (s *fakeUserStore) seed(user model.User) model.User {
	s.mu.Lock()
	defer s.mu.Unlock()
	if user.ID == 0 {
		s.nextID++
		user.ID = s.nextID
	}
	if user.ID > s.nextID {
		s.nextID = user.ID
	}
	s.users[user.ID] = user
	return user
}

func (s *fakeUserStore) Create(_ context.Context, user *model.User) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.createCalls++
	if s.errCreate != nil {
		return s.errCreate
	}
	if s.createDuplicate {
		return repository.ErrDuplicate
	}
	for _, existing := range s.users {
		if existing.Username == user.Username {
			return repository.ErrDuplicate
		}
	}
	s.nextID++
	user.ID = s.nextID
	s.users[user.ID] = *user
	return nil
}

func (s *fakeUserStore) FindByID(_ context.Context, id uint64) (*model.User, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.errFindByID != nil {
		return nil, s.errFindByID
	}
	user, ok := s.users[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &user, nil
}

func (s *fakeUserStore) FindByUsername(_ context.Context, username string) (*model.User, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.errFindByUsername != nil {
		return nil, s.errFindByUsername
	}
	for _, existing := range s.users {
		if existing.Username == username {
			copied := existing
			return &copied, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (s *fakeUserStore) Search(_ context.Context, keyword string, offset, limit int) ([]model.User, int64, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.searchCalls++
	s.searchKeyword = keyword
	s.searchOffset = offset
	s.searchLimit = limit
	if s.errSearch != nil {
		return nil, 0, s.errSearch
	}
	matched := make([]model.User, 0, len(s.users))
	for _, user := range s.users {
		if user.Status != model.UserStatusActive {
			continue
		}
		if strings.Contains(user.Username, keyword) || strings.Contains(user.Nickname, keyword) {
			matched = append(matched, user)
		}
	}
	sort.Slice(matched, func(i, j int) bool {
		if matched[i].Username != matched[j].Username {
			return matched[i].Username < matched[j].Username
		}
		return matched[i].ID < matched[j].ID
	})
	total := int64(len(matched))
	if offset >= len(matched) {
		return []model.User{}, total, nil
	}
	end := offset + limit
	if end > len(matched) {
		end = len(matched)
	}
	return matched[offset:end], total, nil
}

func (s *fakeUserStore) UpdateAvatar(_ context.Context, id uint64, avatarKey string, updatedAt time.Time) (*model.User, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	user, ok := s.users[id]
	if !ok || user.Status != model.UserStatusActive {
		return nil, repository.ErrNotFound
	}
	user.AvatarKey = &avatarKey
	user.UpdatedAt = updatedAt
	s.users[id] = user
	copied := user
	return &copied, nil
}

// fakeSessionStore is a concurrency-safe in-memory SessionStore for service tests.
type fakeSessionStore struct {
	mu sync.Mutex

	sessions  map[uint64]model.UserSession
	nextID    uint64
	errCreate error

	errFindByID          error
	errFindByRefreshHash error
	errRotate            error
	errRevoke            error

	rotateCalls int
	revokeCalls int
}

func newFakeSessionStore() *fakeSessionStore {
	return &fakeSessionStore{sessions: make(map[uint64]model.UserSession)}
}

// seed inserts a session directly, assigning an ID when it is zero.
func (s *fakeSessionStore) seed(session model.UserSession) model.UserSession {
	s.mu.Lock()
	defer s.mu.Unlock()
	if session.ID == 0 {
		s.nextID++
		session.ID = s.nextID
	}
	if session.ID > s.nextID {
		s.nextID = session.ID
	}
	s.sessions[session.ID] = session
	return session
}

func (s *fakeSessionStore) Create(_ context.Context, session *model.UserSession) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.errCreate != nil {
		return s.errCreate
	}
	s.nextID++
	session.ID = s.nextID
	s.sessions[session.ID] = *session
	return nil
}

func (s *fakeSessionStore) FindByID(_ context.Context, id uint64) (*model.UserSession, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.errFindByID != nil {
		return nil, s.errFindByID
	}
	session, ok := s.sessions[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &session, nil
}

func (s *fakeSessionStore) FindByRefreshHash(_ context.Context, hash string) (*model.UserSession, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.errFindByRefreshHash != nil {
		return nil, s.errFindByRefreshHash
	}
	for _, session := range s.sessions {
		if session.RefreshHash == hash {
			copied := session
			return &copied, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (s *fakeSessionStore) RotateRefreshHash(_ context.Context, id uint64, oldHash, newHash string, expiresAt time.Time) (bool, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.rotateCalls++
	if s.errRotate != nil {
		return false, s.errRotate
	}
	session, ok := s.sessions[id]
	if !ok || session.RevokedAt != nil || session.RefreshHash != oldHash {
		return false, nil
	}
	session.RefreshHash = newHash
	session.ExpiresAt = expiresAt
	s.sessions[id] = session
	return true, nil
}

func (s *fakeSessionStore) Revoke(_ context.Context, id uint64, revokedAt time.Time) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.revokeCalls++
	if s.errRevoke != nil {
		return s.errRevoke
	}
	session, ok := s.sessions[id]
	if ok && session.RevokedAt == nil {
		at := revokedAt
		session.RevokedAt = &at
		s.sessions[id] = session
	}
	return nil
}

// get returns a copy of the stored session for assertions.
func (s *fakeSessionStore) get(id uint64) (model.UserSession, bool) {
	s.mu.Lock()
	defer s.mu.Unlock()
	session, ok := s.sessions[id]
	return session, ok
}
