#pragma once

#include "protocol/Types.h"

#include <QDialog>
#include <QSet>

class SocialController;
class SessionManager;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QStackedWidget;

class GroupDialog final : public QDialog {
    Q_OBJECT

public:
    GroupDialog(SocialController *social, SessionManager *session, QWidget *parent = nullptr);
    void openCreatePage();
    void manageConversation(const QString &conversationId);
    void setUserAvatar(const QString &userId, const QString &path);

signals:
    void conversationChanged(const QString &conversationId);

private:
    void setupGroupDetails();
    Q_INVOKABLE void loadGroupAvatar(const QString &path);
    QWidget *createPicker();
    QWidget *createManagement();
    void openPicker();
    void showManagement();
    void updateFriends(const QVector<UserProfile> &users);
    void updateMembers(const QString &conversationId, const QVector<GroupMemberItem> &members);
    void toggleFriend(QListWidgetItem *item);
    void updateSelection();
    void updateActions();
    void filterFriends();
    void setError(const QString &message);

    SocialController *m_social;
    SessionManager *m_session;
    QStackedWidget *m_pages;
    QLabel *m_error;
    QDialog *m_details;
    QLineEdit *m_groupName;
    QLabel *m_avatarPreview;
    QLabel *m_avatarHint;
    QPushButton *m_clearAvatar;
    QByteArray m_groupAvatar;
    QLineEdit *m_filter;
    QListWidget *m_friends;
    QListWidget *m_selected;
    QLabel *m_friendHint;
    QLabel *m_selectionHint;
    QLabel *m_count;
    QPushButton *m_submit;
    QLabel *m_memberTitle;
    QLineEdit *m_memberFilter;
    QListWidget *m_members;
    QPushButton *m_invite;
    QPushButton *m_role;
    QPushButton *m_remove;
    QPushButton *m_leave;
    QString m_conversation;
    QSet<QString> m_memberIds;
    int m_selfRole = -1;
    bool m_loading = false;
    bool m_submitting = false;
};
