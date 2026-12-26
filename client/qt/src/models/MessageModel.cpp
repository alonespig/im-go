#include "models/MessageModel.h"

#include "protocol/Protocol.h"

#include <algorithm>

namespace {
quint64 seqValue(const QString &text)
{
    quint64 value = 0;
    return parseDecimalId(text, &value) ? value : 0;
}

MessageState mergedState(MessageState existing, MessageState incoming)
{
    if (incoming == MessageState::Received
        && (existing == MessageState::Accepted || existing == MessageState::Delivered
            || existing == MessageState::Read))
        return existing;
    if (incoming == MessageState::Accepted
        && (existing == MessageState::Delivered || existing == MessageState::Read))
        return existing;
    return incoming;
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
    case ThumbnailPathRole:
        return message.thumbnailPath;
    case TransferDirectionRole:
        return static_cast<int>(message.transferDirection);
    case ProgressRole:
        return message.progress;
    case AvatarPathRole:
        return message.avatarPath;
    default:
        return {};
    }
}

void MessageModel::replace(const QVector<ChatMessage> &messages)
{
    beginResetModel();
    m_messages = messages;
    std::stable_sort(m_messages.begin(), m_messages.end(), lessMessage);
    endResetModel();
}

void MessageModel::clear()
{
    if (m_messages.isEmpty())
        return;
    beginResetModel();
    m_messages.clear();
    endResetModel();
}

bool MessageModel::upsert(const ChatMessage &message)
{
    int row = -1;
    if (!message.id.isEmpty())
        row = indexByMessageId(message.id);
    if (row < 0)
        row = indexBySenderClient(message.senderId, message.clientMsgId);

    if (row >= 0) {
        ChatMessage merged = m_messages.at(row);
        if (!message.id.isEmpty())
            merged.id = message.id;
        if (!message.seq.isEmpty())
            merged.seq = message.seq;
        if (!message.text.isEmpty())
            merged.text = message.text;
        merged.state = mergedState(merged.state, message.state);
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
        if (message.state != MessageState::Received) {
            merged.progress = message.progress;
            merged.transferDirection = message.transferDirection;
        }
        if (!message.thumbnailPath.isEmpty())
            merged.thumbnailPath = message.thumbnailPath;
        if (!message.avatarPath.isEmpty())
            merged.avatarPath = message.avatarPath;
        merged.attachmentMetadataReady = merged.attachmentMetadataReady
            || message.attachmentMetadataReady;

        QVector<ChatMessage> ordered = m_messages;
        ordered[row] = merged;
        std::stable_sort(ordered.begin(), ordered.end(), lessMessage);
        int target = -1;
        for (int index = 0; index < ordered.size(); ++index) {
            if ((!merged.id.isEmpty() && ordered[index].id == merged.id)
                || (ordered[index].senderId == merged.senderId
                    && ordered[index].clientMsgId == merged.clientMsgId)) {
                target = index;
                break;
            }
        }
        m_messages[row] = merged;
        if (target >= 0 && target != row)
            relocate(row, target);
        const int finalRow = target >= 0 ? target : row;
        emit dataChanged(index(finalRow), index(finalRow));
        return true;
    }

    int insertRow = 0;
    while (insertRow < m_messages.size() && !lessMessage(message, m_messages.at(insertRow)))
        ++insertRow;
    beginInsertRows(QModelIndex(), insertRow, insertRow);
    m_messages.insert(insertRow, message);
    endInsertRows();
    return false;
}

bool MessageModel::updateAccepted(const QString &senderId, const QString &clientMsgId,
                                  const QString &messageId, const QString &seq,
                                  const QDateTime &createdAt)
{
    const int row = indexBySenderClient(senderId, clientMsgId);
    if (row < 0)
        return false;
    ChatMessage updated = m_messages.at(row);
    updated.id = messageId;
    updated.seq = seq;
    updated.state = MessageState::Accepted;
    updated.progress = -1;
    if (createdAt.isValid())
        updated.createdAt = createdAt;

    QVector<ChatMessage> ordered = m_messages;
    ordered[row] = updated;
    std::stable_sort(ordered.begin(), ordered.end(), lessMessage);
    int target = 0;
    for (; target < ordered.size(); ++target) {
        if (ordered[target].id == updated.id)
            break;
    }
    target = qMin(target, ordered.size() - 1);
    m_messages[row] = updated;
    if (target != row)
        relocate(row, target);
    emit dataChanged(index(target), index(target));
    return true;
}

bool MessageModel::updateState(const QString &senderId, const QString &clientMsgId, MessageState state)
{
    const int row = indexBySenderClient(senderId, clientMsgId);
    if (row < 0)
        return false;
    m_messages[row].state = state;
    if (state == MessageState::Failed)
        m_messages[row].progress = -1;
    emit dataChanged(index(row), index(row), {StateRole, ProgressRole});
    return true;
}

bool MessageModel::updateProgress(const QString &senderId, const QString &clientMsgId, int progress)
{
    const int row = indexBySenderClient(senderId, clientMsgId);
    if (row < 0)
        return false;
    m_messages[row].progress = progress;
    emit dataChanged(index(row), index(row), {ProgressRole});
    return true;
}

bool MessageModel::updateReceipt(const QString &conversationId, const QString &currentUserId,
                                 const QString &deliveredSeq, const QString &readSeq)
{
    const quint64 delivered = seqValue(deliveredSeq);
    const quint64 read = seqValue(readSeq);
    bool changed = false;
    for (int row = 0; row < m_messages.size(); ++row) {
        ChatMessage &message = m_messages[row];
        if (message.conversationId != conversationId || message.senderId != currentUserId)
            continue;
        const quint64 messageSeq = seqValue(message.seq);
        if (messageSeq == 0)
            continue;
        MessageState next = message.state;
        if (messageSeq <= read)
            next = MessageState::Read;
        else if (messageSeq <= delivered)
            next = MessageState::Delivered;
        if (next == message.state || message.state == MessageState::Failed)
            continue;
        message.state = next;
        emit dataChanged(index(row), index(row), {StateRole});
        changed = true;
    }
    return changed;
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

bool MessageModel::updateTransferProgress(const QString &senderId, const QString &clientMsgId,
                                          int progress, TransferDirection direction)
{
    const int row = indexBySenderClient(senderId, clientMsgId);
    if (row < 0)
        return false;
    ChatMessage &message = m_messages[row];
    message.progress = progress >= 100 ? -1 : progress;
    message.transferDirection = direction;
    if (progress < 0 || progress >= 100)
        message.transferDirection = TransferDirection::None;
    emit dataChanged(index(row), index(row), {ProgressRole, TransferDirectionRole});
    return true;
}

bool MessageModel::updateAttachmentTransfer(const QString &attachmentId, int progress,
                                            TransferDirection direction)
{
    const int row = indexByAttachmentId(attachmentId);
    if (row < 0)
        return false;
    ChatMessage &message = m_messages[row];
    message.progress = progress >= 100 ? -1 : progress;
    message.transferDirection = direction;
    if (progress < 0 || progress >= 100)
        message.transferDirection = TransferDirection::None;
    emit dataChanged(index(row), index(row), {ProgressRole, TransferDirectionRole});
    return true;
}

bool MessageModel::updateAttachmentThumbnail(const QString &attachmentId, const QString &thumbnailPath)
{
    const int row = indexByAttachmentId(attachmentId);
    if (row < 0)
        return false;
    m_messages[row].thumbnailPath = thumbnailPath;
    emit dataChanged(index(row), index(row), {ThumbnailPathRole});
    return true;
}

void MessageModel::updateUserAvatar(const QString &userId, const QString &avatarPath)
{
    for (int row = 0; row < m_messages.size(); ++row) {
        if (m_messages[row].senderId == userId && m_messages[row].avatarPath != avatarPath) {
            m_messages[row].avatarPath = avatarPath;
            emit dataChanged(index(row), index(row), {AvatarPathRole});
        }
    }
}

const ChatMessage *MessageModel::findBySenderClient(const QString &senderId,
                                                    const QString &clientMsgId) const
{
    const int row = indexBySenderClient(senderId, clientMsgId);
    return row >= 0 ? &m_messages.at(row) : nullptr;
}

int MessageModel::indexBySenderClient(const QString &senderId, const QString &clientMsgId) const
{
    if (senderId.isEmpty() || clientMsgId.isEmpty())
        return -1;
    for (int index = 0; index < m_messages.size(); ++index) {
        if (m_messages.at(index).senderId == senderId
            && m_messages.at(index).clientMsgId == clientMsgId)
            return index;
    }
    return -1;
}

int MessageModel::indexByMessageId(const QString &messageId) const
{
    if (messageId.isEmpty())
        return -1;
    for (int index = 0; index < m_messages.size(); ++index) {
        if (m_messages.at(index).id == messageId)
            return index;
    }
    return -1;
}

int MessageModel::indexByAttachmentId(const QString &attachmentId) const
{
    if (attachmentId.isEmpty())
        return -1;
    for (int index = 0; index < m_messages.size(); ++index) {
        if (m_messages.at(index).attachmentId == attachmentId)
            return index;
    }
    return -1;
}

bool MessageModel::lessMessage(const ChatMessage &left, const ChatMessage &right)
{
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
    if (left.createdAt != right.createdAt)
        return left.createdAt < right.createdAt;
    if (left.senderId != right.senderId)
        return left.senderId < right.senderId;
    return left.clientMsgId < right.clientMsgId;
}

bool MessageModel::relocate(int row, int targetRow)
{
    if (row < 0 || targetRow < 0 || row >= m_messages.size() || targetRow >= m_messages.size()
        || row == targetRow)
        return false;
    const int destination = targetRow > row ? targetRow + 1 : targetRow;
    if (!beginMoveRows(QModelIndex(), row, row, QModelIndex(), destination))
        return false;
    m_messages.move(row, targetRow);
    endMoveRows();
    return true;
}
