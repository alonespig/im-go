#include "controllers/ChatController.h"

#include "managers/SessionManager.h"
#include "network/WsClient.h"
#include "storage/LocalStore.h"

#include <QDateTime>
#include <QUuid>

ChatController::ChatController(WsClient *socket, LocalStore *store, SessionManager *session, QObject *parent)
    : QObject(parent)
    , m_socket(socket)
    , m_store(store)
    , m_session(session)
{
    connect(m_socket, &WsClient::connectionStatusChanged, this, &ChatController::realtimeStatusChanged);
    connect(m_socket, &WsClient::messageAccepted, this,
            [this](const QString &clientMsgId, const QString &messageId, const QString &seq) {
                QString error;
                if (!m_store->markMessageAccepted(clientMsgId, messageId, seq, &error)) {
                    emit sendFailed(clientMsgId, QStringLiteral("本地保存服务端确认失败：%1").arg(error), true);
                    return;
                }
                emit messageAccepted(clientMsgId, messageId, seq);
            });
    connect(m_socket, &WsClient::messagePushed, this, [this](const ChatMessage &message) {
        QString error;
        if (!m_store->saveIncomingMessage(message, &error)) {
            emit realtimeStatusChanged(QStringLiteral("消息落盘失败：%1").arg(error));
            return;
        }
        emit messageReceived(message);
    });
    connect(m_socket, &WsClient::serverError, this,
            [this](const QString &requestId, int, const QString &message, bool retryable) {
                if (requestId.isEmpty())
                    return;
                QString ignored;
                m_store->markMessageFailed(requestId, &ignored);
                emit sendFailed(requestId, message, retryable);
            });
    connect(m_socket, &WsClient::transportError, this, [this](const QString &message) {
        emit realtimeStatusChanged(message);
    });
}

void ChatController::connectRealtime()
{
    if (!m_session->isAuthenticated()) {
        emit realtimeStatusChanged(QStringLiteral("尚未登录"));
        return;
    }
    m_socket->connectWithToken(m_session->tokens().accessToken);
}

void ChatController::disconnectRealtime()
{
    m_socket->disconnectFromServer();
}

void ChatController::sendText(const QString &conversationId, const QString &text)
{
    if (!m_session->isAuthenticated() || !m_store->isOpen() || text.trimmed().isEmpty())
        return;
    ChatMessage message;
    message.clientMsgId = QUuid::createUuid().toString(QUuid::WithoutBraces).toLower();
    message.conversationId = conversationId;
    message.senderId = m_session->tokens().user.id;
    message.text = text;
    message.createdAt = QDateTime::currentDateTimeUtc();
    message.state = MessageState::Pending;
    QString error;
    if (!m_store->savePendingMessage(message, &error)) {
        emit sendFailed(message.clientMsgId, QStringLiteral("消息未能保存到本机：%1").arg(error), true);
        return;
    }
    emit localMessageCreated(message);
    m_socket->sendText(conversationId, message.clientMsgId, text);
}
