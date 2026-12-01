#include "steam_library.h"
#include "duo_paths.h"
#include "pe_inspector.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStorageInfo>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <cstdint>
#include <cstring>

#if defined(__linux__)
#include <dlfcn.h>
#include <sys/stat.h>
#endif

namespace duosteam {

namespace {

// ---------------------------------------------------------------------------
// Runtime-loaded libsqlite3.so.0 ABI (zero compile-time sqlite3.h dependency)
// ---------------------------------------------------------------------------
struct sqlite3;
struct sqlite3_stmt;

constexpr int kSqliteOk = 0;
constexpr int kSqliteRow = 100;
constexpr int kSqliteDone = 101;
constexpr int kSqliteOpenReadWrite = 0x00000002;
constexpr int kSqliteOpenCreate = 0x00000004;
constexpr int kSqliteOpenFullMutex = 0x00010000;

using SqliteDestructor = void (*)(void *);

SqliteDestructor sqliteTransient() {
    const std::intptr_t negOne = -1;
    SqliteDestructor fn = nullptr;
    std::memcpy(&fn, &negOne, sizeof(fn));
    return fn;
}

template <typename FnPtr>
bool loadSym(void *handle, const char *name, FnPtr &out) {
#if defined(__linux__)
    void *sym = ::dlsym(handle, name);
    if (!sym) {
        out = nullptr;
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
#else
    Q_UNUSED(handle);
    Q_UNUSED(name);
    out = nullptr;
    return false;
#endif
}

struct Sqlite3Api {
    int (*open_v2)(const char *, sqlite3 **, int, const char *) = nullptr;
    int (*close_v2)(sqlite3 *) = nullptr;
    int (*exec)(sqlite3 *, const char *, int (*)(void *, int, char **, char **), void *, char **) = nullptr;
    void (*free_fn)(void *) = nullptr;
    const char *(*errmsg)(sqlite3 *) = nullptr;
    int (*busy_timeout)(sqlite3 *, int) = nullptr;
    int (*prepare_v2)(sqlite3 *, const char *, int, sqlite3_stmt **, const char **) = nullptr;
    int (*step)(sqlite3_stmt *) = nullptr;
    int (*reset)(sqlite3_stmt *) = nullptr;
    int (*clear_bindings)(sqlite3_stmt *) = nullptr;
    int (*finalize)(sqlite3_stmt *) = nullptr;
    int (*bind_text)(sqlite3_stmt *, int, const char *, int, SqliteDestructor) = nullptr;
    int (*bind_int)(sqlite3_stmt *, int, int) = nullptr;
    int (*bind_int64)(sqlite3_stmt *, int, std::int64_t) = nullptr;
    int (*bind_double)(sqlite3_stmt *, int, double) = nullptr;
    const unsigned char *(*column_text)(sqlite3_stmt *, int) = nullptr;
    int (*column_bytes)(sqlite3_stmt *, int) = nullptr;
    int (*column_int)(sqlite3_stmt *, int) = nullptr;
    std::int64_t (*column_int64)(sqlite3_stmt *, int) = nullptr;
    double (*column_double)(sqlite3_stmt *, int) = nullptr;
    int (*changes)(sqlite3 *) = nullptr;
};

const Sqlite3Api *sqliteApi() {
    static std::once_flag s_once;
    static Sqlite3Api s_api{};
    static bool s_ok = false;

    std::call_once(s_once, []() {
#if defined(__linux__)
        void *handle = ::dlopen("libsqlite3.so.0", RTLD_LAZY | RTLD_LOCAL);
        if (!handle)
            handle = ::dlopen("libsqlite3.so", RTLD_LAZY | RTLD_LOCAL);
        if (!handle)
            return;

        bool ok = true;
        ok &= loadSym(handle, "sqlite3_open_v2", s_api.open_v2);
        if (!loadSym(handle, "sqlite3_close_v2", s_api.close_v2))
            ok &= loadSym(handle, "sqlite3_close", s_api.close_v2);
        ok &= loadSym(handle, "sqlite3_exec", s_api.exec);
        ok &= loadSym(handle, "sqlite3_free", s_api.free_fn);
        ok &= loadSym(handle, "sqlite3_errmsg", s_api.errmsg);
        ok &= loadSym(handle, "sqlite3_busy_timeout", s_api.busy_timeout);
        ok &= loadSym(handle, "sqlite3_prepare_v2", s_api.prepare_v2);
        ok &= loadSym(handle, "sqlite3_step", s_api.step);
        ok &= loadSym(handle, "sqlite3_reset", s_api.reset);
        ok &= loadSym(handle, "sqlite3_clear_bindings", s_api.clear_bindings);
        ok &= loadSym(handle, "sqlite3_finalize", s_api.finalize);
        ok &= loadSym(handle, "sqlite3_bind_text", s_api.bind_text);
        ok &= loadSym(handle, "sqlite3_bind_int", s_api.bind_int);
        ok &= loadSym(handle, "sqlite3_bind_int64", s_api.bind_int64);
        ok &= loadSym(handle, "sqlite3_bind_double", s_api.bind_double);
        ok &= loadSym(handle, "sqlite3_column_text", s_api.column_text);
        ok &= loadSym(handle, "sqlite3_column_bytes", s_api.column_bytes);
        ok &= loadSym(handle, "sqlite3_column_int", s_api.column_int);
        ok &= loadSym(handle, "sqlite3_column_int64", s_api.column_int64);
        ok &= loadSym(handle, "sqlite3_column_double", s_api.column_double);
        ok &= loadSym(handle, "sqlite3_changes", s_api.changes);
        if (!ok) {
            ::dlclose(handle);
            s_api = Sqlite3Api{};
            return;
        }
        s_ok = true;
#endif
    });
    return s_ok ? &s_api : nullptr;
}

class StmtGuard {
public:
    StmtGuard(const Sqlite3Api *api, sqlite3_stmt *stmt) : m_api(api), m_stmt(stmt) {}
    ~StmtGuard() {
        if (m_api && m_stmt)
            m_api->finalize(m_stmt);
    }
    StmtGuard(const StmtGuard &) = delete;
    StmtGuard &operator=(const StmtGuard &) = delete;
    sqlite3_stmt *get() const { return m_stmt; }

private:
    const Sqlite3Api *m_api = nullptr;
    sqlite3_stmt *m_stmt = nullptr;
};

void bindText(const Sqlite3Api *api, sqlite3_stmt *stmt, int idx, const QString &s) {
    const QByteArray u = s.toUtf8();
    api->bind_text(stmt, idx, u.constData(), static_cast<int>(u.size()), sqliteTransient());
}

QString colText(const Sqlite3Api *api, sqlite3_stmt *stmt, int col) {
    const unsigned char *p = api->column_text(stmt, col);
    if (!p)
        return {};
    return QString::fromUtf8(reinterpret_cast<const char *>(p), api->column_bytes(stmt, col));
}

bool execSql(const Sqlite3Api *api, sqlite3 *db, const char *sql, QString *errOut = nullptr) {
    char *errmsg = nullptr;
    const int rc = api->exec(db, sql, nullptr, nullptr, &errmsg);
    if (errmsg) {
        if (errOut)
            *errOut = QString::fromUtf8(errmsg);
        api->free_fn(errmsg);
    }
    return rc == kSqliteOk;
}

QString sanitizeFileId(const QString &id) {
    QString out;
    out.reserve(id.size());
    for (const QChar c : id) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("item") : out;
}

SteamGameEntry readGameRow(const Sqlite3Api *api, sqlite3_stmt *st) {
    SteamGameEntry g;
    g.id = colText(api, st, 0);
    g.appId = static_cast<quint32>(api->column_int64(st, 1));
    g.title = colText(api, st, 2);
    g.installDir = colText(api, st, 3);
    g.exePath = colText(api, st, 4);
    const QJsonDocument candDoc = QJsonDocument::fromJson(colText(api, st, 5).toUtf8());
    if (candDoc.isArray()) {
        for (const QJsonValue &v : candDoc.array())
            g.candidateExes.append(v.toString());
    }
    g.installed = api->column_int(st, 6) != 0;
    g.favorite = api->column_int(st, 7) != 0;
    g.isLocalExe = api->column_int(st, 8) != 0;
    g.playtimeMinutes = api->column_int64(st, 9);
    g.lastPlayedEpoch = api->column_int64(st, 10);
    g.installSizeBytes = api->column_int64(st, 11);
    g.compatTier = parseCompatTier(colText(api, st, 12));
    g.compatNotes = colText(api, st, 13);
    g.boxArtUrl = colText(api, st, 14);
    g.heroArtUrl = colText(api, st, 15);
    g.boxArtPath = colText(api, st, 16);
    g.heroArtPath = colText(api, st, 17);
    const QString profJson = colText(api, st, 18);
    if (!profJson.isEmpty()) {
        const QJsonDocument pd = QJsonDocument::fromJson(profJson.toUtf8());
        if (pd.isObject())
            g.binaryProfile = PeBinaryProfile::fromJson(pd.object());
    }
    const QString cfgJson = colText(api, st, 19);
    if (!cfgJson.isEmpty()) {
        const QJsonDocument cd = QJsonDocument::fromJson(cfgJson.toUtf8());
        if (cd.isObject())
            g.launchCfg = GameLaunchConfig::fromJson(cd.object());
    }
    return g;
}

// Fast 2-pass separable box blur off-thread on tiny 96x54 hero backdrops (takes < 0.2 ms!).
QImage boxBlurTinyHero(const QImage &src, int radius = 3) {
    QImage img = src.convertToFormat(QImage::Format_RGB32);
    const int w = img.width();
    const int h = img.height();
    if (w < 4 || h < 4 || radius < 1)
        return img;

    QImage tmp(w, h, QImage::Format_RGB32);
    for (int pass = 0; pass < 2; ++pass) {
        // Horizontal pass
        for (int y = 0; y < h; ++y) {
            const auto *sLine = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            auto *dLine = reinterpret_cast<QRgb *>(tmp.scanLine(y));
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0, cnt = 0;
                const int x0 = std::max(0, x - radius);
                const int x1 = std::min(w - 1, x + radius);
                for (int kx = x0; kx <= x1; ++kx) {
                    const QRgb px = sLine[kx];
                    r += qRed(px);
                    g += qGreen(px);
                    b += qBlue(px);
                    ++cnt;
                }
                dLine[x] = qRgb(r / cnt, g / cnt, b / cnt);
            }
        }
        // Vertical pass (with subtle dark vignette tint so text stays readable)
        for (int y = 0; y < h; ++y) {
            auto *dLine = reinterpret_cast<QRgb *>(img.scanLine(y));
            const int y0 = std::max(0, y - radius);
            const int y1 = std::min(h - 1, y + radius);
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0, cnt = 0;
                for (int ky = y0; ky <= y1; ++ky) {
                    const QRgb px = reinterpret_cast<const QRgb *>(tmp.constScanLine(ky))[x];
                    r += qRed(px);
                    g += qGreen(px);
                    b += qBlue(px);
                    ++cnt;
                }
                if (pass == 1) {
                    r = (r * 72) / (cnt * 100);
                    g = (g * 72) / (cnt * 100);
                    b = (b * 78) / (cnt * 100);
                } else {
                    r /= cnt;
                    g /= cnt;
                    b /= cnt;
                }
                dLine[x] = qRgb(r, g, b);
            }
        }
    }
    return img;
}

struct AcfAppInfo {
    quint32 appId = 0;
    QString name;
    QString installDirName;
    qint64 sizeOnDisk = 0;
};

// Lightweight parser for Steam appmanifest_<appid>.acf files (VDF key-value text).
AcfAppInfo parseAppManifestAcf(const QString &acfPath) {
    AcfAppInfo info;
    QFile f(acfPath);
    if (!f.open(QIODevice::ReadOnly))
        return info;
    const QString text = QString::fromUtf8(f.read(65536));
    static const QRegularExpression kvRe(QStringLiteral("\"([^\"]+)\"\\s+\"([^\"]*)\""));
    auto it = kvRe.globalMatch(text);
    while (it.hasNext()) {
        const auto m = it.next();
        const QString k = m.captured(1).toLower();
        const QString v = m.captured(2);
        if (k == QLatin1String("appid"))
            info.appId = v.toUInt();
        else if (k == QLatin1String("name"))
            info.name = v.trimmed();
        else if (k == QLatin1String("installdir"))
            info.installDirName = v.trimmed();
        else if (k == QLatin1String("sizeondisk"))
            info.sizeOnDisk = v.toLongLong();
    }
    return info;
}

// Extract AppID from .DepotDownloader staging folder if present (e.g. depot_413151.manifest or steam_appid.txt).
quint32 probeAppIdInGameFolder(const QString &dirPath) {
    const QString appIdTxt = dirPath + QStringLiteral("/steam_appid.txt");
    if (QFileInfo::exists(appIdTxt)) {
        QFile f(appIdTxt);
        if (f.open(QIODevice::ReadOnly)) {
            const quint32 id = QString::fromUtf8(f.read(32)).trimmed().toUInt();
            if (id > 0)
                return id;
        }
    }
    const QString gseAppId = dirPath + QStringLiteral("/steam_settings/steam_appid.txt");
    if (QFileInfo::exists(gseAppId)) {
        QFile f(gseAppId);
        if (f.open(QIODevice::ReadOnly)) {
            const quint32 id = QString::fromUtf8(f.read(32)).trimmed().toUInt();
            if (id > 0)
                return id;
        }
    }
    const QString ddMarker = dirPath + QStringLiteral("/.DepotDownloader/duosteam_appid.txt");
    if (QFileInfo::exists(ddMarker)) {
        QFile f(ddMarker);
        if (f.open(QIODevice::ReadOnly)) {
            const quint32 id = QString::fromUtf8(f.read(32)).trimmed().toUInt();
            if (id > 0)
                return id;
        }
    }
    return 0;
}

struct ScannedGameCandidate {
    quint32 appId = 0;
    QString title;
    QString installDir;
    QString exePath;
    QStringList candidateExes;
    PeBinaryProfile profile;
    qint64 sizeBytes = 0;
    bool isSteamApp = false;
};

QVector<ScannedGameCandidate> runFolderScanOffThread(const QStringList &roots) {
    QVector<ScannedGameCandidate> results;
    QSet<QString> visitedDirs;

    auto inspectGameDir = [&](const QString &gameDir, quint32 knownAppId, const QString &knownTitle, qint64 acfSize) {
        const QString clean = QDir::cleanPath(gameDir);
        if (visitedDirs.contains(clean) || !QDir(clean).exists())
            return;
        visitedDirs.insert(clean);

        const QVector<PeBinaryProfile> exes = PeInspector::discoverExecutables(clean);
        if (exes.isEmpty())
            return;

        ScannedGameCandidate c;
        c.appId = (knownAppId > 0) ? knownAppId : probeAppIdInGameFolder(clean);
        c.isSteamApp = (c.appId > 0);
        c.title = knownTitle.trimmed().isEmpty() ? QFileInfo(clean).fileName() : knownTitle.trimmed();
        c.installDir = clean;
        c.profile = exes.first();
        c.exePath = c.profile.filePath;
        for (const PeBinaryProfile &p : exes)
            c.candidateExes.append(p.filePath);
        c.sizeBytes = (acfSize > 0) ? acfSize : SteamLibrary::computeDirectorySizeBytes(clean);
        results.append(c);
    };

    for (const QString &rawRoot : roots) {
        const QString rootPath = QDir::cleanPath(rawRoot);
        if (rootPath.isEmpty() || !QDir(rootPath).exists())
            continue;

        // 1. Check standard Steam steamapps/appmanifest_*.acf layouts (both root and root/steamapps)
        const QStringList steamappsCandidates = {
            rootPath,
            rootPath + QStringLiteral("/steamapps"),
        };
        for (const QString &saPath : steamappsCandidates) {
            const QDir saDir(saPath);
            if (!saDir.exists())
                continue;
            const QFileInfoList acfs = saDir.entryInfoList({QStringLiteral("appmanifest_*.acf")}, QDir::Files);
            for (const QFileInfo &acfFi : acfs) {
                const AcfAppInfo info = parseAppManifestAcf(acfFi.absoluteFilePath());
                if (info.appId > 0 && !info.installDirName.isEmpty()) {
                    const QString commonDir = saDir.filePath(QStringLiteral("common/") + info.installDirName);
                    inspectGameDir(commonDir, info.appId, info.name, info.sizeOnDisk);
                }
            }
        }

        // 2. Scan direct game subdirectories (DepotDownloader targets + local DRM-free games)
        const QDir root(rootPath);
        const QFileInfoList subdirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo &sub : subdirs) {
            const QString name = sub.fileName();
            if (name.compare(QLatin1String("prefixes"), Qt::CaseInsensitive) == 0 ||
                name.compare(QLatin1String("cache"), Qt::CaseInsensitive) == 0 ||
                name.compare(QLatin1String("steamapps"), Qt::CaseInsensitive) == 0 ||
                name.startsWith(QLatin1Char('.'))) {
                continue;
            }
            inspectGameDir(sub.absoluteFilePath(), 0, name, 0);
        }
    }

    return results;
}

} // namespace

SteamLibrary::SteamLibrary(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_artPool(new QThreadPool(this)),
      m_artMemCache(256) {
    // Dedicated 2-thread pool for cover art decoding/baking so SM6125 GUI & games never contend.
    m_artPool->setMaxThreadCount(2);
    ensureDefaultFolders();
    openDatabase();
}

SteamLibrary::~SteamLibrary() {
    if (m_artPool)
        m_artPool->waitForDone(1500);
    closeDatabase();
}

QString SteamLibrary::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duosteam"));
}

QString SteamLibrary::databasePath() {
    return configDir() + QStringLiteral("/duosteam.db");
}

QString SteamLibrary::artworkCacheDir() {
    return duoshared::DuoPaths::appCacheDir(QStringLiteral("duosteam")) + QStringLiteral("/art");
}

QString SteamLibrary::defaultInstallRoot() {
    return duoshared::DuoPaths::gamesDir() + QStringLiteral("/Steam");
}

QString SteamLibrary::defaultPrefixesRoot() {
    return defaultInstallRoot() + QStringLiteral("/prefixes");
}

void SteamLibrary::ensureDefaultFolders() {
    QDir().mkpath(configDir());
    QDir().mkpath(artworkCacheDir());
    QDir().mkpath(defaultInstallRoot());
    QDir().mkpath(defaultPrefixesRoot());
#if defined(__linux__)
    ::chmod(configDir().toUtf8().constData(), 0700);
#endif
}

void SteamLibrary::enforceSecureDbPermissions() const {
#if defined(__linux__)
    ::chmod(configDir().toUtf8().constData(), 0700);
    if (!m_dbPath.isEmpty()) {
        ::chmod(m_dbPath.toUtf8().constData(), 0600);
        ::chmod((m_dbPath + QStringLiteral("-wal")).toUtf8().constData(), 0600);
        ::chmod((m_dbPath + QStringLiteral("-shm")).toUtf8().constData(), 0600);
    }
#endif
}

bool SteamLibrary::isDatabaseOpen() const {
    std::lock_guard<std::mutex> lock(m_dbMutex);
    return m_sqlite != nullptr;
}

QString SteamLibrary::databaseError() const {
    std::lock_guard<std::mutex> lock(m_dbMutex);
    return m_dbError;
}

bool SteamLibrary::openDatabase() {
    m_cfg.libraryInstallRoot = defaultInstallRoot();
    m_cfg.prefixesRoot = defaultPrefixesRoot();

    const Sqlite3Api *api = sqliteApi();
    if (!api) {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        m_dbError = QStringLiteral("libsqlite3.so.0 not available");
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        m_dbPath = databasePath();
        QDir().mkpath(QFileInfo(m_dbPath).absolutePath());

        sqlite3 *raw = nullptr;
        const int rc = api->open_v2(m_dbPath.toUtf8().constData(),
                                    &raw,
                                    kSqliteOpenReadWrite | kSqliteOpenCreate | kSqliteOpenFullMutex,
                                    nullptr);
        if (rc != kSqliteOk || !raw) {
            m_dbError = raw ? QString::fromUtf8(api->errmsg(raw))
                            : QStringLiteral("sqlite3_open_v2 failed (%1)").arg(rc);
            if (raw)
                api->close_v2(raw);
            return false;
        }
        m_sqlite = raw;
        m_dbError.clear();
        api->busy_timeout(raw, 3000);

        execSql(api, raw, "PRAGMA journal_mode=WAL;");
        execSql(api, raw, "PRAGMA synchronous=NORMAL;");
        execSql(api, raw, "PRAGMA temp_store=MEMORY;");
        execSql(api, raw, "PRAGMA mmap_size=67108864;");
        execSql(api, raw, "PRAGMA cache_size=-16384;");

        static constexpr const char *kSchemaSql =
            "CREATE TABLE IF NOT EXISTS steam_kv ("
            "  key TEXT PRIMARY KEY NOT NULL,"
            "  value TEXT NOT NULL,"
            "  updated_at INTEGER NOT NULL DEFAULT 0"
            ");"
            "CREATE TABLE IF NOT EXISTS steam_games ("
            "  id TEXT PRIMARY KEY NOT NULL,"
            "  app_id INTEGER NOT NULL DEFAULT 0,"
            "  title TEXT NOT NULL,"
            "  install_dir TEXT NOT NULL DEFAULT '',"
            "  exe_path TEXT NOT NULL DEFAULT '',"
            "  candidate_exes_json TEXT NOT NULL DEFAULT '[]',"
            "  installed INTEGER NOT NULL DEFAULT 0,"
            "  favorite INTEGER NOT NULL DEFAULT 0,"
            "  is_local_exe INTEGER NOT NULL DEFAULT 0,"
            "  playtime_minutes INTEGER NOT NULL DEFAULT 0,"
            "  last_played_epoch INTEGER NOT NULL DEFAULT 0,"
            "  install_size_bytes INTEGER NOT NULL DEFAULT 0,"
            "  compat_tier TEXT NOT NULL DEFAULT 'playable',"
            "  compat_notes TEXT NOT NULL DEFAULT '',"
            "  box_art_url TEXT NOT NULL DEFAULT '',"
            "  hero_art_url TEXT NOT NULL DEFAULT '',"
            "  box_art_path TEXT NOT NULL DEFAULT '',"
            "  hero_art_path TEXT NOT NULL DEFAULT '',"
            "  binary_profile_json TEXT NOT NULL DEFAULT '',"
            "  launch_cfg_json TEXT NOT NULL DEFAULT '{}',"
            "  updated_at INTEGER NOT NULL DEFAULT 0"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_steam_games_sort "
            "  ON steam_games(installed DESC, favorite DESC, last_played_epoch DESC, title COLLATE NOCASE ASC);"
            "CREATE INDEX IF NOT EXISTS idx_steam_games_appid ON steam_games(app_id);"
            "CREATE INDEX IF NOT EXISTS idx_steam_games_title ON steam_games(title COLLATE NOCASE);"
            "CREATE TABLE IF NOT EXISTS steam_downloads ("
            "  job_id TEXT PRIMARY KEY NOT NULL,"
            "  app_id INTEGER NOT NULL DEFAULT 0,"
            "  title TEXT NOT NULL,"
            "  target_dir TEXT NOT NULL,"
            "  status TEXT NOT NULL DEFAULT 'queued',"
            "  validate_mode INTEGER NOT NULL DEFAULT 0,"
            "  progress_pct REAL NOT NULL DEFAULT 0.0,"
            "  downloaded_bytes INTEGER NOT NULL DEFAULT 0,"
            "  total_bytes INTEGER NOT NULL DEFAULT 0,"
            "  retry_count INTEGER NOT NULL DEFAULT 0,"
            "  created_epoch_ms INTEGER NOT NULL DEFAULT 0,"
            "  updated_epoch_ms INTEGER NOT NULL DEFAULT 0,"
            "  error_msg TEXT NOT NULL DEFAULT '',"
            "  error_code TEXT NOT NULL DEFAULT ''"
            ");";

        if (!execSql(api, raw, kSchemaSql, &m_dbError)) {
            api->close_v2(raw);
            m_sqlite = nullptr;
            return false;
        }
    }

    enforceSecureDbPermissions();
    migrateLegacyDuoKvIfNeeded();
    loadAllFromDatabase();
    return true;
}

void SteamLibrary::closeDatabase() {
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!m_sqlite)
        return;
    if (const Sqlite3Api *api = sqliteApi())
        api->close_v2(static_cast<sqlite3 *>(m_sqlite));
    m_sqlite = nullptr;
}

void SteamLibrary::migrateLegacyDuoKvIfNeeded() {
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return;
    auto *db = static_cast<sqlite3 *>(m_sqlite);

    // Check if legacy duo_kv table exists
    bool hasLegacy = false;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name='duo_kv' LIMIT 1;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            hasLegacy = (api->step(st.get()) == kSqliteRow);
        }
    }
    if (!hasLegacy)
        return;

    // Only migrate if steam_games is currently empty
    int curCount = 0;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT COUNT(*) FROM steam_games;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow)
                curCount = api->column_int(st.get(), 0);
        }
    }
    if (curCount > 0)
        return;

    execSql(api, db, "BEGIN IMMEDIATE;");
    // Migrate config/global
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT key, value FROM duo_kv WHERE key IN ('config/global', 'account/state');", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            while (api->step(st.get()) == kSqliteRow) {
                const QString k = colText(api, st.get(), 0);
                const QString v = colText(api, st.get(), 1);
                // Strip any legacy webApiKey if migrating account/state
                QString cleanVal = v;
                if (k == QLatin1String("account/state")) {
                    const QJsonDocument d = QJsonDocument::fromJson(v.toUtf8());
                    if (d.isObject()) {
                        SteamAccountState acc = SteamAccountState::fromJson(d.object());
                        acc.authenticated = false; // Force clean QR login on migration from legacy auth
                        cleanVal = QString::fromUtf8(QJsonDocument(acc.toJson()).toJson(QJsonDocument::Compact));
                    }
                }
                sqlite3_stmt *insRaw = nullptr;
                if (api->prepare_v2(db, "INSERT OR IGNORE INTO steam_kv(key, value, updated_at) VALUES(?1, ?2, ?3);", -1, &insRaw, nullptr) == kSqliteOk) {
                    StmtGuard ins(api, insRaw);
                    bindText(api, ins.get(), 1, k);
                    bindText(api, ins.get(), 2, cleanVal);
                    api->bind_int64(ins.get(), 3, QDateTime::currentSecsSinceEpoch());
                    api->step(ins.get());
                }
            }
        }
    }
    // Migrate game/* rows into normalized steam_games
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT value FROM duo_kv WHERE key >= 'game/' AND key < 'game0';", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            while (api->step(st.get()) == kSqliteRow) {
                const QJsonDocument d = QJsonDocument::fromJson(colText(api, st.get(), 0).toUtf8());
                if (!d.isObject())
                    continue;
                SteamGameEntry g = SteamGameEntry::fromJson(d.object());
                if (!g.id.isEmpty())
                    persistGameRowLocked(g);
            }
        }
    }
    execSql(api, db, "COMMIT;");
}

void SteamLibrary::loadAllFromDatabase() {
    const QString cfgJson = getKvValue(QStringLiteral("config/global"));
    if (!cfgJson.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(cfgJson.toUtf8());
        if (doc.isObject()) {
            m_cfg = DuoSteamConfig::fromJson(doc.object());
            if (m_cfg.libraryInstallRoot.isEmpty())
                m_cfg.libraryInstallRoot = defaultInstallRoot();
            if (m_cfg.prefixesRoot.isEmpty())
                m_cfg.prefixesRoot = defaultPrefixesRoot();
        }
    } else {
        saveConfigLocked();
    }

    const QString accJson = getKvValue(QStringLiteral("account/state"));
    if (!accJson.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(accJson.toUtf8());
        if (doc.isObject())
            m_account = SteamAccountState::fromJson(doc.object());
    }

    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return;

    static constexpr const char *kSelectAll =
        "SELECT id, app_id, title, install_dir, exe_path, candidate_exes_json, installed, favorite, "
        "is_local_exe, playtime_minutes, last_played_epoch, install_size_bytes, compat_tier, compat_notes, "
        "box_art_url, hero_art_url, box_art_path, hero_art_path, binary_profile_json, launch_cfg_json "
        "FROM steam_games;";

    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSelectAll, -1, &raw, nullptr) != kSqliteOk)
        return;
    StmtGuard st(api, raw);
    m_games.clear();
    while (api->step(st.get()) == kSqliteRow) {
        SteamGameEntry g = readGameRow(api, st.get());
        if (g.id.isEmpty())
            continue;
        if (g.installed && !g.exePath.isEmpty()) {
            const QString fullExe = QFileInfo(g.exePath).isAbsolute()
                                        ? g.exePath
                                        : (g.installDir + QLatin1Char('/') + g.exePath);
            if (!QFileInfo::exists(fullExe) && !g.installDir.isEmpty() && !QDir(g.installDir).exists())
                g.installed = false;
        }
        m_games.insert(g.id, g);
    }
}

bool SteamLibrary::setKvValue(const QString &key, const QString &value) {
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;

    static constexpr const char *kSql =
        "INSERT INTO steam_kv(key, value, updated_at) VALUES(?1, ?2, ?3) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value, updated_at=excluded.updated_at;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    bindText(api, st.get(), 1, key);
    bindText(api, st.get(), 2, value);
    api->bind_int64(st.get(), 3, QDateTime::currentSecsSinceEpoch());
    return api->step(st.get()) == kSqliteDone;
}

QString SteamLibrary::getKvValue(const QString &key, const QString &defaultValue) const {
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return defaultValue;

    static constexpr const char *kSql = "SELECT value FROM steam_kv WHERE key = ?1 LIMIT 1;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return defaultValue;
    StmtGuard st(api, raw);
    bindText(api, st.get(), 1, key);
    if (api->step(st.get()) == kSqliteRow)
        return colText(api, st.get(), 0);
    return defaultValue;
}

bool SteamLibrary::persistGameRowLocked(const SteamGameEntry &g) {
    const Sqlite3Api *api = sqliteApi();
    if (!api || !m_sqlite || g.id.isEmpty())
        return false;

    static constexpr const char *kUpsertSql =
        "INSERT INTO steam_games("
        "  id, app_id, title, install_dir, exe_path, candidate_exes_json, installed, favorite,"
        "  is_local_exe, playtime_minutes, last_played_epoch, install_size_bytes, compat_tier,"
        "  compat_notes, box_art_url, hero_art_url, box_art_path, hero_art_path,"
        "  binary_profile_json, launch_cfg_json, updated_at"
        ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,?20,?21) "
        "ON CONFLICT(id) DO UPDATE SET "
        "  app_id=excluded.app_id, title=excluded.title, install_dir=excluded.install_dir,"
        "  exe_path=excluded.exe_path, candidate_exes_json=excluded.candidate_exes_json,"
        "  installed=excluded.installed, favorite=excluded.favorite, is_local_exe=excluded.is_local_exe,"
        "  playtime_minutes=excluded.playtime_minutes, last_played_epoch=excluded.last_played_epoch,"
        "  install_size_bytes=excluded.install_size_bytes, compat_tier=excluded.compat_tier,"
        "  compat_notes=excluded.compat_notes, box_art_url=excluded.box_art_url,"
        "  hero_art_url=excluded.hero_art_url, box_art_path=excluded.box_art_path,"
        "  hero_art_path=excluded.hero_art_path, binary_profile_json=excluded.binary_profile_json,"
        "  launch_cfg_json=excluded.launch_cfg_json, updated_at=excluded.updated_at "
        "WHERE title IS NOT excluded.title OR installed != excluded.installed OR favorite != excluded.favorite "
        "  OR playtime_minutes != excluded.playtime_minutes OR last_played_epoch != excluded.last_played_epoch "
        "  OR install_dir IS NOT excluded.install_dir OR exe_path IS NOT excluded.exe_path "
        "  OR install_size_bytes != excluded.install_size_bytes OR launch_cfg_json IS NOT excluded.launch_cfg_json "
        "  OR binary_profile_json IS NOT excluded.binary_profile_json OR candidate_exes_json IS NOT excluded.candidate_exes_json "
        "  OR box_art_path IS NOT excluded.box_art_path OR hero_art_path IS NOT excluded.hero_art_path;";

    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kUpsertSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);

    const QString candJson = QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(g.candidateExes)).toJson(QJsonDocument::Compact));
    const QString profJson = g.binaryProfile.valid
                                 ? QString::fromUtf8(QJsonDocument(g.binaryProfile.toJson()).toJson(QJsonDocument::Compact))
                                 : QString();
    const QString cfgJson = QString::fromUtf8(QJsonDocument(g.launchCfg.toJson()).toJson(QJsonDocument::Compact));

    bindText(api, st.get(), 1, g.id);
    api->bind_int64(st.get(), 2, static_cast<std::int64_t>(g.appId));
    bindText(api, st.get(), 3, g.title);
    bindText(api, st.get(), 4, g.installDir);
    bindText(api, st.get(), 5, g.exePath);
    bindText(api, st.get(), 6, candJson);
    api->bind_int(st.get(), 7, g.installed ? 1 : 0);
    api->bind_int(st.get(), 8, g.favorite ? 1 : 0);
    api->bind_int(st.get(), 9, g.isLocalExe ? 1 : 0);
    api->bind_int64(st.get(), 10, g.playtimeMinutes);
    api->bind_int64(st.get(), 11, g.lastPlayedEpoch);
    api->bind_int64(st.get(), 12, g.installSizeBytes);
    bindText(api, st.get(), 13, compatTierKey(g.compatTier));
    bindText(api, st.get(), 14, g.compatNotes);
    bindText(api, st.get(), 15, g.boxArtUrl);
    bindText(api, st.get(), 16, g.heroArtUrl);
    bindText(api, st.get(), 17, g.boxArtPath);
    bindText(api, st.get(), 18, g.heroArtPath);
    bindText(api, st.get(), 19, profJson);
    bindText(api, st.get(), 20, cfgJson);
    api->bind_int64(st.get(), 21, QDateTime::currentSecsSinceEpoch());

    return api->step(st.get()) == kSqliteDone;
}

void SteamLibrary::saveConfigLocked() {
    const QString payload = QString::fromUtf8(QJsonDocument(m_cfg.toJson()).toJson(QJsonDocument::Compact));
    setKvValue(QStringLiteral("config/global"), payload);
}

void SteamLibrary::saveAccountLocked() {
    const QString payload = QString::fromUtf8(QJsonDocument(m_account.toJson()).toJson(QJsonDocument::Compact));
    setKvValue(QStringLiteral("account/state"), payload);
}

void SteamLibrary::setConfig(const DuoSteamConfig &cfg) {
    const QString prevTheme = m_cfg.themeMode;
    m_cfg = cfg;
    if (m_cfg.libraryInstallRoot.isEmpty())
        m_cfg.libraryInstallRoot = defaultInstallRoot();
    if (m_cfg.prefixesRoot.isEmpty())
        m_cfg.prefixesRoot = defaultPrefixesRoot();
    QDir().mkpath(m_cfg.libraryInstallRoot);
    QDir().mkpath(m_cfg.prefixesRoot);
    if (!m_cfg.sdLibraryRoot.trimmed().isEmpty())
        QDir().mkpath(m_cfg.sdLibraryRoot.trimmed());
    saveConfigLocked();
    Q_EMIT configChanged();
    if (prevTheme != m_cfg.themeMode)
        Q_EMIT themeChanged(m_cfg.themeMode);
}

void SteamLibrary::setAccount(const SteamAccountState &acc) {
    m_account = acc;
    saveAccountLocked();
    Q_EMIT accountChanged();
}

int SteamLibrary::installedCount() const {
    int count = 0;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        if (it.value().installed)
            ++count;
    }
    return count;
}

int SteamLibrary::favoriteCount() const {
    int count = 0;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        if (it.value().favorite)
            ++count;
    }
    return count;
}

QVector<SteamGameEntry> SteamLibrary::allGames() const {
    return queryGames(QStringLiteral("all"), {}, QStringLiteral("default"), -1);
}

QVector<SteamGameEntry> SteamLibrary::queryGames(const QString &filterMode,
                                                 const QString &searchText,
                                                 const QString &sortMode,
                                                 int limit) const {
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (api && m_sqlite) {
        QByteArray sql =
            "SELECT id, app_id, title, install_dir, exe_path, candidate_exes_json, installed, favorite, "
            "is_local_exe, playtime_minutes, last_played_epoch, install_size_bytes, compat_tier, compat_notes, "
            "box_art_url, hero_art_url, box_art_path, hero_art_path, binary_profile_json, launch_cfg_json "
            "FROM steam_games WHERE 1=1";

        if (filterMode == QLatin1String("installed"))
            sql.append(" AND installed = 1");
        else if (filterMode == QLatin1String("favorites"))
            sql.append(" AND favorite = 1");
        else if (filterMode == QLatin1String("local"))
            sql.append(" AND is_local_exe = 1");

        const QString q = searchText.trimmed();
        bool hasSearch = !q.isEmpty();
        if (hasSearch) {
            sql.append(" AND (title LIKE ?1 ESCAPE '\\' COLLATE NOCASE "
                       "OR CAST(app_id AS TEXT) LIKE ?1 ESCAPE '\\' "
                       "OR compat_notes LIKE ?1 ESCAPE '\\' COLLATE NOCASE)");
        }

        if (sortMode == QLatin1String("title")) {
            sql.append(" ORDER BY title COLLATE NOCASE ASC");
        } else if (sortMode == QLatin1String("playtime")) {
            sql.append(" ORDER BY playtime_minutes DESC, title COLLATE NOCASE ASC");
        } else if (sortMode == QLatin1String("recent")) {
            sql.append(" ORDER BY last_played_epoch DESC, title COLLATE NOCASE ASC");
        } else if (sortMode == QLatin1String("size")) {
            sql.append(" ORDER BY install_size_bytes DESC, title COLLATE NOCASE ASC");
        } else {
            // Hits idx_steam_games_sort covering index directly!
            sql.append(" ORDER BY installed DESC, favorite DESC, last_played_epoch DESC, title COLLATE NOCASE ASC");
        }

        if (limit > 0)
            sql.append(" LIMIT " + QByteArray::number(limit));
        sql.append(';');

        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), sql.constData(), -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (hasSearch) {
                QString esc = q;
                esc.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
                esc.replace(QLatin1Char('%'), QStringLiteral("\\%"));
                esc.replace(QLatin1Char('_'), QStringLiteral("\\_"));
                bindText(api, st.get(), 1, QLatin1Char('%') + esc + QLatin1Char('%'));
            }
            QVector<SteamGameEntry> out;
            while (api->step(st.get()) == kSqliteRow)
                out.append(readGameRow(api, st.get()));
            return out;
        }
    }

    // In-memory fallback if DB isn't open
    QVector<SteamGameEntry> out;
    out.reserve(m_games.size());
    const QString q = searchText.trimmed();
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        const SteamGameEntry &g = it.value();
        if (filterMode == QLatin1String("installed") && !g.installed)
            continue;
        if (filterMode == QLatin1String("favorites") && !g.favorite)
            continue;
        if (filterMode == QLatin1String("local") && !g.isLocalExe)
            continue;
        if (!q.isEmpty() && !g.title.contains(q, Qt::CaseInsensitive) &&
            !QString::number(g.appId).contains(q) &&
            !g.compatNotes.contains(q, Qt::CaseInsensitive)) {
            continue;
        }
        out.append(g);
    }
    std::sort(out.begin(), out.end(), [](const SteamGameEntry &a, const SteamGameEntry &b) {
        if (a.installed != b.installed) return a.installed > b.installed;
        if (a.favorite != b.favorite) return a.favorite > b.favorite;
        if (a.lastPlayedEpoch != b.lastPlayedEpoch) return a.lastPlayedEpoch > b.lastPlayedEpoch;
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });
    if (limit > 0 && out.size() > limit)
        out.resize(limit);
    return out;
}

QVector<SteamGameEntry> SteamLibrary::filterGames(const QString &filterMode, const QString &searchQuery) const {
    return queryGames(filterMode, searchQuery, QStringLiteral("default"), -1);
}

const SteamGameEntry *SteamLibrary::findById(const QString &id) const {
    auto it = m_games.constFind(id);
    return (it == m_games.constEnd()) ? nullptr : &it.value();
}

const SteamGameEntry *SteamLibrary::findByAppId(quint32 appId) const {
    if (appId == 0)
        return nullptr;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        if (it.value().appId == appId)
            return &it.value();
    }
    return nullptr;
}

bool SteamLibrary::upsertGame(const SteamGameEntry &game, bool emitChanged) {
    if (game.id.isEmpty())
        return false;
    SteamGameEntry copy = game;
    if (copy.appId > 0) {
        if (copy.boxArtUrl.isEmpty())
            copy.boxArtUrl = QStringLiteral("%1/%2/library_600x900.jpg").arg(m_cfg.steamCdnBaseUrl).arg(copy.appId);
        if (copy.heroArtUrl.isEmpty())
            copy.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(copy.appId);
    }
    if (copy.launchCfg.prefixDir.isEmpty())
        copy.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + sanitizeFileId(copy.id);

    m_games.insert(copy.id, copy);
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(copy);
    }
    if (emitChanged)
        Q_EMIT libraryChanged();
    return true;
}

int SteamLibrary::syncGamesDelta(const QVector<SteamGameEntry> &games) {
    if (games.isEmpty())
        return 0;

    int changedRows = 0;
    const Sqlite3Api *api = sqliteApi();
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        auto *db = static_cast<sqlite3 *>(m_sqlite);
        const bool txn = (api && db && execSql(api, db, "BEGIN IMMEDIATE;"));

        for (const auto &g : games) {
            if (g.id.isEmpty())
                continue;
            SteamGameEntry merged = g;
            if (const SteamGameEntry *existing = findById(g.id)) {
                merged.favorite = existing->favorite;
                merged.launchCfg = existing->launchCfg;
                merged.binaryProfile = existing->binaryProfile;
                merged.candidateExes = existing->candidateExes;
                if (!existing->installDir.isEmpty() && merged.installDir.isEmpty())
                    merged.installDir = existing->installDir;
                if (!existing->exePath.isEmpty() && merged.exePath.isEmpty())
                    merged.exePath = existing->exePath;
                merged.installed = existing->installed || merged.installed;
                merged.installSizeBytes = std::max(existing->installSizeBytes, merged.installSizeBytes);
                merged.lastPlayedEpoch = std::max(existing->lastPlayedEpoch, merged.lastPlayedEpoch);
                merged.playtimeMinutes = std::max(existing->playtimeMinutes, merged.playtimeMinutes);
                if (!existing->boxArtPath.isEmpty())
                    merged.boxArtPath = existing->boxArtPath;
                if (!existing->heroArtPath.isEmpty())
                    merged.heroArtPath = existing->heroArtPath;
            } else {
                merged.launchCfg = m_cfg.globalDefaultLaunch;
            }
            if (merged.appId > 0) {
                if (merged.boxArtUrl.isEmpty())
                    merged.boxArtUrl = QStringLiteral("%1/%2/library_600x900.jpg").arg(m_cfg.steamCdnBaseUrl).arg(merged.appId);
                if (merged.heroArtUrl.isEmpty())
                    merged.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(merged.appId);
            }
            if (merged.launchCfg.prefixDir.isEmpty())
                merged.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + sanitizeFileId(merged.id);

            m_games.insert(merged.id, merged);
            if (api && db && persistGameRowLocked(merged)) {
                changedRows += api->changes(db);
            }
        }
        if (txn)
            execSql(api, db, "COMMIT;");
    }

    Q_EMIT libraryChanged();
    return changedRows;
}

bool SteamLibrary::upsertGamesBulk(const QVector<SteamGameEntry> &games) {
    syncGamesDelta(games);
    return true;
}

bool SteamLibrary::removeGame(const QString &id) {
    if (!m_games.contains(id))
        return false;
    m_games.remove(id);
    const Sqlite3Api *api = sqliteApi();
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        if (api && m_sqlite) {
            sqlite3_stmt *raw = nullptr;
            if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), "DELETE FROM steam_games WHERE id = ?1;", -1, &raw, nullptr) == kSqliteOk) {
                StmtGuard st(api, raw);
                bindText(api, st.get(), 1, id);
                api->step(st.get());
            }
        }
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::updateLaunchConfig(const QString &id, const GameLaunchConfig &cfg) {
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->launchCfg = cfg;
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::setGameExecutable(const QString &id, const QString &exePath) {
    auto it = m_games.find(id);
    if (it == m_games.end() || exePath.trimmed().isEmpty())
        return false;
    it->exePath = exePath.trimmed();
    const PeBinaryProfile prof = PeInspector::inspectFile(it->exePath);
    if (prof.valid) {
        it->binaryProfile = prof;
        it->launchCfg.detectedArch = prof.arch;
        if (!it->candidateExes.contains(it->exePath))
            it->candidateExes.prepend(it->exePath);
    }
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::setFavorite(const QString &id, bool favorite) {
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->favorite = favorite;
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::recordPlaySession(const QString &id, qint64 elapsedSeconds) {
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->lastPlayedEpoch = QDateTime::currentSecsSinceEpoch();
    it->playtimeMinutes += std::max<qint64>(1, elapsedSeconds / 60);
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::markGameInstalled(quint32 appId,
                                     const QString &installDir,
                                     const QString &exePath,
                                     qint64 sizeBytes,
                                     const QString &fallbackTitle) {
    if (appId == 0)
        return false;
    const QString id = QStringLiteral("steam_%1").arg(appId);
    auto it = m_games.find(id);
    bool created = false;
    if (it == m_games.end()) {
        SteamGameEntry g;
        g.id = id;
        g.appId = appId;
        g.title = fallbackTitle.trimmed().isEmpty() ? QStringLiteral("Steam App %1").arg(appId) : fallbackTitle.trimmed();
        g.compatTier = CompatTier::Playable;
        g.compatNotes = QStringLiteral("Steam AppID %1").arg(appId);
        g.boxArtUrl = QStringLiteral("%1/%2/library_600x900.jpg").arg(m_cfg.steamCdnBaseUrl).arg(appId);
        g.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(appId);
        g.launchCfg = m_cfg.globalDefaultLaunch;
        g.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + id;
        it = m_games.insert(id, g);
        created = true;
    }

    it->installed = true;
    it->installDir = installDir;

    const QVector<PeBinaryProfile> cands = PeInspector::discoverExecutables(installDir);
    it->candidateExes.clear();
    for (const PeBinaryProfile &p : cands)
        it->candidateExes.append(p.filePath);

    if (!exePath.trimmed().isEmpty() && QFileInfo::exists(exePath)) {
        it->exePath = exePath.trimmed();
        it->binaryProfile = PeInspector::inspectFile(it->exePath);
    } else if (!cands.isEmpty()) {
        it->exePath = cands.first().filePath;
        it->binaryProfile = cands.first();
    }
    if (it->binaryProfile.valid) {
        if (created)
            PeInspector::applyRecommendations(it->launchCfg, it->binaryProfile);
        else
            it->launchCfg.detectedArch = it->binaryProfile.arch;
    }

    it->installSizeBytes = (sizeBytes > 0) ? sizeBytes : computeDirectorySizeBytes(installDir);
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::inspectAndApplyProfile(const QString &id) {
    auto it = m_games.find(id);
    if (it == m_games.end() || it->exePath.isEmpty())
        return false;
    const PeBinaryProfile prof = PeInspector::inspectFile(it->exePath);
    if (!prof.valid)
        return false;
    it->binaryProfile = prof;
    PeInspector::applyRecommendations(it->launchCfg, prof);
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
    }
    Q_EMIT libraryChanged();
    return true;
}

// ---------------------------------------------------------------------------
// Persistent Download Queue SQLite Table (P4B)
// ---------------------------------------------------------------------------
QVector<DownloadQueueItem> SteamLibrary::loadDownloadQueue() const {
    QVector<DownloadQueueItem> out;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return out;

    static constexpr const char *kSql =
        "SELECT job_id, app_id, title, target_dir, status, validate_mode, progress_pct, "
        "downloaded_bytes, total_bytes, retry_count, created_epoch_ms, updated_epoch_ms, "
        "error_msg, error_code FROM steam_downloads ORDER BY created_epoch_ms ASC;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return out;
    StmtGuard st(api, raw);
    while (api->step(st.get()) == kSqliteRow) {
        DownloadQueueItem it;
        it.jobId = colText(api, st.get(), 0);
        it.appId = static_cast<quint32>(api->column_int64(st.get(), 1));
        it.title = colText(api, st.get(), 2);
        it.targetDir = colText(api, st.get(), 3);
        it.status = colText(api, st.get(), 4);
        it.validateMode = api->column_int(st.get(), 5) != 0;
        it.progressPct = api->column_double(st.get(), 6);
        it.downloadedBytes = api->column_int64(st.get(), 7);
        it.totalBytes = api->column_int64(st.get(), 8);
        it.retryCount = api->column_int(st.get(), 9);
        it.createdEpochMs = api->column_int64(st.get(), 10);
        it.updatedEpochMs = api->column_int64(st.get(), 11);
        it.errorMsg = colText(api, st.get(), 12);
        it.errorCode = colText(api, st.get(), 13);
        out.append(it);
    }
    return out;
}

bool SteamLibrary::upsertDownloadQueueItem(const DownloadQueueItem &item) {
    if (item.jobId.isEmpty())
        return false;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;

    static constexpr const char *kSql =
        "INSERT INTO steam_downloads("
        "  job_id, app_id, title, target_dir, status, validate_mode, progress_pct,"
        "  downloaded_bytes, total_bytes, retry_count, created_epoch_ms, updated_epoch_ms,"
        "  error_msg, error_code"
        ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14) "
        "ON CONFLICT(job_id) DO UPDATE SET "
        "  status=excluded.status, progress_pct=excluded.progress_pct,"
        "  downloaded_bytes=excluded.downloaded_bytes, total_bytes=excluded.total_bytes,"
        "  retry_count=excluded.retry_count, updated_epoch_ms=excluded.updated_epoch_ms,"
        "  error_msg=excluded.error_msg, error_code=excluded.error_code;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    bindText(api, st.get(), 1, item.jobId);
    api->bind_int64(st.get(), 2, static_cast<std::int64_t>(item.appId));
    bindText(api, st.get(), 3, item.title);
    bindText(api, st.get(), 4, item.targetDir);
    bindText(api, st.get(), 5, item.status);
    api->bind_int(st.get(), 6, item.validateMode ? 1 : 0);
    api->bind_double(st.get(), 7, item.progressPct);
    api->bind_int64(st.get(), 8, item.downloadedBytes);
    api->bind_int64(st.get(), 9, item.totalBytes);
    api->bind_int(st.get(), 10, item.retryCount);
    api->bind_int64(st.get(), 11, item.createdEpochMs);
    api->bind_int64(st.get(), 12, item.updatedEpochMs > 0 ? item.updatedEpochMs : QDateTime::currentMSecsSinceEpoch());
    bindText(api, st.get(), 13, item.errorMsg);
    bindText(api, st.get(), 14, item.errorCode);
    return api->step(st.get()) == kSqliteDone;
}

bool SteamLibrary::removeDownloadQueueItem(const QString &jobId) {
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), "DELETE FROM steam_downloads WHERE job_id = ?1;", -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    bindText(api, st.get(), 1, jobId);
    return api->step(st.get()) == kSqliteDone;
}

bool SteamLibrary::clearFinishedDownloadQueueItems() {
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;
    return execSql(api, static_cast<sqlite3 *>(m_sqlite),
                   "DELETE FROM steam_downloads WHERE status IN ('completed', 'failed', 'cancelled');");
}

// ---------------------------------------------------------------------------
// Local EXE import & Async Installed-Folder Scanner (P3C)
// ---------------------------------------------------------------------------
SteamGameEntry SteamLibrary::addLocalExeGame(const QString &exePath, const QString &customTitle) {
    const QFileInfo fi(exePath);
    const QString absPath = fi.absoluteFilePath();
    const QByteArray hash = QCryptographicHash::hash(absPath.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);

    SteamGameEntry g;
    g.id = QStringLiteral("local_") + QString::fromLatin1(hash);
    g.appId = 0;
    g.title = customTitle.trimmed().isEmpty() ? fi.completeBaseName() : customTitle.trimmed();
    g.installDir = fi.absolutePath();
    g.exePath = absPath;
    g.candidateExes = QStringList{absPath};
    g.installed = fi.exists();
    g.isLocalExe = true;
    g.compatTier = CompatTier::LocalExe;
    g.compatNotes = QStringLiteral("DRM-Free / Local Windows executable");
    g.installSizeBytes = fi.exists() ? fi.size() : 0;
    g.launchCfg = m_cfg.globalDefaultLaunch;
    g.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + g.id;

    if (fi.exists()) {
        g.binaryProfile = PeInspector::inspectFile(absPath);
        if (g.binaryProfile.valid) {
            PeInspector::applyRecommendations(g.launchCfg, g.binaryProfile);
            g.compatNotes = g.binaryProfile.summaryString();
        }
    }

    upsertGame(g, true);

    // Compute exact full directory size off-thread so GUI never blocks.
    if (fi.exists()) {
        const QString gameId = g.id;
        const QString dir = g.installDir;
        QPointer<SteamLibrary> self(this);
        QThreadPool::globalInstance()->start([self, gameId, dir]() {
            const qint64 sz = computeDirectorySizeBytes(dir);
            if (!self)
                return;
            QMetaObject::invokeMethod(self.data(), [self, gameId, sz]() {
                if (!self)
                    return;
                auto it = self->m_games.find(gameId);
                if (it != self->m_games.end() && sz > it->installSizeBytes) {
                    it->installSizeBytes = sz;
                    {
                        std::lock_guard<std::mutex> lock(self->m_dbMutex);
                        self->persistGameRowLocked(*it);
                    }
                    Q_EMIT self->libraryChanged();
                }
            }, Qt::QueuedConnection);
        });
    }
    return g;
}

int SteamLibrary::scanInstalledFolders() {
    QStringList roots;
    if (!m_cfg.libraryInstallRoot.trimmed().isEmpty())
        roots.append(m_cfg.libraryInstallRoot.trimmed());
    if (!m_cfg.sdLibraryRoot.trimmed().isEmpty())
        roots.append(m_cfg.sdLibraryRoot.trimmed());

    const QVector<ScannedGameCandidate> scanned = runFolderScanOffThread(roots);
    int discovered = 0;
    int updated = 0;
    for (const ScannedGameCandidate &c : scanned) {
        if (c.isSteamApp && c.appId > 0) {
            const bool existed = (findByAppId(c.appId) != nullptr);
            markGameInstalled(c.appId, c.installDir, c.exePath, c.sizeBytes, c.title);
            if (existed) ++updated;
            else ++discovered;
            continue;
        }
        bool alreadyKnown = false;
        for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
            if (it.value().installDir == c.installDir || it.value().exePath == c.exePath) {
                alreadyKnown = true;
                break;
            }
        }
        if (!alreadyKnown) {
            SteamGameEntry g = addLocalExeGame(c.exePath, c.title);
            if (auto it = m_games.find(g.id); it != m_games.end()) {
                it->candidateExes = c.candidateExes;
                it->installSizeBytes = c.sizeBytes;
                std::lock_guard<std::mutex> lock(m_dbMutex);
                persistGameRowLocked(*it);
            }
            ++discovered;
        }
    }
    Q_EMIT installedScanFinished(discovered, updated);
    return discovered;
}

void SteamLibrary::scanInstalledFoldersAsync() {
    if (m_scanRunning)
        return;
    m_scanRunning = true;

    QStringList roots;
    if (!m_cfg.libraryInstallRoot.trimmed().isEmpty())
        roots.append(m_cfg.libraryInstallRoot.trimmed());
    if (!m_cfg.sdLibraryRoot.trimmed().isEmpty())
        roots.append(m_cfg.sdLibraryRoot.trimmed());

    QPointer<SteamLibrary> self(this);
    QThreadPool::globalInstance()->start([self, roots]() {
        const QVector<ScannedGameCandidate> scanned = runFolderScanOffThread(roots);
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, scanned]() {
            if (!self)
                return;
            self->m_scanRunning = false;
            int discovered = 0;
            int updated = 0;
            for (const ScannedGameCandidate &c : scanned) {
                if (c.isSteamApp && c.appId > 0) {
                    const bool existed = (self->findByAppId(c.appId) != nullptr);
                    self->markGameInstalled(c.appId, c.installDir, c.exePath, c.sizeBytes, c.title);
                    if (existed) ++updated;
                    else ++discovered;
                    continue;
                }
                bool alreadyKnown = false;
                for (auto it = self->m_games.cbegin(); it != self->m_games.cend(); ++it) {
                    if (it.value().installDir == c.installDir || it.value().exePath == c.exePath) {
                        alreadyKnown = true;
                        break;
                    }
                }
                if (!alreadyKnown) {
                    SteamGameEntry g = self->addLocalExeGame(c.exePath, c.title);
                    if (auto it = self->m_games.find(g.id); it != self->m_games.end()) {
                        it->candidateExes = c.candidateExes;
                        it->installSizeBytes = c.sizeBytes;
                        std::lock_guard<std::mutex> lock(self->m_dbMutex);
                        self->persistGameRowLocked(*it);
                    }
                    ++discovered;
                }
            }
            Q_EMIT self->installedScanFinished(discovered, updated);
        }, Qt::QueuedConnection);
    });
}

QString SteamLibrary::detectMainExecutable(const QString &dirPath) {
    const PeBinaryProfile best = PeInspector::discoverBestExecutable(dirPath);
    return best.valid ? best.filePath : QString();
}

qint64 SteamLibrary::computeDirectorySizeBytes(const QString &dirPath) {
    if (dirPath.trimmed().isEmpty() || !QDir(dirPath).exists())
        return 0;
    qint64 total = 0;
    QDirIterator it(dirPath, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

QStringList SteamLibrary::detectMountedSdRoots() {
    QStringList out;
    for (const QStorageInfo &si : QStorageInfo::mountedVolumes()) {
        if (!si.isValid() || !si.isReady() || si.isReadOnly())
            continue;
        const QString mp = si.rootPath();
        if (mp.startsWith(QLatin1String("/run/media/")) ||
            mp.startsWith(QLatin1String("/media/")) ||
            mp.startsWith(QLatin1String("/mnt/sd"))) {
            out.append(mp + QStringLiteral("/DuoLibrary/Games/Steam"));
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// Two-Tier Viewport-Priority Pre-Baked Cover & Hero Pipeline (P3B)
// ---------------------------------------------------------------------------
SteamLibrary::ArtTier SteamLibrary::resolveArtTier(bool hero, const QSize &targetSize) {
    if (hero)
        return ArtTier::HeroBlur;
    if (targetSize.isValid() && targetSize.width() > 0 && targetSize.width() <= 140)
        return ArtTier::ListThumb;
    return ArtTier::StageCover;
}

QString SteamLibrary::artTierSuffix(ArtTier tier) {
    switch (tier) {
    case ArtTier::ListThumb: return QStringLiteral("thumb76");
    case ArtTier::StageCover: return QStringLiteral("stage250");
    case ArtTier::HeroBlur: return QStringLiteral("hero96");
    }
    return QStringLiteral("thumb76");
}

QSize SteamLibrary::artTierSize(ArtTier tier) {
    switch (tier) {
    case ArtTier::ListThumb: return QSize(76, 112);
    case ArtTier::StageCover: return QSize(250, 375);
    case ArtTier::HeroBlur: return QSize(96, 54);
    }
    return QSize(76, 112);
}

QString SteamLibrary::artMemKey(const QString &gameId, ArtTier tier) {
    return gameId + QLatin1Char('_') + artTierSuffix(tier);
}

QString SteamLibrary::artDiskPath(const QString &gameId, ArtTier tier) const {
    return artworkCacheDir() + QLatin1Char('/') + sanitizeFileId(gameId) + QLatin1Char('_') +
           artTierSuffix(tier) + QStringLiteral(".jpg");
}

void SteamLibrary::prioritizeVisible(const QStringList &gameIds) {
    m_priorityGameIds = QSet<QString>(gameIds.begin(), gameIds.end());
    if (m_pendingArtQueue.size() > 1) {
        std::stable_partition(m_pendingArtQueue.begin(), m_pendingArtQueue.end(),
                              [this](const PendingArtRequest &r) {
                                  return m_priorityGameIds.contains(r.gameId);
                              });
        // Prune excess stale low-priority requests so rapid scrolling never builds an unbounded backlog.
        constexpr std::size_t kMaxPending = 48;
        while (m_pendingArtQueue.size() > kMaxPending)
            m_pendingArtQueue.pop_back();
    }
    pumpArtQueue();
}

void SteamLibrary::prioritizeVisibleAppIds(const QVector<quint32> &appIds) {
    QStringList ids;
    ids.reserve(appIds.size());
    for (quint32 id : appIds)
        ids.append(QStringLiteral("steam_%1").arg(id));
    prioritizeVisible(ids);
}

QPixmap SteamLibrary::cachedArtwork(const QString &gameId, bool hero) const {
    if (hero) {
        if (QPixmap *pm = m_artMemCache.object(artMemKey(gameId, ArtTier::HeroBlur)))
            return *pm;
        return {};
    }
    if (QPixmap *pm = m_artMemCache.object(artMemKey(gameId, ArtTier::StageCover)))
        return *pm;
    if (QPixmap *pm = m_artMemCache.object(artMemKey(gameId, ArtTier::ListThumb)))
        return *pm;
    return {};
}

QPixmap SteamLibrary::cachedArtwork(const QString &gameId, bool hero, const QSize &targetSize) const {
    const ArtTier tier = resolveArtTier(hero, targetSize);
    if (QPixmap *pm = m_artMemCache.object(artMemKey(gameId, tier)))
        return *pm;
    return {};
}

void SteamLibrary::bakeAndDecodeOffThread(const QString &gameId,
                                          ArtTier tier,
                                          const QByteArray &rawBytes,
                                          const QString &sourceFilePath,
                                          const QString &bakedDiskPath) {
    const QString memKey = artMemKey(gameId, tier);
    if (m_artMemCache.contains(memKey)) {
        if (QPixmap *pm = m_artMemCache.object(memKey))
            Q_EMIT artworkReady(gameId, tier == ArtTier::HeroBlur, *pm);
        return;
    }
    if (m_inFlightDecode.contains(memKey))
        return;
    m_inFlightDecode.insert(memKey);

    const QSize targetSz = artTierSize(tier);
    const bool isHero = (tier == ArtTier::HeroBlur);
    const bool needBake = !rawBytes.isEmpty() || (!sourceFilePath.isEmpty() && sourceFilePath != bakedDiskPath);
    const QString thumbAlsoPath = (!isHero && tier == ArtTier::StageCover)
                                      ? artDiskPath(gameId, ArtTier::ListThumb)
                                      : QString();

    QPointer<SteamLibrary> self(this);
    m_artPool->start([self, gameId, tier, isHero, rawBytes, sourceFilePath, bakedDiskPath, thumbAlsoPath, targetSz, memKey, needBake]() {
        QImage img;
        if (!rawBytes.isEmpty()) {
            QBuffer buf;
            buf.setData(rawBytes);
            buf.open(QIODevice::ReadOnly);
            QImageReader reader(&buf);
            reader.setAutoTransform(true);
            const QSize orig = reader.size();
            if (orig.isValid() && !orig.isEmpty())
                reader.setScaledSize(orig.scaled(targetSz, Qt::KeepAspectRatioByExpanding));
            img = reader.read();
        } else {
            QImageReader reader(sourceFilePath);
            reader.setAutoTransform(true);
            const QSize orig = reader.size();
            if (orig.isValid() && !orig.isEmpty() && (orig.width() > targetSz.width() || orig.height() > targetSz.height()))
                reader.setScaledSize(orig.scaled(targetSz, Qt::KeepAspectRatioByExpanding));
            img = reader.read();
        }

        if (!img.isNull()) {
            if (img.size() != targetSz) {
                QImage scaled = img.scaled(targetSz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                const int ox = std::max(0, (scaled.width() - targetSz.width()) / 2);
                const int oy = std::max(0, (scaled.height() - targetSz.height()) / 2);
                img = scaled.copy(ox, oy, std::min(targetSz.width(), scaled.width()),
                                  std::min(targetSz.height(), scaled.height()));
            }
            if (isHero && needBake)
                img = boxBlurTinyHero(img, 3);

            if (needBake && !bakedDiskPath.isEmpty()) {
                QDir().mkpath(QFileInfo(bakedDiskPath).absolutePath());
                QSaveFile sf(bakedDiskPath);
                if (sf.open(QIODevice::WriteOnly)) {
                    img.save(&sf, "JPEG", 82);
                    sf.commit();
                }
                // Also pre-bake the 76x112 list thumbnail from the same bytes so zero second download is needed!
                if (!thumbAlsoPath.isEmpty() && !QFileInfo::exists(thumbAlsoPath)) {
                    const QImage thumb = img.scaled(QSize(76, 112), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                    QSaveFile tsf(thumbAlsoPath);
                    if (tsf.open(QIODevice::WriteOnly)) {
                        thumb.save(&tsf, "JPEG", 82);
                        tsf.commit();
                    }
                }
            }
        }

        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, gameId, isHero, img, memKey, bakedDiskPath]() {
            if (!self)
                return;
            self->m_inFlightDecode.remove(memKey);
            if (img.isNull())
                return;
            QPixmap pm = QPixmap::fromImage(img);
            self->m_artMemCache.insert(memKey, new QPixmap(pm));
            auto it = self->m_games.find(gameId);
            if (it != self->m_games.end() && !bakedDiskPath.isEmpty()) {
                if (isHero)
                    it->heroArtPath = bakedDiskPath;
                else
                    it->boxArtPath = bakedDiskPath;
            }
            Q_EMIT self->artworkReady(gameId, isHero, pm);
        }, Qt::QueuedConnection);
    });
}

void SteamLibrary::requestArtwork(const SteamGameEntry &game, bool hero, const QSize &targetSize) {
    const ArtTier tier = resolveArtTier(hero, targetSize);
    const QString memKey = artMemKey(game.id, tier);

    if (QPixmap *pm = m_artMemCache.object(memKey)) {
        Q_EMIT artworkReady(game.id, hero, *pm);
        return;
    }

    // 1. Check pre-baked exact-tier JPEG on disk (~0.5 ms NEON libjpeg-turbo decode!)
    const QString bakedPath = artDiskPath(game.id, tier);
    if (QFileInfo::exists(bakedPath) && QFileInfo(bakedPath).size() > 64) {
        bakeAndDecodeOffThread(game.id, tier, {}, bakedPath, bakedPath);
        return;
    }

    // 2. If requesting 76x112 list thumb and 250x375 stage cover is already on disk, bake locally!
    if (tier == ArtTier::ListThumb) {
        const QString stagePath = artDiskPath(game.id, ArtTier::StageCover);
        if (QFileInfo::exists(stagePath) && QFileInfo(stagePath).size() > 64) {
            bakeAndDecodeOffThread(game.id, tier, {}, stagePath, bakedPath);
            return;
        }
    }

    // 3. Explicit local art file path
    const QString explicitPath = hero ? game.heroArtPath : game.boxArtPath;
    if (!explicitPath.isEmpty() && QFileInfo::exists(explicitPath) && QFileInfo(explicitPath).size() > 64) {
        bakeAndDecodeOffThread(game.id, tier, {}, explicitPath, bakedPath);
        return;
    }

    // 4. Queue viewport-prioritized CDN fetch (deduplicated per gameId + hero/box!)
    const QString url = hero ? game.heroArtUrl : game.boxArtUrl;
    if (url.isEmpty())
        return;

    const QString netKey = game.id + (hero ? QStringLiteral("_hero") : QStringLiteral("_box"));
    if (m_inFlightNet.contains(netKey))
        return;

    PendingArtRequest req;
    req.gameId = game.id;
    req.appId = game.appId;
    req.tier = tier;
    req.url = url;
    if (!hero && game.appId > 0)
        req.fallbackUrl = QStringLiteral("%1/%2/header.jpg").arg(m_cfg.steamCdnBaseUrl).arg(game.appId);
    else if (hero && game.appId > 0)
        req.fallbackUrl = QStringLiteral("%1/%2/header.jpg").arg(m_cfg.steamCdnBaseUrl).arg(game.appId);

    // Avoid duplicate queued entry for same netKey
    for (const PendingArtRequest &qItem : m_pendingArtQueue) {
        const QString qNetKey = qItem.gameId + (qItem.tier == ArtTier::HeroBlur ? QStringLiteral("_hero") : QStringLiteral("_box"));
        if (qNetKey == netKey)
            return;
    }

    if (m_priorityGameIds.contains(game.id) || tier == ArtTier::StageCover || tier == ArtTier::HeroBlur)
        m_pendingArtQueue.push_front(req);
    else
        m_pendingArtQueue.push_back(req);

    if (m_pendingArtQueue.size() > 64)
        m_pendingArtQueue.pop_back();

    pumpArtQueue();
}

void SteamLibrary::pumpArtQueue() {
    constexpr int kMaxConcurrentNet = 4;
    while (m_activeNetFetches < kMaxConcurrentNet && !m_pendingArtQueue.empty()) {
        PendingArtRequest req = m_pendingArtQueue.front();
        m_pendingArtQueue.pop_front();
        const QString netKey = req.gameId + (req.tier == ArtTier::HeroBlur ? QStringLiteral("_hero") : QStringLiteral("_box"));
        if (m_inFlightNet.contains(netKey))
            continue;
        m_inFlightNet.insert(netKey);
        ++m_activeNetFetches;
        startArtNetworkFetch(req, false);
    }
}

void SteamLibrary::startArtNetworkFetch(const PendingArtRequest &req, bool isFallbackRetry) {
    const QString targetUrl = isFallbackRetry ? req.fallbackUrl : req.url;
    QNetworkRequest netReq{QUrl(targetUrl)};
    netReq.setTransferTimeout(10000);
    netReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    netReq.setRawHeader("User-Agent", "DuoSteam/2.0 (RetroidPocketDuoLite ARM64)");

    QNetworkReply *reply = m_nam->get(netReq);
    const QString netKey = req.gameId + (req.tier == ArtTier::HeroBlur ? QStringLiteral("_hero") : QStringLiteral("_box"));
    QPointer<SteamLibrary> self(this);

    connect(reply, &QNetworkReply::finished, this, [self, reply, req, isFallbackRetry, netKey]() {
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = (reply->error() == QNetworkReply::NoError) && (httpCode == 0 || (httpCode >= 200 && httpCode < 300));
        const QByteArray bytes = ok ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (!self)
            return;

        // Automatic header.jpg fallback on 404 (or missing library_600x900.jpg / library_hero.jpg)
        if ((!ok || bytes.size() < 64) && !isFallbackRetry && !req.fallbackUrl.isEmpty() && req.fallbackUrl != req.url) {
            self->startArtNetworkFetch(req, true);
            return;
        }

        self->m_inFlightNet.remove(netKey);
        self->m_activeNetFetches = std::max(0, self->m_activeNetFetches - 1);

        if (bytes.size() >= 64) {
            // Bake StageCover + ListThumb together for box art, or HeroBlur for hero art
            const ArtTier primaryTier = (req.tier == ArtTier::HeroBlur) ? ArtTier::HeroBlur : ArtTier::StageCover;
            const QString primaryBaked = self->artDiskPath(req.gameId, primaryTier);
            if (req.tier == ArtTier::ListThumb) {
                self->bakeAndDecodeOffThread(req.gameId, ArtTier::ListThumb, bytes, {},
                                             self->artDiskPath(req.gameId, ArtTier::ListThumb));
            } else {
                self->bakeAndDecodeOffThread(req.gameId, primaryTier, bytes, {}, primaryBaked);
            }
        }
        self->pumpArtQueue();
    });
}

} // namespace duosteam
