#pragma once

#include <QElapsedTimer>
#include <QByteArray>
#include <QObject>

// SoundManager 在缺少 Qt Multimedia 的构建中回退到系统标准提示音，并对高频接收通知聚合。
class SoundManager final : public QObject {
    Q_OBJECT

public:
    explicit SoundManager(QObject *parent = nullptr);

public slots:
    void playSent();
    void playReceived();

private:
    QElapsedTimer m_lastReceived;
    QByteArray m_lastWave;
};
