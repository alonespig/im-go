#pragma once

#include "protocol/Types.h"

#include <QObject>
#include <QHash>
#include <QQueue>
#include <QVector>
#include <QTimer>

class HttpClient;
class SessionManager;

class SocialController final : public QObject {
    Q_OBJECT

public:
    SocialController(HttpClient *http, SessionManager *session, QObject *parent = nullptr);

    void searchUsers(const QString &keyword);
    void refreshPendingCount();
    void loadRequests(bool sent, int page = 1);
    void sendFriendRequest(const QString &targetUserId, const QString &remark);
    void respondFriendRequest(const QString &requestId, const QString &action);
    void loadFriends();
    void removeFriend(const QString &friendId);
    void startDirectConversation(const QString &peerId);
    void createGroup(const QString &name, const QStringList &memberIds, const QByteArray &avatar = {});
    void syncGroupAvatars(const QVector<ConversationSummary> &items);
    void loadGroupMembers(const QString &conversationId);
    void inviteGroupMembers(const QString &conversationId, const QStringList &memberIds);
    void removeGroupMember(const QString &conversationId, const QString &userId);
    void setGroupMemberRole(const QString &conversationId, const QString &userId, int role);

signals:
    void usersFound(const QVector<UserProfile> &users);
    void pendingCountChanged(int count);
    void requestsLoaded(const QVector<FriendRequestItem> &requests, int page, int pages);
    void requestsFailed(const QString &message);
    void friendsFailed(const QString &message);
    void searchFailed(const QString &message);
    void contactActionFailed(const QString &message);
    void friendRequestSent();
    void friendRequestChanged();
    void friendRemoved(const QString &id);
    void contactsReset();
    void friendsLoaded(const QVector<UserProfile> &friends);
    void directConversationReady(const ConversationSummary &conversation);
    void groupCreated(const ConversationSummary &conversation);
    void groupInvited(const QString &conversationId);
    void groupMemberRemoved(const QString &conversationId, const QString &userId);
    void groupMembersFailed(const QString &conversationId);
    void groupAvatarMembersLoaded(const QString &conversationId, const QVector<GroupMemberItem> &members);
    void groupMembersLoaded(const QString &conversationId, const QVector<GroupMemberItem> &members);
    void operationSucceeded(const QString &message);
    void operationFailed(const QString &message);

private:
    void fetchMembers(const QString &conversationId, bool avatarOnly);
    void fetchNextAvatar();
    QQueue<QString> m_avatarQueue;
    QHash<QString, qint64> m_groupChecked;
    QString m_loadingAvatar;
    void setPendingCount(int count);
    QTimer m_pendingTimer;
    quint64 m_pendingGeneration = 0;
    bool m_checkingPending = false;
    int m_pendingCount = 0;
    void loadFriendPage(int page, quint64 generation, QVector<UserProfile> friends);
    quint64 m_friendGeneration = 0;
    quint64 m_requestGeneration = 0;
    quint64 m_searchGeneration = 0;
    quint64 m_accountGeneration = 0;
    HttpClient *m_http;
    SessionManager *m_session;
};
