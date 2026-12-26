#pragma once

#include "protocol/Protocol.h"

#include <QJsonObject>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>

#include <functional>

class QNetworkReply;
class QHttpMultiPart;

class HttpClient final : public QObject {
    Q_OBJECT

public:
    using SuccessHandler = std::function<void(const QJsonObject &)>;
    using ValueSuccessHandler = std::function<void(const QJsonValue &)>;
    using ErrorHandler = std::function<void(int, const QString &)>;
    using ProgressHandler = std::function<void(qint64 received, qint64 total)>;
    using DownloadHandler = std::function<void(const QString &localPath)>;

    explicit HttpClient(const QUrl &baseUrl, QObject *parent = nullptr);

    const QUrl &baseUrl() const { return m_baseUrl; }
    void uploadAvatar(const QByteArray &image, SuccessHandler onSuccess, ErrorHandler onError);
    void setAccessToken(const QString &token);
    void clearAccessToken();
    void postJson(const QString &path, const QJsonObject &payload,
                  SuccessHandler onSuccess, ErrorHandler onError);
    void getJson(const QString &path, SuccessHandler onSuccess, ErrorHandler onError);
    void getJsonValue(const QString &path, ValueSuccessHandler onSuccess, ErrorHandler onError);
    void patchJson(const QString &path, const QJsonObject &payload,
                   SuccessHandler onSuccess, ErrorHandler onError);
    void deleteJson(const QString &path, SuccessHandler onSuccess, ErrorHandler onError);
    QNetworkReply *uploadFile(const QString &path, const QString &localFilePath,
                              ProgressHandler onProgress, SuccessHandler onSuccess, ErrorHandler onError);
    QNetworkReply *downloadFile(const QString &path, const QString &localFilePath,
                                ProgressHandler onProgress, DownloadHandler onSuccess, ErrorHandler onError);

private:
    QNetworkReply *postMultipart(const QString &path, QHttpMultiPart *multiPart,
                                 ProgressHandler onProgress, SuccessHandler onSuccess, ErrorHandler onError);
    QNetworkRequest makeRequest(const QString &path, bool jsonBody) const;
    void finishReply(QNetworkReply *reply, SuccessHandler onSuccess, ErrorHandler onError);
    void finishValueReply(QNetworkReply *reply, ValueSuccessHandler onSuccess, ErrorHandler onError);

    QUrl m_baseUrl;
    QNetworkAccessManager m_network;
    QString m_accessToken;
};
