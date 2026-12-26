#include "ui/ConversationDelegate.h"

#include "models/ConversationModel.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QPainter>

ConversationDelegate::ConversationDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

QSize ConversationDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(option.rect.width(), 64);
}

void ConversationDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                 const QModelIndex &index) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRect row = option.rect.adjusted(0, 1, 0, -1);
    if (option.state & QStyle::State_Selected) {
        painter->fillRect(row, QColor(QStringLiteral("#EAF1FB")));
    } else if (option.state & QStyle::State_MouseOver) {
        painter->fillRect(row, QColor(QStringLiteral("#F5F8FC")));
    }
    painter->setPen(QColor(QStringLiteral("#EEF1F4")));
    painter->drawLine(row.left() + 12, row.bottom(), row.right() - 12, row.bottom());

    const QString name = index.data(ConversationModel::PeerNameRole).toString();
    const QString preview = index.data(ConversationModel::PreviewRole).toString();
    const QString id = index.data(ConversationModel::ConversationIdRole).toString();
    const quint64 unread = index.data(ConversationModel::UnreadRole).toULongLong();
    const int type = index.data(ConversationModel::TypeRole).toInt();

    const QRect avatar(row.left() + 12, row.top() + 14, 36, 36);
    const int hue = static_cast<int>(qHash(id) % 360);
    painter->setPen(Qt::NoPen);
    painter->setBrush(QColor::fromHsv(hue, 70, 190));
    painter->drawEllipse(avatar);
    QFont avatarFont = option.font;
    avatarFont.setBold(true);
    painter->setFont(avatarFont);
    painter->setPen(Qt::white);
    painter->drawText(avatar, Qt::AlignCenter, name.left(1).toUpper());

    const int textLeft = avatar.right() + 10;
    const int rightReserve = 66;
    QFont nameFont = option.font;
    nameFont.setPointSizeF(nameFont.pointSizeF() + 0.5);
    nameFont.setBold(true);
    painter->setFont(nameFont);
    painter->setPen(QColor(QStringLiteral("#232B36")));
    const QString title = type == 2 ? QStringLiteral("%1（群）").arg(name) : name;
    painter->drawText(QRect(textLeft, row.top() + 8, row.width() - textLeft - rightReserve, 22),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(nameFont).elidedText(title, Qt::ElideRight, row.width() - textLeft - rightReserve));

    QFont metaFont = option.font;
    metaFont.setPointSizeF(qMax(7.5, metaFont.pointSizeF() - 1.0));
    painter->setFont(metaFont);
    painter->setPen(QColor(QStringLiteral("#7A8595")));
    const QDateTime time = index.data(ConversationModel::LastTimeRole).toDateTime().toLocalTime();
    const QString timeText = time.isValid()
        ? (time.date() == QDate::currentDate() ? time.toString(QStringLiteral("HH:mm"))
                                                : time.toString(QStringLiteral("MM-dd")))
        : QString();
    painter->drawText(QRect(row.right() - 62, row.top() + 8, 50, 20), Qt::AlignRight | Qt::AlignVCenter, timeText);
    painter->drawText(QRect(textLeft, row.top() + 32, row.width() - textLeft - 20, 20),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(metaFont).elidedText(preview, Qt::ElideRight, row.width() - textLeft - 20));

    if (unread > 0) {
        const QString count = unread > 99 ? QStringLiteral("99+") : QString::number(unread);
        const int width = qMax(18, QFontMetrics(metaFont).horizontalAdvance(count) + 10);
        const QRectF badge(row.right() - width - 10, row.bottom() - 25, width, 18);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(QStringLiteral("#C44545")));
        painter->drawRoundedRect(badge, 9, 9);
        painter->setPen(Qt::white);
        painter->drawText(badge, Qt::AlignCenter, count);
    }
    painter->restore();
}
