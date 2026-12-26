package router

import (
	"context"
	"encoding/base64"
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"net/url"
	"sort"
	"strconv"
	"strings"
	"sync"
	"testing"
	"time"

	"github.com/gin-gonic/gin"

	"goim/internal/api/handler"
	"goim/internal/api/middleware"
	miniostore "goim/internal/infrastructure/minio"
	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/internal/testutil"
	"goim/pkg/errcode"
	"goim/pkg/jwt"
	"goim/pkg/utils"
)

const routerTestSecret = "router-test-secret-not-used-in-production"

// memUserStore 是测试使用的内存用户仓储，用于在不访问 MySQL 的情况下
// 覆盖完整 HTTP 调用栈。
type memUserStore struct {
	mu     sync.Mutex
	nextID uint64
	users  map[uint64]model.User
}

func newMemUserStore() *memUserStore {
	return &memUserStore{users: make(map[uint64]model.User)}
}

func (s *memUserStore) Create(_ context.Context, user *model.User) error {
	s.mu.Lock()
	defer s.mu.Unlock()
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

func (s *memUserStore) FindByID(_ context.Context, id uint64) (*model.User, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	user, ok := s.users[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &user, nil
}

func (s *memUserStore) FindByUsername(_ context.Context, username string) (*model.User, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, user := range s.users {
		if user.Username == username {
			copy := user
			return &copy, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (s *memUserStore) Search(_ context.Context, keyword string, offset, limit int) ([]model.User, int64, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	needle := strings.ToLower(keyword)
	matched := make([]model.User, 0)
	for _, user := range s.users {
		if user.Status != model.UserStatusActive {
			continue
		}
		if strings.Contains(strings.ToLower(user.Username), needle) || strings.Contains(strings.ToLower(user.Nickname), needle) {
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
	page := make([]model.User, end-offset)
	copy(page, matched[offset:end])
	return page, total, nil
}

func (s *memUserStore) UpdateAvatar(_ context.Context, id uint64, avatarKey string, updatedAt time.Time) (*model.User, error) {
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

func (s *memUserStore) setStatus(username string, status int8) {
	s.mu.Lock()
	defer s.mu.Unlock()
	for id, user := range s.users {
		if user.Username == username {
			user.Status = status
			s.users[id] = user
		}
	}
}

func (s *memUserStore) count() int {
	s.mu.Lock()
	defer s.mu.Unlock()
	return len(s.users)
}

// memSessionStore is an in-memory service.SessionStore.
type memSessionStore struct {
	mu       sync.Mutex
	nextID   uint64
	sessions map[uint64]model.UserSession
}

func newMemSessionStore() *memSessionStore {
	return &memSessionStore{sessions: make(map[uint64]model.UserSession)}
}

func (s *memSessionStore) Create(_ context.Context, session *model.UserSession) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	s.nextID++
	session.ID = s.nextID
	s.sessions[session.ID] = *session
	return nil
}

func (s *memSessionStore) FindByID(_ context.Context, id uint64) (*model.UserSession, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	session, ok := s.sessions[id]
	if !ok {
		return nil, repository.ErrNotFound
	}
	return &session, nil
}

func (s *memSessionStore) FindByRefreshHash(_ context.Context, refreshHash string) (*model.UserSession, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	for _, session := range s.sessions {
		if session.RefreshHash == refreshHash {
			copy := session
			return &copy, nil
		}
	}
	return nil, repository.ErrNotFound
}

func (s *memSessionStore) RotateRefreshHash(_ context.Context, id uint64, oldHash, newHash string, expiresAt time.Time) (bool, error) {
	s.mu.Lock()
	defer s.mu.Unlock()
	session, ok := s.sessions[id]
	if !ok || session.RevokedAt != nil || session.RefreshHash != oldHash {
		return false, nil
	}
	session.RefreshHash = newHash
	session.ExpiresAt = expiresAt.UTC()
	s.sessions[id] = session
	return true, nil
}

func (s *memSessionStore) Revoke(_ context.Context, id uint64, revokedAt time.Time) error {
	s.mu.Lock()
	defer s.mu.Unlock()
	session, ok := s.sessions[id]
	if !ok || session.RevokedAt != nil {
		return nil
	}
	at := revokedAt.UTC()
	session.RevokedAt = &at
	s.sessions[id] = session
	return nil
}

func (s *memSessionStore) setExpiresAt(id uint64, at time.Time) {
	s.mu.Lock()
	defer s.mu.Unlock()
	session, ok := s.sessions[id]
	if !ok {
		return
	}
	session.ExpiresAt = at.UTC()
	s.sessions[id] = session
}

func (s *memSessionStore) all() []model.UserSession {
	s.mu.Lock()
	defer s.mu.Unlock()
	out := make([]model.UserSession, 0, len(s.sessions))
	for _, session := range s.sessions {
		out = append(out, session)
	}
	return out
}

type routerLimiterCall struct {
	key    string
	limit  int
	window time.Duration
}

type fakeRouterLimiter struct {
	mu    sync.Mutex
	allow bool
	err   error
	calls []routerLimiterCall
}

func (f *fakeRouterLimiter) Allow(_ context.Context, key string, limit int, window time.Duration) (bool, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.calls = append(f.calls, routerLimiterCall{key: key, limit: limit, window: window})
	if f.err != nil {
		return false, f.err
	}
	return f.allow, nil
}

func (f *fakeRouterLimiter) setAllow(allow bool) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.allow = allow
}

func (f *fakeRouterLimiter) reset() {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.calls = nil
}

func (f *fakeRouterLimiter) snapshot() []routerLimiterCall {
	f.mu.Lock()
	defer f.mu.Unlock()
	out := make([]routerLimiterCall, len(f.calls))
	copy(out, f.calls)
	return out
}

type accountFixture struct {
	t        *testing.T
	engine   *gin.Engine
	users    *memUserStore
	sessions *memSessionStore
	tokens   *jwt.Manager
	limiter  *fakeRouterLimiter
}

func newAccountFixture(t *testing.T) *accountFixture {
	t.Helper()
	users := newMemUserStore()
	sessions := newMemSessionStore()
	tokens := jwt.NewManager(routerTestSecret, time.Hour)
	authSvc := service.NewAuthService(users, sessions, tokens)
	objects, err := miniostore.New(testutil.AvatarStore(t))
	if err != nil {
		t.Fatal(err)
	}
	authSvc.SetObjectStore(objects)
	userSvc := service.NewUserService(users)
	limiter := &fakeRouterLimiter{allow: true}
	engine := New(Options{
		NodeID:        "node-test",
		InstanceID:    "node-test-12345678",
		Ready:         func() bool { return true },
		Auth:          handler.NewAuthHandler(authSvc),
		Users:         handler.NewUserHandler(userSvc),
		Authenticator: authSvc,
		Limiter:       limiter,
	})
	return &accountFixture{
		t:        t,
		engine:   engine,
		users:    users,
		sessions: sessions,
		tokens:   tokens,
		limiter:  limiter,
	}
}

func TestJSONBodyLimitReturnsRequestTooLarge(t *testing.T) {
	f := newAccountFixture(t)
	body := `{"username":"alice","password":"correct-horse","nickname":"` + strings.Repeat("a", int(middleware.MaxRegistrationBytes)) + `"}`
	w := f.do(http.MethodPost, "/api/v1/auth/register", body, "")
	if w.Code != http.StatusRequestEntityTooLarge {
		t.Fatalf("超限请求状态码 = %d，期望 413；body=%s", w.Code, w.Body.String())
	}
	if got := decodeEnvelope(t, w); got.Code != errcode.CodeRequestTooLarge {
		t.Fatalf("超限请求业务码 = %d，期望 %d", got.Code, errcode.CodeRequestTooLarge)
	}
	if f.users.count() != 0 {
		t.Fatal("超限请求不得创建用户")
	}
}

func (f *accountFixture) do(method, path, body, token string) *httptest.ResponseRecorder {
	f.t.Helper()
	var reader io.Reader
	if body != "" {
		reader = strings.NewReader(body)
	}
	req := httptest.NewRequest(method, path, reader)
	if body != "" {
		req.Header.Set("Content-Type", "application/json")
	}
	if token != "" {
		req.Header.Set("Authorization", "Bearer "+token)
	}
	w := httptest.NewRecorder()
	f.engine.ServeHTTP(w, req)
	return w
}

type testEnvelope struct {
	Code      int             `json:"code"`
	Message   string          `json:"message"`
	Data      json.RawMessage `json:"data"`
	RequestID string          `json:"request_id"`
}

func decodeEnvelope(t *testing.T, w *httptest.ResponseRecorder) testEnvelope {
	t.Helper()
	var env testEnvelope
	if err := json.Unmarshal(w.Body.Bytes(), &env); err != nil {
		t.Fatalf("decode envelope %q: %v", w.Body.String(), err)
	}
	return env
}

func decodeData[T any](t *testing.T, env testEnvelope) T {
	t.Helper()
	var out T
	if err := json.Unmarshal(env.Data, &out); err != nil {
		t.Fatalf("decode data %s: %v", string(env.Data), err)
	}
	return out
}

func expectError(t *testing.T, w *httptest.ResponseRecorder, status, code int) testEnvelope {
	t.Helper()
	if w.Code != status {
		t.Fatalf("status = %d, want %d (body %s)", w.Code, status, w.Body.String())
	}
	env := decodeEnvelope(t, w)
	if env.Code != code {
		t.Fatalf("code = %d, want %d (body %s)", env.Code, code, w.Body.String())
	}
	if strings.TrimSpace(string(env.Data)) != "null" {
		t.Fatalf("error data = %s, want null", string(env.Data))
	}
	return env
}

type testUserDTO struct {
	ID        string    `json:"id"`
	Username  string    `json:"username"`
	Nickname  string    `json:"nickname"`
	AvatarKey *string   `json:"avatar_key"`
	Status    int8      `json:"status"`
	CreatedAt time.Time `json:"created_at"`
	UpdatedAt time.Time `json:"updated_at"`
}

type testLoginDTO struct {
	User         testUserDTO `json:"user"`
	AccessToken  string      `json:"access_token"`
	RefreshToken string      `json:"refresh_token"`
	ExpiresAt    time.Time   `json:"expires_at"`
}

type testTokenDTO struct {
	AccessToken  string    `json:"access_token"`
	RefreshToken string    `json:"refresh_token"`
	ExpiresAt    time.Time `json:"expires_at"`
}

type testPageDTO struct {
	Items    []testUserDTO `json:"items"`
	Page     int           `json:"page"`
	PageSize int           `json:"page_size"`
	Total    int64         `json:"total"`
}

func mustUserID(t *testing.T, dto testUserDTO) uint64 {
	t.Helper()
	id, err := strconv.ParseUint(dto.ID, 10, 64)
	if err != nil || id == 0 {
		t.Fatalf("user id %q is not a positive decimal string: %v", dto.ID, err)
	}
	return id
}

func (f *accountFixture) register(username, password, nickname string) testUserDTO {
	f.t.Helper()
	payload, err := json.Marshal(map[string]string{
		"username": username,
		"password": password,
		"nickname": nickname,
		"avatar":   base64.StdEncoding.EncodeToString(testutil.Avatar()),
	})
	if err != nil {
		f.t.Fatalf("marshal register payload: %v", err)
	}
	w := f.do(http.MethodPost, "/api/v1/auth/register", string(payload), "")
	if w.Code != http.StatusCreated {
		f.t.Fatalf("register %q status = %d, want 201 (body %s)", username, w.Code, w.Body.String())
	}
	env := decodeEnvelope(f.t, w)
	if env.Code != errcode.CodeOK {
		f.t.Fatalf("register %q code = %d, want 0 (body %s)", username, env.Code, w.Body.String())
	}
	return decodeData[testUserDTO](f.t, env)
}

func (f *accountFixture) login(username, password, deviceID string) testLoginDTO {
	f.t.Helper()
	payload, err := json.Marshal(map[string]string{
		"username":  username,
		"password":  password,
		"device_id": deviceID,
	})
	if err != nil {
		f.t.Fatalf("marshal login payload: %v", err)
	}
	w := f.do(http.MethodPost, "/api/v1/auth/login", string(payload), "")
	if w.Code != http.StatusOK {
		f.t.Fatalf("login %q status = %d, want 200 (body %s)", username, w.Code, w.Body.String())
	}
	env := decodeEnvelope(f.t, w)
	if env.Code != errcode.CodeOK {
		f.t.Fatalf("login %q code = %d, want 0 (body %s)", username, env.Code, w.Body.String())
	}
	return decodeData[testLoginDTO](f.t, env)
}

func TestRegisterNormalizesUsernameAndStoresHash(t *testing.T) {
	f := newAccountFixture(t)
	const password = "correct-horse-1"

	payload := `{"username":"  Alice  ","password":"` + password + `","nickname":" Alice W ","avatar":"` + base64.StdEncoding.EncodeToString(testutil.Avatar()) + `"}`
	req := httptest.NewRequest(http.MethodPost, "/api/v1/auth/register", strings.NewReader(payload))
	req.Header.Set("Content-Type", "application/json")
	req.Header.Set("X-Request-ID", "req-register-0001")
	w := httptest.NewRecorder()
	f.engine.ServeHTTP(w, req)

	if w.Code != http.StatusCreated {
		t.Fatalf("status = %d, want 201 (body %s)", w.Code, w.Body.String())
	}
	if got := w.Header().Get("X-Request-ID"); got != "req-register-0001" {
		t.Fatalf("response request id = %q, want echoed header", got)
	}
	env := decodeEnvelope(t, w)
	if env.Code != errcode.CodeOK || env.RequestID != "req-register-0001" {
		t.Fatalf("envelope = %+v", env)
	}
	user := decodeData[testUserDTO](t, env)
	if user.Username != "alice" {
		t.Fatalf("username = %q, want normalized lowercase %q", user.Username, "alice")
	}
	if user.Nickname != "Alice W" {
		t.Fatalf("nickname = %q, want trimmed %q", user.Nickname, "Alice W")
	}
	if user.Status != model.UserStatusActive {
		t.Fatalf("status = %d, want active", user.Status)
	}
	if user.AvatarKey == nil || !strings.HasPrefix(*user.AvatarKey, "avatars/") {
		t.Fatal("注册成功后应返回头像 Key")
	}
	mustUserID(t, user)
	if user.CreatedAt.IsZero() || user.UpdatedAt.IsZero() {
		t.Fatalf("timestamps must be set: %+v", user)
	}
	if user.CreatedAt.Location() != time.UTC || user.UpdatedAt.Location() != time.UTC {
		t.Fatalf("timestamps must be UTC: %v %v", user.CreatedAt, user.UpdatedAt)
	}

	body := w.Body.String()
	for _, forbidden := range []string{"password", "hash", password} {
		if strings.Contains(strings.ToLower(body), strings.ToLower(forbidden)) {
			t.Fatalf("register response leaks %q: %s", forbidden, body)
		}
	}

	stored, err := f.users.FindByUsername(context.Background(), "alice")
	if err != nil {
		t.Fatalf("stored user lookup: %v", err)
	}
	if stored.PasswordHash == password {
		t.Fatalf("password must not be stored in plaintext")
	}
	if !strings.HasPrefix(stored.PasswordHash, "$2") {
		t.Fatalf("password hash is not bcrypt: %q", stored.PasswordHash)
	}
	if !utils.VerifyPassword(stored.PasswordHash, password) {
		t.Fatalf("stored hash does not verify against original password")
	}
}

func TestRegisterDefaultsNicknameToUsername(t *testing.T) {
	f := newAccountFixture(t)
	user := f.register("Bob_1", "another-pass-2", "")
	if user.Username != "bob_1" || user.Nickname != "bob_1" {
		t.Fatalf("user = %+v, want username/nickname bob_1", user)
	}
}

func TestRegisterRejectsInvalidInput(t *testing.T) {
	longNickname := strings.Repeat("名", service.MaxNicknameLen+1)
	longPassword := strings.Repeat("a", service.MaxPasswordLen+1)
	longUsername := strings.Repeat("a", 33)

	cases := []struct {
		name string
		body string
	}{
		{name: "缺少头像", body: `{"username":"alice","password":"correct-horse-1"}`},
		{name: "malformed json", body: "{"},
		{name: "empty body", body: ""},
		{name: "wrong field type", body: `{"username":123,"password":"correct-horse-1"}`},
		{name: "missing username", body: `{"password":"correct-horse-1"}`},
		{name: "blank username", body: `{"username":"   ","password":"correct-horse-1"}`},
		{name: "short username", body: `{"username":"ab","password":"correct-horse-1"}`},
		{name: "username with space", body: `{"username":"al ice","password":"correct-horse-1"}`},
		{name: "username too long", body: mustJSON(t, map[string]string{"username": longUsername, "password": "correct-horse-1"})},
		{name: "short password", body: `{"username":"alice","password":"short"}`},
		{name: "password too long", body: mustJSON(t, map[string]string{"username": "alice", "password": longPassword})},
		{name: "blank password", body: `{"username":"alice","password":"         "}`},
		{name: "nickname too long", body: mustJSON(t, map[string]string{"username": "alice", "password": "correct-horse-1", "nickname": longNickname})},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			f := newAccountFixture(t)
			w := f.do(http.MethodPost, "/api/v1/auth/register", tc.body, "")
			expectError(t, w, http.StatusBadRequest, errcode.CodeInvalidParams)
			if f.users.count() != 0 {
				t.Fatalf("invalid register must not persist a user")
			}
		})
	}
}

func TestRegisterRejectsDuplicateUsername(t *testing.T) {
	f := newAccountFixture(t)
	f.register("alice", "correct-horse-1", "Alice")

	w := f.do(http.MethodPost, "/api/v1/auth/register", `{"username":"ALICE","password":"different-pass-9","avatar":"`+base64.StdEncoding.EncodeToString(testutil.Avatar())+`"}`, "")
	env := expectError(t, w, http.StatusConflict, errcode.CodeUsernameExists)
	if env.Message == "" {
		t.Fatalf("error message must be present")
	}
	if f.users.count() != 1 {
		t.Fatalf("duplicate register created an extra user, count = %d", f.users.count())
	}
}

func TestRegisterRateLimited(t *testing.T) {
	f := newAccountFixture(t)
	f.limiter.setAllow(false)

	w := f.do(http.MethodPost, "/api/v1/auth/register", `{"username":"alice","password":"correct-horse-1"}`, "")
	expectError(t, w, http.StatusTooManyRequests, errcode.CodeRateLimited)
	if f.users.count() != 0 {
		t.Fatalf("rate limited register must not persist a user")
	}

	calls := f.limiter.snapshot()
	if len(calls) != 1 {
		t.Fatalf("limiter calls = %d, want 1", len(calls))
	}
	want := routerLimiterCall{key: "im:rate:auth:register:192.0.2.1", limit: 10, window: time.Minute}
	if calls[0] != want {
		t.Fatalf("limiter call = %+v, want %+v", calls[0], want)
	}
}

func TestLoginReturnsTokensAndCreatesSession(t *testing.T) {
	f := newAccountFixture(t)
	const password = "correct-horse-1"
	registered := f.register("alice", password, "Alice")
	now := time.Now().UTC()

	w := f.do(http.MethodPost, "/api/v1/auth/login", `{"username":"ALICE","password":"`+password+`","device_id":"desktop-1"}`, "")
	if w.Code != http.StatusOK {
		t.Fatalf("login status = %d, want 200 (body %s)", w.Code, w.Body.String())
	}
	env := decodeEnvelope(t, w)
	if env.Code != errcode.CodeOK {
		t.Fatalf("login code = %d, want 0", env.Code)
	}
	body := w.Body.String()
	for _, forbidden := range []string{"password", "hash", password} {
		if strings.Contains(strings.ToLower(body), strings.ToLower(forbidden)) {
			t.Fatalf("login response leaks %q: %s", forbidden, body)
		}
	}
	login := decodeData[testLoginDTO](t, env)
	if login.User.ID != registered.ID || login.User.Username != "alice" || login.User.Nickname != "Alice" {
		t.Fatalf("login user = %+v, want registered %+v", login.User, registered)
	}
	if login.AccessToken == "" || login.RefreshToken == "" {
		t.Fatalf("tokens must be present: %+v", login)
	}
	if login.ExpiresAt.Location() != time.UTC {
		t.Fatalf("expires_at must be UTC, got %v", login.ExpiresAt)
	}
	if !login.ExpiresAt.After(now.Add(50*time.Minute)) || !login.ExpiresAt.Before(now.Add(70*time.Minute)) {
		t.Fatalf("expires_at = %v, want roughly one hour from %v", login.ExpiresAt, now)
	}

	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}
	userID := mustUserID(t, login.User)
	if claims.UserID != userID || claims.SessionID == 0 {
		t.Fatalf("claims = %+v, want uid %d and non-zero sid", claims, userID)
	}
	if claims.ExpiresAt.Unix() != login.ExpiresAt.Unix() {
		t.Fatalf("token exp = %v, response expires_at = %v", claims.ExpiresAt, login.ExpiresAt)
	}

	session, err := f.sessions.FindByID(context.Background(), claims.SessionID)
	if err != nil {
		t.Fatalf("find session: %v", err)
	}
	if session.UserID != userID || session.DeviceID != "desktop-1" {
		t.Fatalf("session = %+v, want uid %d device desktop-1", session, userID)
	}
	if session.RefreshHash == login.RefreshToken {
		t.Fatalf("refresh token must not be stored in plaintext")
	}
	if session.RefreshHash != utils.HashRefreshToken(login.RefreshToken) {
		t.Fatalf("stored refresh hash does not match SHA-256 of the refresh token")
	}
	if session.RevokedAt != nil {
		t.Fatalf("new session must not be revoked")
	}
	if !session.ExpiresAt.After(now.Add(service.RefreshTokenTTL-time.Hour)) || !session.ExpiresAt.Before(now.Add(service.RefreshTokenTTL+time.Hour)) {
		t.Fatalf("session expiry = %v, want about %v from %v", session.ExpiresAt, service.RefreshTokenTTL, now)
	}

	// A login without device_id falls back to the default device identifier.
	f.login("alice", password, "")
	sessions := f.sessions.all()
	if len(sessions) != 2 {
		t.Fatalf("sessions = %d, want 2", len(sessions))
	}
	foundDefault := false
	for _, s := range sessions {
		if s.DeviceID == service.DefaultDeviceID {
			foundDefault = true
		}
	}
	if !foundDefault {
		t.Fatalf("expected a session with default device id %q", service.DefaultDeviceID)
	}
}

func TestLoginRejectsBadCredentials(t *testing.T) {
	f := newAccountFixture(t)
	const password = "correct-horse-1"
	f.register("alice", password, "Alice")
	f.register("dave", password, "Dave")
	f.users.setStatus("dave", model.UserStatusDisabled)

	wrongPassword := f.do(http.MethodPost, "/api/v1/auth/login", `{"username":"alice","password":"wrong-password-1"}`, "")
	wrongEnv := expectError(t, wrongPassword, http.StatusUnauthorized, errcode.CodeInvalidCredentials)

	unknownUser := f.do(http.MethodPost, "/api/v1/auth/login", `{"username":"nobody","password":"wrong-password-1"}`, "")
	unknownEnv := expectError(t, unknownUser, http.StatusUnauthorized, errcode.CodeInvalidCredentials)
	if wrongEnv.Message != unknownEnv.Message {
		t.Fatalf("messages differ for wrong password (%q) and unknown user (%q)", wrongEnv.Message, unknownEnv.Message)
	}

	disabled := f.do(http.MethodPost, "/api/v1/auth/login", `{"username":"dave","password":"`+password+`"}`, "")
	expectError(t, disabled, http.StatusForbidden, errcode.CodeUserDisabled)

	if got := len(f.sessions.all()); got != 0 {
		t.Fatalf("failed logins created %d sessions, want 0", got)
	}

	invalid := []string{
		"{",
		`{"username":"","password":"x"}`,
		`{"username":"alice","password":""}`,
		mustJSON(t, map[string]string{"username": "alice", "password": password, "device_id": strings.Repeat("d", service.MaxDeviceIDLen+1)}),
	}
	for _, body := range invalid {
		w := f.do(http.MethodPost, "/api/v1/auth/login", body, "")
		expectError(t, w, http.StatusBadRequest, errcode.CodeInvalidParams)
	}
}

func TestLoginRateLimited(t *testing.T) {
	f := newAccountFixture(t)
	f.register("alice", "correct-horse-1", "Alice")
	f.limiter.reset()
	f.limiter.setAllow(false)

	w := f.do(http.MethodPost, "/api/v1/auth/login", `{"username":"alice","password":"correct-horse-1"}`, "")
	expectError(t, w, http.StatusTooManyRequests, errcode.CodeRateLimited)
	if len(f.sessions.all()) != 0 {
		t.Fatalf("rate limited login must not create a session")
	}

	calls := f.limiter.snapshot()
	if len(calls) != 1 {
		t.Fatalf("limiter calls = %d, want 1", len(calls))
	}
	want := routerLimiterCall{key: "im:rate:auth:login:192.0.2.1", limit: 30, window: time.Minute}
	if calls[0] != want {
		t.Fatalf("limiter call = %+v, want %+v", calls[0], want)
	}
}

func TestRefreshRotatesTokenAndRejectsReuse(t *testing.T) {
	f := newAccountFixture(t)
	f.register("alice", "correct-horse-1", "Alice")
	login := f.login("alice", "correct-horse-1", "desktop-1")
	loginClaims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse login access token: %v", err)
	}

	now := time.Now().UTC()
	w := f.do(http.MethodPost, "/api/v1/auth/refresh", mustJSON(t, map[string]string{"refresh_token": login.RefreshToken}), "")
	if w.Code != http.StatusOK {
		t.Fatalf("refresh status = %d, want 200 (body %s)", w.Code, w.Body.String())
	}
	env := decodeEnvelope(t, w)
	if env.Code != errcode.CodeOK {
		t.Fatalf("refresh code = %d, want 0", env.Code)
	}
	if strings.Contains(strings.ToLower(w.Body.String()), "password") {
		t.Fatalf("refresh response leaks password field: %s", w.Body.String())
	}
	first := decodeData[testTokenDTO](t, env)
	if first.AccessToken == "" || first.RefreshToken == "" {
		t.Fatalf("refreshed tokens must be present: %+v", first)
	}
	if first.RefreshToken == login.RefreshToken {
		t.Fatalf("refresh token must rotate")
	}
	if first.ExpiresAt.Location() != time.UTC || !first.ExpiresAt.After(now.Add(50*time.Minute)) || !first.ExpiresAt.Before(now.Add(70*time.Minute)) {
		t.Fatalf("expires_at = %v, want roughly one hour from %v", first.ExpiresAt, now)
	}
	claims, err := f.tokens.Parse(first.AccessToken)
	if err != nil {
		t.Fatalf("parse refreshed access token: %v", err)
	}
	if claims.UserID != loginClaims.UserID || claims.SessionID != loginClaims.SessionID {
		t.Fatalf("refreshed token identity changed: %+v vs %+v", claims, loginClaims)
	}

	// Reusing the rotated-out refresh token must fail and must not disturb the
	// currently valid refresh token.
	reuse := f.do(http.MethodPost, "/api/v1/auth/refresh", mustJSON(t, map[string]string{"refresh_token": login.RefreshToken}), "")
	expectError(t, reuse, http.StatusUnauthorized, errcode.CodeTokenInvalid)

	secondResp := f.do(http.MethodPost, "/api/v1/auth/refresh", mustJSON(t, map[string]string{"refresh_token": first.RefreshToken}), "")
	if secondResp.Code != http.StatusOK {
		t.Fatalf("refresh with rotated token status = %d, want 200 (body %s)", secondResp.Code, secondResp.Body.String())
	}
	second := decodeData[testTokenDTO](t, decodeEnvelope(t, secondResp))
	if second.RefreshToken == "" || second.RefreshToken == first.RefreshToken || second.RefreshToken == login.RefreshToken {
		t.Fatalf("second refresh did not rotate: %+v", second)
	}

	session, err := f.sessions.FindByID(context.Background(), loginClaims.SessionID)
	if err != nil {
		t.Fatalf("find session: %v", err)
	}
	if session.RefreshHash != utils.HashRefreshToken(second.RefreshToken) {
		t.Fatalf("stored refresh hash does not match the latest refresh token")
	}
	if session.RevokedAt != nil {
		t.Fatalf("refresh must not revoke the session")
	}
}

func TestRefreshValidationAndRateLimit(t *testing.T) {
	f := newAccountFixture(t)
	f.register("alice", "correct-horse-1", "Alice")

	for _, body := range []string{"{", `{"refresh_token":""}`, `{"refresh_token":"   "}`} {
		w := f.do(http.MethodPost, "/api/v1/auth/refresh", body, "")
		expectError(t, w, http.StatusBadRequest, errcode.CodeInvalidParams)
	}

	unknown := f.do(http.MethodPost, "/api/v1/auth/refresh", `{"refresh_token":"not-a-real-token"}`, "")
	expectError(t, unknown, http.StatusUnauthorized, errcode.CodeTokenInvalid)

	f.limiter.reset()
	f.limiter.setAllow(false)
	limited := f.do(http.MethodPost, "/api/v1/auth/refresh", `{"refresh_token":"not-a-real-token"}`, "")
	expectError(t, limited, http.StatusTooManyRequests, errcode.CodeRateLimited)

	calls := f.limiter.snapshot()
	if len(calls) != 1 {
		t.Fatalf("limiter calls = %d, want 1", len(calls))
	}
	want := routerLimiterCall{key: "im:rate:auth:refresh:192.0.2.1", limit: 60, window: time.Minute}
	if calls[0] != want {
		t.Fatalf("limiter call = %+v, want %+v", calls[0], want)
	}
}

func TestMeRequiresValidSession(t *testing.T) {
	f := newAccountFixture(t)
	const password = "correct-horse-1"
	registered := f.register("alice", password, "Alice")
	login := f.login("alice", password, "desktop-1")
	claims, err := f.tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}

	// Missing or malformed Authorization header.
	for _, header := range []string{"", "Basic abc", "Bearer"} {
		req := httptest.NewRequest(http.MethodGet, "/api/v1/users/me", nil)
		if header != "" {
			req.Header.Set("Authorization", header)
		}
		w := httptest.NewRecorder()
		f.engine.ServeHTTP(w, req)
		expectError(t, w, http.StatusUnauthorized, errcode.CodeUnauthenticated)
	}

	// Garbage token.
	expectError(t, f.do(http.MethodGet, "/api/v1/users/me", "", "not.a.jwt"), http.StatusUnauthorized, errcode.CodeTokenInvalid)

	// Valid token signature but unknown session.
	unknownSession, _, err := f.tokens.Issue(claims.UserID, claims.SessionID+999)
	if err != nil {
		t.Fatalf("issue unknown session token: %v", err)
	}
	expectError(t, f.do(http.MethodGet, "/api/v1/users/me", "", unknownSession), http.StatusUnauthorized, errcode.CodeTokenInvalid)

	// Token signed with a different secret.
	foreign := jwt.NewManager("another-secret-not-the-same-value", time.Hour)
	foreignToken, _, err := foreign.Issue(claims.UserID, claims.SessionID)
	if err != nil {
		t.Fatalf("issue foreign token: %v", err)
	}
	expectError(t, f.do(http.MethodGet, "/api/v1/users/me", "", foreignToken), http.StatusUnauthorized, errcode.CodeTokenInvalid)

	// Expired access token.
	expiredManager := jwt.NewManager(routerTestSecret, -time.Minute)
	expiredToken, _, err := expiredManager.Issue(claims.UserID, claims.SessionID)
	if err != nil {
		t.Fatalf("issue expired token: %v", err)
	}
	expectError(t, f.do(http.MethodGet, "/api/v1/users/me", "", expiredToken), http.StatusUnauthorized, errcode.CodeTokenExpired)

	// Valid token for an active session returns the user profile.
	w := f.do(http.MethodGet, "/api/v1/users/me", "", login.AccessToken)
	if w.Code != http.StatusOK {
		t.Fatalf("me status = %d, want 200 (body %s)", w.Code, w.Body.String())
	}
	env := decodeEnvelope(t, w)
	if env.Code != errcode.CodeOK {
		t.Fatalf("me code = %d, want 0", env.Code)
	}
	if env.RequestID == "" {
		t.Fatalf("request_id must be present in envelope")
	}
	body := w.Body.String()
	for _, forbidden := range []string{`"password`, "password_hash", "refresh_hash", password} {
		if strings.Contains(strings.ToLower(body), strings.ToLower(forbidden)) {
			t.Fatalf("me response leaks %q: %s", forbidden, body)
		}
	}
	me := decodeData[testUserDTO](t, env)
	if me.ID != registered.ID || me.Username != "alice" || me.Nickname != "Alice" || me.Status != model.UserStatusActive {
		t.Fatalf("me = %+v, want %+v", me, registered)
	}

	// A session whose refresh lifetime has elapsed rejects its access token.
	f.sessions.setExpiresAt(claims.SessionID, time.Now().UTC().Add(-time.Minute))
	expectError(t, f.do(http.MethodGet, "/api/v1/users/me", "", login.AccessToken), http.StatusUnauthorized, errcode.CodeTokenExpired)
}

func TestLogoutRevokesSession(t *testing.T) {
	f := newAccountFixture(t)
	const password = "correct-horse-1"
	f.register("alice", password, "Alice")
	sessionA := f.login("alice", password, "device-a")
	sessionB := f.login("alice", password, "device-b")
	claimsA, err := f.tokens.Parse(sessionA.AccessToken)
	if err != nil {
		t.Fatalf("parse session A token: %v", err)
	}

	w := f.do(http.MethodPost, "/api/v1/auth/logout", "", sessionA.AccessToken)
	if w.Code != http.StatusOK {
		t.Fatalf("logout status = %d, want 200 (body %s)", w.Code, w.Body.String())
	}
	env := decodeEnvelope(t, w)
	if env.Code != errcode.CodeOK {
		t.Fatalf("logout code = %d, want 0", env.Code)
	}
	if strings.TrimSpace(string(env.Data)) != "null" {
		t.Fatalf("logout data = %s, want null", string(env.Data))
	}

	// The revoked access token and its refresh token no longer work.
	expectError(t, f.do(http.MethodGet, "/api/v1/users/me", "", sessionA.AccessToken), http.StatusUnauthorized, errcode.CodeSessionRevoked)
	expectError(t, f.do(http.MethodPost, "/api/v1/auth/refresh", mustJSON(t, map[string]string{"refresh_token": sessionA.RefreshToken}), ""), http.StatusUnauthorized, errcode.CodeSessionRevoked)
	expectError(t, f.do(http.MethodPost, "/api/v1/auth/logout", "", sessionA.AccessToken), http.StatusUnauthorized, errcode.CodeSessionRevoked)

	// The other login session is unaffected.
	meB := f.do(http.MethodGet, "/api/v1/users/me", "", sessionB.AccessToken)
	if meB.Code != http.StatusOK {
		t.Fatalf("session B me status = %d, want 200 (body %s)", meB.Code, meB.Body.String())
	}
	refreshB := f.do(http.MethodPost, "/api/v1/auth/refresh", mustJSON(t, map[string]string{"refresh_token": sessionB.RefreshToken}), "")
	if refreshB.Code != http.StatusOK {
		t.Fatalf("session B refresh status = %d, want 200 (body %s)", refreshB.Code, refreshB.Body.String())
	}

	// Logout without a token is rejected before reaching the handler.
	expectError(t, f.do(http.MethodPost, "/api/v1/auth/logout", "", ""), http.StatusUnauthorized, errcode.CodeUnauthenticated)

	revoked, err := f.sessions.FindByID(context.Background(), claimsA.SessionID)
	if err != nil {
		t.Fatalf("find session A: %v", err)
	}
	if revoked.RevokedAt == nil {
		t.Fatalf("session A must be marked revoked")
	}
	claimsB, err := f.tokens.Parse(sessionB.AccessToken)
	if err != nil {
		t.Fatalf("parse session B token: %v", err)
	}
	active, err := f.sessions.FindByID(context.Background(), claimsB.SessionID)
	if err != nil {
		t.Fatalf("find session B: %v", err)
	}
	if active.RevokedAt != nil {
		t.Fatalf("session B must remain active")
	}
}

func TestSearchUsers(t *testing.T) {
	f := newAccountFixture(t)
	alice := f.register("alice", "correct-horse-1", "Alice")
	alice2 := f.register("alice2", "correct-horse-1", "Alice Two")
	carol := f.register("carol", "correct-horse-1", "Alice Fan")
	f.register("bob", "correct-horse-1", "Bobby")
	disabled := f.register("alice-disabled", "correct-horse-1", "Alice Disabled")
	f.users.setStatus("alice-disabled", model.UserStatusDisabled)
	bobLogin := f.login("bob", "correct-horse-1", "device-b")
	bobClaims, err := f.tokens.Parse(bobLogin.AccessToken)
	if err != nil {
		t.Fatalf("parse bob token: %v", err)
	}

	// Keyword "ali" matches usernames and nicknames case-insensitively while
	// excluding the disabled account.
	w := f.do(http.MethodGet, "/api/v1/users/search?q=ali", "", bobLogin.AccessToken)
	if w.Code != http.StatusOK {
		t.Fatalf("search status = %d, want 200 (body %s)", w.Code, w.Body.String())
	}
	env := decodeEnvelope(t, w)
	if env.Code != errcode.CodeOK {
		t.Fatalf("search code = %d, want 0", env.Code)
	}
	body := w.Body.String()
	for _, forbidden := range []string{"password", "hash", "disabled"} {
		if strings.Contains(strings.ToLower(body), strings.ToLower(forbidden)) {
			t.Fatalf("search response leaks %q: %s", forbidden, body)
		}
	}
	page := decodeData[testPageDTO](t, env)
	if page.Total != 3 || page.Page != 1 || page.PageSize != 20 {
		t.Fatalf("page meta = %+v, want total 3 page 1 page_size 20", page)
	}
	if len(page.Items) != 3 {
		t.Fatalf("items = %d, want 3", len(page.Items))
	}
	wantOrder := []testUserDTO{alice, alice2, carol}
	for i, item := range page.Items {
		mustUserID(t, item)
		if item.ID != wantOrder[i].ID || item.Username != wantOrder[i].Username {
			t.Fatalf("item[%d] = %+v, want %s (%s)", i, item, wantOrder[i].Username, wantOrder[i].ID)
		}
		if item.ID == disabled.ID {
			t.Fatalf("disabled user must not appear in search results")
		}
	}

	// Uppercase query is matched case-insensitively.
	upper := f.do(http.MethodGet, "/api/v1/users/search?q="+url.QueryEscape("ALI"), "", bobLogin.AccessToken)
	if upper.Code != http.StatusOK {
		t.Fatalf("uppercase search status = %d (body %s)", upper.Code, upper.Body.String())
	}
	upperPage := decodeData[testPageDTO](t, decodeEnvelope(t, upper))
	if upperPage.Total != 3 || len(upperPage.Items) != 3 {
		t.Fatalf("uppercase search = %+v, want 3 matches", upperPage)
	}

	// Pagination.
	firstPage := f.do(http.MethodGet, "/api/v1/users/search?q=ali&page=1&page_size=2", "", bobLogin.AccessToken)
	if firstPage.Code != http.StatusOK {
		t.Fatalf("page 1 status = %d (body %s)", firstPage.Code, firstPage.Body.String())
	}
	p1 := decodeData[testPageDTO](t, decodeEnvelope(t, firstPage))
	if p1.Total != 3 || p1.Page != 1 || p1.PageSize != 2 || len(p1.Items) != 2 {
		t.Fatalf("page 1 = %+v", p1)
	}
	if p1.Items[0].Username != "alice" || p1.Items[1].Username != "alice2" {
		t.Fatalf("page 1 items = %+v", p1.Items)
	}

	secondPage := f.do(http.MethodGet, "/api/v1/users/search?q=ali&page=2&page_size=2", "", bobLogin.AccessToken)
	if secondPage.Code != http.StatusOK {
		t.Fatalf("page 2 status = %d (body %s)", secondPage.Code, secondPage.Body.String())
	}
	p2 := decodeData[testPageDTO](t, decodeEnvelope(t, secondPage))
	if p2.Total != 3 || p2.Page != 2 || p2.PageSize != 2 || len(p2.Items) != 1 || p2.Items[0].Username != "carol" {
		t.Fatalf("page 2 = %+v", p2)
	}

	emptyPage := f.do(http.MethodGet, "/api/v1/users/search?q=ali&page=5&page_size=2", "", bobLogin.AccessToken)
	if emptyPage.Code != http.StatusOK {
		t.Fatalf("empty page status = %d (body %s)", emptyPage.Code, emptyPage.Body.String())
	}
	if !strings.Contains(emptyPage.Body.String(), `"items":[]`) {
		t.Fatalf("empty page must serialize items as []: %s", emptyPage.Body.String())
	}
	pe := decodeData[testPageDTO](t, decodeEnvelope(t, emptyPage))
	if pe.Total != 3 || len(pe.Items) != 0 {
		t.Fatalf("empty page = %+v", pe)
	}

	// Validation failures.
	invalidQueries := []string{
		"",
		"?q=",
		"?q=%20%20",
		"?q=" + strings.Repeat("a", service.MaxSearchKeywordLen+1),
		"?q=ali&page=0",
		"?q=ali&page=-1",
		"?q=ali&page=abc",
		"?q=ali&page=" + strconv.Itoa(service.MaxPageNumber+1),
		"?q=ali&page_size=0",
		"?q=ali&page_size=-1",
		"?q=ali&page_size=abc",
		"?q=ali&page_size=" + strconv.Itoa(service.MaxPageSize+1),
	}
	for _, query := range invalidQueries {
		w := f.do(http.MethodGet, "/api/v1/users/search"+query, "", bobLogin.AccessToken)
		expectError(t, w, http.StatusBadRequest, errcode.CodeInvalidParams)
	}

	// Authentication is required.
	expectError(t, f.do(http.MethodGet, "/api/v1/users/search?q=ali", "", ""), http.StatusUnauthorized, errcode.CodeUnauthenticated)
	expectError(t, f.do(http.MethodGet, "/api/v1/users/search?q=ali", "", "not.a.jwt"), http.StatusUnauthorized, errcode.CodeTokenInvalid)

	// Per-user rate limit.
	f.limiter.reset()
	f.limiter.setAllow(false)
	limited := f.do(http.MethodGet, "/api/v1/users/search?q=ali", "", bobLogin.AccessToken)
	expectError(t, limited, http.StatusTooManyRequests, errcode.CodeRateLimited)
	calls := f.limiter.snapshot()
	if len(calls) != 1 {
		t.Fatalf("limiter calls = %d, want 1", len(calls))
	}
	wantCall := routerLimiterCall{
		key:    "im:rate:" + strconv.FormatUint(bobClaims.UserID, 10) + ":search",
		limit:  60,
		window: time.Minute,
	}
	if calls[0] != wantCall {
		t.Fatalf("limiter call = %+v, want %+v", calls[0], wantCall)
	}
}

func mustJSON(t *testing.T, value any) string {
	t.Helper()
	raw, err := json.Marshal(value)
	if err != nil {
		t.Fatalf("marshal: %v", err)
	}
	return string(raw)
}
