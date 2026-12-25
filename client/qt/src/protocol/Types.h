#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

struct UserProfile {
    QString id;
    QString username;
    QString nickname;
    QString avatarKey;
    int status = 0;
};

struct SessionTokens {
    QString accessToken;
    QString refreshToken;
    QDateTime expiresAt;
    UserProfile user;
};

struct FriendSummary {
    QString id;
    QString username;
    QString nickname;
};

struct ConversationSummary {
    QString id;
    int type = 1;
    QString name;
    QString peerId;
    QString peerName;
    quint64 joinedSeq = 0;
    quint64 lastSeq = 0;
    quint64 lastReadSeq = 0;
    quint64 unreadCount = 0;
    QString lastMessage;
    QDateTime lastMessageAt;
};

enum class MessageState {
    Pending,
    Accepted,
    Delivered,
    Received,
    Failed,
};

struct ChatMessage {
    QString id;
    QString clientMsgId;
    QString conversationId;
    QString senderId;
    QString seq;
    QString text;
    QDateTime createdAt;
    MessageState state = MessageState::Pending;
};
