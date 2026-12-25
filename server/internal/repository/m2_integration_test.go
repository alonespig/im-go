package repository_test

import (
	"context"
	"errors"
	"sync"
	"testing"
	"time"

	"gorm.io/gorm"

	"goim/internal/model"
	"goim/internal/repository"
	"goim/internal/service"
	"goim/pkg/errcode"
)

func TestFriendAndDirectConversationTransactions(t *testing.T) {
	db := openTestDB(t)
	applySchema(t, db)
	ctx := context.Background()
	prefix := testPrefix()
	now := time.Now().UTC()
	users := repository.NewUserRepository(db)
	friends := repository.NewFriendRepository(db)
	conversations := repository.NewConversationRepository(db)
	tx := repository.NewTransactor(db)

	alice := testUser(prefix, "a", "Alice", model.UserStatusActive, now)
	bob := testUser(prefix, "b", "Bob", model.UserStatusActive, now)
	if err := users.Create(ctx, &alice); err != nil {
		t.Fatalf("create alice: %v", err)
	}
	if err := users.Create(ctx, &bob); err != nil {
		t.Fatalf("create bob: %v", err)
	}
	t.Cleanup(func() { cleanupM2Users(t, db, alice.ID, bob.ID) })

	friendService := service.NewFriendService(friends, users, tx)
	request, err := friendService.SendRequest(ctx, alice.ID, bob.ID, "集成测试")
	if err != nil {
		t.Fatalf("send friend request: %v", err)
	}
	if _, err := friendService.SendRequest(ctx, bob.ID, alice.ID, "重复"); !errors.Is(err, errcode.ErrFriendRequestExists) {
		t.Fatalf("反向重复申请应冲突，实际: %v", err)
	}
	// 两个并发处理请求竞争同一行，只有一个可成功，另一个必须看到已处理状态。
	results := make(chan error, 2)
	var wg sync.WaitGroup
	for range 2 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			_, respondErr := friendService.Respond(ctx, bob.ID, request.ID, "accept")
			results <- respondErr
		}()
	}
	wg.Wait()
	close(results)
	successes := 0
	handled := 0
	for err := range results {
		switch {
		case err == nil:
			successes++
		case errors.Is(err, errcode.ErrFriendRequestHandled):
			handled++
		default:
			t.Fatalf("unexpected respond error: %v", err)
		}
	}
	if successes != 1 || handled != 1 {
		t.Fatalf("并发处理结果应为 1 成功 1 已处理，实际 success=%d handled=%d", successes, handled)
	}

	conversationService := service.NewConversationService(conversations, friends, users, tx)
	ids := make(chan uint64, 2)
	errs := make(chan error, 2)
	for _, pair := range [][2]uint64{{alice.ID, bob.ID}, {bob.ID, alice.ID}} {
		wg.Add(1)
		go func(a, b uint64) {
			defer wg.Done()
			result, createErr := conversationService.CreateDirect(ctx, a, b)
			if createErr != nil {
				errs <- createErr
				return
			}
			ids <- result.Conversation.ID
		}(pair[0], pair[1])
	}
	wg.Wait()
	close(ids)
	close(errs)
	for err := range errs {
		t.Fatalf("并发创建单聊失败: %v", err)
	}
	var firstID uint64
	for id := range ids {
		if firstID == 0 {
			firstID = id
		} else if id != firstID {
			t.Fatalf("同一好友对返回不同会话: %d != %d", firstID, id)
		}
	}
	var conversationCount, memberCount int64
	if err := db.Table("direct_pairs").
		Where("user_low_id = ? AND user_high_id = ?", min(alice.ID, bob.ID), max(alice.ID, bob.ID)).
		Count(&conversationCount).Error; err != nil {
		t.Fatalf("count direct pairs: %v", err)
	}
	if err := db.Table("conversation_members").Where("conversation_id = ?", firstID).Count(&memberCount).Error; err != nil {
		t.Fatalf("count members: %v", err)
	}
	if conversationCount != 1 || memberCount != 2 {
		t.Fatalf("单聊必须唯一且有两名成员，pairs=%d members=%d", conversationCount, memberCount)
	}
}

func cleanupM2Users(t *testing.T, db *gorm.DB, userIDs ...uint64) {
	t.Helper()
	if len(userIDs) < 2 {
		return
	}
	var conversationIDs []uint64
	if err := db.Table("direct_pairs").
		Where("user_low_id IN ? OR user_high_id IN ?", userIDs, userIDs).
		Pluck("conversation_id", &conversationIDs).Error; err != nil {
		t.Errorf("cleanup: 查询会话失败: %v", err)
	}
	var memberConversationIDs []uint64
	if err := db.Table("conversation_members").
		Where("user_id IN ?", userIDs).
		Distinct("conversation_id").
		Pluck("conversation_id", &memberConversationIDs).Error; err != nil {
		t.Errorf("cleanup: 查询成员会话失败: %v", err)
	}
	seenConversation := make(map[uint64]bool, len(conversationIDs))
	for _, id := range conversationIDs {
		seenConversation[id] = true
	}
	for _, id := range memberConversationIDs {
		if !seenConversation[id] {
			seenConversation[id] = true
			conversationIDs = append(conversationIDs, id)
		}
	}
	if len(conversationIDs) > 0 {
		if err := db.Exec("DELETE FROM message_outbox WHERE conversation_id IN ?", conversationIDs).Error; err != nil {
			t.Errorf("cleanup: 删除 Outbox 失败: %v", err)
		}
		if err := db.Exec("DELETE FROM attachments WHERE message_id IN (SELECT id FROM messages WHERE conversation_id IN ?)", conversationIDs).Error; err != nil {
			t.Errorf("cleanup: 删除附件失败: %v", err)
		}
		if err := db.Exec("DELETE FROM messages WHERE conversation_id IN ?", conversationIDs).Error; err != nil {
			t.Errorf("cleanup: 删除消息失败: %v", err)
		}
		if err := db.Exec("DELETE FROM conversation_members WHERE conversation_id IN ?", conversationIDs).Error; err != nil {
			t.Errorf("cleanup: 删除成员失败: %v", err)
		}
		if err := db.Exec("DELETE FROM direct_pairs WHERE conversation_id IN ?", conversationIDs).Error; err != nil {
			t.Errorf("cleanup: 删除单聊映射失败: %v", err)
		}
		if err := db.Exec("DELETE FROM conversations WHERE id IN ?", conversationIDs).Error; err != nil {
			t.Errorf("cleanup: 删除会话失败: %v", err)
		}
	}
	if err := db.Exec("DELETE FROM friend_requests WHERE requester_id IN ? OR target_id IN ?", userIDs, userIDs).Error; err != nil {
		t.Errorf("cleanup: 删除好友申请失败: %v", err)
	}
	if err := db.Exec("DELETE FROM friendships WHERE user_low_id IN ? OR user_high_id IN ?", userIDs, userIDs).Error; err != nil {
		t.Errorf("cleanup: 删除好友关系失败: %v", err)
	}
	if err := db.Exec("DELETE FROM user_sessions WHERE user_id IN ?", userIDs).Error; err != nil {
		t.Errorf("cleanup: 删除会话令牌失败: %v", err)
	}
	if err := db.Exec("DELETE FROM users WHERE id IN ?", userIDs).Error; err != nil {
		t.Errorf("cleanup: 删除测试用户失败: %v", err)
	}
}
