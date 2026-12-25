package model

import (
	"bytes"
	"encoding/json"
	"testing"
	"time"
)

func TestJSONValue(t *testing.T) {
	if v, err := (JSON(nil)).Value(); err != nil || v != nil {
		t.Fatalf("empty Value() = (%v, %v), want (nil, nil)", v, err)
	}
	if v, err := (JSON(`{"text":"hi"}`)).Value(); err != nil || v != `{"text":"hi"}` {
		t.Fatalf("Value() = (%v, %v)", v, err)
	}
	if _, err := (JSON(`{bad`)).Value(); err == nil {
		t.Fatal("expected invalid JSON to fail Value()")
	}
}

func TestJSONScan(t *testing.T) {
	var j JSON
	if err := j.Scan([]byte(`{"a":1}`)); err != nil || string(j) != `{"a":1}` {
		t.Fatalf("Scan []byte = (%s, %v)", j, err)
	}
	if err := j.Scan(`{"b":2}`); err != nil || string(j) != `{"b":2}` {
		t.Fatalf("Scan string = (%s, %v)", j, err)
	}
	if err := j.Scan(nil); err != nil || j != nil {
		t.Fatalf("Scan nil = (%s, %v)", j, err)
	}
	if err := j.Scan(123); err == nil {
		t.Fatal("expected error scanning int")
	}
	// Scanning into nil pointer must fail without panicking.
	var nilPtr *JSON
	if err := nilPtr.Scan([]byte(`{}`)); err == nil {
		t.Fatal("expected error scanning into nil pointer")
	}
}

func TestJSONMarshalUnmarshal(t *testing.T) {
	out, err := json.Marshal(JSON(`{"text":"你好"}`))
	if err != nil || string(out) != `{"text":"你好"}` {
		t.Fatalf("MarshalJSON = (%s, %v)", out, err)
	}
	empty, err := json.Marshal(JSON(nil))
	if err != nil || !bytes.Equal(empty, []byte("null")) {
		t.Fatalf("MarshalJSON(nil) = (%s, %v)", empty, err)
	}
	var j JSON
	if err := j.UnmarshalJSON([]byte(`{"k":"v"}`)); err != nil || string(j) != `{"k":"v"}` {
		t.Fatalf("UnmarshalJSON = (%s, %v)", j, err)
	}
	if j.GormDataType() != "json" {
		t.Fatalf("GormDataType = %q", j.GormDataType())
	}
}

func TestTableNamesAndHelpers(t *testing.T) {
	tables := map[string]string{
		User{}.TableName():               "users",
		UserSession{}.TableName():        "user_sessions",
		FriendRequest{}.TableName():      "friend_requests",
		Friendship{}.TableName():         "friendships",
		Conversation{}.TableName():       "conversations",
		DirectPair{}.TableName():         "direct_pairs",
		ConversationMember{}.TableName(): "conversation_members",
		Message{}.TableName():            "messages",
		MessageOutbox{}.TableName():      "message_outbox",
		Attachment{}.TableName():         "attachments",
	}
	for got, want := range tables {
		if got != want {
			t.Fatalf("unexpected table name mapping: got %q want %q", got, want)
		}
	}
	if low, high := OrderedUserPair(9, 3); low != 3 || high != 9 {
		t.Fatalf("OrderedUserPair(9,3) = (%d,%d)", low, high)
	}
	if low, high := OrderedUserPair(4, 8); low != 4 || high != 8 {
		t.Fatalf("OrderedUserPair(4,8) = (%d,%d)", low, high)
	}
	revokedAt := time.Date(2026, 1, 2, 3, 4, 5, 0, time.UTC)
	if (&UserSession{}).IsRevoked() {
		t.Fatal("session without revoked_at must be active")
	}
	if !(&UserSession{RevokedAt: &revokedAt}).IsRevoked() {
		t.Fatal("session with revoked_at must be revoked")
	}
	left := int64(5)
	if !(&ConversationMember{}).IsCurrent() {
		t.Fatal("member without left_seq is current")
	}
	if (&ConversationMember{LeftSeq: &left}).IsCurrent() {
		t.Fatal("member with left_seq is not current")
	}
}
