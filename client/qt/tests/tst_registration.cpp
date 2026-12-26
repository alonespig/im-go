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
    void serverSettingsLink()
    {
        LoginWindow window;
        QSignalSpy requested(&window, &LoginWindow::serverSettingsRequested);
        for (auto *button : window.findChildren<QPushButton *>()) {
            if (button->text() == QStringLiteral("服务器设置")) {
                window.setBusy(true);
                button->click();
                QCOMPARE(requested.count(), 0);
                window.setBusy(false);
                button->click();
            }
        }
        QCOMPARE(requested.count(), 1);
    }

    void chooseAndRemoveAvatar()
    {
        Theme::apply();
        LoginWindow window;
        QCOMPARE(QGuiApplication::applicationDisplayName(), QStringLiteral("IM-Go"));
        QCOMPARE(window.windowTitle(), QStringLiteral("IM-Go 登录"));
        for (int size : {16, 32, 64, 256})
            QVERIFY(!window.windowIcon().pixmap(size).isNull());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const QString loginPreview = qEnvironmentVariable("GOIM_LOGIN_PREVIEW_PATH");
        if (!loginPreview.isEmpty())
            QVERIFY(window.grab().save(loginPreview));
        window.findChild<QStackedWidget *>()->currentWidget()->findChild<QPushButton *>("linkButton")->click();
        QCOMPARE(window.windowTitle(), QStringLiteral("IM-Go 注册"));
        auto *page = window.findChild<QStackedWidget *>()->currentWidget();
        auto *choose = page->findChild<QPushButton *>("chooseAvatar");
        QVERIFY(choose && choose->isVisible());
        QVERIFY(page->findChild<QLabel *>("avatarPreview")->isHidden());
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
        QCOMPARE(requests.size(), 1);
        QVERIFY(message->text().contains(QStringLiteral("请选择个人头像")));
        window.registrationSucceeded();
        QVERIFY(message->text().contains(QStringLiteral("注册成功")));
        QVERIFY(fields[2]->text().isEmpty());
    }

    void registration_data()
    {
        QTest::addColumn<QString>("scenario");
        QTest::newRow("no-avatar") << QStringLiteral("none");
        QTest::newRow("success") << QStringLiteral("success");
        QTest::newRow("missing-key") << QStringLiteral("missing-key");
        QTest::newRow("register-failed") << QStringLiteral("register-error");
    }

    void registration()
    {
        QFETCH(QString, scenario);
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
                QCOMPARE(path, QByteArray("/api/v1/auth/register"));
                QVERIFY(!header.toLower().contains("authorization:"));
                const auto payload = QJsonDocument::fromJson(body).object();
                QCOMPARE(QByteArray::fromBase64(payload["avatar"].toString().toLatin1()), bytes);
                QJsonObject data{{"id", "42"}};
                if (scenario != "missing-key")
                    data["avatar_key"] = "avatars/registration/test.png";
                const bool error = scenario == "register-error";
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
        QCOMPARE(changed.size(), 0);
        QCOMPARE(errors.size(), scenario == "success" ? 0 : 1);
        if (scenario == "none") {
            QVERIFY(requests.isEmpty());
            QVERIFY(busy.isEmpty());
            return;
        }
        QCOMPARE(requests, QStringList{"register"});
        QCOMPARE(busy.size(), 2);
        QVERIFY(!busy.last()[0].toBool());
    }
};

QTEST_MAIN(RegistrationTest)
#include "tst_registration.moc"
