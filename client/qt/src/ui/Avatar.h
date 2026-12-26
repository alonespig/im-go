#pragma once

#include <QImageReader>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>

namespace Avatar {
// 只显示用户实际上传的图片。缓存裁切后的小图，列表重绘时无需反复解码原图。
inline QPixmap pixmap(int size, const QString &path)
{
    if (path.isEmpty())
        return {};
    const QString key = QStringLiteral("avatar:%1:%2").arg(size).arg(path);
    QPixmap result;
    if (QPixmapCache::find(key, &result))
        return result;
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const int pixels = size * 2;
    const QSize original = reader.size();
    if (original.isEmpty() || original.width() > 12000 || original.height() > 12000
        || qint64(original.width()) * original.height() > 40000000)
        return {};
    if (qMin(original.width(), original.height()) > pixels)
        reader.setScaledSize(original.scaled(pixels, pixels, Qt::KeepAspectRatioByExpanding));
    const QImage image = reader.read();
    if (image.isNull())
        return {};
    const int side = qMin(image.width(), image.height());
    result = QPixmap(pixels, pixels);
    result.setDevicePixelRatio(2);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    const QRectF rect(0, 0, size, size);
    clip.addRoundedRect(rect, 4, 4);
    painter.setClipPath(clip);
    painter.drawImage(rect, image, QRectF((image.width() - side) / 2.0, (image.height() - side) / 2.0, side, side));
    painter.end();
    QPixmapCache::insert(key, result);
    return result;
}

// 保留原始头像颜色，避免系统样式给已选行的图片再覆盖一层高亮色。
inline QIcon listIcon(int size, const QString &path)
{
    const auto image = pixmap(size, path);
    if (image.isNull())
        return {};
    QIcon icon(image);
    icon.addPixmap(image, QIcon::Selected);
    return icon;
}

inline void updateList(QListWidget *list, const QString &id, const QString &path, int role = Qt::UserRole)
{
    for (int i = 0; i < list->count(); ++i) {
        auto *item = list->item(i);
        if (item->data(role).toString() == id)
            item->setIcon(listIcon(list->iconSize().width(), path));
    }
}
}
