#include "managers/SoundManager.h"

#include "ui/SettingsDialog.h"

#include <QApplication>

namespace {
constexpr qint64 kReceiveCoalesceMs = 700;
}

SoundManager::SoundManager(QObject *parent)
    : QObject(parent)
{
}

void SoundManager::playSent()
{
    if (SettingsDialog::sendSoundEnabled() && SettingsDialog::soundVolume() > 0)
        QApplication::beep();
}

void SoundManager::playReceived()
{
    if (!SettingsDialog::receiveSoundEnabled() || SettingsDialog::soundVolume() <= 0)
        return;
    if (m_lastReceived.isValid() && m_lastReceived.elapsed() < kReceiveCoalesceMs)
        return;
    m_lastReceived.restart();
    QApplication::beep();
}
