#pragma once

#include "protocol/Types.h"

#include <QSqlDatabase>
#include <QString>
#include <QVector>

class LocalStore final {
public:
    LocalStore() = default;
    ~LocalStore();

    LocalStore(const LocalStore &) = delete;
    LocalStore &operator=(const LocalStore &) = delete;

    bool openForAccount(const QString &userId, QString *error = nullptr);
    void close();
    bool isOpen() const;
    QString databasePath() const;
    bool savePendingMessage(const ChatMessage &message, QString *error = nullptr);
    bool saveIncomingMessage(const ChatMessage &message, QString *error = nullptr, bool countAsUnread = true);
    bool markMessageAccepted(const QString &clientMsgId, const QString &messageId,
                             const QString &seq, QString *error = nullptr);
    bool markMessageFailed(const QString &clientMsgId, QString *error = nullptr);
    bool saveConversationSummary(const ConversationSummary &summary, QString *error = nullptr);
    QString lastContiguousSeq(const QString &conversationId, const QString &joinedSeq) const;
    QVector<ChatMessage> listMessages(const QString &conversationId) const;

private:
    bool applyMigrations(QString *error);
    bool ensureConversation(QSqlDatabase &database, const QString &conversationId, QString *error);
    bool advanceCursor(QSqlDatabase &database, const QString &conversationId, QString *error);

    QString m_connectionName;
    QString m_databasePath;
    QString m_currentUserId;
};
