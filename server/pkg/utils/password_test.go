package utils

import (
	"regexp"
	"testing"
)

func TestHashAndVerifyPassword(t *testing.T) {
	hash, err := HashPassword("correct horse battery staple")
	if err != nil {
		t.Fatalf("HashPassword: %v", err)
	}
	if hash == "" || hash == "correct horse battery staple" {
		t.Fatal("hash must not equal the plaintext")
	}
	if !VerifyPassword(hash, "correct horse battery staple") {
		t.Fatal("expected correct password to verify")
	}
	if VerifyPassword(hash, "wrong password") {
		t.Fatal("expected wrong password to fail")
	}

	second, err := HashPassword("correct horse battery staple")
	if err != nil {
		t.Fatalf("HashPassword second: %v", err)
	}
	if second == hash {
		t.Fatal("expected distinct salts to produce distinct hashes")
	}
}

func TestVerifyPasswordInvalidInput(t *testing.T) {
	if VerifyPassword("", "secret") {
		t.Fatal("empty hash must fail")
	}
	if VerifyPassword("not-a-bcrypt-hash", "secret") {
		t.Fatal("malformed hash must fail")
	}
	hash, err := HashPassword("secret")
	if err != nil {
		t.Fatalf("HashPassword: %v", err)
	}
	if VerifyPassword(hash, "") {
		t.Fatal("empty password must fail")
	}
}

func TestNewRefreshToken(t *testing.T) {
	token, err := NewRefreshToken()
	if err != nil {
		t.Fatalf("NewRefreshToken: %v", err)
	}
	// 32 random bytes encode to 43 unpadded base64url characters.
	if len(token) != 43 {
		t.Fatalf("token length = %d, want 43", len(token))
	}
	if !regexp.MustCompile(`^[A-Za-z0-9_-]+$`).MatchString(token) {
		t.Fatalf("token %q is not base64url", token)
	}
	other, err := NewRefreshToken()
	if err != nil {
		t.Fatalf("NewRefreshToken second: %v", err)
	}
	if token == other {
		t.Fatal("expected two refresh tokens to differ")
	}
}

func TestHashRefreshToken(t *testing.T) {
	hash := HashRefreshToken("sample-token")
	if !regexp.MustCompile(`^[0-9a-f]{64}$`).MatchString(hash) {
		t.Fatalf("hash %q is not a lowercase sha256 hex digest", hash)
	}
	if hash != HashRefreshToken("sample-token") {
		t.Fatal("hash must be deterministic")
	}
	if hash == HashRefreshToken("sample-token-2") {
		t.Fatal("different tokens must produce different hashes")
	}
	if hash == "sample-token" {
		t.Fatal("hash must not equal the raw token")
	}
}
