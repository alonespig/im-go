#include "ui/LoginWindow.h"

#include <QBuffer>
#include <QFile>
#include <QFileDialog>
#include <QImageReader>
#include <QPainter>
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
    setMinimumSize(380, 420);
    resize(420, 440);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(36, 28, 36, 24);
    outer->setSpacing(12);

    m_title = new QLabel(QStringLiteral("登录 GoIM"), this);
    m_title->setObjectName(QStringLiteral("authTitle"));
    outer->addWidget(m_title);
    outer->addSpacing(4);

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(createLoginPage());
    m_pages->addWidget(createRegisterPage());
    m_pages->widget(1)->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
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

    auto *avatarRow = new QHBoxLayout;
    avatarRow->setSpacing(12);
    m_avatarPreview = new QLabel(page);
    m_avatarPreview->setObjectName(QStringLiteral("avatarPreview"));
    m_avatarPreview->setFixedSize(56, 56);
    m_avatarPreview->setAlignment(Qt::AlignCenter);
    avatarRow->addWidget(m_avatarPreview);
    auto *options = new QVBoxLayout;
    options->setSpacing(4);
    options->addWidget(new QLabel(QStringLiteral("个人头像（选填）"), page));
    auto *actions = new QHBoxLayout;
    m_chooseAvatar = new QPushButton(page);
    m_chooseAvatar->setObjectName(QStringLiteral("chooseAvatar"));
    m_removeAvatar = new QPushButton(QStringLiteral("移除"), page);
    m_removeAvatar->setObjectName(QStringLiteral("linkButton"));
    actions->addWidget(m_chooseAvatar);
    actions->addWidget(m_removeAvatar);
    actions->addStretch();
    options->addLayout(actions);
    const bool supportsWebP = QImageReader::supportedImageFormats().contains("webp");
    auto *hint = new QLabel(supportsWebP ? QStringLiteral("PNG、JPEG、GIF、WebP，最大 5 MiB")
                                         : QStringLiteral("PNG、JPEG、GIF，最大 5 MiB"), page);
    hint->setObjectName(QStringLiteral("mutedText"));
    hint->setWordWrap(true);
    options->addWidget(hint);
    avatarRow->addLayout(options, 1);
    layout->addLayout(avatarRow);
    layout->addSpacing(4);
    clearAvatar();
    connect(m_chooseAvatar, &QPushButton::clicked, this, [this, supportsWebP]() {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择个人头像"), {},
            supportsWebP ? QStringLiteral("图片 (*.png *.jpg *.jpeg *.gif *.webp)")
                         : QStringLiteral("图片 (*.png *.jpg *.jpeg *.gif)"));
        if (!path.isEmpty())
            loadAvatar(path);
    });
    connect(m_removeAvatar, &QPushButton::clicked, this, [this]() {
        clearAvatar();
        showMessage({}, false);
    });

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
    connect(m_registerConfirm, &QLineEdit::returnPressed, this, &LoginWindow::submitRegistration);
    connect(backLink, &QPushButton::clicked, this, [this]() { switchPage(0); });
    return page;
}

void LoginWindow::clearAvatar()
{
    m_avatar.clear();
    m_chooseAvatar->setText(QStringLiteral("从本机选择头像"));
    m_removeAvatar->hide();
    QPixmap icon(48, 48);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#47675E"), 3, Qt::SolidLine, Qt::RoundCap));
    painter.drawEllipse(QPoint(24, 16), 7, 7);
    painter.drawArc(QRect(10, 27, 28, 24), 0, 180 * 16);
    painter.end();
    icon.setDevicePixelRatio(2);
    m_avatarPreview->setPixmap(icon);
}

void LoginWindow::loadAvatar(const QString &path)
{
    constexpr qint64 maxBytes = 5 * 1024 * 1024;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        showMessage(QStringLiteral("无法读取所选图片"), true);
        return;
    }
    QByteArray bytes = file.read(maxBytes + 1);
    if (bytes.size() > maxBytes) {
        showMessage(QStringLiteral("头像不能超过 5 MiB"), true);
        return;
    }
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QByteArray format = reader.format().toLower();
    const QSize size = reader.size();
    if ((format != "png" && format != "jpeg" && format != "gif" && format != "webp")
        || size.isEmpty() || file.error() != QFile::NoError) {
        showMessage(QStringLiteral("无法预览此图片，请检查文件或更换格式"), true);
        return;
    }
    if (size.width() > 12000 || size.height() > 12000 || qint64(size.width()) * size.height() > 40000000) {
        showMessage(QStringLiteral("图片尺寸过大，请缩小后重试"), true);
        return;
    }
    if (qMin(size.width(), size.height()) > 160)
        reader.setScaledSize(size.scaled(160, 160, Qt::KeepAspectRatioByExpanding));
    const QImage image = reader.read();
    if (image.isNull()) {
        showMessage(QStringLiteral("无法解码所选图片，请更换头像"), true);
        return;
    }
    const int side = qMin(image.width(), image.height());
    const QImage square = image.copy((image.width() - side) / 2, (image.height() - side) / 2, side, side);
    QPixmap preview = QPixmap::fromImage(square.scaled(108, 108, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    preview.setDevicePixelRatio(2);
    m_avatarPreview->setPixmap(preview);
    // 上传预览时读取的原始内容，避免提交时路径指向其他文件。
    m_avatar = std::move(bytes);
    m_removeAvatar->show();
    m_chooseAvatar->setText(QStringLiteral("更换头像"));
    showMessage({}, false);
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
    emit registerRequested(username, m_registerPassword->text(), m_registerNickname->text().trimmed(), m_avatar);
}

void LoginWindow::switchPage(int index)
{
    showMessage(QString(), false);
    if (index == 0) {
        clearAvatar();
        m_registerPassword->clear();
        m_registerConfirm->clear();
    }
    setWindowTitle(index == 0 ? QStringLiteral("GoIM 登录") : QStringLiteral("GoIM 注册"));
    m_title->setText(index == 0 ? QStringLiteral("登录 GoIM") : QStringLiteral("注册"));
    m_pages->currentWidget()->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Ignored);
    m_pages->setCurrentIndex(index);
    m_pages->currentWidget()->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    resize(width(), index == 0 ? 440 : 570);
}

void LoginWindow::setBusy(bool busy)
{
    m_busy = busy;
    m_pages->setEnabled(!busy);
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

void LoginWindow::registrationSucceeded(bool avatarFailed)
{
    m_loginUsername->setText(m_registerUsername->text().trimmed());
    m_loginPassword->clear();
    switchPage(0);
    showMessage(avatarFailed ? QStringLiteral("注册成功，头像上传未完成。请登录后在设置中更换头像。")
                             : QStringLiteral("注册成功，请使用新账号登录"), avatarFailed);
}
