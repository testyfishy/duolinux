#pragma once

#include "duo_theme.h"

#include <QMap>
#include <QString>
#include <QVector>

namespace duosetup {

struct SuiteAppEntry {
    QString id;
    duoshared::AppId brandId = duoshared::AppId::DuoFin;
    QString name;
    QString role;
    QString description;
    QString execPath;
    QString categories;
    bool enabledByDefault = true;
};

class SetupStore {
public:
    static QVector<SuiteAppEntry> catalog();
    static QString configPath();
    static QString applicationsDir();
    static QString desktopFilePath(const QString &appId);

    static QMap<QString, bool> loadEnabledMap();
    static bool saveEnabledMap(const QMap<QString, bool> &enabled, const QString &themeMode = QStringLiteral("amoled"));
    static QString loadThemeMode();

    static bool applyDesktopVisibility(const QMap<QString, bool> &enabled, QString *errorOut = nullptr);
    static void refreshSycocaIfAllowed();
};

} // namespace duosetup
