package handler

import (
	"fmt"
	"io"
	"net/http"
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

// UploadAvatar 处理 multipart 头像上传，身份只取自当前 Bearer 会话。
func (h *UserHandler) UploadAvatar(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, service.MaxAvatarBytes+maxMultipartOverhead)
	if err := c.Request.ParseMultipartForm(service.MaxAvatarBytes); err != nil {
		response.Fail(c, errcode.ErrFileTooLarge.Wrap(err))
		return
	}
	if c.Request.MultipartForm != nil {
		defer c.Request.MultipartForm.RemoveAll()
	}
	header, err := c.FormFile("file")
	if err != nil {
		response.Fail(c, errcode.ErrFileInvalid.Wrap(err))
		return
	}
	file, err := header.Open()
	if err != nil {
		response.Fail(c, errcode.ErrFileInvalid.Wrap(err))
		return
	}
	defer file.Close()
	user, err := h.users.UploadAvatar(c.Request.Context(), userID, header.Header.Get("Content-Type"), file)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.Success(c, mapper.ToUserResponse(*user))
}

// Avatar 经服务端鉴权代理输出用户头像，不暴露对象存储 Key 或凭据。
func (h *UserHandler) Avatar(c *gin.Context) {
	if _, ok := middleware.CurrentUserID(c); !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	userID, err := parseID(c.Param("id"), "id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	avatar, err := h.users.Avatar(c.Request.Context(), userID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	writeAvatar(c, avatar)
}

func writeAvatar(c *gin.Context, avatar *service.AvatarDownload) {
	defer avatar.Reader.Close()
	c.Header("Content-Type", avatar.Mime)
	c.Header("Content-Length", strconv.FormatInt(avatar.Size, 10))
	c.Header("Cache-Control", "private, max-age=300")
	c.Header("X-Content-Type-Options", "nosniff")
	c.Status(http.StatusOK)
	_, _ = io.Copy(c.Writer, avatar.Reader)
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
