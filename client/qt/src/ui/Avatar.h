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

// 群头像只使用可解码的成员照片，两人并排、三人居中、四人平铺。
inline QPixmap groupPixmap(int size, const QStringList &paths)
{
    if (paths.isEmpty())
        return {};
    if (paths.size() == 1)
        return pixmap(size, paths.first());
    const QString key = QStringLiteral("group:%1:").arg(size) + paths.join(QChar(0));
    QPixmap result;
    if (QPixmapCache::find(key, &result))
        return result;
    QVector<QPixmap> faces;
    for (const auto &path : paths) {
        const auto image = pixmap(size, path);
        if (!image.isNull())
            faces.append(image);
        if (faces.size() == 4)
            break;
    }
    if (faces.size() < 2)
        return faces.value(0);
    result = QPixmap(size * 2, size * 2);
    result.setDevicePixelRatio(2);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, size, size), 4, 4);
    painter.setClipPath(clip);
    painter.fillRect(QRectF(0, 0, size, size), QColor("#E2E8F0"));
    const int side = (size - 4) / 2;
    const int far = size - side - 1;
    for (int i = 0; i < faces.size(); ++i) {
        const auto &face = faces.at(i);
        if (faces.size() == 2) {
            // 取中央纵向区域，避免叠放时挡住另一位成员的脸。
            const int width = size / 2 - 1;
            painter.drawPixmap(QRect(i * (width + 2), 0, width, size), face,
                               QRect(size - width, 0, width * 2, size * 2));
            continue;
        }
        const bool topCenter = faces.size() == 3 && i == 0;
        const int column = (i + faces.size()) % 2;
        const int x = topCenter ? (size - side) / 2 : (column ? far : 1);
        const int y = i < faces.size() - 2 ? 1 : far;
        painter.drawPixmap(QRect(x, y, side, side), face);
    }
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
