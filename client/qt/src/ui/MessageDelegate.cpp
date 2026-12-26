#include "ui/MessageDelegate.h"

#include "models/MessageModel.h"
#include "protocol/Types.h"

#include <QDateTime>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>

namespace {
constexpr int kHorizontalMargin = 16;
constexpr int kVerticalMargin = 7;
constexpr int kBubblePadding = 10;
constexpr int kMetaHeight = 18;
constexpr int kActionHeight = 28;

QString stateText(MessageState state)
{
    switch (state) {
    case MessageState::Pending: return QStringLiteral("发送中…");
    case MessageState::Accepted: return QStringLiteral("已发送");
    case MessageState::Delivered: return QStringLiteral("已送达");
    case MessageState::Failed: return QStringLiteral("发送失败，点击重试");
    case MessageState::Received: return {};
    }
    return {};
}
}

MessageDelegate::MessageDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void MessageDelegate::setCurrentUserId(const QString &userId)
{
    m_currentUserId = userId;
}

QRectF MessageDelegate::bubbleRect(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const bool outgoing = index.data(MessageModel::SenderIdRole).toString() == m_currentUserId;
    const int available = qMax(260, option.rect.width() - 2 * kHorizontalMargin);
    const int maxBubble = qMax(220, static_cast<int>(available * 0.72));
    const QString text = index.data(MessageModel::TextRole).toString();
    const QFontMetrics metrics(option.font);
    const int preferredTextWidth = text.contains(QLatin1Char('\n'))
        ? maxBubble - 2 * kBubblePadding
        : metrics.horizontalAdvance(text);
    const int contentWidth = qBound(72, preferredTextWidth, maxBubble - 2 * kBubblePadding);
    int height = layoutHeight(option, index) - 2 * kVerticalMargin;
    if (index.data(MessageModel::KindRole).toInt() != static_cast<int>(MessageKind::Text))
        height = qMax(height, kBubblePadding * 2 + kActionHeight);
    const int width = contentWidth + 2 * kBubblePadding;
    const qreal x = outgoing ? option.rect.right() - kHorizontalMargin - width : option.rect.left() + kHorizontalMargin;
    return QRectF(x, option.rect.top() + kVerticalMargin, width, height);
}

QRectF MessageDelegate::actionRect(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const QRectF bubble = bubbleRect(option, index);
    const int width = 74;
    return QRectF(bubble.left() + kBubblePadding,
                  bubble.top() + kBubblePadding + 18,
                  qMin(width, static_cast<int>(bubble.width()) - 2 * kBubblePadding),
                  kActionHeight - 2);
}

int MessageDelegate::layoutHeight(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    const bool outgoing = index.data(MessageModel::SenderIdRole).toString() == m_currentUserId;
    const int available = qMax(260, option.rect.width() - 2 * kHorizontalMargin);
    const int maxBubble = qMax(220, static_cast<int>(available * 0.72));
    const QString text = index.data(MessageModel::TextRole).toString();
    QTextLayout layout(text, option.font);
    QTextOption textOption;
    textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(textOption);
    layout.beginLayout();
    qreal height = 0;
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid())
            break;
        line.setLineWidth(maxBubble - 2 * kBubblePadding);
        height += line.height();
    }
    layout.endLayout();
    const int contentHeight = qMax(18, static_cast<int>(height) + 2 * kBubblePadding);
    const int kind = index.data(MessageModel::KindRole).toInt();
    const int extra = kind == static_cast<int>(MessageKind::Text) ? 0 : 22;
    const int progress = index.data(MessageModel::ProgressRole).toInt();
    const int progressHeight = progress >= 0 && progress < 100 ? 10 : 0;
    const MessageState state = static_cast<MessageState>(index.data(MessageModel::StateRole).toInt());
    const bool showMeta = outgoing || kind != static_cast<int>(MessageKind::Text);
    Q_UNUSED(showMeta)
    return 2 * kVerticalMargin + contentHeight + extra + progressHeight + kMetaHeight;
}

QSize MessageDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    return QSize(option.rect.width(), layoutHeight(option, index));
}

void MessageDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const bool outgoing = index.data(MessageModel::SenderIdRole).toString() == m_currentUserId;
    const MessageState state = static_cast<MessageState>(index.data(MessageModel::StateRole).toInt());
    const MessageKind kind = static_cast<MessageKind>(index.data(MessageModel::KindRole).toInt());
    const QRectF bubble = bubbleRect(option, index);

    QColor background = outgoing ? QColor(QStringLiteral("#D7E7FA")) : QColor(QStringLiteral("#FFFFFF"));
    QColor border = outgoing ? QColor(QStringLiteral("#B7D0EE")) : QColor(QStringLiteral("#DCE2E9"));
    if (state == MessageState::Failed) {
        background = QColor(QStringLiteral("#FDECEC"));
        border = QColor(QStringLiteral("#DE9A9A"));
    }
    QPainterPath path;
    path.addRoundedRect(bubble, 5, 5);
    painter->fillPath(path, background);
    painter->setPen(QPen(border, 1));
    painter->drawPath(path);

    QString text = index.data(MessageModel::TextRole).toString();
    if (kind == MessageKind::File)
        text = index.data(MessageModel::FileNameRole).toString().isEmpty()
            ? QStringLiteral("文件附件 #%1").arg(index.data(MessageModel::AttachmentIdRole).toString())
            : index.data(MessageModel::FileNameRole).toString();
    else if (kind == MessageKind::Image)
        text = index.data(MessageModel::FileNameRole).toString().isEmpty()
            ? QStringLiteral("图片附件 #%1").arg(index.data(MessageModel::AttachmentIdRole).toString())
            : index.data(MessageModel::FileNameRole).toString();

    const int textWidth = qMax(40, static_cast<int>(bubble.width()) - 2 * kBubblePadding);
    QRectF textRect(bubble.left() + kBubblePadding, bubble.top() + kBubblePadding, textWidth, bubble.height());
    painter->setPen(QColor(QStringLiteral("#232B36")));
    painter->setFont(option.font);
    painter->drawText(textRect, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text);

    qreal contentBottom = bubble.top() + kBubblePadding + 20;
    if (kind != MessageKind::Text) {
        const QRectF action = actionRect(option, index);
        painter->setPen(QPen(QColor(QStringLiteral("#9DB6D0"))));
        painter->setBrush(QColor(QStringLiteral("#F2F7FD")));
        painter->drawRoundedRect(action, 3, 3);
        painter->setPen(QColor(QStringLiteral("#3568B8")));
        painter->drawText(action, Qt::AlignCenter,
                          kind == MessageKind::Image ? QStringLiteral("打开/下载") : QStringLiteral("下载"));
        contentBottom = action.bottom();
    } else {
        QTextLayout layout(text, option.font);
        QTextOption textOption;
        textOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(textOption);
        layout.beginLayout();
        qreal y = 0;
        for (;;) {
            QTextLine line = layout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(textWidth);
            line.setPosition(QPointF(0, y));
            y += line.height();
        }
        layout.endLayout();
        contentBottom = bubble.top() + kBubblePadding + y;
    }

    const int progress = index.data(MessageModel::ProgressRole).toInt();
    if (progress >= 0 && progress < 100) {
        const QRectF bar(bubble.left() + kBubblePadding, contentBottom + 2, bubble.width() - 2 * kBubblePadding, 4);
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor(QStringLiteral("#DDE5EE")));
        painter->drawRoundedRect(bar, 2, 2);
        painter->setBrush(QColor(QStringLiteral("#3568B8")));
        painter->drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width() * progress / 100.0, bar.height()), 2, 2);
        contentBottom += 8;
    }

    const QString meta = QStringLiteral("%1  %2")
        .arg(index.data(MessageModel::CreatedAtRole).toDateTime().toLocalTime().toString(QStringLiteral("HH:mm")),
             outgoing ? stateText(state) : stateText(state));
    QFont metaFont = option.font;
    metaFont.setPointSizeF(qMax(7.5, metaFont.pointSizeF() - 1.0));
    painter->setFont(metaFont);
    painter->setPen(state == MessageState::Failed ? QColor(QStringLiteral("#B33A3A"))
                                                  : QColor(QStringLiteral("#687386")));
    const int metaWidth = QFontMetrics(metaFont).horizontalAdvance(meta);
    const qreal metaX = outgoing ? bubble.right() - metaWidth : bubble.left();
    painter->drawText(QPointF(metaX, qMin(bubble.bottom() + 14, contentBottom + 16)), meta);
    painter->restore();
}

bool MessageDelegate::editorEvent(QEvent *event, QAbstractItemModel *, const QStyleOptionViewItem &option,
                                  const QModelIndex &index)
{
    if (event->type() != QEvent::MouseButtonRelease)
        return false;
    const auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() != Qt::LeftButton)
        return false;
    const MessageKind kind = static_cast<MessageKind>(index.data(MessageModel::KindRole).toInt());
    const MessageState state = static_cast<MessageState>(index.data(MessageModel::StateRole).toInt());
    if (kind != MessageKind::Text && actionRect(option, index).contains(mouse->position())) {
        emit attachmentRequested(index);
        return true;
    }
    if (state == MessageState::Failed && bubbleRect(option, index).contains(mouse->position())) {
        emit retryRequested(index);
        return true;
    }
    return false;
}
