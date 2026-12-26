#include "ui/ConversationDelegate.h"

#include "models/ConversationModel.h"
#include "ui/Avatar.h"
#include "ui/Theme.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace {
QString displayTime(const QDateTime &time)
{
    if (!time.isValid())
        return {};
    const QDate localDate = time.toLocalTime().date();
    const QDate today = QDate::currentDate();
    if (localDate == today)
        return time.toLocalTime().toString(QStringLiteral("HH:mm"));
    if (localDate == today.addDays(-1))
        return QStringLiteral("昨天");
    if (localDate.year() == today.year())
        return QLocale().toString(localDate, QStringLiteral("MM-dd"));
    return QLocale().toString(localDate, QStringLiteral("yyyy-MM-dd"));
}
}

ConversationDelegate::ConversationDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

QSize ConversationDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const
{
    return QSize(option.rect.width(), 67);
}

void ConversationDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                                 const QModelIndex &index) const
{
    painter->save();
    painter->setClipRect(option.rect, Qt::IntersectClip);
    painter->setRenderHint(QPainter::Antialiasing, true);
    const QRect row = option.rect.adjusted(8, 0, -8, -1);
    const bool selected = option.state & QStyle::State_Selected;
    if (selected || (option.state & QStyle::State_MouseOver)) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(selected ? Theme::selection : Theme::hover);
        painter->drawRoundedRect(row, 4, 4);
        if (selected) {
            painter->setBrush(Theme::accent);
            painter->drawRoundedRect(QRect(row.left(), row.top() + 19, 3, 28), 1.5, 1.5);
        }
    }
    const QString name = index.data(ConversationModel::PeerNameRole).toString();
    const QString preview = index.data(ConversationModel::PreviewRole).toString();
    const quint64 unread = index.data(ConversationModel::UnreadRole).toULongLong();

    const QRect avatar(row.left() + 11, row.top() + 12, 42, 42);
    const QPixmap image = index.data(ConversationModel::TypeRole).toInt() == 2
        ? Avatar::groupPixmap(avatar.width(), index.data(ConversationModel::GroupAvatarPathsRole).toStringList())
        : Avatar::pixmap(avatar.width(), index.data(ConversationModel::AvatarPathRole).toString());
    if (!image.isNull())
        painter->drawPixmap(avatar.topLeft(), image);
    const int textLeft = image.isNull() ? avatar.left() + 3 : avatar.right() + 11;
    const int right = row.right() - 12;
    const QDateTime time = index.data(ConversationModel::LastTimeRole).toDateTime();
    const QString timeText = displayTime(time);
    QFont metaFont = option.font;
    metaFont.setPixelSize(12);
    const QFontMetrics metaMetrics(metaFont);
    const int timeWidth = qMax(36, metaMetrics.horizontalAdvance(timeText));
    const QRect timeRect(right - timeWidth, row.top() + 10, timeWidth, 22);

    QFont nameFont = option.font;
    nameFont.setPixelSize(15);
    nameFont.setWeight(QFont::DemiBold);
    painter->setFont(nameFont);
    painter->setPen(Theme::text);
    const int titleWidth = qMax(0, timeRect.left() - 8 - textLeft);
    painter->drawText(QRect(textLeft, row.top() + 10, titleWidth, 22),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(nameFont).elidedText(name, Qt::ElideRight, titleWidth));

    painter->setFont(metaFont);
    painter->setPen(Theme::secondary);
    painter->drawText(timeRect, Qt::AlignRight | Qt::AlignVCenter, timeText);

    int pendingLeft = right;
    QRectF badge;
    if (unread > 0) {
        const QString count = unread > 99 ? QStringLiteral("99+") : QString::number(unread);
        const int width = qMax(18, metaMetrics.horizontalAdvance(count) + 10);
        badge = QRectF(right - width, row.top() + 34, width, 18);
        pendingLeft = static_cast<int>(badge.left()) - 8;
    }
    const QRect previewRect(textLeft, row.top() + 33, qMax(0, pendingLeft - textLeft), 20);
    painter->drawText(previewRect, Qt::AlignLeft | Qt::AlignVCenter,
                      metaMetrics.elidedText(preview, Qt::ElideRight, previewRect.width()));

    if (unread > 0) {
        const QString count = unread > 99 ? QStringLiteral("99+") : QString::number(unread);
        painter->setPen(Qt::NoPen);
        painter->setBrush(Theme::unread);
        painter->drawRoundedRect(badge, 9, 9);
        painter->setPen(Qt::white);
        painter->drawText(badge, Qt::AlignCenter, count);
    }
    painter->restore();
}
