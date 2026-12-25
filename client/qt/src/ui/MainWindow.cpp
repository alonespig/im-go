#include "ui/MainWindow.h"

#include "models/ConversationModel.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListView>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextEdit>
#include <QToolButton>
#include <QVBoxLayout>

MainWindow::MainWindow(ConversationModel *conversations, QWidget *parent)
    : QMainWindow(parent)
    , m_conversations(conversations)
{
    setWindowTitle(QStringLiteral("GoIM"));
    setMinimumSize(900, 600);
    resize(1100, 740);

    auto *central = new QWidget(this);
    central->setObjectName(QStringLiteral("mainSurface"));
    auto *root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(createNavigation());

    auto *splitter = new QSplitter(Qt::Horizontal, central);
    splitter->setObjectName(QStringLiteral("mainSplitter"));
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(createConversationPane());
    splitter->addWidget(createChatPane());
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({280, 760});
    root->addWidget(splitter, 1);

    setCentralWidget(central);
    connect(m_conversations, &QAbstractItemModel::modelReset, this, &MainWindow::updateEmptyState);
    connect(m_composer, &QTextEdit::textChanged, this, [this]() {
        m_sendButton->setEnabled(!m_selectedConversationId.isEmpty()
                                 && !m_composer->toPlainText().trimmed().isEmpty());
    });
    connect(m_conversationList, &QListView::clicked, this, [this](const QModelIndex &index) {
        m_selectedConversationId = index.data(ConversationModel::ConversationIdRole).toString();
        const QString name = index.data(ConversationModel::PeerNameRole).toString();
        m_chatTitle->setText(name);
        m_composer->setEnabled(!m_selectedConversationId.isEmpty());
        m_composer->setPlaceholderText(QStringLiteral("输入消息，发送前会先保存到本机"));
        m_sendButton->setEnabled(!m_selectedConversationId.isEmpty()
                                 && !m_composer->toPlainText().trimmed().isEmpty());
    });
    connect(m_sendButton, &QPushButton::clicked, this, [this]() {
        const QString text = m_composer->toPlainText();
        if (m_selectedConversationId.isEmpty() || text.trimmed().isEmpty())
            return;
        emit messageSendRequested(m_selectedConversationId, text);
        m_composer->clear();
    });
    updateEmptyState();
}

QPushButton *MainWindow::createNavButton(const QString &text, const QString &hint)
{
    auto *button = new QPushButton(text, this);
    button->setObjectName(QStringLiteral("navButton"));
    button->setCheckable(true);
    button->setToolTip(hint);
    button->setFixedSize(52, 48);
    return button;
}

QWidget *MainWindow::createNavigation()
{
    auto *nav = new QFrame(this);
    nav->setObjectName(QStringLiteral("navigation"));
    nav->setFixedWidth(64);
    auto *layout = new QVBoxLayout(nav);
    layout->setContentsMargins(6, 14, 6, 10);
    layout->setSpacing(6);

    auto *mark = new QLabel(QStringLiteral("IM"), nav);
    mark->setObjectName(QStringLiteral("navMark"));
    mark->setAlignment(Qt::AlignCenter);
    layout->addWidget(mark);
    layout->addSpacing(12);

    auto *group = new QButtonGroup(nav);
    group->setExclusive(true);
    const QStringList captions{QStringLiteral("消息"), QStringLiteral("联系人"), QStringLiteral("群组")};
    for (int i = 0; i < captions.size(); ++i) {
        auto *button = createNavButton(captions.at(i), captions.at(i));
        group->addButton(button, i);
        layout->addWidget(button, 0, Qt::AlignHCenter);
        if (i == 0)
            button->setChecked(true);
    }
    layout->addStretch();

    auto *settings = createNavButton(QStringLiteral("设置"), QStringLiteral("设置与退出"));
    connect(settings, &QPushButton::clicked, this, &MainWindow::logoutRequested);
    layout->addWidget(settings, 0, Qt::AlignHCenter);
    return nav;
}

QWidget *MainWindow::createConversationPane()
{
    auto *pane = new QFrame(this);
    pane->setObjectName(QStringLiteral("conversationPane"));
    pane->setMinimumWidth(250);
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *top = new QWidget(pane);
    auto *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(14, 10, 14, 10);
    auto *title = new QLabel(QStringLiteral("会话"), top);
    title->setObjectName(QStringLiteral("paneTitle"));
    topLayout->addWidget(title);
    topLayout->addStretch();
    layout->addWidget(top);
    layout->addWidget(new QFrame(pane));

    m_conversationStack = new QStackedWidget(pane);
    m_emptyHint = new QLabel(QStringLiteral("暂无会话\n添加好友后可发起单聊"), m_conversationStack);
    m_emptyHint->setObjectName(QStringLiteral("emptyState"));
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setWordWrap(true);
    m_conversationList = new QListView(m_conversationStack);
    m_conversationList->setObjectName(QStringLiteral("conversationList"));
    m_conversationList->setModel(m_conversations);
    m_conversationList->setFrameShape(QFrame::NoFrame);
    m_conversationList->setSpacing(0);
    m_conversationStack->addWidget(m_emptyHint);
    m_conversationStack->addWidget(m_conversationList);
    layout->addWidget(m_conversationStack, 1);
    return pane;
}

QWidget *MainWindow::createChatPane()
{
    auto *pane = new QFrame(this);
    pane->setObjectName(QStringLiteral("chatPane"));
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *header = new QFrame(pane);
    header->setObjectName(QStringLiteral("chatHeader"));
    header->setFixedHeight(52);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(18, 0, 18, 0);
    m_chatTitle = new QLabel(QStringLiteral("GoIM"), header);
    m_chatTitle->setObjectName(QStringLiteral("chatTitle"));
    m_realtimeStatus = new QLabel(QStringLiteral("实时连接尚未建立"), header);
    m_realtimeStatus->setObjectName(QStringLiteral("statusText"));
    m_userLabel = new QLabel(header);
    m_userLabel->setObjectName(QStringLiteral("userLabel"));
    headerLayout->addWidget(m_chatTitle);
    headerLayout->addStretch();
    headerLayout->addWidget(m_realtimeStatus);
    headerLayout->addSpacing(16);
    headerLayout->addWidget(m_userLabel);
    layout->addWidget(header);

    m_chatStack = new QStackedWidget(pane);
    auto *empty = new QWidget(m_chatStack);
    auto *emptyLayout = new QVBoxLayout(empty);
    auto *emptyTitle = new QLabel(QStringLiteral("选择一个会话开始聊天"), empty);
    emptyTitle->setObjectName(QStringLiteral("emptyState"));
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto *emptyText = new QLabel(QStringLiteral("消息将通过可靠同步保存到本机，再确认送达状态"), empty);
    emptyText->setObjectName(QStringLiteral("mutedText"));
    emptyText->setAlignment(Qt::AlignCenter);
    emptyLayout->addStretch();
    emptyLayout->addWidget(emptyTitle);
    emptyLayout->addWidget(emptyText);
    emptyLayout->addStretch();
    m_chatStack->addWidget(empty);
    layout->addWidget(m_chatStack, 1);

    auto *composer = new QFrame(pane);
    composer->setObjectName(QStringLiteral("composer"));
    composer->setMinimumHeight(116);
    auto *composerLayout = new QVBoxLayout(composer);
    composerLayout->setContentsMargins(14, 10, 14, 10);
    composerLayout->setSpacing(8);
    m_composer = new QTextEdit(composer);
    m_composer->setAcceptRichText(false);
    m_composer->setPlaceholderText(QStringLiteral("选择会话后输入消息，Enter 发送，Shift+Enter 换行"));
    m_composer->setEnabled(false);
    auto *actions = new QHBoxLayout();
    auto *hint = new QLabel(QStringLiteral("输入内容会先保存在本机"), composer);
    hint->setObjectName(QStringLiteral("mutedText"));
    m_sendButton = new QPushButton(QStringLiteral("发送"), composer);
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    m_sendButton->setEnabled(false);
    actions->addWidget(hint);
    actions->addStretch();
    actions->addWidget(m_sendButton);
    composerLayout->addWidget(m_composer, 1);
    composerLayout->addLayout(actions);
    layout->addWidget(composer);
    return pane;
}

void MainWindow::setCurrentUser(const UserProfile &user)
{
    const QString displayName = user.nickname.isEmpty() ? user.username : user.nickname;
    m_userLabel->setText(displayName);
    setWindowTitle(QStringLiteral("GoIM — %1").arg(displayName));
}

void MainWindow::setRealtimeStatus(const QString &status)
{
    m_realtimeStatus->setText(status);
}

void MainWindow::setConversations(const QVector<ConversationSummary> &conversations)
{
    m_conversations->replace(conversations);
    updateEmptyState();
}

void MainWindow::updateEmptyState()
{
    const bool empty = m_conversations->rowCount() == 0;
    m_conversationStack->setCurrentIndex(empty ? 0 : 1);
}
