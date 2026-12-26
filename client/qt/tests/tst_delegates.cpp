#include "models/ConversationModel.h"
#include "models/MessageModel.h"
#include "ui/ConversationDelegate.h"
#include "ui/MessageDelegate.h"

#include <QApplication>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QStyleOptionViewItem>
#include <QTemporaryDir>
#include <QtTest>

class DelegateTest final : public QObject {
    Q_OBJECT

private slots:
    void attachmentLayoutKeepsNameActionAndMetaSeparate()
    {
        MessageModel model;
        ChatMessage file;
        file.id = QStringLiteral("100");
        file.clientMsgId = QStringLiteral("client-file");
        file.conversationId = QStringLiteral("7");
        file.senderId = QStringLiteral("1");
        file.seq = QStringLiteral("10");
        file.kind = MessageKind::File;
        file.attachmentId = QStringLiteral("901");
        file.fileName = QStringLiteral("单无人机多目标跟踪_实验报告终稿_v2.0_包含完整附录和原始数据.pdf");
        file.fileSize = 1742822;
        file.state = MessageState::Accepted;
        file.createdAt = QDateTime::currentDateTimeUtc();
        model.upsert(file);

        MessageDelegate delegate;
        delegate.setCurrentUserId(QStringLiteral("1"));
        QStyleOptionViewItem option;
        option.rect = QRect(0, 0, 560, 200);
        option.font = QApplication::font();
        const MessageLayout layout = delegate.layoutFor(option, model.index(0));

        QVERIFY(layout.attachment);
        QVERIFY(layout.bubble.contains(layout.action));
        QVERIFY(!layout.action.intersects(layout.content));
        QVERIFY(layout.meta.isNull());
        QVERIFY(layout.rowHeight >= layout.bubble.bottom());
        QVERIFY(option.rect.contains(layout.bubble.toAlignedRect()));

        QImage image(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        delegate.paint(&painter, option, model.index(0));
        QVERIFY(!image.isNull());
    }

    void conversationDelegateRendersLongPreviewWithUnreadAndTime()
    {
        ConversationModel model;
        ConversationSummary summary;
        summary.id = QStringLiteral("8");
        summary.type = 2;
        summary.name = QStringLiteral("一个很长的研发讨论群名称用于验证省略行为");
        summary.lastMessage = QStringLiteral("这是一段很长的会话摘要，不应覆盖未读角标或右侧时间");
        summary.lastMessageAt = QDateTime::currentDateTimeUtc();
        summary.unreadCount = 123;
        model.replace({summary});

        ConversationDelegate delegate;
        QStyleOptionViewItem option;
        option.rect = QRect(0, 0, 280, 67);
        option.font = QApplication::font();
        QImage image(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        delegate.paint(&painter, option, model.index(0));
        QCOMPARE(delegate.sizeHint(option, model.index(0)).height(), 67);
        QVERIFY(!image.isNull());
    }

    void imageLayoutShowsThumbnailAndSeparateSaveAction()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString thumbnailPath = directory.filePath(QStringLiteral("thumbnail.png"));
        QImage source(320, 200, QImage::Format_ARGB32);
        source.fill(QColor(QStringLiteral("#3568B8")));
        QVERIFY(source.save(thumbnailPath));

        MessageModel model;
        ChatMessage image;
        image.id = QStringLiteral("30");
        image.clientMsgId = QStringLiteral("image-message");
        image.conversationId = QStringLiteral("7");
        image.senderId = QStringLiteral("2");
        image.seq = QStringLiteral("3");
        image.kind = MessageKind::Image;
        image.attachmentId = QStringLiteral("903");
        image.fileName = QStringLiteral("截图.webp");
        image.mime = QStringLiteral("image/webp");
        image.fileSize = 4096;
        image.localPath = QStringLiteral("C:/cache/903.png");
        image.thumbnailPath = thumbnailPath;
        image.attachmentMetadataReady = true;
        image.state = MessageState::Received;
        image.createdAt = QDateTime::currentDateTimeUtc();
        model.upsert(image);

        MessageDelegate delegate;
        delegate.setCurrentUserId(QStringLiteral("1"));
        QStyleOptionViewItem option;
        option.rect = QRect(0, 0, 560, 320);
        option.font = QApplication::font();
        const MessageLayout layout = delegate.layoutFor(option, model.index(0));
        QSignalSpy save(&delegate, &MessageDelegate::attachmentRequested);
        QSignalSpy preview(&delegate, &MessageDelegate::imagePreviewRequested);
        QMouseEvent click(QEvent::MouseButtonRelease, layout.action.center(), layout.action.center(),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QVERIFY(delegate.editorEvent(&click, &model, option, model.index(0)));
        QCOMPARE(save.size(), 1);
        QCOMPARE(preview.size(), 0);
        QVERIFY(layout.thumbnail.isValid());
        QVERIFY(!layout.thumbnail.intersects(layout.content));
        QVERIFY(!layout.content.intersects(layout.action));
        QImage rendered(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
        rendered.fill(Qt::transparent);
        QPainter painter(&rendered);
        delegate.paint(&painter, option, model.index(0));
        QVERIFY(!rendered.isNull());
    }
};

QTEST_MAIN(DelegateTest)
#include "tst_delegates.moc"
