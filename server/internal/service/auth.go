// Package service holds business rules and orchestration. Services depend on
// narrow storage interfaces and never on Gin or any HTTP type.
package service

import (
	"context"
	"errors"
	"fmt"
	"regexp"
	"strings"
	"time"
	"unicode/utf8"

	"go.uber.org/zap"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/pkg/errcode"
	"goim/pkg/jwt"
	"goim/pkg/logger"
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

// dummyPasswordHash 是固定成本为 10 的有效 bcrypt 哈希。账号不存在时仍执行一次
// 等价校验，避免通过响应耗时区分“用户不存在”和“密码错误”。
const dummyPasswordHash = "$2a$10$N9qo8uLOickgx2ZMRZoMyeIjZAgcfl7p92ldGxad68LJZdL17lhWy"

// Principal 是认证请求的身份与最晚有效时间。
type Principal struct {
	UserID    uint64
	SessionID uint64
	ExpiresAt time.Time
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

// SessionKicker 在会话吊销后结束对应实时连接；实现可基于 Redis route 与节点 Pub/Sub。
type SessionKicker interface {
	KickSession(ctx context.Context, userID, sessionID uint64) error
}

// AuthService implements registration, login, refresh, logout and access
// token authentication.
type AuthService struct {
	users      repository.UserRepository
	sessions   repository.SessionRepository
	tokens     *jwt.Manager
	refreshTTL time.Duration
	now        func() time.Time
	kicker     SessionKicker
	objects    ObjectStore
}

// SetSessionKicker 注入实时连接踢除能力；未注入时 HTTP 会话仍会正常吊销。
func (s *AuthService) SetSessionKicker(kicker SessionKicker) {
	s.kicker = kicker
}

// NewAuthService wires the auth service with its stores and token manager.
func NewAuthService(users repository.UserRepository, sessions repository.SessionRepository, tokens *jwt.Manager) *AuthService {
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

// SetObjectStore 配置注册时保存头像的对象存储。
func (s *AuthService) SetObjectStore(objects ObjectStore) {
	s.objects = objects
}

// Register 在头像写入成功后创建带头像的账号，不建立临时登录会话。
func (s *AuthService) Register(ctx context.Context, username, password, nickname string, avatar []byte) (*model.User, error) {
	if len(avatar) == 0 {
		return nil, errcode.ErrInvalidParams.Wrap(errors.New("注册必须上传头像"))
	}
	if len(avatar) > MaxAvatarBytes {
		return nil, errcode.ErrFileTooLarge
	}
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
	key, err := storeAvatar(ctx, s.objects, "registration", avatar)
	if err != nil {
		return nil, err
	}
	now := s.now().UTC()
	user := &model.User{
		AvatarKey:    &key,
		Username:     normalized,
		PasswordHash: hash,
		Nickname:     nickname,
		Status:       model.UserStatusActive,
		CreatedAt:    now,
		UpdatedAt:    now,
	}
	if err := s.users.Create(ctx, user); err != nil {
		removeAvatar(s.objects, key)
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
			_ = utils.VerifyPassword(dummyPasswordHash, password)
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
		if revokeErr := s.sessions.Revoke(ctx, session.ID, now); revokeErr != nil {
			return nil, errors.Join(err, fmt.Errorf("登录令牌签发失败后吊销会话: %w", revokeErr))
		}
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
	if err := s.sessions.Revoke(ctx, sessionID, s.now().UTC()); err != nil {
		return err
	}
	if s.kicker == nil {
		return nil
	}
	session, err := s.sessions.FindByID(ctx, sessionID)
	if err != nil {
		logger.L().Warn("load session for realtime kick failed",
			zap.Uint64("session_id", sessionID),
			zap.Error(err),
		)
		return nil
	}
	if err := s.kicker.KickSession(ctx, session.UserID, sessionID); err != nil {
		logger.L().Warn("publish realtime kick failed",
			zap.Uint64("user_id", session.UserID),
			zap.Uint64("session_id", sessionID),
			zap.Error(err),
		)
	}
	return nil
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
	expiresAt := claims.ExpiresAt
	if session.ExpiresAt.Before(expiresAt) {
		expiresAt = session.ExpiresAt
	}
	return Principal{UserID: claims.UserID, SessionID: claims.SessionID, ExpiresAt: expiresAt}, nil
}
