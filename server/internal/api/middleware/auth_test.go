package middleware

import (
	"context"
	"encoding/json"
	"errors"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"

	"goim/internal/service"
	"goim/pkg/errcode"
)

func init() {
	gin.SetMode(gin.TestMode)
}

// fakeAuthenticator records calls and returns a configured principal or error.
type fakeAuthenticator struct {
	principal service.Principal
	err       error

	calls  int
	tokens []string
}

func (f *fakeAuthenticator) Authenticate(_ context.Context, accessToken string) (service.Principal, error) {
	f.calls++
	f.tokens = append(f.tokens, accessToken)
	if f.err != nil {
		return service.Principal{}, f.err
	}
	return f.principal, nil
}

// apiResult mirrors the response envelope for assertions.
type apiResult struct {
	Code      int             `json:"code"`
	Message   string          `json:"message"`
	Data      json.RawMessage `json:"data"`
	RequestID string          `json:"request_id"`
}

func decodeResult(t *testing.T, w *httptest.ResponseRecorder) apiResult {
	t.Helper()
	var res apiResult
	if err := json.Unmarshal(w.Body.Bytes(), &res); err != nil {
		t.Fatalf("decode response %q: %v", w.Body.String(), err)
	}
	return res
}

func assertResultError(t *testing.T, w *httptest.ResponseRecorder, status, code int) apiResult {
	t.Helper()
	if w.Code != status {
		t.Fatalf("status = %d, want %d (body %s)", w.Code, status, w.Body.String())
	}
	res := decodeResult(t, w)
	if res.Code != code {
		t.Fatalf("code = %d, want %d (body %s)", res.Code, code, w.Body.String())
	}
	if strings.TrimSpace(string(res.Data)) != "null" {
		t.Fatalf("data = %s, want null", string(res.Data))
	}
	return res
}

func TestBearerToken(t *testing.T) {
	cases := []struct {
		header string
		token  string
		ok     bool
	}{
		{header: "Bearer abc", token: "abc", ok: true},
		{header: "bearer abc", token: "abc", ok: true},
		{header: "BEARER abc", token: "abc", ok: true},
		{header: "Bearer   abc  ", token: "abc", ok: true},
		{header: "", ok: false},
		{header: "Bearer", ok: false},
		{header: "Bearer   ", ok: false},
		{header: "Basic abc", ok: false},
		{header: "Token abc", ok: false},
		{header: "Bearer a b", ok: false},
		{header: "abc", ok: false},
	}
	for _, tc := range cases {
		t.Run(tc.header, func(t *testing.T) {
			token, ok := BearerToken(tc.header)
			if ok != tc.ok || token != tc.token {
				t.Fatalf("BearerToken(%q) = (%q, %v), want (%q, %v)", tc.header, token, ok, tc.token, tc.ok)
			}
		})
	}
}

func TestAuthRejectsMissingOrMalformedHeader(t *testing.T) {
	headers := []string{"", "Bearer", "Basic abc", "Bearer a b", "Bearer   ", "Token abc"}
	for _, header := range headers {
		t.Run("header="+header, func(t *testing.T) {
			authenticator := &fakeAuthenticator{principal: service.Principal{UserID: 1, SessionID: 2}}
			handlerCalled := false
			r := gin.New()
			r.Use(RequestID())
			r.GET("/protected", Auth(authenticator), func(c *gin.Context) {
				handlerCalled = true
				c.Status(http.StatusOK)
			})

			req := httptest.NewRequest(http.MethodGet, "/protected", nil)
			if header != "" {
				req.Header.Set("Authorization", header)
			}
			w := httptest.NewRecorder()
			r.ServeHTTP(w, req)

			assertResultError(t, w, http.StatusUnauthorized, errcode.CodeUnauthenticated)
			if authenticator.calls != 0 {
				t.Fatalf("authenticator called %d times, want 0", authenticator.calls)
			}
			if handlerCalled {
				t.Fatalf("handler must not run for unauthenticated requests")
			}
		})
	}
}

func TestAuthRejectsWhenAuthenticatorMissing(t *testing.T) {
	handlerCalled := false
	r := gin.New()
	r.GET("/protected", Auth(nil), func(c *gin.Context) {
		handlerCalled = true
		c.Status(http.StatusOK)
	})
	req := httptest.NewRequest(http.MethodGet, "/protected", nil)
	req.Header.Set("Authorization", "Bearer token")
	w := httptest.NewRecorder()
	r.ServeHTTP(w, req)

	assertResultError(t, w, http.StatusUnauthorized, errcode.CodeUnauthenticated)
	if handlerCalled {
		t.Fatalf("handler must not run")
	}
}

func TestAuthSetsPrincipalOnSuccess(t *testing.T) {
	authenticator := &fakeAuthenticator{principal: service.Principal{UserID: 42, SessionID: 7}}
	var userID, sessionID uint64
	var userOK, sessionOK bool
	r := gin.New()
	r.Use(RequestID())
	r.GET("/protected", Auth(authenticator), func(c *gin.Context) {
		userID, userOK = CurrentUserID(c)
		sessionID, sessionOK = CurrentSessionID(c)
		c.Status(http.StatusNoContent)
	})

	req := httptest.NewRequest(http.MethodGet, "/protected", nil)
	req.Header.Set("Authorization", "Bearer access-token-123")
	w := httptest.NewRecorder()
	r.ServeHTTP(w, req)

	if w.Code != http.StatusNoContent {
		t.Fatalf("status = %d, want 204 (body %s)", w.Code, w.Body.String())
	}
	if authenticator.calls != 1 || len(authenticator.tokens) != 1 || authenticator.tokens[0] != "access-token-123" {
		t.Fatalf("authenticator calls = %d tokens = %v", authenticator.calls, authenticator.tokens)
	}
	if !userOK || userID != 42 || !sessionOK || sessionID != 7 {
		t.Fatalf("context ids = (%d,%v) (%d,%v), want 42/7", userID, userOK, sessionID, sessionOK)
	}
}

func TestAuthMapsAuthenticatorErrors(t *testing.T) {
	cases := []struct {
		name       string
		err        error
		status     int
		code       int
		leakString string
	}{
		{name: "expired", err: errcode.ErrTokenExpired, status: http.StatusUnauthorized, code: errcode.CodeTokenExpired},
		{name: "expired wrapped", err: errcode.ErrTokenExpired.Wrap(errors.New("token has invalid claims: expired")), status: http.StatusUnauthorized, code: errcode.CodeTokenExpired},
		{name: "invalid", err: errcode.ErrTokenInvalid, status: http.StatusUnauthorized, code: errcode.CodeTokenInvalid},
		{name: "invalid wrapped", err: errcode.ErrTokenInvalid.Wrap(errors.New("signature is invalid")), status: http.StatusUnauthorized, code: errcode.CodeTokenInvalid},
		{name: "revoked", err: errcode.ErrSessionRevoked, status: http.StatusUnauthorized, code: errcode.CodeSessionRevoked},
		{name: "unauthenticated", err: errcode.ErrUnauthenticated, status: http.StatusUnauthorized, code: errcode.CodeUnauthenticated},
		{name: "disabled", err: errcode.ErrUserDisabled, status: http.StatusForbidden, code: errcode.CodeUserDisabled},
		{name: "unknown", err: errors.New("db down: secret detail"), status: http.StatusInternalServerError, code: errcode.CodeInternal, leakString: "secret detail"},
	}
	for _, tc := range cases {
		t.Run(tc.name, func(t *testing.T) {
			authenticator := &fakeAuthenticator{err: tc.err}
			handlerCalled := false
			r := gin.New()
			r.Use(RequestID())
			r.GET("/protected", Auth(authenticator), func(c *gin.Context) {
				handlerCalled = true
				c.Status(http.StatusOK)
			})

			req := httptest.NewRequest(http.MethodGet, "/protected", nil)
			req.Header.Set("Authorization", "Bearer token")
			w := httptest.NewRecorder()
			r.ServeHTTP(w, req)

			res := assertResultError(t, w, tc.status, tc.code)
			if handlerCalled {
				t.Fatalf("handler must not run when authentication fails")
			}
			if tc.code == errcode.CodeInternal && res.Message != "internal server error" {
				t.Fatalf("internal error message = %q", res.Message)
			}
			if tc.leakString != "" && strings.Contains(w.Body.String(), tc.leakString) {
				t.Fatalf("response leaks underlying error: %s", w.Body.String())
			}
		})
	}
}

func TestContextIDHelpers(t *testing.T) {
	if _, ok := CurrentUserID(nil); ok {
		t.Fatalf("nil context must not yield a user id")
	}
	if _, ok := CurrentSessionID(nil); ok {
		t.Fatalf("nil context must not yield a session id")
	}

	r := gin.New()
	r.GET("/check", func(c *gin.Context) {
		if _, ok := CurrentUserID(c); ok {
			t.Errorf("missing key must not yield a user id")
		}
		c.Set(ContextUserIDKey, uint64(0))
		if _, ok := CurrentUserID(c); ok {
			t.Errorf("zero id must be rejected")
		}
		c.Set(ContextUserIDKey, "42")
		if _, ok := CurrentUserID(c); ok {
			t.Errorf("non-uint64 id must be rejected")
		}
		c.Set(ContextUserIDKey, 42)
		if _, ok := CurrentUserID(c); ok {
			t.Errorf("int id must be rejected")
		}
		c.Set(ContextSessionIDKey, uint64(9))
		if id, ok := CurrentSessionID(c); !ok || id != 9 {
			t.Errorf("session id = (%d, %v), want (9, true)", id, ok)
		}
		c.Status(http.StatusOK)
	})
	req := httptest.NewRequest(http.MethodGet, "/check", nil)
	w := httptest.NewRecorder()
	r.ServeHTTP(w, req)
	if w.Code != http.StatusOK {
		t.Fatalf("status = %d", w.Code)
	}
}
