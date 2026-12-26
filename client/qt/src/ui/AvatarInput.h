#pragma once

#include <QBuffer>
#include <QFile>
#include <QImageReader>
#include <QPixmap>

namespace Avatar {
// 注册和建群共用同一套校验。预览与上传使用同一次读取的内容。
inline QString readInput(const QString &path, int logicalSize, QByteArray &data, QPixmap &preview)
{
    constexpr qint64 maxBytes = 5 * 1024 * 1024;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QStringLiteral("无法读取所选图片");
    }
    QByteArray bytes = file.read(maxBytes + 1);
    if (bytes.size() > maxBytes) {
        return QStringLiteral("头像不能超过 5 MiB");
    }
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format().toLower();
    const QSize size = reader.size();
    if ((format != "png" && format != "jpeg" && format != "gif" && format != "webp")
        || size.isEmpty() || file.error() != QFile::NoError) {
        return QStringLiteral("无法预览此图片，请检查文件或更换格式");
    }
    if (size.width() > 12000 || size.height() > 12000 || qint64(size.width()) * size.height() > 40000000) {
        return QStringLiteral("图片尺寸过大，请缩小后重试");
    }
    if (qMin(size.width(), size.height()) > 160)
        reader.setScaledSize(size.scaled(160, 160, Qt::KeepAspectRatioByExpanding));
    const QImage image = reader.read();
    if (image.isNull()) {
        return QStringLiteral("无法解码所选图片，请更换头像");
    }
    const int pixels = logicalSize * 2;
    const int side = qMin(image.width(), image.height());
    const QImage square = image.copy((image.width() - side) / 2, (image.height() - side) / 2, side, side);
    preview = QPixmap::fromImage(square.scaled(pixels, pixels, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    preview.setDevicePixelRatio(2);
    data = std::move(bytes);
    return {};
}
}
