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
    if (avatar.isEmpty()) {
        emit errorOccurred(QStringLiteral("请选择个人头像"));
        return;
    }
    setBusy(true);
    const QJsonObject payload{
        {QStringLiteral("username"), username},
        {QStringLiteral("password"), password},
        {QStringLiteral("nickname"), nickname},
        {QStringLiteral("avatar"), QString::fromLatin1(avatar.toBase64())},
    };
    m_http->postJson(QStringLiteral("/api/v1/auth/register"), payload,
        [this](const QJsonObject &user) {
            setBusy(false);
            if (!parseDecimalId(user.value(QStringLiteral("id")).toString())
                || user.value(QStringLiteral("avatar_key")).toString().isEmpty()) {
                emit errorOccurred(QStringLiteral("服务端未确认头像，请检查服务端版本和账号状态"));
                return;
            }
            emit registerSucceeded();
        },
        [this](int, const QString &message) {
            setBusy(false);
            emit errorOccurred(message);
        });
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
