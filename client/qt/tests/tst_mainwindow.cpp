#include "controllers/SocialController.h"
#include "managers/SessionManager.h"
#include "network/HttpClient.h"
#include "models/ConversationModel.h"
#include "ui/ContactsDialog.h"
#include "ui/GroupDialog.h"
#include "ui/SettingsDialog.h"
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
#include "ui/Theme.h"
#include <QLabel>
#include <QFrame>
#include <QMessageBox>
#include <QTimer>
#include <QPainter>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QTcpSocket>
#include <QBuffer>
#include <QStandardPaths>
#include <QUuid>
#include "managers/AvatarManager.h"
#include <QtTest>

class MainWindowTest final : public QObject {
    Q_OBJECT

    // 预览照片按测试用户 ID 匹配，只在窗口测试中加载。
    QHash<QString, QString> m_photos;

    template<typename Dialog>
    void applyPreviewPhotos(Dialog &dialog) const
    {
        for (auto it = m_photos.cbegin(); it != m_photos.cend(); ++it)
            dialog.setUserAvatar(it.key(), it.value());
    }

private slots:
    void initTestCase()
    {
        Theme::apply();
        const QString folder = qEnvironmentVariable("GOIM_UI_AVATAR_DIR");
        if (!folder.isEmpty()) {
            for (int id = 1; id <= 5; ++id) {
                const auto file = QDir(folder).filePath(QStringLiteral("%1.jpg").arg(id));
                QVERIFY2(!QImage(file).isNull(), qPrintable(file));
                m_photos.insert(QString::number(id), file);
            }
        }
        QCOMPARE(qApp->palette().highlight().color(), Theme::accent);
        QVERIFY(!qApp->styleSheet().contains('@'));
        const auto icons = QDir(":/icons").entryList({"*.svg"}, QDir::Files);
        QVERIFY(!icons.isEmpty());
        for (const auto &file : icons)
            QVERIFY2(!Theme::glyph(file.chopped(4), Theme::text, 24).isNull(), qPrintable(file));
    }

    void downloadsAndRefreshesMemberAvatar()
    {
        QStandardPaths::setTestModeEnabled(true);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QString version = QUuid::createUuid().toString();
        int downloads = 0;
        int groupLoads = 0;
        connect(&server, &QTcpServer::newConnection, this, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request = QByteArray()]() mutable {
                request += socket->readAll();
                if (!request.contains("\r\n\r\n"))
                    return;
                QVERIFY(request.toLower().contains("authorization: bearer test"));
                if (request.startsWith("GET /api/v1/users/search?") || request.contains("/members ")) {
                    QByteArray data;
                    if (request.contains("/members ")) {
                        QVERIFY(request.startsWith("GET /api/v1/conversations/7/members "));
                        ++groupLoads;
                        data = R"([{"user_id":"1"},{"user_id":"2","avatar_key":")" + version.toUtf8()
                            + R"("},{"user_id":"3","avatar_key":"v3"}])";
                    } else {
                        data = R"({"items":[{"id":"2","username":"lin","nickname":"lin","avatar_key":")"
                            + version.toUtf8() + R"("}]})";
                    }
                    const auto body = R"({"code":0,"message":"ok","data":)" + data + "}";
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                                  + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                    socket->disconnectFromHost();
                    return;
                }
                QVERIFY(request.startsWith("GET /api/v1/users/2/avatar "));
                QImage image(80, 48, QImage::Format_RGB32);
                image.fill(++downloads == 1 ? Qt::red : Qt::blue);
                QBuffer buffer;
                QVERIFY(buffer.open(QIODevice::WriteOnly));
                QVERIFY(image.save(&buffer, "PNG"));
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(buffer.size()) + "\r\n\r\n" + buffer.data());
                socket->disconnectFromHost();
            });
        });
        HttpClient http(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
        http.setAccessToken("test");
        SessionManager session;
        SessionTokens tokens;
        tokens.user.id = "1";
        tokens.accessToken = "test";
        session.setSession(tokens);
        AvatarManager manager(&http, &session);
        ConversationModel conversations;
        MessageModel messages;
        MainWindow window(&conversations, &messages);
        QString path;
        connect(&manager, &AvatarManager::ready, &window, [&](const QString &id, const QString &local) {
            QCOMPARE(id, QStringLiteral("2"));
            path = local;
            window.setCurrentUserAvatar(local);
        });
        SocialController social(&http, &session);
        ContactsDialog contacts(&social);
        connect(&manager, &AvatarManager::ready, &contacts, &ContactsDialog::setUserAvatar);
        connect(&social, &SocialController::usersFound, &manager, [&](const QVector<UserProfile> &users) {
            for (const auto &user : users)
                manager.requestProfile(user.id, user.avatarKey);
        });
        for (auto *button : contacts.findChildren<QPushButton *>()) {
            if (button->text() == QStringLiteral("添加好友"))
                button->click();
        }
        social.searchUsers("lin");
        auto *results = contacts.findChild<QListWidget *>("userResults");
        QVERIFY(results);
        QTRY_COMPARE(results->count(), 1);
        QCOMPARE(results->item(0)->text(), QStringLiteral("lin"));
        QTRY_VERIFY(!results->item(0)->icon().isNull());
        QVERIFY(!path.isEmpty());

        ConversationSummary group;
        group.id = "7";
        group.type = 2;
        conversations.replace({group});
        connect(&manager, &AvatarManager::ready, &conversations, &ConversationModel::updateUserAvatar);
        connect(&social, &SocialController::groupAvatarMembersLoaded, &conversations,
                [&](const QString &id, const QVector<GroupMemberItem> &members) {
            QCOMPARE(members.size(), 2);
            QCOMPARE(members.first().userId, QStringLiteral("2"));
            conversations.setGroupAvatarMembers(id, {members.first().userId, members.last().userId});
            manager.requestProfile("2", members.first().avatarKey);
        });
        QSignalSpy fullList(&social, &SocialController::groupMembersLoaded);
        const auto paths = [&]() {
            return conversations.index(0).data(ConversationModel::GroupAvatarPathsRole).toStringList();
        };
        social.syncGroupAvatars({group});
        social.syncGroupAvatars({group});
        QTRY_COMPARE(paths(), QStringList{path});
        QCOMPARE(fullList.size(), 0);
        social.syncGroupAvatars({group});
        social.loadGroupMembers(group.id);
        QTRY_COMPARE(fullList.size(), 1);
        QCOMPARE(groupLoads, 2);
        auto *avatar = window.findChild<QLabel *>("navAvatar");
        QVERIFY(avatar && !avatar->pixmap().isNull());
        auto center = [avatar]() {
            const auto image = avatar->pixmap().toImage();
            return image.pixelColor(image.rect().center());
        };
        QCOMPARE(center(), QColor(Qt::red));
        const QString old = path;
        manager.requestProfile("2", version);
        QCOMPARE(downloads, 1);
        manager.requestProfile("2", version + "v2");
        QTRY_VERIFY(!path.isEmpty() && path != old);
        QCOMPARE(downloads, 2);
        QCOMPARE(center(), QColor(Qt::blue));
        QCOMPARE(paths(), QStringList{path});
        QVERIFY(!results->item(0)->icon().isNull());
        QVERIFY(!QFile::exists(old));
        manager.requestProfile("2", {});
        QVERIFY(avatar->isHidden());
        QVERIFY(paths().isEmpty());
        QVERIFY(results->item(0)->icon().isNull());
        conversations.updateUserAvatar("2", old);
        conversations.clear();
        conversations.replace({group});
        conversations.setGroupAvatarMembers("7", {"2"});
        QVERIFY(paths().isEmpty());
        QVERIFY(path.isEmpty());
    }

    void createsAndDownloadsGroupPhoto()
    {
        QTemporaryDir directory;
        QImage image(120, 80, QImage::Format_RGB32);
        image.fill(Qt::darkYellow);
        const QString path = directory.filePath("group.png");
        QVERIFY(image.save(path));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        const auto key = QUuid::createUuid().toString();
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        int downloads = 0;
        connect(&server, &QTcpServer::newConnection, this, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, raw = QByteArray()]() mutable {
                raw += socket->readAll();
                const auto start = raw.indexOf("\r\n\r\n");
                if (start < 0)
                    return;
                const auto length = QRegularExpression("content-length: (\\d+)").match(QString::fromLatin1(raw.left(start).toLower()));
                const auto body = raw.mid(start + 4);
                if (body.size() < length.captured(1).toInt())
                    return;
                QVERIFY(raw.toLower().contains("authorization: bearer test"));
                QByteArray response, mime = "application/json";
                if (raw.startsWith("GET /api/v1/friends?")) {
                    response = R"({"code":0,"message":"ok","data":{"total":1,"items":[{"id":"2","username":"lin","status":1}]}})";
                } else if (raw.startsWith("POST /api/v1/conversations/group ")) {
                    const auto payload = QJsonDocument::fromJson(body).object();
                    QCOMPARE(payload["name"].toString(), QStringLiteral("研发组"));
                    QCOMPARE(payload["member_ids"].toArray().first().toString(), QStringLiteral("2"));
                    QCOMPARE(QByteArray::fromBase64(payload["avatar"].toString().toLatin1()), bytes);
                    response = R"({"code":0,"message":"ok","data":{"id":"7","type":2,"name":"team","avatar_key":")" + key.toUtf8() + R"("}})";
                } else if (raw.startsWith("GET /api/v1/conversations/7/avatar ")) {
                    ++downloads;
                    mime = "image/png";
                    response = bytes;
                } else {
                    QFAIL("收到了非预期的请求");
                }
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + mime + "\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                socket->disconnectFromHost();
            });
        });
        HttpClient http(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
        http.setAccessToken("test");
        SessionManager session;
        SessionTokens login;
        login.user.id = "1";
        login.accessToken = "test";
        session.setSession(login);
        SocialController social(&http, &session);
        AvatarManager manager(&http, &session);
        ConversationModel conversations;
        connect(&manager, &AvatarManager::groupReady, &conversations, &ConversationModel::updateGroupAvatar);
        connect(&social, &SocialController::groupCreated, &manager, [&](const ConversationSummary &group) {
            QCOMPARE(group.groupAvatarKey, key);
            conversations.replace({group});
            manager.requestGroup(group.id, group.groupAvatarKey);
            social.syncGroupAvatars({group});
        });
        GroupDialog dialog(&social, &session);
        dialog.openCreatePage();
        dialog.show();
        auto *friends = dialog.findChild<QListWidget *>("friendPicker");
        QTRY_COMPARE(friends->count(), 1);
        friends->itemClicked(friends->item(0));
        auto *selected = dialog.findChild<QListWidget *>("selectedFriends");
        selected->parentWidget()->findChild<QPushButton *>("primaryButton")->click();
        auto *details = dialog.findChild<QDialog *>("groupDetails");
        QVERIFY(details->isVisible());
        details->findChild<QLineEdit *>("groupName")->setText(QStringLiteral("研发组"));
        QVERIFY(QMetaObject::invokeMethod(&dialog, "loadGroupAvatar", Q_ARG(QString, path)));
        details->findChild<QPushButton *>("primaryButton")->click();
        const auto paths = [&]() {
            return conversations.index(0).data(ConversationModel::GroupAvatarPathsRole).toStringList();
        };
        QTRY_COMPARE(paths().size(), 1);
        QVERIFY(!QPixmap(paths().first()).isNull());
        manager.requestGroup("7", key);
        QCOMPARE(downloads, 1);
        ConversationSummary synced;
        synced.id = "7";
        synced.type = 2;
        synced.groupAvatarKey = key;
        conversations.replace({synced});
        conversations.setGroupAvatarMembers("7", {"1", "2"});
        conversations.updateGroupAvatar("7", "old", {});
        QCOMPARE(paths().size(), 1);
        QVERIFY(QFile::remove(paths().first()));
    }

    void contactsApiActions()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QStringList changes;
        int pending = 23;
        bool removed = false;
        connect(&server, &QTcpServer::newConnection, this, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, raw = QByteArray()]() mutable {
                raw += socket->readAll();
                const auto start = raw.indexOf("\r\n\r\n");
                if (start < 0)
                    return;
                const auto header = raw.left(start);
                const auto body = raw.mid(start + 4);
                const auto length = QRegularExpression("content-length: (\\d+)").match(QString::fromLatin1(header.toLower()));
                if (body.size() < length.captured(1).toInt())
                    return;
                const auto method = header.split(' ').at(0);
                const auto path = header.split(' ').at(1);
                const QByteArray friendInfo = R"({"id":"2","username":"lin","nickname":"Lin","avatar_key":"p2","status":1})";
                const QByteArray ownInfo = R"({"id":"1","username":"alice","nickname":"Alice","status":1})";
                QByteArray data = "{}";
                if (method == "GET" && path.contains("status=0")) {
                    QCOMPARE(path, QByteArray("/api/v1/friends/requests?direction=received&status=0&page=1&page_size=1"));
                    data = R"({"total":)" + QByteArray::number(pending) + R"(,"items":[]})";
                } else if (method == "GET" && path.startsWith("/api/v1/friends/requests?")) {
                    const bool sent = path.contains("direction=sent");
                    QVERIFY(sent || path.contains("direction=received"));
                    data = R"({"total":1,"items":[{"id":"42","status":0,"requester":)"
                        + (sent ? ownInfo : friendInfo) + R"(,"target":)" + (sent ? friendInfo : ownInfo) + "}]}";
                } else if (method == "GET" && path.startsWith("/api/v1/friends?")) {
                    data = removed ? QByteArray(R"({"total":0,"items":[]})")
                                   : R"({"total":1,"items":[)" + friendInfo + "]}";
                } else if (method == "PATCH" && path == "/api/v1/friends/requests/42") {
                    changes << QJsonDocument::fromJson(body).object().value("action").toString();
                    if (changes.last() != "cancel")
                        --pending;
                } else if (method == "DELETE" && path == "/api/v1/friends/2") {
                    removed = true;
                    changes << "delete";
                } else {
                    QFAIL("通讯录请求路径或方法不符合预期");
                }
                const QByteArray response = R"({"code":0,"message":"ok","data":)" + data + "}";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                socket->disconnectFromHost();
            });
        });
        HttpClient http(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
        SessionManager session;
        SocialController social(&http, &session);
        ContactsDialog contacts(&social);
        SessionTokens login;
        login.accessToken = "test";
        login.user.id = "1";
        session.setSession(login);
        auto *badge = contacts.findChild<QLabel *>("requestBadge");
        QVERIFY(badge);
        contacts.resize(900, 600);
        contacts.show();
        QVERIFY(QTest::qWaitForWindowExposed(&contacts));
        QString peer;
        connect(&social, &SocialController::requestsLoaded, this, [&](const QVector<FriendRequestItem> &items) {
            if (!items.isEmpty())
                peer = items.first().peer.id;
        });
        contacts.refresh();
        auto *list = contacts.findChild<QListWidget *>("contactList");
        QTRY_COMPARE(list->count(), 1);
        QTRY_COMPARE(peer, QStringLiteral("2"));
        QTRY_COMPARE(badge->text(), QStringLiteral("23"));
        QVERIFY(badge->isVisible());
        auto *accept = contacts.findChild<QPushButton *>("acceptFriend");
        QVERIFY(accept && accept->isVisible());
        accept->click();
        QTRY_COMPARE(changes, QStringList{"accept"});
        QTRY_VERIFY(contacts.isEnabled());
        QTRY_COMPARE(badge->text(), QStringLiteral("22"));
        peer.clear();
        const auto tabs = contacts.findChildren<QPushButton *>("requestTab");
        QCOMPARE(tabs.size(), 2);
        tabs.last()->click();
        QTRY_COMPARE(peer, QStringLiteral("2"));
        auto *cancel = contacts.findChild<QPushButton *>("requestAction");
        QVERIFY(cancel && cancel->text() == QStringLiteral("撤回"));
        cancel->click();
        QTRY_COMPARE(changes.size(), 2);
        QCOMPARE(changes.last(), QStringLiteral("cancel"));
        QTRY_VERIFY(contacts.isEnabled());

        list->setCurrentRow(0);
        auto *remove = contacts.findChild<QPushButton *>("deleteFriend");
        QVERIFY(remove && remove->isVisible());
        for (auto answer : {QMessageBox::No, QMessageBox::Yes}) {
            QTimer::singleShot(0, &contacts, [&, answer]() {
                auto *confirm = contacts.findChild<QMessageBox *>();
                QVERIFY(confirm);
                QCOMPARE(confirm->defaultButton(), confirm->button(QMessageBox::No));
                confirm->button(answer)->click();
            });
            remove->click();
            if (answer == QMessageBox::No) {
                QVERIFY(contacts.isEnabled());
                QCOMPARE(list->count(), 1);
            }
        }
        QTRY_COMPARE(list->count(), 0);
        QCOMPARE(changes, QStringList({"accept", "cancel", "delete"}));
        QCOMPARE(badge->text(), QStringLiteral("22"));
        pending = 1;
        social.refreshPendingCount();
        QTRY_COMPARE(badge->text(), QStringLiteral("1"));
        social.respondFriendRequest("42", "reject");
        QTRY_VERIFY(badge->isHidden());
        pending = 105;
        QTRY_COMPARE_WITH_TIMEOUT(badge->text(), QStringLiteral("99+"), 4500);
        session.clear();
        QVERIFY(badge->isHidden());
    }

    void rendersContactsGroupsAndSettings()
    {
        const QString path = qEnvironmentVariable("GOIM_UI_PREVIEW_PATH");
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpClient http(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
        SessionManager session;
        SessionTokens tokens;
        tokens.user.id = QStringLiteral("1");
        session.setSession(tokens);
        SocialController social(&http, &session);
        ConversationModel conversations;
        MessageModel messages;
        MainWindow window(&conversations, &messages);
        ContactsDialog contacts(&social, &window);
        window.setContactsWorkspace(&contacts);
        connect(&social, &SocialController::pendingCountChanged, &window, &MainWindow::setPendingCount);
        social.pendingCountChanged(2);
        connect(&window, &MainWindow::contactsRequested, &contacts, [&]() {
            window.showContactsWorkspace();
            contacts.refresh();
        });
        connect(&social, &SocialController::directConversationReady, &window, &MainWindow::openDirectConversation);
        tokens.user.avatarPath = m_photos.value("1");
        QCOMPARE(window.windowTitle(), QStringLiteral("IM-Go"));
        QVERIFY(!window.windowIcon().isNull());
        window.setCurrentUser(tokens.user);
        QVERIFY(window.windowTitle().startsWith(QStringLiteral("IM-Go — ")));
        window.setConnectionStatus(QStringLiteral("在线"));
        window.resize(1060, 680);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *nav = window.findChild<QWidget *>("navigation");
        QVERIFY(nav);
        const auto buttons = nav->findChildren<QPushButton *>("navButton");
        QCOMPARE(buttons.size(), 5);
        buttons.at(1)->click();
        QVERIFY(contacts.isVisible());
        const auto badges = window.findChildren<QLabel *>("requestBadge");
        QCOMPARE(badges.size(), 2);
        for (auto *badge : badges) {
            QVERIFY(badge->isVisible());
            QCOMPARE(badge->text(), QStringLiteral("2"));
        }
        auto button = [&contacts](const QString &title) -> QPushButton * {
            for (auto *candidate : contacts.findChildren<QPushButton *>()) {
                if (candidate->isVisible() && candidate->text().trimmed() == title)
                    return candidate;
            }
            return nullptr;
        };
        const auto now = QDateTime::currentDateTime();
        const QVector<UserProfile> profiles{
            {"2", "lin", QStringLiteral("林遥"), {}, {}, 1, now.addDays(-15)},
            {"3", "xu", QStringLiteral("许知"), {}, {}, 1, now.addDays(-8)}
        };
        const UserProfile chen{"4", "chen", QStringLiteral("陈默"), {}, {}, 1};
        const UserProfile zhou{"5", "zhou", QStringLiteral("周宁"), {}, {}, 1};
        social.friendsLoaded(profiles);
        social.requestsLoaded({{"9", chen, QStringLiteral("你好，我是研发组的陈默。"), 0, now},
                               {"8", zhou, QStringLiteral("我是周宁，想和你确认一下设计稿。"), 0, now.addSecs(-2400)},
                               {"7", profiles.first(), QStringLiteral("我是林遥"), 1, now.addDays(-2)}}, 1, 1);
        applyPreviewPhotos(contacts);
        QCoreApplication::processEvents();
        QCOMPARE(contacts.findChildren<QFrame *>("friendRequest").size(), 3);
        QVERIFY(button("接受") && button("拒绝") && button("我发出的"));
        if (!path.isEmpty())
            QVERIFY(window.grab().save(path + ".requests.png"));
        social.pendingCountChanged(0);
        for (auto *badge : badges)
            QVERIFY(badge->isHidden());
        button("我发出的")->click();
        social.requestsLoaded({{"6", zhou, QStringLiteral("你好，我是 Alice。"), 0, now}}, 1, 2);
        applyPreviewPhotos(contacts);
        QVERIFY(button("撤回") && !button("接受"));
        QVERIFY(button("下一页") && button("下一页")->isEnabled());
        QVERIFY(button("添加好友"));
        button("添加好友")->click();
        social.usersFound({profiles.first(), chen});
        auto *results = contacts.findChild<QListWidget *>("userResults");
        QVERIFY(results);
        results->setCurrentRow(0);
        QVERIFY(button("已是好友") && !button("已是好友")->isEnabled());
        results->setCurrentRow(1);
        QVERIFY(button("发送申请") && button("发送申请")->isEnabled());
        applyPreviewPhotos(contacts);
        QCoreApplication::processEvents();
        if (!path.isEmpty())
            QVERIFY(window.grab().save(path + ".add.png"));

        auto *list = contacts.findChild<QListWidget *>("contactList");
        auto *directory = contacts.findChild<QFrame *>("contactsDirectory");
        auto *photo = contacts.findChild<QLabel *>("contactPhoto");
        QVERIFY(list && directory && photo);
        auto *filter = directory->findChild<QLineEdit *>();
        QCOMPARE(list->count(), 2);
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(filter->hasFocus());
        filter->setText("@lin");
        QVERIFY(!list->item(0)->isHidden() && list->item(1)->isHidden());
        filter->clear();
        for (const auto &user : profiles)
            contacts.setUserAvatar(user.id, {});
        list->setCurrentRow(0);
        QVERIFY(!photo->isVisible());
        QCOMPARE(contacts.findChild<QLabel *>("profileName")->text(), QStringLiteral("林遥"));
        QVERIFY(button("发消息") && button("删除好友"));
        QVERIFY(list->currentItem()->icon().isNull());
        QTemporaryDir dir;
        const auto avatar = dir.filePath(QStringLiteral("photo.png"));
        QImage sample(90, 60, QImage::Format_RGB32);
        sample.fill(QColor("#DA8954"));
        QVERIFY(sample.save(avatar));
        contacts.setUserAvatar("2", avatar);
        QVERIFY(!list->currentItem()->icon().isNull());
        QVERIFY(photo->isVisible() && !photo->pixmap().isNull());
        QVERIFY(list->item(1)->icon().isNull());
        contacts.setUserAvatar("2", {});
        QVERIFY(list->currentItem()->icon().isNull());
        applyPreviewPhotos(contacts);
        QCoreApplication::processEvents();
        if (!path.isEmpty())
            QVERIFY(window.grab().save(path + ".contacts.png"));
        list->setCurrentRow(1);
        QVERIFY(!contacts.findChild<QLabel *>("profileId"));
        window.resize(900, 600);
        QTRY_COMPARE(window.width(), 900);
        if (!path.isEmpty())
            QVERIFY(window.grab().save(path + ".contact-narrow.png"));
        auto *newFriends = contacts.findChild<QPushButton *>("newFriends");
        newFriends->click();
        QVERIFY(button("收到的申请")->isChecked());
        QVERIFY(!photo->isVisible());
        list->setCurrentRow(0);
        ConversationSummary direct;
        direct.id = "18";
        direct.type = 1;
        direct.peerId = "2";
        direct.peerName = "林遥";
        social.directConversationReady(direct);
        QCOMPARE(window.selectedConversationId(), direct.id);
        QVERIFY(!contacts.isVisible());
        QCOMPARE(conversations.rowCount(), 1);
        buttons.at(1)->click();
        social.directConversationReady(direct);
        QVERIFY(!contacts.isVisible());
        QCOMPARE(conversations.rowCount(), 1);
        session.clear();
        QCOMPARE(list->count(), 0);
        QVERIFY(photo->pixmap().isNull());
        window.hide();
        session.setSession(tokens);

        GroupDialog group(&social, &session);
        group.openCreatePage();
        group.show();
        QVERIFY(QTest::qWaitForWindowExposed(&group));
        auto *choices = group.findChild<QListWidget *>("friendPicker");
        auto *selected = group.findChild<QListWidget *>("selectedFriends");
        auto *name = group.findChild<QLineEdit *>("groupName");
        QVERIFY(choices && selected && name);
        auto *search = choices->parentWidget()->findChild<QLineEdit *>("conversationSearch");
        auto *submit = selected->parentWidget()->findChild<QPushButton *>("primaryButton");
        QVERIFY(search && submit);
        social.usersFound(profiles);
        QCOMPARE(choices->count(), 0);
        auto friends = profiles;
        friends.append({"1", "me", "Me", {}, {}, 1});
        friends.append({"4", "chen", QStringLiteral("陈默"), {}, {}, 1});
        friends.append({"5", "zhou", QStringLiteral("周宁"), {}, {}, 1});
        friends.append({"6", "disabled", "disabled", {}, {}, 2});
        social.friendsLoaded(friends);
        QCOMPARE(choices->count(), 4);
        auto click = [](QListWidget *list, int row) {
            QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
                              list->visualItemRect(list->item(row)).center());
        };
        click(choices, 0);
        QCOMPARE(selected->count(), 1);
        QVERIFY(!name->isVisible());
        QVERIFY(submit->isEnabled());
        search->setText("xu");
        QVERIFY(choices->item(0)->isHidden());
        QVERIFY(!choices->item(1)->isHidden());
        click(choices, 1);
        QCOMPARE(selected->count(), 2);
        search->clear();
        click(selected, 0);
        QCOMPARE(selected->count(), 1);
        QCOMPARE(choices->item(0)->checkState(), Qt::Unchecked);
        click(choices, 0);
        group.setUserAvatar("2", avatar);
        QVERIFY(!choices->item(0)->icon().isNull());
        QVERIFY(!selected->item(1)->icon().isNull());
        group.setUserAvatar("2", {});
        QVERIFY(choices->item(0)->icon().isNull());
        QVERIFY(selected->item(1)->icon().isNull());
        applyPreviewPhotos(group);
        if (!m_photos.isEmpty()) {
            QVERIFY(!choices->item(0)->icon().isNull());
            QVERIFY(!selected->item(1)->icon().isNull());
        }
        QCoreApplication::processEvents();
        if (!path.isEmpty())
            QVERIFY(group.grab().save(path + ".groups.png"));
        submit->click();
        auto *details = group.findChild<QDialog *>("groupDetails");
        QVERIFY(details && QTest::qWaitForWindowExposed(details));
        auto *confirm = details->findChild<QPushButton *>("primaryButton");
        QVERIFY(confirm && !confirm->isEnabled());
        name->setText(QStringLiteral("研发讨论"));
        const auto picture = m_photos.value("3", avatar);
        QVERIFY(QMetaObject::invokeMethod(&group, "loadGroupAvatar", Q_ARG(QString, picture)));
        QVERIFY(confirm->isEnabled());
        QCoreApplication::processEvents();
        if (!path.isEmpty())
            QVERIFY(details->grab().save(path + ".group-profile.png"));
        details->reject();
        QCOMPARE(selected->count(), 2);
        submit->click();
        QVERIFY(details->isVisible());
        QCOMPARE(name->text(), QStringLiteral("研发讨论"));
        details->reject();
        group.manageConversation("7");
        social.groupMembersLoaded("7", {{"1","alice","Alice",2,"0"}, {"2","lin",QStringLiteral("林遥"),0,"0"}});
        auto *roster = group.findChild<QListWidget *>("groupRoster");
        QVERIFY(roster);
        applyPreviewPhotos(group);
        if (!m_photos.isEmpty())
            QVERIFY(!roster->item(0)->icon().isNull());
        roster->setCurrentRow(1);
        QCoreApplication::processEvents();
        auto *invite = roster->parentWidget()->findChild<QPushButton *>("primaryButton");
        QVERIFY(invite && invite->isVisible());
        if (!path.isEmpty())
            QVERIFY(group.grab().save(path + ".roster.png"));
        invite->click();
        social.friendsLoaded(friends);
        applyPreviewPhotos(group);
        QCOMPARE(choices->count(), 3);
        QCOMPARE(choices->item(0)->data(Qt::UserRole).toString(), QStringLiteral("3"));
        QCOMPARE(selected->count(), 0);
        QVERIFY(!name->isVisible());
        QVERIFY(!details->isVisible());
        click(choices, 0);
        if (!m_photos.isEmpty())
            QVERIFY(!selected->item(0)->icon().isNull());
        QVERIFY(submit->isEnabled());
        if (!path.isEmpty())
            QVERIFY(group.grab().save(path + ".invite.png"));
        social.groupInvited("7");
        social.groupMembersLoaded("7", {{"1","alice","Alice",0,"0"}});
        QVERIFY(!invite->isVisible());
        group.hide();

        SettingsDialog settings;
        settings.setAvatar(m_photos.value("1", avatar));
        settings.show();
        QVERIFY(!settings.findChild<QLabel *>("settingsAvatar")->pixmap().isNull());
        QVERIFY(!settings.findChild<QWidget *>("settingsSendMode"));
        QVERIFY(QTest::qWaitForWindowExposed(&settings));
        const auto *save = settings.findChild<QPushButton *>("primaryButton");
        QVERIFY(save);
        QCOMPARE(save->palette().color(QPalette::ButtonText), Theme::surface);
        if (!path.isEmpty())
            QVERIFY(settings.grab().save(path + ".settings.png"));
    }

    void browsesJoinedGroups()
    {
        ConversationModel conversations;
        MessageModel messages;
        MainWindow window(&conversations, &messages);
        QSignalSpy create(&window, &MainWindow::createGroupRequested);
        QSignalSpy manage(&window, &MainWindow::groupMembersRequested);
        QSignalSpy requests(&window, &MainWindow::memberListRequested);
        QSignalSpy chat(&window, &MainWindow::conversationSelected);
        window.resize(1060, 680);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *nav = window.findChild<QWidget *>("navigation");
        const auto buttons = nav->findChildren<QPushButton *>("navButton");
        auto *directory = window.findChild<QWidget *>("groupDirectory");
        auto *list = window.findChild<QListView *>("groupList");
        auto *members = window.findChild<QListWidget *>("directoryMembers");
        auto *add = window.findChild<QPushButton *>("createGroup");
        QVERIFY(directory && list && members && add);
        auto *filter = directory->findChild<QLineEdit *>("conversationSearch");
        auto *name = directory->findChild<QLabel *>("profileName");
        auto *empty = directory->findChild<QLabel *>("emptyState");
        auto *send = directory->findChild<QPushButton *>("primaryButton");
        auto *retry = directory->findChild<QPushButton *>("linkButton");
        QVERIFY(filter && name && empty && send && retry);
        buttons.at(2)->click();
        QVERIFY(buttons.at(2)->isChecked() && list->isVisible() && add->isVisible());
        QVERIFY(empty->isVisible() && !send->isVisible());
        QCOMPARE(create.size(), 0);
        add->click();
        QCOMPARE(create.size(), 1);

        ConversationSummary group;
        group.type = 2;
        group.id = "81";
        group.name = QStringLiteral("研发讨论");
        group.unreadCount = 3;
        group.lastMessageAt = QDateTime::currentDateTime();
        ConversationSummary second = group;
        second.id = "82";
        second.name = QStringLiteral("设计协作");
        second.lastMessageAt = group.lastMessageAt.addSecs(-60);
        ConversationSummary direct = group;
        direct.id = "83";
        direct.type = 1;
        direct.peerName = group.name;
        window.setConversations({direct, group, second});
        QCOMPARE(list->model()->rowCount(), 2);
        QTRY_COMPARE(name->text(), group.name);
        QVERIFY(!requests.isEmpty());
        QCOMPARE(requests.last().first().toString(), group.id);
        QCOMPARE(chat.size(), 0);
        QVERIFY(!window.isConversationVisiblyActive());
        QCOMPARE(list->currentIndex().data(ConversationModel::UnreadRole).toInt(), 3);
        window.groupMembersFailed(group.id);
        QVERIFY(retry->isVisible());
        const int before = requests.size();
        retry->click();
        QCOMPARE(requests.size(), before + 1);
        const QVector<GroupMemberItem> people{
            {"1", "alice", "Alice", 2, "0"}, {"2", "lin", QStringLiteral("林遥"), 0, "0"},
            {"3", "xu", QStringLiteral("许知"), 0, "0"}, {"4", "chen", QStringLiteral("陈默"), 1, "0"},
            {"5", "zhou", QStringLiteral("周宁"), 0, "0"}};
        window.setGroupMembers(group.id, people);
        window.setGroupMembers(second.id, {});
        QCOMPARE(members->count(), 5);
        conversations.setGroupAvatarMembers(group.id, {"1", "2", "3", "4"});
        conversations.setGroupAvatarMembers(second.id, {"5", "3", "2"});
        window.setCurrentUserAvatar(m_photos.value("1"));
        window.setConnectionStatus(QStringLiteral("在线"));
        for (auto it = m_photos.cbegin(); it != m_photos.cend(); ++it) {
            window.setMemberAvatar(it.key(), it.value());
            conversations.updateUserAvatar(it.key(), it.value());
        }
        QCoreApplication::processEvents();
        if (!m_photos.isEmpty()) {
            QVERIFY(!members->item(0)->icon().isNull());
            QVERIFY(!directory->findChild<QLabel *>("groupPhoto")->pixmap().isNull());
        }
        const auto path = qEnvironmentVariable("GOIM_UI_PREVIEW_PATH");
        if (!path.isEmpty())
            QVERIFY(window.grab().save(path + ".directory.png"));
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(filter->hasFocus());
        filter->setText(QStringLiteral("无匹配"));
        QCOMPARE(list->model()->rowCount(), 0);
        QVERIFY(empty->isVisible() && !send->isVisible());
        filter->setText(QStringLiteral("设计"));
        QCOMPARE(list->model()->rowCount(), 1);
        QCOMPARE(name->text(), second.name);
        QCOMPARE(members->count(), 0);
        window.setGroupMembers(group.id, people);
        QCOMPARE(members->count(), 0);
        for (auto *button : directory->findChildren<QPushButton *>()) {
            if (button->text() == QStringLiteral("管理群聊"))
                button->click();
        }
        QCOMPARE(manage.size(), 1);
        QCOMPARE(manage.first().first().toString(), second.id);
        send->click();
        QCOMPARE(window.selectedConversationId(), second.id);
        QVERIFY(buttons.first()->isChecked() && !directory->isVisible());
        buttons.at(2)->click();
        QCOMPARE(name->text(), second.name);
        send->click();
        QCOMPARE(chat.size(), 2);
        buttons.at(2)->click();
        ConversationSummary created = group;
        created.id = "84";
        created.name = QStringLiteral("刚创建的群");
        window.showCreatedGroup(created);
        QCOMPARE(list->model()->rowCount(), 3);
        QCOMPARE(name->text(), created.name);
        QVERIFY(filter->text().isEmpty());
        window.setConversations({direct, second, group});
        QCOMPARE(list->model()->rowCount(), 2);
        QVERIFY(name->text() != created.name);
        window.resize(900, 600);
        QCoreApplication::processEvents();
        QVERIFY(send->isVisible() && add->isVisible());
        QCOMPARE(window.width(), 900);
        const auto selected = list->currentIndex().data(ConversationModel::ConversationIdRole).toString();
        window.setGroupMembers(selected, people);
        for (auto it = m_photos.cbegin(); it != m_photos.cend(); ++it)
            window.setMemberAvatar(it.key(), it.value());
        QCoreApplication::processEvents();
        if (!path.isEmpty())
            QVERIFY(window.grab().save(path + ".directory-narrow.png"));
        window.setConversations({direct});
        QCOMPARE(list->model()->rowCount(), 0);
        QVERIFY(empty->isVisible());
        window.resetForAccountChange();
        QVERIFY(!directory->isVisible());
        QVERIFY(name->text().isEmpty());
        QCOMPARE(create.size(), 1);
    }

    void rendersPopulatedMainWindowAndConversationSearch()
    {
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
        peer.peerId = "3";
        peer.lastMessageAt = now.addSecs(-180);
        peer.name.clear();
        peer.peerName = QStringLiteral("许知");
        peer.lastMessage = QStringLiteral("下午的评审改到三点了，你看时间合适吗？");
        peer.unreadCount = 3;
        QVector<ConversationSummary> summaries{group, peer};
        const QStringList names{QStringLiteral("产品评审"), QStringLiteral("林遥"), QStringLiteral("周宁"),
                                QStringLiteral("设计协作"), QStringLiteral("陈默")};
        const QStringList previews{QStringLiteral("周宁：今天的纪要已经整理好了"), QStringLiteral("好的，明天见。"),
                                   QStringLiteral("我把表格发给你了"), QStringLiteral("许知：[图片]"), QStringLiteral("收到，谢谢！")};
        const QStringList peerIds{QString(), "2", "5", QString(), "4"};
        for (int i = 0; i < names.size(); ++i) {
            ConversationSummary item;
            item.id = QString::number(9 + i);
            item.type = i == 0 || i == 3 ? 2 : 1;
            item.name = item.peerName = names[i];
            item.peerId = peerIds.at(i);
            item.lastMessageAt = now.addSecs(-3600 * (i + 1));
            item.lastMessage = previews[i];
            summaries.append(item);
        }

        ChatMessage text;
        text.id = QStringLiteral("1");
        text.clientMsgId = QStringLiteral("m-1");
        text.conversationId = group.id;
        text.senderId = QStringLiteral("2");
        text.seq = QStringLiteral("1");
        text.text = QStringLiteral("上午的实验结果已经整理好了。下午评审之前，可以把最新的报告发到群里吗？");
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
        file.fileName = QStringLiteral("多目标跟踪实验报告.pdf");
        file.mime = QStringLiteral("application/pdf");
        file.fileSize = 1742822;
        file.state = MessageState::Accepted;
        file.createdAt = now.addSecs(-60);
        messages.upsert(file);
        ChatMessage reply = text;
        reply.id = QStringLiteral("3");
        reply.clientMsgId = QStringLiteral("m-3");
        reply.senderId = QStringLiteral("1");
        reply.seq = QStringLiteral("3");
        reply.text = QStringLiteral("这是最新一版，附件里有完整的数据。");
        reply.state = MessageState::Accepted;
        reply.createdAt = now.addSecs(-40);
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
        image.id = QStringLiteral("5");
        image.clientMsgId = QStringLiteral("m-5");
        image.senderId = QStringLiteral("2");
        image.seq = QStringLiteral("5");
        image.kind = MessageKind::Image;
        image.attachmentId = QStringLiteral("902");
        image.fileName = QStringLiteral("界面截图.png");
        image.mime = QStringLiteral("image/png");
        image.fileSize = 18432;
        image.thumbnailPath = thumbnailPath;
        image.localPath = thumbnailPath;
        image.attachmentMetadataReady = true;
        image.createdAt = now.addSecs(30);
        ChatMessage followup = text;
        followup.id = followup.seq = QStringLiteral("4");
        followup.clientMsgId = QStringLiteral("m-4");
        followup.createdAt = now;
        followup.text = group.lastMessage;
        messages.upsert(followup);

        MainWindow window(&conversations, &messages);
        UserProfile user;
        user.id = QStringLiteral("1");
        user.username = QStringLiteral("alice");
        user.nickname = QStringLiteral("Alice");
        user.avatarPath = m_photos.value(user.id);
        window.setCurrentUser(user);
        window.setConnectionStatus(QStringLiteral("在线"));
        window.setSyncStatus(QStringLiteral("已同步"));
        window.setConversations(summaries);
        QSignalSpy requested(&window, &MainWindow::memberListRequested);
        window.resize(1240, 760);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        auto *conversationList = window.findChild<QListView *>(QStringLiteral("conversationList"));
        QVERIFY(conversationList);
        QCOMPARE(conversationList->model()->rowCount(), summaries.size());
        auto *badge = window.findChild<QLabel *>("messageBadge");
        QVERIFY(badge && badge->isVisible());
        QCOMPARE(badge->text(), QStringLiteral("4"));
        window.setPendingCount(2);
        const auto nav = window.findChildren<QPushButton *>("navButton");
        QCOMPARE(nav.size(), 5);
        for (auto *button : nav) {
            QVERIFY(!button->icon().isNull());
            QVERIFY(button->height() >= 40);
        }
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
        QSignalSpy sent(&window, &MainWindow::messageSendRequested);
        QVERIFY(window.findChild<QLabel *>("actionStatus")->text().isEmpty());
        composer->setPlainText("test");
        QTest::keyClick(composer, Qt::Key_Return, Qt::ShiftModifier);
        QCOMPARE(sent.size(), 0);
        QVERIFY(composer->toPlainText().contains('\n'));
        QTest::keyClick(composer, Qt::Key_Return);
        QCOMPARE(sent.size(), 1);
        composer->setPlainText(QStringLiteral("收到，我先核对一下报告。"));
        auto *header = window.findChild<QWidget *>("chatHeader");
        auto *membersButton = header->findChild<QPushButton *>();
        auto *panel = window.findChild<QWidget *>("memberPanel");
        auto *members = panel->findChild<QListWidget *>();
        auto *filter = panel->findChild<QLineEdit *>();
        QVERIFY(membersButton && members && filter);
        QCOMPARE(members->count(), 2);
        QVERIFY(members->item(0)->icon().isNull());
        window.setMemberAvatar("2", thumbnailPath);
        QVERIFY(!members->item(1)->icon().isNull());
        QVERIFY(members->item(0)->icon().isNull());
        window.setMemberAvatar("2", {});
        QVERIFY(members->item(1)->icon().isNull());
        for (auto it = m_photos.cbegin(); it != m_photos.cend(); ++it) {
            window.setMemberAvatar(it.key(), it.value());
            conversations.updateUserAvatar(it.key(), it.value());
            messages.updateUserAvatar(it.key(), it.value());
        }
        auto *chatPhoto = header->findChild<QLabel *>("chatAvatar");
        QVERIFY(chatPhoto);
        conversations.setGroupAvatarMembers(group.id, {"1", "2"});
        if (m_photos.isEmpty()) {
            conversations.updateUserAvatar("1", thumbnailPath);
            conversations.updateUserAvatar("2", thumbnailPath);
        }
        QVERIFY(chatPhoto->isVisible() && !chatPhoto->pixmap().isNull());
        conversations.replace(summaries);
        QCOMPARE(conversations.index(0).data(ConversationModel::GroupAvatarPathsRole).toStringList().size(), 2);
        conversations.setGroupAvatarMembers("9", {"3", "4", "2", "5"});
        conversations.setGroupAvatarMembers("12", {"4", "1", "3"});
        if (!m_photos.isEmpty()) {
            QVERIFY(!members->item(0)->icon().isNull());
            QVERIFY(!members->item(1)->icon().isNull());
        }
        QVERIFY(!panel->isVisible());
        QCoreApplication::processEvents();

        const QString previewPath = qEnvironmentVariable("GOIM_UI_PREVIEW_PATH");
        if (!previewPath.isEmpty()) {
            QDir().mkpath(QFileInfo(previewPath).absolutePath());
            const QPixmap pixmap = window.grab();
            QVERIFY(!pixmap.isNull());
            QVERIFY(pixmap.save(previewPath));
        }
        image.avatarPath = m_photos.value(image.senderId);
        messages.upsert(image);
        QCoreApplication::processEvents();
        if (!previewPath.isEmpty())
            QVERIFY(window.grab().save(previewPath + ".image.png"));
        membersButton->click();
        QCOMPARE(requested.size(), 1);
        QTRY_VERIFY(panel->isVisible());
        QTRY_VERIFY(header->geometry().right() < panel->geometry().left());
        if (!previewPath.isEmpty())
            QVERIFY(window.grab().save(previewPath + ".members.png"));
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
        auto *pane = window.findChild<QWidget *>("conversationPane");
        QVERIFY(pane);
        auto *search = pane->findChild<QLineEdit *>("conversationSearch");
        QVERIFY(search && search->isVisible());
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        QTRY_VERIFY(search->hasFocus());
        search->setText(QStringLiteral("时间合适吗"));
        QCOMPARE(conversationList->model()->rowCount(), 1);
        const auto rect = conversationList->visualRect(conversationList->model()->index(0, 0));
        QTest::mouseClick(conversationList->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
        QCOMPARE(window.selectedConversationId(), peer.id);
        QVERIFY(!membersButton->isVisible());
        window.setGroupMembers(group.id, people);
        QCOMPARE(members->count(), 0);
        ChatMessage direct = text;
        direct.conversationId = peer.id;
        direct.senderId = peer.peerId;
        direct.avatarPath = m_photos.value(direct.senderId);
        direct.text = peer.lastMessage;
        messages.replace({direct});
        QCoreApplication::processEvents();
        if (!previewPath.isEmpty())
            QVERIFY(window.grab().save(previewPath + ".direct.png"));
        QVERIFY(composer->toPlainText().isEmpty());
        search->clear();
        QTest::mouseClick(conversationList->viewport(), Qt::LeftButton, Qt::NoModifier, firstRect.center());
        QCOMPARE(composer->toPlainText(), QStringLiteral("收到，我先核对一下报告。"));
        window.markConversationRead(group.id, "4");
        QCOMPARE(badge->text(), QStringLiteral("3"));
        window.markConversationRead(peer.id, "4");
        QVERIFY(badge->isHidden());
        window.updateConversationPreview(group.id, "test", now.addSecs(30), 1, "5");
        QCOMPARE(badge->text(), QStringLiteral("1"));
        QVERIFY(badge->isVisible());
        window.groupMembersFailed(group.id);
        const int beforeRetry = requested.size();
        membersButton->click();
        QCOMPARE(requested.size(), beforeRetry + 1);
        window.resetForAccountChange();
        QVERIFY(composer->toPlainText().isEmpty());
        QVERIFY(!composer->isEnabled());
        window.setConnectionStatus(QStringLiteral("离线"));
        if (!previewPath.isEmpty())
            QVERIFY(window.grab().save(previewPath + ".empty.png"));
    }
};

QTEST_MAIN(MainWindowTest)
#include "tst_mainwindow.moc"
