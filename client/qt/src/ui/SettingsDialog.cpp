#include "ui/SettingsDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QVBoxLayout>

namespace {
constexpr auto kSendModeKey = "ui/sendWithCtrlEnter";
constexpr auto kConfirmLogoutKey = "ui/confirmLogout";
constexpr auto kSendSoundKey = "sound/sendEnabled";
constexpr auto kReceiveSoundKey = "sound/receiveEnabled";
constexpr auto kSoundVolumeKey = "sound/volume";
}

SettingsDialog::SettingsDialog(QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(QStringLiteral("设置"));
    setObjectName(QStringLiteral("settingsDialog"));
    setMinimumWidth(420);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(14);
    auto *title = new QLabel(QStringLiteral("输入与退出"), this);
    title->setObjectName(QStringLiteral("dialogSectionTitle"));
    layout->addWidget(title);

    auto *form = new QFormLayout;
    form->setHorizontalSpacing(18);
    form->setVerticalSpacing(12);
    m_sendMode = new QComboBox(this);
    m_sendMode->setObjectName(QStringLiteral("settingsSendMode"));
    m_sendMode->addItem(QStringLiteral("Enter 发送（Shift+Enter 换行）"));
    m_sendMode->addItem(QStringLiteral("Ctrl+Enter 发送（Enter 换行）"));
    m_sendMode->setCurrentIndex(sendWithCtrlEnter() ? 1 : 0);
    m_sendMode->setAccessibleName(QStringLiteral("消息发送快捷键"));
    form->addRow(QStringLiteral("发送消息"), m_sendMode);

    m_confirmLogout = new QCheckBox(QStringLiteral("退出登录前显示确认"), this);
    m_confirmLogout->setObjectName(QStringLiteral("settingsConfirmLogout"));
    m_confirmLogout->setChecked(confirmLogout());
    form->addRow(QStringLiteral("账号"), m_confirmLogout);
    auto *avatarButton = new QPushButton(QStringLiteral("更换头像…"), this);
    avatarButton->setObjectName(QStringLiteral("secondaryButton"));
    connect(avatarButton, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(
            this, QStringLiteral("选择头像"), QString(),
            QStringLiteral("图片 (*.png *.jpg *.jpeg *.gif *.webp)"));
        if (!path.isEmpty())
            emit avatarUploadRequested(path);
    });
    form->addRow(QStringLiteral("个人头像"), avatarButton);
    layout->addLayout(form);

    auto *soundTitle = new QLabel(QStringLiteral("消息通知"), this);
    soundTitle->setObjectName(QStringLiteral("dialogSectionTitle"));
    layout->addWidget(soundTitle);
    auto *soundForm = new QFormLayout;
    m_sendSound = new QCheckBox(QStringLiteral("发送消息后播放轻提示音"), this);
    m_sendSound->setChecked(sendSoundEnabled());
    m_receiveSound = new QCheckBox(QStringLiteral("收到新消息时播放提示音"), this);
    m_receiveSound->setChecked(receiveSoundEnabled());
    m_soundVolume = new QSlider(Qt::Horizontal, this);
    m_soundVolume->setRange(0, 100);
    m_soundVolume->setValue(soundVolume());
    m_soundVolume->setAccessibleName(QStringLiteral("提示音音量"));
    soundForm->addRow(QStringLiteral("发送提示音"), m_sendSound);
    soundForm->addRow(QStringLiteral("接收提示音"), m_receiveSound);
    soundForm->addRow(QStringLiteral("音量"), m_soundVolume);
    layout->addLayout(soundForm);

    auto *hint = new QLabel(
        QStringLiteral("快捷键与通知设置仅保存在本机。"), this);
    hint->setObjectName(QStringLiteral("mutedText"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    auto *saveButton = new QPushButton(QStringLiteral("保存"), buttons);
    saveButton->setObjectName(QStringLiteral("primaryButton"));
    saveButton->setDefault(true);
    buttons->addButton(saveButton, QDialogButtonBox::AcceptRole);
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
        save();
        accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
}

bool SettingsDialog::sendWithCtrlEnter()
{
    return QSettings().value(QLatin1String(kSendModeKey), false).toBool();
}

bool SettingsDialog::confirmLogout()
{
    return QSettings().value(QLatin1String(kConfirmLogoutKey), true).toBool();
}

bool SettingsDialog::sendSoundEnabled()
{
    return QSettings().value(QLatin1String(kSendSoundKey), true).toBool();
}

bool SettingsDialog::receiveSoundEnabled()
{
    return QSettings().value(QLatin1String(kReceiveSoundKey), true).toBool();
}

int SettingsDialog::soundVolume()
{
    return qBound(0, QSettings().value(QLatin1String(kSoundVolumeKey), 30).toInt(), 100);
}

void SettingsDialog::save()
{
    QSettings settings;
    settings.setValue(QLatin1String(kSendModeKey), m_sendMode->currentIndex() == 1);
    settings.setValue(QLatin1String(kConfirmLogoutKey), m_confirmLogout->isChecked());
    settings.setValue(QLatin1String(kSendSoundKey), m_sendSound->isChecked());
    settings.setValue(QLatin1String(kReceiveSoundKey), m_receiveSound->isChecked());
    settings.setValue(QLatin1String(kSoundVolumeKey), m_soundVolume->value());
    settings.sync();
}
