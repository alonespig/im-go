#pragma once

#include <QHash>
#include <QObject>
#include <QSet>

class HttpClient;
class SessionManager;

// AvatarManager 按用户 ID 鉴权下载真实头像并缓存到当前账号目录。
class AvatarManager final : public QObject {
    Q_OBJECT

public:
    AvatarManager(HttpClient *http, SessionManager *session, QObject *parent = nullptr);
    void request(const QString &userId);
    void requestGroup(const QString &groupId, const QString &key);
    void requestProfile(const QString &userId, const QString &avatarKey);
    void clearAccount();

signals:
    void groupReady(const QString &groupId, const QString &key, const QString &path);
    void ready(const QString &userId, const QString &localPath);

private:
    void fetch(const QString &id, const QString &path, const QString &groupKey);
    QString cachePath(const QString &userId) const;

    HttpClient *m_http;
    SessionManager *m_session;
    QSet<QString> m_pending;
    QHash<QString, QString> m_versions;
    quint64 m_generation = 0;
};
