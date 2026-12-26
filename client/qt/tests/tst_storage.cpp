#include "storage/LocalStore.h"

#include <QFile>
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
};

QTEST_MAIN(StorageTest)
#include "tst_storage.moc"
