#include "models/MessageModel.h"

#include "protocol/Protocol.h"

#include <algorithm>

namespace {
quint64 seqValue(const QString &text)
{
    quint64 value = 0;
    return parseDecimalId(text, &value) ? value : 0;
}
}

MessageModel::MessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_messages.size();
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_messages.size())
        return {};
    const ChatMessage &message = m_messages.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case TextRole:
        return message.text;
    case MessageIdRole:
        return message.id;
    case ClientMsgIdRole:
        return message.clientMsgId;
    case ConversationIdRole:
        return message.conversationId;
    case SenderIdRole:
        return message.senderId;
    case SeqRole:
        return message.seq;
    case CreatedAtRole:
        return message.createdAt;
    case StateRole:
        return static_cast<int>(message.state);
    case KindRole:
        return static_cast<int>(message.kind);
    case AttachmentIdRole:
        return message.attachmentId;
    case FileNameRole:
        return message.fileName;
    case FileSizeRole:
        return message.fileSize;
    case MimeRole:
        return message.mime;
    case AttachmentReadyRole:
        return message.attachmentMetadataReady;
    case LocalPathRole:
        return message.localPath;
    case ProgressRole:
        return message.progress;
    default:
        return {};
    }
}

void MessageModel::replace(const QVector<ChatMessage> &messages)
{
    beginResetModel();
    m_messages = messages;
    sortMessages();
    endResetModel();
}

void MessageModel::clear()
{
    beginResetModel();
    m_messages.clear();
    endResetModel();
}

bool MessageModel::upsert(const ChatMessage &message)
{
    int row = indexByClientId(message.clientMsgId);
    if (row < 0 && !message.id.isEmpty()) {
        for (int i = 0; i < m_messages.size(); ++i) {
            if (m_messages.at(i).id == message.id) {
                row = i;
                break;
            }
        }
    }
    if (row >= 0) {
        ChatMessage merged = m_messages.at(row);
        if (!message.id.isEmpty())
            merged.id = message.id;
        if (!message.seq.isEmpty())
            merged.seq = message.seq;
        if (!message.text.isEmpty())
            merged.text = message.text;
        if (!(message.state == MessageState::Received
              && (merged.state == MessageState::Accepted || merged.state == MessageState::Delivered)))
            merged.state = message.state;
        if (message.kind != MessageKind::Text)
            merged.kind = message.kind;
        if (!message.attachmentId.isEmpty())
            merged.attachmentId = message.attachmentId;
        if (!message.fileName.isEmpty())
            merged.fileName = message.fileName;
        if (message.fileSize > 0)
            merged.fileSize = message.fileSize;
        if (!message.mime.isEmpty())
            merged.mime = message.mime;
        if (!message.localPath.isEmpty())
            merged.localPath = message.localPath;
        merged.attachmentMetadataReady = merged.attachmentMetadataReady
            || message.attachmentMetadataReady;
        m_messages[row] = merged;
        emit dataChanged(index(row), index(row));
        return true;
    }
    const int first = m_messages.size();
    beginInsertRows(QModelIndex(), first, first);
    m_messages.append(message);
    endInsertRows();
    return false;
}

bool MessageModel::updateAccepted(const QString &clientMsgId, const QString &messageId,
                                  const QString &seq, const QDateTime &createdAt)
{
    const int row = indexByClientId(clientMsgId);
    if (row < 0)
        return false;
    ChatMessage &message = m_messages[row];
    message.id = messageId;
    message.seq = seq;
    message.state = MessageState::Accepted;
    message.progress = -1;
    if (createdAt.isValid())
        message.createdAt = createdAt;
    sortMessages();
    emit dataChanged(index(0), index(m_messages.size() - 1));
    return true;
}

bool MessageModel::updateState(const QString &clientMsgId, MessageState state)
{
    const int row = indexByClientId(clientMsgId);
    if (row < 0)
        return false;
    m_messages[row].state = state;
    if (state == MessageState::Failed)
        m_messages[row].progress = -1;
    emit dataChanged(index(row), index(row));
    return true;
}

bool MessageModel::updateProgress(const QString &clientMsgId, int progress)
{
    const int row = indexByClientId(clientMsgId);
    if (row < 0)
        return false;
    m_messages[row].progress = progress;
    emit dataChanged(index(row), index(row));
    return true;
}

bool MessageModel::updateAttachmentLocalPath(const QString &attachmentId, const QString &localPath)
{
    const int row = indexByAttachmentId(attachmentId);
    if (row < 0)
        return false;
    m_messages[row].localPath = localPath;
    emit dataChanged(index(row), index(row), {LocalPathRole});
    return true;
}

const ChatMessage *MessageModel::findByClientId(const QString &clientMsgId) const
{
    const int row = indexByClientId(clientMsgId);
    return row >= 0 ? &m_messages.at(row) : nullptr;
}

int MessageModel::indexByClientId(const QString &clientMsgId) const
{
    if (clientMsgId.isEmpty())
        return -1;
    for (int i = 0; i < m_messages.size(); ++i) {
        if (m_messages.at(i).clientMsgId == clientMsgId)
            return i;
    }
    return -1;
}

int MessageModel::indexByAttachmentId(const QString &attachmentId) const
{
    if (attachmentId.isEmpty())
        return -1;
    for (int i = 0; i < m_messages.size(); ++i) {
        if (m_messages.at(i).attachmentId == attachmentId)
            return i;
    }
    return -1;
}

void MessageModel::sortMessages()
{
    std::stable_sort(m_messages.begin(), m_messages.end(), [](const ChatMessage &left, const ChatMessage &right) {
        const bool leftPending = left.seq.isEmpty();
        const bool rightPending = right.seq.isEmpty();
        if (leftPending != rightPending)
            return !leftPending;
        if (!leftPending) {
            const quint64 leftSeq = seqValue(left.seq);
            const quint64 rightSeq = seqValue(right.seq);
            if (leftSeq != rightSeq)
                return leftSeq < rightSeq;
        }
        return left.createdAt < right.createdAt;
    });
}
