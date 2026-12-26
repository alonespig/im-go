#pragma once

#include <QStyledItemDelegate>

class MessageDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    explicit MessageDelegate(QObject *parent = nullptr);

    void setCurrentUserId(const QString &userId);
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option, const QModelIndex &index) override;

signals:
    void attachmentRequested(const QModelIndex &index);
    void retryRequested(const QModelIndex &index);

private:
    QRectF bubbleRect(const QStyleOptionViewItem &option, const QModelIndex &index) const;
    QRectF actionRect(const QStyleOptionViewItem &option, const QModelIndex &index) const;
    int layoutHeight(const QStyleOptionViewItem &option, const QModelIndex &index) const;

    QString m_currentUserId;
};
