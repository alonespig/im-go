#include "storage/LocalStore.h"

#include <QDir>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class StorageTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
    }

    void pendingAcceptAndGapDoNotAdvanceContiguousCursor()
    {
        QTemporaryDir dataRoot;
        QVERIFY(dataRoot.isValid());
        LocalStore store(dataRoot.path());
        QString error;
        const QString userId = QStringLiteral("987654321");
        QVERIFY2(store.openForAccount(userId, &error), qPrintable(error));
        const QString path = store.databasePath();

        ChatMessage pending;
        pending.clientMsgId = QStringLiteral("550e8400-e29b-41d4-a716-446655440201");
        pending.conversationId = QStringLiteral("77");
        pending.senderId = userId;
        pending.text = QStringLiteral("待发送");
        pending.createdAt = QDateTime::currentDateTimeUtc();
        QVERIFY2(store.savePendingMessage(pending, &error), qPrintable(error));
        QCOMPARE(store.pendingMessages().size(), 1);

        QVERIFY2(store.markMessageAccepted(pending.clientMsgId, QStringLiteral("100"), QStringLiteral("1"), &error),
                 qPrintable(error));
        QCOMPARE(store.lastContiguousSeq(QStringLiteral("77"), QStringLiteral("0")), QStringLiteral("1"));
        QCOMPARE(store.pendingMessages().size(), 0);

        ChatMessage gap = pending;
        gap.clientMsgId = QStringLiteral("550e8400-e29b-41d4-a716-446655440203");
        gap.id = QStringLiteral("102");
        gap.seq = QStringLiteral("3");
        gap.senderId = QStringLiteral("2");
        gap.text = QStringLiteral("乱序到达");
        gap.state = MessageState::Received;
        QVERIFY2(store.saveIncomingMessage(gap, &error, false), qPrintable(error));
        QCOMPARE(store.lastContiguousSeq(QStringLiteral("77"), QStringLiteral("0")), QStringLiteral("1"));

        ChatMessage missing = gap;
        missing.clientMsgId = QStringLiteral("550e8400-e29b-41d4-a716-446655440202");
        missing.id = QStringLiteral("101");
        missing.seq = QStringLiteral("2");
        QVERIFY2(store.saveIncomingMessage(missing, &error, false), qPrintable(error));
        QCOMPARE(store.lastContiguousSeq(QStringLiteral("77"), QStringLiteral("0")), QStringLiteral("3"));
        QCOMPARE(store.listMessages(QStringLiteral("77")).size(), 3);

        store.close();
        QFile::remove(path);
    }

    void mergesAuthorizedAttachmentMetadataWithoutDowngradingState()
    {
        QTemporaryDir dataRoot;
        QVERIFY(dataRoot.isValid());
        LocalStore store(dataRoot.path());
        QString error;
        const QString userId = QStringLiteral("987654322");
        QVERIFY2(store.openForAccount(userId, &error), qPrintable(error));

        ChatMessage pending;
        pending.clientMsgId = QStringLiteral("550e8400-e29b-41d4-a716-446655440300");
        pending.conversationId = QStringLiteral("88");
        pending.senderId = userId;
        pending.kind = MessageKind::File;
        pending.attachmentId = QStringLiteral("901");
        pending.fileName = QStringLiteral("实验报告_v2.0.pdf");
        pending.mime = QStringLiteral("application/pdf");
        pending.fileSize = 1742822;
        pending.localPath = QStringLiteral("C:/Users/test/实验报告_v2.0.pdf");
        pending.createdAt = QDateTime::currentDateTimeUtc();
        QVERIFY2(store.savePendingMessage(pending, &error), qPrintable(error));

        ChatMessage history = pending;
        history.id = QStringLiteral("200");
        history.seq = QStringLiteral("1");
        history.fileName.clear();
        history.mime.clear();
        history.fileSize = 0;
        history.localPath.clear();
        history.attachmentMetadataReady = false;
        history.state = MessageState::Received;
        bool inserted = true;
        QVERIFY2(store.saveIncomingMessage(history, &error, false, &inserted), qPrintable(error));
        QVERIFY(!inserted);
        QCOMPARE(store.pendingMessages().size(), 0);
        QVector<ChatMessage> messages = store.listMessages(QStringLiteral("88"));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages[0].state, MessageState::Accepted);
        QCOMPARE(messages[0].fileName, QStringLiteral("实验报告_v2.0.pdf"));
        QCOMPARE(messages[0].mime, QStringLiteral("application/pdf"));
        QCOMPARE(messages[0].fileSize, qint64(1742822));
        QCOMPARE(messages[0].localPath, pending.localPath);

        ChatMessage remote;
        remote.id = QStringLiteral("201");
        remote.clientMsgId = QStringLiteral("550e8400-e29b-41d4-a716-446655440301");
        remote.conversationId = QStringLiteral("88");
        remote.senderId = QStringLiteral("2");
        remote.seq = QStringLiteral("2");
        remote.kind = MessageKind::Image;
        remote.attachmentId = QStringLiteral("902");
        remote.fileName = QStringLiteral("截图.webp");
        remote.mime = QStringLiteral("image/webp");
        remote.fileSize = 4096;
        remote.attachmentMetadataReady = true;
        remote.createdAt = QDateTime::currentDateTimeUtc();
        inserted = false;
        QVERIFY2(store.saveIncomingMessage(remote, &error, true, &inserted), qPrintable(error));
        QVERIFY(inserted);
        const QString savedPath = QStringLiteral("C:/Users/test/下载/截图.webp");
        QVERIFY2(store.saveAttachmentLocalPath(QStringLiteral("902"), savedPath, &error), qPrintable(error));
        messages = store.listMessages(QStringLiteral("88"));
        QCOMPARE(messages.size(), 2);
        QCOMPARE(messages[1].localPath, savedPath);
        QVERIFY2(store.markConversationRead(QStringLiteral("88"), QStringLiteral("2"), &error),
                 qPrintable(error));
    }

    void migratesVersionOneMessageColumns()
    {
        QTemporaryDir dataRoot;
        QVERIFY(dataRoot.isValid());
        const QString userId = QStringLiteral("987654323");
        QDir directory(dataRoot.path() + QStringLiteral("/accounts"));
        QVERIFY(directory.mkpath(QStringLiteral(".")));
        const QString path = directory.filePath(QStringLiteral("account-%1.sqlite").arg(userId));
        {
            QSqlDatabase legacy = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("legacy-v1"));
            legacy.setDatabaseName(path);
            QVERIFY(legacy.open());
            QSqlQuery query(legacy);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE local_conversations (conv_id TEXT PRIMARY KEY, name TEXT, type INTEGER NOT NULL DEFAULT 1, "
                "avatar TEXT, joined_seq TEXT NOT NULL DEFAULT '0', last_seq TEXT NOT NULL DEFAULT '0', "
                "read_seq TEXT NOT NULL DEFAULT '0', unread_count INTEGER NOT NULL DEFAULT 0, last_message_at TEXT NULL)")));
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE local_messages (local_id INTEGER PRIMARY KEY AUTOINCREMENT, message_id TEXT UNIQUE NULL, "
                "sender_id TEXT NOT NULL, client_msg_id TEXT NOT NULL, conv_id TEXT NOT NULL, seq TEXT NULL, "
                "msg_type TEXT NOT NULL, content TEXT NOT NULL, created_at TEXT NOT NULL, state TEXT NOT NULL, "
                "UNIQUE(sender_id, client_msg_id))")));
            QVERIFY(query.exec(QStringLiteral("INSERT INTO local_conversations(conv_id) VALUES('99')")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO local_messages(message_id,sender_id,client_msg_id,conv_id,seq,msg_type,content,created_at,state) "
                "VALUES('1','2','legacy-client','99','1','file','{\"attachment_id\":\"9\",\"file_name\":\"旧文件.pdf\",\"file_size\":12}','2026-12-26T00:00:00.000Z','received')")));
            legacy.close();
        }
        QSqlDatabase::removeDatabase(QStringLiteral("legacy-v1"));

        LocalStore store(dataRoot.path());
        QString error;
        QVERIFY2(store.openForAccount(userId, &error), qPrintable(error));
        const QVector<ChatMessage> messages = store.listMessages(QStringLiteral("99"));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages[0].fileName, QStringLiteral("旧文件.pdf"));
        QCOMPARE(messages[0].fileSize, qint64(12));
    }
};

QTEST_MAIN(StorageTest)
#include "tst_storage.moc"
