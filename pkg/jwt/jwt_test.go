package jwt

import (
	"errors"
	"testing"
	"time"

	jwttoken "github.com/golang-jwt/jwt/v5"

	"goim/pkg/errcode"
)

const testSecret = "unit-test-secret-0123456789abcdef"

func fixedClock(t time.Time) func() time.Time {
	return func() time.Time { return t }
}

func assertErrCode(t *testing.T, err error, want *errcode.AppError) {
	t.Helper()
	if err == nil {
		t.Fatalf("expected error %v, got nil", want)
	}
	var appErr *errcode.AppError
	if !errors.As(err, &appErr) {
		t.Fatalf("expected *errcode.AppError, got %T: %v", err, err)
	}
	if appErr.Code != want.Code {
		t.Fatalf("expected code %d, got %d (%v)", want.Code, appErr.Code, err)
	}
}

func TestIssueAndParse(t *testing.T) {
	now := time.Date(2026, 1, 2, 3, 4, 5, 0, time.UTC)
	m := NewManager(testSecret, time.Hour)
	m.now = fixedClock(now)

	token, exp, err := m.Issue(42, 7)
	if err != nil {
		t.Fatalf("Issue: %v", err)
	}
	if token == "" {
		t.Fatal("expected non-empty token")
	}
	if !exp.Equal(now.Add(time.Hour)) {
		t.Fatalf("expiry = %v, want %v", exp, now.Add(time.Hour))
	}

	claims, err := m.Parse(token)
	if err != nil {
		t.Fatalf("Parse: %v", err)
	}
	if claims.UserID != 42 || claims.SessionID != 7 {
		t.Fatalf("claims = %+v, want uid=42 sid=7", claims)
	}
	if !claims.ExpiresAt.Equal(now.Add(time.Hour)) {
		t.Fatalf("claims.ExpiresAt = %v", claims.ExpiresAt)
	}
	if !claims.IssuedAt.Equal(now) {
		t.Fatalf("claims.IssuedAt = %v", claims.IssuedAt)
	}
}

func TestParseExpired(t *testing.T) {
	issuedAt := time.Date(2026, 1, 2, 3, 4, 5, 0, time.UTC)
	m := NewManager(testSecret, time.Minute)
	m.now = fixedClock(issuedAt)
	token, _, err := m.Issue(1, 2)
	if err != nil {
		t.Fatalf("Issue: %v", err)
	}

	m.now = fixedClock(issuedAt.Add(time.Minute))
	if _, err := m.Parse(token); err == nil {
		t.Fatal("expected expired token to be rejected")
	} else {
		assertErrCode(t, err, errcode.ErrTokenExpired)
		if errors.Is(err, errcode.ErrTokenInvalid) {
			t.Fatal("expired token must not be classified as invalid")
		}
	}
}

func TestParseRejectsInvalidTokens(t *testing.T) {
	now := time.Date(2026, 1, 2, 3, 4, 5, 0, time.UTC)
	m := NewManager(testSecret, time.Hour)
	m.now = fixedClock(now)

	valid, _, err := m.Issue(1, 2)
	if err != nil {
		t.Fatalf("Issue: %v", err)
	}

	signWith := func(method jwttoken.SigningMethod, secret any, claims jwttoken.MapClaims) string {
		t.Helper()
		s, err := jwttoken.NewWithClaims(method, claims).SignedString(secret)
		if err != nil {
			t.Fatalf("sign test token: %v", err)
		}
		return s
	}

	baseClaims := func() jwttoken.MapClaims {
		return jwttoken.MapClaims{
			"uid": "1",
			"sid": "2",
			"iat": now.Unix(),
			"exp": now.Add(time.Hour).Unix(),
		}
	}

	missingExp := baseClaims()
	delete(missingExp, "exp")
	missingUID := baseClaims()
	delete(missingUID, "uid")
	missingSID := baseClaims()
	delete(missingSID, "sid")
	numericUID := baseClaims()
	numericUID["uid"] = 1
	zeroSID := baseClaims()
	zeroSID["sid"] = "0"
	negativeUID := baseClaims()
	negativeUID["uid"] = "-5"
	nonDecimalSID := baseClaims()
	nonDecimalSID["sid"] = "0x10"

	otherSecret := "another-secret-0123456789abcdef"
	cases := []struct {
		name  string
		token string
	}{
		{"empty", ""},
		{"malformed", "not-a-jwt"},
		{"tampered-signature", valid[:len(valid)-2] + "xx"},
		{"wrong-secret", signWith(jwttoken.SigningMethodHS256, []byte(otherSecret), baseClaims())},
		{"wrong-alg-HS384", signWith(jwttoken.SigningMethodHS384, []byte(testSecret), baseClaims())},
		{"alg-none", signWith(jwttoken.SigningMethodNone, jwttoken.UnsafeAllowNoneSignatureType, baseClaims())},
		{"missing-exp", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), missingExp)},
		{"missing-uid", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), missingUID)},
		{"missing-sid", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), missingSID)},
		{"numeric-uid", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), numericUID)},
		{"zero-sid", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), zeroSID)},
		{"negative-uid", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), negativeUID)},
		{"non-decimal-sid", signWith(jwttoken.SigningMethodHS256, []byte(testSecret), nonDecimalSID)},
		{"other-manager-secret", func() string {
			other := NewManager(otherSecret, time.Hour)
			other.now = fixedClock(now)
			tok, _, err := other.Issue(1, 2)
			if err != nil {
				t.Fatalf("Issue with other manager: %v", err)
			}
			return tok
		}()},
	}

	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			claims, err := m.Parse(tc.token)
			if err == nil {
				t.Fatalf("expected error, got claims %+v", claims)
			}
			assertErrCode(t, err, errcode.ErrTokenInvalid)
		})
	}
}

func TestIssueValidation(t *testing.T) {
	m := NewManager(testSecret, time.Hour)
	if _, _, err := m.Issue(0, 1); err == nil {
		t.Fatal("expected error for zero user id")
	}
	if _, _, err := m.Issue(1, 0); err == nil {
		t.Fatal("expected error for zero session id")
	}
	empty := NewManager("", time.Hour)
	if _, _, err := empty.Issue(1, 1); err == nil {
		t.Fatal("expected error for empty secret")
	}
}

func TestParseWithoutSecret(t *testing.T) {
	m := NewManager("", time.Hour)
	_, err := m.Parse("anything")
	assertErrCode(t, err, errcode.ErrTokenInvalid)
}
