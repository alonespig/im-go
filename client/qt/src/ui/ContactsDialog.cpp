#include "ui/ContactsDialog.h"
#include "ui/RequestBadge.h"

#include "controllers/SocialController.h"
#include "ui/Avatar.h"
#include "ui/Theme.h"

#include <QButtonGroup>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>

namespace {
QString displayName(const UserProfile &user)
{
    if (!user.nickname.isEmpty())
        return user.nickname;
    return user.username.isEmpty() ? user.id : user.username;
}

QLabel *label(const QString &text, const QString &style)
{
    auto *view = new QLabel;
    view->setObjectName(style);
    view->setTextFormat(Qt::PlainText);
    view->setText(text);
    return view;
}

QLabel *hint(const QString &text)
{
    auto *view = label(text, "mutedText");
    view->setAlignment(Qt::AlignCenter);
    view->setWordWrap(true);
    return view;
}

QLineEdit *searchBox(const QString &placeholder)
{
    auto *edit = new QLineEdit;
    edit->setObjectName("conversationSearch");
    edit->setPlaceholderText(placeholder);
    edit->setClearButtonEnabled(true);
    edit->addAction(Theme::icon("search_20_regular", 18, Theme::secondary), QLineEdit::LeadingPosition);
    return edit;
}

QListWidget *personList(const QString &name)
{
    auto *list = new QListWidget;
    list->setObjectName(name);
    list->setIconSize(QSize(36, 36));
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setTextElideMode(Qt::ElideRight);
    list->setUniformItemSizes(true);
    return list;
}

QListWidgetItem *addPerson(QListWidget *list, const UserProfile &user, bool includeUsername)
{
    const QString name = displayName(user);
    const QString detail = name == user.username ? name : name + QStringLiteral("   @") + user.username;
    auto *item = new QListWidgetItem(includeUsername ? detail : name, list);
    item->setSizeHint(QSize(100, 54));
    item->setData(Qt::UserRole, user.id);
    item->setToolTip(detail.toHtmlEscaped());
    if (!user.avatarPath.isEmpty())
        item->setIcon(Avatar::listIcon(36, user.avatarPath));
    return item;
}

void setPhoto(QLabel *view, const QString &path)
{
    const auto image = Avatar::pixmap(view->width(), path);
    view->setPixmap(image);
    view->setVisible(!image.isNull());
}

QHBoxLayout *pageHeader(QVBoxLayout *layout, const QString &title)
{
    auto *header = new QFrame;
    header->setObjectName("contactsHeader");
    auto *row = new QHBoxLayout(header);
    row->setContentsMargins(26, 14, 24, 14);
    row->addWidget(label(title, "chatTitle"));
    row->addStretch();
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(header);
    return row;
}
}

ContactsDialog::ContactsDialog(SocialController *social, QWidget *parent)
    : QWidget(parent), m_social(social)
{
    setObjectName("contactsWorkspace");
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *split = new QSplitter(Qt::Horizontal);
    split->setChildrenCollapsible(false);
    split->addWidget(createDirectory());
    auto *right = new QFrame;
    right->setObjectName("contactsDetail");
    auto *detail = new QVBoxLayout(right);
    detail->setContentsMargins(0, 0, 0, 0);
    detail->setSpacing(0);
    m_pages = new QStackedWidget;
    m_pages->addWidget(m_inbox = createRequestsPage());
    m_pages->addWidget(m_profile = createProfilePage());
    m_pages->addWidget(m_add = createSearchPage());
    detail->addWidget(m_pages, 1);
    m_error = label({}, "formMessage");
    m_error->setWordWrap(true);
    m_error->setMargin(12);
    m_error->setProperty("error", true);
    m_error->hide();
    detail->addWidget(m_error);
    split->addWidget(right);
    split->setStretchFactor(1, 1);
    split->setSizes({294, 760});
    layout->addWidget(split);

    connect(social, &SocialController::contactsReset, this, &ContactsDialog::reset);
    connect(social, &SocialController::friendsLoaded, this, &ContactsDialog::updateFriends);
    connect(social, &SocialController::requestsLoaded, this, &ContactsDialog::updateRequests);
    connect(social, &SocialController::usersFound, this, &ContactsDialog::updateSearchResults);
    connect(social, &SocialController::friendsFailed, this, [this](const QString &error) {
        if (m_users.isEmpty())
            m_directoryHint->setText(QStringLiteral("联系人加载失败"));
        setError(error);
    });
    connect(social, &SocialController::requestsFailed, this, [this](const QString &error) {
        m_requestsHint->setText(QStringLiteral("申请加载失败，请刷新重试"));
        if (m_pages->currentWidget() == m_inbox)
            setError(error);
    });
    connect(social, &SocialController::searchFailed, this, [this](const QString &error) {
        if (m_pages->currentWidget() == m_add)
            m_searchHint->setText(error);
    });
    connect(social, &SocialController::contactActionFailed, this, [this](const QString &error) {
        setBusy(false);
        setError(error);
    });
    connect(social, &SocialController::friendRequestSent, this, [this]() {
        setBusy(false);
        m_remark->clear();
        showRequests(true);
    });
    connect(social, &SocialController::friendRequestChanged, this, [this]() {
        setBusy(false);
        showRequests(m_sent->isChecked(), m_page);
    });
    connect(social, &SocialController::friendRemoved, this, [this](const QString &id) {
        setBusy(false);
        m_users.remove(id);
        const QSignalBlocker blocker(m_friends);
        for (int i = 0; i < m_friends->count(); ++i) {
            if (m_friends->item(i)->data(Qt::UserRole).toString() == id) {
                delete m_friends->takeItem(i);
                break;
            }
        }
        filterFriends();
        showRequests(false);
    });
    connect(social, &SocialController::directConversationReady, this, [this]() { setBusy(false); });
    reset();
}

QWidget *ContactsDialog::createDirectory()
{
    auto *pane = new QFrame;
    pane->setObjectName("contactsDirectory");
    pane->setMinimumWidth(250);
    pane->setMaximumWidth(390);
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(12, 16, 12, 8);
    layout->setSpacing(10);
    m_filter = searchBox(QStringLiteral("搜索联系人"));
    setFocusProxy(m_filter);
    layout->addWidget(m_filter);
    m_newFriends = new QPushButton(Theme::icon("people_24_regular", 22, Theme::accent),
                                   QStringLiteral("  新的朋友"));
    m_newFriends->setObjectName("newFriends");
    m_newFriends->setIconSize(QSize(22, 22));
    m_newFriends->setCheckable(true);
    auto *badge = new RequestBadge(m_newFriends, Qt::AlignVCenter);
    connect(m_social, &SocialController::pendingCountChanged, badge, &RequestBadge::setCount);
    connect(m_social, &SocialController::pendingCountChanged, this, [this]() {
        if (isVisible() && isEnabled() && m_pages->currentWidget() == m_inbox && m_received->isChecked())
            m_social->loadRequests(false, m_page);
    });
    layout->addWidget(m_newFriends);
    m_directoryTitle = new QToolButton;
    m_directoryTitle->setObjectName("directoryTitle");
    m_directoryTitle->setIconSize(QSize(12, 12));
    m_directoryTitle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_directoryTitle->setCheckable(true);
    m_directoryTitle->setChecked(true);
    m_directoryTitle->setArrowType(Qt::DownArrow);
    layout->addWidget(m_directoryTitle);
    m_friends = personList("contactList");
    m_friends->setAccessibleName(QStringLiteral("联系人"));
    m_directoryHint = hint({});
    layout->addWidget(m_directoryHint);
    layout->addWidget(m_friends);
    layout->setStretchFactor(m_friends, 1);
    layout->setAlignment(Qt::AlignTop);
    connect(m_newFriends, &QPushButton::clicked, this, [this]() { showRequests(false); });
    connect(m_directoryTitle, &QToolButton::toggled, this, [this](bool open) {
        m_directoryTitle->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        m_friends->setVisible(open);
        filterFriends();
    });
    connect(m_filter, &QLineEdit::textChanged, this, [this]() {
        m_directoryTitle->setChecked(true);
        filterFriends();
    });
    connect(m_filter, &QLineEdit::returnPressed, this, [this]() {
        for (int i = 0; i < m_friends->count(); ++i) {
            if (!m_friends->item(i)->isHidden()) {
                m_friends->setCurrentRow(i);
                m_friends->setFocus();
                break;
            }
        }
    });
    connect(m_friends, &QListWidget::currentItemChanged, this, &ContactsDialog::showProfile);
    return pane;
}

QWidget *ContactsDialog::createRequestsPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *header = pageHeader(layout, QStringLiteral("新的朋友"));
    auto *reload = new QPushButton(QStringLiteral("刷新"));
    reload->setObjectName("linkButton");
    auto *add = new QPushButton(Theme::icon("add_20_regular", 18, Theme::surface), QStringLiteral("添加好友"));
    add->setObjectName("primaryButton");
    header->addWidget(reload);
    header->addWidget(add);
    auto *switcher = new QHBoxLayout;
    switcher->setContentsMargins(24, 6, 24, 0);
    switcher->setSpacing(22);
    auto *group = new QButtonGroup(page);
    m_received = new QPushButton(QStringLiteral("收到的申请"));
    m_sent = new QPushButton(QStringLiteral("我发出的"));
    for (auto *button : {m_received, m_sent}) {
        button->setObjectName("requestTab");
        button->setCheckable(true);
        group->addButton(button);
        switcher->addWidget(button);
    }
    switcher->addStretch();
    layout->addLayout(switcher);
    m_requestsHint = hint({});
    layout->addWidget(m_requestsHint, 1);
    m_requests = new QScrollArea;
    m_requests->setObjectName("requestList");
    m_requests->setWidgetResizable(true);
    m_requests->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(m_requests, 1);
    auto *pager = new QHBoxLayout;
    pager->setContentsMargins(0, 0, 0, 12);
    m_previous = new QPushButton(QStringLiteral("上一页"));
    m_next = new QPushButton(QStringLiteral("下一页"));
    m_pageLabel = label({}, "mutedText");
    pager->addStretch();
    pager->addWidget(m_previous);
    pager->addWidget(m_pageLabel);
    pager->addWidget(m_next);
    pager->addStretch();
    layout->addLayout(pager);
    connect(reload, &QPushButton::clicked, this, [this]() {
        refresh();
    });
    connect(add, &QPushButton::clicked, this, &ContactsDialog::showSearch);
    connect(m_received, &QPushButton::clicked, this, [this]() { showRequests(false); });
    connect(m_sent, &QPushButton::clicked, this, [this]() { showRequests(true); });
    connect(m_previous, &QPushButton::clicked, this, [this]() { showRequests(m_sent->isChecked(), m_page - 1); });
    connect(m_next, &QPushButton::clicked, this, [this]() { showRequests(m_sent->isChecked(), m_page + 1); });
    return page;
}

QWidget *ContactsDialog::createProfilePage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    pageHeader(layout, QStringLiteral("详细资料"));
    layout->addStretch(2);
    auto *content = new QWidget;
    content->setMaximumWidth(460);
    auto *body = new QVBoxLayout(content);
    body->setContentsMargins(28, 20, 28, 24);
    body->setSpacing(22);
    auto *identity = new QHBoxLayout;
    identity->setSpacing(20);
    m_photo = new QLabel;
    m_photo->setObjectName("contactPhoto");
    m_photo->setFixedSize(80, 80);
    identity->addWidget(m_photo);
    auto *names = new QVBoxLayout;
    names->setSpacing(6);
    m_name = label({}, "profileName");
    m_name->setWordWrap(true);
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_username = label({}, "profileUsername");
    m_username->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_username->setWordWrap(true);
    names->addStretch();
    names->addWidget(m_name);
    names->addWidget(m_username);
    names->addStretch();
    identity->addLayout(names, 1);
    body->addLayout(identity);
    auto *line = new QFrame;
    line->setObjectName("profileLine");
    line->setFixedHeight(1);
    body->addWidget(line);
    auto *fields = new QGridLayout;
    fields->setHorizontalSpacing(32);
    fields->setVerticalSpacing(16);
    fields->setColumnStretch(1, 1);
    m_userId = label({}, "profileId");
    m_created = label({}, "profileDate");
    m_createdLabel = label(QStringLiteral("注册时间"), "profileField");
    fields->addWidget(label(QStringLiteral("用户 ID"), "profileField"), 0, 0);
    fields->addWidget(m_userId, 0, 1);
    fields->addWidget(m_createdLabel, 1, 0);
    fields->addWidget(m_created, 1, 1);
    for (auto *value : {m_name, m_username, m_userId, m_created})
        value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    body->addLayout(fields);
    body->addSpacing(6);
    auto *actions = new QHBoxLayout;
    actions->setSpacing(12);
    auto *chat = new QPushButton(Theme::icon("chat_24_regular", 18, Theme::surface), QStringLiteral("发消息"));
    chat->setObjectName("primaryButton");
    auto *remove = new QPushButton(QStringLiteral("删除好友"));
    remove->setObjectName("deleteFriend");
    actions->addWidget(chat, 1);
    actions->addWidget(remove);
    body->addLayout(actions);
    auto *center = new QHBoxLayout;
    center->addStretch();
    center->addWidget(content, 20);
    center->addStretch();
    layout->addLayout(center);
    layout->addStretch(3);

    connect(chat, &QPushButton::clicked, this, [this]() {
        if (!m_users.contains(m_selectedId))
            return;
        setBusy(true);
        m_social->startDirectConversation(m_selectedId);
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        const QString id = m_selectedId;
        if (!m_users.contains(id))
            return;
        QMessageBox confirm(QMessageBox::Question, QStringLiteral("删除好友"),
                            QStringLiteral("确定删除好友“%1”吗？").arg(displayName(m_users.value(id))),
                            QMessageBox::Yes | QMessageBox::No, this);
        confirm.setTextFormat(Qt::PlainText);
        confirm.setInformativeText(QStringLiteral("会保留历史会话，重新添加好友前双方无法发送新消息。"));
        confirm.setDefaultButton(QMessageBox::No);
        if (confirm.exec() == QMessageBox::Yes && m_selectedId == id && m_users.contains(id)) {
            setBusy(true);
            m_social->removeFriend(id);
        }
    });
    return page;
}

QWidget *ContactsDialog::createSearchPage()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    auto *header = pageHeader(layout, QStringLiteral("添加好友"));
    auto *back = new QPushButton(QStringLiteral("返回新的朋友"));
    back->setObjectName("linkButton");
    header->addWidget(back);
    auto *form = new QVBoxLayout;
    form->setContentsMargins(26, 20, 26, 24);
    form->setSpacing(14);
    auto *searchRow = new QHBoxLayout;
    m_search = searchBox(QStringLiteral("输入用户名或昵称"));
    auto *search = new QPushButton(QStringLiteral("搜索"));
    searchRow->addWidget(m_search, 1);
    searchRow->addWidget(search);
    form->addLayout(searchRow);
    m_results = personList("userResults");
    m_results->setAccessibleName(QStringLiteral("搜索结果"));
    m_searchHint = hint({});
    m_matches = new QStackedWidget;
    m_matches->addWidget(m_searchHint);
    m_matches->addWidget(m_results);
    form->addWidget(m_matches, 1);
    auto *sendRow = new QHBoxLayout;
    m_remark = new QLineEdit;
    m_remark->setMaxLength(255);
    m_remark->setPlaceholderText(QStringLiteral("填写验证信息（选填）"));
    m_send = new QPushButton(QStringLiteral("发送申请"));
    m_send->setObjectName("primaryButton");
    sendRow->addWidget(m_remark, 1);
    sendRow->addWidget(m_send);
    form->addLayout(sendRow);
    layout->addLayout(form, 1);
    connect(back, &QPushButton::clicked, this, [this]() { showRequests(m_sent->isChecked()); });
    connect(m_search, &QLineEdit::returnPressed, search, &QPushButton::click);
    connect(m_search, &QLineEdit::textChanged, this, [this]() {
        // 清空结果并使上一次异步查询失效。
        m_social->searchUsers({});
        m_searchHint->setText(QStringLiteral("按用户名或昵称查找新朋友"));
        m_remark->clear();
        setError({});
    });
    connect(search, &QPushButton::clicked, this, [this]() {
        if (m_search->text().trimmed().isEmpty()) {
            m_search->setFocus();
            return;
        }
        setError({});
        m_results->clear();
        m_matches->setCurrentWidget(m_searchHint);
        m_searchHint->setText(QStringLiteral("正在查找…"));
        m_social->searchUsers(m_search->text());
    });
    connect(m_results, &QListWidget::currentItemChanged, this, &ContactsDialog::updateSendButton);
    connect(m_remark, &QLineEdit::returnPressed, m_send, &QPushButton::click);
    connect(m_send, &QPushButton::clicked, this, [this]() {
        auto *item = m_results->currentItem();
        if (!item || m_users.contains(item->data(Qt::UserRole).toString()))
            return;
        setBusy(true);
        m_social->sendFriendRequest(item->data(Qt::UserRole).toString(), m_remark->text().trimmed());
    });
    return page;
}

void ContactsDialog::reset()
{
    setBusy(false);
    m_selectedId.clear();
    m_users.clear();
    m_friends->clear();
    m_filter->clear();
    m_directoryTitle->setChecked(true);
    filterFriends();
    m_search->clear();
    m_results->clear();
    m_remark->clear();
    m_photo->clear();
    m_name->clear();
    m_username->clear();
    m_userId->clear();
    m_created->clear();
    m_pages->setCurrentWidget(m_inbox);
    m_newFriends->setChecked(true);
    m_received->setChecked(true);
    updateRequests({}, 1, 1);
}

void ContactsDialog::refresh()
{
    setError({});
    if (m_users.isEmpty())
        m_directoryHint->setText(QStringLiteral("正在加载联系人…"));
    m_social->refreshPendingCount();
    m_social->loadFriends();
    if (m_pages->currentWidget() == m_inbox)
        showRequests(m_sent->isChecked());
}

void ContactsDialog::setError(const QString &message)
{
    m_error->setText(message);
    m_error->setVisible(!message.isEmpty());
}

void ContactsDialog::setBusy(bool busy)
{
    setEnabled(!busy);
    setError({});
}

void ContactsDialog::showRequests(bool sent, int page)
{
    setError({});
    m_selectedId.clear();
    m_friends->setCurrentRow(-1);
    m_pages->setCurrentWidget(m_inbox);
    m_newFriends->setChecked(true);
    (sent ? m_sent : m_received)->setChecked(true);
    updateRequests({}, page, 1);
    m_requestsHint->setText(QStringLiteral("正在加载申请…"));
    m_social->loadRequests(sent, page);
}

void ContactsDialog::showSearch()
{
    setError({});
    m_pages->setCurrentWidget(m_add);
    m_search->clear();
    m_remark->clear();
    updateSearchResults({});
    m_searchHint->setText(QStringLiteral("按用户名或昵称查找新朋友"));
    m_search->setFocus();
}

void ContactsDialog::showProfile(QListWidgetItem *item)
{
    if (!item)
        return;
    m_selectedId = item->data(Qt::UserRole).toString();
    const auto user = m_users.value(m_selectedId);
    setError({});
    m_newFriends->setChecked(false);
    m_pages->setCurrentWidget(m_profile);
    setPhoto(m_photo, user.avatarPath);
    m_name->setText(displayName(user));
    m_username->setText("@" + user.username);
    m_userId->setText(user.id);
    m_createdLabel->setVisible(user.createdAt.isValid());
    m_created->setVisible(user.createdAt.isValid());
    m_created->setText(user.createdAt.toLocalTime().toString(QStringLiteral("yyyy 年 M 月 d 日")));
}

void ContactsDialog::filterFriends()
{
    const auto query = m_filter->text().trimmed();
    int matches = 0;
    for (int row = 0; row < m_friends->count(); ++row) {
        auto *item = m_friends->item(row);
        const auto user = m_users.value(item->data(Qt::UserRole).toString());
        item->setHidden(!item->text().contains(query, Qt::CaseInsensitive)
                        && !("@" + user.username).contains(query, Qt::CaseInsensitive));
        if (!item->isHidden())
            ++matches;
    }
    m_directoryTitle->setText(QStringLiteral("联系人  %1").arg(m_friends->count()));
    m_directoryHint->setText(m_users.isEmpty() ? QStringLiteral("暂无联系人") : QStringLiteral("没有匹配的联系人"));
    m_directoryHint->setVisible(!matches && m_directoryTitle->isChecked());
}

void ContactsDialog::updateFriends(const QVector<UserProfile> &friends)
{
    const QSignalBlocker blocker(m_friends);
    const int position = m_friends->verticalScrollBar()->value();
    m_friends->clear();
    auto previous = std::move(m_users);
    m_users.clear();
    QListWidgetItem *selected = nullptr;
    for (auto user : friends) {
        if (user.id.isEmpty() || m_users.contains(user.id))
            continue;
        const auto old = previous.value(user.id);
        if (user.avatarPath.isEmpty() && old.avatarKey == user.avatarKey)
            user.avatarPath = old.avatarPath;
        m_users.insert(user.id, user);
        auto *item = addPerson(m_friends, user, false);
        if (user.id == m_selectedId)
            selected = item;
    }
    filterFriends();
    if (selected) {
        m_friends->setCurrentItem(selected);
        showProfile(selected);
    } else if (!m_selectedId.isEmpty()) {
        showRequests(false);
    }
    m_friends->verticalScrollBar()->setValue(position);
    updateSendButton();
}

void ContactsDialog::updateSearchResults(const QVector<UserProfile> &users)
{
    if (m_pages->currentWidget() != m_add)
        return;
    m_results->clear();
    for (const auto &user : users)
        addPerson(m_results, user, true);
    m_matches->setCurrentIndex(users.isEmpty() ? 0 : 1);
    m_searchHint->setText(QStringLiteral("没有找到匹配的用户"));
    updateSendButton();
}

void ContactsDialog::updateSendButton()
{
    const auto *item = m_results->currentItem();
    const bool existing = item && m_users.contains(item->data(Qt::UserRole).toString());
    m_send->setEnabled(item && !existing);
    m_send->setText(existing ? QStringLiteral("已是好友") : QStringLiteral("发送申请"));
    m_remark->setEnabled(item && !existing);
}

QWidget *ContactsDialog::requestRow(const FriendRequestItem &request)
{
    auto *row = new QFrame;
    row->setObjectName("friendRequest");
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(2, 16, 2, 16);
    layout->setSpacing(12);
    auto *photo = new QLabel;
    photo->setFixedSize(46, 46);
    setPhoto(photo, request.peer.avatarPath);
    m_requestPhotos.insert(request.peer.id, photo);
    layout->addWidget(photo);

    auto *info = new QVBoxLayout;
    info->setSpacing(5);
    auto *identity = new QHBoxLayout;
    identity->setSpacing(12);
    auto *name = label(displayName(request.peer), "requestName");
    name->setWordWrap(true);
    name->setMinimumWidth(0);
    name->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    identity->addWidget(name);
    if (request.createdAt.isValid()) {
        const auto date = request.createdAt.toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
        identity->addWidget(label(date, "mutedText"));
    }
    identity->addStretch();
    info->addLayout(identity);
    auto *remark = label(request.remark.isEmpty() ? QStringLiteral("未填写验证信息") : request.remark,
                         "requestRemark");
    remark->setMinimumWidth(0);
    remark->setWordWrap(true);
    remark->setTextInteractionFlags(Qt::TextSelectableByMouse);
    info->addWidget(remark);
    row->setToolTip(("@" + request.peer.username).toHtmlEscaped());
    layout->addLayout(info, 1);

    auto addAction = [this, layout, id = request.id](const QString &title, const QString &action) {
        auto *button = new QPushButton(title);
        button->setObjectName(action == "accept" ? "acceptFriend" : "requestAction");
        button->setProperty("action", action);
        layout->addWidget(button);
        connect(button, &QPushButton::clicked, this, [this, id, action]() {
            setBusy(true);
            m_social->respondFriendRequest(id, action);
        });
    };
    if (request.status == 0) {
        if (m_sent->isChecked()) {
            layout->addWidget(label(QStringLiteral("等待验证"), "mutedText"));
            addAction(QStringLiteral("撤回"), "cancel");
        } else {
            addAction(QStringLiteral("拒绝"), "reject");
            addAction(QStringLiteral("接受"), "accept");
        }
    } else {
        const QString status = request.status == 1 ? QStringLiteral("已通过")
                             : request.status == 2 ? QStringLiteral("已拒绝") : QStringLiteral("已撤回");
        layout->addWidget(label(status, "mutedText"));
    }
    return row;
}

void ContactsDialog::updateRequests(const QVector<FriendRequestItem> &requests, int page, int pages)
{
    m_page = page;
    m_requestPhotos.clear();
    auto *body = new QWidget;
    body->setObjectName("requestBody");
    auto *rows = new QVBoxLayout(body);
    rows->setContentsMargins(24, 6, 24, 0);
    rows->setSpacing(0);
    for (const auto &request : requests)
        rows->addWidget(requestRow(request));
    rows->addStretch();
    m_requests->setWidget(body);
    m_requests->setVisible(!requests.isEmpty());
    m_requestsHint->setVisible(requests.isEmpty());
    m_requestsHint->setText(m_sent->isChecked() ? QStringLiteral("还没有发出的好友申请")
                                                : QStringLiteral("暂无收到的好友申请"));
    m_pageLabel->setText(QStringLiteral("%1 / %2").arg(page).arg(pages));
    m_pageLabel->setVisible(pages > 1);
    m_previous->setVisible(pages > 1);
    m_next->setVisible(pages > 1);
    m_previous->setEnabled(page > 1);
    m_next->setEnabled(page < pages);
}

void ContactsDialog::setUserAvatar(const QString &userId, const QString &path)
{
    if (m_users.contains(userId)) {
        m_users[userId].avatarPath = path;
        Avatar::updateList(m_friends, userId, path);
    }
    if (userId == m_selectedId)
        setPhoto(m_photo, path);
    for (auto *photo : m_requestPhotos.values(userId))
        setPhoto(photo, path);
    Avatar::updateList(m_results, userId, path);
}
