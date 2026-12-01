#include "kavita_config.h"
#include "duo_chapter_pack.h"
#include "duo_paths.h"
#include "duo_sqlite_store.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <mutex>

namespace duomanga {

namespace {

duoshared::DuoSqliteStore &offlineIndexStore() {
    static duoshared::DuoSqliteStore s_store;
    static std::mutex s_openMu;
    std::lock_guard<std::mutex> lk(s_openMu);
    const QString path = KavitaConfigStore::offlineDbPath();
    if (!s_store.isOpen() || s_store.dbPath() != path) {
        QDir().mkpath(QFileInfo(path).absolutePath());
        s_store.open(path);
    }
    return s_store;
}

QJsonObject chapterToJson(const KavitaChapter &chapter, const QString &key) {
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), chapter.id);
    obj.insert(QStringLiteral("volumeId"), chapter.volumeId);
    obj.insert(QStringLiteral("seriesId"), chapter.seriesId);
    obj.insert(QStringLiteral("libraryId"), chapter.libraryId);
    obj.insert(QStringLiteral("seriesTitle"), chapter.seriesTitle);
    obj.insert(QStringLiteral("volumeName"), chapter.volumeName);
    obj.insert(QStringLiteral("number"), chapter.number);
    obj.insert(QStringLiteral("title"), chapter.title);
    obj.insert(QStringLiteral("pages"), chapter.pages);
    obj.insert(QStringLiteral("pagesRead"), chapter.pagesRead);
    obj.insert(QStringLiteral("format"), chapter.format);
    obj.insert(QStringLiteral("offlineKey"), key);
    obj.insert(QStringLiteral("externalBackend"), chapter.externalBackend);
    if (!chapter.offlineCbzPath.isEmpty())
        obj.insert(QStringLiteral("offlineCbzPath"), chapter.offlineCbzPath);
    if (!chapter.offlineDir.isEmpty())
        obj.insert(QStringLiteral("offlineDir"), chapter.offlineDir);
    return obj;
}

KavitaChapter chapterFromJson(const QJsonObject &obj, const QString &fallbackKey) {
    KavitaChapter ch;
    ch.id = obj.value(QStringLiteral("id")).toInt();
    ch.volumeId = obj.value(QStringLiteral("volumeId")).toInt();
    ch.seriesId = obj.value(QStringLiteral("seriesId")).toInt();
    ch.libraryId = obj.value(QStringLiteral("libraryId")).toInt();
    ch.seriesTitle = obj.value(QStringLiteral("seriesTitle")).toString();
    ch.volumeName = obj.value(QStringLiteral("volumeName")).toString();
    ch.number = obj.value(QStringLiteral("number")).toString();
    ch.title = obj.value(QStringLiteral("title")).toString();
    ch.pages = obj.value(QStringLiteral("pages")).toInt();
    ch.pagesRead = obj.value(QStringLiteral("pagesRead")).toInt();
    ch.format = obj.value(QStringLiteral("format")).toInt();
    ch.offlineKey = obj.value(QStringLiteral("offlineKey")).toString(fallbackKey);
    ch.externalBackend = obj.value(QStringLiteral("externalBackend")).toString();
    ch.offlineCbzPath = obj.value(QStringLiteral("offlineCbzPath")).toString();
    ch.offlineDir = obj.value(QStringLiteral("offlineDir")).toString();
    return ch;
}

QString sanitizeKey(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("chapter") : out;
}

QJsonObject readJsonObj(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeJsonObj(const QString &path, const QJsonObject &obj, bool secret = false) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (f.write(data) != data.size() || !f.commit())
        return false;
    if (secret)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

} // namespace

QString KavitaConfigStore::configPath() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duomanga")) + QStringLiteral("/config.json");
}

QString KavitaConfigStore::coverCacheDir() {
    const QString dir = duoshared::DuoPaths::appCacheDir(QStringLiteral("duomanga")) + QStringLiteral("/covers");
    QDir().mkpath(dir);
    return dir;
}

QString KavitaConfigStore::offlineRootDir() {
    return duoshared::DuoPaths::mangaDir();
}

QString KavitaConfigStore::offlineDbPath() {
    return offlineRootDir() + QStringLiteral("/duomanga_offline.db");
}

QString KavitaConfigStore::chapterOfflineDir(const QString &offlineKey) {
    return offlineRootDir() + QLatin1Char('/') + sanitizeKey(offlineKey);
}

QString KavitaConfigStore::chapterCbzPath(const QString &offlineKey) {
    return offlineRootDir() + QLatin1Char('/') + sanitizeKey(offlineKey) + QStringLiteral(".cbz");
}

QString KavitaConfigStore::offlinePagePath(const QString &offlineDir, int pageIdx) {
    if (offlineDir.isEmpty() || pageIdx < 0)
        return {};
    const QString padded = QStringLiteral("%1").arg(pageIdx, 4, 10, QLatin1Char('0'));
    for (const char *ext : {".img", ".png", ".jpg", ".webp"}) {
        const QString p = offlineDir + QStringLiteral("/page_") + padded + QLatin1String(ext);
        if (QFileInfo::exists(p))
            return p;
    }
    return offlineDir + QStringLiteral("/page_") + padded + QStringLiteral(".img");
}

QString KavitaConfigStore::jsPluginsRootDir() {
    return duoshared::DuoPaths::mangaPluginsDir();
}

QString KavitaConfigStore::jsLibraryDir(const QString &libraryId) {
    const QString dir = jsPluginsRootDir() + QLatin1Char('/') + sanitizeKey(libraryId);
    QDir().mkpath(dir);
    return dir;
}

QString KavitaConfigStore::jsPluginFile(const QString &libraryId, const QString &extId) {
    const QString dir = jsLibraryDir(libraryId) + QStringLiteral("/plugins/") + sanitizeKey(extId);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/index.js");
}

QString KavitaConfigStore::jsPluginPrefsFile(const QString &libraryId, const QString &extId) {
    const QString dir = jsLibraryDir(libraryId) + QStringLiteral("/prefs");
    QDir().mkpath(dir);
    return dir + QLatin1Char('/') + sanitizeKey(extId) + QStringLiteral(".json");
}

QString KavitaConfigStore::jsInstalledPluginsFile(const QString &libraryId) {
    return jsLibraryDir(libraryId) + QStringLiteral("/installed_plugins.json");
}

QString KavitaConfigStore::jsSavedMangaFile(const QString &libraryId) {
    return jsLibraryDir(libraryId) + QStringLiteral("/saved_manga.json");
}

KavitaConfig KavitaConfigStore::load() {
    KavitaConfig cfg;
    const QJsonObject obj = readJsonObj(configPath());
    if (obj.isEmpty())
        return cfg;

    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    cfg.authMode = obj.value(QStringLiteral("authMode")).toString(QStringLiteral("rest"));
    cfg.opdsUrl = obj.value(QStringLiteral("opdsUrl")).toString();
    cfg.username = obj.value(QStringLiteral("username")).toString();
    cfg.token = obj.value(QStringLiteral("token")).toString();
    cfg.apiKey = obj.value(QStringLiteral("apiKey")).toString();
    cfg.themeMode = obj.value(QStringLiteral("themeMode")).toString(QStringLiteral("amoled"));
    cfg.canvasTheme = obj.value(QStringLiteral("canvasTheme")).toString(QStringLiteral("softdark"));
    cfg.viewMode = obj.value(QStringLiteral("viewMode")).toString(QStringLiteral("continuous"));
    cfg.readingDirection = obj.value(QStringLiteral("readingDirection")).toString(QStringLiteral("rtl"));
    cfg.scrollStick = obj.value(QStringLiteral("scrollStick")).toString(QStringLiteral("right"));
    cfg.dpadScrollMode = obj.value(QStringLiteral("dpadScrollMode")).toString(QStringLiteral("smooth"));
    cfg.pageDpadMode = obj.value(QStringLiteral("pageDpadMode")).toString(QStringLiteral("lr_only"));
    cfg.downloadConcurrency = obj.value(QStringLiteral("downloadConcurrency")).toString(QStringLiteral("smart"));
    cfg.warmthPreset = obj.value(QStringLiteral("warmthPreset")).toString(QStringLiteral("neutral"));
    cfg.autoCropMargins = obj.value(QStringLiteral("autoCropMargins")).toBool(true);
    cfg.antiMoireFilter = obj.value(QStringLiteral("antiMoireFilter")).toBool(true);
    cfg.crispInkBoost = obj.value(QStringLiteral("crispInkBoost")).toBool(false);
    cfg.smartSpreadSplit = obj.value(QStringLiteral("smartSpreadSplit")).toBool(true);
    cfg.grayscaleFastPath = obj.value(QStringLiteral("grayscaleFastPath")).toBool(true);
    cfg.autoSleepBottomDeck = obj.value(QStringLiteral("autoSleepBottomDeck")).toBool(true);
    cfg.continuousChapters = obj.value(QStringLiteral("continuousChapters")).toBool(true);
    cfg.scrollSpeed = std::clamp(obj.value(QStringLiteral("scrollSpeed")).toInt(5), 1, 10);
    cfg.autoScrollSpeed = std::clamp(obj.value(QStringLiteral("autoScrollSpeed")).toInt(3), 1, 10);
    cfg.stickAcceleration = std::clamp(obj.value(QStringLiteral("stickAcceleration")).toInt(50), 0, 100);
    cfg.zoomPercent = std::clamp(obj.value(QStringLiteral("zoomPercent")).toInt(100), 100, 175);
    cfg.mirrorTopOnKeyboard = obj.value(QStringLiteral("mirrorTopOnKeyboard")).toBool(true);
    cfg.activeLibraryId = obj.value(QStringLiteral("activeLibraryId")).toString();

    for (const QJsonValue &lv : obj.value(QStringLiteral("libraries")).toArray()) {
        const QJsonObject lo = lv.toObject();
        MangaLibraryProfile p;
        p.id = lo.value(QStringLiteral("id")).toString();
        p.name = lo.value(QStringLiteral("name")).toString();
        p.type = parseMangaLibraryType(lo.value(QStringLiteral("type")).toString());
        p.serverUrl = lo.value(QStringLiteral("serverUrl")).toString();
        p.authMode = lo.value(QStringLiteral("authMode")).toString(QStringLiteral("rest"));
        p.opdsUrl = lo.value(QStringLiteral("opdsUrl")).toString();
        p.username = lo.value(QStringLiteral("username")).toString();
        p.password = lo.value(QStringLiteral("password")).toString();
        p.token = lo.value(QStringLiteral("token")).toString();
        p.apiKey = lo.value(QStringLiteral("apiKey")).toString();
        for (const QJsonValue &rv : lo.value(QStringLiteral("repoUrls")).toArray()) {
            const QString u = rv.toString().trimmed();
            if (!u.isEmpty())
                p.repoUrls.append(u);
        }
        if (!p.id.isEmpty() && !p.name.isEmpty())
            cfg.libraries.append(p);
    }

    // Seamless auto-migration for existing single-server Kavita configs
    if (cfg.libraries.isEmpty() && cfg.hasSession()) {
        MangaLibraryProfile defKav;
        defKav.id = QStringLiteral("kavita-default");
        defKav.name = QStringLiteral("Kavita");
        defKav.type = MangaLibraryType::Kavita;
        defKav.serverUrl = cfg.serverUrl;
        defKav.authMode = cfg.authMode;
        defKav.opdsUrl = cfg.opdsUrl;
        defKav.username = cfg.username;
        defKav.token = cfg.token;
        defKav.apiKey = cfg.apiKey;
        cfg.libraries.append(defKav);
        if (cfg.activeLibraryId.isEmpty())
            cfg.activeLibraryId = defKav.id;
    }

    if (cfg.activeLibraryId.isEmpty() && !cfg.libraries.isEmpty())
        cfg.activeLibraryId = cfg.libraries.first().id;
    return cfg;
}

bool KavitaConfigStore::save(const KavitaConfig &cfg) {
    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("authMode"), cfg.authMode);
    obj.insert(QStringLiteral("opdsUrl"), cfg.opdsUrl);
    obj.insert(QStringLiteral("username"), cfg.username);
    obj.insert(QStringLiteral("token"), cfg.token);
    obj.insert(QStringLiteral("apiKey"), cfg.apiKey);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("canvasTheme"), cfg.canvasTheme);
    obj.insert(QStringLiteral("viewMode"), cfg.viewMode);
    obj.insert(QStringLiteral("readingDirection"), cfg.readingDirection);
    obj.insert(QStringLiteral("scrollStick"), cfg.scrollStick);
    obj.insert(QStringLiteral("dpadScrollMode"), cfg.dpadScrollMode);
    obj.insert(QStringLiteral("pageDpadMode"), cfg.pageDpadMode);
    obj.insert(QStringLiteral("downloadConcurrency"), cfg.downloadConcurrency);
    obj.insert(QStringLiteral("warmthPreset"), cfg.warmthPreset);
    obj.insert(QStringLiteral("autoCropMargins"), cfg.autoCropMargins);
    obj.insert(QStringLiteral("antiMoireFilter"), cfg.antiMoireFilter);
    obj.insert(QStringLiteral("crispInkBoost"), cfg.crispInkBoost);
    obj.insert(QStringLiteral("smartSpreadSplit"), cfg.smartSpreadSplit);
    obj.insert(QStringLiteral("grayscaleFastPath"), cfg.grayscaleFastPath);
    obj.insert(QStringLiteral("autoSleepBottomDeck"), cfg.autoSleepBottomDeck);
    obj.insert(QStringLiteral("continuousChapters"), cfg.continuousChapters);
    obj.insert(QStringLiteral("scrollSpeed"), std::clamp(cfg.scrollSpeed, 1, 10));
    obj.insert(QStringLiteral("autoScrollSpeed"), std::clamp(cfg.autoScrollSpeed, 1, 10));
    obj.insert(QStringLiteral("stickAcceleration"), std::clamp(cfg.stickAcceleration, 0, 100));
    obj.insert(QStringLiteral("zoomPercent"), std::clamp(cfg.zoomPercent, 100, 175));
    obj.insert(QStringLiteral("mirrorTopOnKeyboard"), cfg.mirrorTopOnKeyboard);
    obj.insert(QStringLiteral("activeLibraryId"), cfg.activeLibraryId);

    QJsonArray libsArr;
    for (const auto &p : cfg.libraries) {
        QJsonObject lo;
        lo.insert(QStringLiteral("id"), p.id);
        lo.insert(QStringLiteral("name"), p.name);
        lo.insert(QStringLiteral("type"), mangaLibraryTypeKey(p.type));
        if (p.type == MangaLibraryType::Kavita) {
            lo.insert(QStringLiteral("serverUrl"), p.serverUrl);
            lo.insert(QStringLiteral("authMode"), p.authMode);
            lo.insert(QStringLiteral("opdsUrl"), p.opdsUrl);
            lo.insert(QStringLiteral("username"), p.username);
            lo.insert(QStringLiteral("token"), p.token);
            lo.insert(QStringLiteral("apiKey"), p.apiKey);
        } else if (p.type == MangaLibraryType::Suwayomi) {
            lo.insert(QStringLiteral("serverUrl"), p.serverUrl);
            lo.insert(QStringLiteral("username"), p.username);
            lo.insert(QStringLiteral("password"), p.password);
        } else if (p.type == MangaLibraryType::MangayomiJs) {
            QJsonArray repos;
            for (const QString &u : p.repoUrls)
                repos.append(u);
            lo.insert(QStringLiteral("repoUrls"), repos);
        }
        libsArr.append(lo);
    }
    obj.insert(QStringLiteral("libraries"), libsArr);
    return writeJsonObj(configPath(), obj, true);
}

QVector<KavitaChapter> KavitaConfigStore::loadOfflineChapters() {
    QVector<KavitaChapter> out;
    QSet<QString> seenKeys;

    // 1. Primary fast WAL index in DuoSqliteStore (tracks both .cbz archives & legacy folders)
    auto &store = offlineIndexStore();
    if (store.isOpen()) {
        const QMap<QString, QString> rows = store.listValuesByPrefix(QStringLiteral("ch:"));
        for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
            const QJsonObject obj = QJsonDocument::fromJson(it.value().toUtf8()).object();
            if (obj.isEmpty())
                continue;
            const QString key = it.key().mid(3);
            KavitaChapter ch = chapterFromJson(obj, key);
            if (ch.pages <= 0)
                continue;

            // Verify backing storage still exists (.cbz archive preferred, fallback to legacy loose folder)
            const QString expectedCbz = ch.offlineCbzPath.isEmpty() ? chapterCbzPath(ch.offlineKey) : ch.offlineCbzPath;
            const QString expectedDir = ch.offlineDir.isEmpty() ? chapterOfflineDir(ch.offlineKey) : ch.offlineDir;
            const bool hasCbz = QFileInfo::exists(expectedCbz);
            const bool hasDir = QFileInfo::exists(expectedDir + QStringLiteral("/meta.json")) ||
                                QFileInfo::exists(offlinePagePath(expectedDir, 0));
            if (!hasCbz && !hasDir)
                continue;

            ch.offlineCbzPath = hasCbz ? expectedCbz : QString();
            ch.offlineDir = hasDir ? expectedDir : QString();
            ch.isDownloadedOffline = true;
            seenKeys.insert(ch.uniqueKey());
            out.append(ch);
        }
    }

    // 2. Seamless migration scan for legacy loose-PNG chapter folders not yet in SQLite WAL
    QDir root(offlineRootDir());
    const QStringList dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QString &d : dirs) {
        const QString chDir = root.filePath(d);
        const QJsonObject obj = readJsonObj(chDir + QStringLiteral("/meta.json"));
        if (obj.isEmpty())
            continue;
        KavitaChapter ch = chapterFromJson(obj, d);
        if (ch.pages <= 0)
            continue;
        const QString key = ch.uniqueKey();
        if (seenKeys.contains(key))
            continue;

        const QString cbz = chapterCbzPath(key);
        ch.offlineCbzPath = QFileInfo::exists(cbz) ? cbz : QString();
        ch.offlineDir = chDir;
        ch.isDownloadedOffline = true;
        seenKeys.insert(key);
        out.append(ch);

        // Auto-register legacy folder into SQLite WAL index for instant future lookups
        if (store.isOpen()) {
            const QByteArray payload = QJsonDocument(chapterToJson(ch, key)).toJson(QJsonDocument::Compact);
            store.setValue(QStringLiteral("ch:") + key, QString::fromUtf8(payload));
        }
    }
    return out;
}

bool KavitaConfigStore::saveOfflineChapter(const KavitaChapter &chapter) {
    const QString key = chapter.uniqueKey();
    KavitaChapter normalized = chapter;
    normalized.offlineKey = key;
    normalized.isDownloadedOffline = true;

    const QString cbz = normalized.offlineCbzPath.isEmpty() ? chapterCbzPath(key) : normalized.offlineCbzPath;
    const bool hasCbz = QFileInfo::exists(cbz);
    if (hasCbz)
        normalized.offlineCbzPath = cbz;

    const QJsonObject obj = chapterToJson(normalized, key);
    bool sqliteOk = false;
    auto &store = offlineIndexStore();
    if (store.isOpen()) {
        const QByteArray compact = QJsonDocument(obj).toJson(QJsonDocument::Compact);
        sqliteOk = store.setValue(QStringLiteral("ch:") + key, QString::fromUtf8(compact));
    }

    // Keep meta.json updated for legacy folder chapters (or as fallback if sqlite unavailable)
    if (!hasCbz || !sqliteOk) {
        const QString dir = normalized.offlineDir.isEmpty() ? chapterOfflineDir(key) : normalized.offlineDir;
        QDir().mkpath(dir);
        return writeJsonObj(dir + QStringLiteral("/meta.json"), obj) || sqliteOk;
    }
    return sqliteOk;
}

bool KavitaConfigStore::removeOfflineChapter(const QString &offlineKey) {
    if (offlineKey.isEmpty())
        return false;
    auto &store = offlineIndexStore();
    if (store.isOpen())
        store.removeValue(QStringLiteral("ch:") + offlineKey);

    bool ok = true;
    const QString cbz = chapterCbzPath(offlineKey);
    if (QFileInfo::exists(cbz))
        ok = QFile::remove(cbz) && ok;

    QDir dir(chapterOfflineDir(offlineKey));
    if (dir.exists())
        ok = dir.removeRecursively() && ok;
    return ok;
}

QPair<int, qint64> KavitaConfigStore::offlineStorageForSeries(const QString &seriesTitle) {
    if (seriesTitle.trimmed().isEmpty())
        return {0, 0};
    int count = 0;
    qint64 totalBytes = 0;
    const QVector<KavitaChapter> all = loadOfflineChapters();
    for (const auto &ch : all) {
        if (ch.seriesTitle.compare(seriesTitle, Qt::CaseInsensitive) != 0)
            continue;
        ++count;
        if (!ch.offlineCbzPath.isEmpty() && QFileInfo::exists(ch.offlineCbzPath))
            totalBytes += QFileInfo(ch.offlineCbzPath).size();
        if (!ch.offlineDir.isEmpty()) {
            QDir d(ch.offlineDir);
            const QFileInfoList files = d.entryInfoList(QDir::Files | QDir::Readable);
            for (const QFileInfo &fi : files)
                totalBytes += fi.size();
        }
    }
    return {count, totalBytes};
}

int KavitaConfigStore::removeOfflineChaptersForSeries(const QString &seriesTitle) {
    if (seriesTitle.trimmed().isEmpty())
        return 0;
    int removed = 0;
    const QVector<KavitaChapter> all = loadOfflineChapters();
    for (const auto &ch : all) {
        if (ch.seriesTitle.compare(seriesTitle, Qt::CaseInsensitive) != 0)
            continue;
        if (removeOfflineChapter(ch.uniqueKey()))
            ++removed;
    }
    return removed;
}

// ---------------------------------------------------------------------------
// Mangayomi JS Plugin Persistence
// ---------------------------------------------------------------------------

QVector<MangaExtensionMeta> KavitaConfigStore::loadInstalledJsPlugins(const QString &libraryId) {
    QVector<MangaExtensionMeta> out;
    const QJsonObject root = readJsonObj(jsInstalledPluginsFile(libraryId));
    for (const QJsonValue &v : root.value(QStringLiteral("plugins")).toArray()) {
        const QJsonObject o = v.toObject();
        MangaExtensionMeta p;
        p.id = o.value(QStringLiteral("id")).toString();
        p.name = o.value(QStringLiteral("name")).toString();
        p.lang = o.value(QStringLiteral("lang")).toString();
        p.version = o.value(QStringLiteral("version")).toString();
        p.iconUrl = o.value(QStringLiteral("iconUrl")).toString();
        p.sourceUrl = o.value(QStringLiteral("sourceUrl")).toString();
        p.baseUrl = o.value(QStringLiteral("baseUrl")).toString();
        p.repoUrl = o.value(QStringLiteral("repoUrl")).toString();
        p.isNsfw = o.value(QStringLiteral("isNsfw")).toBool(false);
        p.isSuwayomi = false;
        p.localPath = jsPluginFile(libraryId, p.id);
        p.installed = !p.id.isEmpty() && QFileInfo::exists(p.localPath);
        if (p.installed)
            out.append(p);
    }
    return out;
}

bool KavitaConfigStore::saveInstalledJsPlugins(const QString &libraryId, const QVector<MangaExtensionMeta> &plugins) {
    QJsonArray arr;
    for (const auto &p : plugins) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), p.id);
        o.insert(QStringLiteral("name"), p.name);
        o.insert(QStringLiteral("lang"), p.lang);
        o.insert(QStringLiteral("version"), p.version);
        o.insert(QStringLiteral("iconUrl"), p.iconUrl);
        o.insert(QStringLiteral("sourceUrl"), p.sourceUrl);
        o.insert(QStringLiteral("baseUrl"), p.baseUrl);
        o.insert(QStringLiteral("repoUrl"), p.repoUrl);
        o.insert(QStringLiteral("isNsfw"), p.isNsfw);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("plugins"), arr);
    return writeJsonObj(jsInstalledPluginsFile(libraryId), root);
}

QVector<KavitaSeries> KavitaConfigStore::loadSavedJsManga(const QString &libraryId) {
    QVector<KavitaSeries> out;
    const QJsonObject root = readJsonObj(jsSavedMangaFile(libraryId));
    for (const QJsonValue &v : root.value(QStringLiteral("series")).toArray()) {
        const QJsonObject o = v.toObject();
        KavitaSeries s;
        s.externalBackend = QStringLiteral("mangayomi_js");
        s.externalLibraryId = libraryId;
        s.externalSourceId = o.value(QStringLiteral("sourceId")).toString();
        s.externalSourceName = o.value(QStringLiteral("sourceName")).toString();
        s.externalUrl = o.value(QStringLiteral("url")).toString();
        s.name = o.value(QStringLiteral("name")).toString();
        s.coverUrl = o.value(QStringLiteral("coverUrl")).toString();
        s.author = o.value(QStringLiteral("author")).toString();
        s.summary = o.value(QStringLiteral("summary")).toString();
        s.status = o.value(QStringLiteral("status")).toString();
        s.genres = o.value(QStringLiteral("genres")).toString();
        s.inLibrary = true;
        if (!s.externalSourceId.isEmpty() && !s.externalUrl.isEmpty())
            out.append(s);
    }
    return out;
}

bool KavitaConfigStore::saveJsManga(const QString &libraryId, const KavitaSeries &series) {
    QVector<KavitaSeries> all = loadSavedJsManga(libraryId);
    const QString key = series.externalUniqueKey();
    bool replaced = false;
    for (auto &it : all) {
        if (it.externalUniqueKey() == key) {
            it = series;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        all.append(series);

    QJsonArray arr;
    for (const auto &s : all) {
        QJsonObject o;
        o.insert(QStringLiteral("sourceId"), s.externalSourceId);
        o.insert(QStringLiteral("sourceName"), s.externalSourceName);
        o.insert(QStringLiteral("url"), s.externalUrl);
        o.insert(QStringLiteral("name"), s.name);
        o.insert(QStringLiteral("coverUrl"), s.coverUrl);
        o.insert(QStringLiteral("author"), s.author);
        o.insert(QStringLiteral("summary"), s.summary);
        o.insert(QStringLiteral("status"), s.status);
        o.insert(QStringLiteral("genres"), s.genres);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("series"), arr);
    return writeJsonObj(jsSavedMangaFile(libraryId), root);
}

bool KavitaConfigStore::removeJsManga(const QString &libraryId, const QString &extKey) {
    const QVector<KavitaSeries> all = loadSavedJsManga(libraryId);
    QJsonArray arr;
    for (const auto &s : all) {
        if (s.externalUniqueKey() == extKey)
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("sourceId"), s.externalSourceId);
        o.insert(QStringLiteral("sourceName"), s.externalSourceName);
        o.insert(QStringLiteral("url"), s.externalUrl);
        o.insert(QStringLiteral("name"), s.name);
        o.insert(QStringLiteral("coverUrl"), s.coverUrl);
        o.insert(QStringLiteral("author"), s.author);
        o.insert(QStringLiteral("summary"), s.summary);
        o.insert(QStringLiteral("status"), s.status);
        o.insert(QStringLiteral("genres"), s.genres);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("series"), arr);
    return writeJsonObj(jsSavedMangaFile(libraryId), root);
}

} // namespace duomanga
