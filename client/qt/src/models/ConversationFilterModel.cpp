#include "models/ConversationFilterModel.h"

#include "models/ConversationModel.h"

ConversationFilterModel::ConversationFilterModel(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setDynamicSortFilter(true);
}

bool ConversationFilterModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    if (m_filterText.trimmed().isEmpty())
        return true;
    const QModelIndex index = sourceModel() ? sourceModel()->index(sourceRow, 0, sourceParent) : QModelIndex();
    if (!index.isValid())
        return false;
    const QString title = index.data(ConversationModel::PeerNameRole).toString();
    const QString preview = index.data(ConversationModel::PreviewRole).toString();
    return title.contains(m_filterText, Qt::CaseInsensitive)
        || preview.contains(m_filterText, Qt::CaseInsensitive);
}

void ConversationFilterModel::setFilterText(const QString &text)
{
    if (m_filterText == text)
        return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    m_filterText = text;
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    m_filterText = text;
    invalidateFilter();
#endif
}
