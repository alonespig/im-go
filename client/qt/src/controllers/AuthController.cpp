#include "controllers/AuthController.h"

#include "managers/SessionManager.h"

#include <QDateTime>
#include <QJsonObject>

AuthController::AuthController(HttpClient *http, SessionManager *session, QObject *parent)
    : QObject(parent)
    , m_http(http)
    , m_session(session)
{
}

void AuthController::login(const QString &username, const QString &password)
{
    if (m_busy)
        return;
    setBusy(true);
    const QJsonObject payload{
        {QStringLiteral("username"), username},
        {QStringLiteral("password"), password},
        {QStringLiteral("device_id"), QStringLiteral("goim-qt-windows")},
    };
    m_http->postJson(QStringLiteral("/api/v1/auth/login"), payload,
        [this](const QJsonObject &data) {
            SessionTokens tokens;
            tokens.accessToken = data.value(QStringLiteral("access_token")).toString();
            tokens.refreshToken = data.value(QStringLiteral("refresh_token")).toString();
            tokens.expiresAt = QDateTime::fromString(data.value(QStringLiteral("expires_at")).toString(), Qt::ISODateWithMs);
            const QJsonObject user = data.value(QStringLiteral("user")).toObject();
            tokens.user.id = user.value(QStringLiteral("id")).toString();
            tokens.user.username = user.value(QStringLiteral("username")).toString();
            tokens.user.nickname = user.value(QStringLiteral("nickname")).toString();
            tokens.user.avatarKey = user.value(QStringLiteral("avatar_key")).toString();
            tokens.user.status = user.value(QStringLiteral("status")).toInt();
            if (tokens.accessToken.isEmpty() || !parseDecimalId(tokens.user.id)) {
                setBusy(false);
                emit errorOccurred(QStringLiteral("登录响应缺少有效的会话信息"));
                return;
            }
            m_http->setAccessToken(tokens.accessToken);
            m_session->setSession(tokens);
            setBusy(false);
            emit loginSucceeded();
        },
        [this](int, const QString &message) {
            setBusy(false);
            emit errorOccurred(message);
        });
}

void AuthController::registerAccount(const QString &username, const QString &password, const QString &nickname,
                                     const QByteArray &avatar)
{
    if (m_busy)
        return;
    setBusy(true);
    const QJsonObject payload{
        {QStringLiteral("username"), username},
        {QStringLiteral("password"), password},
        {QStringLiteral("nickname"), nickname},
    };
    m_http->postJson(QStringLiteral("/api/v1/auth/register"), payload,
        [this, username, password, avatar](const QJsonObject &user) {
            if (avatar.isEmpty()) {
                finishRegistration(false);
                return;
            }
            const QString id = user.value(QStringLiteral("id")).toString();
            if (!parseDecimalId(id)) {
                finishRegistration(true);
                return;
            }
            uploadRegistrationAvatar(id, username, password, avatar);
        },
        [this](int, const QString &message) {
            setBusy(false);
            emit errorOccurred(message);
        });
}

void AuthController::uploadRegistrationAvatar(const QString &userId, const QString &username,
                                               const QString &password, const QByteArray &avatar)
{
    // 只给新账号上传头像，临时令牌不进入桌面端会话或本地缓存。
    auto *client = new HttpClient(m_http->baseUrl(), this);
    const QJsonObject payload{
        {QStringLiteral("username"), username},
        {QStringLiteral("password"), password},
        {QStringLiteral("device_id"), QStringLiteral("goim-qt-registration")},
    };
    const auto loginFailed = [this, client](int, const QString &) {
        client->deleteLater();
        finishRegistration(true);
    };
    client->postJson(QStringLiteral("/api/v1/auth/login"), payload,
        [this, client, userId, avatar, loginFailed](const QJsonObject &data) {
            const QString token = data.value(QStringLiteral("access_token")).toString();
            if (token.isEmpty()) {
                loginFailed(0, {});
                return;
            }
            client->setAccessToken(token);
            const auto complete = [this, client](bool failed) {
                client->postJson(QStringLiteral("/api/v1/auth/logout"), {},
                    [client](const QJsonObject &) { client->deleteLater(); },
                    [client](int, const QString &) { client->deleteLater(); });
                finishRegistration(failed);
            };
            if (data.value(QStringLiteral("user")).toObject().value(QStringLiteral("id")).toString() != userId) {
                complete(true);
                return;
            }
            client->uploadAvatar(avatar,
                [complete](const QJsonObject &) { complete(false); },
                [complete](int, const QString &) { complete(true); });
        }, loginFailed);
}

void AuthController::finishRegistration(bool avatarFailed)
{
    setBusy(false);
    emit registerSucceeded(avatarFailed);
}

void AuthController::logout()
{
    m_refreshing = false;
    if (m_session->isAuthenticated()) {
        m_http->postJson(QStringLiteral("/api/v1/auth/logout"), QJsonObject{}, [](const QJsonObject &) {}, [](int, const QString &) {});
    }
    m_http->clearAccessToken();
    m_session->clear();
}

void AuthController::refreshSession()
{
    if (m_refreshing)
        return;
    if (!m_session->isAuthenticated() || m_session->tokens().refreshToken.isEmpty()) {
        emit sessionExpired(QStringLiteral("登录会话已失效，请重新登录"));
        return;
    }
    m_refreshing = true;
    const QString refreshToken = m_session->tokens().refreshToken;
    m_http->postJson(QStringLiteral("/api/v1/auth/refresh"),
        QJsonObject{{QStringLiteral("refresh_token"), refreshToken}},
        [this](const QJsonObject &data) {
            m_refreshing = false;
            SessionTokens tokens = m_session->tokens();
            tokens.accessToken = data.value(QStringLiteral("access_token")).toString();
            tokens.refreshToken = data.value(QStringLiteral("refresh_token")).toString();
            tokens.expiresAt = QDateTime::fromString(data.value(QStringLiteral("expires_at")).toString(), Qt::ISODateWithMs);
            if (tokens.accessToken.isEmpty() || tokens.refreshToken.isEmpty()) {
                emit sessionExpired(QStringLiteral("刷新会话响应无效，请重新登录"));
                return;
            }
            m_http->setAccessToken(tokens.accessToken);
            m_session->setSession(tokens);
            emit sessionRefreshed();
        },
        [this](int, const QString &message) {
            m_refreshing = false;
            emit sessionExpired(message);
        });
}

void AuthController::setBusy(bool busy)
{
    if (m_busy == busy)
        return;
    m_busy = busy;
    emit busyChanged(busy);
}
