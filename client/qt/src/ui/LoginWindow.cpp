#include "ui/LoginWindow.h"

#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyle>
#include <QVBoxLayout>

LoginWindow::LoginWindow(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("authRoot"));
    setWindowTitle(QStringLiteral("GoIM 登录"));
    setMinimumSize(380, 500);
    resize(420, 540);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(40, 36, 40, 36);
    outer->setSpacing(12);

    auto *title = new QLabel(QStringLiteral("GoIM"), this);
    title->setObjectName(QStringLiteral("authTitle"));
    auto *subtitle = new QLabel(QStringLiteral("登录后开始即时通信"), this);
    subtitle->setObjectName(QStringLiteral("mutedText"));
    outer->addWidget(title);
    outer->addWidget(subtitle);
    outer->addSpacing(16);

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(createLoginPage());
    m_pages->addWidget(createRegisterPage());
    outer->addWidget(m_pages, 1);

    m_message = new QLabel(this);
    m_message->setObjectName(QStringLiteral("formMessage"));
    m_message->setWordWrap(true);
    m_message->hide();
    outer->addWidget(m_message);
}

QWidget *LoginWindow::createLoginPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);

    auto *usernameLabel = new QLabel(QStringLiteral("用户名"), page);
    m_loginUsername = new QLineEdit(page);
    m_loginUsername->setPlaceholderText(QStringLiteral("3–32 位字母、数字或 . _ -"));
    m_loginUsername->setClearButtonEnabled(true);
    auto *passwordLabel = new QLabel(QStringLiteral("密码"), page);
    m_loginPassword = new QLineEdit(page);
    m_loginPassword->setEchoMode(QLineEdit::Password);
    m_loginPassword->setPlaceholderText(QStringLiteral("至少 8 位"));

    m_loginButton = new QPushButton(QStringLiteral("登录"), page);
    m_loginButton->setObjectName(QStringLiteral("primaryButton"));
    m_loginButton->setDefault(true);
    auto *registerLink = new QPushButton(QStringLiteral("还没有账号？注册"), page);
    registerLink->setObjectName(QStringLiteral("linkButton"));

    layout->addWidget(usernameLabel);
    layout->addWidget(m_loginUsername);
    layout->addSpacing(4);
    layout->addWidget(passwordLabel);
    layout->addWidget(m_loginPassword);
    layout->addSpacing(10);
    layout->addWidget(m_loginButton);
    layout->addWidget(registerLink, 0, Qt::AlignHCenter);
    layout->addStretch();

    connect(m_loginButton, &QPushButton::clicked, this, &LoginWindow::submitLogin);
    connect(m_loginPassword, &QLineEdit::returnPressed, this, &LoginWindow::submitLogin);
    connect(registerLink, &QPushButton::clicked, this, [this]() { switchPage(1); });
    return page;
}

QWidget *LoginWindow::createRegisterPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    auto addField = [page, layout](const QString &label, QLineEdit *field) {
        layout->addWidget(new QLabel(label, page));
        layout->addWidget(field);
    };

    m_registerUsername = new QLineEdit(page);
    m_registerUsername->setPlaceholderText(QStringLiteral("登录用户名"));
    m_registerNickname = new QLineEdit(page);
    m_registerNickname->setPlaceholderText(QStringLiteral("可留空，默认使用用户名"));
    m_registerPassword = new QLineEdit(page);
    m_registerPassword->setEchoMode(QLineEdit::Password);
    m_registerPassword->setPlaceholderText(QStringLiteral("8–72 字节"));
    m_registerConfirm = new QLineEdit(page);
    m_registerConfirm->setEchoMode(QLineEdit::Password);
    m_registerConfirm->setPlaceholderText(QStringLiteral("再次输入密码"));

    addField(QStringLiteral("用户名"), m_registerUsername);
    addField(QStringLiteral("昵称"), m_registerNickname);
    addField(QStringLiteral("密码"), m_registerPassword);
    addField(QStringLiteral("确认密码"), m_registerConfirm);

    m_registerButton = new QPushButton(QStringLiteral("创建账号"), page);
    m_registerButton->setObjectName(QStringLiteral("primaryButton"));
    auto *backLink = new QPushButton(QStringLiteral("返回登录"), page);
    backLink->setObjectName(QStringLiteral("linkButton"));
    layout->addWidget(m_registerButton);
    layout->addWidget(backLink, 0, Qt::AlignHCenter);
    layout->addStretch();

    connect(m_registerButton, &QPushButton::clicked, this, &LoginWindow::submitRegistration);
    connect(backLink, &QPushButton::clicked, this, [this]() { switchPage(0); });
    return page;
}

void LoginWindow::submitLogin()
{
    if (m_busy)
        return;
    const QString username = m_loginUsername->text().trimmed();
    if (username.isEmpty() || m_loginPassword->text().isEmpty()) {
        showMessage(QStringLiteral("请输入用户名和密码"), true);
        return;
    }
    showMessage(QString(), false);
    emit loginRequested(username, m_loginPassword->text());
}

void LoginWindow::submitRegistration()
{
    if (m_busy)
        return;
    const QString username = m_registerUsername->text().trimmed();
    if (username.isEmpty() || m_registerPassword->text().isEmpty()) {
        showMessage(QStringLiteral("请输入用户名和密码"), true);
        return;
    }
    if (m_registerPassword->text() != m_registerConfirm->text()) {
        showMessage(QStringLiteral("两次输入的密码不一致"), true);
        return;
    }
    showMessage(QString(), false);
    emit registerRequested(username, m_registerPassword->text(), m_registerNickname->text().trimmed());
}

void LoginWindow::switchPage(int index)
{
    showMessage(QString(), false);
    m_pages->setCurrentIndex(index);
    resize(width(), index == 0 ? 540 : 620);
}

void LoginWindow::setBusy(bool busy)
{
    m_busy = busy;
    m_loginButton->setEnabled(!busy);
    m_registerButton->setEnabled(!busy);
    m_loginButton->setText(busy ? QStringLiteral("请稍候…") : QStringLiteral("登录"));
    m_registerButton->setText(busy ? QStringLiteral("请稍候…") : QStringLiteral("创建账号"));
}

void LoginWindow::showMessage(const QString &message, bool error)
{
    m_message->setProperty("error", error);
    m_message->style()->unpolish(m_message);
    m_message->style()->polish(m_message);
    m_message->setText(message);
    m_message->setVisible(!message.isEmpty());
}

void LoginWindow::registrationSucceeded()
{
    m_loginUsername->setText(m_registerUsername->text().trimmed());
    m_loginPassword->clear();
    m_registerPassword->clear();
    m_registerConfirm->clear();
    switchPage(0);
    showMessage(QStringLiteral("注册成功，请使用新账号登录"), false);
}
