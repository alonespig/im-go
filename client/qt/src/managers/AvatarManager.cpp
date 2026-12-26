#include "managers/AvatarManager.h"

#include "managers/SessionManager.h"
#include "network/HttpClient.h"
#include "protocol/Protocol.h"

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
    return QDir(directory).filePath(QStringLiteral("%1.image").arg(userId));
}

void AvatarManager::request(const QString &userId)
{
    if (!m_session->isAuthenticated() || !parseDecimalId(userId) || m_pending.contains(userId))
        return;
    const QString path = cachePath(userId);
    if (path.isEmpty())
        return;
    if (QFileInfo::exists(path)) {
        emit ready(userId, path);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    m_pending.insert(userId);
    m_http->downloadFile(QStringLiteral("/api/v1/users/%1/avatar").arg(userId), path,
        [](qint64, qint64) {},
        [this, userId, path](const QString &savedPath) {
            m_pending.remove(userId);
            m_paths.insert(userId, savedPath);
            emit ready(userId, savedPath);
        },
        [this, userId](int, const QString &) {
            m_pending.remove(userId);
        });
}

void AvatarManager::refresh(const QString &userId)
{
    const QString path = cachePath(userId);
    if (!path.isEmpty())
        QFile::remove(path);
    m_paths.remove(userId);
    request(userId);
}

void AvatarManager::clearAccount()
{
    m_pending.clear();
    m_paths.clear();
}
