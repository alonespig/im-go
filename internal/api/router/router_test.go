package router

import (
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"strings"
	"sync/atomic"
	"testing"

	"github.com/gin-gonic/gin"

	"goim/internal/api/response"
	"goim/pkg/errcode"
	"goim/pkg/utils"
)

func init() {
	gin.SetMode(gin.TestMode)
}

func newEngine(ready *atomic.Bool) *gin.Engine {
	return New(Options{
		NodeID:     "node-01",
		InstanceID: "node-01-abcdef12",
		Ready:      ready.Load,
		RegisterAPI: func(v1 *gin.RouterGroup) {
			v1.GET("/ping", func(c *gin.Context) {
				response.Success(c, gin.H{"pong": true})
			})
		},
	})
}

func decode(t *testing.T, w *httptest.ResponseRecorder) map[string]any {
	t.Helper()
	var payload map[string]any
	if err := json.Unmarshal(w.Body.Bytes(), &payload); err != nil {
		t.Fatalf("response is not JSON: %v; body=%s", err, w.Body.String())
	}
	return payload
}

func TestHealthzReportsProcessAlive(t *testing.T) {
	var ready atomic.Bool
	r := newEngine(&ready)
	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/healthz", nil))

	if w.Code != http.StatusOK {
		t.Fatalf("status = %d, want 200", w.Code)
	}
	payload := decode(t, w)
	data := payload["data"].(map[string]any)
	if data["status"] != "ok" || data["node_id"] != "node-01" || data["instance_id"] != "node-01-abcdef12" {
		t.Fatalf("unexpected health payload: %v", data)
	}
	if rid := w.Header().Get(utils.RequestIDHeader); rid == "" || payload["request_id"] != rid {
		t.Fatalf("request id header %q and body %v must match", rid, payload["request_id"])
	}
}

func TestReadyzReflectsReadiness(t *testing.T) {
	var ready atomic.Bool
	r := newEngine(&ready)

	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/readyz", nil))
	if w.Code != http.StatusServiceUnavailable {
		t.Fatalf("status before ready = %d, want 503", w.Code)
	}
	payload := decode(t, w)
	if payload["code"].(float64) != errcode.CodeUnavailable || payload["data"] != nil {
		t.Fatalf("unexpected not-ready payload: %v", payload)
	}

	ready.Store(true)
	w = httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/readyz", nil))
	if w.Code != http.StatusOK {
		t.Fatalf("status after ready = %d, want 200", w.Code)
	}
	data := decode(t, w)["data"].(map[string]any)
	if data["status"] != "ready" {
		t.Fatalf("unexpected ready payload: %v", data)
	}
}

func TestUnknownRouteReturnsJSONError(t *testing.T) {
	var ready atomic.Bool
	r := newEngine(&ready)
	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/does-not-exist", nil))

	if w.Code != http.StatusNotFound {
		t.Fatalf("status = %d, want 404", w.Code)
	}
	payload := decode(t, w)
	if payload["code"].(float64) != errcode.CodeRouteNotFound || payload["data"] != nil {
		t.Fatalf("unexpected 404 payload: %v", payload)
	}
}

func TestWrongMethodReturnsJSONError(t *testing.T) {
	var ready atomic.Bool
	r := newEngine(&ready)
	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodPost, "/healthz", strings.NewReader("{}")))

	if w.Code != http.StatusMethodNotAllowed {
		t.Fatalf("status = %d, want 405", w.Code)
	}
	payload := decode(t, w)
	if payload["code"].(float64) != errcode.CodeMethodNotAllowed {
		t.Fatalf("unexpected 405 payload: %v", payload)
	}
}

func TestRequestIDPreservedWhenValidAndReplacedWhenInvalid(t *testing.T) {
	var ready atomic.Bool
	r := newEngine(&ready)

	w := httptest.NewRecorder()
	req := httptest.NewRequest(http.MethodGet, "/api/v1/ping", nil)
	req.Header.Set(utils.RequestIDHeader, "client-req-0001")
	r.ServeHTTP(w, req)
	if got := w.Header().Get(utils.RequestIDHeader); got != "client-req-0001" {
		t.Fatalf("valid request id not preserved: %q", got)
	}

	w = httptest.NewRecorder()
	req = httptest.NewRequest(http.MethodGet, "/api/v1/ping", nil)
	req.Header.Set(utils.RequestIDHeader, "bad id")
	r.ServeHTTP(w, req)
	got := w.Header().Get(utils.RequestIDHeader)
	if got == "bad id" || !utils.ValidRequestID(got) {
		t.Fatalf("invalid request id should be replaced, got %q", got)
	}
	payload := decode(t, w)
	if payload["request_id"] != got {
		t.Fatalf("body request_id %v does not match header %q", payload["request_id"], got)
	}
}

func TestRecoveryHidesPanicDetails(t *testing.T) {
	var ready atomic.Bool
	r := New(Options{
		NodeID:     "node-01",
		InstanceID: "node-01-abcdef12",
		Ready:      ready.Load,
		RegisterAPI: func(v1 *gin.RouterGroup) {
			v1.GET("/panic", func(c *gin.Context) {
				panic("secret panic detail")
			})
		},
	})
	w := httptest.NewRecorder()
	r.ServeHTTP(w, httptest.NewRequest(http.MethodGet, "/api/v1/panic", nil))

	if w.Code != http.StatusInternalServerError {
		t.Fatalf("status = %d, want 500", w.Code)
	}
	payload := decode(t, w)
	if payload["code"].(float64) != errcode.CodeInternal {
		t.Fatalf("unexpected panic payload: %v", payload)
	}
	if strings.Contains(w.Body.String(), "secret panic detail") {
		t.Fatalf("panic value leaked to client: %s", w.Body.String())
	}
	if w.Header().Get(utils.RequestIDHeader) == "" {
		t.Fatal("recovered response must still carry request id")
	}
}
