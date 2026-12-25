package errcode

// Code ranges: 100xx general, 110xx auth, 120xx user, 130xx friend,
// 140xx conversation, 150xx message, 160xx group, 170xx file.
const (
	CodeOK = 0

	CodeInvalidParams    = 10001
	CodeInternal         = 10002
	CodeRateLimited      = 10003
	CodeUnavailable      = 10004
	CodeRouteNotFound    = 10005
	CodeMethodNotAllowed = 10006
	CodeRequestTooLarge  = 10007

	CodeUnauthenticated = 11001
	CodeTokenExpired    = 11002
	CodeForbidden       = 11003
	CodeTokenInvalid    = 11004
	CodeSessionRevoked  = 11005

	CodeUserNotFound       = 12001
	CodeInvalidCredentials = 12002
	CodeUsernameExists     = 12003
	CodeUserDisabled       = 12004

	CodeNotFriends             = 13001
	CodeFriendRequestExists    = 13002
	CodeFriendRequestNotFound  = 13003
	CodeFriendRequestForbidden = 13004
	CodeAlreadyFriends         = 13005
	CodeCannotFriendSelf       = 13006
	CodeFriendRequestHandled   = 13007

	CodeConversationNotFound     = 14001
	CodeNotConversationMember    = 14002
	CodeInvalidConversationType  = 14003
	CodeDirectRequiresFriendship = 14004

	CodeMessageIDConflict = 15001
	CodeMessagePayload    = 15002
	CodeMessageNotFound   = 15003
	CodeMessageTooLarge   = 15004

	CodeGroupFull             = 16001
	CodeGroupForbidden        = 16002
	CodeGroupOwnerCannotLeave = 16003
	CodeGroupLimit            = 16004
	CodeGroupInvalidMember    = 16005
	CodeGroupNotMember        = 16006

	CodeFileUploadFailed = 17001
	CodeFileInvalid      = 17002
	CodeFileTooLarge     = 17003
	CodeFileNotFound     = 17004
	CodeFileForbidden    = 17005
	CodeFileNotReady     = 17006
)

// Predefined immutable application errors. Wrap never mutates these values.
var (
	ErrInvalidParams    = New(CodeInvalidParams, "invalid request parameters")
	ErrInternal         = New(CodeInternal, "internal server error")
	ErrRateLimited      = New(CodeRateLimited, "too many requests")
	ErrUnavailable      = New(CodeUnavailable, "service temporarily unavailable")
	ErrRouteNotFound    = New(CodeRouteNotFound, "route not found")
	ErrMethodNotAllowed = New(CodeMethodNotAllowed, "method not allowed")
	ErrRequestTooLarge  = New(CodeRequestTooLarge, "request body is too large")

	ErrUnauthenticated = New(CodeUnauthenticated, "authentication required")
	ErrTokenExpired    = New(CodeTokenExpired, "token has expired")
	ErrForbidden       = New(CodeForbidden, "permission denied")
	ErrTokenInvalid    = New(CodeTokenInvalid, "invalid token")
	ErrSessionRevoked  = New(CodeSessionRevoked, "session has been revoked")

	ErrUserNotFound       = New(CodeUserNotFound, "user not found")
	ErrInvalidCredentials = New(CodeInvalidCredentials, "invalid username or password")
	ErrUsernameExists     = New(CodeUsernameExists, "username is already registered")
	ErrUserDisabled       = New(CodeUserDisabled, "user account is disabled")

	ErrNotFriends             = New(CodeNotFriends, "users are not friends")
	ErrFriendRequestExists    = New(CodeFriendRequestExists, "a pending friend request already exists")
	ErrFriendRequestNotFound  = New(CodeFriendRequestNotFound, "friend request not found")
	ErrFriendRequestForbidden = New(CodeFriendRequestForbidden, "not allowed to modify this friend request")
	ErrAlreadyFriends         = New(CodeAlreadyFriends, "users are already friends")
	ErrCannotFriendSelf       = New(CodeCannotFriendSelf, "cannot send a friend request to yourself")
	ErrFriendRequestHandled   = New(CodeFriendRequestHandled, "friend request has already been handled")

	ErrConversationNotFound     = New(CodeConversationNotFound, "conversation not found")
	ErrNotConversationMember    = New(CodeNotConversationMember, "not a member of this conversation")
	ErrInvalidConversationType  = New(CodeInvalidConversationType, "invalid conversation type")
	ErrDirectRequiresFriendship = New(CodeDirectRequiresFriendship, "direct conversations require a friendship")

	ErrMessageIDConflict = New(CodeMessageIDConflict, "client message id conflicts with an existing message")
	ErrMessagePayload    = New(CodeMessagePayload, "invalid message payload")
	ErrMessageNotFound   = New(CodeMessageNotFound, "message not found")
	ErrMessageTooLarge   = New(CodeMessageTooLarge, "message is too large")

	ErrGroupFull             = New(CodeGroupFull, "group member limit reached")
	ErrGroupForbidden        = New(CodeGroupForbidden, "insufficient group permissions")
	ErrGroupOwnerCannotLeave = New(CodeGroupOwnerCannotLeave, "group owner must transfer ownership before leaving")
	ErrGroupLimit            = New(CodeGroupLimit, "group limit exceeded")
	ErrGroupInvalidMember    = New(CodeGroupInvalidMember, "invalid group member")
	ErrGroupNotMember        = New(CodeGroupNotMember, "user is not a current group member")

	ErrFileUploadFailed = New(CodeFileUploadFailed, "file upload failed")
	ErrFileInvalid      = New(CodeFileInvalid, "invalid file")
	ErrFileTooLarge     = New(CodeFileTooLarge, "file exceeds the size limit")
	ErrFileNotFound     = New(CodeFileNotFound, "file not found")
	ErrFileForbidden    = New(CodeFileForbidden, "not allowed to access this file")
	ErrFileNotReady     = New(CodeFileNotReady, "file is not ready for this operation")
)
