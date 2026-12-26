#include "network/HttpClient.h"

#include <QNetworkReply>
#include <QNetworkRequest>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QMimeDatabase>
#include <QSaveFile>
#include <memory>

namespace {
constexpr int kTransferTimeoutMs = 15000;

struct DownloadState {
    qint64 written = 0;
    qint64 expected = -1;
    bool writeFailed = false;
    QString writeError;
};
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
    const int queryIndex = path.indexOf(QLatin1Char('?'));
    const QString pathPart = queryIndex >= 0 ? path.left(queryIndex) : path;
    const QString queryPart = queryIndex >= 0 ? path.mid(queryIndex + 1) : QString();
    url.setPath(basePath + pathPart);
    url.setQuery(queryPart, QUrl::StrictMode);

    QNetworkRequest request(url);
    if (jsonBody)
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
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

void HttpClient::patchJson(const QString &path, const QJsonObject &payload,
                           SuccessHandler onSuccess, ErrorHandler onError)
{
    QNetworkReply *reply = m_network.sendCustomRequest(
        makeRequest(path, true), QByteArray("PATCH"),
        QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onSuccess = std::move(onSuccess), onError = std::move(onError)]() {
        finishReply(reply, onSuccess, onError);
    });
}

void HttpClient::deleteJson(const QString &path, SuccessHandler onSuccess, ErrorHandler onError)
{
    QNetworkReply *reply = m_network.deleteResource(makeRequest(path, false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onSuccess = std::move(onSuccess), onError = std::move(onError)]() {
        finishReply(reply, onSuccess, onError);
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

QNetworkReply *HttpClient::uploadFile(const QString &path, const QString &localFilePath,
                                      ProgressHandler onProgress, SuccessHandler onSuccess, ErrorHandler onError)
{
    auto *file = new QFile(localFilePath);
    if (!file->open(QIODevice::ReadOnly)) {
        const QString message = QStringLiteral("无法读取文件：%1").arg(file->errorString());
        delete file;
        onError(-3, message);
        return nullptr;
    }
    auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart filePart;
    const QFileInfo info(localFilePath);
    const QString safeName = info.fileName().remove(QLatin1Char('"'));
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"file\"; filename=\"%1\"").arg(safeName));
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QMimeDatabase().mimeTypeForFile(info).name());
    file->setParent(multiPart);
    filePart.setBodyDevice(file);
    multiPart->append(filePart);
    return postMultipart(path, multiPart, std::move(onProgress), std::move(onSuccess), std::move(onError));
}

void HttpClient::uploadAvatar(const QByteArray &image, SuccessHandler onSuccess, ErrorHandler onError)
{
    auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart part;
    const auto mime = QMimeDatabase().mimeTypeForData(image);
    part.setHeader(QNetworkRequest::ContentDispositionHeader,
                   QStringLiteral("form-data; name=\"file\"; filename=\"avatar.%1\"").arg(mime.preferredSuffix()));
    part.setHeader(QNetworkRequest::ContentTypeHeader, mime.name());
    part.setBody(image);
    multiPart->append(part);
    postMultipart(QStringLiteral("/api/v1/users/me/avatar"), multiPart, {}, std::move(onSuccess), std::move(onError));
}

QNetworkReply *HttpClient::postMultipart(const QString &path, QHttpMultiPart *multiPart,
                                          ProgressHandler onProgress, SuccessHandler onSuccess, ErrorHandler onError)
{
    QNetworkRequest request = makeRequest(path, false);
    QNetworkReply *reply = m_network.post(request, multiPart);
    multiPart->setParent(reply);
    if (onProgress)
        connect(reply, &QNetworkReply::uploadProgress, this, std::move(onProgress));
    connect(reply, &QNetworkReply::finished, this, [this, reply, onSuccess = std::move(onSuccess), onError = std::move(onError)]() {
        finishReply(reply, onSuccess, onError);
    });
    return reply;
}

QNetworkReply *HttpClient::downloadFile(const QString &path, const QString &localFilePath,
                                        ProgressHandler onProgress, DownloadHandler onSuccess, ErrorHandler onError)
{
    auto file = std::make_shared<QSaveFile>(localFilePath);
    if (!file->open(QIODevice::WriteOnly)) {
        onError(-3, QStringLiteral("无法写入文件：%1").arg(file->errorString()));
        return nullptr;
    }
    auto state = std::make_shared<DownloadState>();
    QNetworkReply *requestReply = m_network.get(makeRequest(path, false));
    connect(requestReply, &QNetworkReply::readyRead, this, [requestReply, file, state]() {
        if (state->writeFailed)
            return;
        const QByteArray chunk = requestReply->readAll();
        const qint64 written = file->write(chunk);
        if (written != chunk.size()) {
            state->writeFailed = true;
            state->writeError = file->errorString();
            requestReply->abort();
            return;
        }
        state->written += written;
    });
    connect(requestReply, &QNetworkReply::downloadProgress, this, [onProgress, state](qint64 received, qint64 total) {
        if (total >= 0)
            state->expected = total;
        onProgress(received, total);
    });
    connect(requestReply, &QNetworkReply::finished, this,
            [requestReply, onSuccess = std::move(onSuccess), onError = std::move(onError), file, state,
             localFilePath]() mutable {
        const QByteArray remaining = requestReply->readAll();
        if (!state->writeFailed && !remaining.isEmpty()) {
            const qint64 written = file->write(remaining);
            if (written != remaining.size()) {
                state->writeFailed = true;
                state->writeError = file->errorString();
            } else {
                state->written += written;
            }
        }
        const int status = requestReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QNetworkReply::NetworkError networkError = requestReply->error();
        const QString networkMessage = requestReply->errorString();
        requestReply->deleteLater();
        if (state->writeFailed) {
            file->cancelWriting();
            onError(-3, QStringLiteral("保存文件失败：%1").arg(state->writeError));
            return;
        }
        if (networkError != QNetworkReply::NoError || status < 200 || status >= 300) {
            const ApiEnvelope envelope = parseEnvelope(remaining);
            file->cancelWriting();
            if (envelope.valid)
                onError(envelope.code, envelope.message);
            else
                onError(-1, QStringLiteral("下载失败：%1").arg(networkMessage));
            return;
        }
        if (state->expected >= 0 && state->written != state->expected) {
            file->cancelWriting();
            onError(-4, QStringLiteral("下载内容不完整：应为 %1 字节，实际写入 %2 字节")
                            .arg(state->expected).arg(state->written));
            return;
        }
        if (!file->commit()) {
            onError(-3, QStringLiteral("保存文件失败：%1").arg(file->errorString()));
            return;
        }
        onSuccess(localFilePath);
    });
    return requestReply;
}
