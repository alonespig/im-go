#pragma once

#include <QRectF>
#include <QString>
#include <QStyledItemDelegate>

struct MessageLayout {
    QRectF bubble;
    QRectF content;
    QRectF icon;
    QRectF thumbnail;
    QRectF avatar;
    QRectF action;
    QRectF progress;
    QRectF meta;
    QRectF separator;
    QString separatorText;
    bool outgoing = false;
    bool attachment = false;
    int rowHeight = 0;
};

class MessageDelegate final : public QStyledItemDelegate {
    Q_OBJECT

public:
    explicit MessageDelegate(QObject *parent = nullptr);

    void setCurrentUserId(const QString &userId);
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    bool editorEvent(QEvent *event, QAbstractItemModel *model,
                     const QStyleOptionViewItem &option, const QModelIndex &index) override;
    MessageLayout layoutFor(const QStyleOptionViewItem &option, const QModelIndex &index) const;

signals:
    void attachmentRequested(const QModelIndex &index);
    void imagePreviewRequested(const QModelIndex &index);
    void retryRequested(const QModelIndex &index);
    void transferCancelRequested(const QModelIndex &index);

private:
    QString m_currentUserId;
};
