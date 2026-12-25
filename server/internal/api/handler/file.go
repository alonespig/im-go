package handler

import (
	"io"
	"net/http"
	"net/url"
	"strconv"
	"strings"

	"github.com/gin-gonic/gin"

	"goim/internal/api/mapper"
	"goim/internal/api/middleware"
	"goim/internal/api/response"
	"goim/internal/service"
	"goim/pkg/errcode"
)

const maxMultipartOverhead = 1 << 20

// FileHandler 提供附件上传和经服务端鉴权代理下载。
type FileHandler struct {
	files *service.FileService
}

// NewFileHandler 创建附件 HTTP 处理器。
func NewFileHandler(files *service.FileService) *FileHandler {
	return &FileHandler{files: files}
}

// Upload 解析 multipart file；身份只取自 Bearer 会话。
func (h *FileHandler) Upload(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	c.Request.Body = http.MaxBytesReader(c.Writer, c.Request.Body, service.MaxFileBytes+maxMultipartOverhead)
	if err := c.Request.ParseMultipartForm(8 << 20); err != nil {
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
	attachment, err := h.files.Upload(c.Request.Context(), userID, header.Filename, header.Header.Get("Content-Type"), file)
	if err != nil {
		response.Fail(c, err)
		return
	}
	response.SuccessStatus(c, http.StatusCreated, mapper.ToAttachmentResponse(*attachment))
}

// Download 代理读取对象流，设置安全 Content-Disposition，不转发 MinIO 凭据。
func (h *FileHandler) Download(c *gin.Context) {
	userID, ok := middleware.CurrentUserID(c)
	if !ok {
		response.Fail(c, errcode.ErrUnauthenticated)
		return
	}
	attachmentID, err := parseID(c.Param("id"), "id")
	if err != nil {
		response.Fail(c, err)
		return
	}
	download, err := h.files.Download(c.Request.Context(), userID, attachmentID)
	if err != nil {
		response.Fail(c, err)
		return
	}
	defer download.Reader.Close()
	fileName := strings.ReplaceAll(download.Attachment.FileName, `"`, `'`)
	fallback := strings.Map(func(r rune) rune {
		if r < 32 || r > 126 || r == '\\' || r == '/' || r == '"' {
			return '_'
		}
		return r
	}, fileName)
	if fallback == "" {
		fallback = "download"
	}
	c.Header("Content-Type", download.Mime)
	c.Header("Content-Length", strconv.FormatInt(download.Size, 10))
	c.Header("Content-Disposition", `attachment; filename="`+fallback+`"; filename*=UTF-8''`+url.PathEscape(fileName))
	c.Header("X-Content-Type-Options", "nosniff")
	c.Status(http.StatusOK)
	_, _ = io.Copy(c.Writer, download.Reader)
}
