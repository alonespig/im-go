#pragma once

#include <QDialog>

class QCheckBox;
class QLabel;
class QSlider;

class SettingsDialog final : public QDialog {
    Q_OBJECT
public:
    explicit SettingsDialog(QWidget *parent = nullptr);

    void setAvatar(const QString &path);
    static bool confirmLogout();
    static bool sendSoundEnabled();
    static bool receiveSoundEnabled();
    static int soundVolume();

signals:
    void avatarUploadRequested(const QString &localPath);

private:
    void save();

    QLabel *m_avatar = nullptr;
    QCheckBox *m_confirmLogout = nullptr;
    QCheckBox *m_sendSound = nullptr;
    QCheckBox *m_receiveSound = nullptr;
    QSlider *m_soundVolume = nullptr;
};
