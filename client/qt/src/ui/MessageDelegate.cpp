#include "ui/MessageDelegate.h"

#include "models/MessageModel.h"
#include "ui/Avatar.h"
#include "protocol/Types.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QFileInfo>
#include <QImageReader>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QTextLayout>
#include <QtMath>

namespace {
constexpr int kHorizontalMargin = 32;
constexpr int kVerticalMargin = 7;
constexpr int kAvatarSize = 32;
constexpr int kAvatarGap = 10;
constexpr int kSeparatorHeight = 20;
constexpr int kBubblePadding = 10;
constexpr int kMetaHeight = 18;
constexpr int kMetaGap = 4;
constexpr int kActionHeight = 28;
constexpr int kActionWidth = 48;
constexpr int kAttachmentIconSize = 38;

QString stateText(MessageState state)
{
    switch (state) {
    case MessageState::Pending: return QStringLiteral("发送中");
    case MessageState::Accepted: return {};
    case MessageState::Delivered: return {};
    case MessageState::Read: return {};
    case MessageState::Failed: return QStringLiteral("发送失败，点击重试");
    case MessageState::Received: return {};
    }
    return {};
}

QString attachmentName(const QModelIndex &index)
{
    const QString name = index.data(MessageModel::FileNameRole).toString().trimmed();
    if (!name.isEmpty())
        return name;
    return index.data(MessageModel::KindRole).toInt() == static_cast<int>(MessageKind::Image)
        ? QStringLiteral("正在获取图片信息")
        : QStringLiteral("正在获取文件信息");
}

QString attachmentBadge(const QModelIndex &index)
{
    if (index.data(MessageModel::KindRole).toInt() == static_cast<int>(MessageKind::Image))
        return QStringLiteral("IMG");
    const QString name = attachmentName(index);
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    const QString suffix = dot >= 0 ? name.mid(dot + 1).toUpper() : QString();
    if (suffix == QStringLiteral("PDF"))
        return QStringLiteral("PDF");
    if (suffix == QStringLiteral("DOC") || suffix == QStringLiteral("DOCX"))
        return QStringLiteral("DOC");
    if (suffix == QStringLiteral("XLS") || suffix == QStringLiteral("XLSX"))
        return QStringLiteral("XLS");
    if (suffix == QStringLiteral("PPT") || suffix == QStringLiteral("PPTX"))
        return QStringLiteral("PPT");
    if (suffix == QStringLiteral("ZIP") || suffix == QStringLiteral("RAR")
        || suffix == QStringLiteral("7Z") || suffix == QStringLiteral("GZ"))
        return QStringLiteral("ZIP");
    if (suffix == QStringLiteral("TXT") || suffix == QStringLiteral("MD"))
        return QStringLiteral("TXT");
    return QStringLiteral("FILE");
}

QString formattedSize(qint64 bytes)
{
    if (bytes <= 0)
        return QStringLiteral("大小未知");
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KiB").arg(QString::number(bytes / 1024.0, 'f', 1));
    return QStringLiteral("%1 MiB").arg(QString::number(bytes / (1024.0 * 1024.0), 'f', 1));
}

qreal wrappedTextHeight(const QString &text, const QFont &font, int width)
{
    QTextLayout layout(text, font);
    QTextOption textOption;
    textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(textOption);
    layout.beginLayout();
    qreal height = 0;
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(qMax(1, width));
        height += line.height();
    }
    layout.endLayout();
    return height;
}

void drawWrappedText(QPainter *painter, const QRectF &rect, const QString &text, const QFont &font)
{
    QTextLayout layout(text, font);
    QTextOption textOption;
    textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(textOption);
    layout.beginLayout();
    qreal y = rect.top();
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(qMax(1, static_cast<int>(rect.width())));
        line.setPosition(QPointF(rect.left(), y));
        y += line.height();
    }
    layout.endLayout();
    layout.draw(painter, QPointF());
}
}

MessageDelegate::MessageDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void MessageDelegate::setCurrentUserId(const QString &userId)
{
    m_currentUserId = userId;
    if (m_currentUserId.isEmpty())
        return;
}

MessageLayout MessageDelegate::layoutFor(const QStyleOptionViewItem &option,
                                         const QModelIndex &index) const
{
    MessageLayout result;
    result.outgoing = index.data(MessageModel::SenderIdRole).toString() == m_currentUserId;
    const MessageKind kind = static_cast<MessageKind>(index.data(MessageModel::KindRole).toInt());
    result.attachment = kind == MessageKind::Image || kind == MessageKind::File;
    const bool showMeta = !stateText(static_cast<MessageState>(
        index.data(MessageModel::StateRole).toInt())).isEmpty();
    const int metaHeight = showMeta ? kMetaGap + kMetaHeight : 0;
    const int viewportWidth = option.rect.width() > 0 ? option.rect.width() : 640;
    const QDateTime createdAt = index.data(MessageModel::CreatedAtRole).toDateTime().toLocalTime();
    bool showSeparator = index.row() == 0 && createdAt.isValid();
    if (index.row() > 0 && createdAt.isValid()) {
        const QDateTime previous = index.model()->index(index.row() - 1, 0)
                                       .data(MessageModel::CreatedAtRole).toDateTime().toLocalTime();
        showSeparator = !previous.isValid() || previous.date() != createdAt.date()
            || previous.secsTo(createdAt) >= 300 || previous.secsTo(createdAt) < 0;
    }
    int contentTop = option.rect.top() + kVerticalMargin;
    const bool unread = m_firstUnread && index.data(MessageModel::SeqRole).toString().toULongLong() == m_firstUnread;
    if (showSeparator || unread) {
        const QDate today = QDate::currentDate();
        if (unread)
            result.separatorText = QStringLiteral("以下为新消息");
        else if (createdAt.date() == today)
            result.separatorText = QStringLiteral("今天 %1").arg(createdAt.toString(QStringLiteral("HH:mm")));
        else if (createdAt.date() == today.addDays(-1))
            result.separatorText = QStringLiteral("昨天 %1").arg(createdAt.toString(QStringLiteral("HH:mm")));
        else
            result.separatorText = createdAt.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        result.separator = QRectF(option.rect.left() + kHorizontalMargin,
                                  option.rect.top() + 4,
                                  viewportWidth - 2 * kHorizontalMargin,
                                  kSeparatorHeight);
        contentTop = static_cast<int>(result.separator.bottom()) + 12;
    }
    const int availableWidth = qMax(100, viewportWidth - 2 * kHorizontalMargin
                                             - kAvatarSize - kAvatarGap);
    const int maxBubbleWidth = qMax(104, qMin(availableWidth, qRound(availableWidth * 0.72)));
    if (!result.outgoing)
        result.senderName = m_names.value(index.data(MessageModel::SenderIdRole).toString());
    if (!result.senderName.isEmpty())
        result.sender = QRectF(option.rect.left() + kHorizontalMargin + kAvatarSize + kAvatarGap,
                               contentTop, availableWidth, 18);
    const int top = contentTop + (result.sender.isNull() ? 0 : 21);

    if (result.attachment && kind == MessageKind::Image) {
        QSize imageSize(240, 160);
        const QString thumbnailPath = index.data(MessageModel::ThumbnailPathRole).toString();
        QImageReader reader(thumbnailPath);
        if (!thumbnailPath.isEmpty() && reader.size().isValid())
            imageSize = reader.size();
        imageSize.scale(qMin(availableWidth, 280), 210, Qt::KeepAspectRatio);
        const int imageWidth = qMax(110, imageSize.width());
        const int imageHeight = qMax(90, imageSize.height());
        const qreal x = result.outgoing
            ? option.rect.right() - kHorizontalMargin - kAvatarSize - kAvatarGap - imageWidth
            : option.rect.left() + kHorizontalMargin + kAvatarSize + kAvatarGap;
        result.bubble = QRectF(x, top, imageWidth, imageHeight);
        result.thumbnail = result.bubble;
        result.avatar = result.outgoing
            ? QRectF(option.rect.right() - kHorizontalMargin - kAvatarSize, top + 1, kAvatarSize, kAvatarSize)
            : QRectF(option.rect.left() + kHorizontalMargin, contentTop + 1, kAvatarSize, kAvatarSize);
        const int progress = index.data(MessageModel::ProgressRole).toInt();
        if (progress >= 0 && progress < 100)
            result.progress = QRectF(result.bubble.left(), result.bubble.bottom() - 5,
                                     result.bubble.width(), 5);
        result.action = QRectF(result.bubble.right() - 66, result.bubble.bottom() - 32, 58, 24);
        if (showMeta)
            result.meta = QRectF(result.bubble.left(), result.bubble.bottom() + kMetaGap,
                                 result.bubble.width(), kMetaHeight);
        result.rowHeight = top - option.rect.top() + imageHeight + metaHeight + kVerticalMargin;
        return result;
    }

    if (result.attachment) {
        const int cardWidth = qMin(availableWidth, 310);
        const int progress = index.data(MessageModel::ProgressRole).toInt();
        const int progressHeight = progress >= 0 && progress < 100 ? 10 : 0;
        const int bubbleHeight = 60 + progressHeight;
        const qreal x = result.outgoing
            ? option.rect.right() - kHorizontalMargin - kAvatarSize - kAvatarGap - cardWidth
            : option.rect.left() + kHorizontalMargin + kAvatarSize + kAvatarGap;
        result.bubble = QRectF(x, top, cardWidth, bubbleHeight);
        result.avatar = result.outgoing
            ? QRectF(option.rect.right() - kHorizontalMargin - kAvatarSize, top + 1, kAvatarSize, kAvatarSize)
            : QRectF(option.rect.left() + kHorizontalMargin, contentTop + 1, kAvatarSize, kAvatarSize);
        result.icon = QRectF(x + kBubblePadding, top + 11, kAttachmentIconSize, kAttachmentIconSize);
        result.action = QRectF(result.bubble.right() - kBubblePadding - kActionWidth,
                               top + 16, kActionWidth, kActionHeight);
        const qreal left = result.icon.right() + 9;
        result.content = QRectF(left, top + kBubblePadding, result.action.left() - left - 8, 40);
        if (progressHeight)
            result.progress = QRectF(x + kBubblePadding, top + 56, cardWidth - 2 * kBubblePadding, 5);
        if (showMeta)
            result.meta = QRectF(result.bubble.left(), result.bubble.bottom() + kMetaGap,
                                 result.bubble.width(), kMetaHeight);
        result.rowHeight = top - option.rect.top() + bubbleHeight + metaHeight + kVerticalMargin;
        return result;
    }

    const QString text = index.data(MessageModel::TextRole).toString();
    const QFontMetrics metrics(option.font);
    const int maxContentWidth = qMax(40, maxBubbleWidth - 2 * kBubblePadding);
    const int preferredWidth = text.contains(QLatin1Char('\n'))
        ? maxContentWidth
        : metrics.horizontalAdvance(text);
    const int contentWidth = qBound(40, preferredWidth, maxContentWidth);
    const int textHeight = qMax(metrics.height(), qCeil(wrappedTextHeight(text, option.font, contentWidth)));
    const int bubbleWidth = qMin(maxBubbleWidth, contentWidth + 2 * kBubblePadding);
    const int bubbleHeight = textHeight + 2 * kBubblePadding;
    const qreal x = result.outgoing
        ? option.rect.right() - kHorizontalMargin - kAvatarSize - kAvatarGap - bubbleWidth
        : option.rect.left() + kHorizontalMargin + kAvatarSize + kAvatarGap;
    result.bubble = QRectF(x, top, bubbleWidth, bubbleHeight);
    result.avatar = result.outgoing
        ? QRectF(option.rect.right() - kHorizontalMargin - kAvatarSize, top + 1, kAvatarSize, kAvatarSize)
        : QRectF(option.rect.left() + kHorizontalMargin, contentTop + 1, kAvatarSize, kAvatarSize);
    result.content = QRectF(result.bubble.left() + kBubblePadding,
                            result.bubble.top() + kBubblePadding,
                            contentWidth, textHeight);
    if (showMeta)
        result.meta = QRectF(result.bubble.left(), result.bubble.bottom() + kMetaGap,
                             result.bubble.width(), kMetaHeight);
    result.rowHeight = top - option.rect.top() + bubbleHeight + metaHeight + kVerticalMargin;
    return result;
}

QSize MessageDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return QSize(option.rect.width(), layoutFor(option, index).rowHeight);
}

void MessageDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                            const QModelIndex &index) const
{
    const MessageLayout metrics = layoutFor(option, index);
    const MessageState state = static_cast<MessageState>(index.data(MessageModel::StateRole).toInt());
    const MessageKind kind = static_cast<MessageKind>(index.data(MessageModel::KindRole).toInt());
    const bool failed = state == MessageState::Failed;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    if (!metrics.separator.isNull()) {
        QFont separatorFont = option.font;
        separatorFont.setPixelSize(12);
        painter->setFont(separatorFont);
        painter->setPen(QColor(QStringLiteral("#566E64")));
        painter->drawText(metrics.separator, Qt::AlignCenter, metrics.separatorText);
        const int textWidth = QFontMetrics(separatorFont).horizontalAdvance(metrics.separatorText);
        const qreal lineY = metrics.separator.center().y();
        const qreal leftEnd = metrics.separator.center().x() - textWidth / 2.0 - 10;
        const qreal rightStart = metrics.separator.center().x() + textWidth / 2.0 + 10;
        painter->setPen(QColor(QStringLiteral("#E3E7EB")));
        if (leftEnd > metrics.separator.left())
            painter->drawLine(QPointF(qMax(metrics.separator.left(), leftEnd - 34), lineY), QPointF(leftEnd, lineY));
        if (rightStart < metrics.separator.right())
            painter->drawLine(QPointF(rightStart, lineY), QPointF(qMin(metrics.separator.right(), rightStart + 34), lineY));
    }

    Avatar::paint(*painter, metrics.avatar, index.data(MessageModel::AvatarPathRole).toString());
    if (!metrics.sender.isNull()) {
        QFont font = option.font;
        font.setPixelSize(12);
        painter->setFont(font);
        painter->setPen(QColor("#51685F"));
        painter->drawText(metrics.sender, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(font).elidedText(metrics.senderName, Qt::ElideRight, metrics.sender.width()));
    }

    QColor background = metrics.outgoing ? QColor(QStringLiteral("#DEEFE6"))
                                         : QColor(QStringLiteral("#FFFFFF"));
    QColor border = metrics.outgoing ? QColor(QStringLiteral("#CDE3D6"))
                                     : QColor(QStringLiteral("#DFE8E3"));
    if (failed) {
        background = QColor(QStringLiteral("#FFF3F3"));
        border = QColor(QStringLiteral("#D98686"));
    }
    if (!(metrics.attachment && kind == MessageKind::Image)) {
        QPainterPath path;
        path.addRoundedRect(metrics.bubble, 5, 5);
        painter->fillPath(path, metrics.attachment ? QColor(QStringLiteral("#FFFFFF")) : background);
        painter->setPen(QPen(border, 1));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(path);
    }

    if (metrics.attachment) {
        if (kind == MessageKind::Image) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(QStringLiteral("#F1F4F7")));
            painter->drawRoundedRect(metrics.thumbnail, 5, 5);
            const QString thumbnailPath = index.data(MessageModel::ThumbnailPathRole).toString();
            if (!thumbnailPath.isEmpty() && QFileInfo::exists(thumbnailPath)) {
                const QPixmap thumbnail(thumbnailPath);
                if (!thumbnail.isNull()) {
                    const QSize target = thumbnail.size().scaled(metrics.thumbnail.size().toSize(),
                                                                 Qt::KeepAspectRatio);
                    const QRectF targetRect(metrics.thumbnail.center().x() - target.width() / 2.0,
                                            metrics.thumbnail.center().y() - target.height() / 2.0,
                                            target.width(), target.height());
                    painter->drawPixmap(targetRect, thumbnail, thumbnail.rect());
                }
            } else {
                painter->setPen(QColor(QStringLiteral("#566E64")));
                painter->drawText(metrics.thumbnail, Qt::AlignCenter, QStringLiteral("图片预览加载中"));
            }
        } else {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(QStringLiteral("#E6F2EC")));
            painter->drawRoundedRect(metrics.icon, 4, 4);
            QFont badgeFont = option.font;
            badgeFont.setBold(true);
            badgeFont.setPixelSize(12);
            painter->setFont(badgeFont);
            painter->setPen(QColor(QStringLiteral("#166B54")));
            painter->drawText(metrics.icon, Qt::AlignCenter, attachmentBadge(index));
        }

        QFont nameFont = option.font;
        nameFont.setBold(true);
        painter->setFont(nameFont);
        painter->setPen(QColor(QStringLiteral("#1E302D")));
        const QString name = attachmentName(index);
        const QRectF nameRect(metrics.content.left(), metrics.content.top(),
                              metrics.content.width(), 22);
        painter->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(nameFont).elidedText(name, Qt::ElideMiddle,
                                                            static_cast<int>(nameRect.width())));

        QFont detailFont = option.font;
        detailFont.setPixelSize(12);
        painter->setFont(detailFont);
        painter->setPen(QColor(QStringLiteral("#566E64")));
        const QRectF detailRect(metrics.content.left(), metrics.content.top() + 22,
                                metrics.content.width(), 18);
        const int progress = index.data(MessageModel::ProgressRole).toInt();
        const TransferDirection direction = static_cast<TransferDirection>(
            index.data(MessageModel::TransferDirectionRole).toInt());
        QString detail = formattedSize(index.data(MessageModel::FileSizeRole).toLongLong());
        if (progress >= 0 && progress < 100)
            detail += QStringLiteral(" · %1 %2%").arg(
                direction == TransferDirection::Upload ? QStringLiteral("上传中")
                                                       : QStringLiteral("下载中")).arg(progress);
        else if (!index.data(MessageModel::LocalPathRole).toString().isEmpty())
            detail += QStringLiteral(" · 已保存到本机");
        painter->drawText(detailRect, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(detailFont).elidedText(detail, Qt::ElideRight,
                                                              static_cast<int>(detailRect.width())));

        if (!metrics.progress.isNull()) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(QStringLiteral("#D8E1EC")));
            painter->drawRoundedRect(metrics.progress, 3, 3);
            painter->setBrush(QColor(QStringLiteral("#166B54")));
            const qreal ratio = qBound(0, progress, 100) / 100.0;
            painter->drawRoundedRect(QRectF(metrics.progress.left(), metrics.progress.top(),
                                            metrics.progress.width() * ratio, metrics.progress.height()),
                                     3, 3);
        }

        const bool transferring = progress >= 0 && progress < 100;
        if (kind == MessageKind::File || transferring || (option.state & QStyle::State_MouseOver)) {
            painter->setPen(QColor("#D7E5DE"));
            painter->setBrush(QColor(255, 255, 255, kind == MessageKind::Image ? 220 : 255));
            painter->drawRoundedRect(metrics.action, 3, 3);
            painter->setPen(QColor(QStringLiteral("#166B54")));
            const QString actionText = transferring ? QStringLiteral("取消")
                : kind == MessageKind::Image
                    ? (index.data(MessageModel::LocalPathRole).toString().isEmpty()
                           ? QStringLiteral("下载") : QStringLiteral("另存为"))
                : index.data(MessageModel::LocalPathRole).toString().isEmpty()
                    ? (state == MessageState::Failed && index.data(MessageModel::AttachmentIdRole).toString().isEmpty()
                           ? QStringLiteral("重试") : QStringLiteral("下载"))
                    : QStringLiteral("打开");
            painter->drawText(metrics.action, Qt::AlignCenter, actionText);
        }
    } else {
        painter->setPen(QColor(QStringLiteral("#1E302D")));
        painter->setFont(option.font);
        drawWrappedText(painter, metrics.content,
                        index.data(MessageModel::TextRole).toString(), option.font);
    }

    const QString stateLabel = stateText(state);
    if (!metrics.meta.isNull() && !stateLabel.isEmpty()) {
        QFont metaFont = option.font;
        metaFont.setPixelSize(12);
        painter->setFont(metaFont);
        painter->setPen(failed ? QColor(QStringLiteral("#B33A3A"))
                               : QColor(QStringLiteral("#566E64")));
        painter->drawText(metrics.meta,
                          metrics.outgoing ? Qt::AlignRight | Qt::AlignVCenter
                                           : Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(metaFont).elidedText(stateLabel, Qt::ElideRight,
                                                            static_cast<int>(metrics.meta.width())));
    }
    painter->restore();
}

bool MessageDelegate::editorEvent(QEvent *event, QAbstractItemModel *,
                                  const QStyleOptionViewItem &option,
                                  const QModelIndex &index)
{
    if (event->type() != QEvent::MouseButtonRelease)
        return false;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() != Qt::LeftButton)
        return false;
    const MessageLayout metrics = layoutFor(option, index);
    const MessageState state = static_cast<MessageState>(index.data(MessageModel::StateRole).toInt());
    const int progress = index.data(MessageModel::ProgressRole).toInt();
    if (metrics.attachment && progress >= 0 && progress < 100
        && metrics.action.contains(mouse->position())) {
        emit transferCancelRequested(index);
        return true;
    }
    if (metrics.attachment && metrics.action.contains(mouse->position())) {
        if (state == MessageState::Failed
            && index.data(MessageModel::AttachmentIdRole).toString().isEmpty()) {
            emit retryRequested(index);
            return true;
        }
        emit attachmentRequested(index);
        return true;
    }
    if (metrics.thumbnail.contains(mouse->position())
        && !index.data(MessageModel::ThumbnailPathRole).toString().isEmpty()) {
        emit imagePreviewRequested(index);
        return true;
    }
    if (state == MessageState::Failed && metrics.bubble.contains(mouse->position())) {
        emit retryRequested(index);
        return true;
    }
    return false;
}
