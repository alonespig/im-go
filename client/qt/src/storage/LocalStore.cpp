#include "storage/LocalStore.h"

#include "protocol/Protocol.h"

#include <QDir>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QUuid>
#include <QVariant>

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

    const QString directory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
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
                       "state TEXT NOT NULL, UNIQUE(sender_id, client_msg_id), "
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
    query.exec(QStringLiteral("PRAGMA user_version = 1"));
    return true;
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
}

bool LocalStore::isOpen() const
{
    return !m_connectionName.isEmpty();
}

QString LocalStore::databasePath() const
{
    return m_databasePath;
}
