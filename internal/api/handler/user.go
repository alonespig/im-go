package handler

import (
	"fmt"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"goim/internal/api/dto"
	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/service"
	"goim/pkg/errcode"
)

const (
	defaultPage     = 1
	defaultPageSize = 20
)

// UserHandler serves authenticated profile lookup and user search.
type UserHandler struct {
	users *service.UserService
}

// NewUserHandler wires the user handler.
func NewUserHandler(users *service.UserService) *UserHandler {
	return &UserHandler{users: users}
}

// Me handles GET /api/v1/users/me. The user is always derived from the
// authenticated token, never from a client-supplied ID.
func (h *UserHandler) Me(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	user, err := h.users.Me(c.Request.Context(), userID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToUserResponse(*user))
}

// Search handles GET /api/v1/users/search?q=&page=&page_size=. Only public
// profile fields are returned.
func (h *UserHandler) Search(c *gin.Context) {
	page, err := parsePositiveQuery(c, "page", defaultPage)
	if err != nil {
		response.Fail(c, err)
		return
	}
	pageSize, err := parsePositiveQuery(c, "page_size", defaultPageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	users, total, err := h.users.Search(c.Request.Context(), c.Query("q"), page, pageSize)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, response.PageResult[dto.UserResponse]{
		Items:    mapper.ToUserResponses(users),
		Page:     page,
		PageSize: pageSize,
		Total:    total,
	})
}

// parsePositiveQuery reads an optional positive integer query parameter.
// Missing or empty means fallback; anything else must be a positive integer.
func parsePositiveQuery(c *gin.Context, name string, fallback int) (int, error) {
	raw, present := c.GetQuery(name)
	if !present || strings.TrimSpace(raw) == "" {
		return fallback, nil
	}
	value, err := strconv.Atoi(strings.TrimSpace(raw))
	if err != nil || value < 1 {
		return 0, errcode.ErrInvalidParams.Wrap(fmt.Errorf("query parameter %q must be a positive integer", name))
	}
	return value, nil
}
