#pragma once

#include "protocol/Types.h"

#include <QObject>
#include <QVector>

class HttpClient;
class SessionManager;

class SocialController final : public QObject {
    Q_OBJECT

public:
    SocialController(HttpClient *http, SessionManager *session, QObject *parent = nullptr);

    void searchUsers(const QString &keyword);
    void loadIncomingRequests();
    void sendFriendRequest(const QString &targetUserId, const QString &remark);
    void respondFriendRequest(const QString &requestId, const QString &action);
    void loadFriends();
    void removeFriend(const QString &friendId);
    void startDirectConversation(const QString &peerId);
    void createGroup(const QString &name, const QStringList &memberIds);
    void loadGroupMembers(const QString &conversationId);
    void inviteGroupMembers(const QString &conversationId, const QStringList &memberIds);
    void removeGroupMember(const QString &conversationId, const QString &userId);
    void setGroupMemberRole(const QString &conversationId, const QString &userId, int role);

signals:
    void usersFound(const QVector<UserProfile> &users);
    void requestsLoaded(const QVector<FriendRequestItem> &requests);
    void friendsLoaded(const QVector<UserProfile> &friends);
    void directConversationReady(const ConversationSummary &conversation);
    void groupCreated(const ConversationSummary &conversation);
    void groupInvited(const QString &conversationId);
    void groupMemberRemoved(const QString &conversationId, const QString &userId);
    void groupMembersFailed(const QString &conversationId);
    void groupMembersLoaded(const QString &conversationId, const QVector<GroupMemberItem> &members);
    void operationSucceeded(const QString &message);
    void operationFailed(const QString &message);

private:
    void loadFriendPage(int page, quint64 generation, QVector<UserProfile> friends);
    quint64 m_friendGeneration = 0;
    HttpClient *m_http;
    SessionManager *m_session;
};
