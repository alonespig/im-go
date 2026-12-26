#pragma once

#include "protocol/Types.h"

#include <QWidget>

class SocialController;
class QLabel;
class QLineEdit;
class QListWidget;

class ContactsDialog final : public QWidget {
    Q_OBJECT

public:
    explicit ContactsDialog(SocialController *social, QWidget *parent = nullptr);

public slots:
    void refresh();
    void setUserAvatar(const QString &userId, const QString &path);

private:
    QWidget *createSearchPage();
    QWidget *createRequestsPage();
    QWidget *createFriendsPage();
    void setStatus(const QString &message, bool error = false);
    void updateSearchResults(const QVector<UserProfile> &users);
    void updateRequests(const QVector<FriendRequestItem> &requests);
    void updateFriends(const QVector<UserProfile> &friends);

    SocialController *m_social;
    QLabel *m_status = nullptr;
    QLineEdit *m_search = nullptr;
    QLineEdit *m_selectedUser = nullptr;
    QLineEdit *m_remark = nullptr;
    QListWidget *m_searchResults = nullptr;
    QListWidget *m_requests = nullptr;
    QListWidget *m_friends = nullptr;
    QString m_selectedUserId;
};
