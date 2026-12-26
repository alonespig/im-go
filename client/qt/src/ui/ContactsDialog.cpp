#include "ui/ContactsDialog.h"

#include "controllers/SocialController.h"
#include "ui/Avatar.h"

#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>

namespace {
QString displayName(const UserProfile &user)
{
    return user.nickname.isEmpty() ? user.username : QStringLiteral("%1 (@%2)").arg(user.nickname, user.username);
}
}

ContactsDialog::ContactsDialog(SocialController *social, QWidget *parent)
    : QWidget(parent)
    , m_social(social)
{
    setMinimumSize(620, 480);
    resize(720, 560);
    setObjectName(QStringLiteral("contactsWorkspace"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    layout->setSpacing(10);
    auto *title = new QLabel(QStringLiteral("联系人"), this);
    title->setObjectName(QStringLiteral("paneTitle"));
    layout->addWidget(title);
    auto *tabs = new QTabWidget(this);
    tabs->addTab(createSearchPage(), QStringLiteral("查找与添加"));
    tabs->addTab(createRequestsPage(), QStringLiteral("好友申请"));
    tabs->addTab(createFriendsPage(), QStringLiteral("我的好友"));
    layout->addWidget(tabs, 1);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("formMessage"));
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    connect(m_social, &SocialController::usersFound, this, &ContactsDialog::updateSearchResults);
    connect(m_social, &SocialController::requestsLoaded, this, &ContactsDialog::updateRequests);
    connect(m_social, &SocialController::friendsLoaded, this, &ContactsDialog::updateFriends);
    connect(m_social, &SocialController::operationSucceeded, this, [this](const QString &message) {
        setStatus(message);
    });
    connect(m_social, &SocialController::operationFailed, this, [this](const QString &message) {
        setStatus(message, true);
    });
}

QWidget *ContactsDialog::createSearchPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *searchRow = new QHBoxLayout();
    m_search = new QLineEdit(page);
    m_search->setPlaceholderText(QStringLiteral("输入用户名或昵称搜索"));
    auto *searchButton = new QPushButton(QStringLiteral("搜索"), page);
    searchButton->setObjectName(QStringLiteral("secondaryButton"));
    searchRow->addWidget(m_search, 1);
    searchRow->addWidget(searchButton);
    layout->addLayout(searchRow);
    m_searchResults = new QListWidget(page);
    m_searchResults->setMinimumHeight(160);
    m_searchResults->setIconSize(QSize(32, 32));
    layout->addWidget(m_searchResults, 1);
    auto *form = new QFormLayout();
    m_selectedUser = new QLineEdit(page);
    m_selectedUser->setReadOnly(true);
    m_selectedUser->setPlaceholderText(QStringLiteral("从搜索结果中选择用户"));
    m_remark = new QLineEdit(page);
    m_remark->setMaxLength(255);
    m_remark->setPlaceholderText(QStringLiteral("验证信息（可省略）"));
    form->addRow(QStringLiteral("目标用户"), m_selectedUser);
    form->addRow(QStringLiteral("备注"), m_remark);
    layout->addLayout(form);
    auto *send = new QPushButton(QStringLiteral("发送好友申请"), page);
    send->setObjectName(QStringLiteral("primaryButton"));
    layout->addWidget(send, 0, Qt::AlignRight);
    connect(searchButton, &QPushButton::clicked, this, [this]() { m_social->searchUsers(m_search->text()); });
    connect(m_search, &QLineEdit::returnPressed, searchButton, &QPushButton::click);
    connect(m_searchResults, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *current) {
        if (!current)
            return;
        m_selectedUserId = current->data(Qt::UserRole).toString();
        m_selectedUser->setText(current->text());
    });
    connect(send, &QPushButton::clicked, this, [this]() {
        if (m_selectedUserId.isEmpty()) {
            setStatus(QStringLiteral("请先选择目标用户"), true);
            return;
        }
        m_social->sendFriendRequest(m_selectedUserId, m_remark->text());
    });
    return page;
}

QWidget *ContactsDialog::createRequestsPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    m_requests = new QListWidget(page);
    m_requests->setIconSize(QSize(32, 32));
    layout->addWidget(m_requests, 1);
    auto *buttons = new QHBoxLayout();
    auto *accept = new QPushButton(QStringLiteral("接受"), page);
    accept->setObjectName(QStringLiteral("primaryButton"));
    auto *reject = new QPushButton(QStringLiteral("拒绝"), page);
    reject->setObjectName(QStringLiteral("secondaryButton"));
    auto *refresh = new QPushButton(QStringLiteral("刷新"), page);
    refresh->setObjectName(QStringLiteral("secondaryButton"));
    buttons->addWidget(accept);
    buttons->addWidget(reject);
    buttons->addStretch();
    buttons->addWidget(refresh);
    layout->addLayout(buttons);
    auto respond = [this](const QString &action) {
        QListWidgetItem *item = m_requests->currentItem();
        if (!item) {
            setStatus(QStringLiteral("请选择一条好友申请"), true);
            return;
        }
        m_social->respondFriendRequest(item->data(Qt::UserRole).toString(), action);
    };
    connect(accept, &QPushButton::clicked, this, [respond]() { respond(QStringLiteral("accept")); });
    connect(reject, &QPushButton::clicked, this, [respond]() { respond(QStringLiteral("reject")); });
    connect(refresh, &QPushButton::clicked, m_social, &SocialController::loadIncomingRequests);
    return page;
}

QWidget *ContactsDialog::createFriendsPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    m_friends = new QListWidget(page);
    m_friends->setIconSize(QSize(32, 32));
    layout->addWidget(m_friends, 1);
    auto *buttons = new QHBoxLayout();
    auto *chat = new QPushButton(QStringLiteral("发起单聊"), page);
    chat->setObjectName(QStringLiteral("primaryButton"));
    auto *remove = new QPushButton(QStringLiteral("删除好友"), page);
    remove->setObjectName(QStringLiteral("secondaryButton"));
    auto *refresh = new QPushButton(QStringLiteral("刷新"), page);
    refresh->setObjectName(QStringLiteral("secondaryButton"));
    buttons->addWidget(chat);
    buttons->addWidget(remove);
    buttons->addStretch();
    buttons->addWidget(refresh);
    layout->addLayout(buttons);
    connect(chat, &QPushButton::clicked, this, [this]() {
        QListWidgetItem *item = m_friends->currentItem();
        if (!item) {
            setStatus(QStringLiteral("请选择一个好友"), true);
            return;
        }
        m_social->startDirectConversation(item->data(Qt::UserRole).toString());
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        QListWidgetItem *item = m_friends->currentItem();
        if (!item)
            return;
        if (QMessageBox::question(this, QStringLiteral("删除好友"),
                                  QStringLiteral("确定删除 %1？历史会话会保留，但双方不能再发送新消息。").arg(item->text()))
            == QMessageBox::Yes)
            m_social->removeFriend(item->data(Qt::UserRole).toString());
    });
    connect(refresh, &QPushButton::clicked, m_social, &SocialController::loadFriends);
    return page;
}

void ContactsDialog::refresh()
{
    m_social->loadIncomingRequests();
    m_social->loadFriends();
}

void ContactsDialog::setStatus(const QString &message, bool error)
{
    m_status->setProperty("error", error);
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    m_status->setText(message);
}

void ContactsDialog::setUserAvatar(const QString &userId, const QString &path)
{
    Avatar::updateList(m_searchResults, userId, path);
    Avatar::updateList(m_requests, userId, path, Qt::UserRole + 1);
    Avatar::updateList(m_friends, userId, path);
}

void ContactsDialog::updateSearchResults(const QVector<UserProfile> &users)
{
    if (!isVisible())
        return;
    m_searchResults->clear();
    m_selectedUserId.clear();
    m_selectedUser->clear();
    for (const UserProfile &user : users) {
        auto *item = new QListWidgetItem(QIcon(Avatar::pixmap(32, user.avatarPath)), displayName(user), m_searchResults);
        item->setData(Qt::UserRole, user.id);
    }
    setStatus(users.isEmpty() ? QStringLiteral("未找到匹配用户") : QStringLiteral("找到 %1 位用户").arg(users.size()));
}

void ContactsDialog::updateRequests(const QVector<FriendRequestItem> &requests)
{
    m_requests->clear();
    for (const FriendRequestItem &request : requests) {
        auto *item = new QListWidgetItem(
            QStringLiteral("%1  ·  %2").arg(request.requesterName.isEmpty() ? request.requesterId : request.requesterName,
                                              request.remark.isEmpty() ? QStringLiteral("无备注") : request.remark),
            m_requests);
        item->setData(Qt::UserRole, request.id);
        item->setData(Qt::UserRole + 1, request.requesterId);
    }
    setStatus(requests.isEmpty() ? QStringLiteral("暂无待处理好友申请")
                                 : QStringLiteral("有 %1 条待处理好友申请").arg(requests.size()));
}

void ContactsDialog::updateFriends(const QVector<UserProfile> &friends)
{
    m_friends->clear();
    for (const UserProfile &user : friends) {
        auto *item = new QListWidgetItem(QIcon(Avatar::pixmap(32, user.avatarPath)), displayName(user), m_friends);
        item->setData(Qt::UserRole, user.id);
    }
}
