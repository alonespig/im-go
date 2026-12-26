#include "models/ConversationModel.h"

#include "protocol/Protocol.h"

#include <QSet>
#include <algorithm>

namespace {
QString conversationTitle(const ConversationSummary &item)
{
    if (item.type == 2) {
        const QString groupName = item.name.trimmed();
        return groupName.isEmpty() ? QStringLiteral("未命名群聊") : groupName;
    }
    if (!item.peerName.trimmed().isEmpty())
        return item.peerName.trimmed();
    if (!item.peerId.isEmpty())
        return QStringLiteral("未知用户");
    return QStringLiteral("未命名会话");
}

bool summaryNewer(const ConversationSummary &left, const ConversationSummary &right)
{
    if (left.lastMessageAt != right.lastMessageAt)
        return left.lastMessageAt > right.lastMessageAt;
    return left.id > right.id;
}

ConversationSummary mergedSummary(const ConversationSummary &existing,
                                  const ConversationSummary &incoming)
{
    ConversationSummary result = incoming;
    if (existing.lastSeq > incoming.lastSeq) {
        result.lastSeq = existing.lastSeq;
        result.lastMessage = existing.lastMessage;
        result.lastMessageAt = existing.lastMessageAt;
        result.unreadCount = existing.unreadCount;
    }
    if (existing.lastReadSeq > incoming.lastReadSeq)
        result.unreadCount = existing.unreadCount;
    result.lastReadSeq = qMax(existing.lastReadSeq, incoming.lastReadSeq);
    result.lastSeq = qMax(existing.lastSeq, incoming.lastSeq);
    if (result.name.isEmpty())
        result.name = existing.name;
    if (result.peerName.isEmpty())
        result.peerName = existing.peerName;
    if (result.peerId.isEmpty())
        result.peerId = existing.peerId;
    if (result.avatarPath.isEmpty() && result.groupAvatarKey == existing.groupAvatarKey)
        result.avatarPath = existing.avatarPath;
    return result;
}
}

ConversationModel::ConversationModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int ConversationModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_conversations.size();
}

QVariant ConversationModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_conversations.size())
        return {};
    const ConversationSummary &item = m_conversations.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case PeerNameRole:
        return conversationTitle(item);
    case ConversationIdRole:
        return item.id;
    case PreviewRole:
        return item.lastMessage.isEmpty() ? QStringLiteral("暂无消息") : item.lastMessage;
    case UnreadRole:
        return QVariant::fromValue(item.unreadCount);
    case LastReadSeqRole:
        return QVariant::fromValue(item.lastReadSeq);
    case LastTimeRole:
        return item.lastMessageAt;
    case TypeRole:
        return item.type;
    case PeerIdRole:
        return item.peerId;
    case GroupAvatarPathsRole: {
        if (!item.groupAvatarKey.isEmpty())
            return item.avatarPath.isEmpty() ? QStringList{} : QStringList{item.avatarPath};
        QStringList paths;
        const auto members = m_groupMembers.value(item.id);
        for (const auto &id : members) {
            if (m_avatarPaths.contains(id))
                paths.append(m_avatarPaths.value(id));
        }
        return paths;
    }
    case AvatarPathRole:
        return item.avatarPath;
    default:
        return {};
    }
}

void ConversationModel::replace(const QVector<ConversationSummary> &conversations)
{
    QVector<ConversationSummary> incoming = conversations;
    std::stable_sort(incoming.begin(), incoming.end(), summaryNewer);
    QSet<QString> incomingIds;
    for (const ConversationSummary &item : incoming)
        incomingIds.insert(item.id);

    for (int row = m_conversations.size() - 1; row >= 0; --row) {
        if (incomingIds.contains(m_conversations.at(row).id))
            continue;
        beginRemoveRows(QModelIndex(), row, row);
        m_groupMembers.remove(m_conversations.at(row).id);
        m_conversations.removeAt(row);
        endRemoveRows();
    }

    for (int target = 0; target < incoming.size(); ++target) {
        const ConversationSummary &incomingItem = incoming.at(target);
        const int row = rowOf(incomingItem.id);
        ConversationSummary merged = row >= 0
            ? mergedSummary(m_conversations.at(row), incomingItem)
            : incomingItem;
        if (row < 0) {
            beginInsertRows(QModelIndex(), target, target);
            m_conversations.insert(target, merged);
            endInsertRows();
        } else {
            if (row != target) {
                const int destination = target > row ? target + 1 : target;
                beginMoveRows(QModelIndex(), row, row, QModelIndex(), destination);
                m_conversations.move(row, target);
                endMoveRows();
            }
            m_conversations[target] = merged;
        }
        emit dataChanged(index(target), index(target));
    }
}

// 新建单聊先加入列表，已有会话保留本地摘要和未读数，后续由同步结果更新。
void ConversationModel::ensureConversation(const ConversationSummary &conversation)
{
    if (conversation.id.isEmpty() || rowOf(conversation.id) >= 0)
        return;
    beginInsertRows({}, 0, 0);
    m_conversations.prepend(conversation);
    endInsertRows();
}

void ConversationModel::clear()
{
    m_groupMembers.clear();
    m_avatarPaths.clear();
    if (m_conversations.isEmpty())
        return;
    beginResetModel();
    m_conversations.clear();
    endResetModel();
}

void ConversationModel::updatePreview(const QString &conversationId, const QString &preview,
                                      const QDateTime &time, quint64 unreadIncrement,
                                      const QString &seq)
{
    const int row = rowOf(conversationId);
    if (row < 0)
        return;
    ConversationSummary updated = m_conversations.at(row);
    quint64 incomingSeq = 0;
    if (!seq.isEmpty()) {
        if (!parseDecimalId(seq, &incomingSeq) || incomingSeq <= updated.lastSeq)
            return;
        updated.lastSeq = incomingSeq;
    }
    if (!time.isValid() || time >= updated.lastMessageAt) {
        updated.lastMessage = preview;
        updated.lastMessageAt = time;
    }
    updated.unreadCount += unreadIncrement;

    QVector<ConversationSummary> ordered = m_conversations;
    ordered[row] = updated;
    std::stable_sort(ordered.begin(), ordered.end(), summaryNewer);
    int target = 0;
    for (; target < ordered.size(); ++target) {
        if (ordered.at(target).id == conversationId)
            break;
    }
    target = qBound(0, target, m_conversations.size() - 1);
    if (target != row) {
        const int destination = target > row ? target + 1 : target;
        beginMoveRows(QModelIndex(), row, row, QModelIndex(), destination);
        m_conversations.move(row, target);
        endMoveRows();
    }
    m_conversations[target] = updated;
    emit dataChanged(index(target), index(target));
}

void ConversationModel::markRead(const QString &conversationId, const QString &throughSeq)
{
    const int row = rowOf(conversationId);
    quint64 through = 0;
    if (row < 0 || !parseDecimalId(throughSeq, &through))
        return;
    ConversationSummary &item = m_conversations[row];
    item.lastReadSeq = qMax(item.lastReadSeq, through);
    item.unreadCount = 0;
    emit dataChanged(index(row), index(row), {UnreadRole});
}

int ConversationModel::rowOf(const QString &conversationId) const
{
    for (int row = 0; row < m_conversations.size(); ++row) {
        if (m_conversations.at(row).id == conversationId)
            return row;
    }
    return -1;
}

int ConversationModel::typeOf(const QString &conversationId) const
{
    const int row = rowOf(conversationId);
    return row >= 0 ? m_conversations.at(row).type : 0;
}

void ConversationModel::updateGroupAvatar(const QString &id, const QString &key, const QString &path)
{
    const int row = rowOf(id);
    if (row < 0)
        return;
    auto &item = m_conversations[row];
    if (item.type != 2 || item.groupAvatarKey != key || item.avatarPath == path)
        return;
    item.avatarPath = path;
    emit dataChanged(index(row), index(row), {GroupAvatarPathsRole});
}

void ConversationModel::setGroupAvatarMembers(const QString &id, const QStringList &members)
{
    const int row = rowOf(id);
    if (row < 0 || m_conversations.at(row).type != 2 || !m_conversations.at(row).groupAvatarKey.isEmpty()
        || m_groupMembers.value(id) == members)
        return;
    m_groupMembers.insert(id, members);
    emit dataChanged(index(row), index(row), {GroupAvatarPathsRole});
}

void ConversationModel::updateUserAvatar(const QString &userId, const QString &avatarPath)
{
    const bool changed = m_avatarPaths.value(userId) != avatarPath;
    if (avatarPath.isEmpty())
        m_avatarPaths.remove(userId);
    else
        m_avatarPaths.insert(userId, avatarPath);
    for (int row = 0; row < m_conversations.size(); ++row) {
        ConversationSummary &item = m_conversations[row];
        if (item.type == 1 && item.peerId == userId && item.avatarPath != avatarPath) {
            item.avatarPath = avatarPath;
            emit dataChanged(index(row), index(row), {AvatarPathRole});
        } else if (changed && item.type == 2 && m_groupMembers.value(item.id).contains(userId)) {
            emit dataChanged(index(row), index(row), {GroupAvatarPathsRole});
        }
    }
}
