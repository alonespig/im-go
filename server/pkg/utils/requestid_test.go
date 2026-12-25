package utils

import (
	"strings"
	"testing"
)

func TestValidRequestID(t *testing.T) {
	valid := []string{"12345678", "req-abc_123.xyz", strings.Repeat("a", 64)}
	for _, id := range valid {
		if !ValidRequestID(id) {
			t.Errorf("ValidRequestID(%q) = false, want true", id)
		}
	}
	invalid := []string{"", "short", strings.Repeat("a", 65), "has space", "semi;colon", "中文中文中文中文"}
	for _, id := range invalid {
		if ValidRequestID(id) {
			t.Errorf("ValidRequestID(%q) = true, want false", id)
		}
	}
}

func TestNewRequestIDIsValid(t *testing.T) {
	id := NewRequestID()
	if !ValidRequestID(id) {
		t.Fatalf("generated request id %q is invalid", id)
	}
	if NewRequestID() == id {
		t.Fatal("expected distinct request IDs")
	}
}

func TestNewInstanceID(t *testing.T) {
	a := NewInstanceID("node-01")
	b := NewInstanceID("node-01")
	if !strings.HasPrefix(a, "node-01-") || len(a) != len("node-01-")+8 {
		t.Fatalf("unexpected instance id %q", a)
	}
	if a == b {
		t.Fatalf("instance ids must be unique per startup: %q", a)
	}
}
