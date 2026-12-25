#pragma once

#include "protocol/Types.h"

#include <QMainWindow>

class ConversationModel;
class QLabel;
class QListView;
class QPushButton;
class QStackedWidget;
class QTextEdit;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(ConversationModel *conversations, QWidget *parent = nullptr);

    void setCurrentUser(const UserProfile &user);
    void setRealtimeStatus(const QString &status);

signals:
    void logoutRequested();

private:
    QWidget *createNavigation();
    QWidget *createConversationPane();
    QWidget *createChatPane();
    QPushButton *createNavButton(const QString &text, const QString &hint);
    void updateEmptyState();

    ConversationModel *m_conversations;
    QLabel *m_userLabel = nullptr;
    QLabel *m_realtimeStatus = nullptr;
    QLabel *m_chatTitle = nullptr;
    QLabel *m_emptyHint = nullptr;
    QListView *m_conversationList = nullptr;
    QStackedWidget *m_conversationStack = nullptr;
    QStackedWidget *m_chatStack = nullptr;
    QTextEdit *m_composer = nullptr;
    QPushButton *m_sendButton = nullptr;
};
