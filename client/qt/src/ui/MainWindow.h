#pragma once

#include "protocol/Types.h"

#include <QMainWindow>
#include <QVector>

class ConversationModel;
class MessageModel;
class MessageDelegate;
class QLabel;
class QListView;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTextEdit;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    MainWindow(ConversationModel *conversations, MessageModel *messages, QWidget *parent = nullptr);

    void setCurrentUser(const UserProfile &user);
    void setRealtimeStatus(const QString &status);
    void setConversations(const QVector<ConversationSummary> &conversations);
    QString selectedConversationId() const;
    void setUploadProgress(int percent);
    void updateConversationPreview(const QString &conversationId, const QString &preview,
                                   const QDateTime &time, quint64 unreadIncrement = 0);

signals:
    void logoutRequested();
    void messageSendRequested(const QString &conversationId, const QString &text);
    void conversationSelected(const QString &conversationId);
    void attachmentSendRequested(const QString &conversationId, const QString &localPath);
    void attachmentRequested(const QString &attachmentId, const QString &suggestedName);
    void localFileRequested(const QString &localPath);
    void retryRequested(const ChatMessage &message);
    void contactsRequested();
    void groupsRequested();
    void groupMembersRequested(const QString &conversationId);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *createNavigation();
    QWidget *createConversationPane();
    QWidget *createChatPane();
    QPushButton *createNavButton(const QString &text, const QString &hint);
    void updateEmptyState();
    void submitComposer();

    ConversationModel *m_conversations;
    MessageModel *m_messages;
    MessageDelegate *m_messageDelegate = nullptr;
    QLabel *m_userLabel = nullptr;
    QLabel *m_realtimeStatus = nullptr;
    QLabel *m_chatTitle = nullptr;
    QLabel *m_emptyHint = nullptr;
    QListView *m_conversationList = nullptr;
    QListView *m_messageList = nullptr;
    QStackedWidget *m_conversationStack = nullptr;
    QStackedWidget *m_chatStack = nullptr;
    QTextEdit *m_composer = nullptr;
    QPushButton *m_sendButton = nullptr;
    QPushButton *m_attachButton = nullptr;
    QPushButton *m_groupMembersButton = nullptr;
    QProgressBar *m_uploadProgress = nullptr;
    QString m_selectedConversationId;
    int m_selectedConversationType = 1;
};
