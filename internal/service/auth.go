// Package service holds business rules and orchestration. Services depend on
// narrow storage interfaces and never on Gin or any HTTP type.
package service

import (
	"context"
	"errors"
	"regexp"
	"strings"
	"time"
	"unicode/utf8"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
	"goim/pkg/jwt"
	"goim/pkg/utils"
)

const (
	// RefreshTokenTTL is the lifetime of a refresh token (7 days per spec).
	RefreshTokenTTL = 7 * 24 * time.Hour

	// MinPasswordLen and MaxPasswordLen bound passwords. The upper bound is
	// the bcrypt input limit in bytes; the lower bound counts runes.
	MinPasswordLen = 8
	MaxPasswordLen = 72

	// MaxNicknameLen and MaxDeviceIDLen match the column sizes in init.sql.
	MaxNicknameLen = 64
	MaxDeviceIDLen = 64

	// DefaultDeviceID is stored when a client omits device_id on login.
	DefaultDeviceID = "unspecified"
)

// usernamePattern keeps usernames lowercase, 3-32 characters, starting with a
// letter or digit and otherwise limited to [a-z0-9_.-].
var usernamePattern = regexp.MustCompile(`^[a-z0-9][a-z0-9_.-]{2,31}$`)

// UserStore is the subset of user persistence the auth service needs.
type UserStore interface {
	Create(ctx context.Context, user *model.User) error
	FindByID(ctx context.Context, id uint64) (*model.User, error)
	FindByUsername(ctx context.Context, username string) (*model.User, error)
	Search(ctx context.Context, keyword string, offset, limit int) ([]model.User, int64, error)
}

// SessionStore is the subset of session persistence the auth service needs.
type SessionStore interface {
	Create(ctx context.Context, session *model.UserSession) error
	FindByID(ctx context.Context, id uint64) (*model.UserSession, error)
	FindByRefreshHash(ctx context.Context, refreshHash string) (*model.UserSession, error)
	RotateRefreshHash(ctx context.Context, id uint64, oldHash, newHash string, expiresAt time.Time) (bool, error)
	Revoke(ctx context.Context, id uint64, revokedAt time.Time) error
}

// Principal is the authenticated identity attached to a request.
type Principal struct {
	UserID    uint64
	SessionID uint64
}

// LoginResult is returned by a successful login.
type LoginResult struct {
	User         *model.User
	AccessToken  string
	RefreshToken string
	ExpiresAt    time.Time
}

// TokenPair is returned after refreshing an access token.
type TokenPair struct {
	AccessToken  string
	RefreshToken string
	ExpiresAt    time.Time
}

// AuthService implements registration, login, refresh, logout and access
// token authentication.
type AuthService struct {
	users      UserStore
	sessions   SessionStore
	tokens     *jwt.Manager
	refreshTTL time.Duration
	now        func() time.Time
}

// NewAuthService wires the auth service with its stores and token manager.
func NewAuthService(users UserStore, sessions SessionStore, tokens *jwt.Manager) *AuthService {
	return &AuthService{
		users:      users,
		sessions:   sessions,
		tokens:     tokens,
		refreshTTL: RefreshTokenTTL,
		now:        time.Now,
	}
}

// NormalizeUsername lowercases and trims a username for storage and lookup.
func NormalizeUsername(raw string) string {
	return strings.ToLower(strings.TrimSpace(raw))
}

func validUsername(username string) bool {
	return usernamePattern.MatchString(username)
}

func validPassword(password string) bool {
	if utf8.RuneCountInString(password) < MinPasswordLen {
		return false
	}
	if len(password) > MaxPasswordLen {
		return false
	}
	return strings.TrimSpace(password) != ""
}

// Register creates a new active user. The username is normalized to lowercase
// and the password is stored only as a bcrypt hash.
func (s *AuthService) Register(ctx context.Context, username, password, nickname string) (*model.User, error) {
	normalized := NormalizeUsername(username)
	if !validUsername(normalized) {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("username must be 3-32 lowercase letters, digits, '.', '_' or '-'"))
	}
	if !validPassword(password) {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("password must be 8-72 bytes and not blank"))
	}
	nickname = strings.TrimSpace(nickname)
	if nickname == "" {
		nickname = normalized
	}
	if utf8.RuneCountInString(nickname) > MaxNicknameLen {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("nickname is too long"))
	}

	if _, err := s.users.FindByUsername(ctx, normalized); err == nil {
		return nil, errcode.ErrUsernameExists
	} else if !errors.Is(err, repository.ErrNotFound) {
		return nil, err
	}

	hash, err := utils.HashPassword(password)
	if err != nil {
		return nil, err
	}
	now := s.now().UTC()
	user := &model.User{
		Username:     normalized,
		PasswordHash: hash,
		Nickname:     nickname,
		Status:       model.UserStatusActive,
		CreatedAt:    now,
		UpdatedAt:    now,
	}
	if err := s.users.Create(ctx, user); err != nil {
		if errors.Is(err, repository.ErrDuplicate) {
			return nil, errcode.ErrUsernameExists.Wrap(err)
		}
		return nil, err
	}
	return user, nil
}

// Login verifies credentials and opens a new session with an access token and
// a rotating refresh token.
func (s *AuthService) Login(ctx context.Context, username, password, deviceID string) (*LoginResult, error) {
	if strings.TrimSpace(username) == "" || password == "" {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("username and password are required"))
	}
	deviceID = strings.TrimSpace(deviceID)
	if deviceID == "" {
		deviceID = DefaultDeviceID
	}
	if utf8.RuneCountInString(deviceID) > MaxDeviceIDLen {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("device_id is too long"))
	}

	user, err := s.users.FindByUsername(ctx, NormalizeUsername(username))
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrInvalidCredentials
		}
		return nil, err
	}
	if !utils.VerifyPassword(user.PasswordHash, password) {
		return nil, errcode.ErrInvalidCredentials
	}
	if user.Status != model.UserStatusActive {
		return nil, errcode.ErrUserDisabled
	}

	refreshToken, err := utils.NewRefreshToken()
	if err != nil {
		return nil, err
	}
	now := s.now().UTC()
	session := &model.UserSession{
		UserID:      user.ID,
		DeviceID:    deviceID,
		RefreshHash: utils.HashRefreshToken(refreshToken),
		ExpiresAt:   now.Add(s.refreshTTL),
		CreatedAt:   now,
	}
	if err := s.sessions.Create(ctx, session); err != nil {
		return nil, err
	}
	accessToken, expiresAt, err := s.tokens.Issue(user.ID, session.ID)
	if err != nil {
		return nil, err
	}
	return &LoginResult{
		User:         user,
		AccessToken:  accessToken,
		RefreshToken: refreshToken,
		ExpiresAt:    expiresAt,
	}, nil
}

// Refresh rotates a refresh token: the old token stops working immediately and
// a new access/refresh pair is returned for the same session.
func (s *AuthService) Refresh(ctx context.Context, refreshToken string) (*TokenPair, error) {
	refreshToken = strings.TrimSpace(refreshToken)
	if refreshToken == "" {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("refresh_token is required"))
	}
	oldHash := utils.HashRefreshToken(refreshToken)
	session, err := s.sessions.FindByRefreshHash(ctx, oldHash)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrTokenInvalid
		}
		return nil, err
	}
	now := s.now().UTC()
	if session.IsRevoked() {
		return nil, errcode.ErrSessionRevoked
	}
	if !session.ExpiresAt.After(now) {
		return nil, errcode.ErrTokenExpired
	}
	user, err := s.users.FindByID(ctx, session.UserID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return nil, errcode.ErrTokenInvalid
		}
		return nil, err
	}
	if user.Status != model.UserStatusActive {
		return nil, errcode.ErrUserDisabled
	}

	newToken, err := utils.NewRefreshToken()
	if err != nil {
		return nil, err
	}
	newHash := utils.HashRefreshToken(newToken)
	rotated, err := s.sessions.RotateRefreshHash(ctx, session.ID, oldHash, newHash, now.Add(s.refreshTTL))
	if err != nil {
		return nil, err
	}
	if !rotated {
		// Another request already rotated or revoked this session.
		return nil, errcode.ErrTokenInvalid
	}
	accessToken, expiresAt, err := s.tokens.Issue(user.ID, session.ID)
	if err != nil {
		return nil, err
	}
	return &TokenPair{
		AccessToken:  accessToken,
		RefreshToken: newToken,
		ExpiresAt:    expiresAt,
	}, nil
}

// Logout revokes the session. Revoking an already revoked session succeeds.
func (s *AuthService) Logout(ctx context.Context, sessionID uint64) error {
	if sessionID == 0 {
		return errcode.ErrUnauthenticated
	}
	return s.sessions.Revoke(ctx, sessionID, s.now().UTC())
}

// Authenticate verifies an access token and checks that its session is still
// active and belongs to an active user.
func (s *AuthService) Authenticate(ctx context.Context, accessToken string) (Principal, error) {
	if strings.TrimSpace(accessToken) == "" {
		return Principal{}, errcode.ErrUnauthenticated
	}
	claims, err := s.tokens.Parse(accessToken)
	if err != nil {
		return Principal{}, err
	}
	session, err := s.sessions.FindByID(ctx, claims.SessionID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return Principal{}, errcode.ErrTokenInvalid
		}
		return Principal{}, err
	}
	if session == nil || session.UserID != claims.UserID {
		return Principal{}, errcode.ErrTokenInvalid
	}
	if session.IsRevoked() {
		return Principal{}, errcode.ErrSessionRevoked
	}
	if !session.ExpiresAt.After(s.now().UTC()) {
		return Principal{}, errcode.ErrTokenExpired
	}
	user, err := s.users.FindByID(ctx, claims.UserID)
	if err != nil {
		if errors.Is(err, repository.ErrNotFound) {
			return Principal{}, errcode.ErrTokenInvalid
		}
		return Principal{}, err
	}
	if user.Status != model.UserStatusActive {
		return Principal{}, errcode.ErrUserDisabled
	}
	return Principal{UserID: claims.UserID, SessionID: claims.SessionID}, nil
}
