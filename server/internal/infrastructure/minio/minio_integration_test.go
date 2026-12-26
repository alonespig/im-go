package minio

import (
	"bytes"
	"context"
	"io"
	"os"
	"testing"
	"time"

	"github.com/google/uuid"

	"goim/pkg/config"
)

func TestRealMinIOObjectLifecycle(t *testing.T) {
	endpoint := os.Getenv("GOIM_TEST_MINIO_ENDPOINT")
	if endpoint == "" {
		t.Skip("GOIM_TEST_MINIO_ENDPOINT is not set")
	}
	cfg := config.MinioConfig{
		Endpoint: endpoint, AccessKey: os.Getenv("GOIM_TEST_MINIO_ACCESS_KEY"),
		SecretKey: os.Getenv("GOIM_TEST_MINIO_SECRET_KEY"), Bucket: os.Getenv("GOIM_TEST_MINIO_BUCKET"),
	}
	client, err := New(cfg)
	if err != nil {
		t.Fatalf("new real minio client: %v", err)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
	defer cancel()
	if err := client.Ping(ctx); err != nil {
		t.Fatalf("ping real minio: %v", err)
	}
	key := "integration/" + uuid.NewString()
	content := []byte("GoIM 真实 MinIO 隔离集成测试")
	if err := client.Put(ctx, key, bytes.NewReader(content), int64(len(content)), "text/plain"); err != nil {
		t.Fatalf("put real object: %v", err)
	}
	t.Cleanup(func() {
		cleanupCtx, cleanupCancel := context.WithTimeout(context.Background(), 5*time.Second)
		defer cleanupCancel()
		_ = client.Remove(cleanupCtx, key)
	})
	reader, size, contentType, err := client.Open(ctx, key)
	if err != nil {
		t.Fatalf("open real object: %v", err)
	}
	got, readErr := io.ReadAll(reader)
	_ = reader.Close()
	if readErr != nil || !bytes.Equal(got, content) || size != int64(len(content)) {
		t.Fatalf("downloaded object mismatch: size=%d content=%q err=%v", size, got, readErr)
	}
	if contentType != "text/plain" {
		t.Fatalf("content type = %q, want text/plain", contentType)
	}
	if err := client.Remove(ctx, key); err != nil {
		t.Fatalf("remove real object: %v", err)
	}
	reader, _, _, err = client.Open(ctx, key)
	if err == nil {
		_, err = io.ReadAll(reader)
		_ = reader.Close()
	}
	if err == nil {
		t.Fatal("已删除对象再次读取必须失败")
	}
}
