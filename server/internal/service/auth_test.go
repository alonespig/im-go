package service

import (
	"context"
	"errors"
	"strings"
	"testing"
	"time"
	"unicode/utf8"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/testutil"
	"goim/pkg/errcode"
	"goim/pkg/jwt"
	"goim/pkg/utils"
)

const testJWTSecret = "test-secret-not-used-in-production"

type authFixture struct {
	users    *fakeUserStore
	sessions *fakeSessionStore
	tokens   *jwt.Manager
	svc      *AuthService
}

func newAuthFixture() *authFixture {
	users := newFakeUserStore()
	sessions := newFakeSessionStore()
	tokens := jwt.NewManager(testJWTSecret, time.Hour)
	svc := NewAuthService(users, sessions, tokens)
	svc.SetObjectStore(newFakeObjectStore())
	return &authFixture{
		users:    users,
		sessions: sessions,
		tokens:   tokens,
		svc:      svc,
	}
}

// seedUser inserts an active user with a valid bcrypt hash of password.
func (f *authFixture) seedUser(t *testing.T, username, password string) model.User {
	t.Helper()
	hash, err := utils.HashPassword(password)
	if err != nil {
		t.Fatalf("hash password: %v", err)
	}
	return f.users.seed(model.User{
		Username:     username,
		PasswordHash: hash,
		Nickname:     username,
		Status:       model.UserStatusActive,
		CreatedAt:    time.Now().UTC(),
		UpdatedAt:    time.Now().UTC(),
	})
}

func assertAppError(t *testing.T, err error, want *errcode.AppError) {
	t.Helper()
	if err == nil {
		t.Fatalf("expected error %v, got nil", want)
	}
	if !errors.Is(err, want) {
		var appErr *errcode.AppError
		if errors.As(err, &appErr) {
			t.Fatalf("expected error code %d (%s), got %d (%s)", want.Code, want.Message, appErr.Code, appErr.Message)
		}
		t.Fatalf("expected error code %d (%s), got %v", want.Code, want.Message, err)
	}
}

func TestRegisterNormalizesUsernameAndHashesPassword(t *testing.T) {
	f := newAuthFixture()
	before := time.Now().UTC().Add(-time.Second)

	user, err := f.svc.Register(context.Background(), "  Alice_01 ", "s3cret-pass", "  Alice  ", testutil.Avatar())
	if err != nil {
		t.Fatalf("register: %v", err)
	}
	if user.ID == 0 {
		t.Fatalf("expected assigned user ID")
	}
	if user.Username != "alice_01" {
		t.Fatalf("username = %q, want %q", user.Username, "alice_01")
	}
	if user.Nickname != "Alice" {
		t.Fatalf("nickname = %q, want %q", user.Nickname, "Alice")
	}
	if user.PasswordHash == "" || user.PasswordHash == "s3cret-pass" {
		t.Fatalf("password must be stored as a hash, got %q", user.PasswordHash)
	}
	if !utils.VerifyPassword(user.PasswordHash, "s3cret-pass") {
		t.Fatalf("stored hash does not verify against the plaintext password")
	}
	if user.Status != model.UserStatusActive {
		t.Fatalf("status = %d, want %d", user.Status, model.UserStatusActive)
	}
	if user.CreatedAt.IsZero() || user.UpdatedAt.IsZero() {
		t.Fatalf("timestamps must be set")
	}
	if user.CreatedAt.Before(before) {
		t.Fatalf("created_at = %v is before test start %v", user.CreatedAt, before)
	}

	stored, err := f.users.FindByUsername(context.Background(), "alice_01")
	if err != nil {
		t.Fatalf("find stored user: %v", err)
	}
	if stored.PasswordHash != user.PasswordHash {
		t.Fatalf("stored password hash differs from returned user")
	}
}

func TestRegisterDefaultsNicknameToUsername(t *testing.T) {
	f := newAuthFixture()
	user, err := f.svc.Register(context.Background(), "bob", "password-1", "   ", testutil.Avatar())
	if err != nil {
		t.Fatalf("register: %v", err)
	}
	if user.Nickname != "bob" {
		t.Fatalf("nickname = %q, want %q", user.Nickname, "bob")
	}
}

func TestRegisterValidation(t *testing.T) {
	cases := []struct {
		name     string
		username string
		password string
		nickname string
	}{
		{name: "username too short", username: "ab", password: "password-1"},
		{name: "username too long", username: strings.Repeat("a", 33), password: "password-1"},
		{name: "username leading dash", username: "-alice", password: "password-1"},
		{name: "username with space", username: "alice smith", password: "password-1"},
		{name: "username with at sign", username: "alice@example", password: "password-1"},
		{name: "password too short", username: "alice", password: "short"},
		{name: "password too long", username: "alice", password: strings.Repeat("a", 73)},
		{name: "password blank", username: "alice", password: "        "},
		{name: "password empty", username: "alice", password: ""},
		{name: "nickname too long", username: "alice", password: "password-1", nickname: strings.Repeat("昵", 65)},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			f := newAuthFixture()
			_, err := f.svc.Register(context.Background(), tc.username, tc.password, tc.nickname, testutil.Avatar())
			assertAppError(t, err, errcode.ErrInvalidParams)
			if f.users.createCalls != 0 {
				t.Fatalf("invalid registration must not reach the store")
			}
		})
	}
}

func TestRegisterAcceptsMaxLengths(t *testing.T) {
	f := newAuthFixture()
	username := strings.Repeat("a", 32)
	password := strings.Repeat("p", 72)
	nickname := strings.Repeat("昵", 64)
	user, err := f.svc.Register(context.Background(), username, password, nickname, testutil.Avatar())
	if err != nil {
		t.Fatalf("register with max lengths: %v", err)
	}
	if !utf8.ValidString(user.Nickname) || utf8.RuneCountInString(user.Nickname) != 64 {
		t.Fatalf("nickname was mangled: %q", user.Nickname)
	}
}

func TestRegistrationAvatarRequired(t *testing.T) {
	f := newAuthFixture()
	objects := newFakeObjectStore()
	f.svc.SetObjectStore(objects)
	register := func(data []byte) error {
		_, err := f.svc.Register(context.Background(), "alice", "password-1", "", data)
		return err
	}
	assertAppError(t, register(nil), errcode.ErrInvalidParams)
	assertAppError(t, register(testutil.Avatar()[:30]), errcode.ErrFileInvalid)
	assertAppError(t, register(make([]byte, MaxAvatarBytes+1)), errcode.ErrFileTooLarge)
	objects.putErr = errors.New("offline")
	assertAppError(t, register(testutil.Avatar()), errcode.ErrFileUploadFailed)
	if f.users.createCalls != 0 {
		t.Fatal("头像无效或存储失败时不应创建用户")
	}
	objects.putErr = nil
	f.users.createDuplicate = true
	assertAppError(t, register(testutil.Avatar()), errcode.ErrUsernameExists)
	if len(objects.objects) != 0 {
		t.Fatal("创建用户失败后应清理头像")
	}
}

func TestRegisterDuplicateUsername(t *testing.T) {
	f := newAuthFixture()
	if _, err := f.svc.Register(context.Background(), "alice", "password-1", "", testutil.Avatar()); err != nil {
		t.Fatalf("first register: %v", err)
	}
	_, err := f.svc.Register(context.Background(), "ALICE", "password-2", "", testutil.Avatar())
	assertAppError(t, err, errcode.ErrUsernameExists)
	if f.users.createCalls != 1 {
		t.Fatalf("duplicate pre-check should avoid a second create, createCalls = %d", f.users.createCalls)
	}
}

func TestRegisterConcurrentDuplicateMapsToUsernameExists(t *testing.T) {
	f := newAuthFixture()
	f.users.createDuplicate = true
	_, err := f.svc.Register(context.Background(), "alice", "password-1", "", testutil.Avatar())
	assertAppError(t, err, errcode.ErrUsernameExists)
}

func TestRegisterPropagatesStoreErrors(t *testing.T) {
	storeErr := errors.New("db down")
	t.Run("lookup failure", func(t *testing.T) {
		f := newAuthFixture()
		f.users.errFindByUsername = storeErr
		_, err := f.svc.Register(context.Background(), "alice", "password-1", "", testutil.Avatar())
		if !errors.Is(err, storeErr) {
			t.Fatalf("expected store error, got %v", err)
		}
	})
	t.Run("create failure", func(t *testing.T) {
		f := newAuthFixture()
		f.users.errCreate = storeErr
		_, err := f.svc.Register(context.Background(), "alice", "password-1", "", testutil.Avatar())
		if !errors.Is(err, storeErr) {
			t.Fatalf("expected store error, got %v", err)
		}
	})
}

func TestLoginIssuesSessionAndTokens(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	before := time.Now().UTC()

	result, err := f.svc.Login(context.Background(), "  ALICE  ", "correct-horse", "  desktop-1  ")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	if result.User == nil || result.User.ID != user.ID {
		t.Fatalf("login user = %+v, want ID %d", result.User, user.ID)
	}
	if result.AccessToken == "" || result.RefreshToken == "" {
		t.Fatalf("login must issue both tokens")
	}
	if result.ExpiresAt.IsZero() || result.ExpiresAt.Before(before) {
		t.Fatalf("expires_at = %v is not in the future", result.ExpiresAt)
	}

	// The access token must carry the user and session identity.
	claims, err := f.tokens.Parse(result.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}
	if claims.UserID != user.ID {
		t.Fatalf("token uid = %d, want %d", claims.UserID, user.ID)
	}
	session, ok := f.sessions.get(claims.SessionID)
	if !ok {
		t.Fatalf("session %d was not persisted", claims.SessionID)
	}
	if session.UserID != user.ID {
		t.Fatalf("session user_id = %d, want %d", session.UserID, user.ID)
	}
	if session.DeviceID != "desktop-1" {
		t.Fatalf("device_id = %q, want %q", session.DeviceID, "desktop-1")
	}
	if session.RefreshHash != utils.HashRefreshToken(result.RefreshToken) {
		t.Fatalf("session must store only the refresh token hash")
	}
	if session.RefreshHash == result.RefreshToken {
		t.Fatalf("refresh token must not be stored in plaintext")
	}
	wantExpiry := before.Add(RefreshTokenTTL)
	if session.ExpiresAt.Before(wantExpiry.Add(-time.Second)) || session.ExpiresAt.After(wantExpiry.Add(2*time.Second)) {
		t.Fatalf("session expires_at = %v, want about %v", session.ExpiresAt, wantExpiry)
	}
	if session.RevokedAt != nil {
		t.Fatalf("new session must not be revoked")
	}
}

func TestLoginDefaultsBlankDeviceID(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	result, err := f.svc.Login(context.Background(), "alice", "correct-horse", "   ")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	claims, err := f.tokens.Parse(result.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}
	session, ok := f.sessions.get(claims.SessionID)
	if !ok {
		t.Fatalf("session %d was not persisted", claims.SessionID)
	}
	if session.DeviceID != DefaultDeviceID {
		t.Fatalf("device_id = %q, want %q", session.DeviceID, DefaultDeviceID)
	}
}

func TestLoginRejectsBadCredentials(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")

	t.Run("wrong password", func(t *testing.T) {
		_, err := f.svc.Login(context.Background(), "alice", "wrong-horse", "")
		assertAppError(t, err, errcode.ErrInvalidCredentials)
	})
	t.Run("unknown user", func(t *testing.T) {
		_, err := f.svc.Login(context.Background(), "nobody", "correct-horse", "")
		assertAppError(t, err, errcode.ErrInvalidCredentials)
	})
	t.Run("missing username", func(t *testing.T) {
		_, err := f.svc.Login(context.Background(), "   ", "correct-horse", "")
		assertAppError(t, err, errcode.ErrInvalidParams)
	})
	t.Run("missing password", func(t *testing.T) {
		_, err := f.svc.Login(context.Background(), "alice", "", "")
		assertAppError(t, err, errcode.ErrInvalidParams)
	})
	if f.sessions.nextID != 0 {
		t.Fatalf("failed logins must not create sessions")
	}
}

func TestLoginRevokesSessionWhenTokenIssueFails(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	f.svc.tokens = nil

	_, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err == nil {
		t.Fatal("签发令牌失败时登录必须返回错误")
	}
	if len(f.sessions.sessions) != 1 || f.sessions.revokeCalls != 1 {
		t.Fatalf("登录失败后应补偿吊销刚创建的会话，sessions=%d revokeCalls=%d", len(f.sessions.sessions), f.sessions.revokeCalls)
	}
	for _, session := range f.sessions.sessions {
		if session.RevokedAt == nil {
			t.Fatal("令牌签发失败后遗留了未吊销会话")
		}
	}
}

func TestLoginRejectsDisabledUser(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	user.Status = model.UserStatusDisabled
	f.users.seed(user)

	_, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	assertAppError(t, err, errcode.ErrUserDisabled)
	if f.sessions.nextID != 0 {
		t.Fatalf("disabled users must not receive a session")
	}
}

func TestLoginDeviceIDTooLong(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	_, err := f.svc.Login(context.Background(), "alice", "correct-horse", strings.Repeat("d", 65))
	assertAppError(t, err, errcode.ErrInvalidParams)
}

func TestRefreshRotatesTokensAndInvalidatesOldRefreshToken(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "desktop")
	if err != nil {
		t.Fatalf("login: %v", err)
	}

	pair, err := f.svc.Refresh(context.Background(), login.RefreshToken)
	if err != nil {
		t.Fatalf("refresh: %v", err)
	}
	if pair.AccessToken == "" || pair.RefreshToken == "" {
		t.Fatalf("refresh must return both tokens")
	}
	if pair.RefreshToken == login.RefreshToken {
		t.Fatalf("refresh token must rotate")
	}
	if pair.RefreshToken == login.RefreshToken {
		t.Fatalf("refresh token must change")
	}
	if pair.ExpiresAt.Before(time.Now().UTC()) {
		t.Fatalf("expires_at = %v is not in the future", pair.ExpiresAt)
	}
	claims, err := f.tokens.Parse(pair.AccessToken)
	if err != nil {
		t.Fatalf("parse rotated access token: %v", err)
	}
	if claims.UserID != user.ID {
		t.Fatalf("rotated token uid = %d, want %d", claims.UserID, user.ID)
	}

	// Reusing the old refresh token must fail because its hash was replaced.
	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	assertAppError(t, err, errcode.ErrTokenInvalid)

	// The rotated refresh token keeps working.
	if _, err := f.svc.Refresh(context.Background(), pair.RefreshToken); err != nil {
		t.Fatalf("refresh with rotated token: %v", err)
	}
}

func TestRefreshRejectsInvalidInput(t *testing.T) {
	f := newAuthFixture()
	_, err := f.svc.Refresh(context.Background(), "   ")
	assertAppError(t, err, errcode.ErrInvalidParams)

	_, err = f.svc.Refresh(context.Background(), "unknown-refresh-token")
	assertAppError(t, err, errcode.ErrTokenInvalid)
}

func TestRefreshRejectsRevokedSession(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}
	if err := f.svc.Logout(context.Background(), claims.SessionID); err != nil {
		t.Fatalf("logout: %v", err)
	}
	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	assertAppError(t, err, errcode.ErrSessionRevoked)
}

func TestRefreshRejectsExpiredSession(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	f.svc.now = func() time.Time { return time.Now().UTC().Add(RefreshTokenTTL + time.Hour) }
	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	assertAppError(t, err, errcode.ErrTokenExpired)
}

func TestRefreshRejectsDisabledUser(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	user.Status = model.UserStatusDisabled
	f.users.seed(user)

	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	assertAppError(t, err, errcode.ErrUserDisabled)
}

func TestRefreshRejectsLostRotationRace(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	// Simulate another request rotating the same token first.
	hash := utils.HashRefreshToken(login.RefreshToken)
	var sessionID uint64
	f.sessions.mu.Lock()
	for id, session := range f.sessions.sessions {
		if session.RefreshHash == hash {
			session.RefreshHash = "rotated-by-someone-else"
			f.sessions.sessions[id] = session
			sessionID = id
		}
	}
	f.sessions.mu.Unlock()
	if sessionID == 0 {
		t.Fatalf("session not found")
	}

	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	assertAppError(t, err, errcode.ErrTokenInvalid)
}

func TestRefreshPropagatesStoreErrors(t *testing.T) {
	storeErr := errors.New("db down")
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	f.sessions.errRotate = storeErr
	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	if !errors.Is(err, storeErr) {
		t.Fatalf("expected store error, got %v", err)
	}
}

func TestLogoutRevokesSession(t *testing.T) {
	f := newAuthFixture()
	f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}

	if err := f.svc.Logout(context.Background(), claims.SessionID); err != nil {
		t.Fatalf("logout: %v", err)
	}
	session, ok := f.sessions.get(claims.SessionID)
	if !ok {
		t.Fatalf("session missing after logout")
	}
	if session.RevokedAt == nil {
		t.Fatalf("logout must set revoked_at")
	}

	// Both the access token and the refresh token stop working immediately.
	_, err = f.svc.Authenticate(context.Background(), login.AccessToken)
	assertAppError(t, err, errcode.ErrSessionRevoked)
	_, err = f.svc.Refresh(context.Background(), login.RefreshToken)
	assertAppError(t, err, errcode.ErrSessionRevoked)

	// Logging out again is harmless.
	if err := f.svc.Logout(context.Background(), claims.SessionID); err != nil {
		t.Fatalf("second logout: %v", err)
	}
}

func TestLogoutRequiresSessionID(t *testing.T) {
	f := newAuthFixture()
	err := f.svc.Logout(context.Background(), 0)
	assertAppError(t, err, errcode.ErrUnauthenticated)
	if f.sessions.revokeCalls != 0 {
		t.Fatalf("logout with zero session id must not touch the store")
	}
}

type recordingSessionKicker struct {
	calls int
	user  uint64
	sess  uint64
}

func (k *recordingSessionKicker) KickSession(_ context.Context, userID, sessionID uint64) error {
	k.calls++
	k.user = userID
	k.sess = sessionID
	return nil
}

func TestLogoutKicksRevokedRealtimeSession(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}
	kicker := &recordingSessionKicker{}
	f.svc.SetSessionKicker(kicker)
	if err := f.svc.Logout(context.Background(), claims.SessionID); err != nil {
		t.Fatalf("logout: %v", err)
	}
	if kicker.calls != 1 || kicker.user != user.ID || kicker.sess != claims.SessionID {
		t.Fatalf("吊销会话后应踢除对应实时连接: kicker=%+v", kicker)
	}
}

func TestLogoutPropagatesStoreError(t *testing.T) {
	storeErr := errors.New("db down")
	f := newAuthFixture()
	f.sessions.errRevoke = storeErr
	err := f.svc.Logout(context.Background(), 7)
	if !errors.Is(err, storeErr) {
		t.Fatalf("expected store error, got %v", err)
	}
}

func TestAuthenticateReturnsPrincipalForValidToken(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}

	principal, err := f.svc.Authenticate(context.Background(), login.AccessToken)
	if err != nil {
		t.Fatalf("authenticate: %v", err)
	}
	if principal.UserID != user.ID || principal.SessionID != claims.SessionID {
		t.Fatalf("principal = %+v, want user %d session %d", principal, user.ID, claims.SessionID)
	}
	if !principal.ExpiresAt.Equal(claims.ExpiresAt) {
		t.Fatalf("认证有效期应为 JWT 到期时间: got %v want %v", principal.ExpiresAt, claims.ExpiresAt)
	}
}

func TestAuthenticateRejectsInvalidTokens(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}

	t.Run("empty token", func(t *testing.T) {
		_, err := f.svc.Authenticate(context.Background(), "   ")
		assertAppError(t, err, errcode.ErrUnauthenticated)
	})
	t.Run("garbage token", func(t *testing.T) {
		_, err := f.svc.Authenticate(context.Background(), "not-a-jwt")
		assertAppError(t, err, errcode.ErrTokenInvalid)
	})
	t.Run("token signed with another secret", func(t *testing.T) {
		other := jwt.NewManager("another-secret", time.Hour)
		token, _, err := other.Issue(user.ID, claims.SessionID)
		if err != nil {
			t.Fatalf("issue: %v", err)
		}
		_, err = f.svc.Authenticate(context.Background(), token)
		assertAppError(t, err, errcode.ErrTokenInvalid)
	})
	t.Run("expired access token", func(t *testing.T) {
		expired := jwt.NewManager(testJWTSecret, 0)
		token, _, err := expired.Issue(user.ID, claims.SessionID)
		if err != nil {
			t.Fatalf("issue: %v", err)
		}
		_, err = f.svc.Authenticate(context.Background(), token)
		assertAppError(t, err, errcode.ErrTokenExpired)
	})
	t.Run("unknown session", func(t *testing.T) {
		token, _, err := f.tokens.Issue(user.ID, 123456)
		if err != nil {
			t.Fatalf("issue: %v", err)
		}
		_, err = f.svc.Authenticate(context.Background(), token)
		assertAppError(t, err, errcode.ErrTokenInvalid)
	})
	t.Run("session belongs to another user", func(t *testing.T) {
		other := f.seedUser(t, "bob", "correct-horse")
		token, _, err := f.tokens.Issue(other.ID, claims.SessionID)
		if err != nil {
			t.Fatalf("issue: %v", err)
		}
		_, err = f.svc.Authenticate(context.Background(), token)
		assertAppError(t, err, errcode.ErrTokenInvalid)
	})
	t.Run("unknown user", func(t *testing.T) {
		session := f.sessions.seed(model.UserSession{
			UserID:      999,
			DeviceID:    "desktop",
			RefreshHash: "hash",
			ExpiresAt:   time.Now().UTC().Add(time.Hour),
		})
		token, _, err := f.tokens.Issue(999, session.ID)
		if err != nil {
			t.Fatalf("issue: %v", err)
		}
		_, err = f.svc.Authenticate(context.Background(), token)
		assertAppError(t, err, errcode.ErrTokenInvalid)
	})
}

func TestAuthenticateRejectsRevokedDisabledAndExpiredSessions(t *testing.T) {
	t.Run("revoked session", func(t *testing.T) {
		f := newAuthFixture()
		f.seedUser(t, "alice", "correct-horse")
		login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
		if err != nil {
			t.Fatalf("login: %v", err)
		}
		claims, err := f.tokens.Parse(login.AccessToken)
		if err != nil {
			t.Fatalf("parse: %v", err)
		}
		if err := f.svc.Logout(context.Background(), claims.SessionID); err != nil {
			t.Fatalf("logout: %v", err)
		}
		_, err = f.svc.Authenticate(context.Background(), login.AccessToken)
		assertAppError(t, err, errcode.ErrSessionRevoked)
	})

	t.Run("disabled user", func(t *testing.T) {
		f := newAuthFixture()
		user := f.seedUser(t, "alice", "correct-horse")
		login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
		if err != nil {
			t.Fatalf("login: %v", err)
		}
		user.Status = model.UserStatusDisabled
		f.users.seed(user)
		_, err = f.svc.Authenticate(context.Background(), login.AccessToken)
		assertAppError(t, err, errcode.ErrUserDisabled)
	})

	t.Run("expired session", func(t *testing.T) {
		f := newAuthFixture()
		f.svc.tokens = jwt.NewManager(testJWTSecret, 30*24*time.Hour)
		f.seedUser(t, "alice", "correct-horse")
		login, err := f.svc.Login(context.Background(), "alice", "correct-horse", "")
		if err != nil {
			t.Fatalf("login: %v", err)
		}
		f.svc.now = func() time.Time { return time.Now().UTC().Add(RefreshTokenTTL + time.Hour) }
		_, err = f.svc.Authenticate(context.Background(), login.AccessToken)
		assertAppError(t, err, errcode.ErrTokenExpired)
	})
}

func TestAuthenticatePropagatesStoreErrors(t *testing.T) {
	storeErr := errors.New("db down")
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	session := f.sessions.seed(model.UserSession{
		UserID:      user.ID,
		DeviceID:    "desktop",
		RefreshHash: "hash-" + uuid.NewString(),
		ExpiresAt:   time.Now().UTC().Add(time.Hour),
	})
	token, _, err := f.tokens.Issue(user.ID, session.ID)
	if err != nil {
		t.Fatalf("issue: %v", err)
	}
	f.users.errFindByID = storeErr
	_, err = f.svc.Authenticate(context.Background(), token)
	if !errors.Is(err, storeErr) {
		t.Fatalf("expected store error, got %v", err)
	}
}

func TestAuthenticateDoesNotSwallowRepositoryNotFound(t *testing.T) {
	f := newAuthFixture()
	user := f.seedUser(t, "alice", "correct-horse")
	token, _, err := f.tokens.Issue(user.ID, 4242)
	if err != nil {
		t.Fatalf("issue: %v", err)
	}
	_, err = f.svc.Authenticate(context.Background(), token)
	assertAppError(t, err, errcode.ErrTokenInvalid)
	if errors.Is(err, repository.ErrNotFound) {
		// The repository sentinel may be wrapped internally but the public
		// classification must stay ErrTokenInvalid.
		var appErr *errcode.AppError
		if !errors.As(err, &appErr) || appErr.Code != errcode.ErrTokenInvalid.Code {
			t.Fatalf("unexpected error classification: %v", err)
		}
	}
}

func TestNormalizeUsername(t *testing.T) {
	cases := map[string]string{
		"Alice":     "alice",
		"  BOB_1  ": "bob_1",
		"carol.x":   "carol.x",
		"":          "",
	}
	for in, want := range cases {
		if got := NormalizeUsername(in); got != want {
			t.Fatalf("NormalizeUsername(%q) = %q, want %q", in, got, want)
		}
	}
}
