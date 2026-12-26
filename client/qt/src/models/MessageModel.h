#pragma once

#include "protocol/Types.h"

#include <QAbstractListModel>
#include <QVector>

class MessageModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        MessageIdRole = Qt::UserRole + 1,
        ClientMsgIdRole,
        ConversationIdRole,
        SenderIdRole,
        SeqRole,
        TextRole,
        CreatedAtRole,
        StateRole,
        KindRole,
        AttachmentIdRole,
        FileNameRole,
        FileSizeRole,
        MimeRole,
        AttachmentReadyRole,
        LocalPathRole,
        ThumbnailPathRole,
        TransferDirectionRole,
        ProgressRole,
        AvatarPathRole,
    };

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    void replace(const QVector<ChatMessage> &messages);
    void clear();
    bool upsert(const ChatMessage &message);
    bool updateAccepted(const QString &senderId, const QString &clientMsgId, const QString &messageId,
                        const QString &seq, const QDateTime &createdAt = {});
    bool updateState(const QString &senderId, const QString &clientMsgId, MessageState state);
    bool updateProgress(const QString &senderId, const QString &clientMsgId, int progress);
    bool updateReceipt(const QString &conversationId, const QString &currentUserId,
                       const QString &deliveredSeq, const QString &readSeq);
    bool updateTransferProgress(const QString &senderId, const QString &clientMsgId,
                                int progress, TransferDirection direction);
    bool updateAttachmentTransfer(const QString &attachmentId, int progress,
                                  TransferDirection direction);
    bool updateAttachmentLocalPath(const QString &attachmentId, const QString &localPath);
    bool updateAttachmentThumbnail(const QString &attachmentId, const QString &thumbnailPath);
    void updateUserAvatar(const QString &userId, const QString &avatarPath);
    const ChatMessage *findBySenderClient(const QString &senderId, const QString &clientMsgId) const;

private:
    int indexBySenderClient(const QString &senderId, const QString &clientMsgId) const;
    int indexByMessageId(const QString &messageId) const;
    int indexByAttachmentId(const QString &attachmentId) const;
    static bool lessMessage(const ChatMessage &left, const ChatMessage &right);
    bool relocate(int row, int targetRow);

    QVector<ChatMessage> m_messages;
};
