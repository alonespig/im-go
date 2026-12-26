#pragma once

#include "protocol/Types.h"

#include <QHash>
#include <QWidget>

class SocialController;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QToolButton;

class ContactsDialog final : public QWidget {
    Q_OBJECT

public:
    explicit ContactsDialog(SocialController *social, QWidget *parent = nullptr);
    void refresh();
    void setUserAvatar(const QString &userId, const QString &path);

private:
    QWidget *createDirectory();
    QWidget *createRequestsPage();
    QWidget *createProfilePage();
    QWidget *createSearchPage();
    void reset();
    void showRequests(bool sent, int page = 1);
    void showProfile(QListWidgetItem *item);
    void showSearch();
    void filterFriends();
    void updateFriends(const QVector<UserProfile> &friends);
    void updateSearchResults(const QVector<UserProfile> &users);
    void updateRequests(const QVector<FriendRequestItem> &requests, int page, int pages);
    QWidget *requestRow(const FriendRequestItem &request);
    void setError(const QString &message);
    void setBusy(bool busy);
    void updateSendButton();

    SocialController *m_social;
    QLineEdit *m_filter;
    QPushButton *m_newFriends;
    QToolButton *m_directoryTitle;
    QListWidget *m_friends;
    QLabel *m_directoryHint;
    QStackedWidget *m_pages;
    QWidget *m_inbox;
    QWidget *m_profile;
    QWidget *m_add;
    QLabel *m_error;

    QPushButton *m_received;
    QPushButton *m_sent;
    QScrollArea *m_requests;
    QLabel *m_requestsHint;
    QPushButton *m_previous;
    QPushButton *m_next;
    QLabel *m_pageLabel;
    int m_page = 1;

    QLabel *m_photo;
    QLabel *m_name;
    QLabel *m_username;
    QLabel *m_userId;
    QLabel *m_created;
    QLabel *m_createdLabel;
    QString m_selectedId;
    QHash<QString, UserProfile> m_users;
    QMultiHash<QString, QLabel *> m_requestPhotos;

    QLineEdit *m_search;
    QStackedWidget *m_matches;
    QListWidget *m_results;
    QLabel *m_searchHint;
    QLineEdit *m_remark;
    QPushButton *m_send;
};
