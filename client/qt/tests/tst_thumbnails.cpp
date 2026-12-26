#include "managers/ThumbnailManager.h"

#include <QImage>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

class ThumbnailTest final : public QObject {
    Q_OBJECT

private slots:
    void createsBoundedThumbnailOffTheGuiThread()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString source = directory.filePath(QStringLiteral("source.png"));
        const QString thumbnail = directory.filePath(QStringLiteral("nested/thumb.png"));
        QImage image(1200, 800, QImage::Format_ARGB32);
        image.fill(QColor(QStringLiteral("#3568B8")));
        QVERIFY(image.save(source));

        ThumbnailManager manager;
        QSignalSpy ready(&manager, &ThumbnailManager::ready);
        QSignalSpy failed(&manager, &ThumbnailManager::failed);
        manager.request(QStringLiteral("901"), source, thumbnail);
        QTRY_VERIFY_WITH_TIMEOUT(ready.size() > 0 || failed.size() > 0, 5000);
        QVERIFY2(failed.isEmpty(), "缩略图解码或保存失败");
        QCOMPARE(ready.takeFirst().at(0).toString(), QStringLiteral("901"));
        const QImage result(thumbnail);
        QVERIFY(!result.isNull());
        QVERIFY(result.width() <= 480);
        QVERIFY(result.height() <= 360);
        QVERIFY(qAbs(result.width() * 800 - result.height() * 1200) <= 1200);
    }
};

QTEST_MAIN(ThumbnailTest)
#include "tst_thumbnails.moc"
