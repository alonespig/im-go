#include "network/ServerAddress.h"
#include "protocol/FileNames.h"
#include "protocol/Protocol.h"

#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <limits>

class ProtocolTest final : public QObject {
    Q_OBJECT

private slots:
    void serverAddressSelection()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto file = dir.filePath("server.ini");
        const auto local = ServerAddress::load(file);
        QCOMPARE(ServerAddress::storageName(local), QStringLiteral("GoIM"));
        QFile installed(file);
        QVERIFY(installed.open(QIODevice::WriteOnly));
        installed.write("[network]\r\nserver=https://im.example.com:443/\r\n");
        installed.close();
        QCOMPARE(ServerAddress::load(file), QUrl("https://im.example.com"));
        const auto remote = ServerAddress::parse("https://im.example.com:8443/chat/");
        QCOMPARE(remote.toString(), QStringLiteral("https://im.example.com:8443/chat"));
        QVERIFY(ServerAddress::save(file, remote));
        QCOMPARE(ServerAddress::load(file), remote);
        QCOMPARE(ServerAddress::load(file, "http://127.0.0.1:8080/"), local);
        QCOMPARE(ServerAddress::load(file), remote);
        QVERIFY(ServerAddress::storageName(remote) != ServerAddress::storageName(local));
        for (const auto &bad : {"", "im.test", "ws://im.test", "https://", "http://im.test:0", "http://im.test:",
                                "https://im.test:99999", "https://a:b@im.test", "http://a?b", "https://a#b"})
            QVERIFY2(ServerAddress::parse(bad).isEmpty(), bad);
    }

    void acceptsCanonicalDecimalId()
    {
        quint64 value = 0;
        QVERIFY(parseDecimalId(QStringLiteral("18446744073709551615"), &value));
        QCOMPARE(value, std::numeric_limits<quint64>::max());
        QVERIFY(!parseDecimalId(QStringLiteral("0")));
        QVERIFY(!parseDecimalId(QStringLiteral("01")));
        QVERIFY(!parseDecimalId(QStringLiteral("-1")));
        QVERIFY(!parseDecimalId(QStringLiteral("12x")));
    }

    void comparesSequenceNumerically()
    {
        QVERIFY(seqGreater(10, 9));
        QVERIFY(!seqGreater(9, 10));
        QVERIFY(!seqGreater(10, 10));
    }

    void parsesUnifiedEnvelope()
    {
        const QByteArray body = R"({"code":0,"message":"ok","data":{"id":"42"},"request_id":"r1"})";
        const ApiEnvelope envelope = parseEnvelope(body);
        QVERIFY(envelope.valid);
        QCOMPARE(envelope.code, 0);
        QCOMPARE(envelope.data.value(QStringLiteral("id")).toString(), QStringLiteral("42"));
        QCOMPARE(envelope.requestId, QStringLiteral("r1"));
    }

    void rejectsMalformedEnvelope()
    {
        QVERIFY(!parseEnvelope(QByteArrayLiteral("not-json")).valid);
        QVERIFY(!parseEnvelope(QByteArrayLiteral("{\"code\":0}")).valid);
    }

    void parsesUnifiedAttachmentMetadataAndPreview()
    {
        const QJsonObject object{
            {QStringLiteral("id"), QStringLiteral("123")},
            {QStringLiteral("conversation_id"), QStringLiteral("7")},
            {QStringLiteral("sender_id"), QStringLiteral("2")},
            {QStringLiteral("client_msg_id"), QStringLiteral("550e8400-e29b-41d4-a716-446655440000")},
            {QStringLiteral("seq"), QStringLiteral("42")},
            {QStringLiteral("msg_type"), 3},
            {QStringLiteral("content"), QJsonObject{{QStringLiteral("attachment_id"), QStringLiteral("901")}}},
            {QStringLiteral("attachment"), QJsonObject{
                {QStringLiteral("id"), QStringLiteral("901")},
                {QStringLiteral("file_name"), QStringLiteral("实验报告_v2.0.pdf")},
                {QStringLiteral("mime"), QStringLiteral("application/pdf")},
                {QStringLiteral("size_bytes"), QStringLiteral("1742822")},
            }},
            {QStringLiteral("created_at"), QStringLiteral("2026-12-26T08:00:00.000Z")},
        };
        const ChatMessage message = parseMessageObject(object);
        QCOMPARE(message.kind, MessageKind::File);
        QVERIFY(message.attachmentMetadataReady);
        QCOMPARE(message.fileName, QStringLiteral("实验报告_v2.0.pdf"));
        QCOMPARE(message.mime, QStringLiteral("application/pdf"));
        QCOMPARE(message.fileSize, qint64(1742822));
        QCOMPARE(messagePreview(message), QStringLiteral("[文件] 实验报告_v2.0.pdf"));
    }

    void sanitizesDownloadNamesAndAvoidsOverwrite()
    {
        QCOMPARE(safeDownloadFileName(QStringLiteral("../../报告?.pdf"), QStringLiteral("901")),
                 QStringLiteral("报告_.pdf"));
        QVERIFY(safeDownloadFileName(QStringLiteral("CON.txt"), QStringLiteral("1"))
                    .startsWith(QLatin1Char('_')));
        QCOMPARE(safeDownloadFileName(QStringLiteral("..\\..\\"), QStringLiteral("901")),
                 QStringLiteral("attachment-901"));

        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString first = uniqueDownloadPath(directory.path(), QStringLiteral("archive.tar.gz"));
        QFile firstFile(first);
        QVERIFY(firstFile.open(QIODevice::WriteOnly));
        firstFile.write("x");
        firstFile.close();
        const QString second = uniqueDownloadPath(directory.path(), QStringLiteral("archive.tar.gz"));
        QCOMPARE(QFileInfo(second).fileName(), QStringLiteral("archive.tar (1).gz"));
    }
};

QTEST_MAIN(ProtocolTest)
#include "tst_protocol.moc"
