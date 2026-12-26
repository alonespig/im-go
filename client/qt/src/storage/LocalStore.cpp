#include "storage/LocalStore.h"

#include "protocol/Protocol.h"

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QPair>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QVariant>

namespace {
QString contentTypeValue(MessageKind kind)
{
    switch (kind) {
    case MessageKind::Image: return QStringLiteral("image");
    case MessageKind::File: return QStringLiteral("file");
    case MessageKind::System: return QStringLiteral("system");
    case MessageKind::Text: break;
    }
    return QStringLiteral("text");
}

QString contentJson(const ChatMessage &message)
{
    QJsonObject content;
    if (message.kind == MessageKind::Text) {
        content.insert(QStringLiteral("text"), message.text);
    } else {
        content.insert(QStringLiteral("attachment_id"), message.attachmentId);
        if (!message.fileName.isEmpty())
            content.insert(QStringLiteral("file_name"), message.fileName);
        if (message.fileSize > 0)
            content.insert(QStringLiteral("file_size"), message.fileSize);
        if (!message.text.isEmpty())
            content.insert(QStringLiteral("text"), message.text);
    }
    return QString::fromUtf8(QJsonDocument(content).toJson(QJsonDocument::Compact));
}

MessageKind messageKindFromText(const QString &type)
{
    if (type == QStringLiteral("image"))
        return MessageKind::Image;
    if (type == QStringLiteral("file"))
        return MessageKind::File;
    if (type == QStringLiteral("system"))
        return MessageKind::System;
    return MessageKind::Text;
}

QString maxDecimalText(const QString &left, const QString &right)
{
    quint64 leftValue = 0;
    quint64 rightValue = 0;
    const bool leftValid = parseDecimalId(left, &leftValue);
    const bool rightValid = parseDecimalId(right, &rightValue);
    if (!leftValid)
        return rightValid ? right : QStringLiteral("0");
    if (!rightValid)
        return left;
    return leftValue >= rightValue ? left : right;
}

QString sqlText(const QString &value)
{
    return value.isNull() ? QStringLiteral("") : value;
}

QString conversationLastSeq(QSqlDatabase &database, const QString &conversationId)
{
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT last_seq FROM local_conversations WHERE conv_id = ?"));
    query.addBindValue(conversationId);
    return query.exec() && query.next() ? query.value(0).toString() : QStringLiteral("0");
}

bool ensureColumn(QSqlDatabase &database, const QString &table, const QString &column,
                  const QString &definition, QString *error)
{
    QSqlQuery info(database);
    if (!info.exec(QStringLiteral("PRAGMA table_info(%1)").arg(table))) {
        if (error)
            *error = info.lastError().text();
        return false;
    }
    while (info.next()) {
        if (info.value(1).toString() == column)
            return true;
    }
    info.finish();
    QSqlQuery alter(database);
    if (!alter.exec(QStringLiteral("ALTER TABLE %1 ADD COLUMN %2 %3").arg(table, column, definition))) {
        if (error)
            *error = alter.lastError().text();
        return false;
    }
    return true;
}

QString normalizedIncomingState(const QString &existing, const ChatMessage &message, const QString &currentUserId)
{
    if (message.senderId == currentUserId) {
        if (existing == QStringLiteral("delivered"))
            return existing;
        return QStringLiteral("accepted");
    }
    return QStringLiteral("received");
}
}

LocalStore::LocalStore(const QString &dataRoot)
    : m_dataRoot(dataRoot)
{
}

LocalStore::~LocalStore()
{
    close();
}

bool LocalStore::openForAccount(const QString &userId, QString *error)
{
    close();
    if (!parseDecimalId(userId)) {
        if (error)
            *error = QStringLiteral("账号 ID 无效");
        return false;
    }
    m_currentUserId = userId;

    const QString directory = (m_dataRoot.isEmpty()
                                   ? QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                                   : m_dataRoot)
        + QStringLiteral("/accounts");
    if (!QDir().mkpath(directory)) {
        if (error)
            *error = QStringLiteral("无法创建本地数据目录");
        return false;
    }

    m_connectionName = QStringLiteral("goim-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_databasePath = directory + QStringLiteral("/account-%1.sqlite").arg(userId);
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    database.setDatabaseName(m_databasePath);
    if (!database.open()) {
        if (error)
            *error = database.lastError().text();
        close();
        return false;
    }

    QSqlQuery pragma(database);
    if (!pragma.exec(QStringLiteral("PRAGMA foreign_keys = ON")) || !applyMigrations(error)) {
        close();
        return false;
    }
    return true;
}

bool LocalStore::applyMigrations(QString *error)
{
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    const QStringList statements{
        QStringLiteral("CREATE TABLE IF NOT EXISTS local_conversations ("
                       "conv_id TEXT PRIMARY KEY, name TEXT, type INTEGER NOT NULL DEFAULT 1, avatar TEXT, "
                       "joined_seq TEXT NOT NULL DEFAULT '0', last_seq TEXT NOT NULL DEFAULT '0', "
                       "read_seq TEXT NOT NULL DEFAULT '0', unread_count INTEGER NOT NULL DEFAULT 0, "
                       "last_message_at TEXT NULL)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS local_messages ("
                       "local_id INTEGER PRIMARY KEY AUTOINCREMENT, message_id TEXT UNIQUE NULL, "
                       "sender_id TEXT NOT NULL, client_msg_id TEXT NOT NULL, conv_id TEXT NOT NULL, "
                       "seq TEXT NULL, msg_type TEXT NOT NULL, content TEXT NOT NULL, created_at TEXT NOT NULL, "
                       "state TEXT NOT NULL, attachment_id TEXT NOT NULL DEFAULT '', "
                       "file_name TEXT NOT NULL DEFAULT '', file_size INTEGER NOT NULL DEFAULT 0, "
                       "mime TEXT NOT NULL DEFAULT '', local_path TEXT NOT NULL DEFAULT '', "
                       "UNIQUE(sender_id, client_msg_id), "
                       "FOREIGN KEY(conv_id) REFERENCES local_conversations(conv_id) ON DELETE CASCADE)"),
        QStringLiteral("CREATE INDEX IF NOT EXISTS idx_local_messages_conv_seq "
                       "ON local_messages(conv_id, seq)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS sync_cursor ("
                       "conv_id TEXT PRIMARY KEY, last_contiguous_seq TEXT NOT NULL DEFAULT '0', "
                       "FOREIGN KEY(conv_id) REFERENCES local_conversations(conv_id) ON DELETE CASCADE)"),
        QStringLiteral("CREATE TABLE IF NOT EXISTS pending_send ("
                       "client_msg_id TEXT PRIMARY KEY, conv_id TEXT NOT NULL, payload TEXT NOT NULL, "
                       "attempts INTEGER NOT NULL DEFAULT 0, next_retry_at TEXT NULL, created_at TEXT NOT NULL, "
                       "FOREIGN KEY(conv_id) REFERENCES local_conversations(conv_id) ON DELETE CASCADE)"),
    };
    QSqlQuery query(database);
    for (const QString &statement : statements) {
        if (!query.exec(statement)) {
            if (error)
                *error = query.lastError().text();
            return false;
        }
    }
    const QList<QPair<QString, QString>> columns{
        {QStringLiteral("attachment_id"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("file_name"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("file_size"), QStringLiteral("INTEGER NOT NULL DEFAULT 0")},
        {QStringLiteral("mime"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
        {QStringLiteral("local_path"), QStringLiteral("TEXT NOT NULL DEFAULT ''")},
    };
    for (const auto &column : columns) {
        if (!ensureColumn(database, QStringLiteral("local_messages"),
                          column.first, column.second, error)) {
            return false;
        }
    }
    if (!query.exec(QStringLiteral("PRAGMA user_version = 2"))) {
        if (error)
            *error = query.lastError().text();
        return false;
    }
    return true;
}

bool LocalStore::ensureConversation(QSqlDatabase &database, const QString &conversationId, QString *error)
{
    QSqlQuery query(database);
    query.prepare(QStringLiteral("INSERT OR IGNORE INTO local_conversations(conv_id) VALUES(?)"));
    query.addBindValue(conversationId);
    if (!query.exec()) {
        if (error)
            *error = query.lastError().text();
        return false;
    }
    return true;
}

bool LocalStore::savePendingMessage(const ChatMessage &message, QString *error)
{
    if (!isOpen() || !parseDecimalId(message.conversationId)) {
        if (error)
            *error = QStringLiteral("本地缓存尚未打开或会话 ID 无效");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    if (!database.transaction()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    const QString content = contentJson(message);
    bool ok = ensureConversation(database, message.conversationId, error);
    if (ok) {
        QSqlQuery insertMessage(database);
        insertMessage.prepare(QStringLiteral(
            "INSERT INTO local_messages(sender_id, client_msg_id, conv_id, seq, msg_type, content, created_at, state, "
            "attachment_id, file_name, file_size, mime, local_path) "
            "VALUES(?, ?, ?, NULL, ?, ?, ?, 'pending', ?, ?, ?, ?, ?)"));
        insertMessage.addBindValue(m_currentUserId);
        insertMessage.addBindValue(message.clientMsgId);
        insertMessage.addBindValue(message.conversationId);
        insertMessage.addBindValue(contentTypeValue(message.kind));
        insertMessage.addBindValue(content);
        insertMessage.addBindValue(message.createdAt.toUTC().toString(Qt::ISODateWithMs));
        insertMessage.addBindValue(sqlText(message.attachmentId));
        insertMessage.addBindValue(sqlText(message.fileName));
        insertMessage.addBindValue(message.fileSize);
        insertMessage.addBindValue(sqlText(message.mime));
        insertMessage.addBindValue(sqlText(message.localPath));
        ok = insertMessage.exec();
        if (!ok && error)
            *error = insertMessage.lastError().text();
    }
    if (ok) {
        QSqlQuery pending(database);
        pending.prepare(QStringLiteral(
            "INSERT OR REPLACE INTO pending_send(client_msg_id, conv_id, payload, attempts, next_retry_at, created_at) "
            "VALUES(?, ?, ?, 0, NULL, ?)"));
        pending.addBindValue(message.clientMsgId);
        pending.addBindValue(message.conversationId);
        pending.addBindValue(content);
        pending.addBindValue(message.createdAt.toUTC().toString(Qt::ISODateWithMs));
        ok = pending.exec();
        if (!ok && error)
            *error = pending.lastError().text();
    }
    if (!ok) {
        database.rollback();
        return false;
    }
    if (!database.commit()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    return true;
}

bool LocalStore::saveIncomingMessage(const ChatMessage &message, QString *error, bool countAsUnread,
                                     bool *inserted)
{
    if (inserted)
        *inserted = false;
    if (!isOpen() || !parseDecimalId(message.conversationId) || !parseDecimalId(message.id)) {
        if (error)
            *error = QStringLiteral("收到的消息缺少有效 ID");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    if (!database.transaction()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    bool ok = ensureConversation(database, message.conversationId, error);
    bool wasInserted = false;
    qlonglong localID = -1;
    QString existingState;
    ChatMessage merged = message;
    if (ok) {
        QSqlQuery lookup(database);
        lookup.prepare(QStringLiteral(
            "SELECT local_id, content, state, attachment_id, file_name, file_size, mime, local_path "
            "FROM local_messages WHERE message_id = ? OR (sender_id = ? AND client_msg_id = ?) LIMIT 1"));
        lookup.addBindValue(message.id);
        lookup.addBindValue(message.senderId);
        lookup.addBindValue(message.clientMsgId);
        if (!lookup.exec()) {
            ok = false;
            if (error)
                *error = lookup.lastError().text();
        } else if (lookup.next()) {
            localID = lookup.value(0).toLongLong();
            const QJsonObject oldContent = QJsonDocument::fromJson(lookup.value(1).toString().toUtf8()).object();
            existingState = lookup.value(2).toString();
            if (merged.attachmentId.isEmpty())
                merged.attachmentId = lookup.value(3).toString().isEmpty()
                    ? oldContent.value(QStringLiteral("attachment_id")).toString()
                    : lookup.value(3).toString();
            if (merged.fileName.isEmpty())
                merged.fileName = lookup.value(4).toString().isEmpty()
                    ? oldContent.value(QStringLiteral("file_name")).toString()
                    : lookup.value(4).toString();
            if (merged.fileSize <= 0)
                merged.fileSize = lookup.value(5).toLongLong() > 0
                    ? lookup.value(5).toLongLong()
                    : oldContent.value(QStringLiteral("file_size")).toVariant().toLongLong();
            if (merged.mime.isEmpty())
                merged.mime = lookup.value(6).toString();
            if (merged.localPath.isEmpty())
                merged.localPath = lookup.value(7).toString();
            if (merged.text.isEmpty())
                merged.text = oldContent.value(QStringLiteral("text")).toString();
        }
    }
    const QString content = contentJson(merged);
    if (ok && localID >= 0) {
        QSqlQuery update(database);
        update.prepare(QStringLiteral(
            "UPDATE local_messages SET message_id = ?, seq = ?, msg_type = ?, content = ?, state = ?, "
            "attachment_id = ?, file_name = ?, file_size = ?, mime = ?, local_path = ? WHERE local_id = ?"));
        update.addBindValue(merged.id);
        update.addBindValue(merged.seq);
        update.addBindValue(contentTypeValue(merged.kind));
        update.addBindValue(content);
        update.addBindValue(normalizedIncomingState(existingState, merged, m_currentUserId));
        update.addBindValue(sqlText(merged.attachmentId));
        update.addBindValue(sqlText(merged.fileName));
        update.addBindValue(merged.fileSize);
        update.addBindValue(sqlText(merged.mime));
        update.addBindValue(sqlText(merged.localPath));
        update.addBindValue(localID);
        ok = update.exec();
        if (!ok && error)
            *error = update.lastError().text();
    } else if (ok) {
        QSqlQuery insert(database);
        insert.prepare(QStringLiteral(
            "INSERT INTO local_messages(message_id, sender_id, client_msg_id, conv_id, seq, msg_type, content, "
            "created_at, state, attachment_id, file_name, file_size, mime, local_path) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
        insert.addBindValue(merged.id);
        insert.addBindValue(merged.senderId);
        insert.addBindValue(merged.clientMsgId);
        insert.addBindValue(merged.conversationId);
        insert.addBindValue(merged.seq);
        insert.addBindValue(contentTypeValue(merged.kind));
        insert.addBindValue(content);
        insert.addBindValue(merged.createdAt.toUTC().toString(Qt::ISODateWithMs));
        insert.addBindValue(normalizedIncomingState(QString(), merged, m_currentUserId));
        insert.addBindValue(sqlText(merged.attachmentId));
        insert.addBindValue(sqlText(merged.fileName));
        insert.addBindValue(merged.fileSize);
        insert.addBindValue(sqlText(merged.mime));
        insert.addBindValue(sqlText(merged.localPath));
        ok = insert.exec();
        if (!ok && error)
            *error = insert.lastError().text();
        else {
            wasInserted = true;
            if (inserted)
                *inserted = true;
        }
    }
    if (ok && merged.senderId == m_currentUserId) {
        QSqlQuery remove(database);
        remove.prepare(QStringLiteral("DELETE FROM pending_send WHERE client_msg_id = ?"));
        remove.addBindValue(merged.clientMsgId);
        ok = remove.exec();
        if (!ok && error)
            *error = remove.lastError().text();
    }
    if (ok) {
        const QString lastSeq = maxDecimalText(conversationLastSeq(database, merged.conversationId), merged.seq);
        QSqlQuery conversation(database);
        conversation.prepare(QStringLiteral(
            "UPDATE local_conversations SET last_seq = ?, "
            "unread_count = unread_count + CASE WHEN ? = 1 THEN 1 ELSE 0 END WHERE conv_id = ?"));
        conversation.addBindValue(lastSeq);
        conversation.addBindValue(countAsUnread && wasInserted && merged.senderId != m_currentUserId ? 1 : 0);
        conversation.addBindValue(merged.conversationId);
        ok = conversation.exec();
        if (!ok && error)
            *error = conversation.lastError().text();
    }
    if (ok)
        ok = advanceCursor(database, merged.conversationId, error);
    if (!ok) {
        database.rollback();
        return false;
    }
    if (!database.commit()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    return true;
}

bool LocalStore::markMessageAccepted(const QString &clientMsgId, const QString &messageId,
                                     const QString &seq, QString *error)
{
    if (!isOpen() || !parseDecimalId(messageId) || !parseDecimalId(seq)) {
        if (error)
            *error = QStringLiteral("消息确认缺少有效 ID 或序号");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    if (!database.transaction()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    QSqlQuery lookup(database);
    lookup.prepare(QStringLiteral("SELECT conv_id FROM local_messages WHERE sender_id = ? AND client_msg_id = ?"));
    lookup.addBindValue(m_currentUserId);
    lookup.addBindValue(clientMsgId);
    bool ok = lookup.exec() && lookup.next();
    const QString conversationId = ok ? lookup.value(0).toString() : QString();
    if (!ok && error)
        *error = QStringLiteral("找不到待确认的本地消息");
    lookup.finish();
    if (ok) {
        QSqlQuery update(database);
        update.prepare(QStringLiteral(
            "UPDATE local_messages SET message_id = ?, seq = ?, state = 'accepted' "
            "WHERE sender_id = ? AND client_msg_id = ?"));
        update.addBindValue(messageId);
        update.addBindValue(seq);
        update.addBindValue(m_currentUserId);
        update.addBindValue(clientMsgId);
        ok = update.exec() && update.numRowsAffected() == 1;
        if (!ok && error)
            *error = QStringLiteral("更新已确认消息失败");
    }
    if (ok) {
        QSqlQuery remove(database);
        remove.prepare(QStringLiteral("DELETE FROM pending_send WHERE client_msg_id = ?"));
        remove.addBindValue(clientMsgId);
        ok = remove.exec();
        if (!ok && error)
            *error = remove.lastError().text();
    }
    if (ok) {
        const QString lastSeq = maxDecimalText(conversationLastSeq(database, conversationId), seq);
        QSqlQuery conversation(database);
        conversation.prepare(QStringLiteral("UPDATE local_conversations SET last_seq = ? WHERE conv_id = ?"));
        conversation.addBindValue(lastSeq);
        conversation.addBindValue(conversationId);
        ok = conversation.exec();
    }
    if (ok)
        ok = advanceCursor(database, conversationId, error);
    if (!ok) {
        database.rollback();
        return false;
    }
    if (!database.commit()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    return true;
}

bool LocalStore::markMessageFailed(const QString &clientMsgId, bool permanent, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("本地缓存尚未打开");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("UPDATE local_messages SET state = ? WHERE sender_id = ? AND client_msg_id = ?"));
    query.addBindValue(permanent ? QStringLiteral("failed") : QStringLiteral("pending"));
    query.addBindValue(m_currentUserId);
    query.addBindValue(clientMsgId);
    if (!query.exec()) {
        if (error)
            *error = query.lastError().text();
        return false;
    }
    return true;
}

bool LocalStore::markMessagePending(const QString &clientMsgId, QString *error)
{
    if (!isOpen()) {
        if (error)
            *error = QStringLiteral("本地缓存尚未打开");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
        "UPDATE local_messages SET state = 'pending' WHERE sender_id = ? AND client_msg_id = ? AND seq IS NULL"));
    query.addBindValue(m_currentUserId);
    query.addBindValue(clientMsgId);
    if (!query.exec()) {
        if (error)
            *error = query.lastError().text();
        return false;
    }
    return query.numRowsAffected() == 1;
}

bool LocalStore::saveConversationSummary(const ConversationSummary &summary, QString *error)
{
    if (!isOpen() || !parseDecimalId(summary.id)) {
        if (error)
            *error = QStringLiteral("本地缓存尚未打开或会话 ID 无效");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    if (!database.transaction()) {
        if (error)
            *error = database.lastError().text();
        return false;
    }
    const QString lastSeq = maxDecimalText(conversationLastSeq(database, summary.id), QString::number(summary.lastSeq));
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
        "INSERT INTO local_conversations(conv_id, name, type, joined_seq, last_seq, read_seq, unread_count, last_message_at) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(conv_id) DO UPDATE SET name = excluded.name, type = excluded.type, "
        "joined_seq = excluded.joined_seq, last_seq = excluded.last_seq, "
        "read_seq = excluded.read_seq, unread_count = excluded.unread_count, last_message_at = excluded.last_message_at"));
    query.addBindValue(summary.id);
    query.addBindValue(summary.peerName);
    query.addBindValue(summary.type);
    query.addBindValue(QString::number(summary.joinedSeq));
    query.addBindValue(lastSeq);
    query.addBindValue(QString::number(summary.lastReadSeq));
    query.addBindValue(static_cast<qlonglong>(summary.unreadCount));
    query.addBindValue(summary.lastMessageAt.isValid() ? summary.lastMessageAt.toUTC().toString(Qt::ISODateWithMs) : QVariant());
    if (!query.exec()) {
        database.rollback();
        if (error)
            *error = query.lastError().text();
        return false;
    }
    const bool advanced = advanceCursor(database, summary.id, error);
    if (!advanced || !database.commit()) {
        database.rollback();
        return false;
    }
    return true;
}

bool LocalStore::saveAttachmentLocalPath(const QString &attachmentId, const QString &localPath,
                                         QString *error)
{
    if (!isOpen() || !parseDecimalId(attachmentId) || localPath.isEmpty()) {
        if (error)
            *error = QStringLiteral("附件 ID 或本地路径无效");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("UPDATE local_messages SET local_path = ? WHERE attachment_id = ?"));
    query.addBindValue(localPath);
    query.addBindValue(attachmentId);
    if (!query.exec()) {
        if (error)
            *error = query.lastError().text();
        return false;
    }
    if (query.numRowsAffected() != 1) {
        if (error)
            *error = QStringLiteral("找不到对应的本地附件消息");
        return false;
    }
    return true;
}

bool LocalStore::markConversationRead(const QString &conversationId, const QString &throughSeq,
                                      QString *error)
{
    if (!isOpen() || !parseDecimalId(conversationId) || !parseDecimalId(throughSeq)) {
        if (error)
            *error = QStringLiteral("会话 ID 或已读序号无效");
        return false;
    }
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery lookup(database);
    lookup.prepare(QStringLiteral("SELECT read_seq FROM local_conversations WHERE conv_id = ?"));
    lookup.addBindValue(conversationId);
    if (!lookup.exec() || !lookup.next()) {
        if (error)
            *error = lookup.lastError().isValid() ? lookup.lastError().text()
                                                  : QStringLiteral("找不到本地会话");
        return false;
    }
    const QString readSeq = maxDecimalText(lookup.value(0).toString(), throughSeq);
    lookup.finish();
    QSqlQuery update(database);
    update.prepare(QStringLiteral(
        "UPDATE local_conversations SET read_seq = ?, unread_count = 0 WHERE conv_id = ?"));
    update.addBindValue(readSeq);
    update.addBindValue(conversationId);
    if (!update.exec()) {
        if (error)
            *error = update.lastError().text();
        return false;
    }
    return update.numRowsAffected() == 1;
}

QString LocalStore::lastContiguousSeq(const QString &conversationId, const QString &joinedSeq) const
{
    if (!isOpen())
        return joinedSeq;
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery query(database);
    query.prepare(QStringLiteral("SELECT last_contiguous_seq FROM sync_cursor WHERE conv_id = ?"));
    query.addBindValue(conversationId);
    if (query.exec() && query.next())
        return query.value(0).toString();
    return joinedSeq;
}

bool LocalStore::advanceCursor(QSqlDatabase &database, const QString &conversationId, QString *error)
{
    QSqlQuery conversation(database);
    conversation.prepare(QStringLiteral("SELECT joined_seq FROM local_conversations WHERE conv_id = ?"));
    conversation.addBindValue(conversationId);
    if (!conversation.exec() || !conversation.next()) {
        if (error)
            *error = conversation.lastError().text();
        return false;
    }
    quint64 cursor = 0;
    parseDecimalId(conversation.value(0).toString(), &cursor);
    conversation.finish();
    QSqlQuery stored(database);
    stored.prepare(QStringLiteral("SELECT last_contiguous_seq FROM sync_cursor WHERE conv_id = ?"));
    stored.addBindValue(conversationId);
    if (stored.exec() && stored.next()) {
        quint64 persisted = 0;
        if (parseDecimalId(stored.value(0).toString(), &persisted) && persisted > cursor)
            cursor = persisted;
    }
    stored.finish();
    QSqlQuery rows(database);
    rows.prepare(QStringLiteral("SELECT seq FROM local_messages WHERE conv_id = ? AND seq IS NOT NULL "
                                "ORDER BY length(seq), seq"));
    rows.addBindValue(conversationId);
    if (!rows.exec()) {
        if (error)
            *error = rows.lastError().text();
        return false;
    }
    while (rows.next()) {
        quint64 seq = 0;
        if (!parseDecimalId(rows.value(0).toString(), &seq))
            continue;
        if (seq == cursor + 1)
            cursor = seq;
        else if (seq > cursor + 1)
            break;
    }
    rows.finish();
    QSqlQuery update(database);
    update.prepare(QStringLiteral(
        "INSERT INTO sync_cursor(conv_id, last_contiguous_seq) VALUES(?, ?) "
        "ON CONFLICT(conv_id) DO UPDATE SET last_contiguous_seq = excluded.last_contiguous_seq"));
    update.addBindValue(conversationId);
    update.addBindValue(QString::number(cursor));
    if (!update.exec()) {
        if (error)
            *error = update.lastError().text();
        return false;
    }
    return true;
}

QVector<ChatMessage> LocalStore::listMessages(const QString &conversationId) const
{
    QVector<ChatMessage> messages;
    if (!isOpen())
        return messages;
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
        "SELECT message_id, sender_id, client_msg_id, conv_id, seq, msg_type, content, created_at, state, "
        "attachment_id, file_name, file_size, mime, local_path "
        "FROM local_messages WHERE conv_id = ? ORDER BY CASE WHEN seq IS NULL THEN 0 ELSE 1 END, length(seq), seq, local_id"));
    query.addBindValue(conversationId);
    if (!query.exec())
        return messages;
    while (query.next()) {
        ChatMessage message;
        message.id = query.value(0).toString();
        message.senderId = query.value(1).toString();
        message.clientMsgId = query.value(2).toString();
        message.conversationId = query.value(3).toString();
        message.seq = query.value(4).toString();
        message.kind = messageKindFromText(query.value(5).toString());
        const QJsonObject content = QJsonDocument::fromJson(query.value(6).toString().toUtf8()).object();
        message.text = content.value(QStringLiteral("text")).toString();
        message.attachmentId = query.value(9).toString().isEmpty()
            ? content.value(QStringLiteral("attachment_id")).toString()
            : query.value(9).toString();
        message.fileName = query.value(10).toString().isEmpty()
            ? content.value(QStringLiteral("file_name")).toString()
            : query.value(10).toString();
        message.fileSize = query.value(11).toLongLong() > 0
            ? query.value(11).toLongLong()
            : content.value(QStringLiteral("file_size")).toVariant().toLongLong();
        message.mime = query.value(12).toString();
        message.localPath = query.value(13).toString();
        message.attachmentMetadataReady = !message.attachmentId.isEmpty()
            && !message.fileName.isEmpty() && !message.mime.isEmpty();
        message.createdAt = QDateTime::fromString(query.value(7).toString(), Qt::ISODateWithMs);
        const QString state = query.value(8).toString();
        if (state == QStringLiteral("accepted"))
            message.state = MessageState::Accepted;
        else if (state == QStringLiteral("delivered"))
            message.state = MessageState::Delivered;
        else if (state == QStringLiteral("read"))
            message.state = MessageState::Read;
        else if (state == QStringLiteral("received"))
            message.state = MessageState::Received;
        else if (state == QStringLiteral("failed"))
            message.state = MessageState::Failed;
        messages.append(message);
    }
    return messages;
}

QVector<ChatMessage> LocalStore::pendingMessages(int limit) const
{
    QVector<ChatMessage> messages;
    if (!isOpen())
        return messages;
    QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
    QSqlQuery query(database);
    query.prepare(QStringLiteral(
        "SELECT message_id, sender_id, client_msg_id, conv_id, seq, msg_type, content, created_at, state, "
        "attachment_id, file_name, file_size, mime, local_path "
        "FROM local_messages WHERE sender_id = ? AND state = 'pending' ORDER BY local_id LIMIT ?"));
    query.addBindValue(m_currentUserId);
    query.addBindValue(limit);
    if (!query.exec())
        return messages;
    while (query.next()) {
        ChatMessage message;
        message.id = query.value(0).toString();
        message.senderId = query.value(1).toString();
        message.clientMsgId = query.value(2).toString();
        message.conversationId = query.value(3).toString();
        message.seq = query.value(4).toString();
        message.kind = messageKindFromText(query.value(5).toString());
        const QJsonObject content = QJsonDocument::fromJson(query.value(6).toString().toUtf8()).object();
        message.text = content.value(QStringLiteral("text")).toString();
        message.attachmentId = query.value(9).toString().isEmpty()
            ? content.value(QStringLiteral("attachment_id")).toString()
            : query.value(9).toString();
        message.fileName = query.value(10).toString().isEmpty()
            ? content.value(QStringLiteral("file_name")).toString()
            : query.value(10).toString();
        message.fileSize = query.value(11).toLongLong() > 0
            ? query.value(11).toLongLong()
            : content.value(QStringLiteral("file_size")).toVariant().toLongLong();
        message.mime = query.value(12).toString();
        message.localPath = query.value(13).toString();
        message.attachmentMetadataReady = !message.attachmentId.isEmpty()
            && !message.fileName.isEmpty() && !message.mime.isEmpty();
        message.createdAt = QDateTime::fromString(query.value(7).toString(), Qt::ISODateWithMs);
        message.state = MessageState::Pending;
        messages.append(message);
    }
    return messages;
}

void LocalStore::close()
{
    if (m_connectionName.isEmpty())
        return;
    {
        QSqlDatabase database = QSqlDatabase::database(m_connectionName, false);
        if (database.isValid())
            database.close();
    }
    QSqlDatabase::removeDatabase(m_connectionName);
    m_connectionName.clear();
    m_databasePath.clear();
    m_currentUserId.clear();
}

bool LocalStore::isOpen() const
{
    return !m_connectionName.isEmpty();
}

QString LocalStore::databasePath() const
{
    return m_databasePath;
}
