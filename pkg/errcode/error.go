// Package errcode defines the application error type and the shared error
// codes. It has no dependency on Gin or any transport layer.
package errcode

import (
	"errors"
	"fmt"
)

// AppError is a business error with a stable code and a client-safe message.
// cause is kept for internal logging and errors.Is/As chains only; it is never
// returned to clients.
type AppError struct {
	Code    int
	Message string
	cause   error
}

// New creates a new AppError. It does not register or mutate any global value.
func New(code int, message string) *AppError {
	return &AppError{Code: code, Message: message}
}

// Error implements error. The underlying cause is intentionally not included
// so the string is safe to log at a high level.
func (e *AppError) Error() string {
	if e == nil {
		return ""
	}
	return fmt.Sprintf("%d: %s", e.Code, e.Message)
}

// Unwrap exposes the underlying cause for errors.Is/errors.As.
func (e *AppError) Unwrap() error {
	if e == nil {
		return nil
	}
	return e.cause
}

// Wrap returns a new AppError preserving this error's code and safe message
// with cause attached. A nil cause yields nil, which lets callers write
// `if err := ErrX.Wrap(do()); err != nil`. The receiver is never modified.
func (e *AppError) Wrap(cause error) error {
	if cause == nil {
		return nil
	}
	if e == nil {
		return fmt.Errorf("wrap with nil AppError: %w", cause)
	}
	return &AppError{Code: e.Code, Message: e.Message, cause: cause}
}

// Is reports whether target is an AppError with the same business code.
// errors.Is(err, ErrFoo) and errors.As(err, &appErr) both work through Wrap.
func (e *AppError) Is(target error) bool {
	if e == nil || target == nil {
		return e == target
	}
	var other *AppError
	if errors.As(target, &other) {
		return other != nil && e.Code == other.Code
	}
	return false
}

// From extracts an *AppError from err, if any.
func From(err error) (*AppError, bool) {
	var appErr *AppError
	if errors.As(err, &appErr) && appErr != nil {
		return appErr, true
	}
	return nil, false
}
