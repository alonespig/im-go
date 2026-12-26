#include "controllers/ChatController.h"

#include "managers/SessionManager.h"
#include "network/WsClient.h"
#include "network/HttpClient.h"
#include "storage/LocalStore.h"

#include <QDateTime>
#include <QFileInfo>
#include <QUuid>

namespace {
bool supportedImageMime(const QString &mime)
{
    const QString normalized = mime.trimmed().toLower();
    return normalized == QStringLiteral("image/png")
        || normalized == QStringLiteral("image/jpeg")
        || normalized == QStringLiteral("image/gif")
        || normalized == QStringLiteral("image/webp");
}
}

ChatController::ChatController(WsClient *socket, HttpClient *http, LocalStore *store, SessionManager *session, QObject *parent)
    : QObject(parent)
    , m_socket(socket)
    , m_http(http)
    , m_store(store)
    , m_session(session)
{
    connect(m_socket, &WsClient::connectionStatusChanged, this, &ChatController::realtimeStatusChanged);
    connect(m_socket, &WsClient::messageAccepted, this,
            [this](const QString &clientMsgId, const QString &messageId, const QString &seq) {
                if (!m_session->isAuthenticated())
                    return;
                const QString senderId = m_session->tokens().user.id;
                QString error;
                if (!m_store->markMessageAccepted(clientMsgId, messageId, seq, &error)) {
                    emit sendFailed(senderId, clientMsgId,
                                    QStringLiteral("本地保存服务端确认失败：%1").arg(error), true);
                    return;
                }
                emit messageAccepted(senderId, clientMsgId, messageId, seq);
            });
    connect(m_socket, &WsClient::messagePushed, this, [this](const ChatMessage &message) {
        QString error;
        bool inserted = false;
        if (!m_store->saveIncomingMessage(message, &error, true, &inserted)) {
            emit realtimeStatusChanged(QStringLiteral("消息落盘失败：%1").arg(error));
            return;
        }
        emit messageReceived(message, inserted);
    });
    connect(m_socket, &WsClient::serverError, this,
            [this](const QString &requestId, int, const QString &message, bool retryable) {
                if (requestId.isEmpty() || !m_session->isAuthenticated())
                    return;
                const QString senderId = m_session->tokens().user.id;
                QString ignored;
                m_store->markMessageFailed(requestId, !retryable, &ignored);
                emit sendFailed(senderId, requestId, message, retryable);
            });
    connect(m_socket, &WsClient::transportError, this, [this](const QString &message) {
        emit realtimeStatusChanged(message);
    });
    connect(m_socket, &WsClient::receiptChanged, this, &ChatController::receiptChanged);
    connect(m_session, &SessionManager::sessionChanged, this, [this]() {
        const QString nextAccount = m_session->isAuthenticated()
            ? m_session->tokens().user.id
            : QString();
        if (nextAccount != m_accountId) {
            m_accountId = nextAccount;
            ++m_accountGeneration;
        }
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
        emit sendFailed(message.senderId, message.clientMsgId,
                        QStringLiteral("消息未能保存到本机：%1").arg(error), true);
        return;
    }
    emit localMessageCreated(message);
    m_socket->sendText(conversationId, message.clientMsgId, text);
}

void ChatController::sendFile(const QString &conversationId, const QString &localFilePath)
{
    if (!m_session->isAuthenticated() || !m_store->isOpen())
        return;
    const QFileInfo info(localFilePath);
    if (!info.exists() || !info.isFile()) {
        emit uploadFailed(QString(), QStringLiteral("文件不存在"));
        return;
    }
    const QString clientMsgId = QUuid::createUuid().toString(QUuid::WithoutBraces).toLower();
    const quint64 generation = m_accountGeneration;
    emit uploadProgress(clientMsgId, 0);
    m_http->uploadFile(QStringLiteral("/api/v1/files/upload"), localFilePath,
        [this, clientMsgId, generation](qint64 received, qint64 total) {
            if (!generationMatches(generation))
                return;
            emit uploadProgress(clientMsgId, total > 0 ? static_cast<int>(received * 100 / total) : 0);
        },
        [this, clientMsgId, conversationId, localFilePath, info, generation](const QJsonObject &attachment) {
            if (!generationMatches(generation))
                return;
            ChatMessage message;
            message.clientMsgId = clientMsgId;
            message.conversationId = conversationId;
            message.senderId = m_session->tokens().user.id;
            message.createdAt = QDateTime::currentDateTimeUtc();
            message.state = MessageState::Pending;
            message.mime = attachment.value(QStringLiteral("mime")).toString();
            message.kind = supportedImageMime(message.mime) ? MessageKind::Image : MessageKind::File;
            message.attachmentId = attachment.value(QStringLiteral("id")).toString();
            message.fileName = attachment.value(QStringLiteral("file_name")).toString();
            message.fileSize = attachment.value(QStringLiteral("size_bytes")).toString().toLongLong();
            message.attachmentMetadataReady = true;
            message.localPath = localFilePath;
            QString error;
            if (!m_store->savePendingMessage(message, &error)) {
                emit uploadFailed(clientMsgId, QStringLiteral("附件已上传，但写入本地缓存失败：%1").arg(error));
                return;
            }
            emit localMessageCreated(message);
            emit uploadProgress(clientMsgId, 100);
            m_socket->sendAttachment(conversationId, clientMsgId, message.kind, message.attachmentId);
        },
        [this, clientMsgId, generation](int, const QString &message) {
            if (!generationMatches(generation))
                return;
            emit uploadFailed(clientMsgId, message);
        });
}

void ChatController::retryMessage(const ChatMessage &message)
{
    if (!parseDecimalId(message.conversationId) || message.clientMsgId.isEmpty())
        return;
    QString error;
    if (!m_store->markMessagePending(message.clientMsgId, &error)) {
        emit sendFailed(message.senderId, message.clientMsgId, error, true);
        return;
    }
    if (message.kind == MessageKind::Text)
        m_socket->sendText(message.conversationId, message.clientMsgId, message.text);
    else
        m_socket->sendAttachment(message.conversationId, message.clientMsgId, message.kind, message.attachmentId);
}

void ChatController::resendPending()
{
    if (!m_socket->isReady())
        return;
    for (const ChatMessage &message : m_store->pendingMessages()) {
        if (message.kind == MessageKind::Text)
            m_socket->sendText(message.conversationId, message.clientMsgId, message.text);
        else if (!message.attachmentId.isEmpty())
            m_socket->sendAttachment(message.conversationId, message.clientMsgId, message.kind, message.attachmentId);
    }
}

void ChatController::downloadAttachment(const QString &attachmentId, const QString &destinationPath)
{
    if (!parseDecimalId(attachmentId) || destinationPath.isEmpty())
        return;
    const quint64 generation = m_accountGeneration;
    m_http->downloadFile(QStringLiteral("/api/v1/files/%1/download").arg(attachmentId), destinationPath,
        [this, attachmentId, generation](qint64 received, qint64 total) {
            if (!generationMatches(generation))
                return;
            emit downloadProgress(attachmentId, received, total);
        },
        [this, attachmentId, generation](const QString &path) {
            if (!generationMatches(generation))
                return;
            QString error;
            if (!m_store->saveAttachmentLocalPath(attachmentId, path, &error)) {
                emit downloadFailed(attachmentId, QStringLiteral("文件已保存，但本地缓存记录失败：%1").arg(error));
                return;
            }
            emit downloadFinished(attachmentId, path);
        },
        [this, attachmentId, generation](int, const QString &message) {
            if (!generationMatches(generation))
                return;
            emit downloadFailed(attachmentId, message);
        });
}

bool ChatController::generationMatches(quint64 generation) const
{
    return generation == m_accountGeneration && m_session->isAuthenticated() && m_store->isOpen();
}
