#pragma once

#include "protocol/Types.h"

#include <QDialog>

class SocialController;
class SessionManager;
class QLabel;
class QLineEdit;
class QListWidget;
class QTabWidget;

class GroupDialog final : public QDialog {
    Q_OBJECT

public:
    GroupDialog(SocialController *social, SessionManager *session, QWidget *parent = nullptr);
    void openCreatePage();
    void manageConversation(const QString &conversationId);

signals:
    void conversationChanged(const QString &conversationId);

private:
    QWidget *createCreatePage();
    QWidget *createManagePage();
    void setStatus(const QString &message, bool error = false);
    void addSelectedMember(const QString &userId, const QString &name);
    void updateSearchResults(const QVector<UserProfile> &users);
    void updateMembers(const QString &conversationId, const QVector<GroupMemberItem> &members);

    SocialController *m_social;
    SessionManager *m_session;
    QTabWidget *m_tabs = nullptr;
    QLabel *m_status = nullptr;
    QLineEdit *m_groupName = nullptr;
    QLineEdit *m_userSearch = nullptr;
    QListWidget *m_searchResults = nullptr;
    QListWidget *m_selectedMembers = nullptr;
    QLabel *m_groupContext = nullptr;
    QLineEdit *m_inviteSearch = nullptr;
    QListWidget *m_inviteResults = nullptr;
    QListWidget *m_members = nullptr;
    QString m_currentConversationId;
    int m_selfRole = 0;
};
