// Package logger owns the process-wide Zap logger. All modules log through
// this package so level, encoding and the node_id field stay consistent.
package logger

import (
	"fmt"
	"strings"
	"sync"

	"go.uber.org/zap"
	"go.uber.org/zap/zapcore"
)

var (
	mu     sync.RWMutex
	logger = zap.NewNop()
)

// Init configures the global logger. nodeID is attached to every entry.
func Init(level, format, nodeID string) error {
	zapLevel, err := zapcore.ParseLevel(strings.ToLower(level))
	if err != nil {
		return fmt.Errorf("parse log level: %w", err)
	}
	encoding := strings.ToLower(format)
	if encoding != "console" && encoding != "json" {
		return fmt.Errorf("unsupported log format %q", format)
	}

	cfg := zap.Config{
		Level:             zap.NewAtomicLevelAt(zapLevel),
		Development:       zapLevel == zapcore.DebugLevel,
		Encoding:          encoding,
		OutputPaths:       []string{"stdout"},
		ErrorOutputPaths:  []string{"stderr"},
		DisableCaller:     true,
		DisableStacktrace: true,
		EncoderConfig: zapcore.EncoderConfig{
			TimeKey:        "time",
			LevelKey:       "level",
			NameKey:        "logger",
			MessageKey:     "msg",
			LineEnding:     zapcore.DefaultLineEnding,
			EncodeLevel:    zapcore.CapitalLevelEncoder,
			EncodeTime:     zapcore.ISO8601TimeEncoder,
			EncodeDuration: zapcore.StringDurationEncoder,
		},
	}
	base, err := cfg.Build(zap.Fields(zap.String("node_id", nodeID)))
	if err != nil {
		return fmt.Errorf("build logger: %w", err)
	}
	mu.Lock()
	logger = base
	mu.Unlock()
	return nil
}

// L returns the global logger. It is safe to call before Init (no-op logger).
func L() *zap.Logger {
	mu.RLock()
	defer mu.RUnlock()
	return logger
}

// Sync flushes buffered log entries.
func Sync() error {
	mu.RLock()
	defer mu.RUnlock()
	return logger.Sync()
}

// ResetForTest restores the no-op logger and is only intended for tests.
func ResetForTest() {
	mu.Lock()
	logger = zap.NewNop()
	mu.Unlock()
}
