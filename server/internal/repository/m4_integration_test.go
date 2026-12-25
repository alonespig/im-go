package repository_test

import (
	"context"
	"fmt"
	"sync"
	"testing"
	"time"

	"github.com/google/uuid"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
)

func TestOutboxClaimLeaseExclusivityAndCompareToken(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	ctx := context.Background()
	prefix := testPrefix()
	now := time.Now().UTC()
	users := repository.NewUserRepository(db)
	friends := repository.NewFriendRepository(db)
	conversations := repository.NewConversationRepository(db)
	messages := repository.NewMessageRepository(db)
	outbox := repository.NewOutboxRepository(db)
	tx := repository.NewTransactor(db)

	alice := testUser(prefix, "a", "Alice", model.UserStatusActive, now)
	bob := testUser(prefix, "b", "Bob", model.UserStatusActive, now)
	for _, user := range []*model.User{&alice, &bob} {
		if err := users.Create(ctx, user); err != nil {
			t.Fatalf("create user: %v", err)
		}
	}
	t.Cleanup(func() { cleanupM2Users(t, db, alice.ID, bob.ID) })
	friendService := service.NewFriendService(friends, users, tx)
	request, err := friendService.SendRequest(ctx, alice.ID, bob.ID, "")
	if err != nil {
		t.Fatalf("send friend request: %v", err)
	}
	if _, err := friendService.Respond(ctx, bob.ID, request.ID, "accept"); err != nil {
		t.Fatalf("accept friend request: %v", err)
	}
	conversation, err := service.NewConversationService(conversations, friends, users, tx).CreateDirect(ctx, alice.ID, bob.ID)
	if err != nil {
		t.Fatalf("create conversation: %v", err)
	}
	messageService := service.NewMessageService(messages, conversations, friends, tx)
	for i := 0; i < 3; i++ {
		if _, err := messageService.Send(ctx, alice.ID, service.MessageSendInput{
			ClientMsgID: uuid.NewString(), ConversationID: conversation.Conversation.ID,
			MsgType: model.MessageTypeText, Content: model.JSON(fmt.Sprintf(`{"text":"outbox %d"}`, i)),
		}); err != nil {
			t.Fatalf("send message: %v", err)
		}
	}

	claimAt := time.Now().UTC().Add(time.Second)
	var allClaims []repository.OutboxClaim
	var mu sync.Mutex
	var wg sync.WaitGroup
	// SKIP LOCKED 允许并发事务跳过正被占用的范围；未领取到的事件由下一轮扫描继续处理。
	for round := 0; round < 8 && len(allClaims) < 3; round++ {
		for i := 0; i < 3; i++ {
			wg.Add(1)
			go func() {
				defer wg.Done()
				claims, err := outbox.ClaimDue(ctx, claimAt, 30*time.Second, 1)
				if err != nil {
					t.Errorf("claim outbox: %v", err)
					return
				}
				mu.Lock()
				allClaims = append(allClaims, claims...)
				mu.Unlock()
			}()
		}
		wg.Wait()
	}
	if len(allClaims) != 3 {
		t.Fatalf("并发 Worker 必须各领取不同事件，总领取数=%d", len(allClaims))
	}
	seen := make(map[string]bool)
	for _, claim := range allClaims {
		if seen[claim.EventID] || claim.Attempts != 1 {
			t.Fatalf("领取重复或 attempts 不正确: %+v", claim)
		}
		seen[claim.EventID] = true
	}
	if extra, err := outbox.ClaimDue(ctx, claimAt, 30*time.Second, 10); err != nil || len(extra) != 0 {
		t.Fatalf("租约未到期不得重复领取: claims=%v err=%v", extra, err)
	}

	reclaimed, err := outbox.ClaimDue(ctx, claimAt.Add(31*time.Second), 30*time.Second, 10)
	if err != nil || len(reclaimed) != 3 {
		t.Fatalf("租约到期应可接管全部事件: count=%d err=%v", len(reclaimed), err)
	}
	target := reclaimed[0]
	if target.Attempts != 2 {
		t.Fatalf("租约接管后 attempts 应为 2，实际=%d", target.Attempts)
	}
	oldToken := ""
	for _, claim := range allClaims {
		if claim.EventID == target.EventID {
			oldToken = claim.ClaimToken
			break
		}
	}
	if updated, err := outbox.MarkPublished(ctx, target.EventID, oldToken, claimAt); err != nil || updated {
		t.Fatalf("旧 token 不得更新事件: updated=%v err=%v", updated, err)
	}
	if updated, err := outbox.MarkPublished(ctx, target.EventID, target.ClaimToken, claimAt); err != nil || !updated {
		t.Fatalf("新 token 应完成发布: updated=%v err=%v", updated, err)
	}

	remaining := reclaimed[1]
	retryAt := claimAt.Add(5 * time.Second)
	if updated, err := outbox.MarkRetry(ctx, remaining.EventID, remaining.ClaimToken, retryAt, false); err != nil || !updated {
		t.Fatalf("应按 token 释放为待重试: updated=%v err=%v", updated, err)
	}
	dueRetry, err := outbox.ClaimDue(ctx, retryAt.Add(time.Second), 30*time.Second, 10)
	if err != nil || len(dueRetry) != 1 || dueRetry[0].EventID != remaining.EventID || dueRetry[0].Attempts != 3 {
		t.Fatalf("到期重试应可再次领取且 attempts=3: claims=%+v err=%v", dueRetry, err)
	}

	var published model.MessageOutbox
	if err := db.Where("event_id = ?", target.EventID).Take(&published).Error; err != nil {
		t.Fatalf("load published outbox: %v", err)
	}
	if published.Status != model.OutboxStatusPublished || published.PublishedAt == nil || published.ClaimToken != nil || published.LeaseUntil != nil {
		t.Fatalf("发布后 Outbox 字段未清理: %+v", published)
	}
}
