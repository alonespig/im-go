#include "network/HttpClient.h"

#include <QNetworkReply>
#include <QNetworkRequest>

namespace {
constexpr int kTransferTimeoutMs = 15000;
}

HttpClient::HttpClient(const QUrl &baseUrl, QObject *parent)
    : QObject(parent)
    , m_baseUrl(baseUrl)
{
    m_network.setTransferTimeout(kTransferTimeoutMs);
}

void HttpClient::setAccessToken(const QString &token)
{
    m_accessToken = token;
}

void HttpClient::clearAccessToken()
{
    m_accessToken.clear();
}

QNetworkRequest HttpClient::makeRequest(const QString &path, bool jsonBody) const
{
    QUrl url = m_baseUrl;
    QString basePath = url.path();
    if (basePath.endsWith(QLatin1Char('/')))
        basePath.chop(1);
    url.setPath(basePath + path);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader,
                      jsonBody ? QStringLiteral("application/json") : QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    if (!m_accessToken.isEmpty())
        request.setRawHeader("Authorization", QByteArray("Bearer ") + m_accessToken.toUtf8());
    return request;
}

void HttpClient::postJson(const QString &path, const QJsonObject &payload,
                          SuccessHandler onSuccess, ErrorHandler onError)
{
    QNetworkReply *reply = m_network.post(makeRequest(path, true), QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onSuccess = std::move(onSuccess), onError = std::move(onError)]() {
        finishReply(reply, onSuccess, onError);
    });
}

void HttpClient::getJson(const QString &path, SuccessHandler onSuccess, ErrorHandler onError)
{
    QNetworkReply *reply = m_network.get(makeRequest(path, false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onSuccess = std::move(onSuccess), onError = std::move(onError)]() {
        finishReply(reply, onSuccess, onError);
    });
}

void HttpClient::getJsonValue(const QString &path, ValueSuccessHandler onSuccess, ErrorHandler onError)
{
    QNetworkReply *reply = m_network.get(makeRequest(path, false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onSuccess = std::move(onSuccess), onError = std::move(onError)]() {
        finishValueReply(reply, onSuccess, onError);
    });
}

void HttpClient::finishReply(QNetworkReply *reply, SuccessHandler onSuccess, ErrorHandler onError)
{
    const QByteArray body = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError networkError = reply->error();
    const QString networkMessage = reply->errorString();
    reply->deleteLater();

    const ApiEnvelope envelope = parseEnvelope(body);
    if (envelope.valid && envelope.code == 0 && httpStatus >= 200 && httpStatus < 300) {
        onSuccess(envelope.data);
        return;
    }
    if (envelope.valid) {
        onError(envelope.code, envelope.message);
        return;
    }
    if (networkError != QNetworkReply::NoError) {
        onError(-1, QStringLiteral("网络连接失败：%1").arg(networkMessage));
        return;
    }
    onError(-2, QStringLiteral("服务器返回了无法识别的响应（HTTP %1）").arg(httpStatus));
}

void HttpClient::finishValueReply(QNetworkReply *reply, ValueSuccessHandler onSuccess, ErrorHandler onError)
{
    const QByteArray body = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QNetworkReply::NetworkError networkError = reply->error();
    const QString networkMessage = reply->errorString();
    reply->deleteLater();
    const ApiEnvelope envelope = parseEnvelope(body);
    if (envelope.valid && envelope.code == 0 && httpStatus >= 200 && httpStatus < 300) {
        onSuccess(envelope.dataValue);
        return;
    }
    if (envelope.valid) {
        onError(envelope.code, envelope.message);
        return;
    }
    if (networkError != QNetworkReply::NoError)
        onError(-1, QStringLiteral("网络连接失败：%1").arg(networkMessage));
    else
        onError(-2, QStringLiteral("服务器返回了无法识别的响应（HTTP %1）").arg(httpStatus));
}
