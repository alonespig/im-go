// Package app owns dependency assembly, startup and graceful shutdown.
package app

import (
	"context"
	"errors"
	"fmt"
	"net"
	"net/http"
	"sync"
	"sync/atomic"
	"time"

	"github.com/gin-gonic/gin"
	"go.uber.org/zap"

	"goim/internal/api/handler"
	"goim/internal/api/router"
	"goim/internal/im"
	mysqlstore "goim/internal/infrastructure/mysql"
	redisstore "goim/internal/infrastructure/redis"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/config"
	"goim/pkg/jwt"
	"goim/pkg/logger"
	"goim/pkg/utils"
)

const (
	startupTimeout    = 10 * time.Second
	readyPingTimeout  = 2 * time.Second
	shutdownTimeout   = 10 * time.Second
	readHeaderTimeout = 5 * time.Second
	readTimeout       = 15 * time.Second
	writeTimeout      = 30 * time.Second
	idleTimeout       = 60 * time.Second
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
	mysql      *mysqlstore.Client
	redis      *redisstore.Client
	hub        *im.Hub
	engine     *gin.Engine
	server     *http.Server
	ready      atomic.Bool

	closeOnce sync.Once
	closeErr  error
}

// New connects the required infrastructure, wires repositories, services,
// handlers and routes, and prepares the HTTP server. The Gin mode comes
// exclusively from cfg.Server.Mode and is applied before the engine is built.
// On error no resources are leaked.
func New(cfg *config.Config, opts Options) (*App, error) {
	if cfg == nil {
		return nil, errors.New("app: config is nil")
	}
	if err := cfg.Validate(); err != nil {
		return nil, fmt.Errorf("invalid configuration: %w", err)
	}
	gin.SetMode(cfg.Server.Mode)

	startupCtx, cancel := context.WithTimeout(context.Background(), startupTimeout)
	defer cancel()

	mysqlClient, err := mysqlstore.Open(startupCtx, cfg.MySQL)
	if err != nil {
		return nil, fmt.Errorf("init mysql: %w", err)
	}
	redisClient, err := redisstore.Open(startupCtx, cfg.Redis)
	if err != nil {
		_ = mysqlClient.Close()
		return nil, fmt.Errorf("init redis: %w", err)
	}

	a := &App{
		cfg:        cfg,
		instanceID: utils.NewInstanceID(cfg.Server.NodeID),
		mysql:      mysqlClient,
		redis:      redisClient,
		hub:        im.NewHub(),
	}

	tokens := jwt.NewManager(cfg.JWT.Secret, cfg.JWT.Expire)
	users := repository.NewUserRepository(mysqlClient.DB)
	sessions := repository.NewSessionRepository(mysqlClient.DB)
	friends := repository.NewFriendRepository(mysqlClient.DB)
	conversations := repository.NewConversationRepository(mysqlClient.DB)
	messages := repository.NewMessageRepository(mysqlClient.DB)
	transactor := repository.NewTransactor(mysqlClient.DB)
	authService := service.NewAuthService(users, sessions, tokens)
	userService := service.NewUserService(users)
	friendService := service.NewFriendService(friends, users, transactor)
	conversationService := service.NewConversationService(conversations, friends, users, transactor)
	messageService := service.NewMessageService(messages, conversations, friends, transactor)
	webSocketHandler := handler.NewWebSocketHandler(a.hub, authService, messageService, cfg.Server.NodeID, redisClient)

	a.engine = router.New(router.Options{
		NodeID:        cfg.Server.NodeID,
		InstanceID:    a.instanceID,
		Ready:         a.Ready,
		Auth:          handler.NewAuthHandler(authService),
		Users:         handler.NewUserHandler(userService),
		Friends:       handler.NewFriendHandler(friendService),
		Conversations: handler.NewConversationHandler(conversationService),
		Messages:      handler.NewMessageHandler(messageService),
		WebSocket:     webSocketHandler,
		Authenticator: authService,
		Limiter:       redisClient,
		RegisterAPI:   opts.RegisterAPI,
	})
	a.server = &http.Server{
		Addr:              fmt.Sprintf(":%d", cfg.Server.Port),
		Handler:           a.engine,
		ReadHeaderTimeout: readHeaderTimeout,
		ReadTimeout:       readTimeout,
		WriteTimeout:      writeTimeout,
		IdleTimeout:       idleTimeout,
	}
	return a, nil
}

// Handler exposes the HTTP handler for tests.
func (a *App) Handler() http.Handler {
	return a.engine
}

// InstanceID is the unique runtime identifier of this process.
func (a *App) InstanceID() string {
	return a.instanceID
}

// Ready reports whether the node is ready to accept new traffic: the server
// must be running and every required dependency must answer a ping.
func (a *App) Ready() bool {
	if !a.ready.Load() {
		return false
	}
	if a.mysql == nil && a.redis == nil {
		return true
	}
	ctx, cancel := context.WithTimeout(context.Background(), readyPingTimeout)
	defer cancel()
	if a.mysql != nil {
		if err := a.mysql.Ping(ctx); err != nil {
			return false
		}
	}
	if a.redis != nil {
		if err := a.redis.Ping(ctx); err != nil {
			return false
		}
	}
	return true
}

// Close releases the Redis and MySQL clients. It is safe to call more than
// once; subsequent calls return the first result.
func (a *App) Close() error {
	if a == nil {
		return nil
	}
	a.closeOnce.Do(func() {
		var errs []error
		if a.hub != nil {
			a.hub.Close()
		}
		if a.redis != nil {
			if err := a.redis.Close(); err != nil {
				errs = append(errs, fmt.Errorf("close redis: %w", err))
			}
		}
		if a.mysql != nil {
			if err := a.mysql.Close(); err != nil {
				errs = append(errs, fmt.Errorf("close mysql: %w", err))
			}
		}
		a.closeErr = errors.Join(errs...)
	})
	return a.closeErr
}

// Run listens for HTTP traffic and blocks until ctx is cancelled or the
// server fails. On cancellation it stops accepting new connections and
// drains in-flight requests within a bounded timeout. Dependencies are always
// closed before Run returns.
func (a *App) Run(ctx context.Context) error {
	defer func() {
		if err := a.Close(); err != nil {
			logger.L().Warn("close dependencies",
				zap.String("instance_id", a.instanceID),
				zap.Error(err),
			)
		}
	}()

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
		shutdownCtx, cancel := context.WithTimeout(context.Background(), shutdownTimeout)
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
