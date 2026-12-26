#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

struct UserProfile {
    QString id;
    QString username;
    QString nickname;
    QString avatarKey;
    QString avatarPath;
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
    QString avatarPath;
    QString peerAvatarKey;
};

enum class MessageState {
    Pending,
    Accepted,
    Delivered,
    Read,
    Received,
    Failed,
};

enum class MessageKind {
    Text = 1,
    Image = 2,
    File = 3,
    System = 4,
};

enum class TransferDirection {
    None,
    Upload,
    Download,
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
    MessageKind kind = MessageKind::Text;
    QString attachmentId;
    QString fileName;
    QString mime;
    qint64 fileSize = 0;
    QString localPath;
    QString thumbnailPath;
    QString avatarPath;
    bool attachmentMetadataReady = false;
    TransferDirection transferDirection = TransferDirection::None;
    int progress = -1;
};

struct FriendRequestItem {
    QString id;
    QString requesterId;
    QString targetId;
    QString requesterName;
    QString targetName;
    QString remark;
    int status = 0;
    QString requesterAvatarKey;
};

struct GroupMemberItem {
    QString userId;
    QString username;
    QString nickname;
    int role = 0;
    QString joinedSeq;
    QString avatarKey;
};
