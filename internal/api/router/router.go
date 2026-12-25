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

// Options carries the values the router needs to build the engine.
type Options struct {
	NodeID      string
	InstanceID  string
	Ready       func() bool
	RegisterAPI func(v1 *gin.RouterGroup)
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

	v1 := r.Group("/api/v1")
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
