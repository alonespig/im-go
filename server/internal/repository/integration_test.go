// Package repository_test contains integration tests that run against an
// isolated MySQL test database. They are skipped unless GOIM_TEST_MYSQL_DSN is
// set, and refuse to run against any database whose name does not end in
// "_test".
package repository_test

import (
	"context"
	"errors"
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	mysqldriver "github.com/go-sql-driver/mysql"
	gormmysql "gorm.io/driver/mysql"
	"gorm.io/gorm"
	gormlogger "gorm.io/gorm/logger"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/internal/testutil"
	"goim/pkg/errcode"
	"goim/pkg/jwt"
	"goim/pkg/utils"
)

const (
	testMySQLDSNEnv = "GOIM_TEST_MYSQL_DSN"
	testTimeout     = 15 * time.Second
)

// openTestDB opens the isolated test database named by GOIM_TEST_MYSQL_DSN.
func openTestDB(t *testing.T) *gorm.DB {
	t.Helper()
	dsn := strings.TrimSpace(os.Getenv(testMySQLDSNEnv))
	if dsn == "" {
		t.Skipf("%s is not set; skipping MySQL integration test", testMySQLDSNEnv)
	}
	cfg, err := mysqldriver.ParseDSN(dsn)
	if err != nil {
		t.Fatalf("parse %s: %v", testMySQLDSNEnv, err)
	}
	if !strings.HasSuffix(cfg.DBName, "_test") {
		t.Fatalf("refusing to run integration tests against database %q: name must end with _test", cfg.DBName)
	}
	cfg.ParseTime = true
	cfg.Loc = time.UTC
	cfg.MultiStatements = true
	cfg.Timeout = 5 * time.Second

	db, err := gorm.Open(gormmysql.Open(cfg.FormatDSN()), &gorm.Config{
		Logger:  gormlogger.Default.LogMode(gormlogger.Silent),
		NowFunc: func() time.Time { return time.Now().UTC() },
	})
	if err != nil {
		t.Fatalf("open test mysql: %v", err)
	}
	sqlDB, err := db.DB()
	if err != nil {
		t.Fatalf("get underlying sql.DB: %v", err)
	}
	sqlDB.SetMaxOpenConns(4)
	sqlDB.SetMaxIdleConns(2)
	sqlDB.SetConnMaxLifetime(time.Minute)
	t.Cleanup(func() { _ = sqlDB.Close() })
	return db
}

// applySchema executes sql/init.sql twice to verify it is idempotent.
func applySchema(t *testing.T, db *gorm.DB) {
	t.Helper()
	script, err := os.ReadFile(filepath.Join("..", "..", "sql", "init.sql"))
	if err != nil {
		t.Fatalf("read sql/init.sql: %v", err)
	}
	for pass := 1; pass <= 2; pass++ {
		if err := db.Exec(string(script)).Error; err != nil {
			t.Fatalf("apply sql/init.sql (pass %d): %v", pass, err)
		}
	}
}

// cleanupUsers removes test users (and their sessions) identified by username
// prefix. Test usernames are prefixed with characters that are not LIKE
// wildcards so the pattern matches only rows created by this test.
func cleanupUsers(t *testing.T, db *gorm.DB, prefix string) {
	t.Helper()
	t.Cleanup(func() {
		var ids []uint64
		if err := db.Table("users").Where("username LIKE ?", prefix+"%").Pluck("id", &ids).Error; err != nil {
			t.Errorf("cleanup: list test users: %v", err)
			return
		}
		if len(ids) == 0 {
			return
		}
		if err := db.Exec("DELETE FROM user_sessions WHERE user_id IN ?", ids).Error; err != nil {
			t.Errorf("cleanup: delete test sessions: %v", err)
		}
		if err := db.Exec("DELETE FROM users WHERE id IN ?", ids).Error; err != nil {
			t.Errorf("cleanup: delete test users: %v", err)
		}
	})
}

// testPrefix returns a lowercase alphanumeric prefix unique to one test run.
func testPrefix() string {
	return fmt.Sprintf("it%x", time.Now().UnixNano())
}

func testUser(prefix, suffix, nickname string, status int8, now time.Time) model.User {
	return model.User{
		Username:     prefix + suffix,
		PasswordHash: "$2a$10$integration-test-password-hash-placeholder",
		Nickname:     nickname,
		Status:       status,
		CreatedAt:    now,
		UpdatedAt:    now,
	}
}

func usernames(users []model.User) []string {
	out := make([]string, 0, len(users))
	for _, u := range users {
		out = append(out, u.Username)
	}
	return out
}

func TestMySQLSchemaIsIdempotent(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)

	var names []string
	err := db.Raw("SELECT LOWER(table_name) AS table_name FROM information_schema.tables WHERE table_schema = DATABASE()").Scan(&names).Error
	if err != nil {
		t.Fatalf("list tables: %v", err)
	}
	have := make(map[string]bool, len(names))
	for _, name := range names {
		have[name] = true
	}
	want := []string{
		"users",
		"user_sessions",
		"friend_requests",
		"friendships",
		"conversations",
		"direct_pairs",
		"conversation_members",
		"messages",
		"message_outbox",
		"attachments",
	}
	for _, table := range want {
		if !have[table] {
			t.Errorf("missing table %q after applying sql/init.sql twice", table)
		}
	}
}

func TestUserRepositoryCRUDAndSearch(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	prefix := testPrefix()
	cleanupUsers(t, db, prefix)

	ctx, cancel := context.WithTimeout(context.Background(), testTimeout)
	defer cancel()
	repo := repository.NewUserRepository(db)
	now := time.Now().UTC().Truncate(time.Millisecond)

	alice := testUser(prefix, "a", "Alice A", model.UserStatusActive, now)
	if err := repo.Create(ctx, &alice); err != nil {
		t.Fatalf("create alice: %v", err)
	}
	if alice.ID == 0 {
		t.Fatalf("create must assign an id")
	}

	// Duplicate usernames are rejected by the unique index.
	dup := testUser(prefix, "a", "Duplicate", model.UserStatusActive, now)
	if err := repo.Create(ctx, &dup); !errors.Is(err, repository.ErrDuplicate) {
		t.Fatalf("duplicate create error = %v, want ErrDuplicate", err)
	}

	got, err := repo.FindByID(ctx, alice.ID)
	if err != nil {
		t.Fatalf("find by id: %v", err)
	}
	if got.Username != alice.Username || got.Nickname != "Alice A" || got.Status != model.UserStatusActive {
		t.Fatalf("find by id = %+v", got)
	}
	if got.PasswordHash != alice.PasswordHash {
		t.Fatalf("password hash = %q, want %q", got.PasswordHash, alice.PasswordHash)
	}
	if got.AvatarKey != nil {
		t.Fatalf("avatar_key = %v, want nil", *got.AvatarKey)
	}
	if got.CreatedAt.Location() != time.UTC || got.UpdatedAt.Location() != time.UTC {
		t.Fatalf("times must be UTC, got %v and %v", got.CreatedAt, got.UpdatedAt)
	}
	if !got.CreatedAt.Equal(now) || !got.UpdatedAt.Equal(now) {
		t.Fatalf("timestamps = %v/%v, want %v", got.CreatedAt, got.UpdatedAt, now)
	}

	if _, err := repo.FindByID(ctx, uint64(1)<<62); !errors.Is(err, repository.ErrNotFound) {
		t.Fatalf("find missing id error = %v, want ErrNotFound", err)
	}
	byName, err := repo.FindByUsername(ctx, alice.Username)
	if err != nil {
		t.Fatalf("find by username: %v", err)
	}
	if byName.ID != alice.ID {
		t.Fatalf("find by username id = %d, want %d", byName.ID, alice.ID)
	}
	if _, err := repo.FindByUsername(ctx, prefix+"missing"); !errors.Is(err, repository.ErrNotFound) {
		t.Fatalf("find missing username error = %v, want ErrNotFound", err)
	}

	bob := testUser(prefix, "b", "Bob B", model.UserStatusActive, now)
	carol := testUser(prefix, "c", "Alice Disabled", model.UserStatusDisabled, now)
	dave := testUser(prefix, "d", "Alice D", model.UserStatusActive, now)
	for _, u := range []*model.User{&bob, &carol, &dave} {
		if err := repo.Create(ctx, u); err != nil {
			t.Fatalf("seed %s: %v", u.Username, err)
		}
	}

	all, total, err := repo.Search(ctx, prefix, 0, 10)
	if err != nil {
		t.Fatalf("search: %v", err)
	}
	if total != 3 {
		t.Fatalf("search total = %d, want 3 (disabled users excluded)", total)
	}
	wantOrder := []string{alice.Username, bob.Username, dave.Username}
	if gotOrder := usernames(all); len(gotOrder) != len(wantOrder) ||
		gotOrder[0] != wantOrder[0] || gotOrder[1] != wantOrder[1] || gotOrder[2] != wantOrder[2] {
		t.Fatalf("search order = %v, want %v", gotOrder, wantOrder)
	}

	second, total, err := repo.Search(ctx, prefix, 1, 1)
	if err != nil {
		t.Fatalf("search page 2: %v", err)
	}
	if total != 3 || len(second) != 1 || second[0].Username != bob.Username {
		t.Fatalf("search page 2 = %v total=%d, want [%s] total=3", usernames(second), total, bob.Username)
	}
	beyond, total, err := repo.Search(ctx, prefix, 10, 10)
	if err != nil {
		t.Fatalf("search beyond last page: %v", err)
	}
	if total != 3 || len(beyond) != 0 {
		t.Fatalf("search beyond last page = %v total=%d, want empty total=3", usernames(beyond), total)
	}

	// The column collation is case-insensitive, matching the service's
	// lowercase username normalization.
	upper, total, err := repo.Search(ctx, strings.ToUpper(prefix), 0, 10)
	if err != nil {
		t.Fatalf("case-insensitive search: %v", err)
	}
	if total != 3 || len(upper) != 3 {
		t.Fatalf("case-insensitive search total=%d len=%d, want 3", total, len(upper))
	}

	// LIKE wildcards in the keyword must match literally.
	pct := testUser(prefix, "pct", prefix+" 100% real", model.UserStatusActive, now)
	px := testUser(prefix, "px", prefix+" 100X real", model.UserStatusActive, now)
	us := testUser(prefix, "us", prefix+" under_score", model.UserStatusActive, now)
	ux := testUser(prefix, "ux", prefix+" underXscore", model.UserStatusActive, now)
	for _, u := range []*model.User{&pct, &px, &us, &ux} {
		if err := repo.Create(ctx, u); err != nil {
			t.Fatalf("seed like user %s: %v", u.Username, err)
		}
	}

	both, total, err := repo.Search(ctx, prefix+" 100", 0, 10)
	if err != nil {
		t.Fatalf("search without wildcard: %v", err)
	}
	if total != 2 || len(both) != 2 {
		t.Fatalf("search %q total=%d, want 2", prefix+" 100", total)
	}
	onlyPct, total, err := repo.Search(ctx, prefix+" 100%", 0, 10)
	if err != nil {
		t.Fatalf("search with literal percent: %v", err)
	}
	if total != 1 || len(onlyPct) != 1 || onlyPct[0].Username != pct.Username {
		t.Fatalf("search literal %% = %v total=%d, want [%s]", usernames(onlyPct), total, pct.Username)
	}
	onlyUs, total, err := repo.Search(ctx, prefix+" under_", 0, 10)
	if err != nil {
		t.Fatalf("search with literal underscore: %v", err)
	}
	if total != 1 || len(onlyUs) != 1 || onlyUs[0].Username != us.Username {
		t.Fatalf("search literal _ = %v total=%d, want [%s]", usernames(onlyUs), total, us.Username)
	}
}

func TestSessionRepositoryLifecycle(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	prefix := testPrefix()
	cleanupUsers(t, db, prefix)

	ctx, cancel := context.WithTimeout(context.Background(), testTimeout)
	defer cancel()
	users := repository.NewUserRepository(db)
	sessions := repository.NewSessionRepository(db)
	now := time.Now().UTC().Truncate(time.Millisecond)

	owner := testUser(prefix, "s", "Session Owner", model.UserStatusActive, now)
	if err := users.Create(ctx, &owner); err != nil {
		t.Fatalf("create owner: %v", err)
	}

	hash1 := strings.Repeat("1", 64)
	hash2 := strings.Repeat("2", 64)
	hash3 := strings.Repeat("3", 64)
	expires := now.Add(7 * 24 * time.Hour)

	session := model.UserSession{
		UserID:      owner.ID,
		DeviceID:    "desktop-1",
		RefreshHash: hash1,
		ExpiresAt:   expires,
		CreatedAt:   now,
	}
	if err := sessions.Create(ctx, &session); err != nil {
		t.Fatalf("create session: %v", err)
	}
	if session.ID == 0 {
		t.Fatalf("create must assign an id")
	}

	got, err := sessions.FindByID(ctx, session.ID)
	if err != nil {
		t.Fatalf("find by id: %v", err)
	}
	if got.UserID != owner.ID || got.DeviceID != "desktop-1" || got.RefreshHash != hash1 {
		t.Fatalf("find by id = %+v", got)
	}
	if !got.ExpiresAt.Equal(expires) || !got.CreatedAt.Equal(now) {
		t.Fatalf("timestamps = expires %v created %v, want %v / %v", got.ExpiresAt, got.CreatedAt, expires, now)
	}
	if got.RevokedAt != nil || got.IsRevoked() {
		t.Fatalf("new session must not be revoked: %+v", got.RevokedAt)
	}

	byHash, err := sessions.FindByRefreshHash(ctx, hash1)
	if err != nil {
		t.Fatalf("find by refresh hash: %v", err)
	}
	if byHash.ID != session.ID {
		t.Fatalf("find by refresh hash id = %d, want %d", byHash.ID, session.ID)
	}
	if _, err := sessions.FindByRefreshHash(ctx, strings.Repeat("f", 64)); !errors.Is(err, repository.ErrNotFound) {
		t.Fatalf("find missing refresh hash error = %v, want ErrNotFound", err)
	}

	dup := model.UserSession{
		UserID:      owner.ID,
		DeviceID:    "desktop-2",
		RefreshHash: hash1,
		ExpiresAt:   expires,
		CreatedAt:   now,
	}
	if err := sessions.Create(ctx, &dup); !errors.Is(err, repository.ErrDuplicate) {
		t.Fatalf("duplicate refresh hash error = %v, want ErrDuplicate", err)
	}

	rotated, err := sessions.RotateRefreshHash(ctx, session.ID, hash2, hash3, expires.Add(time.Hour))
	if err != nil {
		t.Fatalf("rotate with wrong old hash: %v", err)
	}
	if rotated {
		t.Fatalf("rotate with wrong old hash must report false")
	}
	got, err = sessions.FindByID(ctx, session.ID)
	if err != nil {
		t.Fatalf("reload after failed rotate: %v", err)
	}
	if got.RefreshHash != hash1 || !got.ExpiresAt.Equal(expires) {
		t.Fatalf("failed rotate modified session: hash=%q expires=%v", got.RefreshHash, got.ExpiresAt)
	}

	newExpires := expires.Add(time.Hour)
	rotated, err = sessions.RotateRefreshHash(ctx, session.ID, hash1, hash2, newExpires)
	if err != nil {
		t.Fatalf("rotate: %v", err)
	}
	if !rotated {
		t.Fatalf("rotate with matching hash must report true")
	}
	got, err = sessions.FindByID(ctx, session.ID)
	if err != nil {
		t.Fatalf("reload after rotate: %v", err)
	}
	if got.RefreshHash != hash2 || !got.ExpiresAt.Equal(newExpires) {
		t.Fatalf("after rotate hash=%q expires=%v, want %q / %v", got.RefreshHash, got.ExpiresAt, hash2, newExpires)
	}

	rotated, err = sessions.RotateRefreshHash(ctx, session.ID, hash1, hash3, newExpires.Add(time.Hour))
	if err != nil {
		t.Fatalf("rotate with stale hash: %v", err)
	}
	if rotated {
		t.Fatalf("reusing an already rotated hash must report false")
	}

	revokedAt := now.Add(2 * time.Hour)
	if err := sessions.Revoke(ctx, session.ID, revokedAt); err != nil {
		t.Fatalf("revoke: %v", err)
	}
	got, err = sessions.FindByID(ctx, session.ID)
	if err != nil {
		t.Fatalf("reload after revoke: %v", err)
	}
	if got.RevokedAt == nil || !got.RevokedAt.Equal(revokedAt) || !got.IsRevoked() {
		t.Fatalf("revoked_at = %v, want %v", got.RevokedAt, revokedAt)
	}

	// Revoking again is a no-op and keeps the original timestamp.
	if err := sessions.Revoke(ctx, session.ID, revokedAt.Add(time.Hour)); err != nil {
		t.Fatalf("second revoke: %v", err)
	}
	got, err = sessions.FindByID(ctx, session.ID)
	if err != nil {
		t.Fatalf("reload after second revoke: %v", err)
	}
	if got.RevokedAt == nil || !got.RevokedAt.Equal(revokedAt) {
		t.Fatalf("second revoke changed revoked_at to %v, want %v", got.RevokedAt, revokedAt)
	}

	rotated, err = sessions.RotateRefreshHash(ctx, session.ID, hash2, hash3, newExpires.Add(time.Hour))
	if err != nil {
		t.Fatalf("rotate on revoked session: %v", err)
	}
	if rotated {
		t.Fatalf("revoked session must not rotate")
	}
}

func TestAuthServiceWithMySQLRepositories(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	prefix := testPrefix()
	cleanupUsers(t, db, prefix)

	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()

	userRepo := repository.NewUserRepository(db)
	sessionRepo := repository.NewSessionRepository(db)
	tokens := jwt.NewManager("integration-test-secret-not-for-production", time.Hour)
	authSvc := service.NewAuthService(userRepo, sessionRepo, tokens)
	authSvc.SetObjectStore(&testObjectStore{objects: make(map[string][]byte)})
	userSvc := service.NewUserService(userRepo)

	username := prefix + "user"
	password := "correct-horse-1"
	registered, err := authSvc.Register(ctx, strings.ToUpper(username), password, "Integration User", testutil.Avatar())
	if err != nil {
		t.Fatalf("register: %v", err)
	}
	if registered.ID == 0 || registered.Username != username || registered.Nickname != "Integration User" {
		t.Fatalf("registered user = %+v", registered)
	}
	if registered.PasswordHash == password || !strings.HasPrefix(registered.PasswordHash, "$2") {
		t.Fatalf("password must be stored as a bcrypt hash, got %q", registered.PasswordHash)
	}
	if !utils.VerifyPassword(registered.PasswordHash, password) {
		t.Fatalf("stored hash does not verify against the password")
	}
	stored, err := userRepo.FindByID(ctx, registered.ID)
	if err != nil {
		t.Fatalf("load registered user: %v", err)
	}
	if stored.Username != username || stored.PasswordHash != registered.PasswordHash {
		t.Fatalf("stored user = %+v", stored)
	}

	// Usernames are normalized, so the uppercase form is a duplicate.
	if _, err := authSvc.Register(ctx, strings.ToUpper(username), password, "Again", testutil.Avatar()); !errors.Is(err, errcode.ErrUsernameExists) {
		t.Fatalf("duplicate register error = %v, want ErrUsernameExists", err)
	}

	if _, err := authSvc.Login(ctx, username, "wrong-password-1", "desktop-1"); !errors.Is(err, errcode.ErrInvalidCredentials) {
		t.Fatalf("wrong password error = %v, want ErrInvalidCredentials", err)
	}

	login, err := authSvc.Login(ctx, strings.ToUpper(username), password, "desktop-1")
	if err != nil {
		t.Fatalf("login: %v", err)
	}
	if login.User == nil || login.User.ID != registered.ID {
		t.Fatalf("login user = %+v", login.User)
	}
	if login.AccessToken == "" || login.RefreshToken == "" {
		t.Fatalf("login must return both tokens")
	}

	claims, err := tokens.Parse(login.AccessToken)
	if err != nil {
		t.Fatalf("parse access token: %v", err)
	}
	if claims.UserID != registered.ID || claims.SessionID == 0 {
		t.Fatalf("claims = %+v, want user %d with session", claims, registered.ID)
	}

	session, err := sessionRepo.FindByID(ctx, claims.SessionID)
	if err != nil {
		t.Fatalf("load session: %v", err)
	}
	if session.UserID != registered.ID || session.DeviceID != "desktop-1" {
		t.Fatalf("session = %+v", session)
	}
	if session.RefreshHash != utils.HashRefreshToken(login.RefreshToken) || session.RefreshHash == login.RefreshToken {
		t.Fatalf("session must store only the refresh token hash")
	}
	if session.RevokedAt != nil {
		t.Fatalf("fresh session must not be revoked")
	}
	if ttl := time.Until(session.ExpiresAt); ttl < service.RefreshTokenTTL-time.Minute || ttl > service.RefreshTokenTTL+time.Minute {
		t.Fatalf("session expiry is %v from now, want about %v", ttl, service.RefreshTokenTTL)
	}

	principal, err := authSvc.Authenticate(ctx, login.AccessToken)
	if err != nil {
		t.Fatalf("authenticate: %v", err)
	}
	if principal.UserID != registered.ID || principal.SessionID != claims.SessionID {
		t.Fatalf("principal = %+v", principal)
	}

	me, err := userSvc.Me(ctx, registered.ID)
	if err != nil {
		t.Fatalf("me: %v", err)
	}
	if me.ID != registered.ID || me.Username != username {
		t.Fatalf("me = %+v", me)
	}
	found, total, err := userSvc.Search(ctx, username, 1, 20)
	if err != nil {
		t.Fatalf("search: %v", err)
	}
	if total != 1 || len(found) != 1 || found[0].ID != registered.ID {
		t.Fatalf("search %q = %d results total=%d", username, len(found), total)
	}

	rotated, err := authSvc.Refresh(ctx, login.RefreshToken)
	if err != nil {
		t.Fatalf("refresh: %v", err)
	}
	if rotated.RefreshToken == "" || rotated.RefreshToken == login.RefreshToken {
		t.Fatalf("refresh must issue a new refresh token")
	}
	if _, err := authSvc.Refresh(ctx, login.RefreshToken); !errors.Is(err, errcode.ErrTokenInvalid) {
		t.Fatalf("reusing old refresh token error = %v, want ErrTokenInvalid", err)
	}

	rotatedClaims, err := tokens.Parse(rotated.AccessToken)
	if err != nil {
		t.Fatalf("parse rotated access token: %v", err)
	}
	if rotatedClaims.UserID != claims.UserID || rotatedClaims.SessionID != claims.SessionID {
		t.Fatalf("rotated claims = %+v, want same user/session as %+v", rotatedClaims, claims)
	}
	session, err = sessionRepo.FindByID(ctx, claims.SessionID)
	if err != nil {
		t.Fatalf("reload session after refresh: %v", err)
	}
	if session.RefreshHash != utils.HashRefreshToken(rotated.RefreshToken) {
		t.Fatalf("session refresh hash was not rotated")
	}

	if err := authSvc.Logout(ctx, claims.SessionID); err != nil {
		t.Fatalf("logout: %v", err)
	}
	session, err = sessionRepo.FindByID(ctx, claims.SessionID)
	if err != nil {
		t.Fatalf("reload session after logout: %v", err)
	}
	if session.RevokedAt == nil {
		t.Fatalf("logout must persist revoked_at")
	}
	if _, err := authSvc.Authenticate(ctx, rotated.AccessToken); !errors.Is(err, errcode.ErrSessionRevoked) {
		t.Fatalf("authenticate after logout error = %v, want ErrSessionRevoked", err)
	}
	if _, err := authSvc.Refresh(ctx, rotated.RefreshToken); !errors.Is(err, errcode.ErrSessionRevoked) {
		t.Fatalf("refresh after logout error = %v, want ErrSessionRevoked", err)
	}
}
