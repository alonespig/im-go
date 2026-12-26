#pragma once

#include "ui/Theme.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <iterator>

namespace Avatar {
// 使用相同的居中裁切规则绘制会话、消息和导航头像。
inline void paint(QPainter &painter, const QRectF &rect, const QString &path, bool group = false,
                  const QString &userId = {})
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(rect, 4, 4);
    painter.setClipPath(clip, Qt::IntersectClip);
    const QPixmap image = path.isEmpty() ? QPixmap() : QPixmap(path);
    if (!image.isNull()) {
        const int side = qMin(image.width(), image.height());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(rect, image, QRectF((image.width() - side) / 2.0,
                                              (image.height() - side) / 2.0, side, side));
    } else {
        // 未设置头像时，同一用户在不同会话中使用一致的占位色。
        struct Tint { QColor fill; QColor ink; };
        static const Tint people[] = {
            {QColor("#E5EAF3"), QColor("#4C6381")},
            {QColor("#DBE9FF"), QColor("#315FB0")},
            {QColor("#FBE8DC"), QColor("#995131")},
            {QColor("#F5E4F2"), QColor("#90467F")},
        };
        static const Tint team{QColor("#E9E6FD"), QColor("#6452B8")};
        const Tint &tint = group ? team : people[userId.toULongLong() % std::size(people)];
        painter.fillRect(rect, tint.fill);
        const QString glyph = group ? QStringLiteral("people_24_regular") : QStringLiteral("person_24_regular");
        const int size = qRound(rect.width() * 0.60);
        painter.drawPixmap(rect.center() - QPointF(size / 2.0, size / 2.0),
                           Theme::glyph(glyph, tint.ink, size));
    }
    painter.restore();
}

inline QPixmap pixmap(int size, const QString &path = {}, bool group = false,
                  const QString &userId = {})
{
    QPixmap result(size * 2, size * 2);
    result.setDevicePixelRatio(2);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    paint(painter, QRectF(0, 0, size, size), path, group, userId);
    return result;
}
}
