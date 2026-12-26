#pragma once

#include "protocol/Types.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>

class LocalStore;
class SessionManager;
class WsClient;
class HttpClient;
class QNetworkReply;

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
    void cacheAttachmentForPreview(const QString &attachmentId, const QString &fileName);
    QString cachedThumbnailPath(const QString &attachmentId) const;
    void cancelUpload(const QString &clientMsgId);
    void cancelDownload(const QString &attachmentId);

signals:
    void realtimeStatusChanged(const QString &status);
    void uploadStarting(const ChatMessage &message);
    void localMessageCreated(const ChatMessage &message);
    void messageAccepted(const QString &senderId, const QString &clientMsgId,
                         const QString &messageId, const QString &seq);
    void messageReceived(const ChatMessage &message, bool inserted);
    void sendFailed(const QString &senderId, const QString &clientMsgId,
                    const QString &message, bool retryable);
    void uploadProgress(const QString &clientMsgId, int percent);
    void uploadFailed(const QString &clientMsgId, const QString &message);
    void downloadProgress(const QString &attachmentId, qint64 received, qint64 total);
    void downloadFinished(const QString &attachmentId, const QString &localPath);
    void downloadFailed(const QString &attachmentId, const QString &message);
    void receiptChanged(const QString &conversationId, const QString &userId,
                        const QString &deliveredSeq, const QString &readSeq);

private:
    struct PendingUpload {
        QString conversationId;
        QString localPath;
        QString clientMsgId;
    };

    struct PendingDownload {
        QString attachmentId;
        QString destinationPath;
    };

    bool generationMatches(quint64 generation) const;
    void startUpload(const PendingUpload &task);
    void processUploadQueue();
    void startDownload(const PendingDownload &task);
    void processDownloadQueue();
    void abortAllTransfers();

    WsClient *m_socket;
    HttpClient *m_http;
    LocalStore *m_store;
    SessionManager *m_session;
    quint64 m_accountGeneration = 0;
    QString m_accountId;
    QHash<QString, QPointer<QNetworkReply>> m_uploads;
    QHash<QString, QPointer<QNetworkReply>> m_downloads;
    QQueue<PendingUpload> m_uploadQueue;
    QQueue<PendingDownload> m_downloadQueue;
    QSet<QString> m_cancelledUploads;
    QSet<QString> m_cancelledDownloads;
    static constexpr int kMaxConcurrentTransfers = 3;
};
