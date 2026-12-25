#pragma once

#include "protocol/Types.h"

#include <QObject>

class LocalStore;
class SessionManager;
class WsClient;

class ChatController final : public QObject {
    Q_OBJECT

public:
    ChatController(WsClient *socket, LocalStore *store, SessionManager *session, QObject *parent = nullptr);

    void connectRealtime();
    void disconnectRealtime();
    void sendText(const QString &conversationId, const QString &text);

signals:
    void realtimeStatusChanged(const QString &status);
    void localMessageCreated(const ChatMessage &message);
    void messageAccepted(const QString &clientMsgId, const QString &messageId, const QString &seq);
    void messageReceived(const ChatMessage &message);
    void sendFailed(const QString &clientMsgId, const QString &message, bool retryable);

private:
    WsClient *m_socket;
    LocalStore *m_store;
    SessionManager *m_session;
};
