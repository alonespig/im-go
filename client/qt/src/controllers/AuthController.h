#pragma once

#include "network/HttpClient.h"

#include <QObject>

class SessionManager;

class AuthController final : public QObject {
    Q_OBJECT

public:
    AuthController(HttpClient *http, SessionManager *session, QObject *parent = nullptr);

    void login(const QString &username, const QString &password);
    void registerAccount(const QString &username, const QString &password, const QString &nickname,
                         const QByteArray &avatar = {});
    void logout();
    void refreshSession();

signals:
    void busyChanged(bool busy);
    void loginSucceeded();
    void registerSucceeded(bool avatarFailed);
    void errorOccurred(const QString &message);
    void sessionRefreshed();
    void sessionExpired(const QString &message);

private:
    void uploadRegistrationAvatar(const QString &userId, const QString &username,
                                  const QString &password, const QByteArray &avatar);
    void finishRegistration(bool avatarFailed);
    void setBusy(bool busy);

    HttpClient *m_http;
    SessionManager *m_session;
    bool m_busy = false;
    bool m_refreshing = false;
};
