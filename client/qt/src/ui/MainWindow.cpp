#include "ui/MainWindow.h"

#include "models/MessageModel.h"
#include "models/ConversationModel.h"
#include "ui/ConversationDelegate.h"
#include "ui/MessageDelegate.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

MainWindow::MainWindow(ConversationModel *conversations, MessageModel *messages, QWidget *parent)
    : QMainWindow(parent)
    , m_conversations(conversations)
    , m_messages(messages)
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
    connect(m_messages, &QAbstractItemModel::modelReset, this, [this]() {
        QTimer::singleShot(0, m_messageList, &QListView::scrollToBottom);
    });
    connect(m_messages, &QAbstractItemModel::rowsInserted, this, [this]() {
        QTimer::singleShot(0, m_messageList, &QListView::scrollToBottom);
    });
    connect(m_composer, &QTextEdit::textChanged, this, [this]() {
        m_sendButton->setEnabled(!m_selectedConversationId.isEmpty()
                                 && !m_composer->toPlainText().trimmed().isEmpty());
    });
    connect(m_conversationList, &QListView::clicked, this, [this](const QModelIndex &index) {
        m_selectedConversationId = index.data(ConversationModel::ConversationIdRole).toString();
        m_selectedConversationType = index.data(ConversationModel::TypeRole).toInt();
        const QString name = index.data(ConversationModel::PeerNameRole).toString();
        m_chatTitle->setText(m_selectedConversationType == 2
                                 ? QStringLiteral("%1（群聊）").arg(name) : name);
        m_groupMembersButton->setVisible(m_selectedConversationType == 2);
        m_composer->setEnabled(!m_selectedConversationId.isEmpty());
        m_attachButton->setEnabled(!m_selectedConversationId.isEmpty());
        m_composer->setPlaceholderText(QStringLiteral("输入消息，发送前会先保存到本机"));
        m_sendButton->setEnabled(!m_selectedConversationId.isEmpty()
                                 && !m_composer->toPlainText().trimmed().isEmpty());
        m_chatStack->setCurrentIndex(1);
        emit conversationSelected(m_selectedConversationId);
    });
    connect(m_sendButton, &QPushButton::clicked, this, &MainWindow::submitComposer);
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
    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == 1)
            emit contactsRequested();
        else if (id == 2)
            emit groupsRequested();
    });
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
    m_conversationList->setItemDelegate(new ConversationDelegate(m_conversationList));
    m_conversationList->setMouseTracking(true);
    m_conversationList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_conversationList->setFrameShape(QFrame::NoFrame);
    m_conversationList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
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
    m_groupMembersButton = new QPushButton(QStringLiteral("群成员"), header);
    m_groupMembersButton->setObjectName(QStringLiteral("secondaryButton"));
    m_groupMembersButton->hide();
    m_realtimeStatus = new QLabel(QStringLiteral("实时连接尚未建立"), header);
    m_realtimeStatus->setObjectName(QStringLiteral("statusText"));
    m_userLabel = new QLabel(header);
    m_userLabel->setObjectName(QStringLiteral("userLabel"));
    headerLayout->addWidget(m_chatTitle);
    headerLayout->addSpacing(10);
    headerLayout->addWidget(m_groupMembersButton);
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
    auto *messagePage = new QWidget(m_chatStack);
    auto *messageLayout = new QVBoxLayout(messagePage);
    messageLayout->setContentsMargins(0, 0, 0, 0);
    m_messageList = new QListView(messagePage);
    m_messageList->setObjectName(QStringLiteral("messageList"));
    m_messageList->setModel(m_messages);
    m_messageDelegate = new MessageDelegate(m_messageList);
    m_messageList->setItemDelegate(m_messageDelegate);
    m_messageList->setFrameShape(QFrame::NoFrame);
    m_messageList->setSelectionMode(QAbstractItemView::NoSelection);
    m_messageList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_messageList->setMouseTracking(true);
    messageLayout->addWidget(m_messageList);
    m_chatStack->addWidget(messagePage);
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
    m_attachButton = new QPushButton(QStringLiteral("附件"), composer);
    m_attachButton->setObjectName(QStringLiteral("secondaryButton"));
    m_attachButton->setEnabled(false);
    m_uploadProgress = new QProgressBar(composer);
    m_uploadProgress->setRange(0, 100);
    m_uploadProgress->setFixedWidth(120);
    m_uploadProgress->setTextVisible(true);
    m_uploadProgress->hide();
    auto *hint = new QLabel(QStringLiteral("输入内容会先保存在本机"), composer);
    hint->setObjectName(QStringLiteral("mutedText"));
    m_sendButton = new QPushButton(QStringLiteral("发送"), composer);
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    m_sendButton->setEnabled(false);
    actions->addWidget(m_attachButton);
    actions->addWidget(hint);
    actions->addStretch();
    actions->addWidget(m_uploadProgress);
    actions->addWidget(m_sendButton);
    composerLayout->addWidget(m_composer, 1);
    composerLayout->addLayout(actions);
    layout->addWidget(composer);
    connect(m_groupMembersButton, &QPushButton::clicked, this, [this]() {
        if (!m_selectedConversationId.isEmpty())
            emit groupMembersRequested(m_selectedConversationId);
    });
    connect(m_attachButton, &QPushButton::clicked, this, [this]() {
        if (m_selectedConversationId.isEmpty())
            return;
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择图片或文件"), QString(),
            QStringLiteral("常用文件 (*.png *.jpg *.jpeg *.gif *.webp *.pdf *.txt *.zip *.doc *.docx);;所有文件 (*.*)"));
        if (!path.isEmpty())
            emit attachmentSendRequested(m_selectedConversationId, path);
    });
    connect(m_messageDelegate, &MessageDelegate::attachmentRequested, this, [this](const QModelIndex &index) {
        const QString localPath = index.data(MessageModel::LocalPathRole).toString();
        if (!localPath.isEmpty()) {
            emit localFileRequested(localPath);
            return;
        }
        emit attachmentRequested(index.data(MessageModel::AttachmentIdRole).toString(),
                                 index.data(MessageModel::FileNameRole).toString());
    });
    connect(m_messageDelegate, &MessageDelegate::retryRequested, this, [this](const QModelIndex &index) {
        ChatMessage message;
        message.clientMsgId = index.data(MessageModel::ClientMsgIdRole).toString();
        message.conversationId = index.data(MessageModel::ConversationIdRole).toString();
        message.senderId = index.data(MessageModel::SenderIdRole).toString();
        message.seq = index.data(MessageModel::SeqRole).toString();
        message.text = index.data(MessageModel::TextRole).toString();
        message.createdAt = index.data(MessageModel::CreatedAtRole).toDateTime();
        message.state = MessageState::Failed;
        message.kind = static_cast<MessageKind>(index.data(MessageModel::KindRole).toInt());
        message.attachmentId = index.data(MessageModel::AttachmentIdRole).toString();
        emit retryRequested(message);
    });
    m_composer->installEventFilter(this);
    return pane;
}

void MainWindow::setCurrentUser(const UserProfile &user)
{
    const QString displayName = user.nickname.isEmpty() ? user.username : user.nickname;
    m_userLabel->setText(displayName);
    if (m_messageDelegate)
        m_messageDelegate->setCurrentUserId(user.id);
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

QString MainWindow::selectedConversationId() const
{
    return m_selectedConversationId;
}

void MainWindow::setUploadProgress(int percent)
{
    if (percent < 0 || percent >= 100) {
        m_uploadProgress->hide();
        return;
    }
    m_uploadProgress->setValue(percent);
    m_uploadProgress->show();
}

void MainWindow::updateConversationPreview(const QString &conversationId, const QString &preview,
                                           const QDateTime &time, quint64 unreadIncrement)
{
    m_conversations->updatePreview(conversationId, preview, time, unreadIncrement);
}

void MainWindow::submitComposer()
{
    const QString text = m_composer->toPlainText();
    if (m_selectedConversationId.isEmpty() || text.trimmed().isEmpty())
        return;
    emit messageSendRequested(m_selectedConversationId, text);
    m_composer->clear();
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_composer && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if ((keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter)
            && !(keyEvent->modifiers() & Qt::ShiftModifier)) {
            submitComposer();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateEmptyState()
{
    const bool empty = m_conversations->rowCount() == 0;
    m_conversationStack->setCurrentIndex(empty ? 0 : 1);
}
