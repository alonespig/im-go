#include "models/ConversationModel.h"
#include "models/MessageModel.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QListView>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest>

class MainWindowTest final : public QObject {
    Q_OBJECT

private slots:
    void rendersPopulatedMainWindowAndConversationSearch()
    {
        QFile theme(QStringLiteral(":/theme/theme.qss"));
        QVERIFY(theme.open(QIODevice::ReadOnly | QIODevice::Text));
        qApp->setStyleSheet(QString::fromUtf8(theme.readAll()));
        ConversationModel conversations;
        MessageModel messages;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        ConversationSummary group;
        group.id = QStringLiteral("7");
        group.type = 2;
        group.name = QStringLiteral("研发讨论");
        group.lastSeq = 2;
        group.lastMessage = QStringLiteral("[文件] 实验报告终稿_v2.0.pdf");
        group.lastMessageAt = now;
        group.unreadCount = 101;
        ConversationSummary peer = group;
        peer.id = QStringLiteral("8");
        peer.type = 1;
        peer.name.clear();
        peer.peerName = QStringLiteral("Alice");
        peer.lastMessage = QStringLiteral("这是一段用于验证会话摘要与未读角标不会重叠的长消息");
        peer.unreadCount = 3;
        conversations.replace({group, peer});

        ChatMessage text;
        text.id = QStringLiteral("1");
        text.clientMsgId = QStringLiteral("m-1");
        text.conversationId = group.id;
        text.senderId = QStringLiteral("2");
        text.seq = QStringLiteral("1");
        text.text = QStringLiteral("实验结果已经整理好了，这是一段较长的中文消息，用于验证自动换行与消息层级。");
        text.state = MessageState::Received;
        text.createdAt = now.addSecs(-120);
        messages.upsert(text);
        ChatMessage file = text;
        file.id = QStringLiteral("2");
        file.clientMsgId = QStringLiteral("m-2");
        file.senderId = QStringLiteral("1");
        file.seq = QStringLiteral("2");
        file.kind = MessageKind::File;
        file.attachmentId = QStringLiteral("901");
        file.fileName = QStringLiteral("单无人机多目标跟踪_实验报告终稿_v2.0.pdf");
        file.mime = QStringLiteral("application/pdf");
        file.fileSize = 1742822;
        file.state = MessageState::Accepted;
        file.createdAt = now;
        messages.upsert(file);
        QTemporaryDir previewDirectory;
        QVERIFY(previewDirectory.isValid());
        const QString thumbnailPath = previewDirectory.filePath(QStringLiteral("902.png"));
        QImage picture(480, 300, QImage::Format_ARGB32);
        picture.fill(QColor(QStringLiteral("#DCEBFA")));
        QPainter picturePainter(&picture);
        picturePainter.setRenderHint(QPainter::Antialiasing, true);
        picturePainter.setPen(QPen(QColor(QStringLiteral("#3568B8")), 8));
        picturePainter.drawEllipse(QRectF(90, 45, 300, 210));
        picturePainter.drawLine(QPointF(140, 170), QPointF(340, 120));
        picturePainter.end();
        QVERIFY(picture.save(thumbnailPath));
        ChatMessage image = text;
        image.id = QStringLiteral("3");
        image.clientMsgId = QStringLiteral("m-3");
        image.senderId = QStringLiteral("2");
        image.seq = QStringLiteral("3");
        image.kind = MessageKind::Image;
        image.attachmentId = QStringLiteral("902");
        image.fileName = QStringLiteral("界面截图.png");
        image.mime = QStringLiteral("image/png");
        image.fileSize = 18432;
        image.thumbnailPath = thumbnailPath;
        image.localPath = thumbnailPath;
        image.attachmentMetadataReady = true;
        image.createdAt = now.addSecs(30);
        messages.upsert(image);

        MainWindow window(&conversations, &messages);
        UserProfile user;
        user.id = QStringLiteral("1");
        user.username = QStringLiteral("alice");
        user.nickname = QStringLiteral("Alice");
        window.setCurrentUser(user);
        window.setConnectionStatus(QStringLiteral("在线"));
        window.setSyncStatus(QStringLiteral("已同步"));
        window.setConversations({group, peer});
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *conversationList = window.findChild<QListView *>(QStringLiteral("conversationList"));
        QVERIFY(conversationList);
        QVERIFY(conversationList->model()->rowCount() == 2);
        const QModelIndex first = conversationList->model()->index(0, 0);
        const QRect firstRect = conversationList->visualRect(first);
        QTest::mouseClick(conversationList->viewport(), Qt::LeftButton, Qt::NoModifier, firstRect.center());
        QTest::qWait(50);
        QVERIFY(!window.selectedConversationId().isEmpty());

        const QString previewPath = qEnvironmentVariable("GOIM_UI_PREVIEW_PATH");
        if (!previewPath.isEmpty()) {
            QDir().mkpath(QFileInfo(previewPath).absolutePath());
            const QPixmap pixmap = window.grab();
            QVERIFY(!pixmap.isNull());
            QVERIFY(pixmap.save(previewPath));
        }
    }
};

QTEST_MAIN(MainWindowTest)
#include "tst_mainwindow.moc"
