// Package router builds the Gin engine, installs the global middleware and
// registers every HTTP route.
package router

import (
	"github.com/gin-gonic/gin"

	"goim/internal/api/handler"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/pkg/errcode"
)

// Options carries the values the router needs to build the engine. Optional
// fields (Auth, Users, Authenticator, Limiter) are zero-value safe so tests can
// build a bare engine.
type Options struct {
	NodeID        string
	InstanceID    string
	Ready         func() bool
	Auth          *handler.AuthHandler
	Users         *handler.UserHandler
	Friends       *handler.FriendHandler
	Conversations *handler.ConversationHandler
	Messages      *handler.MessageHandler
	Groups        *handler.GroupHandler
	Files         *handler.FileHandler
	WebSocket     *handler.WebSocketHandler
	Authenticator middleware.Authenticator
	Limiter       middleware.RateLimiter
	RegisterAPI   func(v1 *gin.RouterGroup)
}

// New builds a Gin engine. The caller must set the Gin mode before calling.
func New(opts Options) *gin.Engine {
	r := gin.New()
	// The server is reached directly or through a single Nginx hop; never
	// trust arbitrary X-Forwarded-For values.
	if err := r.SetTrustedProxies(nil); err != nil {
		panic(err)
	}
	r.HandleMethodNotAllowed = true
	r.Use(middleware.RequestID(), middleware.AccessLog(), middleware.Recovery())

	health := handler.NewHealthHandler(opts.NodeID, opts.InstanceID, opts.Ready)
	r.GET("/healthz", health.Healthz)
	r.GET("/readyz", health.Readyz)
	if opts.WebSocket != nil {
		r.GET("/ws", opts.WebSocket.Handle)
	}

	v1 := r.Group("/api/v1")
	registerPublicRoutes(v1, opts)
	registerAuthenticatedRoutes(v1, opts)
	if opts.RegisterAPI != nil {
		opts.RegisterAPI(v1)
	}

	r.NoRoute(func(c *gin.Context) {
		response.Fail(c, errcode.ErrRouteNotFound)
	})
	r.NoMethod(func(c *gin.Context) {
		response.Fail(c, errcode.ErrMethodNotAllowed)
	})
	return r
}

// registerPublicRoutes installs endpoints that do not require a Bearer token.
func registerPublicRoutes(v1 *gin.RouterGroup, opts Options) {
	if opts.Auth == nil {
		return
	}
	v1.POST("/auth/register",
		middleware.BodyLimit(middleware.MaxRegistrationBytes),
		middleware.RateLimit(opts.Limiter, middleware.RegisterRateLimitPerIP, middleware.AuthRateLimitWindow, middleware.ClientIPRateLimitKey("register")),
		opts.Auth.Register,
	)
	v1.POST("/auth/login",
		middleware.BodyLimit(middleware.MaxJSONBodyBytes),
		middleware.RateLimit(opts.Limiter, middleware.LoginRateLimitPerIP, middleware.AuthRateLimitWindow, middleware.ClientIPRateLimitKey("login")),
		opts.Auth.Login,
	)
	v1.POST("/auth/refresh",
		middleware.BodyLimit(middleware.MaxJSONBodyBytes),
		middleware.RateLimit(opts.Limiter, middleware.RefreshRateLimitPerIP, middleware.AuthRateLimitWindow, middleware.ClientIPRateLimitKey("refresh")),
		opts.Auth.Refresh,
	)
}

// registerAuthenticatedRoutes installs endpoints behind the Auth middleware.
func registerAuthenticatedRoutes(v1 *gin.RouterGroup, opts Options) {
	if opts.Auth == nil && opts.Users == nil && opts.Friends == nil && opts.Conversations == nil && opts.Groups == nil && opts.Files == nil {
		return
	}
	authed := v1.Group("",
		middleware.Auth(opts.Authenticator),
		middleware.BodyLimit(middleware.MaxJSONBodyBytes),
	)
	if opts.Auth != nil {
		authed.POST("/auth/logout", opts.Auth.Logout)
	}
	if opts.Users != nil {
		authed.GET("/users/me", opts.Users.Me)
		authed.GET("/users/search",
			middleware.RateLimit(opts.Limiter, middleware.SearchRateLimitPerUser, middleware.SearchRateLimitWindow, middleware.UserRateLimitKey("search")),
			opts.Users.Search,
		)
	}
	if opts.Friends != nil {
		authed.POST("/friends/requests", opts.Friends.SendRequest)
		authed.GET("/friends/requests", opts.Friends.ListRequests)
		authed.PATCH("/friends/requests/:id", opts.Friends.Respond)
		authed.GET("/friends", opts.Friends.ListFriends)
		authed.DELETE("/friends/:user_id", opts.Friends.RemoveFriend)
	}
	if opts.Conversations != nil {
		authed.GET("/conversations", opts.Conversations.List)
		authed.POST("/conversations/direct", opts.Conversations.CreateDirect)
	}
	if opts.Messages != nil {
		authed.GET("/conversations/:id/messages", opts.Messages.History)
	}
	if opts.Groups != nil {
		v1.POST("/conversations/group", middleware.Auth(opts.Authenticator),
			middleware.BodyLimit(middleware.MaxRegistrationBytes), opts.Groups.Create)
		authed.GET("/conversations/:id/avatar", opts.Groups.Avatar)
		authed.GET("/conversations/:id/members", opts.Groups.ListMembers)
		authed.POST("/conversations/:id/members", opts.Groups.Invite)
		authed.DELETE("/conversations/:id/members/:uid", opts.Groups.Remove)
		authed.PATCH("/conversations/:id/members/:uid", opts.Groups.SetRole)
	}
	if opts.Files != nil {
		files := v1.Group("", middleware.Auth(opts.Authenticator))
		files.POST("/files/upload", opts.Files.Upload)
		files.GET("/files/:id/download", opts.Files.Download)
		if opts.Users != nil {
			files.POST("/users/me/avatar", opts.Users.UploadAvatar)
			files.GET("/users/:id/avatar", opts.Users.Avatar)
		}
	}
}
