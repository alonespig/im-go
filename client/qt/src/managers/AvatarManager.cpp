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
    const QString path = cachePath(userId);
    if (path.isEmpty() || m_pending.contains(path))
        return;
    if (QFileInfo::exists(path)) {
        emit ready(userId, path);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_pending.insert(path);
    const auto generation = m_generation;
    m_http->downloadFile(QStringLiteral("/api/v1/users/%1/avatar").arg(userId), path,
        [](qint64, qint64) {},
        [this, userId, path, generation](const QString &savedPath) {
            if (generation != m_generation)
                return;
            m_pending.remove(path);
            if (cachePath(userId) == path)
                emit ready(userId, savedPath);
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
