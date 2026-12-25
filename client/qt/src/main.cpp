#include "controllers/AuthController.h"
#include "managers/SessionManager.h"
#include "models/ConversationModel.h"
#include "network/HttpClient.h"
#include "storage/LocalStore.h"
#include "ui/LoginWindow.h"
#include "ui/MainWindow.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFile>
#include <QMessageBox>
#include <QUrl>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("GoIM"));
    application.setOrganizationName(QStringLiteral("GoIM"));

    QFile themeFile(QStringLiteral(":/theme/theme.qss"));
    if (themeFile.open(QIODevice::ReadOnly | QIODevice::Text))
        application.setStyleSheet(QString::fromUtf8(themeFile.readAll()));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("GoIM Qt 桌面客户端"));
    parser.addHelpOption();
    QCommandLineOption serverOption(QStringList{QStringLiteral("s"), QStringLiteral("server")},
                                    QStringLiteral("GoIM 服务端地址"), QStringLiteral("url"),
                                    QStringLiteral("http://127.0.0.1:8080"));
    parser.addOption(serverOption);
    parser.process(application);

    const QUrl baseUrl(parser.value(serverOption));
    if (!baseUrl.isValid() || baseUrl.scheme().isEmpty()) {
        QMessageBox::critical(nullptr, QStringLiteral("GoIM"), QStringLiteral("服务端地址无效"));
        return 2;
    }

    HttpClient http(baseUrl);
    SessionManager session;
    AuthController auth(&http, &session);
    LocalStore localStore;
    ConversationModel conversations;
    LoginWindow loginWindow;
    MainWindow mainWindow(&conversations);

    QObject::connect(&loginWindow, &LoginWindow::loginRequested, &auth, &AuthController::login);
    QObject::connect(&loginWindow, &LoginWindow::registerRequested, &auth, &AuthController::registerAccount);
    QObject::connect(&auth, &AuthController::busyChanged, &loginWindow, &LoginWindow::setBusy);
    QObject::connect(&auth, &AuthController::errorOccurred, &loginWindow,
                     [&loginWindow](const QString &message) { loginWindow.showMessage(message, true); });
    QObject::connect(&auth, &AuthController::registerSucceeded, &loginWindow, [&loginWindow]() {
        loginWindow.showMessage(QStringLiteral("注册成功，请返回登录"), false);
    });
    QObject::connect(&auth, &AuthController::loginSucceeded, &loginWindow, [&]() {
        QString storeError;
        if (!localStore.openForAccount(session.tokens().user.id, &storeError)) {
            loginWindow.showMessage(QStringLiteral("本地缓存初始化失败：%1").arg(storeError), true);
            auth.logout();
            return;
        }
        mainWindow.setCurrentUser(session.tokens().user);
        mainWindow.setRealtimeStatus(QStringLiteral("已登录，实时连接待 M3"));
        mainWindow.show();
        loginWindow.hide();
    });
    QObject::connect(&mainWindow, &MainWindow::logoutRequested, &mainWindow, [&]() {
        auth.logout();
        localStore.close();
        conversations.clear();
        mainWindow.hide();
        loginWindow.show();
    });

    loginWindow.show();
    return application.exec();
}
