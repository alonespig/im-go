#include "managers/AvatarManager.h"

#include "managers/SessionManager.h"
#include "network/HttpClient.h"
#include "protocol/Protocol.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>

AvatarManager::AvatarManager(HttpClient *http, SessionManager *session, QObject *parent)
    : QObject(parent)
    , m_http(http)
    , m_session(session)
{
}

QString AvatarManager::cachePath(const QString &userId) const
{
    if (!m_session->isAuthenticated())
        return {};
    const QString directory = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/accounts/%1/avatars").arg(m_session->tokens().user.id);
    const QString version = m_versions.value(userId);
    if (version.isEmpty() && m_versions.contains(userId))
        return {};
    const auto suffix = QCryptographicHash::hash(version.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    return QDir(directory).filePath(QStringLiteral("%1-%2.image").arg(userId, QString::fromLatin1(suffix)));
}

void AvatarManager::request(const QString &userId)
{
    if (!m_session->isAuthenticated() || !parseDecimalId(userId))
        return;
    fetch(userId, cachePath(userId), {});
}

void AvatarManager::requestGroup(const QString &groupId, const QString &key)
{
    if (!m_session->isAuthenticated() || !parseDecimalId(groupId) || key.isEmpty())
        return;
    const auto version = QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha256).toHex().left(24);
    const auto path = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + QStringLiteral("/accounts/%1/avatars/group-%2-%3.image")
              .arg(m_session->tokens().user.id, groupId, QString::fromLatin1(version));
    fetch(groupId, path, key);
}

void AvatarManager::fetch(const QString &id, const QString &path, const QString &groupKey)
{
    if (path.isEmpty() || m_pending.contains(path))
        return;
    const auto publish = [this, id, path, groupKey]() {
        if (!groupKey.isEmpty())
            emit groupReady(id, groupKey, path);
        else if (cachePath(id) == path)
            emit ready(id, path);
    };
    if (QFileInfo::exists(path)) {
        publish();
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_pending.insert(path);
    const auto generation = m_generation;
    const auto endpoint = groupKey.isEmpty() ? QStringLiteral("/api/v1/users/%1/avatar")
                                             : QStringLiteral("/api/v1/conversations/%1/avatar");
    m_http->downloadFile(endpoint.arg(id), path,
        [](qint64, qint64) {},
        [this, path, generation, publish](const QString &) {
            if (generation != m_generation)
                return;
            m_pending.remove(path);
            publish();
        },
        [this, path, generation](int, const QString &) {
            if (generation == m_generation)
                m_pending.remove(path);
        });
}

void AvatarManager::requestProfile(const QString &userId, const QString &avatarKey)
{
    if (!m_session->isAuthenticated() || !parseDecimalId(userId))
        return;
    const QString previous = cachePath(userId);
    m_versions.insert(userId, avatarKey);
    if (!previous.isEmpty() && previous != cachePath(userId)) {
        QFile::remove(previous);
        emit ready(userId, {});
    }
    if (!avatarKey.isEmpty())
        request(userId);
}

void AvatarManager::clearAccount()
{
    ++m_generation;
    m_pending.clear();
    m_versions.clear();
}
