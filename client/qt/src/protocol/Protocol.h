#pragma once

#include "protocol/Types.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

struct ApiEnvelope {
    bool valid = false;
    int code = 0;
    QString message;
    QJsonObject data;
    QJsonValue dataValue;
    QString requestId;
};

// parseDecimalId 只接受规范无符号十进制字符串，拒绝负号、空串和溢出。
bool parseDecimalId(const QString &text, quint64 *value = nullptr);

// seqGreater 比较两个规范十进制序号，避免 quint64 接近上限时受字符串字典序影响。
bool seqGreater(quint64 left, quint64 right);

// parseEnvelope 解析统一 Result<T>，data 非对象或 null 时得到空对象。
ApiEnvelope parseEnvelope(const QByteArray &body);

// buildEnvelope 构建当前版本的 WebSocket/HTTP 测试消息包。
QJsonObject buildEnvelope(const QString &type, const QString &requestId, const QJsonObject &data);

// parseMessageObject 统一解析 HTTP 历史与 WebSocket push 的消息字段及授权附件元数据。
ChatMessage parseMessageObject(const QJsonObject &object);

// messagePreview 生成不含内部 ID 和聊天正文敏感信息的会话摘要。
QString messagePreview(const ChatMessage &message);
