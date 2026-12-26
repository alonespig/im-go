#pragma once

#include <QColor>
#include <QIcon>

namespace Theme {
// 控件、图标和列表自绘共用的浅色主题。
inline const QColor canvas("#F5F7FB");
inline const QColor surface("#FFFFFF");
inline const QColor text("#1D2636");
inline const QColor secondary("#606D81");
inline const QColor iconColor("#46556C");
inline const QColor line("#E2E7EF");
inline const QColor accent("#1664DA");
inline const QColor selection("#E6EFFF");
inline const QColor hover("#F1F5FB");
inline const QColor outgoing("#DCEAFF");
inline const QColor outgoingBorder("#CFDFFF");
inline const QColor unread("#D43851");
inline const QColor error("#B3263D");
inline const QColor errorFill("#FFF1F2");
inline const QColor errorBorder("#E9AAB1");

void apply();
QPixmap glyph(const QString &name, const QColor &color, int size);
QIcon icon(const QString &name, int size = 20, const QColor &color = iconColor);
}
