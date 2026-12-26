#include "models/ConversationModel.h"
#include "models/MessageModel.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QListView>
#include <QListWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QTextEdit>
#include <QLabel>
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
        group.lastSeq = 4;
        group.lastReadSeq = 3;
        group.lastMessage = QStringLiteral("图表也更新了，麻烦再核对一下。");
        group.lastMessageAt = now;
        group.unreadCount = 1;
        ConversationSummary peer = group;
        peer.id = QStringLiteral("8");
        peer.type = 1;
        peer.lastMessageAt = now.addSecs(-180);
        peer.name.clear();
        peer.peerName = QStringLiteral("许知");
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
        ChatMessage reply = text;
        reply.id = QStringLiteral("3");
        reply.clientMsgId = QStringLiteral("m-3");
        reply.senderId = QStringLiteral("1");
        reply.seq = QStringLiteral("3");
        reply.text = QStringLiteral("这是最新一版，附件里有完整的数据。");
        reply.state = MessageState::Accepted;
        reply.createdAt = now.addSecs(10);
        messages.upsert(reply);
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
        image.id = QStringLiteral("4");
        image.clientMsgId = QStringLiteral("m-4");
        image.senderId = QStringLiteral("2");
        image.seq = QStringLiteral("4");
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
        QSignalSpy requested(&window, &MainWindow::memberListRequested);
        window.resize(1240, 760);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *conversationList = window.findChild<QListView *>(QStringLiteral("conversationList"));
        QVERIFY(conversationList);
        QVERIFY(conversationList->model()->rowCount() == 2);
        const QModelIndex first = conversationList->model()->index(0, 0);
        const QRect firstRect = conversationList->visualRect(first);
        QTest::mouseClick(conversationList->viewport(), Qt::LeftButton, Qt::NoModifier, firstRect.center());
        QTest::qWait(50);
        QCOMPARE(window.selectedConversationId(), group.id);
        QCOMPARE(requested.size(), 1);
        const QVector<GroupMemberItem> people{
            {"1", "alice", "Alice", 2, "0"},
            {"2", "lin", QStringLiteral("林遥"), 0, "0"}
        };
        window.setGroupMembers(group.id, people);
        auto *composer = window.findChild<QTextEdit *>();
        QVERIFY(composer);
        composer->setPlainText(QStringLiteral("收到，我先核对一下报告。"));
        auto *header = window.findChild<QWidget *>("chatHeader");
        auto *membersButton = header->findChild<QPushButton *>();
        auto *panel = window.findChild<QWidget *>("memberPanel");
        auto *members = panel->findChild<QListWidget *>();
        auto *filter = panel->findChild<QLineEdit *>();
        QVERIFY(membersButton && members && filter);
        QCOMPARE(members->count(), 2);
        QVERIFY(!panel->isVisible());
        QCoreApplication::processEvents();

        const QString previewPath = qEnvironmentVariable("GOIM_UI_PREVIEW_PATH");
        if (!previewPath.isEmpty()) {
            QDir().mkpath(QFileInfo(previewPath).absolutePath());
            const QPixmap pixmap = window.grab();
            QVERIFY(!pixmap.isNull());
            QVERIFY(pixmap.save(previewPath));
        }
        membersButton->click();
        QCOMPARE(requested.size(), 1);
        QTRY_VERIFY(panel->isVisible());
        QTRY_VERIFY(header->geometry().right() < panel->geometry().left());
        filter->setText("lin");
        QVERIFY(members->item(0)->isHidden());
        QVERIFY(!members->item(1)->isHidden());
        filter->clear();
        window.resize(900, 600);
        QTRY_COMPARE(window.width(), 900);
        QTRY_VERIFY(header->geometry().right() >= panel->geometry().left());
        if (!previewPath.isEmpty())
            QVERIFY(window.grab().save(previewPath + ".narrow.png"));
        QTest::keyClick(filter, Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        auto *search = window.findChild<QLineEdit *>("conversationSearch");
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(search->hasFocus());
        search->setText(QStringLiteral("许知"));
        QCOMPARE(conversationList->model()->rowCount(), 1);
        const auto rect = conversationList->visualRect(conversationList->model()->index(0, 0));
        QTest::mouseClick(conversationList->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
        QCOMPARE(window.selectedConversationId(), peer.id);
        QVERIFY(!membersButton->isVisible());
        window.setGroupMembers(group.id, people);
        QCOMPARE(members->count(), 0);
        QVERIFY(composer->toPlainText().isEmpty());
        search->clear();
        QTest::mouseClick(conversationList->viewport(), Qt::LeftButton, Qt::NoModifier, firstRect.center());
        QCOMPARE(composer->toPlainText(), QStringLiteral("收到，我先核对一下报告。"));
        window.groupMembersFailed(group.id);
        const int beforeRetry = requested.size();
        membersButton->click();
        QCOMPARE(requested.size(), beforeRetry + 1);
        window.resetForAccountChange();
        QVERIFY(composer->toPlainText().isEmpty());
        QVERIFY(!composer->isEnabled());
    }
};

QTEST_MAIN(MainWindowTest)
#include "tst_mainwindow.moc"
