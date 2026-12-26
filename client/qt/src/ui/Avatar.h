#pragma once

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace Avatar {
// 使用相同的居中裁切规则绘制会话、消息和导航头像。
inline void paint(QPainter &painter, const QRectF &rect, const QString &path, bool group = false)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(rect, 4, 4);
    painter.setClipPath(clip);
    const QPixmap image = path.isEmpty() ? QPixmap() : QPixmap(path);
    if (!image.isNull()) {
        const int side = qMin(image.width(), image.height());
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(rect, image, QRectF((image.width() - side) / 2.0,
                                              (image.height() - side) / 2.0, side, side));
    } else {
        painter.fillRect(rect, group ? QColor("#D3E7DF") : QColor("#DFE8EE"));
        painter.translate(rect.center());
        painter.scale(rect.width() / 38, rect.height() / 38);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(group ? QColor("#21634F") : QColor("#49647B"), 1.5,
                            Qt::SolidLine, Qt::RoundCap));
        if (group) {
            painter.drawArc(QRectF(1, -7, 6, 6), -90 * 16, 180 * 16);
            painter.drawArc(QRectF(0, 2, 9, 9), 0, 85 * 16);
            painter.translate(-3, 0);
        }
        painter.drawEllipse(QPointF(0, -4), 3, 3);
        painter.drawArc(QRectF(-6, 1, 12, 11), 0, 180 * 16);
    }
    painter.restore();
}

inline QPixmap pixmap(int size, const QString &path = {}, bool group = false)
{
    QPixmap result(size * 2, size * 2);
    result.setDevicePixelRatio(2);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    paint(painter, QRectF(0, 0, size, size), path, group);
    return result;
}
}
