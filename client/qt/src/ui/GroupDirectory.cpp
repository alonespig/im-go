#include "ui/GroupDirectory.h"

#include "models/ConversationModel.h"
#include "ui/Avatar.h"
#include "ui/Theme.h"

#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
// 直接复用已同步的会话和组合头像，搜索仅匹配群名。
class GroupListModel final : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

    bool filterAcceptsRow(int row, const QModelIndex &parent) const override
    {
        return sourceModel()->index(row, 0, parent).data(ConversationModel::TypeRole).toInt() == 2
            && QSortFilterProxyModel::filterAcceptsRow(row, parent);
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        if (role == Qt::SizeHintRole)
            return QSize(100, 56);
        if (role == Qt::ToolTipRole)
            return index.data().toString().toHtmlEscaped();
        if (role == Qt::DecorationRole) {
            const auto image = Avatar::groupPixmap(38, index.data(ConversationModel::GroupAvatarPathsRole).toStringList());
            if (image.isNull())
                return {};
            QIcon icon(image);
            icon.addPixmap(image, QIcon::Selected);
            return icon;
        }
        return QSortFilterProxyModel::data(index, role);
    }
};

QLabel *label(const char *style, const QString &text = {})
{
    auto *view = new QLabel(text);
    view->setObjectName(style);
    view->setTextFormat(Qt::PlainText);
    return view;
}
}

GroupDirectory::GroupDirectory(ConversationModel *model, QWidget *parent)
    : QSplitter(Qt::Horizontal, parent), m_groups(new GroupListModel(this))
{
    setObjectName("groupDirectory");
    setChildrenCollapsible(false);
    m_groups->setSourceModel(model);
    m_groups->setFilterCaseSensitivity(Qt::CaseInsensitive);
    addWidget(createDirectory());
    m_details = new QStackedWidget;
    m_empty = label("emptyState");
    m_empty->setAlignment(Qt::AlignCenter);
    m_details->addWidget(m_empty);
    m_details->addWidget(createProfile());
    addWidget(m_details);
    setStretchFactor(1, 1);
    setSizes({294, 760});
    setFocusProxy(m_search);

    connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_groups->setFilterFixedString(text.trimmed());
        refreshSelection();
    });
    connect(m_list->selectionModel(), &QItemSelectionModel::currentChanged, this, &GroupDirectory::refreshSelection);
    connect(m_groups, &QAbstractItemModel::rowsInserted, this, &GroupDirectory::refreshSelection);
    connect(m_groups, &QAbstractItemModel::rowsRemoved, this, &GroupDirectory::refreshSelection);
    connect(m_groups, &QAbstractItemModel::modelReset, this, &GroupDirectory::refreshSelection);
    connect(m_groups, &QAbstractItemModel::dataChanged, this,
            [this](const QModelIndex &first, const QModelIndex &last) {
        const int row = m_list->currentIndex().row();
        if (isVisible() && first.row() <= row && row <= last.row())
            updateProfile();
    });
}

QWidget *GroupDirectory::createDirectory()
{
    auto *pane = new QFrame;
    pane->setObjectName("contactsDirectory");
    pane->setMinimumWidth(250);
    pane->setMaximumWidth(390);
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(12, 16, 12, 8);
    layout->setSpacing(10);
    m_search = new QLineEdit;
    m_search->setObjectName("conversationSearch");
    m_search->setPlaceholderText(QStringLiteral("搜索群聊"));
    m_search->setClearButtonEnabled(true);
    m_search->addAction(Theme::icon("search_20_regular", 18, Theme::secondary), QLineEdit::LeadingPosition);
    layout->addWidget(m_search);
    auto *create = new QPushButton(Theme::icon("add_20_regular", 18, Theme::accent), QStringLiteral("创建群聊"));
    create->setObjectName("createGroup");
    layout->addWidget(create);
    m_count = label("mutedText");
    m_count->setIndent(8);
    layout->addWidget(m_count);
    m_list = new QListView;
    m_list->setObjectName("groupList");
    m_list->setAccessibleName(QStringLiteral("我的群聊"));
    m_list->setModel(m_groups);
    m_list->setIconSize(QSize(38, 38));
    m_list->setUniformItemSizes(true);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setVerticalScrollMode(QListView::ScrollPerPixel);
    m_list->setTextElideMode(Qt::ElideRight);
    layout->addWidget(m_list, 1);
    connect(create, &QPushButton::clicked, this, &GroupDirectory::createRequested);
    connect(m_list, &QListView::activated, this, [this](const QModelIndex &index) {
        emit chatRequested(index.data(ConversationModel::ConversationIdRole).toString());
    });
    connect(m_search, &QLineEdit::returnPressed, this, [this]() {
        if (m_list->currentIndex().isValid())
            m_list->setFocus();
    });
    return pane;
}

QWidget *GroupDirectory::createProfile()
{
    auto *pane = new QFrame;
    pane->setObjectName("contactsDetail");
    auto *layout = new QVBoxLayout(pane);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto *header = new QFrame;
    header->setObjectName("contactsHeader");
    auto *bar = new QHBoxLayout(header);
    bar->setContentsMargins(26, 14, 24, 14);
    bar->addWidget(label("chatTitle", QStringLiteral("群聊资料")));
    bar->addStretch();
    auto *manage = new QPushButton(Theme::icon("settings_24_regular", 18), QStringLiteral("管理群聊"));
    bar->addWidget(manage);
    layout->addWidget(header);

    auto *body = new QVBoxLayout;
    body->setContentsMargins(28, 28, 28, 20);
    body->setSpacing(18);
    auto *profile = new QHBoxLayout;
    profile->setSpacing(18);
    m_photo = label("groupPhoto");
    m_photo->setFixedSize(76, 76);
    profile->addWidget(m_photo);
    auto *names = new QVBoxLayout;
    names->setSpacing(5);
    m_name = label("profileName");
    m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_name->setWordWrap(true);
    m_number = label("profileUsername");
    names->addWidget(m_name);
    names->addWidget(m_number);
    for (auto *value : {m_name, m_number})
        value->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    profile->addLayout(names, 1);
    auto *chat = new QPushButton(Theme::icon("chat_24_regular", 18, Theme::surface), QStringLiteral("发消息"));
    chat->setObjectName("primaryButton");
    profile->addWidget(chat);
    body->addLayout(profile);
    auto *line = new QFrame;
    line->setObjectName("profileLine");
    line->setFixedHeight(1);
    body->addWidget(line);
    auto *row = new QHBoxLayout;
    m_memberTitle = label("dialogSectionTitle");
    row->addWidget(m_memberTitle);
    row->addStretch();
    m_retry = new QPushButton(QStringLiteral("重新加载"));
    m_retry->setObjectName("linkButton");
    row->addWidget(m_retry);
    body->addLayout(row);
    m_members = new QListWidget;
    m_members->setObjectName("directoryMembers");
    m_members->setViewMode(QListView::IconMode);
    m_members->setMovement(QListView::Static);
    m_members->setResizeMode(QListView::Adjust);
    m_members->setIconSize(QSize(48, 48));
    m_members->setGridSize(QSize(86, 90));
    m_members->setSelectionMode(QAbstractItemView::NoSelection);
    m_members->setTextElideMode(Qt::ElideRight);
    m_members->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body->addWidget(m_members, 1);
    layout->addLayout(body, 1);
    connect(chat, &QPushButton::clicked, this, [this]() { emit chatRequested(m_selected); });
    connect(manage, &QPushButton::clicked, this, [this]() { emit manageRequested(m_selected); });
    connect(m_retry, &QPushButton::clicked, this, &GroupDirectory::requestMembers);
    return pane;
}

void GroupDirectory::showEvent(QShowEvent *event)
{
    QSplitter::showEvent(event);
    m_selected.clear();
    refreshSelection();
}

void GroupDirectory::refreshSelection()
{
    if (!isVisible())
        return;
    const int count = m_groups->rowCount();
    const bool searching = !m_search->text().trimmed().isEmpty();
    m_count->setText((searching ? QStringLiteral("搜索结果  %1") : QStringLiteral("我的群聊  %1")).arg(count));
    if (!count) {
        m_selected.clear();
        m_empty->setText(searching ? QStringLiteral("没有匹配的群聊") : QStringLiteral("还没有加入群聊，可在左侧创建群聊"));
        m_details->setCurrentWidget(m_empty);
        return;
    }
    if (!m_list->currentIndex().isValid()) {
        m_list->setCurrentIndex(m_groups->index(0, 0));
        return;
    }
    const auto id = m_list->currentIndex().data(ConversationModel::ConversationIdRole).toString();
    if (m_selected == id)
        return;
    m_selected = id;
    m_details->setCurrentIndex(1);
    updateProfile();
    requestMembers();
}

void GroupDirectory::updateProfile()
{
    const auto index = m_list->currentIndex();
    m_name->setText(index.data().toString());
    m_number->setText(QStringLiteral("群 ID  %1").arg(m_selected));
    const auto photo = Avatar::groupPixmap(76, index.data(ConversationModel::GroupAvatarPathsRole).toStringList());
    m_photo->setPixmap(photo);
    m_photo->setVisible(!photo.isNull());
}

void GroupDirectory::requestMembers()
{
    m_members->clear();
    m_memberTitle->setText(QStringLiteral("正在加载群成员…"));
    m_retry->hide();
    emit membersRequested(m_selected);
}

void GroupDirectory::selectGroup(const QString &id)
{
    m_search->clear();
    for (int row = 0; row < m_groups->rowCount(); ++row) {
        const auto index = m_groups->index(row, 0);
        if (index.data(ConversationModel::ConversationIdRole).toString() == id) {
            m_list->setCurrentIndex(index);
            m_list->scrollTo(index);
            break;
        }
    }
}

void GroupDirectory::setMembers(const QString &id, const QVector<GroupMemberItem> &members)
{
    if (id != m_selected || !isVisible())
        return;
    m_retry->hide();
    m_memberTitle->setText(QStringLiteral("群成员（%1）").arg(members.size()));
    m_members->clear();
    for (const auto &person : members) {
        const auto name = person.nickname.isEmpty() ? person.username : person.nickname;
        auto *item = new QListWidgetItem(name, m_members);
        item->setData(Qt::UserRole, person.userId);
        const auto role = person.role == 2 ? QStringLiteral(" · 群主") : person.role == 1 ? QStringLiteral(" · 管理员") : QString();
        item->setToolTip((name + role + "  @" + person.username).toHtmlEscaped());
    }
}

void GroupDirectory::setMemberAvatar(const QString &id, const QString &path)
{
    if (isVisible())
        Avatar::updateList(m_members, id, path);
}

void GroupDirectory::membersFailed(const QString &id)
{
    if (id == m_selected) {
        m_memberTitle->setText(QStringLiteral("成员加载失败"));
        m_retry->show();
    }
}

void GroupDirectory::reset()
{
    m_selected.clear();
    m_search->clear();
    m_members->clear();
    m_photo->clear();
    m_name->clear();
    m_number->clear();
    m_details->setCurrentWidget(m_empty);
}
