#include "managers/ThumbnailManager.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QImage>
#include <QImageReader>
#include <QTimer>
#include <QtConcurrent>

namespace {
constexpr int kMaxSourceDimension = 12000;
constexpr qint64 kMaxSourcePixels = 40000000;

QString createThumbnail(const QString &sourcePath, const QString &thumbnailPath)
{
    QImageReader reader(sourcePath);
    reader.setAutoTransform(true);
    const QSize sourceSize = reader.size();
    if (!sourceSize.isValid() || sourceSize.width() > kMaxSourceDimension
        || sourceSize.height() > kMaxSourceDimension
        || static_cast<qint64>(sourceSize.width()) * sourceSize.height() > kMaxSourcePixels)
        return {};
    reader.setScaledSize(sourceSize.scaled(480, 360, Qt::KeepAspectRatio));
    const QImage image = reader.read();
    if (image.isNull())
        return {};
    if (!QDir().mkpath(QFileInfo(thumbnailPath).absolutePath()))
        return {};
    return image.save(thumbnailPath, "PNG") ? thumbnailPath : QString();
}
}

ThumbnailManager::ThumbnailManager(QObject *parent)
    : QObject(parent)
{
}

void ThumbnailManager::request(const QString &attachmentId, const QString &sourcePath,
                               const QString &thumbnailPath)
{
    if (attachmentId.isEmpty() || sourcePath.isEmpty() || thumbnailPath.isEmpty())
        return;
    if (QFileInfo::exists(thumbnailPath)) {
        emit ready(attachmentId, thumbnailPath);
        return;
    }
    if (m_pending.contains(attachmentId))
        return;
    m_pending.insert(attachmentId);
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this,
            [this, watcher, attachmentId]() {
                m_pending.remove(attachmentId);
                const QString path = watcher->result();
                watcher->deleteLater();
                if (path.isEmpty())
                    emit failed(attachmentId);
                else
                    emit ready(attachmentId, path);
            });
    watcher->setFuture(QtConcurrent::run(createThumbnail, sourcePath, thumbnailPath));
}
