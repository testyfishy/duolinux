#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>

namespace duofin {

enum class ThemeMode {
    Amoled,
    Midnight,
};

ThemeMode parseThemeMode(const QString &value);
QString themeModeKey(ThemeMode mode);
QString themeModeDisplayName(ThemeMode mode);

QString deckStyleSheet(ThemeMode mode);
QString stageStyleSheet(ThemeMode mode);

QPixmap renderAppIconPixmap(int size);
QIcon createAppIcon();

} // namespace duofin
