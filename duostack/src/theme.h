#pragma once

#include <QIcon>
#include <QPixmap>
#include <QString>

class QApplication;

namespace duofin {

enum class ThemeMode {
    Midnight,
    SoftDark,
    Amoled = Midnight, // Legacy alias; pure #000000 AMOLED removed for IPS panels
};

ThemeMode parseThemeMode(const QString &value);
ThemeMode toggleThemeMode(ThemeMode mode);
QString themeModeKey(ThemeMode mode);
QString themeModeDisplayName(ThemeMode mode);

QString deckStyleSheet(ThemeMode mode);
QString stageStyleSheet(ThemeMode mode);
void installCheckBoxStyle(QApplication *app);

QPixmap renderAppIconPixmap(int size);
QIcon createAppIcon();

} // namespace duofin
