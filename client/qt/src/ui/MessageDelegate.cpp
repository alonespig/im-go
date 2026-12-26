#include "ui/MessageDelegate.h"

#include "models/MessageModel.h"
#include "protocol/Types.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QtMath>

namespace {
constexpr int kHorizontalMargin = 16;
constexpr int kVerticalMargin = 7;
constexpr int kBubblePadding = 10;
constexpr int kMetaHeight = 18;
constexpr int kMetaGap = 4;
constexpr int kActionHeight = 28;
constexpr int kActionWidth = 72;
constexpr int kAttachmentIconSize = 38;
constexpr int kAttachmentContentGap = 4;

QString stateText(MessageState state)
{
    switch (state) {
    case MessageState::Pending: return QStringLiteral("发送中");
    case MessageState::Accepted: return QStringLiteral("已发送");
    case MessageState::Delivered: return QStringLiteral("已送达");
    case MessageState::Read: return QStringLiteral("已读");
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
    const int viewportWidth = option.rect.width() > 0 ? option.rect.width() : 640;
    const int availableWidth = qMax(120, viewportWidth - 2 * kHorizontalMargin);
    const int maxBubbleWidth = qMax(104, qMin(availableWidth, qRound(availableWidth * 0.72)));
    const int top = option.rect.top() + kVerticalMargin;

    if (result.attachment) {
        const int cardWidth = qMax(qMin(196, availableWidth), qMin(300, maxBubbleWidth + 36));
        const int innerWidth = qMax(72, cardWidth - 2 * kBubblePadding);
        const int firstRowHeight = qMax(kAttachmentIconSize, 40);
        const int progress = index.data(MessageModel::ProgressRole).toInt();
        const int progressHeight = progress >= 0 && progress < 100 ? 12 : 0;
        const int bubbleHeight = kBubblePadding + firstRowHeight + kAttachmentContentGap
            + progressHeight + kAttachmentContentGap + kActionHeight + kBubblePadding;
        const qreal x = result.outgoing
            ? option.rect.right() - kHorizontalMargin - cardWidth
            : option.rect.left() + kHorizontalMargin;
        result.bubble = QRectF(x, top, cardWidth, bubbleHeight);
        result.icon = QRectF(result.bubble.left() + kBubblePadding,
                             result.bubble.top() + kBubblePadding,
                             kAttachmentIconSize, kAttachmentIconSize);
        const int infoLeft = static_cast<int>(result.icon.right()) + 9;
        const int infoWidth = qMax(24, static_cast<int>(result.bubble.right()) - kBubblePadding - infoLeft);
        result.content = QRectF(infoLeft, result.bubble.top() + kBubblePadding, infoWidth, firstRowHeight);
        qreal cursor = result.icon.bottom() + kAttachmentContentGap;
        if (progressHeight > 0) {
            result.progress = QRectF(result.bubble.left() + kBubblePadding, cursor,
                                     innerWidth, 6);
            cursor += progressHeight;
        }
        result.action = QRectF(result.bubble.right() - kBubblePadding - kActionWidth,
                               result.bubble.bottom() - kBubblePadding - kActionHeight,
                               kActionWidth, kActionHeight);
        result.meta = QRectF(result.bubble.left(), result.bubble.bottom() + kMetaGap,
                             result.bubble.width(), kMetaHeight);
        result.rowHeight = 2 * kVerticalMargin + bubbleHeight + kMetaGap + kMetaHeight;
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
        ? option.rect.right() - kHorizontalMargin - bubbleWidth
        : option.rect.left() + kHorizontalMargin;
    result.bubble = QRectF(x, top, bubbleWidth, bubbleHeight);
    result.content = QRectF(result.bubble.left() + kBubblePadding,
                            result.bubble.top() + kBubblePadding,
                            contentWidth, textHeight);
    result.meta = QRectF(result.bubble.left(), result.bubble.bottom() + kMetaGap,
                         result.bubble.width(), kMetaHeight);
    result.rowHeight = 2 * kVerticalMargin + bubbleHeight + kMetaGap + kMetaHeight;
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
    QColor background = metrics.outgoing ? QColor(QStringLiteral("#DCEBFA"))
                                         : QColor(QStringLiteral("#FFFFFF"));
    QColor border = metrics.outgoing ? QColor(QStringLiteral("#C5D8EF"))
                                     : QColor(QStringLiteral("#E0E5EB"));
    if (failed) {
        background = QColor(QStringLiteral("#FFF3F3"));
        border = QColor(QStringLiteral("#D98686"));
    }
    QPainterPath path;
    path.addRoundedRect(metrics.bubble, 6, 6);
    painter->fillPath(path, background);
    painter->setPen(QPen(border, 1));
    painter->drawPath(path);

    if (metrics.attachment) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(QStringLiteral("#EAF1FB")));
        painter->drawRoundedRect(metrics.icon, 4, 4);
        QFont badgeFont = option.font;
        badgeFont.setBold(true);
        badgeFont.setPointSizeF(qMax(7.5, badgeFont.pointSizeF() - 1.0));
        painter->setFont(badgeFont);
        painter->setPen(QColor(QStringLiteral("#3568B8")));
        painter->drawText(metrics.icon, Qt::AlignCenter, attachmentBadge(index));

        QFont nameFont = option.font;
        nameFont.setBold(true);
        painter->setFont(nameFont);
        painter->setPen(QColor(QStringLiteral("#232B36")));
        const QString name = attachmentName(index);
        const QRectF nameRect(metrics.content.left(), metrics.content.top(),
                              metrics.content.width(), 22);
        painter->drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(nameFont).elidedText(name, Qt::ElideMiddle,
                                                            static_cast<int>(nameRect.width())));

        QFont detailFont = option.font;
        detailFont.setPointSizeF(qMax(7.5, detailFont.pointSizeF() - 1.0));
        painter->setFont(detailFont);
        painter->setPen(QColor(QStringLiteral("#687386")));
        const QRectF detailRect(metrics.content.left(), metrics.content.top() + 22,
                                metrics.content.width(), 18);
        const int progress = index.data(MessageModel::ProgressRole).toInt();
        QString detail = formattedSize(index.data(MessageModel::FileSizeRole).toLongLong());
        if (progress >= 0 && progress < 100)
            detail += QStringLiteral(" · 上传中 %1%").arg(progress);
        else if (!index.data(MessageModel::LocalPathRole).toString().isEmpty())
            detail += QStringLiteral(" · 已保存到本机");
        painter->drawText(detailRect, Qt::AlignLeft | Qt::AlignVCenter,
                          QFontMetrics(detailFont).elidedText(detail, Qt::ElideRight,
                                                              static_cast<int>(detailRect.width())));

        if (!metrics.progress.isNull()) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(QColor(QStringLiteral("#D8E1EC")));
            painter->drawRoundedRect(metrics.progress, 3, 3);
            painter->setBrush(QColor(QStringLiteral("#3568B8")));
            const qreal ratio = qBound(0, progress, 100) / 100.0;
            painter->drawRoundedRect(QRectF(metrics.progress.left(), metrics.progress.top(),
                                            metrics.progress.width() * ratio, metrics.progress.height()),
                                     3, 3);
        }

        painter->setPen(QPen(QColor(QStringLiteral("#B8CCE4")), 1));
        painter->setBrush(QColor(QStringLiteral("#F5F8FC")));
        painter->drawRoundedRect(metrics.action, 3, 3);
        painter->setPen(QColor(QStringLiteral("#2D5BA3")));
        painter->drawText(metrics.action, Qt::AlignCenter,
                          index.data(MessageModel::LocalPathRole).toString().isEmpty()
                              ? QStringLiteral("下载") : QStringLiteral("打开"));
    } else {
        painter->setPen(QColor(QStringLiteral("#232B36")));
        painter->setFont(option.font);
        drawWrappedText(painter, metrics.content,
                        index.data(MessageModel::TextRole).toString(), option.font);
    }

    const QString time = index.data(MessageModel::CreatedAtRole).toDateTime()
                             .toLocalTime().toString(QStringLiteral("HH:mm"));
    const QString stateLabel = stateText(state);
    const QString meta = stateLabel.isEmpty()
        ? time
        : QStringLiteral("%1  %2").arg(time, stateLabel);
    QFont metaFont = option.font;
    metaFont.setPointSizeF(qMax(7.5, metaFont.pointSizeF() - 1.0));
    painter->setFont(metaFont);
    painter->setPen(failed ? QColor(QStringLiteral("#B33A3A"))
                           : QColor(QStringLiteral("#687386")));
    painter->drawText(metrics.meta,
                      metrics.outgoing ? Qt::AlignRight | Qt::AlignVCenter
                                       : Qt::AlignLeft | Qt::AlignVCenter,
                      QFontMetrics(metaFont).elidedText(meta, Qt::ElideRight,
                                                        static_cast<int>(metrics.meta.width())));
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
    if (metrics.attachment && metrics.action.contains(mouse->position())) {
        emit attachmentRequested(index);
        return true;
    }
    if (state == MessageState::Failed && metrics.bubble.contains(mouse->position())) {
        emit retryRequested(index);
        return true;
    }
    return false;
}
