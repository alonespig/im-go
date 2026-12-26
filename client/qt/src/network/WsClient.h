#pragma once

#include "protocol/Types.h"

#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QWebSocket>

class WsClient final : public QObject {
    Q_OBJECT

public:
    explicit WsClient(const QUrl &httpBaseUrl, QObject *parent = nullptr);

    void connectWithToken(const QString &accessToken);
    void disconnectFromServer();
    bool isReady() const;
    void sendText(const QString &conversationId, const QString &clientMsgId, const QString &text);
    void sendAttachment(const QString &conversationId, const QString &clientMsgId,
                        MessageKind kind, const QString &attachmentId);
    void sendDelivered(const QString &conversationId, const QString &throughSeq);
    void sendRead(const QString &conversationId, const QString &throughSeq);

signals:
    void ready(const QString &nodeId, const QString &connId);
    void connectionStatusChanged(const QString &status);
    void messageAccepted(const QString &clientMsgId, const QString &messageId, const QString &seq);
    void messagePushed(const ChatMessage &message);
    void serverError(const QString &requestId, int code, const QString &message, bool retryable);
    void receiptChanged(const QString &conversationId, const QString &userId,
                        const QString &deliveredSeq, const QString &readSeq);
    void transportError(const QString &message);
    void authenticationRequired(const QString &message);

private:
    void openSocket();
    void handleText(const QString &payload);
    void scheduleReconnect();
    void sendAck(const QString &type, const QString &conversationId, const QString &throughSeq);

    QUrl m_endpoint;
    QWebSocket m_socket;
    QTimer m_reconnectTimer;
    QString m_accessToken;
    bool m_ready = false;
    bool m_manualDisconnect = false;
    int m_reconnectAttempt = 0;
};
