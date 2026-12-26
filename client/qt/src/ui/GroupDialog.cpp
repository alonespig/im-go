#include "ui/GroupDialog.h"

#include "controllers/SocialController.h"
#include "managers/SessionManager.h"
#include "ui/Avatar.h"
#include "ui/AvatarInput.h"
#include <QFileDialog>
#include "ui/Theme.h"

#include <QBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QShortcut>
#include <QStackedWidget>
#include <QStyledItemDelegate>

namespace {
constexpr int UserId = Qt::UserRole;
constexpr int Username = Qt::UserRole + 1;
constexpr int MemberRole = Qt::UserRole + 2;
constexpr int MaxMembers = 100;
enum class ListKind { Friends, Selected, Members };

class PersonDelegate final : public QStyledItemDelegate {
public:
    PersonDelegate(ListKind kind, QObject *parent) : QStyledItemDelegate(parent), m_kind(kind) {}

    QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &) const override
    {
        return QSize(100, 52);
    }

    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &index) const override
    {
        p->save();
        const QRect row = opt.rect;
        const bool checked = index.data(Qt::CheckStateRole).toInt() == Qt::Checked;
        const bool active = m_kind == ListKind::Members && (opt.state & QStyle::State_Selected);
        if (active || checked)
            p->fillRect(row, Theme::selection);
        else if (opt.state & (QStyle::State_MouseOver | QStyle::State_HasFocus))
            p->fillRect(row, Theme::hover);

        const int y = row.center().y();
        int x = row.left() + 12;
        p->setRenderHint(QPainter::Antialiasing);
        if (m_kind == ListKind::Friends) {
            p->setPen(QPen(checked ? Theme::accent : Theme::secondary, 1.2));
            p->setBrush(checked ? Theme::accent : Theme::surface);
            p->drawEllipse(QPoint(x + 8, y), 8, 8);
            if (checked) {
                p->setPen(QPen(Theme::surface, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                p->drawPolyline(QPolygon{QPoint(x + 4, y), QPoint(x + 7, y + 3), QPoint(x + 12, y - 3)});
            }
            x += 29;
        }
        const auto icon = qvariant_cast<QIcon>(index.data(Qt::DecorationRole));
        if (!icon.isNull()) {
            icon.paint(p, QRect(x, y - 17, 34, 34));
            x += 45;
        }
        int right = row.right() - 12;
        if (m_kind == ListKind::Selected) {
            p->setPen(QPen(Theme::secondary, 1.5, Qt::SolidLine, Qt::RoundCap));
            p->drawLine(right - 12, y - 4, right - 4, y + 4);
            p->drawLine(right - 12, y + 4, right - 4, y - 4);
            right -= 26;
        } else if (m_kind == ListKind::Members) {
            const int role = index.data(MemberRole).toInt();
            p->setPen(role == 2 ? Theme::accent : Theme::secondary);
            p->drawText(row.adjusted(0, 0, -14, 0), Qt::AlignRight | Qt::AlignVCenter,
                        role == 2 ? QStringLiteral("群主") : role == 1 ? QStringLiteral("管理员") : QStringLiteral("成员"));
            right -= 75;
        }
        const QString name = index.data().toString();
        const QString username = index.data(Username).toString();
        const bool detail = !username.isEmpty() && username != name;
        const int width = qMax(0, right - x);
        p->setPen(Theme::text);
        p->drawText(QRect(x, y - (detail ? 20 : 10), width, 21), Qt::AlignVCenter,
                    p->fontMetrics().elidedText(name, Qt::ElideRight, width));
        if (detail) {
            QFont font = opt.font;
            font.setPixelSize(11);
            p->setFont(font);
            p->setPen(Theme::secondary);
            p->drawText(QRect(x, y + 1, width, 18), Qt::AlignVCenter,
                        p->fontMetrics().elidedText("@" + username, Qt::ElideRight, width));
        }
        p->restore();
    }

private:
    ListKind m_kind;
};

QListWidget *personList(ListKind kind, const QString &name)
{
    auto *list = new QListWidget;
    list->setObjectName(name);
    list->setIconSize(QSize(34, 34));
    list->setItemDelegate(new PersonDelegate(kind, list));
    list->setMouseTracking(true);
    list->setUniformItemSizes(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setSelectionMode(kind == ListKind::Members ? QAbstractItemView::SingleSelection
                                                     : QAbstractItemView::NoSelection);
    return list;
}

QLineEdit *searchBox(const QString &hint)
{
    auto *edit = new QLineEdit;
    edit->setObjectName(QStringLiteral("conversationSearch"));
    edit->setPlaceholderText(hint);
    edit->setClearButtonEnabled(true);
    edit->addAction(Theme::icon(QStringLiteral("search_20_regular")), QLineEdit::LeadingPosition);
    return edit;
}

int filterList(QListWidget *list, const QString &text)
{
    const QString query = text.trimmed();
    int visible = 0;
    for (int i = 0; i < list->count(); ++i) {
        auto *item = list->item(i);
        const QString label = item->text() + " @" + item->data(Username).toString();
        item->setHidden(!label.contains(query, Qt::CaseInsensitive));
        if (!item->isHidden())
            ++visible;
    }
    return visible;
}

QLabel *emptyHint(QListWidget *list)
{
    auto *hint = new QLabel(list->viewport());
    hint->setAlignment(Qt::AlignCenter);
    hint->setObjectName(QStringLiteral("mutedText"));
    hint->setWordWrap(true);
    hint->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto *layout = new QVBoxLayout(list->viewport());
    layout->addWidget(hint);
    return hint;
}
}

GroupDialog::GroupDialog(SocialController *social, SessionManager *session, QWidget *parent)
    : QDialog(parent), m_social(social), m_session(session)
{
    setObjectName(QStringLiteral("groupDialog"));
    setWindowModality(Qt::WindowModal);
    setMinimumSize(560, 390);
    resize(660, 470);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_pages = new QStackedWidget;
    m_pages->addWidget(createPicker());
    m_pages->addWidget(createManagement());
    setupGroupDetails();
    layout->addWidget(m_pages, 1);
    m_error = new QLabel;
    m_error->setObjectName(QStringLiteral("formMessage"));
    m_error->setProperty("error", true);
    m_error->setWordWrap(true);
    m_error->setTextFormat(Qt::PlainText);
    m_error->setMargin(10);
    m_error->hide();
    layout->addWidget(m_error);
    for (auto *button : m_pages->findChildren<QPushButton *>())
        button->setAutoDefault(false);
    connect(this, &QDialog::finished, m_details, &QDialog::reject);
    connect(social, &SocialController::contactsReset, this, [this]() {
        reject();
        m_groupName->clear();
        loadGroupAvatar({});
        m_friends->clear();
        m_selected->clear();
        m_members->clear();
    });

    connect(social, &SocialController::friendsLoaded, this, &GroupDialog::updateFriends);
    connect(social, &SocialController::groupMembersLoaded, this, &GroupDialog::updateMembers);
    connect(social, &SocialController::operationFailed, this, [this](const QString &message) {
        if (!isVisible())
            return;
        m_submitting = false;
        m_loading = false;
        filterFriends();
        updateSelection();
        setError(message);
    });
    connect(social, &SocialController::groupCreated, this, [this](const ConversationSummary &group) {
        if (!group.id.isEmpty()) {
            emit conversationChanged(group.id);
            accept();
        }
    });
    connect(social, &SocialController::groupInvited, this, [this](const QString &id) {
        if (m_conversation == id)
            showManagement();
    });
    connect(social, &SocialController::groupMemberRemoved, this, [this](const QString &id, const QString &user) {
        if (id == m_conversation && user == m_session->tokens().user.id) {
            emit conversationChanged({});
            accept();
        }
    });
}

QWidget *GroupDialog::createPicker()
{
    auto *page = new QWidget;
    auto *layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *left = new QFrame;
    left->setObjectName(QStringLiteral("friendColumn"));
    auto *source = new QVBoxLayout(left);
    source->setContentsMargins(16, 18, 16, 16);
    source->setSpacing(12);
    auto *title = new QLabel(QStringLiteral("我的好友"));
    title->setObjectName(QStringLiteral("dialogSectionTitle"));
    source->addWidget(title);
    m_filter = searchBox(QStringLiteral("搜索昵称或用户名"));
    source->addWidget(m_filter);
    m_friends = personList(ListKind::Friends, QStringLiteral("friendPicker"));
    m_friends->setAccessibleName(QStringLiteral("可选好友"));
    source->addWidget(m_friends, 1);
    m_friendHint = emptyHint(m_friends);
    layout->addWidget(left, 1);

    auto *target = new QVBoxLayout;
    target->setContentsMargins(18, 18, 18, 16);
    target->setSpacing(12);
    m_count = new QLabel;
    m_count->setObjectName(QStringLiteral("dialogSectionTitle"));
    target->addWidget(m_count);
    m_selected = personList(ListKind::Selected, QStringLiteral("selectedFriends"));
    m_selected->setAccessibleName(QStringLiteral("已选好友，点击移除"));
    target->addWidget(m_selected, 1);
    m_selectionHint = emptyHint(m_selected);
    m_selectionHint->setText(QStringLiteral("从左侧选择好友"));
    auto *actions = new QHBoxLayout;
    auto *cancel = new QPushButton(QStringLiteral("取消"));
    m_submit = new QPushButton;
    m_submit->setObjectName(QStringLiteral("primaryButton"));
    actions->addStretch();
    actions->addWidget(cancel);
    actions->addWidget(m_submit);
    target->addLayout(actions);
    layout->addLayout(target, 1);

    connect(cancel, &QPushButton::clicked, this, [this]() {
        if (m_conversation.isEmpty())
            reject();
        else
            showManagement();
    });
    connect(m_filter, &QLineEdit::textChanged, this, &GroupDialog::filterFriends);
    for (auto *list : {m_friends, m_selected}) {
        connect(list, &QListWidget::itemClicked, this, &GroupDialog::toggleFriend);
        auto *shortcut = new QShortcut(QKeySequence(Qt::Key_Space), list);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, this, [this, list]() { toggleFriend(list->currentItem()); });
    }
    connect(m_submit, &QPushButton::clicked, this, [this]() {
        if (m_conversation.isEmpty()) {
            m_details->open();
            m_groupName->setFocus();
            return;
        }
        QStringList ids;
        for (int i = 0; i < m_selected->count(); ++i)
            ids.append(m_selected->item(i)->data(UserId).toString());
        m_submitting = true;
        updateSelection();
        m_social->inviteGroupMembers(m_conversation, ids);
    });
    return page;
}

void GroupDialog::setupGroupDetails()
{
    m_details = new QDialog(this);
    m_details->setObjectName("groupDetails");
    m_details->setWindowTitle(QStringLiteral("创建群聊"));
    m_details->setMinimumWidth(400);
    auto *layout = new QVBoxLayout(m_details);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(14);
    auto *title = new QLabel(QStringLiteral("群头像"));
    title->setObjectName("dialogSectionTitle");
    layout->addWidget(title);
    auto *row = new QHBoxLayout;
    row->setSpacing(14);
    m_avatarPreview = new QLabel;
    m_avatarPreview->setFixedSize(76, 76);
    row->addWidget(m_avatarPreview);
    auto *choose = new QPushButton(Theme::icon("image_20_regular"), QStringLiteral("选择图片"));
    choose->setAutoDefault(false);
    row->addWidget(choose);
    m_clearAvatar = new QPushButton(QStringLiteral("移除"));
    m_clearAvatar->setObjectName("linkButton");
    m_clearAvatar->setAutoDefault(false);
    row->addWidget(m_clearAvatar);
    row->addStretch();
    layout->addLayout(row);
    m_avatarHint = new QLabel;
    m_avatarHint->setObjectName("mutedText");
    m_avatarHint->setWordWrap(true);
    layout->addWidget(m_avatarHint);
    auto *nameTitle = new QLabel(QStringLiteral("群名称"));
    nameTitle->setObjectName("dialogSectionTitle");
    layout->addWidget(nameTitle);
    m_groupName = new QLineEdit;
    m_groupName->setObjectName("groupName");
    m_groupName->setPlaceholderText(QStringLiteral("输入群名称"));
    m_groupName->setMaxLength(64);
    layout->addWidget(m_groupName);
    auto *actions = new QHBoxLayout;
    auto *back = new QPushButton(QStringLiteral("返回选人"));
    back->setAutoDefault(false);
    auto *confirm = new QPushButton(QStringLiteral("确认创建"));
    confirm->setObjectName("primaryButton");
    confirm->setEnabled(false);
    confirm->setDefault(true);
    actions->addStretch();
    actions->addWidget(back);
    actions->addWidget(confirm);
    layout->addSpacing(4);
    layout->addLayout(actions);
    connect(back, &QPushButton::clicked, m_details, &QDialog::reject);
    connect(choose, &QPushButton::clicked, this, [this]() {
        const auto path = QFileDialog::getOpenFileName(m_details, QStringLiteral("选择群头像"), {},
            QStringLiteral("图片 (*.png *.jpg *.jpeg *.gif *.webp)"));
        if (!path.isEmpty())
            loadGroupAvatar(path);
    });
    connect(m_clearAvatar, &QPushButton::clicked, this, [this]() { loadGroupAvatar({}); });
    connect(m_groupName, &QLineEdit::textChanged, confirm, [confirm](const QString &name) {
        confirm->setEnabled(!name.trimmed().isEmpty());
    });
    connect(confirm, &QPushButton::clicked, m_details, &QDialog::accept);
    connect(m_details, &QDialog::accepted, this, [this]() {
        QStringList ids;
        for (int i = 0; i < m_selected->count(); ++i)
            ids.append(m_selected->item(i)->data(UserId).toString());
        if (m_submitting || ids.isEmpty() || m_groupName->text().trimmed().isEmpty())
            return;
        m_submitting = true;
        updateSelection();
        m_social->createGroup(m_groupName->text().trimmed(), ids, m_groupAvatar);
    });
}

void GroupDialog::loadGroupAvatar(const QString &path)
{
    if (path.isEmpty()) {
        m_groupAvatar.clear();
        m_avatarPreview->clear();
        m_avatarPreview->hide();
        m_clearAvatar->hide();
        m_avatarHint->setText(QStringLiteral("不选图片时，使用群成员头像拼图。"));
        return;
    }
    QPixmap preview;
    const auto error = Avatar::readInput(path, 76, m_groupAvatar, preview);
    if (!error.isEmpty()) {
        m_avatarHint->setText(error);
        return;
    }
    m_avatarPreview->setPixmap(preview);
    m_avatarPreview->show();
    m_clearAvatar->show();
    m_avatarHint->setText(QStringLiteral("群成员将看到这张头像。"));
}

QWidget *GroupDialog::createManagement()
{
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 16, 20, 16);
    layout->setSpacing(12);
    auto *header = new QHBoxLayout;
    m_memberTitle = new QLabel;
    m_memberTitle->setObjectName(QStringLiteral("dialogSectionTitle"));
    header->addWidget(m_memberTitle, 1);
    m_invite = new QPushButton(Theme::icon(QStringLiteral("add_20_regular"), 18, Theme::surface),
                               QStringLiteral("邀请好友"));
    m_invite->setObjectName(QStringLiteral("primaryButton"));
    header->addWidget(m_invite);
    layout->addLayout(header);
    m_memberFilter = searchBox(QStringLiteral("搜索群成员"));
    layout->addWidget(m_memberFilter);
    m_members = personList(ListKind::Members, QStringLiteral("groupRoster"));
    layout->addWidget(m_members, 1);
    auto *actions = new QHBoxLayout;
    m_role = new QPushButton;
    m_remove = new QPushButton(QStringLiteral("移除成员"));
    m_leave = new QPushButton(QStringLiteral("退出群聊"));
    m_leave->setObjectName(QStringLiteral("leaveGroup"));
    auto *close = new QPushButton(QStringLiteral("完成"));
    actions->addWidget(m_leave);
    actions->addStretch();
    actions->addWidget(m_role);
    actions->addWidget(m_remove);
    actions->addWidget(close);
    layout->addLayout(actions);

    connect(m_invite, &QPushButton::clicked, this, &GroupDialog::openPicker);
    connect(close, &QPushButton::clicked, this, &GroupDialog::accept);
    connect(m_memberFilter, &QLineEdit::textChanged, this, [this](const QString &query) {
        filterList(m_members, query);
        updateActions();
    });
    connect(m_members, &QListWidget::currentItemChanged, this, &GroupDialog::updateActions);
    connect(m_role, &QPushButton::clicked, this, [this]() {
        auto *item = m_members->currentItem();
        if (item)
            m_social->setGroupMemberRole(m_conversation, item->data(UserId).toString(),
                                         item->data(MemberRole).toInt() == 1 ? 0 : 1);
    });
    connect(m_remove, &QPushButton::clicked, this, [this]() {
        auto *item = m_members->currentItem();
        if (!item)
            return;
        const QString id = item->data(UserId).toString();
        if (QMessageBox::question(this, QStringLiteral("移除成员"),
                                  QStringLiteral("确定将 %1 移出群聊吗？").arg(item->text().toHtmlEscaped()),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
            m_social->removeGroupMember(m_conversation, id);
    });
    connect(m_leave, &QPushButton::clicked, this, [this]() {
        if (QMessageBox::question(this, QStringLiteral("退出群聊"),
                                  QStringLiteral("确定退出群聊吗？退出后将不能查看后续消息。"),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes)
            m_social->removeGroupMember(m_conversation, m_session->tokens().user.id);
    });
    return page;
}

void GroupDialog::openCreatePage()
{
    m_conversation.clear();
    m_memberIds.clear();
    m_members->clear();
    openPicker();
}

void GroupDialog::openPicker()
{
    const bool creating = m_conversation.isEmpty();
    setWindowTitle(creating ? QStringLiteral("发起群聊") : QStringLiteral("邀请好友"));
    m_pages->setCurrentIndex(0);
    m_loading = true;
    m_submitting = false;
    m_friends->clear();
    m_selected->clear();
    loadGroupAvatar({});
    m_groupName->clear();
    m_filter->clear();
    m_filter->setFocus();
    setError({});
    filterFriends();
    updateSelection();
    m_social->loadFriends();
}

void GroupDialog::manageConversation(const QString &conversationId)
{
    m_conversation = conversationId;
    m_memberIds.clear();
    m_selfRole = -1;
    m_members->clear();
    m_memberFilter->clear();
    m_memberTitle->setText(QStringLiteral("正在加载群成员…"));
    showManagement();
    m_social->loadGroupMembers(conversationId);
}

void GroupDialog::showManagement()
{
    setError({});
    setWindowTitle(QStringLiteral("管理群成员"));
    m_pages->setCurrentIndex(1);
    updateActions();
}

void GroupDialog::setError(const QString &message)
{
    m_error->setText(message);
    m_error->setVisible(!message.isEmpty());
}

void GroupDialog::updateFriends(const QVector<UserProfile> &users)
{
    if (m_pages->currentIndex() != 0 || !m_loading)
        return;
    m_loading = false;
    QSet<QString> seen = m_memberIds;
    seen.insert(m_session->tokens().user.id);
    for (const auto &user : users) {
        if (user.id.isEmpty() || seen.contains(user.id) || user.status != 1)
            continue;
        seen.insert(user.id);
        auto *item = new QListWidgetItem(user.nickname.isEmpty() ? user.username : user.nickname, m_friends);
        item->setData(UserId, user.id);
        item->setData(Username, user.username);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        item->setCheckState(Qt::Unchecked);
        if (!user.avatarPath.isEmpty())
            item->setIcon(QIcon(Avatar::pixmap(34, user.avatarPath)));
    }
    filterFriends();
}

void GroupDialog::filterFriends()
{
    const int count = filterList(m_friends, m_filter->text());
    m_friendHint->setVisible(count == 0);
    if (m_loading)
        m_friendHint->setText(QStringLiteral("正在加载好友…"));
    else if (m_friends->count())
        m_friendHint->setText(QStringLiteral("没有匹配的好友"));
    else
        m_friendHint->setText(m_conversation.isEmpty() ? QStringLiteral("暂无好友，请先添加好友")
                                                       : QStringLiteral("没有可邀请的好友"));
}

void GroupDialog::toggleFriend(QListWidgetItem *item)
{
    if (!item || item->isHidden() || m_submitting)
        return;
    setError({});
    const QString id = item->data(UserId).toString();
    if (item->listWidget() == m_selected || item->checkState() == Qt::Checked) {
        for (int i = 0; i < m_friends->count(); ++i) {
            if (m_friends->item(i)->data(UserId).toString() == id)
                m_friends->item(i)->setCheckState(Qt::Unchecked);
        }
        for (int i = 0; i < m_selected->count(); ++i) {
            if (m_selected->item(i)->data(UserId).toString() == id) {
                delete m_selected->takeItem(i);
                break;
            }
        }
    } else {
        const int existing = m_conversation.isEmpty() ? 1 : m_memberIds.size();
        if (existing + m_selected->count() >= MaxMembers) {
            setError(QStringLiteral("每个群聊最多 100 人"));
            return;
        }
        auto *chosen = item->clone();
        chosen->setToolTip(QStringLiteral("点击移除"));
        m_selected->addItem(chosen);
        item->setCheckState(Qt::Checked);
    }
    updateSelection();
}

void GroupDialog::updateSelection()
{
    const bool creating = m_conversation.isEmpty();
    const int count = m_selected->count();
    m_count->setText(QStringLiteral("已选择（%1）").arg(count));
    m_selectionHint->setVisible(count == 0);
    m_submit->setText(m_submitting ? QStringLiteral("正在提交…")
                                  : creating ? QStringLiteral("创建群聊") : QStringLiteral("确认邀请"));
    m_submit->setEnabled(!m_submitting && count > 0);
}

void GroupDialog::updateMembers(const QString &id, const QVector<GroupMemberItem> &members)
{
    if (id != m_conversation || id.isEmpty())
        return;
    m_members->clear();
    m_memberIds.clear();
    m_selfRole = -1;
    for (const auto &member : members) {
        m_memberIds.insert(member.userId);
        QString name = member.nickname.isEmpty() ? member.username : member.nickname;
        if (member.userId == m_session->tokens().user.id) {
            m_selfRole = member.role;
            name += QStringLiteral("（我）");
        }
        auto *item = new QListWidgetItem(name, m_members);
        item->setData(UserId, member.userId);
        item->setData(Username, member.username);
        item->setData(MemberRole, member.role);
    }
    m_memberTitle->setText(QStringLiteral("群成员（%1）").arg(members.size()));
    filterList(m_members, m_memberFilter->text());
    updateActions();
}

void GroupDialog::updateActions()
{
    auto *item = m_members->currentItem();
    const bool other = item && !item->isHidden() && item->data(UserId).toString() != m_session->tokens().user.id;
    const int role = item ? item->data(MemberRole).toInt() : -1;
    m_role->setText(role == 1 ? QStringLiteral("取消管理员") : QStringLiteral("设为管理员"));
    m_role->setVisible(other && m_selfRole == 2 && role < 2);
    m_remove->setVisible(other && m_selfRole > role);
    m_leave->setVisible(m_selfRole >= 0 && m_selfRole != 2);
    m_invite->setVisible(m_selfRole >= 1);
    m_invite->setEnabled(m_memberIds.size() < MaxMembers);
}

void GroupDialog::setUserAvatar(const QString &userId, const QString &path)
{
    for (auto *list : {m_friends, m_selected, m_members})
        Avatar::updateList(list, userId, path);
}
