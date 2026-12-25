// Package mysql owns the process-wide GORM/MySQL connection. It is created once
// by the app during startup and shared by repositories.
package mysql

import (
	"context"
	"errors"
	"fmt"
	"time"

	"go.uber.org/zap"
	gormmysql "gorm.io/driver/mysql"
	"gorm.io/gorm"
	gormlogger "gorm.io/gorm/logger"

	"goim/pkg/config"
	"goim/pkg/logger"
)

const (
	maxOpenConns    = 50
	maxIdleConns    = 10
	connMaxLifetime = 30 * time.Minute
	connMaxIdleTime = 5 * time.Minute
	pingTimeout     = 5 * time.Second
	slowThreshold   = 200 * time.Millisecond
)

// Client wraps the GORM handle and its underlying *sql.DB pool.
type Client struct {
	DB    *gorm.DB
	sqlDB interface {
		Close() error
	}
}

// Open connects to MySQL, configures the pool and verifies connectivity.
func Open(ctx context.Context, cfg config.MySQLConfig) (*Client, error) {
	db, err := gorm.Open(gormmysql.Open(cfg.DSN()), &gorm.Config{
		Logger:  newGormLogger(),
		NowFunc: func() time.Time { return time.Now().UTC() },
	})
	if err != nil {
		return nil, fmt.Errorf("open mysql: %w", err)
	}
	sqlDB, err := db.DB()
	if err != nil {
		return nil, fmt.Errorf("get mysql pool: %w", err)
	}
	sqlDB.SetMaxOpenConns(maxOpenConns)
	sqlDB.SetMaxIdleConns(maxIdleConns)
	sqlDB.SetConnMaxLifetime(connMaxLifetime)
	sqlDB.SetConnMaxIdleTime(connMaxIdleTime)

	pingCtx, cancel := context.WithTimeout(ctx, pingTimeout)
	defer cancel()
	if err := sqlDB.PingContext(pingCtx); err != nil {
		_ = sqlDB.Close()
		return nil, fmt.Errorf("ping mysql: %w", err)
	}
	return &Client{DB: db, sqlDB: sqlDB}, nil
}

// Ping verifies the connection is still usable.
func (c *Client) Ping(ctx context.Context) error {
	pingCtx, cancel := context.WithTimeout(ctx, pingTimeout)
	defer cancel()
	return c.DB.WithContext(pingCtx).Raw("SELECT 1").Scan(&[]int{}).Error
}

// Close releases the pool.
func (c *Client) Close() error {
	if c == nil || c.sqlDB == nil {
		return nil
	}
	return c.sqlDB.Close()
}

// gormLogger adapts GORM's logger to the shared Zap logger. SQL text and bound
// arguments are never logged, because they can contain password hashes, tokens
// or chat content.
type gormLogger struct{}

func newGormLogger() gormlogger.Interface { return gormLogger{} }

func (gormLogger) LogMode(gormlogger.LogLevel) gormlogger.Interface { return gormLogger{} }

func (gormLogger) Info(_ context.Context, msg string, data ...any) {
	logger.L().Info(fmt.Sprintf(msg, data...), zap.String("component", "gorm"))
}

func (gormLogger) Warn(_ context.Context, msg string, data ...any) {
	logger.L().Warn(fmt.Sprintf(msg, data...), zap.String("component", "gorm"))
}

func (gormLogger) Error(_ context.Context, msg string, data ...any) {
	logger.L().Error(fmt.Sprintf(msg, data...), zap.String("component", "gorm"))
}

func (gormLogger) Trace(_ context.Context, begin time.Time, _ func() (string, int64), err error) {
	elapsed := time.Since(begin)
	switch {
	case err != nil && !errors.Is(err, gorm.ErrRecordNotFound):
		logger.L().Error("database operation failed",
			zap.String("component", "gorm"),
			zap.Duration("elapsed", elapsed),
			zap.Error(err),
		)
	case elapsed > slowThreshold:
		logger.L().Warn("slow database operation",
			zap.String("component", "gorm"),
			zap.Duration("elapsed", elapsed),
		)
	}
}
