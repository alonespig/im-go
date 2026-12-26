#pragma once

#include <QObject>
#include <QSet>

// ThumbnailManager 在线程池中受限解码图片并写入小尺寸缓存，GUI 线程只展示结果。
class ThumbnailManager final : public QObject {
    Q_OBJECT

public:
    explicit ThumbnailManager(QObject *parent = nullptr);
    void request(const QString &attachmentId, const QString &sourcePath,
                 const QString &thumbnailPath);

signals:
    void ready(const QString &attachmentId, const QString &thumbnailPath);
    void failed(const QString &attachmentId);

private:
    QSet<QString> m_pending;
};
