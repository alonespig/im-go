#pragma once

#include <QSortFilterProxyModel>

// ConversationFilterModel 按会话名称与当前本地摘要过滤，不查询服务器历史正文。
class ConversationFilterModel final : public QSortFilterProxyModel {
public:
    explicit ConversationFilterModel(QObject *parent = nullptr);
    void setFilterText(const QString &text);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    QString m_filterText;
};
