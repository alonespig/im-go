// Package minio 封装用户自建 MinIO；只使用既有 Bucket，不自动改权限或删除已有对象。
package minio

import (
	"context"
	"fmt"
	"io"
	"net/http"
	"net/url"

	sdk "github.com/minio/minio-go/v7"
	"github.com/minio/minio-go/v7/pkg/credentials"

	"goim/pkg/config"
)

// Client 包装 MinIO SDK 的私有 Bucket 访问。
type Client struct {
	sdk    *sdk.Client
	bucket string
}

// New 创建 MinIO 客户端，不自动创建 Bucket，也不修改任何 Bucket 策略。
func New(cfg config.MinioConfig) (*Client, error) {
	endpoint := cfg.Endpoint
	if parsed, err := url.Parse("//" + endpoint); err == nil && parsed.Host != "" {
		endpoint = parsed.Host
	}
	client, err := sdk.New(endpoint, &sdk.Options{
		Creds:  credentials.NewStaticV4(cfg.AccessKey, cfg.SecretKey, ""),
		Secure: cfg.UseSSL,
	})
	if err != nil {
		return nil, fmt.Errorf("create minio client: %w", err)
	}
	return &Client{sdk: client, bucket: cfg.Bucket}, nil
}

// Ping 只读检查配置的 Bucket 是否存在且可访问。
func (c *Client) Ping(ctx context.Context) error {
	if c == nil || c.sdk == nil {
		return fmt.Errorf("minio client is not configured")
	}
	exists, err := c.sdk.BucketExists(ctx, c.bucket)
	if err != nil {
		return fmt.Errorf("check minio bucket: %w", err)
	}
	if !exists {
		return fmt.Errorf("minio bucket does not exist")
	}
	return nil
}

// Put 上传新生成的不可预测 object key，内容类型由服务端验证后传入。
func (c *Client) Put(ctx context.Context, objectKey string, reader io.Reader, size int64, contentType string) error {
	_, err := c.sdk.PutObject(ctx, c.bucket, objectKey, reader, size, sdk.PutObjectOptions{ContentType: contentType})
	if err != nil {
		return fmt.Errorf("put minio object: %w", err)
	}
	return nil
}

// Open 打开已有对象并返回流与信息，调用方负责关闭。
func (c *Client) Open(ctx context.Context, objectKey string) (io.ReadCloser, int64, string, error) {
	object, err := c.sdk.GetObject(ctx, c.bucket, objectKey, sdk.GetObjectOptions{})
	if err != nil {
		return nil, 0, "", fmt.Errorf("get minio object: %w", err)
	}
	info, err := object.Stat()
	if err != nil {
		_ = object.Close()
		return nil, 0, "", fmt.Errorf("stat minio object: %w", err)
	}
	contentType := info.ContentType
	if contentType == "" {
		contentType = http.DetectContentType(nil)
	}
	return object, info.Size, contentType, nil
}

// Remove 仅用于补偿删除刚刚生成、尚未绑定的失败上传对象。
func (c *Client) Remove(ctx context.Context, objectKey string) error {
	if err := c.sdk.RemoveObject(ctx, c.bucket, objectKey, sdk.RemoveObjectOptions{}); err != nil {
		return fmt.Errorf("remove minio object: %w", err)
	}
	return nil
}
