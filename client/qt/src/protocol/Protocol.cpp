#include "protocol/Protocol.h"

#include <QJsonParseError>
#include <QJsonValue>

bool parseDecimalId(const QString &text, quint64 *value)
{
    if (text.isEmpty())
        return false;
    for (const QChar ch : text) {
        if (ch < QLatin1Char('0') || ch > QLatin1Char('9'))
            return false;
    }
    if (text.size() > 1 && text.front() == QLatin1Char('0'))
        return false;

    bool ok = false;
    const quint64 parsed = text.toULongLong(&ok, 10);
    if (!ok || parsed == 0)
        return false;
    if (value)
        *value = parsed;
    return true;
}

bool seqGreater(quint64 left, quint64 right)
{
    return left > right;
}

ApiEnvelope parseEnvelope(const QByteArray &body)
{
    ApiEnvelope envelope;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(body, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
        return envelope;

    const QJsonObject root = document.object();
    const QJsonValue code = root.value(QStringLiteral("code"));
    const QJsonValue message = root.value(QStringLiteral("message"));
    if (!code.isDouble() || !message.isString())
        return envelope;

    envelope.valid = true;
    envelope.code = code.toInt();
    envelope.message = message.toString();
    envelope.requestId = root.value(QStringLiteral("request_id")).toString();
    const QJsonValue data = root.value(QStringLiteral("data"));
    envelope.dataValue = data;
    if (data.isObject())
        envelope.data = data.toObject();
    return envelope;
}

QJsonObject buildEnvelope(const QString &type, const QString &requestId, const QJsonObject &data)
{
    return QJsonObject{
        {QStringLiteral("v"), 1},
        {QStringLiteral("type"), type},
        {QStringLiteral("request_id"), requestId},
        {QStringLiteral("data"), data},
    };
}
