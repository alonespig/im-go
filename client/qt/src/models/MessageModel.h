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
        LocalPathRole,
        ProgressRole,
    };

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    void replace(const QVector<ChatMessage> &messages);
    void clear();
    bool upsert(const ChatMessage &message);
    bool updateAccepted(const QString &clientMsgId, const QString &messageId,
                        const QString &seq, const QDateTime &createdAt = {});
    bool updateState(const QString &clientMsgId, MessageState state);
    bool updateProgress(const QString &clientMsgId, int progress);
    const ChatMessage *findByClientId(const QString &clientMsgId) const;

private:
    int indexByClientId(const QString &clientMsgId) const;
    void sortMessages();

    QVector<ChatMessage> m_messages;
};
