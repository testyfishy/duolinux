#include "setup_store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>

namespace duosetup {

namespace {

QString configBaseDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.config");
    return base;
}

QJsonObject readJsonObjectFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isObject() ? doc.object() : QJsonObject{};
}

QJsonArray readJsonArrayFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isArray() ? doc.array() : QJsonArray{};
}

bool writeJsonDocAtomic(const QString &path, const QJsonDocument &doc, bool ownerOnly = true, QString *errOut = nullptr) {
    const QFileInfo info(path);
    if (!info.dir().mkpath(QStringLiteral("."))) {
        if (errOut) *errOut = QStringLiteral("Failed to create config directory for %1").arg(path);
        return false;
    }
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        if (errOut) *errOut = QStringLiteral("Failed to open %1 for writing").arg(path);
        return false;
    }
    const QByteArray payload = doc.toJson(QJsonDocument::Indented);
    if (out.write(payload) != payload.size() || !out.commit()) {
        if (errOut) *errOut = QStringLiteral("Failed atomic commit on %1").arg(path);
        return false;
    }
    if (ownerOnly)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QString stripTrailingSlashes(QString s) {
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

QString normalizeGuacUrlForStore(const QString &raw) {
    QString s = raw.trimmed();
    if (s.isEmpty())
        return {};
    if (!s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        s.prepend(QStringLiteral("http://"));
    }
    const QUrl parsed(s);
    if (parsed.isValid() && !parsed.host().isEmpty()) {
        QUrl clean;
        clean.setScheme(parsed.scheme().toLower());
        clean.setHost(parsed.host().toLower());
        const int port = parsed.port(-1);
        const int defPort = (clean.scheme() == QLatin1String("https")) ? 443 : 80;
        if (port > 0 && port != defPort)
            clean.setPort(port);
        QString path = parsed.path();
        if (path.isEmpty() || !path.startsWith(QLatin1Char('/')))
            path.prepend(QLatin1Char('/'));
        if (!path.endsWith(QLatin1Char('/')))
            path.append(QLatin1Char('/'));
        clean.setPath(path);
        return clean.toString();
    }
    if (!s.endsWith(QLatin1Char('/')))
        s.append(QLatin1Char('/'));
    return s;
}

bool urlsEquivalentIgnoreSlash(const QString &a, const QString &b) {
    return stripTrailingSlashes(a).compare(stripTrailingSlashes(b), Qt::CaseInsensitive) == 0;
}

QJsonObject selectPrimaryGuacProfile(const QJsonArray &profiles) {
    QJsonObject best;
    qint64 bestTs = -1;
    for (const QJsonValue &v : profiles) {
        if (!v.isObject())
            continue;
        const QJsonObject o = v.toObject();
        const qint64 ts = o.value(QStringLiteral("createdAtMs")).toInteger(0);
        if (best.isEmpty() || ts >= bestTs) {
            best = o;
            bestTs = ts;
        }
    }
    return best;
}

} // namespace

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
         QStringLiteral("YouTube + Music"),
         QStringLiteral("Full YouTube video + Music client with Music-Only switch, SponsorBlock & local subs."),
         QStringLiteral("/usr/local/bin/duotube"), QStringLiteral("AudioVideo;Video;Audio;Music;Player;"), true},
        {QStringLiteral("duospot"), duoshared::AppId::DuoSpot, QStringLiteral("DuoSpot"),
         QStringLiteral("Spotify Client"),
         QStringLiteral("Playlists, albums, Spotify Connect control, and libmpv2 preview playback."),
         QStringLiteral("/usr/local/bin/duospot"), QStringLiteral("AudioVideo;Audio;Music;Player;"), true},
        {QStringLiteral("duoguac"), duoshared::AppId::DuoGuac, QStringLiteral("DuoGuac"),
         QStringLiteral("Apache Guacamole"),
         QStringLiteral("Dual-screen remote desktop client (RDP/VNC/SSH) from OpenMobileGuac."),
         QStringLiteral("/usr/local/bin/duoguac"), QStringLiteral("Network;RemoteAccess;Qt;"), true},
    };
}

QString SetupStore::configPath() {
    return configBaseDir() + QStringLiteral("/duosetup/enabled.json");
}

QString SetupStore::applicationsDir() {
    QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (data.isEmpty())
        data = QDir::homePath() + QStringLiteral("/.local/share");
    return data + QStringLiteral("/applications");
}

QString SetupStore::desktopFilePath(const QString &appId) {
    return applicationsDir() + QLatin1Char('/') + appId + QStringLiteral(".desktop");
}

QString SetupStore::appConfigPath(const QString &appId) {
    const QString base = configBaseDir();
    if (appId == QLatin1String("duofin"))
        return base + QStringLiteral("/duofin/config.json");
    if (appId == QLatin1String("duobooks"))
        return base + QStringLiteral("/duobooks/config.json");
    if (appId == QLatin1String("duomanga"))
        return base + QStringLiteral("/duomanga/config.json");
    if (appId == QLatin1String("duoread"))
        return base + QStringLiteral("/duoread/config.json");
    if (appId == QLatin1String("duotube"))
        return base + QStringLiteral("/duotube/config.json");
    if (appId == QLatin1String("duospot"))
        return base + QStringLiteral("/duospot/config.json");
    if (appId == QLatin1String("duoguac"))
        return duoGuacProfilesPath();
    return {};
}

QString SetupStore::duoGuacProfilesPath() {
    return configBaseDir() + QStringLiteral("/DuoGuac/profiles.json");
}

QString SetupStore::duoGuacCredentialsPath() {
    return configBaseDir() + QStringLiteral("/DuoGuac/credentials.json");
}

QMap<QString, bool> SetupStore::loadEnabledMap() {
    QMap<QString, bool> result;
    for (const auto &item : catalog())
        result.insert(item.id, item.enabledByDefault);

    const QJsonObject root = readJsonObjectFile(configPath());
    const QJsonObject apps = root.value(QStringLiteral("apps")).toObject();
    for (auto it = apps.begin(); it != apps.end(); ++it) {
        if (result.contains(it.key()))
            result[it.key()] = it.value().toBool(true);
    }
    return result;
}

QString SetupStore::loadThemeMode() {
    const QJsonObject root = readJsonObjectFile(configPath());
    return root.value(QStringLiteral("themeMode")).toString(QStringLiteral("amoled"));
}

bool SetupStore::saveEnabledMap(const QMap<QString, bool> &enabled, const QString &themeMode) {
    QJsonObject appsObj;
    for (const auto &item : catalog())
        appsObj.insert(item.id, enabled.value(item.id, item.enabledByDefault));

    QJsonObject root;
    root.insert(QStringLiteral("themeMode"), themeMode);
    root.insert(QStringLiteral("apps"), appsObj);
    return writeJsonDocAtomic(configPath(), QJsonDocument(root), false);
}

QString SetupStore::resolveExecPath(const QString &appId, const QString &defaultPath) {
    if (!defaultPath.isEmpty() && QFileInfo::exists(defaultPath))
        return defaultPath;
    const QString homeLocal = QDir::homePath() + QStringLiteral("/.local/bin/") + appId;
    if (QFileInfo::exists(homeLocal))
        return homeLocal;
    const QString duoLocal = QStringLiteral("/home/duo/.local/bin/") + appId;
    if (QFileInfo::exists(duoLocal))
        return duoLocal;
    const QString sysLocal = QStringLiteral("/usr/local/bin/") + appId;
    if (QFileInfo::exists(sysLocal))
        return sysLocal;
    const QString found = QStandardPaths::findExecutable(appId);
    if (!found.isEmpty())
        return found;
    return defaultPath;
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
        const QString sysPath = QStringLiteral("/usr/share/applications/%1.desktop").arg(item.id);
        const QString sysLocalPath = QStringLiteral("/usr/local/share/applications/%1.desktop").arg(item.id);
        const QString homeAppPath = QDir::homePath() + QStringLiteral("/.local/share/applications/%1.desktop").arg(item.id);
        const QString resolvedExec = resolveExecPath(item.id, item.execPath);
        const bool installed = QFileInfo::exists(resolvedExec);

        QString content;
        bool hadExistingFile = false;
        for (const QString &candPath : {target, sysLocalPath, sysPath, homeAppPath}) {
            if (QFileInfo::exists(candPath)) {
                QFile in(candPath);
                if (in.open(QIODevice::ReadOnly)) {
                    content = QString::fromUtf8(in.readAll());
                    hadExistingFile = !content.trimmed().isEmpty();
                    if (hadExistingFile)
                        break;
                }
            }
        }

        // Never fabricate dead .desktop stubs for uninstalled apps without an existing .desktop entry
        if (!hadExistingFile && !installed) {
            continue;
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
                          .arg(item.name, item.role, resolvedExec, item.id, item.categories);
        }

        // Rebuild lines cleanly placing NoDisplay= strictly inside [Desktop Entry] before any [Desktop Action ...]
        QStringList rebuilt;
        bool inMainGroup = false;
        bool insertedKeys = false;
        const QStringList lines = content.split(QLatin1Char('\n'));
        auto appendManagedKeys = [&rebuilt, &insertedKeys, isOn]() {
            if (!insertedKeys) {
                rebuilt.append(QStringLiteral("NoDisplay=%1").arg(isOn ? QStringLiteral("false") : QStringLiteral("true")));
                rebuilt.append(QStringLiteral("X-DuoSetup-Managed=true"));
                insertedKeys = true;
            }
        };

        for (const QString &rawLine : lines) {
            const QString trimmed = rawLine.trimmed();
            if (trimmed.isEmpty())
                continue;
            if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']'))) {
                if (inMainGroup)
                    appendManagedKeys();
                inMainGroup = (trimmed == QLatin1String("[Desktop Entry]"));
                rebuilt.append(rawLine);
                continue;
            }
            if (inMainGroup && (trimmed.startsWith(QLatin1String("Hidden=")) ||
                                trimmed.startsWith(QLatin1String("NoDisplay=")) ||
                                trimmed.startsWith(QLatin1String("X-DuoSetup-Managed=")))) {
                continue;
            }
            rebuilt.append(rawLine);
        }
        if (inMainGroup)
            appendManagedKeys();

        QSaveFile out(target);
        if (!out.open(QIODevice::WriteOnly)) {
            if (errorOut) *errorOut = QStringLiteral("Failed to write %1").arg(target);
            return false;
        }
        const QByteArray payload = (rebuilt.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8();
        if (out.write(payload) != payload.size() || !out.commit()) {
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
    if (bin.isEmpty())
        return;
    QProcess proc;
    proc.setProgram(bin);
    proc.setArguments({QStringLiteral("--noincremental")});
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("XDG_CURRENT_DESKTOP"), QStringLiteral("KDE"));
    env.insert(QStringLiteral("XDG_MENU_PREFIX"), QStringLiteral("plasma-"));
    proc.setProcessEnvironment(env);
    proc.startDetached();
}

AppAccountSummary SetupStore::loadAppSummary(const SuiteAppEntry &entry) {
    AppAccountSummary s;
    s.appId = entry.id;
    s.installed = QFileInfo::exists(resolveExecPath(entry.id, entry.execPath));

    if (entry.id == QLatin1String("duofin")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(entry.id));
        s.serverUrl = o.value(QStringLiteral("serverUrl")).toString().trimmed();
        s.username = o.value(QStringLiteral("userName")).toString().trimmed();
        const QString tok = o.value(QStringLiteral("accessToken")).toString().trimmed();
        const QString uid = o.value(QStringLiteral("userId")).toString().trimmed();
        s.configured = (!s.serverUrl.isEmpty() && !tok.isEmpty() && !uid.isEmpty());
        if (s.configured)
            s.statusSummary = QStringLiteral("Ready · %1 @ %2").arg(s.username.isEmpty() ? QStringLiteral("Signed in") : s.username, s.serverUrl);
        else if (!s.serverUrl.isEmpty())
            s.statusSummary = QStringLiteral("Server saved (%1) · sign-in pending").arg(s.serverUrl);
        else
            s.statusSummary = QStringLiteral("Not configured");
    } else if (entry.id == QLatin1String("duobooks")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(entry.id));
        s.serverUrl = o.value(QStringLiteral("serverUrl")).toString().trimmed();
        s.username = o.value(QStringLiteral("username")).toString().trimmed();
        const QString tok = o.value(QStringLiteral("token")).toString().trimmed();
        s.configured = (!s.serverUrl.isEmpty() && !tok.isEmpty());
        if (s.configured)
            s.statusSummary = QStringLiteral("Ready · %1 @ %2").arg(s.username.isEmpty() ? QStringLiteral("Signed in") : s.username, s.serverUrl);
        else if (!s.serverUrl.isEmpty())
            s.statusSummary = QStringLiteral("Server saved (%1) · sign-in pending").arg(s.serverUrl);
        else
            s.statusSummary = QStringLiteral("Not configured");
    } else if (entry.id == QLatin1String("duomanga")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(entry.id));
        s.mode = o.value(QStringLiteral("authMode")).toString(QStringLiteral("rest"));
        if (s.mode.compare(QLatin1String("opds"), Qt::CaseInsensitive) == 0) {
            s.mode = QStringLiteral("opds");
            s.serverUrl = o.value(QStringLiteral("opdsUrl")).toString().trimmed();
            s.configured = !s.serverUrl.isEmpty();
            s.statusSummary = s.configured
                                  ? QStringLiteral("Ready · OPDS @ %1").arg(s.serverUrl)
                                  : QStringLiteral("Not configured");
        } else {
            s.mode = QStringLiteral("rest");
            s.serverUrl = o.value(QStringLiteral("serverUrl")).toString().trimmed();
            s.username = o.value(QStringLiteral("username")).toString().trimmed();
            const QString tok = o.value(QStringLiteral("token")).toString().trimmed();
            s.configured = (!s.serverUrl.isEmpty() && !tok.isEmpty());
            if (s.configured)
                s.statusSummary = QStringLiteral("Ready · %1 @ %2").arg(s.username.isEmpty() ? QStringLiteral("Signed in") : s.username, s.serverUrl);
            else if (!s.serverUrl.isEmpty())
                s.statusSummary = QStringLiteral("Server saved (%1) · sign-in pending").arg(s.serverUrl);
            else
                s.statusSummary = QStringLiteral("Not configured");
        }
    } else if (entry.id == QLatin1String("duoread")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(entry.id));
        s.serverUrl = o.value(QStringLiteral("serverUrl")).toString().trimmed();
        s.username = o.value(QStringLiteral("username")).toString().trimmed();
        s.configured = !s.serverUrl.isEmpty();
        if (s.configured)
            s.statusSummary = QStringLiteral("Ready · %1 @ %2").arg(s.username.isEmpty() ? QStringLiteral("Guest") : s.username, s.serverUrl);
        else
            s.statusSummary = QStringLiteral("Not configured");
    } else if (entry.id == QLatin1String("duotube")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(entry.id));
        const QString rawMode = o.value(QStringLiteral("backendMode")).toString(QStringLiteral("piped"));
        s.mode = (rawMode.compare(QLatin1String("ytdlp"), Qt::CaseInsensitive) == 0)
                     ? QStringLiteral("ytdlp")
                     : QStringLiteral("piped");
        const QString rawFlavor = o.value(QStringLiteral("apiFlavor")).toString(QStringLiteral("piped"));
        s.apiFlavor = (rawFlavor.compare(QLatin1String("invidious"), Qt::CaseInsensitive) == 0)
                          ? QStringLiteral("invidious")
                          : QStringLiteral("piped");
        s.serverUrl = o.value(QStringLiteral("serverUrl")).toString().trimmed();
        s.region = o.value(QStringLiteral("region")).toString(QStringLiteral("US")).trimmed();
        if (s.region.isEmpty())
            s.region = QStringLiteral("US");
        if (s.mode == QLatin1String("ytdlp")) {
            const bool hasYtdlp = !QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty();
            s.configured = hasYtdlp && !o.isEmpty();
            s.statusSummary = s.configured
                                  ? QStringLiteral("Ready · Local yt-dlp (%1)").arg(s.region)
                                  : (hasYtdlp ? QStringLiteral("Local yt-dlp available · save to enable")
                                              : QStringLiteral("yt-dlp binary missing on PATH"));
        } else {
            s.configured = !s.serverUrl.isEmpty();
            const QString flavorTag = (s.apiFlavor == QLatin1String("invidious"))
                                          ? QStringLiteral("Invidious")
                                          : QStringLiteral("Piped");
            s.statusSummary = s.configured
                                  ? QStringLiteral("Ready · %1 %2 (%3)").arg(flavorTag, s.serverUrl, s.region)
                                  : QStringLiteral("Not configured");
        }
    } else if (entry.id == QLatin1String("duospot")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(entry.id));
        s.serverUrl = o.value(QStringLiteral("apiBaseUrl")).toString(QStringLiteral("https://api.spotify.com/v1")).trimmed();
        s.username = o.value(QStringLiteral("userDisplayName")).toString().trimmed();
        const QString tok = o.value(QStringLiteral("accessToken")).toString().trimmed();
        s.configured = (!s.serverUrl.isEmpty() && !tok.isEmpty());
        if (s.configured)
            s.statusSummary = QStringLiteral("Ready · %1").arg(s.username.isEmpty() ? QStringLiteral("Bearer token saved") : s.username);
        else
            s.statusSummary = QStringLiteral("Not configured");
    } else if (entry.id == QLatin1String("duoguac")) {
        const QJsonArray profiles = readJsonArrayFile(duoGuacProfilesPath());
        const QJsonObject p = selectPrimaryGuacProfile(profiles);
        s.profileName = p.value(QStringLiteral("name")).toString().trimmed();
        s.serverUrl = p.value(QStringLiteral("baseUrl")).toString().trimmed();
        s.username = p.value(QStringLiteral("username")).toString().trimmed();
        const QString pid = p.value(QStringLiteral("id")).toString();
        const QJsonObject creds = readJsonObjectFile(duoGuacCredentialsPath());
        const bool hasCred = !pid.isEmpty() && creds.contains(pid) &&
                             !creds.value(pid).toObject().value(QStringLiteral("password")).toString().isEmpty();
        s.configured = !s.serverUrl.isEmpty();
        if (s.configured) {
            const QString tag = s.profileName.isEmpty() ? QStringLiteral("Guacamole") : s.profileName;
            const QString authTag = hasCred ? QStringLiteral("credentials saved") : QStringLiteral("prompt on connect");
            s.statusSummary = QStringLiteral("Ready · %1 (%2 · %3)").arg(tag, s.username.isEmpty() ? s.serverUrl : s.username, authTag);
        } else {
            s.statusSummary = QStringLiteral("Not configured");
        }
    }
    return s;
}

QVector<AppAccountSummary> SetupStore::loadAllSummaries() {
    QVector<AppAccountSummary> out;
    const auto list = catalog();
    out.reserve(list.size());
    for (const auto &e : list)
        out.append(loadAppSummary(e));
    return out;
}

AppCredentialDraft SetupStore::loadDraft(const QString &appId) {
    AppCredentialDraft d;
    d.appId = appId;

    if (appId == QLatin1String("duofin")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(appId));
        d.serverUrl = o.value(QStringLiteral("serverUrl")).toString();
        d.username = o.value(QStringLiteral("userName")).toString();
        d.userId = o.value(QStringLiteral("userId")).toString();
        d.deviceId = o.value(QStringLiteral("deviceId")).toString();
        d.token = o.value(QStringLiteral("accessToken")).toString();
    } else if (appId == QLatin1String("duobooks")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(appId));
        d.serverUrl = o.value(QStringLiteral("serverUrl")).toString();
        d.username = o.value(QStringLiteral("username")).toString();
        d.userId = o.value(QStringLiteral("userId")).toString();
        d.token = o.value(QStringLiteral("token")).toString();
    } else if (appId == QLatin1String("duomanga")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(appId));
        d.mode = o.value(QStringLiteral("authMode")).toString(QStringLiteral("rest"));
        d.serverUrl = (d.mode == QLatin1String("opds"))
                          ? o.value(QStringLiteral("opdsUrl")).toString()
                          : o.value(QStringLiteral("serverUrl")).toString();
        d.username = o.value(QStringLiteral("username")).toString();
        d.token = o.value(QStringLiteral("token")).toString();
        d.apiKey = o.value(QStringLiteral("apiKey")).toString();
    } else if (appId == QLatin1String("duoread")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(appId));
        d.serverUrl = o.value(QStringLiteral("serverUrl")).toString();
        d.username = o.value(QStringLiteral("username")).toString();
        d.secret = o.value(QStringLiteral("password")).toString();
    } else if (appId == QLatin1String("duotube")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(appId));
        d.mode = o.value(QStringLiteral("backendMode")).toString(QStringLiteral("piped"));
        d.apiFlavor = o.value(QStringLiteral("apiFlavor")).toString(QStringLiteral("piped"));
        d.serverUrl = o.value(QStringLiteral("serverUrl")).toString();
        d.region = o.value(QStringLiteral("region")).toString(QStringLiteral("US"));
        d.profileName = o.value(QStringLiteral("profileLabel")).toString(QStringLiteral("YouTube + Music"));
    } else if (appId == QLatin1String("duospot")) {
        const QJsonObject o = readJsonObjectFile(appConfigPath(appId));
        d.serverUrl = o.value(QStringLiteral("apiBaseUrl")).toString(QStringLiteral("https://api.spotify.com/v1"));
        d.username = o.value(QStringLiteral("userDisplayName")).toString();
        d.secret = o.value(QStringLiteral("accessToken")).toString();
        d.token = d.secret;
    } else if (appId == QLatin1String("duoguac")) {
        const QJsonArray profiles = readJsonArrayFile(duoGuacProfilesPath());
        const QJsonObject p = selectPrimaryGuacProfile(profiles);
        d.extraId = p.value(QStringLiteral("id")).toString();
        d.profileName = p.value(QStringLiteral("name")).toString();
        d.serverUrl = p.value(QStringLiteral("baseUrl")).toString();
        d.username = p.value(QStringLiteral("username")).toString();
        if (!d.extraId.isEmpty()) {
            const QJsonObject creds = readJsonObjectFile(duoGuacCredentialsPath());
            if (creds.contains(d.extraId)) {
                const QJsonObject entry = creds.value(d.extraId).toObject();
                d.secret = entry.value(QStringLiteral("password")).toString();
                if (d.username.isEmpty())
                    d.username = entry.value(QStringLiteral("username")).toString();
            }
        }
        if (d.profileName.isEmpty())
            d.profileName = QStringLiteral("Home Guacamole");
    }
    return d;
}

bool SetupStore::saveAccountDraft(const AppCredentialDraft &draft, QString *errorOut) {
    const QString &appId = draft.appId;

    if (appId == QLatin1String("duofin")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        const QString oldServer = stripTrailingSlashes(obj.value(QStringLiteral("serverUrl")).toString());
        const QString oldUser = obj.value(QStringLiteral("userName")).toString().trimmed();
        const QString server = stripTrailingSlashes(draft.serverUrl);
        const QString newUser = draft.username.trimmed();
        const bool identityChanged = (!urlsEquivalentIgnoreSlash(oldServer, server) ||
                                      oldUser.compare(newUser, Qt::CaseInsensitive) != 0);
        if (!server.isEmpty())
            obj.insert(QStringLiteral("serverUrl"), server);
        else
            obj.insert(QStringLiteral("serverUrl"), QString());
        if (!draft.token.isEmpty())
            obj.insert(QStringLiteral("accessToken"), draft.token.trimmed());
        else if (draft.clearStaleTokensOnChange && identityChanged)
            obj.insert(QStringLiteral("accessToken"), QString());
        if (!draft.userId.isEmpty())
            obj.insert(QStringLiteral("userId"), draft.userId.trimmed());
        else if (draft.clearStaleTokensOnChange && identityChanged)
            obj.insert(QStringLiteral("userId"), QString());
        if (!newUser.isEmpty())
            obj.insert(QStringLiteral("userName"), newUser);
        if (!draft.deviceId.trimmed().isEmpty())
            obj.insert(QStringLiteral("deviceId"), draft.deviceId.trimmed());
        else if (obj.value(QStringLiteral("deviceId")).toString().trimmed().isEmpty())
            obj.insert(QStringLiteral("deviceId"), QUuid::createUuid().toString(QUuid::WithoutBraces));
        if (!obj.contains(QStringLiteral("themeMode")))
            obj.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
        if (!obj.contains(QStringLiteral("mirrorTopOnKeyboard")))
            obj.insert(QStringLiteral("mirrorTopOnKeyboard"), true);
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }

    if (appId == QLatin1String("duobooks")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        const QString oldServer = stripTrailingSlashes(obj.value(QStringLiteral("serverUrl")).toString());
        const QString oldUser = obj.value(QStringLiteral("username")).toString().trimmed();
        const QString server = stripTrailingSlashes(draft.serverUrl);
        const QString newUser = draft.username.trimmed();
        const bool identityChanged = (!urlsEquivalentIgnoreSlash(oldServer, server) ||
                                      oldUser.compare(newUser, Qt::CaseInsensitive) != 0);
        obj.insert(QStringLiteral("serverUrl"), server);
        if (!draft.token.isEmpty())
            obj.insert(QStringLiteral("token"), draft.token.trimmed());
        else if (draft.clearStaleTokensOnChange && identityChanged)
            obj.insert(QStringLiteral("token"), QString());
        if (!draft.userId.isEmpty())
            obj.insert(QStringLiteral("userId"), draft.userId.trimmed());
        else if (draft.clearStaleTokensOnChange && identityChanged)
            obj.insert(QStringLiteral("userId"), QString());
        if (!newUser.isEmpty())
            obj.insert(QStringLiteral("username"), newUser);
        if (!obj.contains(QStringLiteral("themeMode")))
            obj.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }

    if (appId == QLatin1String("duomanga")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        const QString oldServer = stripTrailingSlashes(obj.value(QStringLiteral("serverUrl")).toString());
        const QString oldUser = obj.value(QStringLiteral("username")).toString().trimmed();
        const QString mode = (draft.mode.compare(QLatin1String("opds"), Qt::CaseInsensitive) == 0)
                                 ? QStringLiteral("opds")
                                 : QStringLiteral("rest");
        obj.insert(QStringLiteral("authMode"), mode);
        if (mode == QLatin1String("opds")) {
            obj.insert(QStringLiteral("opdsUrl"), stripTrailingSlashes(draft.serverUrl));
        } else {
            const QString server = stripTrailingSlashes(draft.serverUrl);
            const QString newUser = draft.username.trimmed();
            const bool identityChanged = (!urlsEquivalentIgnoreSlash(oldServer, server) ||
                                          oldUser.compare(newUser, Qt::CaseInsensitive) != 0);
            obj.insert(QStringLiteral("serverUrl"), server);
            if (!newUser.isEmpty())
                obj.insert(QStringLiteral("username"), newUser);
            if (!draft.token.isEmpty())
                obj.insert(QStringLiteral("token"), draft.token.trimmed());
            else if (draft.clearStaleTokensOnChange && identityChanged)
                obj.insert(QStringLiteral("token"), QString());
            if (!draft.apiKey.isEmpty())
                obj.insert(QStringLiteral("apiKey"), draft.apiKey.trimmed());
            else if (draft.clearStaleTokensOnChange && identityChanged)
                obj.insert(QStringLiteral("apiKey"), QString());
        }
        if (!obj.contains(QStringLiteral("themeMode")))
            obj.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }

    if (appId == QLatin1String("duoread")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("serverUrl"), stripTrailingSlashes(draft.serverUrl));
        obj.insert(QStringLiteral("username"), draft.username.trimmed());
        obj.insert(QStringLiteral("password"), draft.secret);
        if (!obj.contains(QStringLiteral("themeMode")))
            obj.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }

    if (appId == QLatin1String("duotube")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        const QString mode = (draft.mode.compare(QLatin1String("ytdlp"), Qt::CaseInsensitive) == 0)
                                 ? QStringLiteral("ytdlp")
                                 : QStringLiteral("piped");
        obj.insert(QStringLiteral("backendMode"), mode);
        if (mode == QLatin1String("piped")) {
            obj.insert(QStringLiteral("serverUrl"), stripTrailingSlashes(draft.serverUrl));
            const QString flavor = (draft.apiFlavor.compare(QLatin1String("invidious"), Qt::CaseInsensitive) == 0)
                                       ? QStringLiteral("invidious")
                                       : QStringLiteral("piped");
            obj.insert(QStringLiteral("apiFlavor"), flavor);
        } else {
            obj.remove(QStringLiteral("apiFlavor"));
        }
        const QString region = draft.region.trimmed().isEmpty() ? QStringLiteral("US") : draft.region.trimmed().toUpper();
        obj.insert(QStringLiteral("region"), region);
        obj.insert(QStringLiteral("profileLabel"),
                   draft.profileName.trimmed().isEmpty() ? QStringLiteral("YouTube + Music") : draft.profileName.trimmed());
        if (!obj.contains(QStringLiteral("themeMode")))
            obj.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }

    if (appId == QLatin1String("duospot")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        const QString oldBase = stripTrailingSlashes(obj.value(QStringLiteral("apiBaseUrl")).toString());
        QString apiBase = stripTrailingSlashes(draft.serverUrl);
        if (apiBase.isEmpty())
            apiBase = QStringLiteral("https://api.spotify.com/v1");
        obj.insert(QStringLiteral("apiBaseUrl"), apiBase);
        const QString tok = !draft.token.trimmed().isEmpty() ? draft.token.trimmed() : draft.secret.trimmed();
        if (!tok.isEmpty()) {
            obj.insert(QStringLiteral("accessToken"), tok);
        } else if (draft.clearStaleTokensOnChange && !urlsEquivalentIgnoreSlash(oldBase, apiBase)) {
            obj.insert(QStringLiteral("accessToken"), QString());
            obj.insert(QStringLiteral("refreshToken"), QString());
            obj.insert(QStringLiteral("tokenExpiresAtEpoch"), 0);
        } else if (draft.token.trimmed().isEmpty() && draft.secret.trimmed().isEmpty()) {
            obj.insert(QStringLiteral("accessToken"), QString());
        }
        if (!draft.username.trimmed().isEmpty())
            obj.insert(QStringLiteral("userDisplayName"), draft.username.trimmed());
        if (!obj.contains(QStringLiteral("themeMode")))
            obj.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }

    if (appId == QLatin1String("duoguac")) {
        const QString baseUrl = normalizeGuacUrlForStore(draft.serverUrl);
        if (baseUrl.isEmpty()) {
            if (errorOut) *errorOut = QStringLiteral("Guacamole server URL is required");
            return false;
        }
        const QString profPath = duoGuacProfilesPath();
        const QString credPath = duoGuacCredentialsPath();

        QJsonArray profiles = readJsonArrayFile(profPath);
        QJsonObject creds = readJsonObjectFile(credPath);

        int matchIdx = -1;
        const QString wantExtraId = draft.extraId.trimmed();
        if (!wantExtraId.isEmpty()) {
            const QString wantName = draft.profileName.trimmed().isEmpty()
                                         ? QStringLiteral("Home Guacamole")
                                         : draft.profileName.trimmed();
            for (int i = 0; i < profiles.size(); ++i) {
                if (!profiles[i].isObject())
                    continue;
                const QJsonObject p = profiles[i].toObject();
                if (p.value(QStringLiteral("id")).toString() == wantExtraId) {
                    const bool sameHost = urlsEquivalentIgnoreSlash(p.value(QStringLiteral("baseUrl")).toString(), baseUrl);
                    const bool sameName = p.value(QStringLiteral("name")).toString().trimmed().compare(wantName, Qt::CaseInsensitive) == 0;
                    if (sameHost || sameName)
                        matchIdx = i;
                    break;
                }
            }
        }
        if (matchIdx < 0) {
            for (int i = 0; i < profiles.size(); ++i) {
                if (!profiles[i].isObject())
                    continue;
                const QJsonObject p = profiles[i].toObject();
                if (urlsEquivalentIgnoreSlash(p.value(QStringLiteral("baseUrl")).toString(), baseUrl)) {
                    matchIdx = i;
                    break;
                }
            }
        }

        QString profileId;
        if (matchIdx >= 0) {
            const QJsonObject existing = profiles[matchIdx].toObject();
            profileId = existing.value(QStringLiteral("id")).toString();
        }
        if (profileId.isEmpty())
            profileId = QUuid::createUuid().toString(QUuid::WithoutBraces);

        // Preserve existing saved password if user left secret blank while editing host/profile
        QString effectiveSecret = draft.secret;
        if (effectiveSecret.isEmpty() && creds.contains(profileId))
            effectiveSecret = creds.value(profileId).toObject().value(QStringLiteral("password")).toString();

        QJsonObject newEntry;
        newEntry.insert(QStringLiteral("id"), profileId);
        newEntry.insert(QStringLiteral("name"),
                        draft.profileName.trimmed().isEmpty() ? QStringLiteral("Home Guacamole") : draft.profileName.trimmed());
        newEntry.insert(QStringLiteral("baseUrl"), baseUrl);
        newEntry.insert(QStringLiteral("username"), draft.username.trimmed());
        const bool hasSecret = !effectiveSecret.isEmpty();
        newEntry.insert(QStringLiteral("rememberPassword"), hasSecret);
        newEntry.insert(QStringLiteral("createdAtMs"), QDateTime::currentMSecsSinceEpoch());

        if (matchIdx >= 0)
            profiles[matchIdx] = newEntry;
        else
            profiles.append(newEntry);

        if (hasSecret) {
            QJsonObject c;
            c.insert(QStringLiteral("username"), draft.username.trimmed());
            c.insert(QStringLiteral("password"), effectiveSecret);
            creds.insert(profileId, c);
        } else {
            creds.remove(profileId);
        }

        if (!writeJsonDocAtomic(profPath, QJsonDocument(profiles), true, errorOut))
            return false;
        return writeJsonDocAtomic(credPath, QJsonDocument(creds), true, errorOut);
    }

    if (errorOut) *errorOut = QStringLiteral("Unknown app id: %1").arg(appId);
    return false;
}

bool SetupStore::clearAppCredentials(const QString &appId, QString *errorOut) {
    if (appId == QLatin1String("duofin")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("serverUrl"), QString());
        obj.insert(QStringLiteral("accessToken"), QString());
        obj.insert(QStringLiteral("userId"), QString());
        obj.insert(QStringLiteral("userName"), QString());
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }
    if (appId == QLatin1String("duobooks")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("serverUrl"), QString());
        obj.insert(QStringLiteral("token"), QString());
        obj.insert(QStringLiteral("userId"), QString());
        obj.insert(QStringLiteral("username"), QString());
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }
    if (appId == QLatin1String("duomanga")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("serverUrl"), QString());
        obj.insert(QStringLiteral("opdsUrl"), QString());
        obj.insert(QStringLiteral("username"), QString());
        obj.insert(QStringLiteral("token"), QString());
        obj.insert(QStringLiteral("apiKey"), QString());
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }
    if (appId == QLatin1String("duoread")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("serverUrl"), QString());
        obj.insert(QStringLiteral("username"), QString());
        obj.insert(QStringLiteral("password"), QString());
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }
    if (appId == QLatin1String("duotube")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("serverUrl"), QString());
        obj.insert(QStringLiteral("backendMode"), QStringLiteral("piped"));
        obj.insert(QStringLiteral("apiFlavor"), QStringLiteral("piped"));
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }
    if (appId == QLatin1String("duospot")) {
        const QString path = appConfigPath(appId);
        QJsonObject obj = readJsonObjectFile(path);
        obj.insert(QStringLiteral("accessToken"), QString());
        obj.insert(QStringLiteral("refreshToken"), QString());
        obj.insert(QStringLiteral("tokenExpiresAtEpoch"), 0);
        obj.insert(QStringLiteral("userDisplayName"), QString());
        return writeJsonDocAtomic(path, QJsonDocument(obj), true, errorOut);
    }
    if (appId == QLatin1String("duoguac")) {
        const QString profPath = duoGuacProfilesPath();
        const QString credPath = duoGuacCredentialsPath();
        QJsonArray profiles = readJsonArrayFile(profPath);
        QJsonObject creds = readJsonObjectFile(credPath);
        const QJsonObject target = selectPrimaryGuacProfile(profiles);
        const QString pid = target.value(QStringLiteral("id")).toString();
        if (!pid.isEmpty()) {
            QJsonArray kept;
            for (const QJsonValue &v : profiles) {
                if (v.isObject() && v.toObject().value(QStringLiteral("id")).toString() != pid)
                    kept.append(v);
            }
            profiles = kept;
            creds.remove(pid);
        }
        if (!writeJsonDocAtomic(profPath, QJsonDocument(profiles), true, errorOut))
            return false;
        return writeJsonDocAtomic(credPath, QJsonDocument(creds), true, errorOut);
    }
    if (errorOut) *errorOut = QStringLiteral("Unknown app id: %1").arg(appId);
    return false;
}

} // namespace duosetup
