package errcode

import (
	"errors"
	"fmt"
	"testing"
)

type wrappedErr struct{ err error }

func (w wrappedErr) Error() string { return "outer: " + w.err.Error() }
func (w wrappedErr) Unwrap() error { return w.err }

func TestNewAndError(t *testing.T) {
	e := New(12345, "something")
	if e.Code != 12345 || e.Message != "something" {
		t.Fatalf("unexpected error: %+v", e)
	}
	if e.Unwrap() != nil {
		t.Fatal("new error should have nil cause")
	}
	if e.Error() != "12345: something" {
		t.Fatalf("unexpected Error(): %q", e.Error())
	}
}

func TestWrapPreservesCodeAndDoesNotMutateGlobal(t *testing.T) {
	cause := errors.New("dial tcp: refused")
	wrapped := ErrInternal.Wrap(cause)
	if wrapped == nil {
		t.Fatal("Wrap returned nil for non-nil cause")
	}
	if wrapped == ErrInternal {
		t.Fatal("Wrap must return a new instance")
	}
	var appErr *AppError
	if !errors.As(wrapped, &appErr) {
		t.Fatal("errors.As could not extract AppError")
	}
	if appErr.Code != CodeInternal || appErr.Message != ErrInternal.Message {
		t.Fatalf("wrapped error changed code/message: %+v", appErr)
	}
	if appErr.Unwrap() != cause {
		t.Fatal("Unwrap did not return the original cause")
	}
	if ErrInternal.Unwrap() != nil {
		t.Fatal("global error was mutated by Wrap")
	}
	if !errors.Is(wrapped, ErrInternal) {
		t.Fatal("errors.Is should match the same business code")
	}
	if errors.Is(wrapped, ErrForbidden) {
		t.Fatal("errors.Is matched a different code")
	}
	if !errors.Is(wrapped, cause) {
		t.Fatal("errors.Is should traverse the cause chain")
	}
}

func TestWrapNilReturnsNil(t *testing.T) {
	if got := ErrInternal.Wrap(nil); got != nil {
		t.Fatalf("Wrap(nil) = %v, want nil", got)
	}
}

func TestErrorsIsThroughStandardWrapping(t *testing.T) {
	err := wrappedErr{err: ErrForbidden.Wrap(errors.New("not owner"))}
	if !errors.Is(err, ErrForbidden) {
		t.Fatal("errors.Is failed through a standard wrapper")
	}
	appErr, ok := From(err)
	if !ok || appErr.Code != CodeForbidden {
		t.Fatalf("From returned (%v, %v)", appErr, ok)
	}
}

func TestUnknownErrorIsNotAppError(t *testing.T) {
	if _, ok := From(fmt.Errorf("plain error")); ok {
		t.Fatal("plain error should not be an AppError")
	}
	if got, ok := From(nil); ok || got != nil {
		t.Fatal("nil should not be an AppError")
	}
}
