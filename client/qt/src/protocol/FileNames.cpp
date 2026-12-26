#include "protocol/FileNames.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSet>

namespace {
QString sanitizeComponent(QString value)
{
    value = value.trimmed();
    while (value.endsWith(QLatin1Char('.')) || value.endsWith(QLatin1Char(' ')))
        value.chop(1);
    while (value.startsWith(QLatin1Char('.')) || value.startsWith(QLatin1Char(' ')))
        value.remove(0, 1);
    for (QChar &character : value) {
        const ushort code = character.unicode();
        static const QString invalid = QStringLiteral("<>:\"/\\|?*");
        if (code < 0x20 || invalid.contains(character))
            character = QLatin1Char('_');
    }
    if (value.isEmpty())
        return {};

    static const QSet<QString> reserved{
        QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL"),
        QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"), QStringLiteral("COM4"),
        QStringLiteral("COM5"), QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"),
        QStringLiteral("LPT4"), QStringLiteral("LPT5"), QStringLiteral("LPT6"), QStringLiteral("LPT7"),
        QStringLiteral("LPT8"), QStringLiteral("LPT9"),
    };
    const int dot = value.indexOf(QLatin1Char('.'));
    const QString base = (dot >= 0 ? value.left(dot) : value).toUpper();
    if (reserved.contains(base))
        value.prepend(QLatin1Char('_'));

    constexpr int kMaxNameLength = 180;
    if (value.size() > kMaxNameLength) {
        const int extensionDot = value.lastIndexOf(QLatin1Char('.'));
        QString suffix;
        if (extensionDot > 0 && value.size() - extensionDot <= 20)
            suffix = value.mid(extensionDot);
        value = value.left(kMaxNameLength - suffix.size()) + suffix;
    }
    return value;
}
}

QString safeDownloadFileName(const QString &serverFileName, const QString &attachmentId)
{
    QString value = QDir::fromNativeSeparators(serverFileName);
    const int separator = value.lastIndexOf(QLatin1Char('/'));
    if (separator >= 0)
        value = value.mid(separator + 1);
    value = sanitizeComponent(value);
    if (!value.isEmpty())
        return value;
    const QString fallback = QStringLiteral("attachment-%1").arg(attachmentId);
    return sanitizeComponent(fallback);
}

QString uniqueDownloadPath(const QString &directory, const QString &fileName)
{
    const QDir dir(directory);
    const QString safeName = safeDownloadFileName(fileName, QStringLiteral("download"));
    QString candidate = dir.filePath(safeName);
    if (!QFileInfo::exists(candidate))
        return candidate;

    const int dot = safeName.lastIndexOf(QLatin1Char('.'));
    const QString stem = dot > 0 ? safeName.left(dot) : safeName;
    const QString suffix = dot > 0 ? safeName.mid(dot) : QString();
    for (int index = 1; index < 10000; ++index) {
        const QString numbered = QStringLiteral("%1 (%2)%3").arg(stem).arg(index).arg(suffix);
        candidate = dir.filePath(numbered);
        if (!QFileInfo::exists(candidate))
            return candidate;
    }
    return dir.filePath(QStringLiteral("%1-%2%3")
                            .arg(stem, QString::number(QDateTime::currentMSecsSinceEpoch()), suffix));
}
