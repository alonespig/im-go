#pragma once

#include "protocol/Protocol.h"

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrl>

#include <functional>

class HttpClient final : public QObject {
    Q_OBJECT

public:
    using SuccessHandler = std::function<void(const QJsonObject &)>;
    using ErrorHandler = std::function<void(int, const QString &)>;

    explicit HttpClient(const QUrl &baseUrl, QObject *parent = nullptr);

    void setAccessToken(const QString &token);
    void clearAccessToken();
    void postJson(const QString &path, const QJsonObject &payload,
                  SuccessHandler onSuccess, ErrorHandler onError);
    void getJson(const QString &path, SuccessHandler onSuccess, ErrorHandler onError);

private:
    QNetworkRequest makeRequest(const QString &path, bool jsonBody) const;
    void finishReply(QNetworkReply *reply, SuccessHandler onSuccess, ErrorHandler onError);

    QUrl m_baseUrl;
    QNetworkAccessManager m_network;
    QString m_accessToken;
};
