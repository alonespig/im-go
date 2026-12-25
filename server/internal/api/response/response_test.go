package response

import (
	"encoding/json"
	"errors"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"github.com/gin-gonic/gin"

	"goim/pkg/errcode"
	"goim/pkg/utils"
)

func init() {
	gin.SetMode(gin.TestMode)
}

func perform(t *testing.T, handler gin.HandlerFunc) (*httptest.ResponseRecorder, map[string]any) {
	t.Helper()
	r := gin.New()
	r.Use(func(c *gin.Context) {
		c.Set(utils.RequestIDContextKey, "test-request-id")
		c.Next()
	})
	r.GET("/test", handler)
	w := httptest.NewRecorder()
	req := httptest.NewRequest(http.MethodGet, "/test", nil)
	r.ServeHTTP(w, req)
	var payload map[string]any
	if err := json.Unmarshal(w.Body.Bytes(), &payload); err != nil {
		t.Fatalf("response is not JSON: %v; body=%s", err, w.Body.String())
	}
	return w, payload
}

func TestSuccessEnvelope(t *testing.T) {
	w, payload := perform(t, func(c *gin.Context) {
		Success(c, gin.H{"id": "10086"})
	})
	if w.Code != http.StatusOK {
		t.Fatalf("status = %d, want 200", w.Code)
	}
	if payload["code"].(float64) != 0 || payload["message"] != "ok" {
		t.Fatalf("unexpected envelope: %v", payload)
	}
	if payload["request_id"] != "test-request-id" {
		t.Fatalf("request_id = %v", payload["request_id"])
	}
	data := payload["data"].(map[string]any)
	if data["id"] != "10086" {
		t.Fatalf("id should stay a decimal string, got %#v", data["id"])
	}
}

func TestFailKnownBusinessErrorHidesCause(t *testing.T) {
	cause := errors.New("duplicate key on table users")
	w, payload := perform(t, func(c *gin.Context) {
		Fail(c, errcode.ErrUsernameExists.Wrap(cause))
	})
	if w.Code != http.StatusConflict {
		t.Fatalf("status = %d, want 409", w.Code)
	}
	if payload["code"].(float64) != errcode.CodeUsernameExists || payload["message"] != errcode.ErrUsernameExists.Message {
		t.Fatalf("unexpected payload: %v", payload)
	}
	if payload["data"] != nil {
		t.Fatalf("data should be null on error, got %#v", payload["data"])
	}
	body := w.Body.String()
	if strings.Contains(body, "duplicate key") || strings.Contains(body, "users") {
		t.Fatalf("response leaked internal cause: %s", body)
	}
	if payload["request_id"] != "test-request-id" {
		t.Fatalf("missing request_id: %v", payload)
	}
}

func TestFailUnknownErrorReturnsGenericInternal(t *testing.T) {
	cause := errors.New("connection refused to 10.0.0.5:3306")
	w, payload := perform(t, func(c *gin.Context) {
		Fail(c, cause)
	})
	if w.Code != http.StatusInternalServerError {
		t.Fatalf("status = %d, want 500", w.Code)
	}
	if payload["code"].(float64) != errcode.CodeInternal || payload["message"] != errcode.ErrInternal.Message {
		t.Fatalf("unexpected payload: %v", payload)
	}
	if strings.Contains(w.Body.String(), "10.0.0.5") {
		t.Fatalf("response leaked underlying cause: %s", w.Body.String())
	}
}

func TestFailUnregisteredAppErrorCodeIsTreatedAsUnknown(t *testing.T) {
	w, payload := perform(t, func(c *gin.Context) {
		Fail(c, errcode.New(99999, "raw internal message"))
	})
	if w.Code != http.StatusInternalServerError || payload["code"].(float64) != errcode.CodeInternal {
		t.Fatalf("unexpected response: status=%d payload=%v", w.Code, payload)
	}
	if payload["message"] != errcode.ErrInternal.Message {
		t.Fatalf("unregistered code must not expose its message: %v", payload)
	}
}

func TestEveryPredefinedCodeHasHTTPStatus(t *testing.T) {
	codes := []int{
		errcode.CodeInvalidParams, errcode.CodeInternal, errcode.CodeRateLimited, errcode.CodeUnavailable,
		errcode.CodeRouteNotFound, errcode.CodeMethodNotAllowed, errcode.CodeRequestTooLarge,
		errcode.CodeUnauthenticated, errcode.CodeTokenExpired, errcode.CodeForbidden, errcode.CodeTokenInvalid,
		errcode.CodeSessionRevoked, errcode.CodeUserNotFound, errcode.CodeInvalidCredentials,
		errcode.CodeUsernameExists, errcode.CodeUserDisabled, errcode.CodeNotFriends,
		errcode.CodeFriendRequestExists, errcode.CodeFriendRequestNotFound, errcode.CodeFriendRequestForbidden,
		errcode.CodeAlreadyFriends, errcode.CodeCannotFriendSelf, errcode.CodeFriendRequestHandled, errcode.CodeConversationNotFound,
		errcode.CodeNotConversationMember, errcode.CodeInvalidConversationType, errcode.CodeDirectRequiresFriendship,
		errcode.CodeMessageIDConflict, errcode.CodeMessagePayload, errcode.CodeMessageNotFound, errcode.CodeMessageTooLarge,
		errcode.CodeGroupFull, errcode.CodeGroupForbidden, errcode.CodeGroupOwnerCannotLeave, errcode.CodeGroupLimit,
		errcode.CodeGroupInvalidMember, errcode.CodeGroupNotMember, errcode.CodeFileUploadFailed,
		errcode.CodeFileInvalid, errcode.CodeFileTooLarge, errcode.CodeFileNotFound, errcode.CodeFileForbidden,
		errcode.CodeFileNotReady,
	}
	for _, code := range codes {
		status, ok := HTTPStatusForCode(code)
		if !ok || status < 400 || status > 599 {
			t.Errorf("code %d has no valid HTTP status (status=%d, ok=%v)", code, status, ok)
		}
	}
}

func TestCursorPageSerializesNextSeqAsString(t *testing.T) {
	body, err := json.Marshal(CursorPage[map[string]string]{
		Items:   []map[string]string{},
		HasMore: true,
		NextSeq: "18446744073709551615",
	})
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(body), `"next_seq":"18446744073709551615"`) {
		t.Fatalf("next_seq must be a JSON string: %s", body)
	}
}

func TestPageResultShape(t *testing.T) {
	w, payload := perform(t, func(c *gin.Context) {
		Success(c, PageResult[string]{Items: []string{"a"}, Page: 1, PageSize: 20, Total: 1})
	})
	if w.Code != http.StatusOK {
		t.Fatalf("status = %d", w.Code)
	}
	data := payload["data"].(map[string]any)
	for _, key := range []string{"items", "page", "page_size", "total"} {
		if _, ok := data[key]; !ok {
			t.Errorf("PageResult missing key %q: %v", key, data)
		}
	}
}
