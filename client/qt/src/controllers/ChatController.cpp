#include "controllers/ChatController.h"

#include "managers/SessionManager.h"
#include "network/HttpClient.h"
#include "network/WsClient.h"
#include "protocol/FileNames.h"
#include "storage/LocalStore.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QNetworkReply>
#include <QStandardPaths>
#include <QUuid>

namespace {
constexpr qint64 kMaxImageBytes = 10 * 1024 * 1024;
constexpr qint64 kMaxFileBytes = 20 * 1024 * 1024;

bool supportedImageMime(const QString &mime)
{
    const QString normalized = mime.trimmed().toLower();
    return normalized == QStringLiteral("image/png")
        || normalized == QStringLiteral("image/jpeg")
        || normalized == QStringLiteral("image/gif")
        || normalized == QStringLiteral("image/webp");
}

QString previewCachePath(const QString &userId, const QString &attachmentId,
                         const QString &fileName)
{
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/accounts/%1/attachments").arg(userId);
    QDir().mkpath(directory);
    return QDir(directory).filePath(
        QStringLiteral("%1-%2").arg(attachmentId, safeDownloadFileName(fileName, attachmentId)));
}
}

ChatController::ChatController(WsClient *socket, HttpClient *http, LocalStore *store,
                               SessionManager *session, QObject *parent)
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
        if (nextAccount == m_accountId)
            return;
        ++m_accountGeneration;
        m_accountId = nextAccount;
        abortAllTransfers();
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
    abortAllTransfers();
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
    if (!info.exists() || !info.isFile() || !info.isReadable()) {
        emit uploadFailed(QString(), QStringLiteral("文件不存在或无法读取"));
        return;
    }
    if (info.size() <= 0) {
        emit uploadFailed(QString(), QStringLiteral("不能发送空文件"));
        return;
    }
    const QMimeType detected = QMimeDatabase().mimeTypeForFile(info, QMimeDatabase::MatchContent);
    const bool image = supportedImageMime(detected.name());
    if (info.size() > (image ? kMaxImageBytes : kMaxFileBytes)) {
        emit uploadFailed(QString(), image ? QStringLiteral("图片不能超过 10 MiB")
                                          : QStringLiteral("文件不能超过 20 MiB"));
        return;
    }

    const QString clientMsgId = QUuid::createUuid().toString(QUuid::WithoutBraces).toLower();
    ChatMessage preview;
    preview.clientMsgId = clientMsgId;
    preview.conversationId = conversationId;
    preview.senderId = m_session->tokens().user.id;
    preview.createdAt = QDateTime::currentDateTimeUtc();
    preview.state = MessageState::Pending;
    preview.kind = image ? MessageKind::Image : MessageKind::File;
    preview.fileName = info.fileName();
    preview.mime = detected.name();
    preview.fileSize = info.size();
    preview.localPath = localFilePath;
    preview.transferDirection = TransferDirection::Upload;
    preview.progress = 0;
    emit uploadStarting(preview);
    const PendingUpload task{conversationId, localFilePath, clientMsgId};
    m_uploadQueue.enqueue(task);
    processUploadQueue();
}

void ChatController::processUploadQueue()
{
    while (m_uploads.size() < kMaxConcurrentTransfers && !m_uploadQueue.isEmpty())
        startUpload(m_uploadQueue.dequeue());
}

void ChatController::startUpload(const PendingUpload &task)
{
    if (!generationMatches(m_accountGeneration) || m_uploads.contains(task.clientMsgId))
        return;
    m_cancelledUploads.remove(task.clientMsgId);
    const quint64 generation = m_accountGeneration;
    const QFileInfo info(task.localPath);
    const QString mime = QMimeDatabase().mimeTypeForFile(info, QMimeDatabase::MatchContent).name();
    QPointer<QNetworkReply> reply = m_http->uploadFile(QStringLiteral("/api/v1/files/upload"), task.localPath,
        [this, clientMsgId = task.clientMsgId, generation](qint64 received, qint64 total) {
            if (!generationMatches(generation) || !m_uploads.contains(clientMsgId))
                return;
            emit uploadProgress(clientMsgId, total > 0 ? static_cast<int>(received * 100 / total) : 0);
        },
        [this, task, mime, generation](const QJsonObject &attachment) {
            if (!generationMatches(generation))
                return;
            if (m_cancelledUploads.remove(task.clientMsgId))
                return;
            m_uploads.remove(task.clientMsgId);
            ChatMessage message;
            message.clientMsgId = task.clientMsgId;
            message.conversationId = task.conversationId;
            message.senderId = m_session->tokens().user.id;
            message.createdAt = QDateTime::currentDateTimeUtc();
            message.state = MessageState::Pending;
            message.mime = attachment.value(QStringLiteral("mime")).toString();
            message.kind = supportedImageMime(message.mime) ? MessageKind::Image : MessageKind::File;
            message.attachmentId = attachment.value(QStringLiteral("id")).toString();
            message.fileName = attachment.value(QStringLiteral("file_name")).toString();
            message.fileSize = attachment.value(QStringLiteral("size_bytes")).toString().toLongLong();
            message.attachmentMetadataReady = true;
            message.localPath = task.localPath;
            message.progress = -1;
            message.transferDirection = TransferDirection::None;
            QString error;
            if (!m_store->savePendingMessage(message, &error)) {
                emit uploadFailed(task.clientMsgId,
                                  QStringLiteral("附件已上传，但写入本地缓存失败：%1").arg(error));
                processUploadQueue();
                return;
            }
            emit localMessageCreated(message);
            emit uploadProgress(task.clientMsgId, 100);
            m_socket->sendAttachment(task.conversationId, task.clientMsgId, message.kind, message.attachmentId);
            processUploadQueue();
        },
        [this, task, generation](int, const QString &message) {
            if (!generationMatches(generation))
                return;
            if (m_cancelledUploads.remove(task.clientMsgId))
                return;
            m_uploads.remove(task.clientMsgId);
            emit uploadFailed(task.clientMsgId, message);
            processUploadQueue();
        });
    if (reply)
        m_uploads.insert(task.clientMsgId, reply);
}

void ChatController::retryMessage(const ChatMessage &message)
{
    if (!parseDecimalId(message.conversationId) || message.clientMsgId.isEmpty())
        return;
    QString error;
    if (!m_store->markMessagePending(message.clientMsgId, &error)) {
        if (message.kind != MessageKind::Text && message.attachmentId.isEmpty()
            && !message.localPath.isEmpty()) {
            if (m_uploads.contains(message.clientMsgId))
                return;
            for (const PendingUpload &queued : m_uploadQueue) {
                if (queued.clientMsgId == message.clientMsgId)
                    return;
            }
            PendingUpload task{message.conversationId, message.localPath, message.clientMsgId};
            m_uploadQueue.enqueue(task);
            processUploadQueue();
            return;
        }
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
    if (m_downloads.contains(attachmentId))
        return;
    for (const PendingDownload &queued : m_downloadQueue) {
        if (queued.attachmentId == attachmentId)
            return;
    }
    m_downloadQueue.enqueue(PendingDownload{attachmentId, destinationPath});
    processDownloadQueue();
}

void ChatController::cacheAttachmentForPreview(const QString &attachmentId, const QString &fileName)
{
    if (!m_session->isAuthenticated() || !parseDecimalId(attachmentId))
        return;
    if (m_downloads.contains(attachmentId))
        return;
    for (const PendingDownload &queued : m_downloadQueue) {
        if (queued.attachmentId == attachmentId)
            return;
    }
    const PendingDownload task{
        attachmentId,
        previewCachePath(m_session->tokens().user.id, attachmentId, fileName),
    };
    if (QFileInfo::exists(task.destinationPath)) {
        emit downloadFinished(attachmentId, task.destinationPath);
        return;
    }
    m_downloadQueue.enqueue(task);
    processDownloadQueue();
}

QString ChatController::cachedThumbnailPath(const QString &attachmentId) const
{
    if (!parseDecimalId(attachmentId) || !m_session->isAuthenticated())
        return {};
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/accounts/%1/thumbnails").arg(m_session->tokens().user.id);
    return QDir(directory).filePath(QStringLiteral("%1.png").arg(attachmentId));
}

void ChatController::processDownloadQueue()
{
    while (m_downloads.size() < kMaxConcurrentTransfers && !m_downloadQueue.isEmpty())
        startDownload(m_downloadQueue.dequeue());
}

void ChatController::startDownload(const PendingDownload &task)
{
    if (!generationMatches(m_accountGeneration) || m_downloads.contains(task.attachmentId))
        return;
    QDir().mkpath(QFileInfo(task.destinationPath).absolutePath());
    m_cancelledDownloads.remove(task.attachmentId);
    const quint64 generation = m_accountGeneration;
    emit downloadProgress(task.attachmentId, 0, 0);
    QPointer<QNetworkReply> reply = m_http->downloadFile(
        QStringLiteral("/api/v1/files/%1/download").arg(task.attachmentId), task.destinationPath,
        [this, attachmentId = task.attachmentId, generation](qint64 received, qint64 total) {
            if (!generationMatches(generation) || !m_downloads.contains(attachmentId))
                return;
            emit downloadProgress(attachmentId, received, total);
        },
        [this, attachmentId = task.attachmentId, generation](const QString &path) {
            if (!generationMatches(generation))
                return;
            if (m_cancelledDownloads.remove(attachmentId))
                return;
            m_downloads.remove(attachmentId);
            QString error;
            if (!m_store->saveAttachmentLocalPath(attachmentId, path, &error)) {
                emit downloadFailed(attachmentId,
                                    QStringLiteral("文件已保存，但本地缓存记录失败：%1").arg(error));
            } else {
                emit downloadFinished(attachmentId, path);
            }
            processDownloadQueue();
        },
        [this, attachmentId = task.attachmentId, generation](int, const QString &message) {
            if (!generationMatches(generation))
                return;
            if (m_cancelledDownloads.remove(attachmentId))
                return;
            m_downloads.remove(attachmentId);
            emit downloadFailed(attachmentId, message);
            processDownloadQueue();
        });
    if (reply)
        m_downloads.insert(task.attachmentId, reply);
}

void ChatController::cancelUpload(const QString &clientMsgId)
{
    if (clientMsgId.isEmpty())
        return;
    for (auto iterator = m_uploadQueue.begin(); iterator != m_uploadQueue.end();) {
        if (iterator->clientMsgId == clientMsgId)
            iterator = m_uploadQueue.erase(iterator);
        else
            ++iterator;
    }
    m_cancelledUploads.insert(clientMsgId);
    if (m_uploads.contains(clientMsgId) && m_uploads.value(clientMsgId))
        m_uploads.value(clientMsgId)->abort();
    m_uploads.remove(clientMsgId);
    emit uploadFailed(clientMsgId, QStringLiteral("上传已取消"));
    processUploadQueue();
}

void ChatController::cancelDownload(const QString &attachmentId)
{
    if (attachmentId.isEmpty())
        return;
    for (auto iterator = m_downloadQueue.begin(); iterator != m_downloadQueue.end();) {
        if (iterator->attachmentId == attachmentId)
            iterator = m_downloadQueue.erase(iterator);
        else
            ++iterator;
    }
    m_cancelledDownloads.insert(attachmentId);
    if (m_downloads.contains(attachmentId) && m_downloads.value(attachmentId))
        m_downloads.value(attachmentId)->abort();
    m_downloads.remove(attachmentId);
    emit downloadFailed(attachmentId, QStringLiteral("下载已取消"));
    processDownloadQueue();
}

void ChatController::abortAllTransfers()
{
    for (const QPointer<QNetworkReply> &reply : m_uploads) {
        if (reply)
            reply->abort();
    }
    for (const QPointer<QNetworkReply> &reply : m_downloads) {
        if (reply)
            reply->abort();
    }
    m_uploads.clear();
    m_downloads.clear();
    m_uploadQueue.clear();
    m_downloadQueue.clear();
    m_cancelledUploads.clear();
    m_cancelledDownloads.clear();
}

bool ChatController::generationMatches(quint64 generation) const
{
    return generation == m_accountGeneration && m_session->isAuthenticated() && m_store->isOpen();
}
