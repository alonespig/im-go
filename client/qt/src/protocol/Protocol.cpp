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

ChatMessage parseMessageObject(const QJsonObject &object)
{
    ChatMessage message;
    message.id = object.value(QStringLiteral("id")).toString();
    message.clientMsgId = object.value(QStringLiteral("client_msg_id")).toString();
    message.conversationId = object.value(QStringLiteral("conversation_id")).toString();
    message.senderId = object.value(QStringLiteral("sender_id")).toString();
    message.seq = object.value(QStringLiteral("seq")).toString();
    const QJsonObject content = object.value(QStringLiteral("content")).toObject();
    message.text = content.value(QStringLiteral("text")).toString();
    message.attachmentId = content.value(QStringLiteral("attachment_id")).toString();
    const int msgType = object.value(QStringLiteral("msg_type")).toInt(1);
    message.kind = msgType == 2 ? MessageKind::Image : msgType == 3 ? MessageKind::File
                                                                    : msgType == 4 ? MessageKind::System
                                                                                   : MessageKind::Text;
    const QJsonObject attachment = object.value(QStringLiteral("attachment")).toObject();
    if (!attachment.isEmpty()) {
        message.attachmentMetadataReady = true;
        const QString metadataID = attachment.value(QStringLiteral("id")).toString();
        if (message.attachmentId.isEmpty())
            message.attachmentId = metadataID;
        message.fileName = attachment.value(QStringLiteral("file_name")).toString();
        message.mime = attachment.value(QStringLiteral("mime")).toString();
        bool sizeOK = false;
        message.fileSize = attachment.value(QStringLiteral("size_bytes")).toString().toLongLong(&sizeOK);
        if (!sizeOK)
            message.fileSize = 0;
    } else if (!message.attachmentId.isEmpty()) {
        // 兼容旧服务端和本地历史：只接受服务端授权响应中的 file_name，不把附件 ID 当名称。
        message.fileName = content.value(QStringLiteral("file_name")).toString();
        message.mime = content.value(QStringLiteral("mime")).toString();
        message.fileSize = content.value(QStringLiteral("file_size")).toVariant().toLongLong();
    }
    message.createdAt = QDateTime::fromString(object.value(QStringLiteral("created_at")).toString(),
                                                Qt::ISODateWithMs);
    return message;
}

QString messagePreview(const ChatMessage &message)
{
    switch (message.kind) {
    case MessageKind::Image:
        return message.fileName.isEmpty() ? QStringLiteral("[图片]")
                                          : QStringLiteral("[图片] %1").arg(message.fileName);
    case MessageKind::File:
        return message.fileName.isEmpty() ? QStringLiteral("[文件]")
                                          : QStringLiteral("[文件] %1").arg(message.fileName);
    case MessageKind::System:
        return message.text.isEmpty() ? QStringLiteral("[系统消息]") : message.text;
    case MessageKind::Text:
        return message.text;
    }
    return message.text;
}
