#include "ui/Theme.h"

#include <QApplication>
#include <QFile>
#include <QPainter>
#include <QPalette>
#include <QPixmapCache>
#include <QStyleHints>
#include <QSvgRenderer>

void Theme::apply()
{
    QGuiApplication::setApplicationDisplayName(QStringLiteral("IM-Go"));
    QApplication::setWindowIcon(QIcon(QStringLiteral(":/theme/im-go.svg")));
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, canvas);
    palette.setColor(QPalette::Base, surface);
    palette.setColor(QPalette::AlternateBase, hover);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::Button, surface);
    palette.setColor(QPalette::PlaceholderText, secondary);
    palette.setColor(QPalette::Mid, line);
    palette.setColor(QPalette::Highlight, accent);
    palette.setColor(QPalette::Accent, accent);
    palette.setColor(QPalette::HighlightedText, surface);
    palette.setColor(QPalette::Link, accent);
    for (const auto role : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
        palette.setColor(QPalette::Disabled, role, secondary);
    QApplication::setPalette(palette);

    QFile file(QStringLiteral(":/theme/theme.qss"));
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString sheet = QString::fromUtf8(file.readAll());
        sheet.replace(QStringLiteral("@secondary"), secondary.name());
        sheet.replace(QStringLiteral("@selection"), selection.name());
        sheet.replace(QStringLiteral("@error"), error.name());
        qApp->setStyleSheet(sheet);
    }
}

QPixmap Theme::glyph(const QString &name, const QColor &color, int size)
{
    const QString key = QStringLiteral("goim/%1/%2/%3").arg(name, color.name()).arg(size);
    QPixmap result;
    if (QPixmapCache::find(key, &result))
        return result;

    QSvgRenderer renderer(QStringLiteral(":/icons/%1.svg").arg(name));
    if (!renderer.isValid())
        return {};
    result = QPixmap(size * 2, size * 2);
    result.fill(Qt::transparent);
    QPainter painter(&result);
    renderer.render(&painter);
    painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
    painter.fillRect(result.rect(), color);
    painter.end();
    result.setDevicePixelRatio(2);
    QPixmapCache::insert(key, result);
    return result;
}

QIcon Theme::icon(const QString &name, int size, const QColor &color)
{
    return QIcon(glyph(name, color, size));
}
