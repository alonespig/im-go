#pragma once

#include "protocol/Types.h"

#include <QObject>

class LocalStore;
class SessionManager;
class WsClient;
class HttpClient;

class ChatController final : public QObject {
    Q_OBJECT

public:
    ChatController(WsClient *socket, HttpClient *http, LocalStore *store, SessionManager *session, QObject *parent = nullptr);

    void connectRealtime();
    void disconnectRealtime();
    void sendText(const QString &conversationId, const QString &text);
    void sendFile(const QString &conversationId, const QString &localFilePath);
    void retryMessage(const ChatMessage &message);
    void resendPending();
    void downloadAttachment(const QString &attachmentId, const QString &destinationPath);

signals:
    void realtimeStatusChanged(const QString &status);
    void localMessageCreated(const ChatMessage &message);
    void messageAccepted(const QString &clientMsgId, const QString &messageId, const QString &seq);
    void messageReceived(const ChatMessage &message);
    void sendFailed(const QString &clientMsgId, const QString &message, bool retryable);
    void uploadProgress(const QString &clientMsgId, int percent);
    void uploadFailed(const QString &clientMsgId, const QString &message);
    void downloadProgress(const QString &attachmentId, qint64 received, qint64 total);
    void downloadFinished(const QString &attachmentId, const QString &localPath);
    void downloadFailed(const QString &attachmentId, const QString &message);

private:
    WsClient *m_socket;
    HttpClient *m_http;
    LocalStore *m_store;
    SessionManager *m_session;
};
