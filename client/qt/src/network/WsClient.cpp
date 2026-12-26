#include "network/WsClient.h"

#include "protocol/Protocol.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QUuid>

namespace {
constexpr int kMaxReconnectDelayMs = 30000;
}

WsClient::WsClient(const QUrl &httpBaseUrl, QObject *parent)
    : QObject(parent)
    , m_endpoint(httpBaseUrl)
{
    m_endpoint.setScheme(httpBaseUrl.scheme() == QStringLiteral("https") ? QStringLiteral("wss") : QStringLiteral("ws"));
    QString path = httpBaseUrl.path();
    if (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    m_endpoint.setPath(path + QStringLiteral("/ws"));
    m_reconnectTimer.setSingleShot(true);

    connect(&m_socket, &QWebSocket::textMessageReceived, this, &WsClient::handleText);
    connect(&m_socket, &QWebSocket::disconnected, this, [this]() {
        m_ready = false;
        emit connectionStatusChanged(QStringLiteral("连接已断开"));
        if (!m_manualDisconnect)
            scheduleReconnect();
    });
    connect(&m_socket, QOverload<QAbstractSocket::SocketError>::of(&QWebSocket::errorOccurred), this,
            [this](QAbstractSocket::SocketError) {
        if (!m_manualDisconnect) {
            const QString error = m_socket.errorString();
            if (error.contains(QStringLiteral("401"), Qt::CaseInsensitive)
                || error.contains(QStringLiteral("Unauthorized"), Qt::CaseInsensitive)
                || error.contains(QStringLiteral("Forbidden"), Qt::CaseInsensitive)) {
                m_reconnectTimer.stop();
                emit authenticationRequired(error);
            } else {
                emit transportError(error);
                scheduleReconnect();
            }
        }
    });
    connect(&m_reconnectTimer, &QTimer::timeout, this, &WsClient::openSocket);
}

void WsClient::connectWithToken(const QString &accessToken)
{
    m_accessToken = accessToken;
    m_manualDisconnect = false;
    m_reconnectAttempt = 0;
    m_reconnectTimer.stop();
    openSocket();
}

void WsClient::openSocket()
{
    if (m_accessToken.isEmpty() || m_manualDisconnect)
        return;
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.abort();
    emit connectionStatusChanged(QStringLiteral("正在连接"));
    QNetworkRequest request(m_endpoint);
    request.setRawHeader("Authorization", QByteArray("Bearer ") + m_accessToken.toUtf8());
    m_socket.open(request);
}

void WsClient::disconnectFromServer()
{
    m_manualDisconnect = true;
    m_ready = false;
    m_reconnectTimer.stop();
    m_accessToken.clear();
    if (m_socket.state() != QAbstractSocket::UnconnectedState)
        m_socket.close(QWebSocketProtocol::CloseCodeNormal, QStringLiteral("logout"));
}

bool WsClient::isReady() const
{
    return m_ready;
}

void WsClient::sendText(const QString &conversationId, const QString &clientMsgId, const QString &text)
{
    if (!m_ready) {
        emit transportError(QStringLiteral("实时连接尚未就绪，消息已保存在本机等待重发"));
        return;
    }
    const QJsonObject payload{
        {QStringLiteral("client_msg_id"), clientMsgId},
        {QStringLiteral("conversation_id"), conversationId},
        {QStringLiteral("msg_type"), QStringLiteral("text")},
        {QStringLiteral("content"), QJsonObject{{QStringLiteral("text"), text}}},
    };
    const QJsonObject envelope = buildEnvelope(QStringLiteral("message.send"), clientMsgId, payload);
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(envelope).toJson(QJsonDocument::Compact)));
}

void WsClient::sendAttachment(const QString &conversationId, const QString &clientMsgId,
                              MessageKind kind, const QString &attachmentId)
{
    if (!m_ready) {
        emit transportError(QStringLiteral("实时连接尚未就绪，附件消息已保存在本机等待重发"));
        return;
    }
    const QString type = kind == MessageKind::Image ? QStringLiteral("image") : QStringLiteral("file");
    const QJsonObject payload{
        {QStringLiteral("client_msg_id"), clientMsgId},
        {QStringLiteral("conversation_id"), conversationId},
        {QStringLiteral("msg_type"), type},
        {QStringLiteral("content"), QJsonObject{{QStringLiteral("attachment_id"), attachmentId}}},
    };
    const QJsonObject envelope = buildEnvelope(QStringLiteral("message.send"), clientMsgId, payload);
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(envelope).toJson(QJsonDocument::Compact)));
}

void WsClient::sendDelivered(const QString &conversationId, const QString &throughSeq)
{
    sendAck(QStringLiteral("message.delivered"), conversationId, throughSeq);
}

void WsClient::sendRead(const QString &conversationId, const QString &throughSeq)
{
    sendAck(QStringLiteral("message.read"), conversationId, throughSeq);
}

void WsClient::sendAck(const QString &type, const QString &conversationId, const QString &throughSeq)
{
    if (!m_ready)
        return;
    const QJsonObject payload{
        {QStringLiteral("conversation_id"), conversationId},
        {QStringLiteral("through_seq"), throughSeq},
    };
    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QJsonObject envelope = buildEnvelope(type, requestId, payload);
    m_socket.sendTextMessage(QString::fromUtf8(QJsonDocument(envelope).toJson(QJsonDocument::Compact)));
}

void WsClient::handleText(const QString &payload)
{
    const QJsonDocument document = QJsonDocument::fromJson(payload.toUtf8());
    if (!document.isObject())
        return;
    const QJsonObject envelope = document.object();
    if (envelope.value(QStringLiteral("v")).toInt() != 1)
        return;
    const QString type = envelope.value(QStringLiteral("type")).toString();
    const QString requestId = envelope.value(QStringLiteral("request_id")).toString();
    const QJsonObject data = envelope.value(QStringLiteral("data")).toObject();

    if (type == QStringLiteral("auth.ready")) {
        m_ready = true;
        m_reconnectAttempt = 0;
        emit ready(data.value(QStringLiteral("node_id")).toString(),
                   data.value(QStringLiteral("conn_id")).toString());
        emit connectionStatusChanged(QStringLiteral("在线"));
        return;
    }
    if (type == QStringLiteral("message.accepted")) {
        emit messageAccepted(data.value(QStringLiteral("client_msg_id")).toString(),
                             data.value(QStringLiteral("message_id")).toString(),
                             data.value(QStringLiteral("seq")).toString());
        return;
    }
    if (type == QStringLiteral("message.push")) {
        ChatMessage message;
        message.id = data.value(QStringLiteral("id")).toString();
        message.clientMsgId = data.value(QStringLiteral("client_msg_id")).toString();
        message.conversationId = data.value(QStringLiteral("conversation_id")).toString();
        message.senderId = data.value(QStringLiteral("sender_id")).toString();
        message.seq = data.value(QStringLiteral("seq")).toString();
        const QJsonObject content = data.value(QStringLiteral("content")).toObject();
        message.text = content.value(QStringLiteral("text")).toString();
        message.attachmentId = content.value(QStringLiteral("attachment_id")).toString();
        const int msgType = data.value(QStringLiteral("msg_type")).toInt(1);
        message.kind = msgType == 2 ? MessageKind::Image : msgType == 3 ? MessageKind::File
                                                                      : msgType == 4 ? MessageKind::System : MessageKind::Text;
        message.createdAt = QDateTime::fromString(data.value(QStringLiteral("created_at")).toString(), Qt::ISODateWithMs);
        message.state = MessageState::Received;
        emit messagePushed(message);
        return;
    }
    if (type == QStringLiteral("error")) {
        emit serverError(requestId,
                         data.value(QStringLiteral("code")).toInt(),
                         data.value(QStringLiteral("message")).toString(),
                         data.value(QStringLiteral("retryable")).toBool());
    }
}

void WsClient::scheduleReconnect()
{
    if (m_manualDisconnect || m_reconnectTimer.isActive())
        return;
    const int exponent = qMin(m_reconnectAttempt, 5);
    int delay = qMin(1000 << exponent, kMaxReconnectDelayMs);
    delay += QRandomGenerator::global()->bounded(0, 251);
    ++m_reconnectAttempt;
    emit connectionStatusChanged(QStringLiteral("重连中"));
    m_reconnectTimer.start(delay);
}
