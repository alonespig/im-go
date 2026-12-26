#include "ui/ConversationDelegate.h"

#include "models/ConversationModel.h"

#include <QDateTime>
#include <QFileInfo>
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

    const QRect avatar(row.left() + 12, row.top() + 14, 36, 36);
    const QString avatarPath = index.data(ConversationModel::AvatarPathRole).toString();
    const QPixmap avatarPixmap = avatarPath.isEmpty() ? QPixmap() : QPixmap(avatarPath);
    if (!avatarPixmap.isNull()) {
        QPainterPath clip;
        clip.addRoundedRect(avatar, 4, 4);
        painter->save();
        painter->setClipPath(clip);
        painter->drawPixmap(avatar, avatarPixmap.scaled(avatar.size(), Qt::KeepAspectRatioByExpanding,
                                                       Qt::SmoothTransformation));
        painter->restore();
    } else {
        const int hue = static_cast<int>(qHash(id) % 360);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor::fromHsv(hue, 70, 190));
        painter->drawRoundedRect(avatar, 4, 4);
        QFont avatarFont = option.font;
        avatarFont.setBold(true);
        painter->setFont(avatarFont);
        painter->setPen(Qt::white);
        painter->drawText(avatar, Qt::AlignCenter, name.left(1).toUpper());
    }

    const int textLeft = avatar.right() + 11;
    const int right = row.right() - 12;
    const QDateTime time = index.data(ConversationModel::LastTimeRole).toDateTime();
    const QString timeText = displayTime(time);
    QFont metaFont = option.font;
    metaFont.setPointSizeF(qMax(7.5, metaFont.pointSizeF() - 1.0));
    const QFontMetrics metaMetrics(metaFont);
    const int timeWidth = qMax(36, metaMetrics.horizontalAdvance(timeText));
    const QRect timeRect(right - timeWidth, row.top() + 8, timeWidth, 22);

    QFont nameFont = option.font;
    if (nameFont.pointSizeF() > 0)
        nameFont.setPointSizeF(nameFont.pointSizeF() + 0.5);
    else
        nameFont.setPixelSize(15);
    nameFont.setBold(true);
    painter->setFont(nameFont);
    painter->setPen(QColor(QStringLiteral("#232B36")));
    const int titleWidth = qMax(0, timeRect.left() - 8 - textLeft);
    painter->drawText(QRect(textLeft, row.top() + 8, titleWidth, 22),
                      Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(nameFont).elidedText(name, Qt::ElideRight, titleWidth));

    painter->setFont(metaFont);
    painter->setPen(QColor(QStringLiteral("#7A8595")));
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
        painter->setBrush(QColor(QStringLiteral("#C44545")));
        painter->drawRoundedRect(badge, 9, 9);
        painter->setPen(Qt::white);
        painter->drawText(badge, Qt::AlignCenter, count);
    }
    painter->restore();
}
