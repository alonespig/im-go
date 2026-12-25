#include "protocol/Protocol.h"

#include <QtTest>
#include <limits>

class ProtocolTest final : public QObject {
    Q_OBJECT

private slots:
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
};

QTEST_MAIN(ProtocolTest)
#include "tst_protocol.moc"
