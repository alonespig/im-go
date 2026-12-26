#pragma once

#include "protocol/Types.h"

#include <QAbstractListModel>
#include <QVector>
#include <QHash>

class ConversationModel final : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        ConversationIdRole = Qt::UserRole + 1,
        PeerNameRole,
        PreviewRole,
        UnreadRole,
        LastReadSeqRole,
        LastTimeRole,
        TypeRole,
        PeerIdRole,
        AvatarPathRole,
        GroupAvatarPathsRole,
    };

    explicit ConversationModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    void replace(const QVector<ConversationSummary> &conversations);
    void ensureConversation(const ConversationSummary &conversation);
    void clear();
    void updatePreview(const QString &conversationId, const QString &preview,
                       const QDateTime &time, quint64 unreadIncrement = 0,
                       const QString &seq = QString());
    void markRead(const QString &conversationId, const QString &throughSeq);
    int rowOf(const QString &conversationId) const;
    int typeOf(const QString &conversationId) const;
    void updateGroupAvatar(const QString &id, const QString &key, const QString &path);
    void setGroupAvatarMembers(const QString &id, const QStringList &members);
    void updateUserAvatar(const QString &userId, const QString &avatarPath);

private:
    QVector<ConversationSummary> m_conversations;
    QHash<QString, QStringList> m_groupMembers;
    QHash<QString, QString> m_avatarPaths;
};
