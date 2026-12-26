#pragma once

#include <QCryptographicHash>
#include <QSettings>
#include <QUrl>

namespace ServerAddress {
inline const QString defaultAddress = QStringLiteral("http://127.0.0.1:8080");

inline QUrl parse(const QString &text)
{
    const QString value = text.trimmed();
    QUrl url(value, QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != QStringLiteral("http") && url.scheme() != QStringLiteral("https"))
        || url.host().isEmpty() || url.port() == 0 || url.hasQuery() || url.hasFragment()
        || value.contains(QLatin1Char('@')) || value.section(QLatin1Char('/'), 2, 2).endsWith(QLatin1Char(':')))
        return {};
    if (url.path() == QStringLiteral("/"))
        url.setPath({});
    if ((url.scheme() == QStringLiteral("http") && url.port() == 80)
        || (url.scheme() == QStringLiteral("https") && url.port() == 443))
        url.setPort(-1);
    return url.adjusted(QUrl::StripTrailingSlash);
}

inline QUrl load(const QString &file, const QString &overrideAddress = {})
{
    if (!overrideAddress.isNull())
        return parse(overrideAddress);
    QSettings settings(file, QSettings::IniFormat);
    const auto value = settings.value(QStringLiteral("network/server"), defaultAddress).toString();
    return settings.status() == QSettings::NoError ? parse(value) : QUrl();
}

inline bool save(const QString &file, const QUrl &url)
{
    if (url.isEmpty())
        return false;
    QSettings settings(file, QSettings::IniFormat);
    settings.setValue(QStringLiteral("network/server"), url.toString(QUrl::FullyEncoded));
    settings.sync();
    return settings.status() == QSettings::NoError;
}

// 不同服务端的账号 ID 可能相同，隔离缓存和待发消息。默认地址沿用旧目录。
inline QString storageName(const QUrl &url)
{
    if (url == QUrl(defaultAddress))
        return QStringLiteral("GoIM");
    const auto digest = QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha256);
    return QStringLiteral("GoIM-") + QString::fromLatin1(digest.toHex().left(24));
}
}
