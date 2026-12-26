#include "controllers/AuthController.h"
#include "managers/SessionManager.h"
#include "ui/LoginWindow.h"
#include "ui/Theme.h"

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

class RegistrationTest final : public QObject {
    Q_OBJECT

private slots:
    void chooseAndRemoveAvatar()
    {
        Theme::apply();
        LoginWindow window;
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QString loginPreview = qEnvironmentVariable("GOIM_LOGIN_PREVIEW_PATH");
        if (!loginPreview.isEmpty())
            QVERIFY(window.grab().save(loginPreview));
        window.findChild<QStackedWidget *>()->currentWidget()->findChild<QPushButton *>("linkButton")->click();
        auto *page = window.findChild<QStackedWidget *>()->currentWidget();
        auto *choose = page->findChild<QPushButton *>("chooseAvatar");
        QVERIFY(choose && choose->isVisible());
        QVERIFY(!page->findChild<QLabel *>("avatarPreview")->pixmap().isNull());
        QCOMPARE(choose->palette().color(QPalette::ButtonText), Theme::accent);
        const QString preview = qEnvironmentVariable("GOIM_REGISTER_PREVIEW_PATH");
        if (!preview.isEmpty())
            QVERIFY(window.grab().save(preview));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("avatar.png");
        QImage sample(64, 32, QImage::Format_RGB32);
        sample.fill(Qt::green);
        QVERIFY(sample.save(path));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray original = file.readAll();
        file.close();
        QVERIFY(QMetaObject::invokeMethod(&window, "loadAvatar", Q_ARG(QString, path)));
        QCOMPARE(choose->text(), QStringLiteral("更换头像"));
        auto *message = window.findChild<QLabel *>("formMessage");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("invalid");
        file.close();
        QVERIFY(QMetaObject::invokeMethod(&window, "loadAvatar", Q_ARG(QString, path)));
        QVERIFY(message->isVisible());
        QVERIFY(file.resize(5 * 1024 * 1024 + 1));
        QVERIFY(QMetaObject::invokeMethod(&window, "loadAvatar", Q_ARG(QString, path)));
        QVERIFY(message->text().contains("5 MiB"));

        const auto fields = page->findChildren<QLineEdit *>();
        QCOMPARE(fields.size(), 4);
        fields[0]->setText("tester");
        fields[2]->setText("sample-password");
        fields[3]->setText(fields[2]->text());
        QSignalSpy requests(&window, &LoginWindow::registerRequested);
        auto *submit = page->findChild<QPushButton *>("primaryButton");
        submit->click();
        QCOMPARE(requests.size(), 1);
        QCOMPARE(requests.first()[3].toByteArray(), original);
        page->findChild<QPushButton *>("linkButton")->click();
        submit->click();
        QCOMPARE(requests.size(), 2);
        QVERIFY(requests.last()[3].toByteArray().isEmpty());
        window.registrationSucceeded(true);
        QVERIFY(message->text().contains(QStringLiteral("注册成功")));
        QVERIFY(message->text().contains(QStringLiteral("设置")));
        QVERIFY(fields[2]->text().isEmpty());
    }

    void registration_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::addColumn<QStringList>("expected");
        QTest::addColumn<bool>("failed");
        const QStringList registration{"register"};
        const auto login = registration + QStringList{"login"};
        const auto uploaded = login + QStringList{"avatar", "logout"};
        QTest::newRow("no-avatar") << QStringLiteral("none") << registration << false;
        QTest::newRow("upload") << QStringLiteral("success") << uploaded << false;
        QTest::newRow("upload-failed") << QStringLiteral("upload-error") << uploaded << true;
        QTest::newRow("wrong-user") << QStringLiteral("mismatch") << (login + QStringList{"logout"}) << true;
        QTest::newRow("login-failed") << QStringLiteral("login-error") << login << true;
        QTest::newRow("register-failed") << QStringLiteral("register-error") << registration << false;
    }

    void registration()
    {
        QFETCH(QString, scenario);
        QFETCH(QStringList, expected);
        QFETCH(bool, failed);
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        const QByteArray bytes = QByteArray::fromHex("89504e470d0a1a0a00010203");
        QStringList requests;
        connect(&server, &QTcpServer::newConnection, this, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket, request = QByteArray()]() mutable {
                request += socket->readAll();
                const auto split = request.indexOf("\r\n\r\n");
                if (split < 0)
                    return;
                const auto header = request.left(split);
                const auto body = request.mid(split + 4);
                const auto length = QRegularExpression("Content-Length: (\\d+)", QRegularExpression::CaseInsensitiveOption)
                                        .match(QString::fromLatin1(header));
                QVERIFY(length.hasMatch());
                if (body.size() < length.captured(1).toInt())
                    return;
                const auto path = header.split(' ').at(1);
                const auto action = QString::fromLatin1(path.split('/').last());
                requests << action;
                const bool authenticated = action == "avatar" || action == "logout";
                QCOMPARE(header.toLower().contains("authorization: bearer temporary"), authenticated);
                if (action == "avatar") {
                    QCOMPARE(path, QByteArray("/api/v1/users/me/avatar"));
                    QVERIFY(header.contains("multipart/form-data"));
                    QVERIFY(body.contains("name=\"file\""));
                    QVERIFY(body.contains(bytes));
                } else {
                    QCOMPARE(path, QByteArray("/api/v1/auth/") + action.toLatin1());
                    QVERIFY(!body.contains(bytes));
                }
                QJsonObject data{{"id", "42"}};
                if (action == "login") {
                    data = {{"access_token", "temporary"},
                            {"user", QJsonObject{{"id", scenario == "mismatch" ? "43" : "42"}}}};
                }
                const bool error = scenario == action + "-error" || (action == "avatar" && scenario == "upload-error");
                const QByteArray response = QJsonDocument(QJsonObject{
                    {"code", error ? 1 : 0}, {"message", error ? "error" : "ok"}, {"data", data}
                }).toJson(QJsonDocument::Compact);
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\nContent-Length: "
                              + QByteArray::number(response.size()) + "\r\n\r\n" + response);
                socket->disconnectFromHost();
            });
        });
        HttpClient http(QUrl(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
        SessionManager session;
        AuthController auth(&http, &session);
        QSignalSpy success(&auth, &AuthController::registerSucceeded);
        QSignalSpy errors(&auth, &AuthController::errorOccurred);
        QSignalSpy changed(&session, &SessionManager::sessionChanged);
        QSignalSpy busy(&auth, &AuthController::busyChanged);
        auth.registerAccount("tester", "sample-password", "nickname", scenario == "none" ? QByteArray{} : bytes);
        QTRY_COMPARE(success.size() + errors.size(), 1);
        QTRY_COMPARE(requests, expected);
        QCOMPARE(changed.size(), 0);
        QCOMPARE(busy.size(), 2);
        QVERIFY(!busy.last()[0].toBool());
        if (scenario == "register-error") {
            QCOMPARE(errors.size(), 1);
        } else {
            QCOMPARE(success.size(), 1);
            QCOMPARE(success.first()[0].toBool(), failed);
        }
    }
};

QTEST_MAIN(RegistrationTest)
#include "tst_registration.moc"
