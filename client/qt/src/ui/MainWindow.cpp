#include "ui/MainWindow.h"
#include "ui/RequestBadge.h"
#include "ui/GroupDirectory.h"
#include "ui/Avatar.h"
#include "ui/Theme.h"

#include "models/ConversationFilterModel.h"
#include "models/MessageModel.h"
#include "models/ConversationModel.h"
#include "ui/ConversationDelegate.h"
#include "ui/MessageDelegate.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QShortcut>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

MainWindow::MainWindow(ConversationModel *conversations, MessageModel *messages, QWidget *parent)
    : QMainWindow(parent)
    , m_conversations(conversations)
    , m_messages(messages)
{
    setWindowTitle(QStringLiteral("IM-Go"));
    setMinimumSize(900, 600);
    resize(1100, 740);
    m_conversationFilter = new ConversationFilterModel(this);
    m_conversationFilter->setSourceModel(m_conversations);

    auto *central = new QWidget(this);
    central->setObjectName(QStringLiteral("mainSurface"));
    auto *root = new QHBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(createNavigation());

    m_contentStack = new QStackedWidget(central);
    auto *splitter = new QSplitter(Qt::Horizontal, central);
    splitter->setObjectName(QStringLiteral("mainSplitter"));
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(createConversationPane());
    splitter->addWidget(createChatPane());
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({294, 760});
    m_contentStack->addWidget(splitter);
    m_groupDirectory = new GroupDirectory(m_conversations);
    m_contentStack->addWidget(m_groupDirectory);
    connect(m_groupDirectory, &GroupDirectory::createRequested, this, &MainWindow::createGroupRequested);
    connect(m_groupDirectory, &GroupDirectory::chatRequested, this, &MainWindow::openConversationById);
    connect(m_groupDirectory, &GroupDirectory::manageRequested, this, &MainWindow::groupMembersRequested);
    connect(m_groupDirectory, &GroupDirectory::membersRequested, this, &MainWindow::memberListRequested);
    root->addWidget(m_contentStack, 1);

    setCentralWidget(central);
    connect(m_conversations, &QAbstractItemModel::modelReset, this, &MainWindow::updateEmptyState);
    connect(m_conversations, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &first, const QModelIndex &, const QList<int> &roles) {
        if ((roles.contains(ConversationModel::AvatarPathRole) || roles.contains(ConversationModel::GroupAvatarPathsRole))
            && first.data(ConversationModel::ConversationIdRole).toString() == m_selectedConversationId)
            updateChatHeader();
    });
    connect(m_conversationFilter, &QAbstractItemModel::rowsInserted, this, &MainWindow::updateEmptyState);
    connect(m_conversationFilter, &QAbstractItemModel::rowsRemoved, this, &MainWindow::updateEmptyState);
    connect(m_messages, &QAbstractItemModel::modelAboutToBeReset,
            this, &MainWindow::rememberScrollAnchor);
    connect(m_messages, &QAbstractItemModel::modelReset, this, &MainWindow::restoreScrollAnchor);
    connect(m_messages, &QAbstractItemModel::rowsAboutToBeInserted, this, [this]() {
        m_wasNearBottom = isMessageViewNearBottom();
    });
    connect(m_messages, &QAbstractItemModel::rowsInserted, this, [this]() {
        if (m_wasNearBottom) {
            QTimer::singleShot(0, m_messageList, &QListView::scrollToBottom);
        }
    });
    connect(m_composer, &QTextEdit::textChanged, this, [this]() {
        updateComposerState();
    });
    connect(m_conversationList, &QListView::clicked, this, &MainWindow::showConversation);
    connect(m_conversationList, &QListView::activated, this, &MainWindow::showConversation);
    connect(m_sendButton, &QPushButton::clicked, this, &MainWindow::submitComposer);
    updateEmptyState();
}

void MainWindow::openDirectConversation(const ConversationSummary &conversation)
{
    if (conversation.id.isEmpty())
        return;
    m_conversations->ensureConversation(conversation);
    openConversationById(conversation.id);
}

void MainWindow::showCreatedGroup(const ConversationSummary &group)
{
    if (group.type != 2 || group.id.isEmpty())
        return;
    m_conversations->ensureConversation(group);
    m_groupDirectory->selectGroup(group.id);
}

void MainWindow::openConversationById(const QString &id)
{
    const int row = m_conversations->rowOf(id);
    if (row < 0)
        return;
    m_search->clear();
    const auto source = m_conversations->index(row, 0);
    const auto index = m_conversationFilter->mapFromSource(source);
    showConversationWorkspace();
    m_conversationList->setCurrentIndex(index);
    m_conversationList->scrollTo(index);
    const bool resuming = id == m_selectedConversationId;
    showConversation(index);
    // 从资料页重新进入同一会话时，也需同步离开聊天页期间累积的未读消息。
    if (resuming)
        emit conversationSelected(id);
}

void MainWindow::showConversation(const QModelIndex &index)
{
    if (!index.isValid())
        return;
    if (index.data(ConversationModel::ConversationIdRole).toString() == m_selectedConversationId) {
        m_composer->setFocus();
        return;
    }
    m_memberPanel->hide();
    positionMemberPanel();
    m_memberSearch->clear();
    m_members->clear();
    m_memberTitle->setText(QStringLiteral("正在加载群成员…"));
    m_memberCount = -1;
    m_memberLoadFailed = false;
    m_messageDelegate->setSenderNames({});
    const bool unread = index.data(ConversationModel::UnreadRole).toULongLong() > 0;
    m_messageDelegate->setFirstUnread(unread ? index.data(ConversationModel::LastReadSeqRole).toULongLong() + 1 : 0);
    showConversationWorkspace();
    saveCurrentDraft();
    m_selectedConversationId = index.data(ConversationModel::ConversationIdRole).toString();
    m_selectedConversationType = index.data(ConversationModel::TypeRole).toInt();
    updateChatHeader();
    if (m_selectedConversationType == 2)
        emit memberListRequested(m_selectedConversationId);
    setActionStatus({});
    m_imageButton->setEnabled(true);
    m_groupMembersButton->setVisible(m_selectedConversationType == 2);
    m_composer->setEnabled(!m_selectedConversationId.isEmpty());
    m_attachButton->setEnabled(!m_selectedConversationId.isEmpty());
    m_composer->setPlaceholderText(QStringLiteral("输入消息…"));
    m_composer->setPlainText(m_drafts.value(m_selectedConversationId));
    updateComposerState();
    m_chatStack->setCurrentIndex(1);
    m_forceScrollOnNextReset = true;
    emit conversationSelected(m_selectedConversationId);
    m_composer->setFocus();
}

QPushButton *MainWindow::createNavButton(const QString &text, const QString &glyph, bool selectable)
{
    auto *button = new QPushButton(this);
    button->setObjectName(QStringLiteral("navButton"));
    button->setCheckable(selectable);
    button->setToolTip(text);
    button->setAccessibleName(text);
    QIcon icon = Theme::icon(glyph + QStringLiteral("_24_regular"), 24);
    if (selectable) {
        const auto active = glyph == QStringLiteral("people_team") ? QStringLiteral("_24_regular")
                                                                   : QStringLiteral("_24_filled");
        icon.addPixmap(Theme::glyph(glyph + active, Theme::accent, 24),
                       QIcon::Normal, QIcon::On);
    }
    button->setIcon(icon);
    button->setIconSize(QSize(24, 24));
    button->setFixedSize(44, 44);
    return button;
}

QWidget *MainWindow::createNavigation()
{
    auto *nav = new QFrame(this);
    nav->setObjectName(QStringLiteral("navigation"));
    nav->setFixedWidth(68);
    auto *layout = new QVBoxLayout(nav);
    layout->setContentsMargins(6, 18, 6, 10);
    layout->setSpacing(6);

    m_currentAvatar = new QLabel(nav);
    m_currentAvatar->hide();
    m_currentAvatar->setObjectName(QStringLiteral("navAvatar"));
    m_currentAvatar->setAlignment(Qt::AlignCenter);
    m_currentAvatar->setFixedSize(38, 38);
    layout->addWidget(m_currentAvatar, 0, Qt::AlignHCenter);
    layout->addSpacing(12);

    auto *group = new QButtonGroup(nav);
    group->setExclusive(true);
    m_messagesNav = createNavButton(QStringLiteral("消息"), QStringLiteral("chat"), true);
    m_messageBadge = new RequestBadge(m_messagesNav, Qt::AlignTop, true);
    const auto refreshUnread = [this]() {
        quint64 total = 0;
        for (int row = 0; row < m_conversations->rowCount(); ++row)
            total += m_conversations->index(row).data(ConversationModel::UnreadRole).toULongLong();
        m_messageBadge->setCount(total);
    };
    connect(m_conversations, &QAbstractItemModel::dataChanged, this,
            [refreshUnread](const QModelIndex &, const QModelIndex &, const QList<int> &roles) {
        if (roles.isEmpty() || roles.contains(ConversationModel::UnreadRole))
            refreshUnread();
    });
    connect(m_conversations, &QAbstractItemModel::rowsInserted, this, refreshUnread);
    connect(m_conversations, &QAbstractItemModel::rowsRemoved, this, refreshUnread);
    connect(m_conversations, &QAbstractItemModel::modelReset, this, refreshUnread);
    refreshUnread();
    m_contactsNav = createNavButton(QStringLiteral("联系人"), QStringLiteral("contact_card"), true);
    m_requestBadge = new RequestBadge(m_contactsNav, Qt::AlignTop);
    auto *groups = createNavButton(QStringLiteral("群聊"), QStringLiteral("people_team"), true);
    group->addButton(m_messagesNav, 0);
    group->addButton(m_contactsNav, 1);
    group->addButton(groups, 2);
    m_messagesNav->setChecked(true);
    for (auto *button : {m_messagesNav, m_contactsNav, groups})
        layout->addWidget(button, 0, Qt::AlignHCenter);
    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == 0) {
            const bool returning = m_contentStack->currentIndex() != 0;
            showConversationWorkspace();
            if (returning && !m_selectedConversationId.isEmpty())
                emit conversationSelected(m_selectedConversationId);
        } else if (id == 1)
            emit contactsRequested();
        else if (id == 2) {
            m_contentStack->setCurrentWidget(m_groupDirectory);
            emit groupsRequested();
        }
    });
    layout->addStretch();

    m_realtimeStatus = new QLabel(QStringLiteral("离线"), nav);
    m_realtimeStatus->setObjectName(QStringLiteral("connectionStatus"));
    m_realtimeStatus->setAlignment(Qt::AlignCenter);
    m_realtimeStatus->setWordWrap(true);

    auto *settings = createNavButton(QStringLiteral("设置"), QStringLiteral("settings"));
    connect(settings, &QPushButton::clicked, this, &MainWindow::settingsRequested);
    layout->addWidget(settings, 0, Qt::AlignHCenter);
    auto *logout = createNavButton(QStringLiteral("退出当前账号"), QStringLiteral("sign_out"));
    connect(logout, &QPushButton::clicked, this, &MainWindow::logoutRequested);
    layout->addWidget(logout, 0, Qt::AlignHCenter);
    layout->addWidget(m_realtimeStatus);
    return nav;
}

QWidget *MainWindow::createConversationPane()
{
    auto *pane = new QFrame(this);
    pane->setObjectName(QStringLiteral("conversationPane"));
    pane->setMinimumWidth(250);
    pane->setMaximumWidth(420);
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *top = new QWidget(pane);
    auto *topLayout = new QHBoxLayout(top);
    topLayout->setContentsMargins(16, 15, 16, 13);
    auto *title = new QLabel(QStringLiteral("消息"), top);
    title->setObjectName(QStringLiteral("paneTitle"));
    topLayout->addWidget(title);
    topLayout->addStretch();
    auto *start = new QPushButton(Theme::icon(QStringLiteral("add_20_regular"), 20, Theme::accent), {}, top);
    start->setObjectName(QStringLiteral("newChat"));
    start->setFixedSize(34, 34);
    start->setIconSize(QSize(20, 20));
    start->setToolTip(QStringLiteral("从联系人发起聊天"));
    start->setAccessibleName(start->toolTip());
    connect(start, &QPushButton::clicked, this, &MainWindow::contactsRequested);
    topLayout->addWidget(start);
    layout->addWidget(top);

    m_search = new QLineEdit(pane);
    auto *search = m_search;
    search->addAction(Theme::icon(QStringLiteral("search_20_regular"), 20, Theme::secondary), QLineEdit::LeadingPosition);
    auto *shortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(shortcut, &QShortcut::activated, this, [this]() {
        if (m_groupDirectory->isVisible()) {
            m_groupDirectory->setFocus(Qt::ShortcutFocusReason);
            return;
        }
        if (m_contactsWorkspace && m_contactsWorkspace->isVisible()) {
            m_contactsWorkspace->setFocus(Qt::ShortcutFocusReason);
            return;
        }
        showConversationWorkspace();
        m_search->setFocus();
        m_search->selectAll();
    });
    search->setObjectName(QStringLiteral("conversationSearch"));
    search->setPlaceholderText(QStringLiteral("搜索会话或摘要"));
    auto *keyHint = new QLabel(QStringLiteral("Ctrl+K"), search);
    keyHint->setObjectName(QStringLiteral("searchKey"));
    keyHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *hintLayout = new QHBoxLayout(search);
    hintLayout->setContentsMargins(0, 0, 7, 0);
    hintLayout->addWidget(keyHint, 0, Qt::AlignRight | Qt::AlignVCenter);
    connect(search, &QLineEdit::textChanged, keyHint, [keyHint](const QString &text) {
        keyHint->setVisible(text.isEmpty());
    });
    search->setClearButtonEnabled(true);
    search->setAccessibleName(QStringLiteral("搜索本地会话"));
    auto *searchWrap = new QWidget(pane);
    auto *searchLayout = new QHBoxLayout(searchWrap);
    searchLayout->setContentsMargins(15, 0, 15, 15);
    searchLayout->addWidget(search);
    layout->addWidget(searchWrap);
    connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_conversationFilter->setFilterText(text.trimmed());
        updateEmptyState();
    });

    m_conversationStack = new QStackedWidget(pane);
    m_emptyHint = new QLabel(QStringLiteral("暂无会话\n添加好友后可发起单聊"), m_conversationStack);
    m_emptyHint->setObjectName(QStringLiteral("emptyState"));
    m_emptyHint->setAlignment(Qt::AlignCenter);
    m_emptyHint->setWordWrap(true);
    m_conversationList = new QListView(m_conversationStack);
    m_conversationList->setObjectName(QStringLiteral("conversationList"));
    m_conversationList->setModel(m_conversationFilter);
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
    header->setFixedHeight(68);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(24, 0, 24, 0);
    headerLayout->setSpacing(11);
    m_chatAvatar = new QLabel(header);
    m_chatAvatar->setObjectName("chatAvatar");
    m_chatAvatar->setFixedSize(36, 36);
    m_chatAvatar->hide();
    headerLayout->addWidget(m_chatAvatar);
    m_chatTitle = new QLabel(QStringLiteral("IM-Go"), header);
    m_chatTitle->setTextFormat(Qt::PlainText);
    m_chatTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_chatTitle->setObjectName(QStringLiteral("chatTitle"));
    m_groupMembersButton = new QPushButton(QStringLiteral("群成员"), header);
    m_groupMembersButton->setObjectName(QStringLiteral("secondaryButton"));
    m_groupMembersButton->setIcon(Theme::icon(QStringLiteral("people_24_regular")));
    m_groupMembersButton->hide();
    m_syncStatus = new QLabel(QStringLiteral("未同步"), header);
    m_syncStatus->setObjectName(QStringLiteral("syncStatus"));
    auto *titles = new QVBoxLayout;
    titles->setSpacing(1);
    titles->setContentsMargins(0, 9, 0, 9);
    titles->addWidget(m_chatTitle);
    titles->addWidget(m_syncStatus);
    headerLayout->addLayout(titles, 1);
    headerLayout->addWidget(m_groupMembersButton);
    layout->addWidget(header);

    m_chatStack = new QStackedWidget(pane);
    auto *empty = new QWidget(m_chatStack);
    auto *emptyLayout = new QVBoxLayout(empty);
    auto *emptyIcon = new QLabel(empty);
    emptyIcon->setPixmap(Theme::glyph(QStringLiteral("chat_multiple_24_regular"), QColor("#91ACD9"), 48));
    emptyIcon->setAlignment(Qt::AlignCenter);
    auto *emptyTitle = new QLabel(QStringLiteral("选择一个会话开始聊天"), empty);
    emptyTitle->setObjectName(QStringLiteral("emptyState"));
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto *emptyText = new QLabel(QStringLiteral("按 Ctrl+K 搜索会话"), empty);
    emptyText->setObjectName(QStringLiteral("mutedText"));
    emptyText->setAlignment(Qt::AlignCenter);
    emptyLayout->addStretch();
    emptyLayout->addWidget(emptyIcon);
    emptyLayout->addSpacing(8);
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
    m_messageList->setResizeMode(QListView::Adjust);
    messageLayout->addWidget(m_messageList);
    m_chatStack->addWidget(messagePage);
    layout->addWidget(m_chatStack, 1);

    auto *composer = new QFrame(pane);
    composer->setObjectName(QStringLiteral("composer"));
    composer->setFixedHeight(124);
    auto *composerLayout = new QVBoxLayout(composer);
    composerLayout->setContentsMargins(18, 10, 20, 12);
    composerLayout->setSpacing(6);
    m_composer = new QTextEdit(composer);
    m_composer->setAcceptRichText(false);
    m_composer->setTabChangesFocus(true);
    m_composer->setMinimumHeight(54);
    m_composer->setMaximumHeight(96);
    m_composer->setPlaceholderText(QStringLiteral("选择会话后输入消息"));
    m_composer->setEnabled(false);
    auto *actions = new QHBoxLayout();
    auto *tools = new QHBoxLayout;
    tools->setSpacing(5);
    auto addTool = [composer, tools](const QString &name, const QString &icon) {
        auto *button = new QPushButton(Theme::icon(icon), {}, composer);
        button->setIconSize(QSize(20, 20));
        button->setObjectName(QStringLiteral("composerTool"));
        button->setFixedSize(32, 30);
        button->setAccessibleName(name);
        button->setToolTip(QStringLiteral("发送%1").arg(name));
        button->setEnabled(false);
        tools->addWidget(button);
        return button;
    };
    m_attachButton = addTool(QStringLiteral("附件"), QStringLiteral("attach_20_regular"));
    m_imageButton = addTool(QStringLiteral("图片"), QStringLiteral("image_20_regular"));
    actions->addLayout(tools);
    m_uploadProgress = new QProgressBar(composer);
    m_uploadProgress->setRange(0, 100);
    m_uploadProgress->setFixedWidth(120);
    m_uploadProgress->setTextVisible(true);
    m_uploadProgress->hide();
    m_actionStatus = new QLabel(composer);
    m_actionStatus->setTextFormat(Qt::PlainText);
    m_actionStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_actionStatus->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_actionStatus->setObjectName(QStringLiteral("actionStatus"));
    m_sendButton = new QPushButton(QStringLiteral("发送"), composer);
    m_sendButton->setIcon(Theme::icon(QStringLiteral("send_20_filled"), 18, Theme::surface));
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    m_sendButton->setEnabled(false);
    QWidget::setTabOrder(m_composer, m_sendButton);
    actions->setSpacing(12);
    actions->addWidget(m_actionStatus, 1);
    actions->addWidget(m_uploadProgress);
    actions->addWidget(m_sendButton);
    composerLayout->addWidget(m_composer, 1);
    composerLayout->addLayout(actions);
    layout->addWidget(composer);
    createMemberPanel(pane);
    connect(m_imageButton, &QPushButton::clicked, this, [this]() {
        if (m_selectedConversationId.isEmpty())
            return;
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择图片"), {},
            QStringLiteral("图片 (*.png *.jpg *.jpeg *.gif *.webp)"));
        if (!path.isEmpty())
            emit attachmentSendRequested(m_selectedConversationId, path);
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
        const MessageKind kind = static_cast<MessageKind>(
            index.data(MessageModel::KindRole).toInt());
        const QString localPath = index.data(MessageModel::LocalPathRole).toString();
        if (kind == MessageKind::File && !localPath.isEmpty()) {
            emit localFileRequested(localPath);
            return;
        }
        emit attachmentRequested(index.data(MessageModel::AttachmentIdRole).toString(),
                                 index.data(MessageModel::FileNameRole).toString());
    });
    connect(m_messageDelegate, &MessageDelegate::imagePreviewRequested, this, [this](const QModelIndex &index) {
        emit imagePreviewRequested(index.data(MessageModel::ThumbnailPathRole).toString(),
                                   index.data(MessageModel::FileNameRole).toString());
    });
    connect(m_messageDelegate, &MessageDelegate::transferCancelRequested, this, [this](const QModelIndex &index) {
        const int direction = index.data(MessageModel::TransferDirectionRole).toInt();
        emit transferCancelRequested(index.data(MessageModel::AttachmentIdRole).toString(),
                                     index.data(MessageModel::ClientMsgIdRole).toString(),
                                     direction == static_cast<int>(TransferDirection::Upload));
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
        message.fileName = index.data(MessageModel::FileNameRole).toString();
        message.fileSize = index.data(MessageModel::FileSizeRole).toLongLong();
        message.mime = index.data(MessageModel::MimeRole).toString();
        message.localPath = index.data(MessageModel::LocalPathRole).toString();
        emit retryRequested(message);
    });
    m_composer->installEventFilter(this);
    return pane;
}

void MainWindow::updateChatHeader()
{
    const int row = m_conversations->rowOf(m_selectedConversationId);
    if (row < 0) {
        m_syncStatus->setText(m_syncText);
        return;
    }
    const auto index = m_conversations->index(row, 0);
    const bool group = m_selectedConversationType == 2;
    const auto title = index.data(ConversationModel::PeerNameRole).toString();
    m_chatTitle->setToolTip(title.toHtmlEscaped());
    m_chatTitle->setText(title);
    const QPixmap avatar = group
        ? Avatar::groupPixmap(36, index.data(ConversationModel::GroupAvatarPathsRole).toStringList())
        : Avatar::pixmap(36, index.data(ConversationModel::AvatarPathRole).toString());
    m_chatAvatar->setPixmap(avatar);
    m_chatAvatar->setVisible(!avatar.isNull());
    QString detail = group ? QStringLiteral("群聊") : QStringLiteral("单聊");
    if (group && m_memberCount >= 0)
        detail = QStringLiteral("%1 位成员").arg(m_memberCount);
    if (!m_syncText.isEmpty() && m_syncText != QStringLiteral("在线") && m_syncText != QStringLiteral("已同步"))
        detail += QStringLiteral(" · ") + m_syncText;
    m_syncStatus->setText(detail);
}

void MainWindow::createMemberPanel(QWidget *pane)
{
    m_memberPanel = new QFrame(pane);
    m_memberPanel->setObjectName(QStringLiteral("memberPanel"));
    auto *layout = new QVBoxLayout(m_memberPanel);
    layout->setContentsMargins(16, 15, 16, 16);
    layout->setSpacing(12);
    auto *heading = new QHBoxLayout;
    m_memberTitle = new QLabel(m_memberPanel);
    m_memberTitle->setObjectName(QStringLiteral("dialogSectionTitle"));
    heading->addWidget(m_memberTitle, 1);
    auto *close = new QPushButton(QStringLiteral("收起"), m_memberPanel);
    close->setObjectName(QStringLiteral("linkButton"));
    heading->addWidget(close);
    layout->addLayout(heading);
    m_memberSearch = new QLineEdit(m_memberPanel);
    m_memberSearch->setPlaceholderText(QStringLiteral("搜索群成员"));
    m_memberSearch->setClearButtonEnabled(true);
    layout->addWidget(m_memberSearch);
    m_members = new QListWidget(m_memberPanel);
    m_members->setObjectName(QStringLiteral("members"));
    m_members->setSelectionMode(QAbstractItemView::NoSelection);
    m_members->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_members->setTextElideMode(Qt::ElideRight);
    m_members->setIconSize(QSize(28, 28));
    layout->addWidget(m_members, 1);
    auto *manage = new QPushButton(QStringLiteral("管理群成员"), m_memberPanel);
    manage->setObjectName(QStringLiteral("secondaryButton"));
    layout->addWidget(manage);
    m_memberPanel->hide();
    pane->installEventFilter(this);
    connect(m_memberSearch, &QLineEdit::textChanged, this, [this](const QString &query) {
        for (int i = 0; i < m_members->count(); ++i) {
            auto *item = m_members->item(i);
            item->setHidden(!item->data(Qt::UserRole).toString().contains(query.trimmed(), Qt::CaseInsensitive));
        }
    });
    connect(manage, &QPushButton::clicked, this, [this]() {
        emit groupMembersRequested(m_selectedConversationId);
    });
    connect(close, &QPushButton::clicked, m_groupMembersButton, &QPushButton::click);
    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), m_memberPanel);
    connect(escape, &QShortcut::activated, close, &QPushButton::click);
    connect(m_groupMembersButton, &QPushButton::clicked, this, [this]() {
        const bool opening = m_memberPanel->isHidden();
        m_memberPanel->setVisible(opening);
        positionMemberPanel();
        if (opening) {
            m_memberSearch->setFocus();
            if (m_memberLoadFailed) {
                m_memberLoadFailed = false;
                m_memberTitle->setText(QStringLiteral("正在加载群成员…"));
                emit memberListRequested(m_selectedConversationId);
            }
        } else {
            m_composer->setFocus();
        }
    });
}

void MainWindow::positionMemberPanel()
{
    constexpr int width = 260;
    auto *pane = m_memberPanel->parentWidget();
    const bool dock = !m_memberPanel->isHidden() && pane->width() >= 780;
    pane->layout()->setContentsMargins(0, 0, dock ? width : 0, 0);
    m_memberPanel->setGeometry(pane->width() - width, 0, width, pane->height());
    m_memberPanel->raise();
}

void MainWindow::setGroupMembers(const QString &conversationId, const QVector<GroupMemberItem> &members)
{
    m_groupDirectory->setMembers(conversationId, members);
    if (conversationId != m_selectedConversationId || m_selectedConversationType != 2)
        return;
    m_members->clear();
    m_memberLoadFailed = false;
    m_memberCount = members.size();
    m_memberTitle->setText(QStringLiteral("群成员（%1）").arg(m_memberCount));
    QHash<QString, QString> names;
    for (const auto &member : members) {
        const QString name = member.nickname.isEmpty() ? member.username : member.nickname;
        names.insert(member.userId, name);
        const QString role = member.role == 2 ? QStringLiteral(" · 群主")
                           : member.role == 1 ? QStringLiteral(" · 管理员") : QString();
        auto *item = new QListWidgetItem(name + role, m_members);
        item->setData(Qt::UserRole + 1, member.userId);
        const QString detail = name + role + QStringLiteral("  @") + member.username;
        item->setData(Qt::UserRole, detail);
        item->setToolTip(detail.toHtmlEscaped());
        item->setHidden(!detail.contains(m_memberSearch->text().trimmed(), Qt::CaseInsensitive));
    }
    m_messageDelegate->setSenderNames(names);
    m_messageList->doItemsLayout();
    updateChatHeader();
}

void MainWindow::setMemberAvatar(const QString &userId, const QString &path)
{
    m_groupDirectory->setMemberAvatar(userId, path);
    Avatar::updateList(m_members, userId, path, Qt::UserRole + 1);
}

void MainWindow::groupMembersFailed(const QString &conversationId)
{
    m_groupDirectory->membersFailed(conversationId);
    if (conversationId == m_selectedConversationId && m_selectedConversationType == 2) {
        m_memberLoadFailed = true;
        m_memberTitle->setText(QStringLiteral("成员加载失败"));
    }
}

void MainWindow::setCurrentUser(const UserProfile &user)
{
    const QString displayName = user.nickname.isEmpty() ? user.username : user.nickname;
    m_currentAvatar->setToolTip(displayName.toHtmlEscaped());
    setCurrentUserAvatar(user.avatarPath);
    if (m_messageDelegate)
        m_messageDelegate->setCurrentUserId(user.id);
    setWindowTitle(QStringLiteral("IM-Go — %1").arg(displayName));
}

void MainWindow::setCurrentUserAvatar(const QString &localPath)
{
    const QPixmap image = Avatar::pixmap(38, localPath);
    m_currentAvatar->setPixmap(image);
    m_currentAvatar->setVisible(!image.isNull());
}

void MainWindow::setRealtimeStatus(const QString &status)
{
    setConnectionStatus(status);
}

void MainWindow::setConnectionStatus(const QString &status)
{
    if (!m_realtimeStatus)
        return;
    m_realtimeStatus->setToolTip(status);
    m_realtimeStatus->setText(status.size() > 6 ? QStringLiteral("连接异常") : status);
    m_realtimeStatus->setProperty("online", status == QStringLiteral("在线"));
    m_realtimeStatus->style()->unpolish(m_realtimeStatus);
    m_realtimeStatus->style()->polish(m_realtimeStatus);
}

void MainWindow::setSyncStatus(const QString &status)
{
    m_syncText = status;
    updateChatHeader();
}

void MainWindow::setActionStatus(const QString &status)
{
    m_actionStatus->setToolTip(status.toHtmlEscaped());
    m_actionStatus->setText(status);
}

void MainWindow::setConversations(const QVector<ConversationSummary> &conversations)
{
    const QString selected = m_selectedConversationId;
    m_conversations->replace(conversations);
    if (!selected.isEmpty()) {
        const int row = m_conversations->rowOf(selected);
        if (row >= 0) {
            const QModelIndex sourceIndex = m_conversations->index(row, 0);
            const QModelIndex proxyIndex = m_conversationFilter->mapFromSource(sourceIndex);
            if (proxyIndex.isValid()) {
                m_conversationList->setCurrentIndex(proxyIndex);
                m_conversationList->scrollTo(proxyIndex, QAbstractItemView::EnsureVisible);
            }
            m_selectedConversationType = sourceIndex.data(ConversationModel::TypeRole).toInt();
            updateChatHeader();
        }
    }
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
                                           const QDateTime &time, quint64 unreadIncrement,
                                           const QString &seq)
{
    m_conversations->updatePreview(conversationId, preview, time, unreadIncrement, seq);
}

void MainWindow::markConversationRead(const QString &conversationId, const QString &throughSeq)
{
    m_conversations->markRead(conversationId, throughSeq);
}

bool MainWindow::isConversationVisiblyActive() const
{
    return isVisible() && isActiveWindow() && !isMinimized() && m_contentStack->currentIndex() == 0
        && !m_selectedConversationId.isEmpty();
}

void MainWindow::handleLocalMessageCreated(const ChatMessage &message)
{
    if (message.conversationId == m_selectedConversationId
        && message.kind == MessageKind::Text
        && m_composer->toPlainText() == message.text) {
        m_composer->clear();
        m_drafts.remove(message.conversationId);
    }
}

void MainWindow::resetForAccountChange()
{
    m_memberPanel->hide();
    positionMemberPanel();
    m_members->clear();
    m_memberSearch->clear();
    m_search->clear();
    m_currentAvatar->hide();
    m_currentAvatar->setToolTip({});
    m_chatAvatar->hide();
    m_imageButton->setEnabled(false);
    m_messageDelegate->setSenderNames({});
    m_messageDelegate->setFirstUnread(0);
    m_chatTitle->setToolTip({});
    m_selectedConversationId.clear();
    m_selectedConversationType = 1;
    m_drafts.clear();
    m_scrollAnchorSeq.clear();
    m_forceScrollOnNextReset = false;
    m_conversations->clear();
    m_groupDirectory->reset();
    m_messages->clear();
    m_composer->clear();
    m_composer->setEnabled(false);
    m_composer->setPlaceholderText(QStringLiteral("选择会话后输入消息"));
    m_attachButton->setEnabled(false);
    m_groupMembersButton->hide();
    m_chatTitle->setText(QStringLiteral("IM-Go"));
    setSyncStatus(QStringLiteral("未同步"));
    setActionStatus({});
    showConversationWorkspace();
    m_chatStack->setCurrentIndex(0);
    m_conversationList->clearSelection();
    m_uploadProgress->hide();
    updateComposerState();
}

void MainWindow::setPendingCount(int count)
{
    m_requestBadge->setCount(count);
}

void MainWindow::setContactsWorkspace(QWidget *workspace)
{
    if (!workspace || m_contactsWorkspace)
        return;
    m_contactsWorkspace = workspace;
    m_contentStack->addWidget(workspace);
}

void MainWindow::showContactsWorkspace()
{
    m_contactsNav->setChecked(true);
    if (m_contactsWorkspace)
        m_contentStack->setCurrentWidget(m_contactsWorkspace);
}

void MainWindow::showConversationWorkspace()
{
    m_messagesNav->setChecked(true);
    if (m_contentStack)
        m_contentStack->setCurrentIndex(0);
}

void MainWindow::submitComposer()
{
    const QString text = m_composer->toPlainText();
    if (m_selectedConversationId.isEmpty() || text.trimmed().isEmpty())
        return;
    emit messageSendRequested(m_selectedConversationId, text);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_memberPanel->parentWidget() && event->type() == QEvent::Resize)
        positionMemberPanel();
    if (watched == m_composer && (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut)) {
        QWidget *dock = m_composer->parentWidget();
        dock->setProperty("editing", event->type() == QEvent::FocusIn);
        dock->style()->unpolish(dock);
        dock->style()->polish(dock);
        dock->update();
    }
    if (watched == m_composer && event->type() == QEvent::FocusIn && m_memberPanel->isVisible()
        && m_memberPanel->parentWidget()->width() < 780) {
        m_memberPanel->hide();
        positionMemberPanel();
    }
    if (watched == m_composer && event->type() == QEvent::InputMethod)
        m_preediting = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
    if (watched == m_composer && event->type() == QEvent::FocusOut)
        m_preediting = false;
    if (watched == m_composer && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const bool isReturn = keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter;
        if (isReturn && !m_preediting && !(keyEvent->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier))) {
            if (!keyEvent->isAutoRepeat())
                submitComposer();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateEmptyState()
{
    const bool empty = m_conversationFilter->rowCount() == 0;
    m_emptyHint->setText(m_conversations->rowCount() == 0
                             ? QStringLiteral("还没有会话\n可从联系人发起聊天")
                             : QStringLiteral("没有匹配的会话\n尝试修改搜索内容"));
    m_conversationStack->setCurrentIndex(empty ? 0 : 1);
}

void MainWindow::updateComposerState()
{
    const bool ready = !m_selectedConversationId.isEmpty();
    if (m_composer)
        m_sendButton->setEnabled(ready && !m_composer->toPlainText().trimmed().isEmpty());
}

void MainWindow::saveCurrentDraft()
{
    if (!m_selectedConversationId.isEmpty())
        m_drafts.insert(m_selectedConversationId, m_composer->toPlainText());
}

void MainWindow::rememberScrollAnchor()
{
    if (!m_messageList || !m_messageList->verticalScrollBar())
        return;
    const int value = m_messageList->verticalScrollBar()->value();
    const QModelIndex anchor = m_messageList->indexAt(QPoint(4, value + 4));
    if (anchor.isValid()) {
        m_scrollAnchorSeq = anchor.data(MessageModel::SeqRole).toString();
        m_scrollAnchorOffset = value - m_messageList->visualRect(anchor).top();
    } else {
        m_scrollAnchorSeq.clear();
        m_scrollAnchorOffset = 0;
    }
}

void MainWindow::restoreScrollAnchor()
{
    if (m_forceScrollOnNextReset) {
        m_forceScrollOnNextReset = false;
        QTimer::singleShot(0, m_messageList, &QListView::scrollToBottom);
        return;
    }
    if (m_scrollAnchorSeq.isEmpty())
        return;
    for (int row = 0; row < m_messages->rowCount(); ++row) {
        const QModelIndex index = m_messages->index(row, 0);
        if (index.data(MessageModel::SeqRole).toString() != m_scrollAnchorSeq)
            continue;
        QTimer::singleShot(0, m_messageList, [this, index]() {
            m_messageList->scrollTo(index, QAbstractItemView::PositionAtTop);
            if (m_messageList->verticalScrollBar()) {
                m_messageList->verticalScrollBar()->setValue(
                    qMax(0, m_messageList->verticalScrollBar()->value() + m_scrollAnchorOffset));
            }
        });
        break;
    }
}

bool MainWindow::isMessageViewNearBottom() const
{
    if (!m_messageList || !m_messageList->verticalScrollBar())
        return true;
    const QScrollBar *scrollBar = m_messageList->verticalScrollBar();
    return scrollBar->maximum() - scrollBar->value() <= 48;
}
