#include "managers/SyncManager.h"

#include "managers/SessionManager.h"
#include "network/HttpClient.h"
#include "network/WsClient.h"
#include "storage/LocalStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>

namespace {
constexpr int kPeriodicSyncMs = 30000;

quint64 parseSeq(const QString &text)
{
    quint64 value = 0;
    return parseDecimalId(text, &value) ? value : 0;
}
}

SyncManager::SyncManager(HttpClient *http, WsClient *socket, LocalStore *store,
                         SessionManager *session, QObject *parent)
    : QObject(parent)
    , m_http(http)
    , m_socket(socket)
    , m_store(store)
    , m_session(session)
{
    m_periodic.setInterval(kPeriodicSyncMs);
    connect(&m_periodic, &QTimer::timeout, this, &SyncManager::syncPeriodically);
}

void SyncManager::startForCurrentAccount()
{
    stop();
    ++m_generation;
    if (m_session->isAuthenticated())
        m_periodic.start();
}

void SyncManager::stop()
{
    ++m_generation;
    m_periodic.stop();
    m_queue.clear();
    m_queued.clear();
    m_inFlight.clear();
    m_dirty.clear();
    m_summaries.clear();
    m_discoveryInFlight = false;
    m_discoveryDirty = false;
}

void SyncManager::syncAfterLogin()
{
    requestDiscovery(QStringLiteral("login"));
}

void SyncManager::syncAfterReconnect()
{
    requestDiscovery(QStringLiteral("reconnect"));
}

void SyncManager::syncPeriodically()
{
    requestDiscovery(QStringLiteral("periodic"));
}

void SyncManager::detectSequenceGap(const QString &conversationId, const QString &receivedSeq)
{
    const auto iterator = m_summaries.constFind(conversationId);
    if (iterator == m_summaries.cend()) {
        requestDiscovery(QStringLiteral("gap"));
        return;
    }
    const QString cursor = m_store->lastContiguousSeq(conversationId, iterator->joinedSeq > 0
                                                                      ? QString::number(iterator->joinedSeq)
                                                                      : QStringLiteral("0"));
    if (parseSeq(receivedSeq) > parseSeq(cursor) + 1)
        scheduleConversation(*iterator);
}

void SyncManager::requestDiscovery(const QString &reason)
{
    if (!m_session->isAuthenticated() || !m_store->isOpen())
        return;
    if (m_discoveryInFlight) {
        m_discoveryDirty = true;
        if (m_pendingReason != QStringLiteral("reconnect"))
            m_pendingReason = reason;
        return;
    }
    if (m_pendingReason != QStringLiteral("reconnect"))
        m_pendingReason = reason;
    m_discoveryInFlight = true;
    const quint64 generation = m_generation;
    emit stateChanged(QStringLiteral("同步中"));
    m_http->getJsonValue(QStringLiteral("/api/v1/conversations"),
        [this, generation](const QJsonValue &value) {
            if (!generationMatches(generation))
                return;
            m_discoveryInFlight = false;
            QVector<ConversationSummary> summaries;
            for (const QJsonValue &entry : value.toArray()) {
                const QJsonObject object = entry.toObject();
                ConversationSummary summary;
                summary.id = object.value(QStringLiteral("id")).toString();
                summary.type = object.value(QStringLiteral("type")).toInt(1);
                summary.name = object.value(QStringLiteral("name")).toString();
                const QJsonObject peer = object.value(QStringLiteral("peer")).toObject();
                summary.peerId = peer.value(QStringLiteral("id")).toString();
                summary.peerName = peer.value(QStringLiteral("nickname")).toString();
                if (summary.peerName.isEmpty())
                    summary.peerName = peer.value(QStringLiteral("username")).toString();
                summary.joinedSeq = parseSeq(object.value(QStringLiteral("joined_seq")).toString());
                summary.lastSeq = parseSeq(object.value(QStringLiteral("last_seq")).toString());
                summary.lastReadSeq = parseSeq(object.value(QStringLiteral("last_read_seq")).toString());
                summary.unreadCount = parseSeq(object.value(QStringLiteral("unread_count")).toString());
                summary.lastMessage = object.value(QStringLiteral("last_message")).toObject()
                                          .value(QStringLiteral("content")).toObject()
                                          .value(QStringLiteral("text")).toString();
                summary.lastMessageAt = QDateTime::fromString(object.value(QStringLiteral("last_message_at")).toString(), Qt::ISODateWithMs);
                if (!parseDecimalId(summary.id))
                    continue;
                QString storeError;
                if (!m_store->saveConversationSummary(summary, &storeError)) {
                    emit syncError(QStringLiteral("保存会话摘要失败：%1").arg(storeError));
                    continue;
                }
                m_summaries.insert(summary.id, summary);
                summaries.append(summary);
            }
            emit conversationsUpdated(summaries);
            for (const ConversationSummary &summary : summaries) {
                const QString joined = QString::number(summary.joinedSeq);
                const QString cursor = m_store->lastContiguousSeq(summary.id, joined);
                if (parseSeq(cursor) < summary.lastSeq)
                    scheduleConversation(summary);
            }
            processQueue();
            if (m_discoveryDirty) {
                m_discoveryDirty = false;
                requestDiscovery(QStringLiteral("merged"));
            } else {
                emit stateChanged(QStringLiteral("在线"));
                if (m_pendingReason == QStringLiteral("reconnect"))
                    emit reconnectSyncCompleted();
                m_pendingReason.clear();
            }
        },
        [this, generation](int, const QString &message) {
            if (!generationMatches(generation))
                return;
            m_discoveryInFlight = false;
            emit syncError(message);
            emit stateChanged(QStringLiteral("同步失败"));
        });
}

void SyncManager::scheduleConversation(const ConversationSummary &summary)
{
    if (!parseDecimalId(summary.id))
        return;
    if (m_inFlight.contains(summary.id)) {
        m_dirty.insert(summary.id);
        return;
    }
    if (m_queued.contains(summary.id))
        return;
    m_queue.enqueue(Task{summary});
    m_queued.insert(summary.id);
    processQueue();
}

void SyncManager::processQueue()
{
    while (m_inFlight.size() < kMaxConcurrentConversations && !m_queue.isEmpty()) {
        const Task task = m_queue.dequeue();
        m_queued.remove(task.summary.id);
        if (m_inFlight.contains(task.summary.id)) {
            m_dirty.insert(task.summary.id);
            continue;
        }
        m_inFlight.insert(task.summary.id);
        const QString joined = QString::number(task.summary.joinedSeq);
        fetchHistoryPage(task.summary.id, m_store->lastContiguousSeq(task.summary.id, joined), m_generation);
    }
}

void SyncManager::fetchHistoryPage(const QString &conversationId, const QString &afterSeq, quint64 generation)
{
    const QString path = QStringLiteral("/api/v1/conversations/%1/messages?after_seq=%2&limit=100")
                             .arg(conversationId, afterSeq);
    m_http->getJson(path,
        [this, conversationId, afterSeq, generation](const QJsonObject &page) {
            if (!generationMatches(generation))
                return;
            bool saved = true;
            for (const QJsonValue &entry : page.value(QStringLiteral("items")).toArray()) {
                const QJsonObject object = entry.toObject();
                ChatMessage message;
                message.id = object.value(QStringLiteral("id")).toString();
                message.clientMsgId = object.value(QStringLiteral("client_msg_id")).toString();
                message.conversationId = object.value(QStringLiteral("conversation_id")).toString();
                message.senderId = object.value(QStringLiteral("sender_id")).toString();
                message.seq = object.value(QStringLiteral("seq")).toString();
                const QJsonObject content = object.value(QStringLiteral("content")).toObject();
                message.text = content.value(QStringLiteral("text")).toString();
                message.attachmentId = content.value(QStringLiteral("attachment_id")).toString();
                const int msgType = object.value(QStringLiteral("msg_type")).toInt(1);
                message.kind = msgType == 2 ? MessageKind::Image : msgType == 3 ? MessageKind::File
                                                                              : msgType == 4 ? MessageKind::System : MessageKind::Text;
                message.createdAt = QDateTime::fromString(object.value(QStringLiteral("created_at")).toString(), Qt::ISODateWithMs);
                message.state = message.senderId == m_session->tokens().user.id ? MessageState::Accepted : MessageState::Received;
                QString storeError;
                if (!m_store->saveIncomingMessage(message, &storeError, false)) {
                    saved = false;
                    emit syncError(QStringLiteral("保存同步消息失败：%1").arg(storeError));
                    break;
                }
            }
            if (!saved) {
                completeConversation(conversationId);
                return;
            }
            const QString next = page.value(QStringLiteral("next_seq")).toString();
            if (page.value(QStringLiteral("has_more")).toBool() && parseSeq(next) > parseSeq(afterSeq)) {
                fetchHistoryPage(conversationId, next, generation);
                return;
            }
            completeConversation(conversationId);
        },
        [this, conversationId, generation](int, const QString &message) {
            if (!generationMatches(generation))
                return;
            emit syncError(message);
            completeConversation(conversationId);
        });
}

void SyncManager::completeConversation(const QString &conversationId)
{
    m_inFlight.remove(conversationId);
    const auto iterator = m_summaries.constFind(conversationId);
    const QString joined = iterator == m_summaries.cend() ? QStringLiteral("0") : QString::number(iterator->joinedSeq);
    const QString cursor = m_store->lastContiguousSeq(conversationId, joined);
    m_socket->sendDelivered(conversationId, cursor);
    emit conversationSynced(conversationId, cursor);
    emit messagesStored(conversationId);
    if (m_dirty.remove(conversationId) && iterator != m_summaries.cend())
        scheduleConversation(*iterator);
    processQueue();
}

bool SyncManager::generationMatches(quint64 generation) const
{
    return generation == m_generation && m_session->isAuthenticated();
}
