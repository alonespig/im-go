#include "managers/SessionManager.h"

SessionManager::SessionManager(QObject *parent)
    : QObject(parent)
{
}

bool SessionManager::isAuthenticated() const
{
    return !m_tokens.accessToken.isEmpty() && !m_tokens.user.id.isEmpty();
}

const SessionTokens &SessionManager::tokens() const
{
    return m_tokens;
}

void SessionManager::setSession(const SessionTokens &tokens)
{
    m_tokens = tokens;
    emit sessionChanged();
}

void SessionManager::clear()
{
    m_tokens = SessionTokens{};
    emit sessionChanged();
}
