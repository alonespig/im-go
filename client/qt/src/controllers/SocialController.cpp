#include "controllers/SocialController.h"

#include "managers/SessionManager.h"
#include "network/HttpClient.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

namespace {
UserProfile parseUser(const QJsonObject &object)
{
    UserProfile user;
    user.id = object.value(QStringLiteral("id")).toString();
    user.username = object.value(QStringLiteral("username")).toString();
    user.nickname = object.value(QStringLiteral("nickname")).toString();
    user.avatarKey = object.value(QStringLiteral("avatar_key")).toString();
    user.status = object.value(QStringLiteral("status")).toInt();
    user.createdAt = QDateTime::fromString(object.value(QStringLiteral("created_at")).toString(), Qt::ISODateWithMs);
    return user;
}

ConversationSummary parseConversation(const QJsonObject &object)
{
    ConversationSummary summary;
    summary.id = object.value(QStringLiteral("id")).toString();
    summary.type = object.value(QStringLiteral("type")).toInt(1);
    summary.name = object.value(QStringLiteral("name")).toString();
    summary.groupAvatarKey = object.value(QStringLiteral("avatar_key")).toString();
    const QJsonObject peer = object.value(QStringLiteral("peer")).toObject();
    summary.peerId = peer.value(QStringLiteral("id")).toString();
    summary.peerAvatarKey = peer.value(QStringLiteral("avatar_key")).toString();
    summary.peerName = peer.value(QStringLiteral("nickname")).toString();
    if (summary.peerName.isEmpty())
        summary.peerName = peer.value(QStringLiteral("username")).toString();
    if (summary.peerName.isEmpty())
        summary.peerName = summary.name;
    summary.joinedSeq = object.value(QStringLiteral("joined_seq")).toString().toULongLong();
    summary.lastSeq = object.value(QStringLiteral("last_seq")).toString().toULongLong();
    summary.lastReadSeq = object.value(QStringLiteral("last_read_seq")).toString().toULongLong();
    summary.unreadCount = object.value(QStringLiteral("unread_count")).toString().toULongLong();
    return summary;
}
}

SocialController::SocialController(HttpClient *http, SessionManager *session, QObject *parent)
    : QObject(parent)
    , m_http(http)
    , m_session(session)
{
    m_pendingTimer.setInterval(2000);
    connect(&m_pendingTimer, &QTimer::timeout, this, &SocialController::refreshPendingCount);
    connect(session, &SessionManager::sessionChanged, this, [this]() {
        if (m_session->isAuthenticated()) {
            m_pendingTimer.start();
            refreshPendingCount();
        } else {
            m_pendingTimer.stop();
            m_avatarQueue.clear();
            m_groupChecked.clear();
            m_loadingAvatar.clear();
            ++m_pendingGeneration;
            m_checkingPending = false;
            setPendingCount(0);
            ++m_friendGeneration;
            ++m_requestGeneration;
            ++m_searchGeneration;
            ++m_accountGeneration;
            emit contactsReset();
        }
    });
    if (session->isAuthenticated())
        m_pendingTimer.start();
}

void SocialController::setPendingCount(int count)
{
    if (count == m_pendingCount || count < 0)
        return;
    m_pendingCount = count;
    emit pendingCountChanged(count);
}

void SocialController::refreshPendingCount()
{
    if (!m_session->isAuthenticated() || m_checkingPending)
        return;
    m_checkingPending = true;
    const auto generation = ++m_pendingGeneration;
    // 只取待处理的收件总数，不受申请列表的分页、筛选和当前选中页影响。
    m_http->getJson(QStringLiteral("/api/v1/friends/requests?direction=received&status=0&page=1&page_size=1"),
        [this, generation](const QJsonObject &result) {
            if (generation != m_pendingGeneration)
                return;
            m_checkingPending = false;
            setPendingCount(result.value(QStringLiteral("total")).toInt(-1));
        },
        [this, generation](int, const QString &) {
            if (generation == m_pendingGeneration)
                m_checkingPending = false;
        });
}

void SocialController::searchUsers(const QString &keyword)
{
    const auto generation = ++m_searchGeneration;
    const QString trimmed = keyword.trimmed();
    if (trimmed.isEmpty()) {
        emit usersFound({});
        return;
    }
    const QString path = QStringLiteral("/api/v1/users/search?q=%1&page=1&page_size=50")
                             .arg(QString::fromLatin1(QUrl::toPercentEncoding(trimmed)));
    m_http->getJson(path,
        [this, generation](const QJsonObject &page) {
            if (generation != m_searchGeneration)
                return;
            QVector<UserProfile> users;
            for (const QJsonValue &value : page.value(QStringLiteral("items")).toArray()) {
                const UserProfile user = parseUser(value.toObject());
                if (user.id != m_session->tokens().user.id)
                    users.append(user);
            }
            emit usersFound(users);
        },
        [this, generation](int, const QString &message) {
            if (generation == m_searchGeneration)
                emit searchFailed(message);
        });
}

void SocialController::loadRequests(bool sent, int page)
{
    const auto generation = ++m_requestGeneration;
    const auto path = QStringLiteral("/api/v1/friends/requests?direction=%1&page=%2&page_size=20")
                          .arg(sent ? QStringLiteral("sent") : QStringLiteral("received")).arg(page);
    m_http->getJson(path,
        [this, generation, sent, page](const QJsonObject &result) {
            if (generation != m_requestGeneration)
                return;
            QVector<FriendRequestItem> requests;
            for (const QJsonValue &value : result.value(QStringLiteral("items")).toArray()) {
                const QJsonObject object = value.toObject();
                FriendRequestItem item;
                item.id = object.value(QStringLiteral("id")).toString();
                item.peer = parseUser(object.value(sent ? QStringLiteral("target") : QStringLiteral("requester")).toObject());
                if (item.peer.id.isEmpty())
                    item.peer.id = object.value(sent ? QStringLiteral("target_id") : QStringLiteral("requester_id")).toString();
                item.remark = object.value(QStringLiteral("remark")).toString();
                item.status = object.value(QStringLiteral("status")).toInt();
                item.createdAt = QDateTime::fromString(object.value(QStringLiteral("created_at")).toString(), Qt::ISODateWithMs);
                requests.append(item);
            }
            const int total = result.value(QStringLiteral("total")).toInt();
            emit requestsLoaded(requests, page, qMax(1, (total + 19) / 20));
        },
        [this, generation](int, const QString &message) {
            if (generation == m_requestGeneration)
                emit requestsFailed(message);
        });
}

void SocialController::sendFriendRequest(const QString &targetUserId, const QString &remark)
{
    const auto account = m_accountGeneration;
    m_http->postJson(QStringLiteral("/api/v1/friends/requests"),
        QJsonObject{{QStringLiteral("target_user_id"), targetUserId}, {QStringLiteral("remark"), remark}},
        [this, account](const QJsonObject &) {
            if (account != m_accountGeneration)
                return;
            emit friendRequestSent();
            emit operationSucceeded(QStringLiteral("好友申请已发送"));
        },
        [this, account](int, const QString &message) {
            if (account == m_accountGeneration)
                emit contactActionFailed(message);
        });
}

void SocialController::respondFriendRequest(const QString &requestId, const QString &action)
{
    const auto account = m_accountGeneration;
    m_http->patchJson(QStringLiteral("/api/v1/friends/requests/%1").arg(requestId),
        QJsonObject{{QStringLiteral("action"), action}},
        [this, account, action](const QJsonObject &) {
            if (account != m_accountGeneration)
                return;
            if (action != QStringLiteral("cancel")) {
                ++m_pendingGeneration;
                m_checkingPending = false;
                setPendingCount(m_pendingCount - 1);
                refreshPendingCount();
            }
            emit friendRequestChanged();
            emit operationSucceeded(QStringLiteral("已处理好友申请"));
            if (action == QStringLiteral("accept"))
                loadFriends();
        },
        [this, account](int, const QString &message) {
            if (account == m_accountGeneration)
                emit contactActionFailed(message);
        });
}

void SocialController::loadFriends()
{
    loadFriendPage(1, ++m_friendGeneration, {});
}

void SocialController::loadFriendPage(int number, quint64 generation, QVector<UserProfile> friends)
{
    m_http->getJson(QStringLiteral("/api/v1/friends?page=%1&page_size=100").arg(number),
        [this, number, generation, friends = std::move(friends)](const QJsonObject &page) mutable {
            if (generation != m_friendGeneration)
                return;
            const auto items = page.value(QStringLiteral("items")).toArray();
            for (const auto &value : items)
                friends.append(parseUser(value.toObject()));
            if (!items.isEmpty() && friends.size() < page.value(QStringLiteral("total")).toInteger()) {
                loadFriendPage(number + 1, generation, std::move(friends));
                return;
            }
            emit friendsLoaded(friends);
        },
        [this, generation](int, const QString &message) {
            if (generation == m_friendGeneration) {
                emit friendsFailed(message);
                emit operationFailed(message);
            }
        });
}

void SocialController::removeFriend(const QString &friendId)
{
    const auto account = m_accountGeneration;
    m_http->deleteJson(QStringLiteral("/api/v1/friends/%1").arg(friendId),
        [this, account, friendId](const QJsonObject &) {
            if (account != m_accountGeneration)
                return;
            emit friendRemoved(friendId);
            emit operationSucceeded(QStringLiteral("已删除好友"));
            loadFriends();
        },
        [this, account](int, const QString &message) {
            if (account == m_accountGeneration)
                emit contactActionFailed(message);
        });
}

void SocialController::startDirectConversation(const QString &peerId)
{
    const auto account = m_accountGeneration;
    m_http->postJson(QStringLiteral("/api/v1/conversations/direct"),
        QJsonObject{{QStringLiteral("peer_user_id"), peerId}},
        [this, account](const QJsonObject &data) {
            if (account != m_accountGeneration)
                return;
            const auto summary = parseConversation(data);
            if (summary.id.isEmpty())
                emit contactActionFailed(QStringLiteral("打开会话失败，请重试"));
            else
                emit directConversationReady(summary);
        },
        [this, account](int, const QString &message) {
            if (account == m_accountGeneration)
                emit contactActionFailed(message);
        });
}

void SocialController::createGroup(const QString &name, const QStringList &memberIds, const QByteArray &avatar)
{
    const auto account = m_accountGeneration;
    QJsonObject body{{QStringLiteral("name"), name},
                     {QStringLiteral("member_ids"), QJsonArray::fromStringList(memberIds)}};
    if (!avatar.isEmpty())
        body.insert(QStringLiteral("avatar"), QString::fromLatin1(avatar.toBase64()));
    m_http->postJson(QStringLiteral("/api/v1/conversations/group"), body,
        [this, account](const QJsonObject &data) {
            if (account == m_accountGeneration)
                emit groupCreated(parseConversation(data));
        },
        [this, account](int, const QString &message) {
            if (account == m_accountGeneration)
                emit operationFailed(message);
        });
}

void SocialController::syncGroupAvatars(const QVector<ConversationSummary> &items)
{
    // 同步可能频繁触发，复用五分钟内的成员信息，后台一次只查一个群。
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QHash<QString, qint64> checked;
    m_avatarQueue.clear();
    for (const auto &item : items) {
        if (item.type != 2 || item.id.isEmpty() || !item.groupAvatarKey.isEmpty())
            continue;
        const auto last = m_groupChecked.value(item.id);
        checked.insert(item.id, last);
        if (item.id != m_loadingAvatar && now - last >= 300000)
            m_avatarQueue.enqueue(item.id);
    }
    m_groupChecked.swap(checked);
    fetchNextAvatar();
}

void SocialController::fetchNextAvatar()
{
    if (!m_loadingAvatar.isEmpty() || m_avatarQueue.isEmpty())
        return;
    m_loadingAvatar = m_avatarQueue.dequeue();
    fetchMembers(m_loadingAvatar, true);
}

void SocialController::loadGroupMembers(const QString &conversationId)
{
    fetchMembers(conversationId, false);
}

void SocialController::fetchMembers(const QString &conversationId, bool avatarOnly)
{
    const auto account = m_accountGeneration;
    const auto previous = m_groupChecked.value(conversationId);
    m_http->getJsonValue(QStringLiteral("/api/v1/conversations/%1/members").arg(conversationId),
        [this, conversationId, account, previous, avatarOnly](const QJsonValue &value) {
            if (account != m_accountGeneration)
                return;
            if (avatarOnly) {
                m_loadingAvatar.clear();
                if (!m_groupChecked.contains(conversationId) || m_groupChecked.value(conversationId) != previous) {
                    fetchNextAvatar();
                    return;
                }
            }
            QVector<GroupMemberItem> members;
            QVector<GroupMemberItem> photos;
            for (const QJsonValue &entry : value.toArray()) {
                const QJsonObject object = entry.toObject();
                GroupMemberItem member;
                member.userId = object.value(QStringLiteral("user_id")).toString();
                member.username = object.value(QStringLiteral("username")).toString();
                member.nickname = object.value(QStringLiteral("nickname")).toString();
                member.avatarKey = object.value(QStringLiteral("avatar_key")).toString();
                member.role = object.value(QStringLiteral("role")).toInt();
                member.joinedSeq = object.value(QStringLiteral("joined_seq")).toString();
                if (!avatarOnly)
                    members.append(member);
                if (!member.avatarKey.isEmpty() && photos.size() < 4)
                    photos.append(member);
                if (avatarOnly && photos.size() == 4)
                    break;
            }
            m_groupChecked.insert(conversationId, QDateTime::currentMSecsSinceEpoch());
            m_avatarQueue.removeAll(conversationId);
            emit groupAvatarMembersLoaded(conversationId, photos);
            if (avatarOnly)
                fetchNextAvatar();
            else
                emit groupMembersLoaded(conversationId, members);
        },
        [this, conversationId, account, avatarOnly](int, const QString &message) {
            if (account != m_accountGeneration)
                return;
            if (avatarOnly) {
                m_loadingAvatar.clear();
                fetchNextAvatar();
                return;
            }
            emit groupMembersFailed(conversationId);
            emit operationFailed(message);
        });
}

void SocialController::inviteGroupMembers(const QString &conversationId, const QStringList &memberIds)
{
    m_http->postJson(QStringLiteral("/api/v1/conversations/%1/members").arg(conversationId),
        QJsonObject{{QStringLiteral("member_ids"), QJsonArray::fromStringList(memberIds)}},
        [this, conversationId](const QJsonObject &) {
            emit groupInvited(conversationId);
            emit operationSucceeded(QStringLiteral("已邀请群成员"));
            loadGroupMembers(conversationId);
        },
        [this](int, const QString &message) { emit operationFailed(message); });
}

void SocialController::removeGroupMember(const QString &conversationId, const QString &userId)
{
    m_http->deleteJson(QStringLiteral("/api/v1/conversations/%1/members/%2").arg(conversationId, userId),
        [this, conversationId, userId](const QJsonObject &) {
            emit groupMemberRemoved(conversationId, userId);
            emit operationSucceeded(QStringLiteral("已更新群成员"));
            if (userId != m_session->tokens().user.id)
                loadGroupMembers(conversationId);
        },
        [this](int, const QString &message) { emit operationFailed(message); });
}

void SocialController::setGroupMemberRole(const QString &conversationId, const QString &userId, int role)
{
    m_http->patchJson(QStringLiteral("/api/v1/conversations/%1/members/%2").arg(conversationId, userId),
        QJsonObject{{QStringLiteral("role"), role}},
        [this, conversationId](const QJsonObject &) {
            emit operationSucceeded(QStringLiteral("已更新成员角色"));
            loadGroupMembers(conversationId);
        },
        [this](int, const QString &message) { emit operationFailed(message); });
}
