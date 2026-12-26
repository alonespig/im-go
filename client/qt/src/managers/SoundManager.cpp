#include "managers/SoundManager.h"

#include "ui/SettingsDialog.h"

#include <QApplication>
#include <QPair>
#include <QVector>

#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {
constexpr qint64 kReceiveCoalesceMs = 700;

void appendLE16(QByteArray &data, quint16 value)
{
    data.append(char(value & 0xff));
    data.append(char((value >> 8) & 0xff));
}

void appendLE32(QByteArray &data, quint32 value)
{
    data.append(char(value & 0xff));
    data.append(char((value >> 8) & 0xff));
    data.append(char((value >> 16) & 0xff));
    data.append(char((value >> 24) & 0xff));
}

QByteArray makeWave(const QVector<QPair<int, int>> &notes, int volume)
{
    constexpr int sampleRate = 22050;
    QByteArray pcm;
    const double amplitude = 32767.0 * 0.16 * qBound(0, volume, 100) / 100.0;
    for (const auto &note : notes) {
        const int samples = sampleRate * note.second / 1000;
        const int fade = qMin(samples / 3, sampleRate * 12 / 1000);
        for (int index = 0; index < samples; ++index) {
            double envelope = 1.0;
            if (index < fade)
                envelope = index / double(fade);
            else if (index >= samples - fade)
                envelope = (samples - index - 1) / double(fade);
            const double phase = 2.0 * 3.14159265358979323846 * note.first * index / sampleRate;
            const qint16 sample = qint16(std::sin(phase) * amplitude * envelope);
            appendLE16(pcm, quint16(sample));
        }
        pcm.append(QByteArray(sampleRate * 18 / 1000, '\0'));
    }
    QByteArray wave;
    wave.append("RIFF");
    appendLE32(wave, quint32(36 + pcm.size()));
    wave.append("WAVEfmt ");
    appendLE32(wave, 16);
    appendLE16(wave, 1);
    appendLE16(wave, 1);
    appendLE32(wave, sampleRate);
    appendLE32(wave, sampleRate * 2);
    appendLE16(wave, 2);
    appendLE16(wave, 16);
    wave.append("data");
    appendLE32(wave, quint32(pcm.size()));
    wave.append(pcm);
    return wave;
}

void playWave(QByteArray &storage, const QVector<QPair<int, int>> &notes, int volume)
{
#ifdef Q_OS_WIN
    storage = makeWave(notes, volume);
    PlaySoundA(storage.constData(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#else
    Q_UNUSED(storage)
    Q_UNUSED(notes)
    if (volume > 0)
        QApplication::beep();
#endif
}
}

SoundManager::SoundManager(QObject *parent)
    : QObject(parent)
{
}

void SoundManager::playSent()
{
    const int volume = SettingsDialog::soundVolume();
    if (SettingsDialog::sendSoundEnabled() && volume > 0)
        playWave(m_lastWave, {{620, 65}, {780, 85}}, volume);
}

void SoundManager::playReceived()
{
    if (!SettingsDialog::receiveSoundEnabled() || SettingsDialog::soundVolume() <= 0)
        return;
    if (m_lastReceived.isValid() && m_lastReceived.elapsed() < kReceiveCoalesceMs)
        return;
    m_lastReceived.restart();
    playWave(m_lastWave, {{520, 75}, {660, 105}}, SettingsDialog::soundVolume());
}
