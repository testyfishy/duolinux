#include "setup_store.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

namespace duosetup {

QVector<SuiteAppEntry> SetupStore::catalog() {
    return {
        {QStringLiteral("duofin"), duoshared::AppId::DuoFin, QStringLiteral("DuoFin"),
         QStringLiteral("Jellyfin Video"),
         QStringLiteral("Dual-screen Jellyfin movie & TV streaming (Stage video + Deck controls)."),
         QStringLiteral("/usr/local/bin/duofin"), QStringLiteral("AudioVideo;Video;Player;"), true},
        {QStringLiteral("duobooks"), duoshared::AppId::DuoBooks, QStringLiteral("DuoBooks"),
         QStringLiteral("Audiobookshelf"),
         QStringLiteral("Audiobook library & chapters player with AirPods/PipeWire position sync."),
         QStringLiteral("/usr/local/bin/duobooks"), QStringLiteral("AudioVideo;Audio;"), true},
        {QStringLiteral("duomanga"), duoshared::AppId::DuoManga, QStringLiteral("DuoManga"),
         QStringLiteral("Kavita Manga"),
         QStringLiteral("Kavita OPDS & REST manga/comic reader with continuous/fit modes & offline cache."),
         QStringLiteral("/usr/local/bin/duomanga"), QStringLiteral("Graphics;Viewer;Network;"), true},
        {QStringLiteral("duoread"), duoshared::AppId::DuoRead, QStringLiteral("DuoRead"),
         QStringLiteral("Calibre-Web / EPUB"),
         QStringLiteral("Single-stick EPUB reader with L1/R1/giant chapter nav, bookmarks, and read sync."),
         QStringLiteral("/usr/local/bin/duoread"), QStringLiteral("Office;Viewer;Literature;Network;"), true},
        {QStringLiteral("duotube"), duoshared::AppId::DuoTube, QStringLiteral("DuoTube"),
         QStringLiteral("YouTube Music"),
         QStringLiteral("Split-screen music player via Piped/Invidious instances or local yt-dlp."),
         QStringLiteral("/usr/local/bin/duotube"), QStringLiteral("AudioVideo;Audio;Music;Player;"), true},
        {QStringLiteral("duospot"), duoshared::AppId::DuoSpot, QStringLiteral("DuoSpot"),
         QStringLiteral("Spotify Client"),
         QStringLiteral("Playlists, albums, Spotify Connect control, and libmpv2 preview playback."),
         QStringLiteral("/usr/local/bin/duospot"), QStringLiteral("AudioVideo;Audio;Music;Player;"), true},
    };
}

QString SetupStore::configPath() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/duosetup/enabled.json");
}

QString SetupStore::applicationsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/applications");
}

QString SetupStore::desktopFilePath(const QString &appId) {
    return applicationsDir() + QLatin1Char('/') + appId + QStringLiteral(".desktop");
}

QMap<QString, bool> SetupStore::loadEnabledMap() {
    QMap<QString, bool> result;
    for (const auto &item : catalog())
        result.insert(item.id, item.enabledByDefault);

    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return result;

    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    const QJsonObject apps = root.value(QStringLiteral("apps")).toObject();
    for (auto it = apps.begin(); it != apps.end(); ++it) {
        if (result.contains(it.key()))
            result[it.key()] = it.value().toBool(true);
    }
    return result;
}

QString SetupStore::loadThemeMode() {
    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("amoled");
    return QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("themeMode")).toString(QStringLiteral("amoled"));
}

bool SetupStore::saveEnabledMap(const QMap<QString, bool> &enabled, const QString &themeMode) {
    QDir().mkpath(QFileInfo(configPath()).absolutePath());
    QJsonObject appsObj;
    for (const auto &item : catalog())
        appsObj.insert(item.id, enabled.value(item.id, item.enabledByDefault));

    QJsonObject root;
    root.insert(QStringLiteral("themeMode"), themeMode);
    root.insert(QStringLiteral("apps"), appsObj);

    QFile f(configPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return f.write(QJsonDocument(root).toJson(QJsonDocument::Indented)) >= 0;
}

bool SetupStore::applyDesktopVisibility(const QMap<QString, bool> &enabled, QString *errorOut) {
    const QString appDir = applicationsDir();
    if (!QDir().mkpath(appDir)) {
        if (errorOut) *errorOut = QStringLiteral("Failed to create %1").arg(appDir);
        return false;
    }

    for (const auto &item : catalog()) {
        const bool isOn = enabled.value(item.id, item.enabledByDefault);
        const QString target = desktopFilePath(item.id);
        QString content;
        if (QFileInfo::exists(target)) {
            QFile in(target);
            if (in.open(QIODevice::ReadOnly))
                content = QString::fromUtf8(in.readAll());
        } else {
            const QString sysPath = QStringLiteral("/usr/share/applications/%1.desktop").arg(item.id);
            if (QFileInfo::exists(sysPath)) {
                QFile in(sysPath);
                if (in.open(QIODevice::ReadOnly))
                    content = QString::fromUtf8(in.readAll());
            }
        }

        if (content.trimmed().isEmpty()) {
            content = QStringLiteral(
                          "[Desktop Entry]\n"
                          "Type=Application\n"
                          "Name=%1\n"
                          "Comment=%2\n"
                          "Exec=%3\n"
                          "Icon=%4\n"
                          "Terminal=false\n"
                          "Categories=%5\n"
                          "StartupNotify=true\n")
                          .arg(item.name, item.role, item.execPath, item.id, item.categories);
        }

        QStringList filtered;
        const QStringList lines = content.split(QLatin1Char('\n'));
        for (const QString &rawLine : lines) {
            const QString trimmed = rawLine.trimmed();
            if (trimmed.isEmpty())
                continue;
            if (trimmed.startsWith(QLatin1String("Hidden=")) ||
                trimmed.startsWith(QLatin1String("X-DuoSetup-Managed="))) {
                continue;
            }
            filtered.append(rawLine);
        }
        filtered.append(QStringLiteral("Hidden=%1").arg(isOn ? QStringLiteral("false") : QStringLiteral("true")));
        filtered.append(QStringLiteral("X-DuoSetup-Managed=true"));

        QFile out(target);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (errorOut) *errorOut = QStringLiteral("Failed to write %1").arg(target);
            return false;
        }
        const QByteArray payload = (filtered.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
        if (out.write(payload) != payload.size()) {
            if (errorOut) *errorOut = QStringLiteral("Short write on %1").arg(target);
            return false;
        }
    }
    return true;
}

void SetupStore::refreshSycocaIfAllowed() {
    if (!qEnvironmentVariableIsEmpty("DUOSETUP_SKIP_SYCOCA"))
        return;
    const QString bin = QStandardPaths::findExecutable(QStringLiteral("kbuildsycoca6"));
    if (!bin.isEmpty())
        QProcess::startDetached(bin, {QStringLiteral("--noincremental")});
}

} // namespace duosetup
