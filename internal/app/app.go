// Package app owns dependency assembly, startup and graceful shutdown.
package app

import (
	"context"
	"errors"
	"fmt"
	"net"
	"net/http"
	"sync/atomic"
	"time"

	"github.com/gin-gonic/gin"
	"go.uber.org/zap"

	"goim/internal/api/router"
	"goim/pkg/config"
	"goim/pkg/logger"
	"goim/pkg/utils"
)

// Options lets the caller extend the assembled application.
type Options struct {
	// RegisterAPI registers /api/v1 routes. May be nil.
	RegisterAPI func(v1 *gin.RouterGroup)
}

// App is one running node of the modular monolith.
type App struct {
	cfg        *config.Config
	instanceID string
	engine     *gin.Engine
	server     *http.Server
	ready      atomic.Bool
}

// New assembles the HTTP server. The Gin mode comes exclusively from
// cfg.Server.Mode and is applied before the engine is built.
func New(cfg *config.Config, opts Options) *App {
	gin.SetMode(cfg.Server.Mode)

	a := &App{
		cfg:        cfg,
		instanceID: utils.NewInstanceID(cfg.Server.NodeID),
	}
	a.engine = router.New(router.Options{
		NodeID:      cfg.Server.NodeID,
		InstanceID:  a.instanceID,
		Ready:       a.Ready,
		RegisterAPI: opts.RegisterAPI,
	})
	a.server = &http.Server{
		Addr:              fmt.Sprintf(":%d", cfg.Server.Port),
		Handler:           a.engine,
		ReadHeaderTimeout: 5 * time.Second,
		ReadTimeout:       15 * time.Second,
		WriteTimeout:      30 * time.Second,
		IdleTimeout:       60 * time.Second,
	}
	return a
}

// Handler exposes the HTTP handler for tests.
func (a *App) Handler() http.Handler {
	return a.engine
}

// InstanceID is the unique runtime identifier of this process.
func (a *App) InstanceID() string {
	return a.instanceID
}

// Ready reports whether the node is ready to accept new traffic.
func (a *App) Ready() bool {
	return a.ready.Load()
}

// Run listens for HTTP traffic and blocks until ctx is cancelled or the
// server fails. On cancellation it stops accepting new connections and
// drains in-flight requests within a bounded timeout.
func (a *App) Run(ctx context.Context) error {
	ln, err := net.Listen("tcp", a.server.Addr)
	if err != nil {
		return fmt.Errorf("listen %s: %w", a.server.Addr, err)
	}

	serveErr := make(chan error, 1)
	go func() {
		serveErr <- a.server.Serve(ln)
	}()

	a.ready.Store(true)
	logger.L().Info("http server listening",
		zap.String("instance_id", a.instanceID),
		zap.Int("port", a.cfg.Server.Port),
		zap.String("mode", a.cfg.Server.Mode),
	)

	select {
	case <-ctx.Done():
		a.ready.Store(false)
		shutdownCtx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		if err := a.server.Shutdown(shutdownCtx); err != nil {
			_ = a.server.Close()
			return fmt.Errorf("shutdown http server: %w", err)
		}
		<-serveErr
		logger.L().Info("http server stopped", zap.String("instance_id", a.instanceID))
		return nil
	case err := <-serveErr:
		a.ready.Store(false)
		if errors.Is(err, http.ErrServerClosed) {
			return nil
		}
		return fmt.Errorf("http server: %w", err)
	}
}
