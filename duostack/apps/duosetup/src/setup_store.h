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

struct AppAccountSummary {
    QString appId;
    bool configured = false;
    bool installed = false;
    QString mode;
    QString apiFlavor;
    QString serverUrl;
    QString profileName;
    QString username;
    QString region;
    QString statusSummary;
};

struct AppCredentialDraft {
    QString appId;
    QString mode;        // duomanga: rest|opds, duotube: piped|ytdlp
    QString apiFlavor;   // duotube: piped|invidious
    QString profileName; // duoguac / duotube label
    QString serverUrl;
    QString username;
    QString secret;      // password for basic/form login apps, or OAuth Bearer token for duospot
    QString region = QStringLiteral("US");
    QString userId;      // resolved user ID (duofin / duobooks)
    QString deviceId;    // consistent Jellyfin deviceId (duofin)
    QString token;       // resolved session/JWT token (duofin / duobooks / duomanga / duospot)
    QString apiKey;      // optional Kavita apiKey
    QString extraId;     // optional profile UUID (duoguac)
    bool clearStaleTokensOnChange = false;
};

class SetupStore {
public:
    static QVector<SuiteAppEntry> catalog();
    static QString configPath();
    static QString applicationsDir();
    static QString desktopFilePath(const QString &appId);

    // Native app config paths (XDG-compliant, exact schema parity with each app)
    static QString appConfigPath(const QString &appId);
    static QString duoGuacProfilesPath();
    static QString duoGuacCredentialsPath();
    static QString resolveExecPath(const QString &appId, const QString &defaultPath = {});

    static QMap<QString, bool> loadEnabledMap();
    static bool saveEnabledMap(const QMap<QString, bool> &enabled, const QString &themeMode = QStringLiteral("midnight"));
    static QString loadThemeMode();

    static bool applyDesktopVisibility(const QMap<QString, bool> &enabled, QString *errorOut = nullptr);
    static void refreshSycocaIfAllowed();

    static AppAccountSummary loadAppSummary(const SuiteAppEntry &entry);
    static QVector<AppAccountSummary> loadAllSummaries();
    static AppCredentialDraft loadDraft(const QString &appId);

    static bool saveAccountDraft(const AppCredentialDraft &draft, QString *errorOut = nullptr);
    static bool clearAppCredentials(const QString &appId, QString *errorOut = nullptr);
};

} // namespace duosetup
