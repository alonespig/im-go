#include "ui/GroupDialog.h"

#include "controllers/SocialController.h"
#include "managers/SessionManager.h"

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
QString userLabel(const UserProfile &user)
{
    return user.nickname.isEmpty() ? user.username
                                   : QStringLiteral("%1 (@%2)").arg(user.nickname, user.username);
}

QString roleLabel(int role)
{
    return role == 2 ? QStringLiteral("群主") : role == 1 ? QStringLiteral("管理员")
                                                           : QStringLiteral("成员");
}
}

GroupDialog::GroupDialog(SocialController *social, SessionManager *session, QWidget *parent)
    : QDialog(parent)
    , m_social(social)
    , m_session(session)
{
    setWindowTitle(QStringLiteral("群组"));
    setMinimumSize(620, 500);
    resize(740, 580);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 14, 16, 14);
    auto *title = new QLabel(QStringLiteral("群组管理"), this);
    title->setObjectName(QStringLiteral("paneTitle"));
    layout->addWidget(title);
    m_tabs = new QTabWidget(this);
    m_tabs->addTab(createCreatePage(), QStringLiteral("创建群聊"));
    m_tabs->addTab(createManagePage(), QStringLiteral("成员管理"));
    layout->addWidget(m_tabs, 1);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("formMessage"));
    m_status->setWordWrap(true);
    layout->addWidget(m_status);

    connect(m_social, &SocialController::usersFound, this, &GroupDialog::updateSearchResults);
    connect(m_social, &SocialController::groupMembersLoaded, this, &GroupDialog::updateMembers);
    connect(m_social, &SocialController::operationSucceeded, this, [this](const QString &message) {
        setStatus(message);
    });
    connect(m_social, &SocialController::operationFailed, this, [this](const QString &message) {
        setStatus(message, true);
    });
    connect(m_social, &SocialController::groupCreated, this, [this](const ConversationSummary &conversation) {
        if (!conversation.id.isEmpty()) {
            manageConversation(conversation.id);
            emit conversationChanged(conversation.id);
            accept();
        }
    });
}

QWidget *GroupDialog::createCreatePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    auto *nameRow = new QHBoxLayout();
    nameRow->addWidget(new QLabel(QStringLiteral("群名称"), page));
    m_groupName = new QLineEdit(page);
    m_groupName->setMaxLength(64);
    m_groupName->setPlaceholderText(QStringLiteral("例如：研发协作群"));
    nameRow->addWidget(m_groupName, 1);
    layout->addLayout(nameRow);
    auto *searchRow = new QHBoxLayout();
    m_userSearch = new QLineEdit(page);
    m_userSearch->setPlaceholderText(QStringLiteral("搜索并添加成员"));
    auto *search = new QPushButton(QStringLiteral("搜索"), page);
    search->setObjectName(QStringLiteral("secondaryButton"));
    searchRow->addWidget(m_userSearch, 1);
    searchRow->addWidget(search);
    layout->addLayout(searchRow);
    auto *lists = new QHBoxLayout();
    m_searchResults = new QListWidget(page);
    m_selectedMembers = new QListWidget(page);
    lists->setSpacing(12);
    auto addColumn = [page, lists](const QString &heading, QListWidget *view) {
        auto *column = new QVBoxLayout;
        auto *label = new QLabel(heading, page);
        label->setObjectName(QStringLiteral("mutedText"));
        label->setBuddy(view);
        view->setAccessibleName(heading);
        column->addWidget(label);
        column->addWidget(view, 1);
        lists->addLayout(column, 1);
    };
    addColumn(QStringLiteral("搜索结果"), m_searchResults);
    addColumn(QStringLiteral("待邀请成员"), m_selectedMembers);
    layout->addLayout(lists, 1);
    auto *actions = new QHBoxLayout();
    auto *add = new QPushButton(QStringLiteral("添加选中成员"), page);
    add->setObjectName(QStringLiteral("secondaryButton"));
    auto *remove = new QPushButton(QStringLiteral("移除待邀请成员"), page);
    remove->setObjectName(QStringLiteral("secondaryButton"));
    auto *create = new QPushButton(QStringLiteral("创建群聊"), page);
    create->setObjectName(QStringLiteral("primaryButton"));
    actions->addWidget(add);
    actions->addWidget(remove);
    actions->addStretch();
    actions->addWidget(create);
    layout->addLayout(actions);
    connect(search, &QPushButton::clicked, this, [this]() { m_social->searchUsers(m_userSearch->text()); });
    connect(m_userSearch, &QLineEdit::returnPressed, search, &QPushButton::click);
    connect(add, &QPushButton::clicked, this, [this]() {
        if (QListWidgetItem *item = m_searchResults->currentItem())
            addSelectedMember(item->data(Qt::UserRole).toString(), item->text());
    });
    connect(remove, &QPushButton::clicked, this, [this]() { delete m_selectedMembers->currentItem(); });
    connect(create, &QPushButton::clicked, this, [this]() {
        if (m_groupName->text().trimmed().isEmpty() || m_selectedMembers->count() == 0) {
            setStatus(QStringLiteral("请输入群名称并至少选择一名成员"), true);
            return;
        }
        QStringList ids;
        for (int i = 0; i < m_selectedMembers->count(); ++i)
            ids.append(m_selectedMembers->item(i)->data(Qt::UserRole).toString());
        m_social->createGroup(m_groupName->text().trimmed(), ids);
    });
    return page;
}

QWidget *GroupDialog::createManagePage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    m_groupContext = new QLabel(QStringLiteral("请从群聊窗口顶部的“群成员”进入"), page);
    m_groupContext->setObjectName(QStringLiteral("mutedText"));
    layout->addWidget(m_groupContext);
    m_members = new QListWidget(page);
    m_members->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(m_members, 1);
    auto *inviteRow = new QHBoxLayout();
    m_inviteSearch = new QLineEdit(page);
    m_inviteSearch->setPlaceholderText(QStringLiteral("搜索昵称或用户名以邀请成员"));
    auto *searchInvite = new QPushButton(QStringLiteral("搜索"), page);
    searchInvite->setObjectName(QStringLiteral("secondaryButton"));
    auto *invite = new QPushButton(QStringLiteral("邀请所选用户"), page);
    invite->setObjectName(QStringLiteral("secondaryButton"));
    inviteRow->addWidget(m_inviteSearch, 1);
    inviteRow->addWidget(searchInvite);
    inviteRow->addWidget(invite);
    layout->addLayout(inviteRow);
    m_inviteResults = new QListWidget(page);
    m_inviteResults->setMaximumHeight(110);
    layout->addWidget(m_inviteResults);
    auto *actions = new QHBoxLayout();
    auto *promote = new QPushButton(QStringLiteral("设为管理员"), page);
    promote->setObjectName(QStringLiteral("secondaryButton"));
    auto *demote = new QPushButton(QStringLiteral("取消管理员"), page);
    demote->setObjectName(QStringLiteral("secondaryButton"));
    auto *remove = new QPushButton(QStringLiteral("移除成员"), page);
    remove->setObjectName(QStringLiteral("secondaryButton"));
    auto *leave = new QPushButton(QStringLiteral("退出群聊"), page);
    leave->setObjectName(QStringLiteral("secondaryButton"));
    actions->addWidget(promote);
    actions->addWidget(demote);
    actions->addStretch();
    actions->addWidget(remove);
    actions->addWidget(leave);
    layout->addLayout(actions);
    connect(m_members, &QListWidget::currentItemChanged, this,
            [this, promote, demote, remove, leave](QListWidgetItem *item) {
                const int role = item ? item->data(Qt::UserRole + 1).toInt() : -1;
                const bool self = item && item->data(Qt::UserRole).toString() == m_session->tokens().user.id;
                promote->setEnabled(item && role == 0 && m_selfRole == 2);
                demote->setEnabled(item && role == 1 && m_selfRole == 2);
                remove->setEnabled(item && !self
                                   && (m_selfRole == 2 || (m_selfRole == 1 && role == 0)));
                leave->setEnabled(m_selfRole != 2);
            });
    connect(searchInvite, &QPushButton::clicked, this, [this]() {
        if (!m_inviteSearch->text().trimmed().isEmpty())
            m_social->searchUsers(m_inviteSearch->text().trimmed());
    });
    connect(m_inviteSearch, &QLineEdit::returnPressed, searchInvite, &QPushButton::click);
    connect(invite, &QPushButton::clicked, this, [this]() {
        if (m_currentConversationId.isEmpty()) {
            setStatus(QStringLiteral("请先从群聊顶部打开成员管理"), true);
            return;
        }
        QStringList userIds;
        const QList<QListWidgetItem *> selected = m_inviteResults->selectedItems();
        for (QListWidgetItem *item : selected)
            userIds.append(item->data(Qt::UserRole).toString());
        if (userIds.isEmpty())
            setStatus(QStringLiteral("请先搜索并选择要邀请的用户"), true);
        else
            m_social->inviteGroupMembers(m_currentConversationId, userIds);
    });
    auto selectedUser = [this]() {
        QListWidgetItem *item = m_members->currentItem();
        return item ? item->data(Qt::UserRole).toString() : QString();
    };
    connect(promote, &QPushButton::clicked, this, [this, selectedUser]() {
        const QString userId = selectedUser();
        if (!userId.isEmpty() && !m_currentConversationId.isEmpty())
            m_social->setGroupMemberRole(m_currentConversationId, userId, 1);
    });
    connect(demote, &QPushButton::clicked, this, [this, selectedUser]() {
        const QString userId = selectedUser();
        if (!userId.isEmpty() && !m_currentConversationId.isEmpty())
            m_social->setGroupMemberRole(m_currentConversationId, userId, 0);
    });
    connect(remove, &QPushButton::clicked, this, [this, selectedUser]() {
        const QString userId = selectedUser();
        if (userId.isEmpty() || m_currentConversationId.isEmpty()) {
            setStatus(QStringLiteral("请先选择要移除的成员"), true);
            return;
        }
        if (userId == m_session->tokens().user.id) {
            setStatus(QStringLiteral("退出自己请使用“退出群聊”"), true);
            return;
        }
        QListWidgetItem *item = m_members->currentItem();
        if (QMessageBox::question(this, QStringLiteral("移除成员"),
                                  QStringLiteral("确定将 %1 移出当前群聊吗？").arg(item ? item->text() : QStringLiteral("该成员")),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
            m_social->removeGroupMember(m_currentConversationId, userId);
    });
    connect(leave, &QPushButton::clicked, this, [this]() {
        if (m_currentConversationId.isEmpty())
            return;
        if (QMessageBox::question(this, QStringLiteral("退出群聊"),
                                  QStringLiteral("确定退出当前群聊吗？退出后将不能查看后续消息。"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
            return;
        const QString conversationId = m_currentConversationId;
        m_social->removeGroupMember(conversationId, m_session->tokens().user.id);
        m_currentConversationId.clear();
        emit conversationChanged(QString());
    });
    return page;
}

void GroupDialog::manageConversation(const QString &conversationId)
{
    m_currentConversationId = conversationId;
    m_groupContext->setText(QStringLiteral("正在查看当前群聊成员"));
    m_inviteResults->clear();
    m_inviteSearch->clear();
    m_tabs->setCurrentIndex(1);
    if (!conversationId.isEmpty())
        m_social->loadGroupMembers(conversationId);
}

void GroupDialog::openCreatePage()
{
    m_tabs->setCurrentIndex(0);
}

void GroupDialog::setStatus(const QString &message, bool error)
{
    m_status->setProperty("error", error);
    m_status->style()->unpolish(m_status);
    m_status->style()->polish(m_status);
    m_status->setText(message);
}

void GroupDialog::addSelectedMember(const QString &userId, const QString &name)
{
    if (userId.isEmpty())
        return;
    for (int i = 0; i < m_selectedMembers->count(); ++i) {
        if (m_selectedMembers->item(i)->data(Qt::UserRole).toString() == userId)
            return;
    }
    auto *item = new QListWidgetItem(name, m_selectedMembers);
    item->setData(Qt::UserRole, userId);
}

void GroupDialog::updateSearchResults(const QVector<UserProfile> &users)
{
    if (!isVisible())
        return;
    QListWidget *target = m_tabs->currentIndex() == 0 ? m_searchResults : m_inviteResults;
    target->clear();
    for (const UserProfile &user : users) {
        auto *item = new QListWidgetItem(userLabel(user), target);
        item->setData(Qt::UserRole, user.id);
    }
    setStatus(users.isEmpty() ? QStringLiteral("未找到匹配用户")
                              : m_tabs->currentIndex() == 0
                                  ? QStringLiteral("选择用户后点击添加")
                                  : QStringLiteral("选择一个或多个用户后点击邀请"));
}

void GroupDialog::updateMembers(const QString &conversationId, const QVector<GroupMemberItem> &members)
{
    if (conversationId != m_currentConversationId)
        return;
    m_members->clear();
    m_selfRole = 0;
    for (const GroupMemberItem &member : members) {
        const QString name = member.nickname.isEmpty() ? member.username : member.nickname;
        const QString self = member.userId == m_session->tokens().user.id ? QStringLiteral("（我）") : QString();
        auto *item = new QListWidgetItem(
            QStringLiteral("%1%2  ·  %3  ·  @%4").arg(name, self, roleLabel(member.role), member.username),
            m_members);
        item->setData(Qt::UserRole, member.userId);
        item->setData(Qt::UserRole + 1, member.role);
        if (member.userId == m_session->tokens().user.id)
            m_selfRole = member.role;
    }
    m_groupContext->setText(QStringLiteral("当前群聊共有 %1 名成员").arg(members.size()));
    setStatus(QStringLiteral("选择成员后可执行与其角色相符的管理操作"));
}
