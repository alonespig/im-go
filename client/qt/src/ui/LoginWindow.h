#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;

class LoginWindow final : public QWidget {
    Q_OBJECT

public:
    explicit LoginWindow(QWidget *parent = nullptr);

    void setBusy(bool busy);
    void showMessage(const QString &message, bool error);
    void registrationSucceeded();

signals:
    void serverSettingsRequested();
    void loginRequested(const QString &username, const QString &password);
    void registerRequested(const QString &username, const QString &password, const QString &nickname,
                           const QByteArray &avatar);

private slots:
    void loadAvatar(const QString &path);

private:
    void clearAvatar();
    QLabel *m_title = nullptr;
    QLabel *m_avatarPreview = nullptr;
    QPushButton *m_chooseAvatar = nullptr;
    QPushButton *m_removeAvatar = nullptr;
    QByteArray m_avatar;
    QWidget *createLoginPage();
    QWidget *createRegisterPage();
    void submitLogin();
    void submitRegistration();
    void switchPage(int index);

    QStackedWidget *m_pages = nullptr;
    QLineEdit *m_loginUsername = nullptr;
    QLineEdit *m_loginPassword = nullptr;
    QPushButton *m_loginButton = nullptr;
    QLineEdit *m_registerUsername = nullptr;
    QLineEdit *m_registerNickname = nullptr;
    QLineEdit *m_registerPassword = nullptr;
    QLineEdit *m_registerConfirm = nullptr;
    QPushButton *m_registerButton = nullptr;
    QLabel *m_message = nullptr;
    bool m_busy = false;
};
