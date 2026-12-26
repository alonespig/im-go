#pragma once

#include "protocol/Types.h"

#include <QHash>
#include <QMainWindow>
#include <QVector>

class ConversationModel;
class ConversationFilterModel;
class GroupDirectory;
class MessageModel;
class RequestBadge;
class MessageDelegate;
class QLabel;
class QListView;
class QListWidget;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTextEdit;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(ConversationModel *conversations, MessageModel *messages, QWidget *parent = nullptr);

    void setCurrentUser(const UserProfile &user);
    void setMemberAvatar(const QString &userId, const QString &path);
    void setCurrentUserAvatar(const QString &localPath);
    void setGroupMembers(const QString &conversationId, const QVector<GroupMemberItem> &members);
    void groupMembersFailed(const QString &conversationId);
    void setRealtimeStatus(const QString &status);
    void setConnectionStatus(const QString &status);
    void setSyncStatus(const QString &status);
    void setActionStatus(const QString &status);
    void setConversations(const QVector<ConversationSummary> &conversations);
    QString selectedConversationId() const;
    void setUploadProgress(int percent);
    void updateConversationPreview(const QString &conversationId, const QString &preview,
                                   const QDateTime &time, quint64 unreadIncrement = 0,
                                   const QString &seq = QString());
    void markConversationRead(const QString &conversationId, const QString &throughSeq);
    bool isConversationVisiblyActive() const;
    void handleLocalMessageCreated(const ChatMessage &message);
    void resetForAccountChange();
    void setPendingCount(int count);
    void setContactsWorkspace(QWidget *workspace);
    void showContactsWorkspace();
    void showCreatedGroup(const ConversationSummary &group);
    void openDirectConversation(const ConversationSummary &conversation);
    void showConversationWorkspace();

signals:
    void logoutRequested();
    void settingsRequested();
    void messageSendRequested(const QString &conversationId, const QString &text);
    void conversationSelected(const QString &conversationId);
    void attachmentSendRequested(const QString &conversationId, const QString &localPath);
    void attachmentRequested(const QString &attachmentId, const QString &suggestedName);
    void localFileRequested(const QString &localPath);
    void imagePreviewRequested(const QString &thumbnailPath, const QString &title);
    void retryRequested(const ChatMessage &message);
    void transferCancelRequested(const QString &attachmentId, const QString &clientMsgId, bool upload);
    void contactsRequested();
    void groupsRequested();
    void createGroupRequested();
    void memberListRequested(const QString &conversationId);
    void groupMembersRequested(const QString &conversationId);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *createNavigation();
    QWidget *createConversationPane();
    QWidget *createChatPane();
    QPushButton *createNavButton(const QString &text, const QString &glyph, bool selectable = false);
    void openConversationById(const QString &id);
    void showConversation(const QModelIndex &index);
    void updateChatHeader();
    void createMemberPanel(QWidget *pane);
    void positionMemberPanel();
    void updateEmptyState();
    void updateComposerState();
    void saveCurrentDraft();
    void rememberScrollAnchor();
    void restoreScrollAnchor();
    bool isMessageViewNearBottom() const;
    void submitComposer();

    ConversationModel *m_conversations;
    MessageModel *m_messages;
    MessageDelegate *m_messageDelegate = nullptr;
    QPushButton *m_messagesNav = nullptr;
    RequestBadge *m_messageBadge = nullptr;
    bool m_preediting = false;
    RequestBadge *m_requestBadge = nullptr;
    QPushButton *m_contactsNav = nullptr;
    QLabel *m_chatAvatar = nullptr;
    QLabel *m_memberTitle = nullptr;
    QWidget *m_memberPanel = nullptr;
    QListWidget *m_members = nullptr;
    QLineEdit *m_memberSearch = nullptr;
    QLineEdit *m_search = nullptr;
    QPushButton *m_imageButton = nullptr;
    QString m_syncText;
    int m_memberCount = -1;
    bool m_memberLoadFailed = false;
    QLabel *m_currentAvatar = nullptr;
    QLabel *m_realtimeStatus = nullptr;
    QLabel *m_syncStatus = nullptr;
    QLabel *m_actionStatus = nullptr;
    QLabel *m_chatTitle = nullptr;
    QLabel *m_emptyHint = nullptr;
    QListView *m_conversationList = nullptr;
    ConversationFilterModel *m_conversationFilter = nullptr;
    QListView *m_messageList = nullptr;
    QStackedWidget *m_conversationStack = nullptr;
    QStackedWidget *m_chatStack = nullptr;
    QStackedWidget *m_contentStack = nullptr;
    GroupDirectory *m_groupDirectory = nullptr;
    QWidget *m_contactsWorkspace = nullptr;
    QTextEdit *m_composer = nullptr;
    QPushButton *m_sendButton = nullptr;
    QPushButton *m_attachButton = nullptr;
    QPushButton *m_groupMembersButton = nullptr;
    QProgressBar *m_uploadProgress = nullptr;
    QString m_selectedConversationId;
    int m_selectedConversationType = 1;
    QHash<QString, QString> m_drafts;
    QString m_scrollAnchorSeq;
    int m_scrollAnchorOffset = 0;
    bool m_forceScrollOnNextReset = false;
    bool m_wasNearBottom = true;
};
