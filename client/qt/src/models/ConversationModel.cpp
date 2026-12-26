#include "models/ConversationModel.h"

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
    const ConversationSummary &item = m_conversations[index.row()];
    switch (role) {
    case Qt::DisplayRole:
    case PeerNameRole:
        return item.peerName.isEmpty() ? QStringLiteral("未命名会话") : item.peerName;
    case ConversationIdRole:
        return item.id;
    case PreviewRole:
        return item.lastMessage.isEmpty() ? QStringLiteral("暂无消息") : item.lastMessage;
    case UnreadRole:
        return QVariant::fromValue(item.unreadCount);
    case LastTimeRole:
        return item.lastMessageAt;
    case TypeRole:
        return item.type;
    case PeerIdRole:
        return item.peerId;
    default:
        return {};
    }
}

void ConversationModel::replace(const QVector<ConversationSummary> &conversations)
{
    beginResetModel();
    m_conversations = conversations;
    endResetModel();
}

void ConversationModel::clear()
{
    beginResetModel();
    m_conversations.clear();
    endResetModel();
}

void ConversationModel::updatePreview(const QString &conversationId, const QString &preview,
                                      const QDateTime &time, quint64 unreadIncrement)
{
    for (int row = 0; row < m_conversations.size(); ++row) {
        ConversationSummary &item = m_conversations[row];
        if (item.id != conversationId)
            continue;
        item.lastMessage = preview;
        item.lastMessageAt = time;
        if (unreadIncrement > 0)
            item.unreadCount += unreadIncrement;
        emit dataChanged(index(row), index(row), {PreviewRole, LastTimeRole, UnreadRole});
        return;
    }
}
