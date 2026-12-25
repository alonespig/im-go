#pragma once

#include "protocol/Types.h"

#include <QObject>

class SessionManager final : public QObject {
    Q_OBJECT

public:
    explicit SessionManager(QObject *parent = nullptr);

    bool isAuthenticated() const;
    const SessionTokens &tokens() const;
    void setSession(const SessionTokens &tokens);
    void clear();

signals:
    void sessionChanged();

private:
    SessionTokens m_tokens;
};
