// Package utils holds small, dependency-light helpers shared across layers.
package utils

import (
	"regexp"

	"github.com/google/uuid"
)

const (
	// RequestIDHeader is both accepted from clients and returned on responses.
	RequestIDHeader = "X-Request-ID"
	// RequestIDContextKey is the Gin context key holding the validated ID.
	RequestIDContextKey = "request_id"
)

var requestIDPattern = regexp.MustCompile(`^[A-Za-z0-9._-]{8,64}$`)

// ValidRequestID reports whether an incoming request ID is safe to echo and log.
func ValidRequestID(id string) bool {
	return requestIDPattern.MatchString(id)
}

// NewRequestID returns a random UUID request ID.
func NewRequestID() string {
	return uuid.NewString()
}

// NewInstanceID returns a startup-unique Redis/WS instance identifier built
// from the configured logical node ID plus eight random hex characters.
func NewInstanceID(nodeID string) string {
	raw := uuid.NewString()
	short := make([]byte, 0, 8)
	for i := 0; i < len(raw) && len(short) < 8; i++ {
		if raw[i] != '-' {
			short = append(short, raw[i])
		}
	}
	return nodeID + "-" + string(short)
}
