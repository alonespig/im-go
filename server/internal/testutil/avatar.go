// Package testutil 提供隔离的注册测试图片和对象存储。
package testutil

import (
	"bytes"
	"image"
	"image/png"
	"io"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"

	"goim/pkg/config"
)

// Avatar 生成可解码的测试图片。
func Avatar() []byte {
	var b bytes.Buffer
	if err := png.Encode(&b, image.NewRGBA(image.Rect(0, 0, 2, 2))); err != nil {
		panic(err)
	}
	return b.Bytes()
}

// AvatarStore 在本机模拟集成测试所需的 S3 存储接口，避免写入实际 Bucket。
func AvatarStore(t *testing.T) config.MinioConfig {
	t.Helper()
	s := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		switch {
		case r.Method == http.MethodGet && r.URL.Query().Has("location"):
			_, _ = io.WriteString(w, "<LocationConstraint>us-east-1</LocationConstraint>")
		case r.Method == http.MethodHead:
			w.WriteHeader(http.StatusOK)
		case r.Method == http.MethodPut && strings.HasPrefix(r.URL.Path, "/im-files/avatars/"):
			_, _ = io.Copy(io.Discard, r.Body)
			w.Header().Set("ETag", "avatar")
			w.WriteHeader(http.StatusOK)
		default:
			http.NotFound(w, r)
		}
	}))
	t.Cleanup(s.Close)
	return config.MinioConfig{Endpoint: strings.TrimPrefix(s.URL, "http://"), AccessKey: "test-only", SecretKey: "test-only", Bucket: "im-files"}
}
