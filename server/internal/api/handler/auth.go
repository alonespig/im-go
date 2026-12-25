package handler

import (
	"net/http"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/service"
	"goim/pkg/errcode"
)

// AuthHandler serves registration, login, token refresh and logout.
type AuthHandler struct {
	auth *service.AuthService
}

// NewAuthHandler wires the auth handler.
func NewAuthHandler(auth *service.AuthService) *AuthHandler {
	return &AuthHandler{auth: auth}
}

// Register handles POST /api/v1/auth/register and returns the public profile
// with HTTP 201 Created.
func (h *AuthHandler) Register(c *gin.Context) {
	var req dto.RegisterRequest
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, errcode.ErrInvalidParams.Wrap(err))
		return
	}
	user, err := h.auth.Register(c.Request.Context(), req.Username, req.Password, req.Nickname)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.SuccessStatus(c, http.StatusCreated, mapper.ToUserResponse(*user))
}

// Login handles POST /api/v1/auth/login.
func (h *AuthHandler) Login(c *gin.Context) {
	var req dto.LoginRequest
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, errcode.ErrInvalidParams.Wrap(err))
		return
	}
	result, err := h.auth.Login(c.Request.Context(), req.Username, req.Password, req.DeviceID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToLoginResponse(result))
}

// Refresh handles POST /api/v1/auth/refresh. The presented refresh token is
// rotated and stops working immediately.
func (h *AuthHandler) Refresh(c *gin.Context) {
	var req dto.RefreshRequest
	if err := c.ShouldBindJSON(&req); err != nil {
		response.Fail(c, errcode.ErrInvalidParams.Wrap(err))
		return
	}
	pair, err := h.auth.Refresh(c.Request.Context(), req.RefreshToken)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToTokenResponse(pair))
}

// Logout handles POST /api/v1/auth/logout and revokes the current session.
// The data field is null.
func (h *AuthHandler) Logout(c *gin.Context) {
	sessionID, ok := middleware.CurrentSessionID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	if err := h.auth.Logout(c.Request.Context(), sessionID); err != nil {
		response.Fail(c, err)
		return
	}
	response.Success[any](c, nil)
}
