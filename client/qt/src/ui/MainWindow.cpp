#include "ui/MainWindow.h"

#include "models/ConversationFilterModel.h"
#include "models/MessageModel.h"
#include "models/ConversationModel.h"
#include "ui/ConversationDelegate.h"
#include "ui/MessageDelegate.h"
#include "ui/SettingsDialog.h"

#include <QButtonGroup>
#include <QFileDialog>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputMethod>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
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

namespace {
QIcon navigationIcon(const QString &kind)
{
    QPixmap pixmap(40, 40);
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing, true);
    QPen pen(QColor(QStringLiteral("#536174")), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    if (kind == QStringLiteral("消息")) {
        painter.drawRoundedRect(QRectF(3, 4, 14, 10), 3, 3);
        painter.drawLine(QPointF(6, 14), QPointF(5, 17));
        painter.drawLine(QPointF(5, 17), QPointF(9, 14));
        painter.drawLine(QPointF(6.5, 8), QPointF(13.5, 8));
        painter.drawLine(QPointF(6.5, 11), QPointF(11.5, 11));
    } else if (kind == QStringLiteral("联系人")) {
        painter.drawEllipse(QRectF(7, 3, 6, 6));
        painter.drawArc(QRectF(4, 9, 12, 9), 15 * 16, 150 * 16);
    } else if (kind == QStringLiteral("群组")) {
        painter.drawEllipse(QRectF(5, 4, 4.5, 4.5));
        painter.drawEllipse(QRectF(10.5, 4, 4.5, 4.5));
        painter.drawArc(QRectF(2.5, 9, 8, 7), 20 * 16, 140 * 16);
        painter.drawArc(QRectF(9.5, 9, 8, 7), 20 * 16, 140 * 16);
    } else if (kind == QStringLiteral("设置")) {
        painter.drawEllipse(QRectF(6, 6, 8, 8));
        painter.drawEllipse(QRectF(8.5, 8.5, 3, 3));
        for (int angle = 0; angle < 360; angle += 45) {
            painter.save();
            painter.translate(10, 10);
            painter.rotate(angle);
            painter.drawLine(QPointF(0, -6), QPointF(0, -7.5));
            painter.restore();
        }
    } else if (kind == QStringLiteral("退出")) {
        painter.drawLine(QPointF(10, 3.5), QPointF(4, 3.5));
        painter.drawLine(QPointF(4, 3.5), QPointF(4, 16.5));
        painter.drawLine(QPointF(4, 16.5), QPointF(10, 16.5));
        painter.drawLine(QPointF(8, 10), QPointF(17, 10));
        painter.drawLine(QPointF(17, 10), QPointF(14, 7));
        painter.drawLine(QPointF(17, 10), QPointF(14, 13));
    }
    painter.end();
    return QIcon(pixmap);
}
}

MainWindow::MainWindow(ConversationModel *conversations, MessageModel *messages, QWidget *parent)
    : QMainWindow(parent)
    , m_conversations(conversations)
    , m_messages(messages)
{
    setWindowTitle(QStringLiteral("GoIM"));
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
    splitter->setSizes({280, 760});
    m_contentStack->addWidget(splitter);
    root->addWidget(m_contentStack, 1);

    setCentralWidget(central);
    connect(m_conversations, &QAbstractItemModel::modelReset, this, &MainWindow::updateEmptyState);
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
    connect(m_conversationList, &QListView::clicked, this, [this](const QModelIndex &index) {
        showConversationWorkspace();
        saveCurrentDraft();
        m_selectedConversationId = index.data(ConversationModel::ConversationIdRole).toString();
        m_selectedConversationType = index.data(ConversationModel::TypeRole).toInt();
        const QString name = index.data(ConversationModel::PeerNameRole).toString();
        m_chatTitle->setText(m_selectedConversationType == 2
                                 ? QStringLiteral("%1（群聊）").arg(name) : name);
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
    button->setAccessibleName(text);
    const QIcon icon = navigationIcon(text);
    if (!icon.isNull()) {
        button->setIcon(icon);
        button->setIconSize(QSize(20, 20));
        button->setText(QString());
        button->setFixedSize(44, 44);
    } else {
        button->setFixedSize(52, 44);
    }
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

    m_currentAvatar = new QLabel(QStringLiteral("G"), nav);
    m_currentAvatar->setObjectName(QStringLiteral("navAvatar"));
    m_currentAvatar->setAlignment(Qt::AlignCenter);
    m_currentAvatar->setFixedSize(38, 38);
    layout->addWidget(m_currentAvatar);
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
        if (id == 0)
            showConversationWorkspace();
        else if (id == 1)
            emit contactsRequested();
        else if (id == 2)
            emit groupsRequested();
    });
    layout->addStretch();

    m_userLabel = new QLabel(QStringLiteral("未登录"), nav);
    m_userLabel->setObjectName(QStringLiteral("navAccount"));
    m_userLabel->setAlignment(Qt::AlignCenter);
    m_userLabel->setWordWrap(true);
    layout->addWidget(m_userLabel);
    m_realtimeStatus = new QLabel(QStringLiteral("离线"), nav);
    m_realtimeStatus->setObjectName(QStringLiteral("connectionStatus"));
    m_realtimeStatus->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_realtimeStatus);
    layout->addSpacing(4);

    auto *settings = createNavButton(QStringLiteral("设置"), QStringLiteral("打开设置"));
    settings->setCheckable(false);
    connect(settings, &QPushButton::clicked, this, &MainWindow::settingsRequested);
    layout->addWidget(settings, 0, Qt::AlignHCenter);
    auto *logout = createNavButton(QStringLiteral("退出"), QStringLiteral("退出当前账号"));
    logout->setCheckable(false);
    connect(logout, &QPushButton::clicked, this, &MainWindow::logoutRequested);
    layout->addWidget(logout, 0, Qt::AlignHCenter);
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

    auto *search = new QLineEdit(pane);
    search->setObjectName(QStringLiteral("conversationSearch"));
    search->setPlaceholderText(QStringLiteral("搜索会话或摘要"));
    search->setClearButtonEnabled(true);
    search->setAccessibleName(QStringLiteral("搜索本地会话"));
    auto *searchWrap = new QWidget(pane);
    auto *searchLayout = new QHBoxLayout(searchWrap);
    searchLayout->setContentsMargins(12, 0, 12, 8);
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
    header->setFixedHeight(52);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(18, 0, 18, 0);
    m_chatTitle = new QLabel(QStringLiteral("GoIM"), header);
    m_chatTitle->setObjectName(QStringLiteral("chatTitle"));
    m_groupMembersButton = new QPushButton(QStringLiteral("群成员"), header);
    m_groupMembersButton->setObjectName(QStringLiteral("secondaryButton"));
    m_groupMembersButton->hide();
    m_syncStatus = new QLabel(QStringLiteral("未同步"), header);
    m_syncStatus->setObjectName(QStringLiteral("syncStatus"));
    headerLayout->addWidget(m_chatTitle);
    headerLayout->addSpacing(10);
    headerLayout->addWidget(m_groupMembersButton);
    headerLayout->addStretch();
    headerLayout->addWidget(m_syncStatus);
    layout->addWidget(header);

    m_chatStack = new QStackedWidget(pane);
    auto *empty = new QWidget(m_chatStack);
    auto *emptyLayout = new QVBoxLayout(empty);
    auto *emptyTitle = new QLabel(QStringLiteral("选择一个会话开始聊天"), empty);
    emptyTitle->setObjectName(QStringLiteral("emptyState"));
    emptyTitle->setAlignment(Qt::AlignCenter);
    auto *emptyText = new QLabel(QStringLiteral("从左侧选择一个会话开始聊天"), empty);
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
    composer->setMinimumHeight(132);
    composer->setMaximumHeight(156);
    auto *composerLayout = new QVBoxLayout(composer);
    composerLayout->setContentsMargins(14, 10, 14, 10);
    composerLayout->setSpacing(8);
    m_composer = new QTextEdit(composer);
    m_composer->setAcceptRichText(false);
    m_composer->setMinimumHeight(54);
    m_composer->setMaximumHeight(96);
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
    m_actionStatus = new QLabel(QStringLiteral("Enter 发送 · Shift+Enter 换行"), composer);
    m_actionStatus->setObjectName(QStringLiteral("actionStatus"));
    m_sendButton = new QPushButton(QStringLiteral("发送"), composer);
    m_sendButton->setObjectName(QStringLiteral("primaryButton"));
    m_sendButton->setEnabled(false);
    actions->addWidget(m_attachButton);
    actions->addWidget(m_actionStatus);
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

void MainWindow::setCurrentUser(const UserProfile &user)
{
    const QString displayName = user.nickname.isEmpty() ? user.username : user.nickname;
    m_userLabel->setText(displayName);
    if (m_currentAvatar && m_currentAvatar->pixmap(Qt::ReturnByValue).isNull()) {
        m_currentAvatar->setText(displayName.left(1).toUpper());
    }
    if (m_messageDelegate)
        m_messageDelegate->setCurrentUserId(user.id);
    setWindowTitle(QStringLiteral("GoIM — %1").arg(displayName));
}

void MainWindow::setCurrentUserAvatar(const QString &localPath)
{
    if (!m_currentAvatar || localPath.isEmpty())
        return;
    const QPixmap avatar(localPath);
    if (avatar.isNull())
        return;
    m_currentAvatar->setPixmap(avatar.scaled(m_currentAvatar->size(),
                                             Qt::KeepAspectRatioByExpanding,
                                             Qt::SmoothTransformation));
    m_currentAvatar->setScaledContents(true);
}

void MainWindow::setRealtimeStatus(const QString &status)
{
    setConnectionStatus(status);
}

void MainWindow::setConnectionStatus(const QString &status)
{
    if (!m_realtimeStatus)
        return;
    m_realtimeStatus->setText(status);
    m_realtimeStatus->setProperty("online", status == QStringLiteral("在线"));
    m_realtimeStatus->style()->unpolish(m_realtimeStatus);
    m_realtimeStatus->style()->polish(m_realtimeStatus);
}

void MainWindow::setSyncStatus(const QString &status)
{
    if (m_syncStatus)
        m_syncStatus->setText(status);
}

void MainWindow::setActionStatus(const QString &status)
{
    if (m_actionStatus)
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
    return isVisible() && isActiveWindow() && !isMinimized()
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
    m_selectedConversationId.clear();
    m_selectedConversationType = 1;
    m_drafts.clear();
    m_scrollAnchorSeq.clear();
    m_forceScrollOnNextReset = false;
    m_conversations->clear();
    m_messages->clear();
    m_composer->clear();
    m_composer->setEnabled(false);
    m_attachButton->setEnabled(false);
    m_groupMembersButton->hide();
    m_chatTitle->setText(QStringLiteral("GoIM"));
    m_syncStatus->setText(QStringLiteral("未同步"));
    m_chatStack->setCurrentIndex(0);
    m_conversationList->clearSelection();
    m_uploadProgress->hide();
    updateComposerState();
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
    if (m_contactsWorkspace)
        m_contentStack->setCurrentWidget(m_contactsWorkspace);
}

void MainWindow::showConversationWorkspace()
{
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
    if (watched == m_composer && event->type() == QEvent::KeyPress) {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        const bool isReturn = keyEvent->key() == Qt::Key_Return || keyEvent->key() == Qt::Key_Enter;
        const bool composing = QGuiApplication::inputMethod()
            && QGuiApplication::inputMethod()->isVisible();
        const bool ctrlEnterMode = SettingsDialog::sendWithCtrlEnter();
        const bool shouldSend = ctrlEnterMode
            ? isReturn && (keyEvent->modifiers() & Qt::ControlModifier)
            : isReturn && !(keyEvent->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier));
        if (shouldSend && !composing) {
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
