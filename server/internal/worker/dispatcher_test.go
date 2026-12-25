package worker

import (
	"context"
	"errors"
	"testing"

	redisstore "goim/internal/infrastructure/redis"
	"goim/internal/model"
)

type fakeLookup struct {
	message    *model.Message
	recipients []uint64
	err        error
}

func (l fakeLookup) GetForDispatch(context.Context, uint64) (*model.Message, []uint64, error) {
	return l.message, l.recipients, l.err
}

type fakeRoutes struct {
	routes map[string]*redisstore.Route
	err    error
}

func (r fakeRoutes) GetRoute(_ context.Context, userID string) (*redisstore.Route, error) {
	return r.routes[userID], r.err
}

type fakeNotifier struct {
	notifications []redisstore.Notification
	nodes         []string
}

func (n *fakeNotifier) PublishNotification(_ context.Context, nodeID string, notification redisstore.Notification) error {
	n.nodes = append(n.nodes, nodeID)
	n.notifications = append(n.notifications, notification)
	return nil
}

func TestDispatcherRoutesOnlyOnlineAuthoritativeRecipients(t *testing.T) {
	lookup := fakeLookup{
		message:    &model.Message{ID: 10, ConversationID: 7, Seq: 3},
		recipients: []uint64{1, 2, 3},
	}
	routes := fakeRoutes{routes: map[string]*redisstore.Route{
		"1": {NodeID: "node-01", ConnID: "c1"},
		"2": nil,
		"3": {NodeID: "node-02", ConnID: "c3"},
	}}
	notifier := &fakeNotifier{}
	dispatcher := NewDispatcher(lookup, routes, notifier)
	event := []byte(`{"version":1,"event_id":"evt-1","event_type":"message.created","message_id":"10","conversation_id":"7","seq":"3","created_at":"2026-12-26T00:00:00Z"}`)
	if err := dispatcher.Handle(context.Background(), []byte("7"), event); err != nil {
		t.Fatalf("handle: %v", err)
	}
	if len(notifier.notifications) != 2 || notifier.nodes[0] != "node-01" || notifier.nodes[1] != "node-02" {
		t.Fatalf("在线用户路由不正确: nodes=%v notifications=%v", notifier.nodes, notifier.notifications)
	}
}

func TestDispatcherRetriesTransientAndIgnoresMalformed(t *testing.T) {
	transient := errors.New("redis unavailable")
	dispatcher := NewDispatcher(
		fakeLookup{message: &model.Message{ID: 10, ConversationID: 7, Seq: 3}, recipients: []uint64{1}},
		fakeRoutes{err: transient},
		&fakeNotifier{},
	)
	event := []byte(`{"version":1,"event_id":"evt-1","event_type":"message.created","message_id":"10","conversation_id":"7","seq":"3","created_at":"2026-12-26T00:00:00Z"}`)
	if err := dispatcher.Handle(context.Background(), nil, event); !errors.Is(err, transient) {
		t.Fatalf("临时路由错误必须返回以便重试，实际=%v", err)
	}
	if err := dispatcher.Handle(context.Background(), nil, []byte(`not-json`)); err != nil {
		t.Fatalf("永久格式错误记录后应允许提交 offset，实际=%v", err)
	}
}
