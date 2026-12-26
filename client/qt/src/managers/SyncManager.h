#pragma once

#include "protocol/Types.h"

#include <QHash>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include <QVector>

class HttpClient;
class LocalStore;
class SessionManager;
class WsClient;

class SyncManager final : public QObject {
    Q_OBJECT

public:
    SyncManager(HttpClient *http, WsClient *socket, LocalStore *store,
                SessionManager *session, QObject *parent = nullptr);

    void startForCurrentAccount();
    void stop();
    void syncAfterLogin();
    void syncAfterReconnect();
    void detectSequenceGap(const QString &conversationId, const QString &receivedSeq);
    void syncPeriodically();

signals:
    void stateChanged(const QString &state);
    void conversationsUpdated(const QVector<ConversationSummary> &conversations);
    void conversationSynced(const QString &conversationId, const QString &cursor);
    void messagesStored(const QString &conversationId);
    void reconnectSyncCompleted();
    void syncError(const QString &message);

private:
    struct Task {
        ConversationSummary summary;
    };

    void requestDiscovery(const QString &reason);
    void scheduleConversation(const ConversationSummary &summary);
    void processQueue();
    void fetchHistoryPage(const QString &conversationId, const QString &afterSeq, quint64 generation);
    void completeConversation(const QString &conversationId);
    bool generationMatches(quint64 generation) const;

    HttpClient *m_http;
    WsClient *m_socket;
    LocalStore *m_store;
    SessionManager *m_session;
    QTimer m_periodic;
    QQueue<Task> m_queue;
    QSet<QString> m_queued;
    QSet<QString> m_inFlight;
    QSet<QString> m_dirty;
    QHash<QString, ConversationSummary> m_summaries;
    quint64 m_generation = 0;
    bool m_discoveryInFlight = false;
    bool m_discoveryDirty = false;
    QString m_pendingReason;
    static constexpr int kMaxConcurrentConversations = 3;
};
