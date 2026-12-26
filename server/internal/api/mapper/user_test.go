package mapper

import (
	"encoding/json"
	"strings"
	"testing"
	"time"

	"goim/internal/api/dto"
	"goim/internal/model"
	"goim/internal/service"
)

var sampleTime = time.Date(2026, 1, 2, 3, 4, 5, 0, time.FixedZone("CST", 8*3600))

func TestToUserResponseUsesStringIDAndUTC(t *testing.T) {
	avatar := "avatars/a.png"
	user := model.User{
		ID:           9007199254740993, // beyond float64/JS safe integer
		Username:     "alice",
		PasswordHash: "$2a$10$secret-hash",
		Nickname:     "Alice",
		AvatarKey:    &avatar,
		Status:       model.UserStatusActive,
		CreatedAt:    sampleTime,
		UpdatedAt:    sampleTime.Add(time.Minute),
	}

	got := ToUserResponse(user)
	if got.ID != "9007199254740993" {
		t.Fatalf("id = %q, want decimal string", got.ID)
	}
	if got.Username != "alice" || got.Nickname != "Alice" {
		t.Fatalf("unexpected identity fields: %+v", got)
	}
	if got.AvatarKey == nil || *got.AvatarKey != avatar {
		t.Fatalf("avatar_key = %v, want %q", got.AvatarKey, avatar)
	}
	if got.Status != model.UserStatusActive {
		t.Fatalf("status = %d", got.Status)
	}
	if got.CreatedAt.Location() != time.UTC || got.UpdatedAt.Location() != time.UTC {
		t.Fatalf("times must be UTC, got %v and %v", got.CreatedAt, got.UpdatedAt)
	}
	if !got.CreatedAt.Equal(sampleTime) || !got.UpdatedAt.Equal(sampleTime.Add(time.Minute)) {
		t.Fatalf("times changed value: %v, %v", got.CreatedAt, got.UpdatedAt)
	}
}

func TestToMessageResponseIncludesOnlyBoundAttachmentMetadata(t *testing.T) {
	messageID := uint64(123)
	message := model.Message{
		ID: 123, ConversationID: 7, SenderID: 9, ClientMsgID: "550e8400-e29b-41d4-a716-446655440000",
		Seq: 42, MsgType: model.MessageTypeFile, Content: model.JSON(`{"attachment_id":"901"}`), CreatedAt: sampleTime,
		Attachment: &model.Attachment{
			ID: 901, MessageID: &messageID, ObjectKey: "private/object-key", FileName: "报告.pdf",
			Mime: "application/pdf", SizeBytes: 1742822, SHA256: "secret-sha", Status: model.AttachmentStatusBound,
		},
	}
	response := ToMessageResponse(message)
	if response.Attachment == nil || response.Attachment.ID != "901" ||
		response.Attachment.FileName != "报告.pdf" || response.Attachment.Size != "1742822" {
		t.Fatalf("attachment metadata missing: %+v", response.Attachment)
	}
	raw, err := json.Marshal(response)
	if err != nil {
		t.Fatalf("marshal response: %v", err)
	}
	if strings.Contains(string(raw), "object-key") || strings.Contains(string(raw), "secret-sha") {
		t.Fatalf("response leaks private attachment fields: %s", raw)
	}
	message.Attachment.Status = model.AttachmentStatusReady
	if ToMessageResponse(message).Attachment != nil {
		t.Fatal("未绑定附件不得出现在消息响应中")
	}
}

func TestToUserResponseDoesNotLeakSecrets(t *testing.T) {
	user := model.User{
		ID:           42,
		Username:     "alice",
		PasswordHash: "super-secret-password-hash",
		Nickname:     "Alice",
		Status:       model.UserStatusActive,
		CreatedAt:    sampleTime,
		UpdatedAt:    sampleTime,
	}
	raw, err := json.Marshal(ToUserResponse(user))
	if err != nil {
		t.Fatalf("marshal: %v", err)
	}
	body := string(raw)
	for _, forbidden := range []string{"password", "secret", "PasswordHash", "refresh"} {
		if strings.Contains(strings.ToLower(body), strings.ToLower(forbidden)) {
			t.Fatalf("response leaks %q: %s", forbidden, body)
		}
	}
}

func TestUserResponseJSONFieldNames(t *testing.T) {
	raw, err := json.Marshal(ToUserResponse(model.User{ID: 7, Username: "alice", CreatedAt: sampleTime, UpdatedAt: sampleTime}))
	if err != nil {
		t.Fatalf("marshal: %v", err)
	}
	var fields map[string]any
	if err := json.Unmarshal(raw, &fields); err != nil {
		t.Fatalf("unmarshal: %v", err)
	}
	for _, key := range []string{"id", "username", "nickname", "avatar_key", "status", "created_at", "updated_at"} {
		if _, ok := fields[key]; !ok {
			t.Fatalf("missing json field %q in %s", key, raw)
		}
	}
	if len(fields) != 7 {
		t.Fatalf("unexpected field count in %s", raw)
	}
	if _, ok := fields["id"].(string); !ok {
		t.Fatalf("id must be a JSON string, got %T", fields["id"])
	}
}

func TestToUserResponsesReturnsNonNilSlice(t *testing.T) {
	empty := ToUserResponses(nil)
	if empty == nil {
		t.Fatalf("nil input must produce a non-nil slice")
	}
	raw, err := json.Marshal(empty)
	if err != nil {
		t.Fatalf("marshal: %v", err)
	}
	if string(raw) != "[]" {
		t.Fatalf("empty list = %s, want []", raw)
	}

	list := ToUserResponses([]model.User{{ID: 1, Username: "a"}, {ID: 2, Username: "b"}})
	if len(list) != 2 || list[0].ID != "1" || list[1].ID != "2" {
		t.Fatalf("unexpected list: %+v", list)
	}
}

func TestToLoginResponse(t *testing.T) {
	if got := ToLoginResponse(nil); got != (dto.LoginResponse{}) {
		t.Fatalf("nil login result = %+v, want zero value", got)
	}
	result := &service.LoginResult{
		User:         &model.User{ID: 12, Username: "alice", PasswordHash: "hash-must-not-leak", CreatedAt: sampleTime, UpdatedAt: sampleTime},
		AccessToken:  "access-token",
		RefreshToken: "refresh-token",
		ExpiresAt:    sampleTime,
	}
	got := ToLoginResponse(result)
	if got.User.ID != "12" || got.AccessToken != "access-token" || got.RefreshToken != "refresh-token" {
		t.Fatalf("unexpected login response: %+v", got)
	}
	if got.ExpiresAt.Location() != time.UTC || !got.ExpiresAt.Equal(sampleTime) {
		t.Fatalf("expires_at = %v, want UTC %v", got.ExpiresAt, sampleTime.UTC())
	}

	raw, err := json.Marshal(got)
	if err != nil {
		t.Fatalf("marshal: %v", err)
	}
	body := string(raw)
	if strings.Contains(body, "hash-must-not-leak") || strings.Contains(body, "password") {
		t.Fatalf("login response leaks secrets: %s", body)
	}
	for _, key := range []string{`"user"`, `"access_token"`, `"refresh_token"`, `"expires_at"`} {
		if !strings.Contains(body, key) {
			t.Fatalf("login response missing %s: %s", key, body)
		}
	}
}

func TestToTokenResponse(t *testing.T) {
	if got := ToTokenResponse(nil); got != (dto.TokenResponse{}) {
		t.Fatalf("nil token pair = %+v, want zero value", got)
	}
	pair := &service.TokenPair{AccessToken: "a2", RefreshToken: "r2", ExpiresAt: sampleTime}
	got := ToTokenResponse(pair)
	if got.AccessToken != "a2" || got.RefreshToken != "r2" {
		t.Fatalf("unexpected token response: %+v", got)
	}
	if got.ExpiresAt.Location() != time.UTC || !got.ExpiresAt.Equal(sampleTime) {
		t.Fatalf("expires_at = %v, want UTC %v", got.ExpiresAt, sampleTime.UTC())
	}
	raw, err := json.Marshal(got)
	if err != nil {
		t.Fatalf("marshal: %v", err)
	}
	var fields map[string]any
	if err := json.Unmarshal(raw, &fields); err != nil {
		t.Fatalf("unmarshal: %v", err)
	}
	for _, key := range []string{"access_token", "refresh_token", "expires_at"} {
		if _, ok := fields[key]; !ok {
			t.Fatalf("missing json field %q in %s", key, raw)
		}
	}
	if len(fields) != 3 {
		t.Fatalf("unexpected field count in %s", raw)
	}
}
