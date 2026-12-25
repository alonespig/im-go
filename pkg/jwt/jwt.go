// Package jwt issues and verifies the HS256 access tokens used by HTTP and
// WebSocket authentication. User and session IDs travel as decimal strings.
package jwt

import (
	"errors"
	"fmt"
	"strconv"
	"time"

	jwttoken "github.com/golang-jwt/jwt/v5"

	"goim/pkg/errcode"
)

const (
	claimUserID    = "uid"
	claimSessionID = "sid"
	signingAlg     = "HS256"
)

// Claims are the verified identity fields extracted from an access token.
type Claims struct {
	UserID    uint64
	SessionID uint64
	IssuedAt  time.Time
	ExpiresAt time.Time
}

// Manager signs and verifies access tokens with a shared secret.
type Manager struct {
	secret []byte
	ttl    time.Duration
	now    func() time.Time
}

// NewManager creates a token manager. ttl is the access token lifetime.
func NewManager(secret string, ttl time.Duration) *Manager {
	return &Manager{
		secret: []byte(secret),
		ttl:    ttl,
		now:    time.Now,
	}
}

// TTL returns the configured access token lifetime.
func (m *Manager) TTL() time.Duration { return m.ttl }

// Issue signs an access token for the given user and session and returns the
// token together with its expiry time.
func (m *Manager) Issue(userID, sessionID uint64) (string, time.Time, error) {
	if m == nil || len(m.secret) == 0 {
		return "", time.Time{}, fmt.Errorf("jwt: signing secret is not configured")
	}
	if userID == 0 || sessionID == 0 {
		return "", time.Time{}, fmt.Errorf("jwt: user id and session id are required")
	}
	now := m.now().UTC()
	exp := now.Add(m.ttl)
	claims := jwttoken.MapClaims{
		claimUserID:    strconv.FormatUint(userID, 10),
		claimSessionID: strconv.FormatUint(sessionID, 10),
		"iat":          now.Unix(),
		"exp":          exp.Unix(),
	}
	token := jwttoken.NewWithClaims(jwttoken.SigningMethodHS256, claims)
	signed, err := token.SignedString(m.secret)
	if err != nil {
		return "", time.Time{}, fmt.Errorf("jwt: sign token: %w", err)
	}
	return signed, exp, nil
}

// Parse verifies a token's signature, algorithm and expiry and extracts the
// identity claims. Failures map to errcode.ErrTokenExpired or
// errcode.ErrTokenInvalid.
func (m *Manager) Parse(tokenString string) (*Claims, error) {
	if m == nil || len(m.secret) == 0 {
		return nil, errcode.ErrTokenInvalid.Wrap(fmt.Errorf("jwt: signing secret is not configured"))
	}
	if tokenString == "" {
		return nil, errcode.ErrTokenInvalid.Wrap(errors.New("jwt: empty token"))
	}
	parser := jwttoken.NewParser(
		jwttoken.WithValidMethods([]string{signingAlg}),
		jwttoken.WithExpirationRequired(),
		jwttoken.WithTimeFunc(m.now),
	)
	mapClaims := jwttoken.MapClaims{}
	_, err := parser.ParseWithClaims(tokenString, mapClaims, func(*jwttoken.Token) (any, error) {
		return m.secret, nil
	})
	if err != nil {
		if errors.Is(err, jwttoken.ErrTokenExpired) {
			return nil, errcode.ErrTokenExpired.Wrap(err)
		}
		return nil, errcode.ErrTokenInvalid.Wrap(err)
	}

	userID, err := parseIDClaim(mapClaims, claimUserID)
	if err != nil {
		return nil, errcode.ErrTokenInvalid.Wrap(err)
	}
	sessionID, err := parseIDClaim(mapClaims, claimSessionID)
	if err != nil {
		return nil, errcode.ErrTokenInvalid.Wrap(err)
	}
	exp, err := mapClaims.GetExpirationTime()
	if err != nil || exp == nil {
		return nil, errcode.ErrTokenInvalid.Wrap(errors.New("jwt: missing expiration"))
	}
	claims := &Claims{
		UserID:    userID,
		SessionID: sessionID,
		ExpiresAt: exp.Time.UTC(),
	}
	if iat, err := mapClaims.GetIssuedAt(); err == nil && iat != nil {
		claims.IssuedAt = iat.Time.UTC()
	}
	return claims, nil
}

// parseIDClaim reads a decimal-string ID claim and requires it to be positive.
func parseIDClaim(claims jwttoken.MapClaims, key string) (uint64, error) {
	raw, ok := claims[key]
	if !ok {
		return 0, fmt.Errorf("jwt: missing %s claim", key)
	}
	str, ok := raw.(string)
	if !ok {
		return 0, fmt.Errorf("jwt: %s claim is not a string", key)
	}
	id, err := strconv.ParseUint(str, 10, 64)
	if err != nil || id == 0 {
		return 0, fmt.Errorf("jwt: invalid %s claim", key)
	}
	return id, nil
}
