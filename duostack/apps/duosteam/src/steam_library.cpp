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
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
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

const HardwareTestRecord *findBundledLedgerRecord(const QHash<QString, HardwareTestRecord> &bundledById,
                                                  const QHash<quint32, HardwareTestRecord> &bundledByAppId,
                                                  const QString &gameId,
                                                  quint32 appId) {
    if (!gameId.isEmpty()) {
        if (auto it = bundledById.constFind(gameId); it != bundledById.constEnd())
            return &it.value();
    }
    if (appId > 0) {
        if (auto it = bundledByAppId.constFind(appId); it != bundledByAppId.constEnd())
            return &it.value();
    }
    return nullptr;
}

void applyLedgerDefaultsToLaunchConfig(GameLaunchConfig &cfg, const HardwareTestRecord &rec) {
    if (rec.source == QLatin1String("bundled")) {
        if (!rec.ledgerBackend.isEmpty())
            cfg.graphicsBackend = parseGraphicsBackend(rec.ledgerBackend);
        if (!rec.ledgerCpu.isEmpty())
            cfg.cpuBackend = parseCpuBackend(rec.ledgerCpu);
        if (!rec.ledgerSteamMode.isEmpty())
            cfg.steamMode = parseSteamMode(rec.ledgerSteamMode);
        if (!rec.ledgerRes.isEmpty()) {
            const QString lowRes = rec.ledgerRes.trimmed().toLower();
            if (lowRes.contains(QLatin1String("540")) || lowRes.contains(QLatin1String("576")) ||
                lowRes.contains(QLatin1String("675")) || lowRes.contains(QLatin1String("720"))) {
                cfg.resolution = parseResolutionPreset(lowRes);
            }
        }
        if (rec.ledgerFpsCap >= 0)
            cfg.fpsCap = parseFpsCap(rec.ledgerFpsCap);
        if (!rec.ledgerDrsMode.isEmpty())
            cfg.drsMode = parseDrsMode(rec.ledgerDrsMode);
        if (!rec.ledgerFaceButtonLayout.isEmpty())
            cfg.faceButtonLayout = parseGamepadFaceLayout(rec.ledgerFaceButtonLayout);
    }
    // Built-in Hatsune Miku: Project DIVA Mega Mix+ (1761390) defaults when bundled ledger JSON is absent
    // or omits fields: Adaptive DRS Auto, Official Steam Client (Denuvo), and PlayStation positional face buttons.
    if (rec.appId == 1761390u) {
        if (rec.source != QLatin1String("bundled") || rec.ledgerDrsMode.isEmpty())
            cfg.drsMode = DrsMode::Auto;
        if (rec.source != QLatin1String("bundled") || rec.ledgerSteamMode.isEmpty())
            cfg.steamMode = SteamMode::RealSteam;
        if ((rec.source != QLatin1String("bundled") || rec.ledgerFaceButtonLayout.isEmpty()) &&
            cfg.faceButtonLayout == GamepadFaceLayout::GlobalDefault) {
            cfg.faceButtonLayout = GamepadFaceLayout::XboxPositional;
        }
    }
}

// One-time idempotent SM6125 v2 migration: promotes legacy "dxvk-sarek" defaults to "dxvk"
// (DXVK 2.7.1) in config/global and steam_games.launch_cfg_json, tracked via PRAGMA user_version=2
// and steam_kv('meta/sm6125_v2_defaults_migrated') so later manual user overrides are always respected.
void migrateSm6125DefaultsOnceLocked(const Sqlite3Api *api, sqlite3 *db) {
    if (!api || !db)
        return;

    int userVersion = 0;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "PRAGMA user_version;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow)
                userVersion = api->column_int(st.get(), 0);
        }
    }
    if (userVersion >= 2)
        return;

    bool alreadyMarked = false;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT value FROM steam_kv WHERE key = 'meta/sm6125_v2_defaults_migrated' LIMIT 1;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow && colText(api, st.get(), 0) == QLatin1String("1"))
                alreadyMarked = true;
        }
    }
    if (alreadyMarked) {
        execSql(api, db, "PRAGMA user_version = 2;");
        return;
    }

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    if (!execSql(api, db, "BEGIN IMMEDIATE;"))
        return;

    // 1. Migrate config/global -> globalDefaultLaunch.graphicsBackend
    {
        QString globalJson;
        {
            sqlite3_stmt *raw = nullptr;
            if (api->prepare_v2(db, "SELECT value FROM steam_kv WHERE key = 'config/global' LIMIT 1;", -1, &raw, nullptr) == kSqliteOk) {
                StmtGuard st(api, raw);
                if (api->step(st.get()) == kSqliteRow)
                    globalJson = colText(api, st.get(), 0);
            }
        }
        if (!globalJson.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(globalJson.toUtf8());
            if (doc.isObject()) {
                QJsonObject rootObj = doc.object();
                if (rootObj.value(QStringLiteral("globalDefaultLaunch")).isObject()) {
                    QJsonObject defObj = rootObj.value(QStringLiteral("globalDefaultLaunch")).toObject();
                    const QString curGpu = defObj.value(QStringLiteral("graphicsBackend")).toString().trimmed().toLower();
                    if (curGpu.isEmpty() || curGpu == QLatin1String("dxvk-sarek")) {
                        defObj.insert(QStringLiteral("graphicsBackend"), QStringLiteral("dxvk"));
                        rootObj.insert(QStringLiteral("globalDefaultLaunch"), defObj);
                        const QString updatedJson = QString::fromUtf8(QJsonDocument(rootObj).toJson(QJsonDocument::Compact));
                        sqlite3_stmt *updRaw = nullptr;
                        if (api->prepare_v2(db, "UPDATE steam_kv SET value = ?1, updated_at = ?2 WHERE key = 'config/global';", -1, &updRaw, nullptr) == kSqliteOk) {
                            StmtGuard upd(api, updRaw);
                            bindText(api, upd.get(), 1, updatedJson);
                            api->bind_int64(upd.get(), 2, nowSec);
                            api->step(upd.get());
                        }
                    }
                }
            }
        }
    }

    // 2. Migrate steam_games.launch_cfg_json rows with legacy "dxvk-sarek" -> "dxvk"
    {
        QVector<QPair<QString, QString>> updates;
        {
            sqlite3_stmt *raw = nullptr;
            if (api->prepare_v2(db, "SELECT id, launch_cfg_json FROM steam_games;", -1, &raw, nullptr) == kSqliteOk) {
                StmtGuard st(api, raw);
                while (api->step(st.get()) == kSqliteRow) {
                    const QString id = colText(api, st.get(), 0);
                    const QString cfgJson = colText(api, st.get(), 1);
                    if (id.isEmpty() || cfgJson.isEmpty())
                        continue;
                    const QJsonDocument doc = QJsonDocument::fromJson(cfgJson.toUtf8());
                    if (!doc.isObject())
                        continue;
                    QJsonObject obj = doc.object();
                    if (!obj.contains(QStringLiteral("graphicsBackend")))
                        continue;
                    const QString curGpu = obj.value(QStringLiteral("graphicsBackend")).toString().trimmed().toLower();
                    if (curGpu.isEmpty() || curGpu == QLatin1String("dxvk-sarek")) {
                        obj.insert(QStringLiteral("graphicsBackend"), QStringLiteral("dxvk"));
                        updates.append({id, QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact))});
                    }
                }
            }
        }
        if (!updates.isEmpty()) {
            sqlite3_stmt *updRaw = nullptr;
            if (api->prepare_v2(db, "UPDATE steam_games SET launch_cfg_json = ?1, updated_at = ?2 WHERE id = ?3;", -1, &updRaw, nullptr) == kSqliteOk) {
                StmtGuard upd(api, updRaw);
                for (const auto &u : updates) {
                    api->reset(upd.get());
                    api->clear_bindings(upd.get());
                    bindText(api, upd.get(), 1, u.second);
                    api->bind_int64(upd.get(), 2, nowSec);
                    bindText(api, upd.get(), 3, u.first);
                    api->step(upd.get());
                }
            }
        }
    }

    // 3. Record completion marker + bump PRAGMA user_version
    {
        sqlite3_stmt *markRaw = nullptr;
        if (api->prepare_v2(db,
                            "INSERT INTO steam_kv(key, value, updated_at) VALUES('meta/sm6125_v2_defaults_migrated', '1', ?1) "
                            "ON CONFLICT(key) DO UPDATE SET value='1', updated_at=excluded.updated_at;",
                            -1, &markRaw, nullptr) == kSqliteOk) {
            StmtGuard mark(api, markRaw);
            api->bind_int64(mark.get(), 1, nowSec);
            api->step(mark.get());
        }
    }
    execSql(api, db, "COMMIT;");
    execSql(api, db, "PRAGMA user_version = 2;");
}

// One-time idempotent v3 migration: applies bundled hardware_compat_ledger.json faceButtonLayout
// (and PlayStation positional default "xbox" for Hatsune Miku 1761390) to existing steam_games rows
// whose launch_cfg_json still uses "global" with no custom button map. Tracked via PRAGMA user_version=3
// and steam_kv('meta/gamepad_face_layout_v3_migrated') so user overrides are never clobbered.
void migrateLedgerFaceButtonLayoutsOnce(const Sqlite3Api *api,
                                        sqlite3 *db,
                                        QHash<QString, SteamGameEntry> &games,
                                        const QHash<QString, HardwareTestRecord> &bundledById,
                                        const QHash<quint32, HardwareTestRecord> &bundledByAppId) {
    if (!api || !db)
        return;

    int userVersion = 0;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "PRAGMA user_version;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow)
                userVersion = api->column_int(st.get(), 0);
        }
    }
    if (userVersion >= 3)
        return;

    bool alreadyMarked = false;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT value FROM steam_kv WHERE key = 'meta/gamepad_face_layout_v3_migrated' LIMIT 1;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow && colText(api, st.get(), 0) == QLatin1String("1"))
                alreadyMarked = true;
        }
    }
    if (alreadyMarked) {
        execSql(api, db, "PRAGMA user_version = 3;");
        return;
    }

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    if (!execSql(api, db, "BEGIN IMMEDIATE;"))
        return;

    QVector<QPair<QString, QString>> updates;
    for (auto it = games.begin(); it != games.end(); ++it) {
        SteamGameEntry &g = it.value();
        if (g.launchCfg.faceButtonLayout != GamepadFaceLayout::GlobalDefault ||
            !g.launchCfg.customButtonMap.isEmpty()) {
            continue;
        }
        GamepadFaceLayout target = GamepadFaceLayout::GlobalDefault;
        if (auto bit = bundledById.constFind(g.id); bit != bundledById.constEnd() && !bit->ledgerFaceButtonLayout.isEmpty()) {
            target = parseGamepadFaceLayout(bit->ledgerFaceButtonLayout);
        } else if (g.appId > 0) {
            if (auto bait = bundledByAppId.constFind(g.appId); bait != bundledByAppId.constEnd() && !bait->ledgerFaceButtonLayout.isEmpty()) {
                target = parseGamepadFaceLayout(bait->ledgerFaceButtonLayout);
            }
        }
        if (target == GamepadFaceLayout::GlobalDefault && g.appId == 1761390u)
            target = GamepadFaceLayout::XboxPositional;

        if (target != GamepadFaceLayout::GlobalDefault) {
            g.launchCfg.faceButtonLayout = target;
            const QString cfgJson = QString::fromUtf8(QJsonDocument(g.launchCfg.toJson()).toJson(QJsonDocument::Compact));
            updates.append({g.id, cfgJson});
        }
    }

    if (!updates.isEmpty()) {
        sqlite3_stmt *updRaw = nullptr;
        if (api->prepare_v2(db, "UPDATE steam_games SET launch_cfg_json = ?1, updated_at = ?2 WHERE id = ?3;", -1, &updRaw, nullptr) == kSqliteOk) {
            StmtGuard upd(api, updRaw);
            for (const auto &u : updates) {
                api->reset(upd.get());
                api->clear_bindings(upd.get());
                bindText(api, upd.get(), 1, u.second);
                api->bind_int64(upd.get(), 2, nowSec);
                bindText(api, upd.get(), 3, u.first);
                api->step(upd.get());
            }
        }
    }

    {
        sqlite3_stmt *markRaw = nullptr;
        if (api->prepare_v2(db,
                            "INSERT INTO steam_kv(key, value, updated_at) VALUES('meta/gamepad_face_layout_v3_migrated', '1', ?1) "
                            "ON CONFLICT(key) DO UPDATE SET value='1', updated_at=excluded.updated_at;",
                            -1, &markRaw, nullptr) == kSqliteOk) {
            StmtGuard mark(api, markRaw);
            api->bind_int64(mark.get(), 1, nowSec);
            api->step(mark.get());
        }
    }
    execSql(api, db, "COMMIT;");
    execSql(api, db, "PRAGMA user_version = 3;");
}

// One-time idempotent v4 migration: upgrades existing steam_games.launch_cfg_json rows whose
// bundled hardware_compat_ledger.json specifies "drsMode": "auto" (including Hatsune Miku 1761390)
// from "drsMode": "off" -> "auto" and "steamMode": "shim" -> "real" where ledger specifies
// "steamMode": "real". Tracked via PRAGMA user_version=4 and steam_kv('meta/drs_ledger_v4_migrated')
// so any subsequent manual user toggle is always preserved.
void migrateLedgerDrsAndSteamModeOnce(const Sqlite3Api *api,
                                      sqlite3 *db,
                                      QHash<QString, SteamGameEntry> &games,
                                      const QHash<QString, HardwareTestRecord> &bundledById,
                                      const QHash<quint32, HardwareTestRecord> &bundledByAppId) {
    if (!api || !db)
        return;

    int userVersion = 0;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "PRAGMA user_version;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow)
                userVersion = api->column_int(st.get(), 0);
        }
    }
    if (userVersion >= 4)
        return;

    bool alreadyMarked = false;
    {
        sqlite3_stmt *raw = nullptr;
        if (api->prepare_v2(db, "SELECT value FROM steam_kv WHERE key = 'meta/drs_ledger_v4_migrated' LIMIT 1;", -1, &raw, nullptr) == kSqliteOk) {
            StmtGuard st(api, raw);
            if (api->step(st.get()) == kSqliteRow && colText(api, st.get(), 0) == QLatin1String("1"))
                alreadyMarked = true;
        }
    }
    if (alreadyMarked) {
        execSql(api, db, "PRAGMA user_version = 4;");
        return;
    }

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    if (!execSql(api, db, "BEGIN IMMEDIATE;"))
        return;

    QVector<QPair<QString, QString>> updates;
    for (auto it = games.begin(); it != games.end(); ++it) {
        SteamGameEntry &g = it.value();
        const HardwareTestRecord *bundled = findBundledLedgerRecord(bundledById, bundledByAppId, g.id, g.appId);

        bool wantAutoDrs = false;
        if (bundled && !bundled->ledgerDrsMode.isEmpty())
            wantAutoDrs = (parseDrsMode(bundled->ledgerDrsMode) == DrsMode::Auto);
        else if (g.appId == 1761390u)
            wantAutoDrs = true;

        bool wantRealSteam = false;
        if (bundled && !bundled->ledgerSteamMode.isEmpty())
            wantRealSteam = (parseSteamMode(bundled->ledgerSteamMode) == SteamMode::RealSteam);
        else if (g.appId == 1761390u)
            wantRealSteam = true;

        bool changed = false;
        if (wantAutoDrs && g.launchCfg.drsMode == DrsMode::Off) {
            g.launchCfg.drsMode = DrsMode::Auto;
            changed = true;
        }
        if (wantRealSteam && g.launchCfg.steamMode == SteamMode::LowRamShim) {
            g.launchCfg.steamMode = SteamMode::RealSteam;
            changed = true;
        }

        if (changed) {
            const QString cfgJson = QString::fromUtf8(QJsonDocument(g.launchCfg.toJson()).toJson(QJsonDocument::Compact));
            updates.append({g.id, cfgJson});
        }
    }

    if (!updates.isEmpty()) {
        sqlite3_stmt *updRaw = nullptr;
        if (api->prepare_v2(db, "UPDATE steam_games SET launch_cfg_json = ?1, updated_at = ?2 WHERE id = ?3;", -1, &updRaw, nullptr) == kSqliteOk) {
            StmtGuard upd(api, updRaw);
            for (const auto &u : updates) {
                api->reset(upd.get());
                api->clear_bindings(upd.get());
                bindText(api, upd.get(), 1, u.second);
                api->bind_int64(upd.get(), 2, nowSec);
                bindText(api, upd.get(), 3, u.first);
                api->step(upd.get());
            }
        }
    }

    {
        sqlite3_stmt *markRaw = nullptr;
        if (api->prepare_v2(db,
                            "INSERT INTO steam_kv(key, value, updated_at) VALUES('meta/drs_ledger_v4_migrated', '1', ?1) "
                            "ON CONFLICT(key) DO UPDATE SET value='1', updated_at=excluded.updated_at;",
                            -1, &markRaw, nullptr) == kSqliteOk) {
            StmtGuard mark(api, markRaw);
            api->bind_int64(mark.get(), 1, nowSec);
            api->step(mark.get());
        }
    }
    execSql(api, db, "COMMIT;");
    execSql(api, db, "PRAGMA user_version = 4;");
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
    // Never trust legacy guessed compat_tier from steam_games; honest status comes solely from
    // steam_compat_tests / bundled hardware test ledger via applyHardwareTestToEntry().
    g.compatStatus = CompatTestStatus::Untested;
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

// Fast O(W*H) 3-pass separable running-sum box blur (smooth Gaussian approximation) +
// rich dark vignette gradient for 600x338 DSI-1 hero backdrops (~3-4 ms off-thread on ARM64).
QImage blurAndVignetteHero(const QImage &src, int radius = 11) {
    QImage img = src.convertToFormat(QImage::Format_RGB32);
    const int w = img.width();
    const int h = img.height();
    if (w < 8 || h < 8 || radius < 1)
        return img;

    const int r = std::min(radius, std::min(w, h) / 4);
    const int win = 2 * r + 1;
    QImage tmp(w, h, QImage::Format_RGB32);

    for (int pass = 0; pass < 3; ++pass) {
        // Horizontal sliding-window pass
        for (int y = 0; y < h; ++y) {
            const auto *sLine = reinterpret_cast<const QRgb *>(img.constScanLine(y));
            auto *dLine = reinterpret_cast<QRgb *>(tmp.scanLine(y));
            int sr = 0, sg = 0, sb = 0;
            for (int kx = -r; kx <= r; ++kx) {
                const QRgb px = sLine[std::clamp(kx, 0, w - 1)];
                sr += qRed(px);
                sg += qGreen(px);
                sb += qBlue(px);
            }
            for (int x = 0; x < w; ++x) {
                dLine[x] = qRgb(sr / win, sg / win, sb / win);
                const QRgb subPx = sLine[std::clamp(x - r, 0, w - 1)];
                const QRgb addPx = sLine[std::clamp(x + r + 1, 0, w - 1)];
                sr += qRed(addPx) - qRed(subPx);
                sg += qGreen(addPx) - qGreen(subPx);
                sb += qBlue(addPx) - qBlue(subPx);
            }
        }

        // Vertical sliding-window pass
        for (int x = 0; x < w; ++x) {
            int sr = 0, sg = 0, sb = 0;
            for (int ky = -r; ky <= r; ++ky) {
                const QRgb px = reinterpret_cast<const QRgb *>(tmp.constScanLine(std::clamp(ky, 0, h - 1)))[x];
                sr += qRed(px);
                sg += qGreen(px);
                sb += qBlue(px);
            }
            for (int y = 0; y < h; ++y) {
                auto *dLine = reinterpret_cast<QRgb *>(img.scanLine(y));
                dLine[x] = qRgb(sr / win, sg / win, sb / win);
                const QRgb subPx = reinterpret_cast<const QRgb *>(tmp.constScanLine(std::clamp(y - r, 0, h - 1)))[x];
                const QRgb addPx = reinterpret_cast<const QRgb *>(tmp.constScanLine(std::clamp(y + r + 1, 0, h - 1)))[x];
                sr += qRed(addPx) - qRed(subPx);
                sg += qGreen(addPx) - qGreen(subPx);
                sb += qBlue(addPx) - qBlue(subPx);
            }
        }
    }

    // Apply smooth dark slate radial + bottom vignette so DSI-1 foreground cards pop with zero banding
    const float invW = 1.0f / static_cast<float>(std::max(1, w - 1));
    const float invH = 1.0f / static_cast<float>(std::max(1, h - 1));
    for (int y = 0; y < h; ++y) {
        auto *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        const float ny = (static_cast<float>(y) * invH) * 2.0f - 1.0f; // -1..1
        const float bottomShade = 1.0f - 0.24f * (static_cast<float>(y) * invH);
        for (int x = 0; x < w; ++x) {
            const float nx = (static_cast<float>(x) * invW) * 2.0f - 1.0f;
            const float dist2 = std::min(1.8f, nx * nx * 0.72f + ny * ny * 0.92f);
            const float vig = std::clamp((0.68f - 0.26f * dist2) * bottomShade, 0.16f, 0.72f);
            const QRgb px = line[x];
            const int rr = std::clamp(static_cast<int>(qRed(px) * vig + 4.0f), 0, 255);
            const int gg = std::clamp(static_cast<int>(qGreen(px) * vig + 7.0f), 0, 255);
            const int bb = std::clamp(static_cast<int>(qBlue(px) * (vig * 1.06f) + 12.0f), 0, 255);
            line[x] = qRgb(rr, gg, bb);
        }
    }
    return img;
}

QString normalizeTitleForMatch(const QString &s) {
    QString out;
    out.reserve(s.size());
    for (const QChar c : s) {
        if (c.isLetterOrNumber())
            out.append(c.toLower());
    }
    return out;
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

// Extract AppID from steam_appid.txt, Goldberg steam_settings, .DepotDownloader marker, or app_<id> folder.
quint32 probeAppIdInGameFolder(const QString &dirPath) {
    const QStringList candidates = {
        dirPath + QStringLiteral("/steam_appid.txt"),
        dirPath + QStringLiteral("/steam_settings/steam_appid.txt"),
        dirPath + QStringLiteral("/.DepotDownloader/duosteam_appid.txt"),
        dirPath + QStringLiteral("/duosteam_appid.txt"),
    };
    for (const QString &path : candidates) {
        if (!QFileInfo::exists(path))
            continue;
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) {
            const quint32 id = QString::fromUtf8(f.read(32)).trimmed().toUInt();
            if (id > 0)
                return id;
        }
    }
    const QString base = QFileInfo(dirPath).fileName();
    if (base.startsWith(QLatin1String("app_"), Qt::CaseInsensitive)) {
        const quint32 id = base.mid(4).toUInt();
        if (id > 0)
            return id;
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
      m_artMemCache(256),
      m_screenTimer(new QTimer(this)),
      m_screenEmitTimer(new QTimer(this)) {
    // Dedicated 2-thread pool for cover art decoding/baking so SM6125 GUI & games never contend.
    m_artPool->setMaxThreadCount(2);

    m_screenTimer->setSingleShot(true);
    connect(m_screenTimer, &QTimer::timeout, this, &SteamLibrary::pumpFeasibilityQueue);

    m_screenEmitTimer->setSingleShot(true);
    m_screenEmitTimer->setInterval(350);
    connect(m_screenEmitTimer, &QTimer::timeout, this, [this]() {
        Q_EMIT libraryChanged();
    });

    ensureDefaultFolders();
    openDatabase();
}

SteamLibrary::~SteamLibrary() {
    stopFeasibilityScreening();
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

QString SteamLibrary::defaultBundledLedgerPath() {
    return QStringLiteral("/usr/share/duosteam/hardware_compat_ledger.json");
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
            "  compat_tier TEXT NOT NULL DEFAULT 'untested',"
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
            "CREATE TABLE IF NOT EXISTS steam_compat_tests ("
            "  game_id TEXT PRIMARY KEY NOT NULL,"
            "  app_id INTEGER NOT NULL DEFAULT 0,"
            "  status TEXT NOT NULL DEFAULT 'untested',"
            "  avg_fps REAL NOT NULL DEFAULT 0.0,"
            "  avg_frame_ms REAL NOT NULL DEFAULT 0.0,"
            "  p99_frame_ms REAL NOT NULL DEFAULT 0.0,"
            "  tested_profile TEXT NOT NULL DEFAULT '',"
            "  tested_epoch_ms INTEGER NOT NULL DEFAULT 0,"
            "  notes TEXT NOT NULL DEFAULT '',"
            "  source TEXT NOT NULL DEFAULT 'user'"
            ");"
            "CREATE INDEX IF NOT EXISTS idx_steam_compat_tests_appid ON steam_compat_tests(app_id);"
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
            ");"
            "CREATE TABLE IF NOT EXISTS steam_sysreq_cache ("
            "  app_id INTEGER PRIMARY KEY NOT NULL,"
            "  min_req_html TEXT NOT NULL DEFAULT '',"
            "  score INTEGER NOT NULL DEFAULT 0,"
            "  unlikely INTEGER NOT NULL DEFAULT 0,"
            "  reason TEXT NOT NULL DEFAULT '',"
            "  min_ram_gb INTEGER NOT NULL DEFAULT 0,"
            "  min_storage_gb INTEGER NOT NULL DEFAULT 0,"
            "  screened_epoch_ms INTEGER NOT NULL DEFAULT 0"
            ");"
            "CREATE TABLE IF NOT EXISTS steam_cloud_ufs_cache ("
            "  app_id INTEGER PRIMARY KEY NOT NULL,"
            "  change_number INTEGER NOT NULL DEFAULT 0,"
            "  ufs_json TEXT NOT NULL DEFAULT '{}',"
            "  fetched_epoch_ms INTEGER NOT NULL DEFAULT 0"
            ");"
            "CREATE TABLE IF NOT EXISTS steam_cloud_state ("
            "  app_id INTEGER PRIMARY KEY NOT NULL,"
            "  steam_id64 TEXT NOT NULL DEFAULT '',"
            "  last_change_number INTEGER NOT NULL DEFAULT 0,"
            "  last_sync_epoch_ms INTEGER NOT NULL DEFAULT 0,"
            "  sync_status TEXT NOT NULL DEFAULT 'idle',"
            "  status_detail TEXT NOT NULL DEFAULT '',"
            "  quota_used_bytes INTEGER NOT NULL DEFAULT 0,"
            "  quota_max_bytes INTEGER NOT NULL DEFAULT 0,"
            "  file_count INTEGER NOT NULL DEFAULT 0"
            ");"
            "CREATE TABLE IF NOT EXISTS steam_cloud_files ("
            "  app_id INTEGER NOT NULL,"
            "  cloud_path TEXT NOT NULL,"
            "  local_path TEXT NOT NULL,"
            "  baseline_sha1 TEXT NOT NULL DEFAULT '',"
            "  baseline_size INTEGER NOT NULL DEFAULT 0,"
            "  baseline_mtime INTEGER NOT NULL DEFAULT 0,"
            "  last_synced_epoch_ms INTEGER NOT NULL DEFAULT 0,"
            "  PRIMARY KEY (app_id, cloud_path)"
            ");";

        if (!execSql(api, raw, kSchemaSql, &m_dbError)) {
            api->close_v2(raw);
            m_sqlite = nullptr;
            return false;
        }
    }

    enforceSecureDbPermissions();
    migrateLegacyDuoKvIfNeeded();
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        migrateSm6125DefaultsOnceLocked(api, static_cast<sqlite3 *>(m_sqlite));
    }
    loadAllFromDatabase();
    // Auto-load optional bundled hardware-tested compatibility ledger if deployed on device
    if (QFileInfo::exists(defaultBundledLedgerPath()))
        loadBundledHardwareLedgerFromJsonFile(defaultBundledLedgerPath());
    const QString userLedger = configDir() + QStringLiteral("/hardware_compat_ledger.json");
    if (QFileInfo::exists(userLedger))
        loadBundledHardwareLedgerFromJsonFile(userLedger);
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        migrateLedgerFaceButtonLayoutsOnce(api,
                                           static_cast<sqlite3 *>(m_sqlite),
                                           m_games,
                                           m_bundledCompatTests,
                                           m_bundledCompatByAppId);
        migrateLedgerDrsAndSteamModeOnce(api,
                                         static_cast<sqlite3 *>(m_sqlite),
                                         m_games,
                                         m_bundledCompatTests,
                                         m_bundledCompatByAppId);
    }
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

void SteamLibrary::loadHardwareTestsLocked() {
    m_userCompatTests.clear();
    m_userCompatByAppId.clear();
    const Sqlite3Api *api = sqliteApi();
    if (!api || !m_sqlite)
        return;

    static constexpr const char *kSql =
        "SELECT game_id, app_id, status, avg_fps, avg_frame_ms, p99_frame_ms, "
        "tested_profile, tested_epoch_ms, notes, source FROM steam_compat_tests;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return;
    StmtGuard st(api, raw);
    while (api->step(st.get()) == kSqliteRow) {
        HardwareTestRecord r;
        r.gameId = colText(api, st.get(), 0).trimmed();
        r.appId = static_cast<quint32>(api->column_int64(st.get(), 1));
        r.status = parseCompatTestStatus(colText(api, st.get(), 2));
        r.avgFps = api->column_double(st.get(), 3);
        r.avgFrameMs = api->column_double(st.get(), 4);
        r.p99FrameMs = api->column_double(st.get(), 5);
        r.testedProfile = colText(api, st.get(), 6);
        r.testedEpochMs = api->column_int64(st.get(), 7);
        r.notes = colText(api, st.get(), 8);
        r.source = colText(api, st.get(), 9);
        if (r.source != QLatin1String("bundled"))
            r.source = QStringLiteral("user");
        const QString key = r.effectiveGameId();
        if (!key.isEmpty())
            m_userCompatTests.insert(key, r);
        if (r.appId > 0)
            m_userCompatByAppId.insert(r.appId, r);
    }
}

void SteamLibrary::loadSysReqCacheLocked() {
    m_sysreqCache.clear();
    const Sqlite3Api *api = sqliteApi();
    if (!api || !m_sqlite)
        return;

    static constexpr const char *kSql =
        "SELECT app_id, min_req_html, score, unlikely, reason, min_ram_gb, min_storage_gb, screened_epoch_ms "
        "FROM steam_sysreq_cache;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return;
    StmtGuard st(api, raw);
    while (api->step(st.get()) == kSqliteRow) {
        const quint32 appId = static_cast<quint32>(api->column_int64(st.get(), 0));
        if (appId == 0)
            continue;
        FeasibilityReport rep;
        rep.screened = true;
        rep.score = api->column_int(st.get(), 2);
        rep.unlikelyPlayable = (api->column_int(st.get(), 3) != 0);
        rep.reasonSummary = colText(api, st.get(), 4);
        rep.minRamGb = api->column_int(st.get(), 5);
        rep.minStorageGb = api->column_int(st.get(), 6);
        m_sysreqCache.insert(appId, std::move(rep));
    }
}

void SteamLibrary::applyHardwareTestToEntry(SteamGameEntry &g) const {
    const HardwareTestRecord rec = hardwareTestRecord(g.id, g.appId);
    g.hardwareTest = rec;
    if (g.appId > 0) {
        if (auto sit = m_sysreqCache.constFind(g.appId); sit != m_sysreqCache.constEnd())
            g.feasibility = sit.value();
        else
            g.feasibility = FeasibilityReport{};
    } else {
        g.feasibility = FeasibilityReport{};
    }

    // Real hardware tests ALWAYS win over fuzzy screening!
    if (rec.isTested()) {
        g.compatStatus = rec.status;
        if (!rec.notes.trimmed().isEmpty())
            g.compatNotes = rec.notes.trimmed();
        else
            g.compatNotes.clear();
    } else if (g.feasibility.screened && g.feasibility.unlikelyPlayable) {
        g.compatStatus = CompatTestStatus::UnlikelyPlayable;
        g.compatNotes = g.feasibility.reasonSummary;
    } else {
        // Honest asymmetry: NEVER guess Playable or Verified — stay strictly Untested!
        g.compatStatus = CompatTestStatus::Untested;
        g.compatNotes.clear();
    }
}

bool SteamLibrary::persistSysReqCacheLocked(quint32 appId, const QString &minHtml, const FeasibilityReport &rep) {
    const Sqlite3Api *api = sqliteApi();
    if (!api || !m_sqlite || appId == 0)
        return false;

    static constexpr const char *kSql =
        "INSERT INTO steam_sysreq_cache("
        "  app_id, min_req_html, score, unlikely, reason, min_ram_gb, min_storage_gb, screened_epoch_ms"
        ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8) "
        "ON CONFLICT(app_id) DO UPDATE SET "
        "  min_req_html=excluded.min_req_html, score=excluded.score, unlikely=excluded.unlikely,"
        "  reason=excluded.reason, min_ram_gb=excluded.min_ram_gb, min_storage_gb=excluded.min_storage_gb,"
        "  screened_epoch_ms=excluded.screened_epoch_ms;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    api->bind_int64(st.get(), 1, static_cast<std::int64_t>(appId));
    bindText(api, st.get(), 2, minHtml);
    api->bind_int(st.get(), 3, rep.score);
    api->bind_int(st.get(), 4, rep.unlikelyPlayable ? 1 : 0);
    bindText(api, st.get(), 5, rep.reasonSummary);
    api->bind_int(st.get(), 6, rep.minRamGb);
    api->bind_int(st.get(), 7, rep.minStorageGb);
    api->bind_int64(st.get(), 8, QDateTime::currentMSecsSinceEpoch());
    return api->step(st.get()) == kSqliteDone;
}

bool SteamLibrary::persistHardwareTestRowLocked(const HardwareTestRecord &rec) {
    const Sqlite3Api *api = sqliteApi();
    const QString gid = rec.effectiveGameId();
    if (!api || !m_sqlite || gid.isEmpty())
        return false;

    static constexpr const char *kSql =
        "INSERT INTO steam_compat_tests("
        "  game_id, app_id, status, avg_fps, avg_frame_ms, p99_frame_ms,"
        "  tested_profile, tested_epoch_ms, notes, source"
        ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10) "
        "ON CONFLICT(game_id) DO UPDATE SET "
        "  app_id=excluded.app_id, status=excluded.status, avg_fps=excluded.avg_fps,"
        "  avg_frame_ms=excluded.avg_frame_ms, p99_frame_ms=excluded.p99_frame_ms,"
        "  tested_profile=excluded.tested_profile, tested_epoch_ms=excluded.tested_epoch_ms,"
        "  notes=excluded.notes, source=excluded.source;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    bindText(api, st.get(), 1, gid);
    api->bind_int64(st.get(), 2, static_cast<std::int64_t>(rec.appId));
    bindText(api, st.get(), 3, compatTestStatusKey(rec.status));
    api->bind_double(st.get(), 4, rec.avgFps);
    api->bind_double(st.get(), 5, rec.avgFrameMs);
    api->bind_double(st.get(), 6, rec.p99FrameMs);
    bindText(api, st.get(), 7, rec.testedProfile);
    api->bind_int64(st.get(), 8, rec.testedEpochMs > 0 ? rec.testedEpochMs : QDateTime::currentMSecsSinceEpoch());
    bindText(api, st.get(), 9, rec.notes);
    bindText(api, st.get(), 10, rec.source.isEmpty() ? QStringLiteral("user") : rec.source);
    return api->step(st.get()) == kSqliteDone;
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

    const QString profilesJson = getKvValue(QStringLiteral("controller_profiles"));
    if (!profilesJson.isEmpty()) {
        const QJsonDocument pdoc = QJsonDocument::fromJson(profilesJson.toUtf8());
        if (pdoc.isArray()) {
            m_cfg.controllerProfiles.clear();
            for (const QJsonValue &pv : pdoc.array()) {
                if (!pv.isObject())
                    continue;
                ControllerProfilePreset preset = ControllerProfilePreset::fromJson(pv.toObject());
                if (!preset.name.isEmpty())
                    m_cfg.controllerProfiles.append(std::move(preset));
            }
        }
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

    loadHardwareTestsLocked();
    loadSysReqCacheLocked();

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
        // Preserve installed state whenever either installDir or exePath exists on disk!
        if (g.installed) {
            const bool hasDir = !g.installDir.isEmpty() && QDir(g.installDir).exists();
            bool hasExe = false;
            if (!g.exePath.isEmpty()) {
                const QString fullExe = QFileInfo(g.exePath).isAbsolute()
                                            ? g.exePath
                                            : (g.installDir + QLatin1Char('/') + g.exePath);
                hasExe = QFileInfo::exists(fullExe);
            }
            if (!hasDir && !hasExe && (!g.installDir.isEmpty() || !g.exePath.isEmpty()))
                g.installed = false;
        }
        // Upgrade legacy boxArtPath that pointed inside artworkCacheDir() to thumb76
        const QString cacheDir = QDir::cleanPath(artworkCacheDir());
        if (!g.boxArtPath.isEmpty() && QDir::cleanPath(g.boxArtPath).startsWith(cacheDir) &&
            !g.boxArtPath.contains(QLatin1String("_stage_v2."))) {
            g.boxArtPath.clear();
        }
        if (!g.heroArtPath.isEmpty() && QDir::cleanPath(g.heroArtPath).startsWith(cacheDir) &&
            !g.heroArtPath.contains(QLatin1String("_hero_v2."))) {
            g.heroArtPath.clear();
        }
        applyHardwareTestToEntry(g);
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
    bindText(api, st.get(), 13, compatTestStatusKey(g.compatStatus));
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

    QJsonArray profilesArr;
    for (const ControllerProfilePreset &preset : m_cfg.controllerProfiles) {
        if (!preset.name.trimmed().isEmpty())
            profilesArr.append(preset.toJson());
    }
    const QString profilesPayload = QString::fromUtf8(QJsonDocument(profilesArr).toJson(QJsonDocument::Compact));
    setKvValue(QStringLiteral("controller_profiles"), profilesPayload);
}

void SteamLibrary::saveAccountLocked() {
    const QString payload = QString::fromUtf8(QJsonDocument(m_account.toJson()).toJson(QJsonDocument::Compact));
    setKvValue(QStringLiteral("account/state"), payload);
}

void SteamLibrary::setConfig(const DuoSteamConfig &cfg) {
    const QString prevTheme = m_cfg.themeMode;
    const bool prevAutoScreen = m_cfg.autoScreenSpecs;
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
    if (prevAutoScreen && !m_cfg.autoScreenSpecs)
        stopFeasibilityScreening();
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

int SteamLibrary::unlikelyCount() const {
    int count = 0;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        const SteamGameEntry &g = it.value();
        if (g.compatStatus == CompatTestStatus::UnlikelyPlayable && !g.hardwareTest.isTested())
            ++count;
    }
    return count;
}

int SteamLibrary::screenedCount() const {
    int count = 0;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        const SteamGameEntry &g = it.value();
        if (g.appId == 0)
            continue;
        if (g.hardwareTest.isTested() || m_sysreqCache.contains(g.appId))
            ++count;
    }
    return count;
}

int SteamLibrary::screenableTotalCount() const {
    int count = 0;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        if (it.value().appId > 0)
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
            sql.append(" AND (installed = 1 OR is_local_exe = 1)");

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

        if (limit > 0 && !m_cfg.hideUnlikelyPlayable)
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
            while (api->step(st.get()) == kSqliteRow) {
                SteamGameEntry row = readGameRow(api, st.get());
                applyHardwareTestToEntry(row);
                if (m_cfg.hideUnlikelyPlayable &&
                    row.compatStatus == CompatTestStatus::UnlikelyPlayable &&
                    !row.installed && !row.hardwareTest.isTested()) {
                    continue;
                }
                out.append(std::move(row));
                if (limit > 0 && static_cast<int>(out.size()) >= limit)
                    break;
            }
            return out;
        }
    }

    // In-memory fallback if DB isn't open
    QVector<SteamGameEntry> out;
    out.reserve(m_games.size());
    const QString q = searchText.trimmed();
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        SteamGameEntry g = it.value();
        if (filterMode == QLatin1String("installed") && !g.installed)
            continue;
        if (filterMode == QLatin1String("favorites") && !g.favorite)
            continue;
        if (filterMode == QLatin1String("local") && !(g.installed || g.isLocalExe))
            continue;
        if (!q.isEmpty() && !g.title.contains(q, Qt::CaseInsensitive) &&
            !QString::number(g.appId).contains(q) &&
            !g.compatNotes.contains(q, Qt::CaseInsensitive)) {
            continue;
        }
        applyHardwareTestToEntry(g);
        if (m_cfg.hideUnlikelyPlayable &&
            g.compatStatus == CompatTestStatus::UnlikelyPlayable &&
            !g.installed && !g.hardwareTest.isTested()) {
            continue;
        }
        out.append(std::move(g));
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
            copy.boxArtUrl = QStringLiteral("%1/%2/library_600x900_2x.jpg").arg(m_cfg.steamCdnBaseUrl).arg(copy.appId);
        if (copy.heroArtUrl.isEmpty())
            copy.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(copy.appId);
    }
    if (copy.launchCfg.prefixDir.isEmpty())
        copy.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + sanitizeFileId(copy.id);
    applyHardwareTestToEntry(copy);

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
            const SteamGameEntry *existing = findById(g.id);
            if (!existing && g.appId > 0)
                existing = findByAppId(g.appId);
            if (existing) {
                merged.favorite = existing->favorite;
                merged.isLocalExe = existing->isLocalExe || merged.isLocalExe;
                merged.launchCfg = existing->launchCfg;
                merged.binaryProfile = existing->binaryProfile;
                if (!existing->candidateExes.isEmpty())
                    merged.candidateExes = existing->candidateExes;
                if (!existing->installDir.isEmpty() && merged.installDir.isEmpty())
                    merged.installDir = existing->installDir;
                if (!existing->exePath.isEmpty() && merged.exePath.isEmpty())
                    merged.exePath = existing->exePath;
                // Strictly preserve installed=true for all locally present games across Steam re-syncs!
                const bool dirPresent = !merged.installDir.isEmpty() && QDir(merged.installDir).exists();
                const bool exePresent = !merged.exePath.isEmpty() && QFileInfo::exists(merged.exePath);
                merged.installed = existing->installed || merged.installed || dirPresent || exePresent;
                merged.installSizeBytes = std::max(existing->installSizeBytes, merged.installSizeBytes);
                merged.lastPlayedEpoch = std::max(existing->lastPlayedEpoch, merged.lastPlayedEpoch);
                merged.playtimeMinutes = std::max(existing->playtimeMinutes, merged.playtimeMinutes);
                if (!existing->boxArtPath.isEmpty())
                    merged.boxArtPath = existing->boxArtPath;
                if (!existing->heroArtPath.isEmpty())
                    merged.heroArtPath = existing->heroArtPath;
            } else {
                merged.launchCfg = m_cfg.globalDefaultLaunch;
                if (const HardwareTestRecord *bundled = findBundledLedgerRecord(m_bundledCompatTests, m_bundledCompatByAppId, merged.id, merged.appId)) {
                    applyLedgerDefaultsToLaunchConfig(merged.launchCfg, *bundled);
                } else {
                    HardwareTestRecord fallbackRec;
                    fallbackRec.gameId = merged.id;
                    fallbackRec.appId = merged.appId;
                    applyLedgerDefaultsToLaunchConfig(merged.launchCfg, fallbackRec);
                }
            }
            if (merged.appId > 0) {
                if (merged.boxArtUrl.isEmpty())
                    merged.boxArtUrl = QStringLiteral("%1/%2/library_600x900_2x.jpg").arg(m_cfg.steamCdnBaseUrl).arg(merged.appId);
                if (merged.heroArtUrl.isEmpty())
                    merged.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(merged.appId);
            }
            if (merged.launchCfg.prefixDir.isEmpty())
                merged.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + sanitizeFileId(merged.id);
            applyHardwareTestToEntry(merged);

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
    const QString cleanInstallDir = QDir::cleanPath(installDir);
    auto it = m_games.find(id);
    bool created = false;
    if (it == m_games.end()) {
        SteamGameEntry g;
        g.id = id;
        g.appId = appId;
        g.title = fallbackTitle.trimmed().isEmpty() ? QStringLiteral("Steam App %1").arg(appId) : fallbackTitle.trimmed();
        g.compatStatus = CompatTestStatus::Untested;
        g.compatNotes.clear();
        g.boxArtUrl = QStringLiteral("%1/%2/library_600x900_2x.jpg").arg(m_cfg.steamCdnBaseUrl).arg(appId);
        g.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(appId);
        g.launchCfg = m_cfg.globalDefaultLaunch;
        g.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + id;
        it = m_games.insert(id, g);
        created = true;
    } else if ((it->title.isEmpty() || it->title.startsWith(QLatin1String("Steam App "))) && !fallbackTitle.trimmed().isEmpty()) {
        it->title = fallbackTitle.trimmed();
    }

    it->installed = true;
    it->installDir = cleanInstallDir;

    // Best-effort persist AppID marker inside installDir/.DepotDownloader so future restarts always match by AppID!
    if (!cleanInstallDir.isEmpty() && QDir(cleanInstallDir).exists()) {
        const QString ddDir = cleanInstallDir + QStringLiteral("/.DepotDownloader");
        const QString marker = ddDir + QStringLiteral("/duosteam_appid.txt");
        if (!QFileInfo::exists(marker)) {
            QDir().mkpath(ddDir);
            QFile mf(marker);
            if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate))
                mf.write(QByteArray::number(appId) + "\n");
        }
    }

    const QVector<PeBinaryProfile> cands = PeInspector::discoverExecutables(cleanInstallDir);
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
    if (created) {
        if (const HardwareTestRecord *bundled = findBundledLedgerRecord(m_bundledCompatTests, m_bundledCompatByAppId, it->id, it->appId)) {
            applyLedgerDefaultsToLaunchConfig(it->launchCfg, *bundled);
        } else {
            HardwareTestRecord fallbackRec;
            fallbackRec.gameId = it->id;
            fallbackRec.appId = it->appId;
            applyLedgerDefaultsToLaunchConfig(it->launchCfg, fallbackRec);
        }
    }

    it->installSizeBytes = (sizeBytes > 0) ? sizeBytes : computeDirectorySizeBytes(cleanInstallDir);
    applyHardwareTestToEntry(*it);

    // Deduplicate any stale local_<hash> row pointing to the exact same Steam install directory
    QStringList dupLocalIds;
    if (!cleanInstallDir.isEmpty()) {
        for (auto lit = m_games.cbegin(); lit != m_games.cend(); ++lit) {
            if (lit.key() != id && lit.value().isLocalExe && lit.value().appId == 0 &&
                QDir::cleanPath(lit.value().installDir) == cleanInstallDir) {
                dupLocalIds.append(lit.key());
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistGameRowLocked(*it);
        const Sqlite3Api *api = sqliteApi();
        if (api && m_sqlite) {
            for (const QString &dupId : dupLocalIds) {
                m_games.remove(dupId);
                sqlite3_stmt *raw = nullptr;
                if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), "DELETE FROM steam_games WHERE id = ?1;", -1, &raw, nullptr) == kSqliteOk) {
                    StmtGuard st(api, raw);
                    bindText(api, st.get(), 1, dupId);
                    api->step(st.get());
                }
            }
        }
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
// Honest Hardware-Tested Compatibility Ledger (Zero Guessed Badges!)
// ---------------------------------------------------------------------------
HardwareTestRecord SteamLibrary::hardwareTestRecord(const QString &gameId, quint32 appId) const {
    const QString gid = gameId.trimmed();
    if (!gid.isEmpty()) {
        if (auto it = m_userCompatTests.constFind(gid); it != m_userCompatTests.constEnd())
            return it.value();
    }
    if (appId > 0) {
        if (auto it = m_userCompatByAppId.constFind(appId); it != m_userCompatByAppId.constEnd())
            return it.value();
    }
    if (!gid.isEmpty()) {
        if (auto it = m_bundledCompatTests.constFind(gid); it != m_bundledCompatTests.constEnd())
            return it.value();
    }
    if (appId > 0) {
        if (auto it = m_bundledCompatByAppId.constFind(appId); it != m_bundledCompatByAppId.constEnd())
            return it.value();
    }
    HardwareTestRecord empty;
    empty.gameId = !gid.isEmpty() ? gid : (appId > 0 ? QStringLiteral("steam_%1").arg(appId) : QString());
    empty.appId = appId;
    empty.status = CompatTestStatus::Untested;
    return empty;
}

QVector<HardwareTestRecord> SteamLibrary::allHardwareTestRecords() const {
    QHash<QString, HardwareTestRecord> merged = m_bundledCompatTests;
    for (auto it = m_userCompatTests.cbegin(); it != m_userCompatTests.cend(); ++it)
        merged.insert(it.key(), it.value());
    QVector<HardwareTestRecord> out;
    out.reserve(merged.size());
    for (auto it = merged.cbegin(); it != merged.cend(); ++it)
        out.append(it.value());
    return out;
}

bool SteamLibrary::saveHardwareTestRecord(const HardwareTestRecord &record) {
    HardwareTestRecord copy = record;
    const QString gid = copy.effectiveGameId();
    if (gid.isEmpty())
        return false;
    copy.gameId = gid;
    if (copy.testedEpochMs <= 0)
        copy.testedEpochMs = QDateTime::currentMSecsSinceEpoch();
    if (copy.source != QLatin1String("bundled"))
        copy.source = QStringLiteral("user");

    if (copy.status == CompatTestStatus::Untested && copy.notes.trimmed().isEmpty() && copy.avgFps <= 0.0 && copy.avgFrameMs <= 0.0)
        return removeHardwareTestRecord(gid, copy.appId);

    m_userCompatTests.insert(gid, copy);
    if (copy.appId > 0)
        m_userCompatByAppId.insert(copy.appId, copy);

    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistHardwareTestRowLocked(copy);
        if (auto it = m_games.find(gid); it != m_games.end()) {
            applyHardwareTestToEntry(*it);
            persistGameRowLocked(*it);
        } else if (copy.appId > 0) {
            for (auto it2 = m_games.begin(); it2 != m_games.end(); ++it2) {
                if (it2->appId == copy.appId) {
                    applyHardwareTestToEntry(*it2);
                    persistGameRowLocked(*it2);
                }
            }
        }
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::removeHardwareTestRecord(const QString &gameId, quint32 appId) {
    const QString gid = !gameId.trimmed().isEmpty()
                            ? gameId.trimmed()
                            : (appId > 0 ? QStringLiteral("steam_%1").arg(appId) : QString());
    if (gid.isEmpty())
        return false;

    m_userCompatTests.remove(gid);
    if (appId > 0)
        m_userCompatByAppId.remove(appId);

    const Sqlite3Api *api = sqliteApi();
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        if (api && m_sqlite) {
            sqlite3_stmt *raw = nullptr;
            if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite),
                                "DELETE FROM steam_compat_tests WHERE game_id = ?1;", -1, &raw, nullptr) == kSqliteOk) {
                StmtGuard st(api, raw);
                bindText(api, st.get(), 1, gid);
                api->step(st.get());
            }
        }
        if (auto it = m_games.find(gid); it != m_games.end()) {
            applyHardwareTestToEntry(*it);
            persistGameRowLocked(*it);
        }
    }
    Q_EMIT libraryChanged();
    return true;
}

int SteamLibrary::seedBundledHardwareLedger(const QVector<HardwareTestRecord> &records) {
    int applied = 0;
    for (const HardwareTestRecord &rec : records) {
        HardwareTestRecord copy = rec;
        const QString gid = copy.effectiveGameId();
        if (gid.isEmpty())
            continue;
        copy.gameId = gid;
        copy.source = QStringLiteral("bundled");
        m_bundledCompatTests.insert(gid, copy);
        if (copy.appId > 0)
            m_bundledCompatByAppId.insert(copy.appId, copy);
        ++applied;
    }

    if (applied > 0) {
        {
            std::lock_guard<std::mutex> lock(m_dbMutex);
            for (auto it = m_games.begin(); it != m_games.end(); ++it) {
                const CompatTestStatus prev = it->compatStatus;
                const QString prevNotes = it->compatNotes;
                applyHardwareTestToEntry(*it);
                if (it->compatStatus != prev || it->compatNotes != prevNotes)
                    persistGameRowLocked(*it);
            }
        }
        Q_EMIT libraryChanged();
    }
    return applied;
}

int SteamLibrary::loadBundledHardwareLedgerFromJsonFile(const QString &jsonPath) {
    QFile f(jsonPath);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    QJsonArray arr;
    if (doc.isArray()) {
        arr = doc.array();
    } else if (doc.isObject()) {
        const QJsonObject obj = doc.object();
        if (obj.value(QStringLiteral("games")).isArray())
            arr = obj.value(QStringLiteral("games")).toArray();
        else if (obj.value(QStringLiteral("records")).isArray())
            arr = obj.value(QStringLiteral("records")).toArray();
        else if (obj.value(QStringLiteral("ledger")).isArray())
            arr = obj.value(QStringLiteral("ledger")).toArray();
    }
    if (arr.isEmpty())
        return 0;

    QVector<HardwareTestRecord> recs;
    recs.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        if (!v.isObject())
            continue;
        HardwareTestRecord r = HardwareTestRecord::fromJson(v.toObject());
        if (!r.effectiveGameId().isEmpty()) {
            r.source = QStringLiteral("bundled");
            recs.append(std::move(r));
        }
    }
    return seedBundledHardwareLedger(recs);
}

// ---------------------------------------------------------------------------
// Asymmetric Fuzzy-Logic PC Requirements Screener & Offline SQLite WAL Cache
// ---------------------------------------------------------------------------

FeasibilityReport SteamLibrary::cachedFeasibility(quint32 appId) const {
    if (appId == 0)
        return {};
    auto it = m_sysreqCache.constFind(appId);
    return (it != m_sysreqCache.constEnd()) ? it.value() : FeasibilityReport{};
}

bool SteamLibrary::saveFeasibilityResult(quint32 appId, const QString &minHtml, const FeasibilityReport &report) {
    if (appId == 0)
        return false;
    FeasibilityReport copy = report;
    copy.screened = true;
    m_sysreqCache.insert(appId, copy);

    bool anyEntryMutated = false;
    {
        std::lock_guard<std::mutex> lock(m_dbMutex);
        persistSysReqCacheLocked(appId, minHtml, copy);
        for (auto it = m_games.begin(); it != m_games.end(); ++it) {
            if (it->appId == appId) {
                const CompatTestStatus prev = it->compatStatus;
                const QString prevReason = it->feasibility.reasonSummary;
                applyHardwareTestToEntry(*it);
                if (it->compatStatus != prev || it->feasibility.reasonSummary != prevReason)
                    anyEntryMutated = true;
            }
        }
    }
    emitFeasibilityProgress();
    if (anyEntryMutated)
        scheduleDebouncedLibraryChanged(m_screenPrioritySet.contains(appId));
    return true;
}

int SteamLibrary::feasibilityIntervalMs() const {
    const QString base = m_cfg.steamStoreBaseUrl.trimmed().toLower();
    if (base.contains(QLatin1String("127.0.0.1")) || base.contains(QLatin1String("localhost")))
        return 25;
    return 1150;
}

void SteamLibrary::emitFeasibilityProgress() {
    Q_EMIT feasibilityProgress(screenedCount(), screenableTotalCount(), unlikelyCount());
}

void SteamLibrary::scheduleDebouncedLibraryChanged(bool immediate) {
    if (!m_screenEmitTimer) {
        Q_EMIT libraryChanged();
        return;
    }
    if (immediate) {
        m_screenEmitTimer->stop();
        Q_EMIT libraryChanged();
    } else if (!m_screenEmitTimer->isActive()) {
        m_screenEmitTimer->start();
    }
}

void SteamLibrary::startFeasibilityScreening() {
    m_screenFailedThisSession.clear();
    m_screenConsecutiveErrors = 0;
    m_screenBackoffMs = 0;

    QVector<quint32> toAdd;
    toAdd.reserve(m_games.size());
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        const SteamGameEntry &g = it.value();
        if (g.appId == 0)
            continue;
        if (g.hardwareTest.isTested() || m_sysreqCache.contains(g.appId) || m_screenQueuedSet.contains(g.appId))
            continue;
        toAdd.append(g.appId);
    }

    // Prioritize installed or priority games first, then ascending appId for deterministic progress
    std::sort(toAdd.begin(), toAdd.end(), [this](quint32 a, quint32 b) {
        const bool pa = m_screenPrioritySet.contains(a);
        const bool pb = m_screenPrioritySet.contains(b);
        if (pa != pb)
            return pa > pb;
        return a < b;
    });

    for (quint32 appId : toAdd) {
        if (m_screenPrioritySet.contains(appId))
            m_screenQueue.push_front(appId);
        else
            m_screenQueue.push_back(appId);
        m_screenQueuedSet.insert(appId);
    }

    emitFeasibilityProgress();
    if (m_screenQueue.empty() && !m_activeScreenReply) {
        m_screeningActive = false;
        return;
    }

    m_screeningActive = true;
    if (!m_activeScreenReply && m_screenTimer && !m_screenTimer->isActive())
        scheduleNextFeasibilityFetch(15);
}

void SteamLibrary::stopFeasibilityScreening() {
    m_screeningActive = false;
    if (m_screenTimer)
        m_screenTimer->stop();
    if (m_screenEmitTimer)
        m_screenEmitTimer->stop();
    if (m_activeScreenReply) {
        QNetworkReply *r = m_activeScreenReply;
        m_activeScreenReply = nullptr;
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    m_screenQueue.clear();
    m_screenQueuedSet.clear();
}

void SteamLibrary::prioritizeFeasibilityAppId(quint32 appId) {
    if (appId == 0)
        return;
    m_screenPrioritySet.insert(appId);

    if (m_sysreqCache.contains(appId))
        return;
    if (const SteamGameEntry *g = findByAppId(appId)) {
        if (g->hardwareTest.isTested())
            return;
    } else {
        return;
    }

    if (m_screenQueuedSet.contains(appId)) {
        auto it = std::find(m_screenQueue.begin(), m_screenQueue.end(), appId);
        if (it != m_screenQueue.end())
            m_screenQueue.erase(it);
    } else {
        m_screenQueuedSet.insert(appId);
    }
    m_screenQueue.push_front(appId);

    if (m_cfg.autoScreenSpecs && !m_screeningActive && !m_activeScreenReply) {
        m_screeningActive = true;
        scheduleNextFeasibilityFetch(20);
    }
}

void SteamLibrary::prioritizeFeasibilityAppIds(const QVector<quint32> &appIds) {
    // Push in reverse so appIds.first() ends up at the very front of the deque
    for (int i = static_cast<int>(appIds.size()) - 1; i >= 0; --i)
        prioritizeFeasibilityAppId(appIds.at(i));
}

void SteamLibrary::scheduleNextFeasibilityFetch(int delayMs) {
    if (!m_screeningActive || !m_screenTimer)
        return;
    if (m_screenQueue.empty()) {
        m_screeningActive = false;
        emitFeasibilityProgress();
        if (m_screenEmitTimer && m_screenEmitTimer->isActive()) {
            m_screenEmitTimer->stop();
            Q_EMIT libraryChanged();
        }
        return;
    }
    const int waitMs = (delayMs >= 0) ? delayMs : std::max(feasibilityIntervalMs(), m_screenBackoffMs);
    m_screenTimer->start(waitMs);
}

void SteamLibrary::pumpFeasibilityQueue() {
    if (!m_screeningActive || m_activeScreenReply)
        return;

    quint32 appId = 0;
    while (!m_screenQueue.empty()) {
        const quint32 cand = m_screenQueue.front();
        m_screenQueue.pop_front();
        m_screenQueuedSet.remove(cand);
        if (cand == 0 || m_sysreqCache.contains(cand) || m_screenFailedThisSession.contains(cand))
            continue;
        const SteamGameEntry *g = findByAppId(cand);
        if (!g || g->hardwareTest.isTested())
            continue;
        appId = cand;
        break;
    }

    if (appId == 0) {
        m_screeningActive = false;
        emitFeasibilityProgress();
        if (m_screenEmitTimer && m_screenEmitTimer->isActive()) {
            m_screenEmitTimer->stop();
            Q_EMIT libraryChanged();
        }
        return;
    }

    QString base = m_cfg.steamStoreBaseUrl.trimmed();
    if (base.isEmpty())
        base = QStringLiteral("https://store.steampowered.com");
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);

    const QString urlStr = QStringLiteral("%1/api/appdetails?appids=%2&filters=basic,categories&l=english")
                               .arg(base)
                               .arg(appId);
    QNetworkRequest req{QUrl(urlStr)};
    req.setTransferTimeout(10000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    req.setRawHeader("User-Agent", "DuoSteam/2.0 (RetroidPocketDuoLite ARM64)");
    req.setRawHeader("Accept", "application/json");

    QNetworkReply *reply = m_nam->get(req);
    m_activeScreenReply = reply;
    QPointer<SteamLibrary> self(this);

    connect(reply, &QNetworkReply::finished, this, [self, reply, appId]() {
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray payload = reply->readAll();
        reply->deleteLater();
        if (!self)
            return;
        if (self->m_activeScreenReply == reply)
            self->m_activeScreenReply = nullptr;
        if (!self->m_screeningActive)
            return;

        if (httpCode == 429) {
            // Polite rate-limit backoff: re-queue at front, back off, stop cleanly after repeated 429s
            ++self->m_screenConsecutiveErrors;
            self->m_screenBackoffMs = std::min(30000, std::max(5000, self->m_screenBackoffMs * 2));
            if (self->m_screenConsecutiveErrors >= 5) {
                self->m_screeningActive = false;
                self->emitFeasibilityProgress();
                return;
            }
            if (!self->m_screenQueuedSet.contains(appId)) {
                self->m_screenQueue.push_front(appId);
                self->m_screenQueuedSet.insert(appId);
            }
            self->scheduleNextFeasibilityFetch(self->m_screenBackoffMs);
            return;
        }

        if (netErr != QNetworkReply::NoError || (httpCode != 0 && (httpCode < 200 || httpCode >= 300))) {
            // Network/offline error: do NOT cache so we can retry when online; pause gracefully if offline
            ++self->m_screenConsecutiveErrors;
            if (self->m_screenConsecutiveErrors <= 3) {
                std::fprintf(stderr, "[DuoSteam] Feasibility fetch appId=%u http=%d err=%d: %s\n",
                             appId, httpCode, static_cast<int>(netErr), qPrintable(errStr));
            }
            self->m_screenFailedThisSession.insert(appId);
            if (self->m_screenConsecutiveErrors >= 3) {
                self->m_screeningActive = false;
                self->emitFeasibilityProgress();
                return;
            }
            self->scheduleNextFeasibilityFetch();
            return;
        }

        self->m_screenConsecutiveErrors = 0;
        self->m_screenBackoffMs = 0;

        QString minHtml;
        QStringList categories;
        const QJsonDocument doc = QJsonDocument::fromJson(payload);
        if (doc.isObject()) {
            const QJsonObject appObj = doc.object().value(QString::number(appId)).toObject();
            if (appObj.value(QStringLiteral("success")).toBool(false)) {
                const QJsonObject dataObj = appObj.value(QStringLiteral("data")).toObject();
                const QJsonValue pcReqVal = dataObj.value(QStringLiteral("pc_requirements"));
                if (pcReqVal.isObject()) {
                    minHtml = pcReqVal.toObject().value(QStringLiteral("minimum")).toString();
                }
                const QJsonArray catArr = dataObj.value(QStringLiteral("categories")).toArray();
                for (const QJsonValue &cv : catArr) {
                    if (cv.isObject()) {
                        const QJsonObject co = cv.toObject();
                        const int cid = co.value(QStringLiteral("id")).toInt(0);
                        const QString desc = co.value(QStringLiteral("description")).toString().trimmed();
                        if (!desc.isEmpty())
                            categories.append(desc);
                        if (cid == 402 || cid == 54)
                            categories.append(QStringLiteral("VR Only"));
                        else if (cid == 401 || cid == 53)
                            categories.append(QStringLiteral("VR Supported"));
                    } else if (cv.isString()) {
                        categories.append(cv.toString().trimmed());
                    }
                }
            }
        }

        QString title;
        if (const SteamGameEntry *g = self->findByAppId(appId))
            title = g->title;

        const FeasibilityReport rep = evaluatePcRequirementsFeasibility(minHtml, categories, title);
        self->saveFeasibilityResult(appId, minHtml, rep);
        self->scheduleNextFeasibilityFetch();
    });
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
    g.compatStatus = CompatTestStatus::Untested;
    g.compatNotes.clear();
    g.installSizeBytes = fi.exists() ? fi.size() : 0;
    g.launchCfg = m_cfg.globalDefaultLaunch;
    g.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + g.id;

    if (fi.exists()) {
        g.binaryProfile = PeInspector::inspectFile(absPath);
        if (g.binaryProfile.valid)
            PeInspector::applyRecommendations(g.launchCfg, g.binaryProfile);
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
    bool mutated = false;

    for (const ScannedGameCandidate &c : scanned) {
        if (c.isSteamApp && c.appId > 0) {
            const bool existed = (findByAppId(c.appId) != nullptr);
            markGameInstalled(c.appId, c.installDir, c.exePath, c.sizeBytes, c.title);
            if (existed) ++updated;
            else ++discovered;
            continue;
        }

        // 1. Match existing game by persisted installDir or exePath — ALWAYS ensure installed=true!
        QString matchedId;
        for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
            const QString exDir = it.value().installDir.isEmpty() ? QString() : QDir::cleanPath(it.value().installDir);
            if ((!exDir.isEmpty() && exDir == c.installDir) ||
                (!it.value().exePath.isEmpty() && QDir::cleanPath(it.value().exePath) == QDir::cleanPath(c.exePath))) {
                matchedId = it.key();
                break;
            }
        }
        if (!matchedId.isEmpty()) {
            auto it = m_games.find(matchedId);
            if (it != m_games.end()) {
                if (it->appId > 0) {
                    markGameInstalled(it->appId, c.installDir, c.exePath, c.sizeBytes, it->title);
                } else {
                    it->installed = true;
                    it->installDir = c.installDir;
                    it->exePath = c.exePath;
                    it->candidateExes = c.candidateExes;
                    it->binaryProfile = c.profile;
                    it->installSizeBytes = std::max(it->installSizeBytes, c.sizeBytes);
                    {
                        std::lock_guard<std::mutex> lock(m_dbMutex);
                        persistGameRowLocked(*it);
                    }
                    mutated = true;
                }
                ++updated;
                continue;
            }
        }

        // 2. Match owned Steam game by normalized/sanitized folder name (e.g. "FINAL FANTASY VI", "Brotato")!
        const QString normFolder = normalizeTitleForMatch(c.title);
        quint32 matchedSteamAppId = 0;
        QString matchedSteamTitle;
        if (normFolder.size() >= 3) {
            for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
                if (it.value().appId == 0)
                    continue;
                if (normalizeTitleForMatch(it.value().title) == normFolder) {
                    matchedSteamAppId = it.value().appId;
                    matchedSteamTitle = it.value().title;
                    break;
                }
            }
        }
        if (matchedSteamAppId > 0) {
            markGameInstalled(matchedSteamAppId, c.installDir, c.exePath, c.sizeBytes, matchedSteamTitle);
            ++updated;
            continue;
        }

        // 3. Otherwise register as a local custom EXE game
        SteamGameEntry g = addLocalExeGame(c.exePath, c.title);
        if (auto it = m_games.find(g.id); it != m_games.end()) {
            it->candidateExes = c.candidateExes;
            it->installSizeBytes = c.sizeBytes;
            std::lock_guard<std::mutex> lock(m_dbMutex);
            persistGameRowLocked(*it);
        }
        ++discovered;
    }

    if (mutated)
        Q_EMIT libraryChanged();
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
            bool mutated = false;

            for (const ScannedGameCandidate &c : scanned) {
                if (c.isSteamApp && c.appId > 0) {
                    const bool existed = (self->findByAppId(c.appId) != nullptr);
                    self->markGameInstalled(c.appId, c.installDir, c.exePath, c.sizeBytes, c.title);
                    if (existed) ++updated;
                    else ++discovered;
                    continue;
                }

                QString matchedId;
                for (auto it = self->m_games.cbegin(); it != self->m_games.cend(); ++it) {
                    const QString exDir = it.value().installDir.isEmpty() ? QString() : QDir::cleanPath(it.value().installDir);
                    if ((!exDir.isEmpty() && exDir == c.installDir) ||
                        (!it.value().exePath.isEmpty() && QDir::cleanPath(it.value().exePath) == QDir::cleanPath(c.exePath))) {
                        matchedId = it.key();
                        break;
                    }
                }
                if (!matchedId.isEmpty()) {
                    auto it = self->m_games.find(matchedId);
                    if (it != self->m_games.end()) {
                        if (it->appId > 0) {
                            self->markGameInstalled(it->appId, c.installDir, c.exePath, c.sizeBytes, it->title);
                        } else {
                            it->installed = true;
                            it->installDir = c.installDir;
                            it->exePath = c.exePath;
                            it->candidateExes = c.candidateExes;
                            it->binaryProfile = c.profile;
                            it->installSizeBytes = std::max(it->installSizeBytes, c.sizeBytes);
                            {
                                std::lock_guard<std::mutex> lock(self->m_dbMutex);
                                self->persistGameRowLocked(*it);
                            }
                            mutated = true;
                        }
                        ++updated;
                        continue;
                    }
                }

                const QString normFolder = normalizeTitleForMatch(c.title);
                quint32 matchedSteamAppId = 0;
                QString matchedSteamTitle;
                if (normFolder.size() >= 3) {
                    for (auto it = self->m_games.cbegin(); it != self->m_games.cend(); ++it) {
                        if (it.value().appId == 0)
                            continue;
                        if (normalizeTitleForMatch(it.value().title) == normFolder) {
                            matchedSteamAppId = it.value().appId;
                            matchedSteamTitle = it.value().title;
                            break;
                        }
                    }
                }
                if (matchedSteamAppId > 0) {
                    self->markGameInstalled(matchedSteamAppId, c.installDir, c.exePath, c.sizeBytes, matchedSteamTitle);
                    ++updated;
                    continue;
                }

                SteamGameEntry g = self->addLocalExeGame(c.exePath, c.title);
                if (auto it = self->m_games.find(g.id); it != self->m_games.end()) {
                    it->candidateExes = c.candidateExes;
                    it->installSizeBytes = c.sizeBytes;
                    std::lock_guard<std::mutex> lock(self->m_dbMutex);
                    self->persistGameRowLocked(*it);
                }
                ++discovered;
            }
            if (mutated)
                Q_EMIT self->libraryChanged();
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
// Multi-Tier Viewport-Priority Pre-Baked Cover & Smooth Hero Pipeline (v2)
//   ListThumb  : 76x112  JPEG q85 (_thumb76.jpg)  -- strictly DP-1 list rows
//   StageCover : 300x450 JPEG q90 (_stage_v2.jpg) -- crisp HiDPI DSI-1 cover
//   HeroBlur   : 600x338 JPEG q88 (_hero_v2.jpg)  -- smooth 3-pass Gaussian blur + vignette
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
    case ArtTier::StageCover: return QStringLiteral("stage_v2");
    case ArtTier::HeroBlur: return QStringLiteral("hero_v2");
    }
    return QStringLiteral("thumb76");
}

QSize SteamLibrary::artTierSize(ArtTier tier) {
    switch (tier) {
    case ArtTier::ListThumb: return QSize(76, 112);
    case ArtTier::StageCover: return QSize(300, 450);
    case ArtTier::HeroBlur: return QSize(600, 338);
    }
    return QSize(76, 112);
}

int SteamLibrary::artTierJpegQuality(ArtTier tier) {
    switch (tier) {
    case ArtTier::ListThumb: return 85;
    case ArtTier::StageCover: return 90;
    case ArtTier::HeroBlur: return 88;
    }
    return 85;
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
                                          const QString &bakedDiskPath,
                                          bool alsoEmitListThumb) {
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
    const int jpegQuality = artTierJpegQuality(tier);
    const bool isHero = (tier == ArtTier::HeroBlur);
    const bool needBake = !rawBytes.isEmpty() || (!sourceFilePath.isEmpty() && sourceFilePath != bakedDiskPath);
    const QString thumbAlsoPath = (!isHero && tier == ArtTier::StageCover)
                                      ? artDiskPath(gameId, ArtTier::ListThumb)
                                      : QString();
    const QString thumbMemKey = (!isHero && tier == ArtTier::StageCover)
                                    ? artMemKey(gameId, ArtTier::ListThumb)
                                    : QString();

    QPointer<SteamLibrary> self(this);
    m_artPool->start([self, gameId, tier, isHero, rawBytes, sourceFilePath, bakedDiskPath,
                      thumbAlsoPath, thumbMemKey, targetSz, jpegQuality, memKey, needBake, alsoEmitListThumb]() {
        QImage img;
        if (!rawBytes.isEmpty()) {
            QBuffer buf;
            buf.setData(rawBytes);
            buf.open(QIODevice::ReadOnly);
            QImageReader reader(&buf);
            reader.setAutoTransform(true);
            const QSize orig = reader.size();
            // Only downscale inside reader if source is larger than 2x target; never upscale inside libjpeg!
            if (orig.isValid() && !orig.isEmpty() &&
                (orig.width() > targetSz.width() * 2 || orig.height() > targetSz.height() * 2)) {
                reader.setScaledSize(orig.scaled(targetSz, Qt::KeepAspectRatioByExpanding));
            }
            img = reader.read();
        } else {
            QImageReader reader(sourceFilePath);
            reader.setAutoTransform(true);
            const QSize orig = reader.size();
            if (orig.isValid() && !orig.isEmpty() &&
                (orig.width() > targetSz.width() * 2 || orig.height() > targetSz.height() * 2)) {
                reader.setScaledSize(orig.scaled(targetSz, Qt::KeepAspectRatioByExpanding));
            }
            img = reader.read();
        }

        QImage thumbImg;
        if (!img.isNull()) {
            if (img.size() != targetSz) {
                QImage scaled = img.scaled(targetSz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                const int ox = std::max(0, (scaled.width() - targetSz.width()) / 2);
                const int oy = std::max(0, (scaled.height() - targetSz.height()) / 2);
                img = scaled.copy(ox, oy, std::min(targetSz.width(), scaled.width()),
                                  std::min(targetSz.height(), scaled.height()));
            }
            if (isHero && needBake)
                img = blurAndVignetteHero(img, 11);

            if (needBake && !bakedDiskPath.isEmpty()) {
                QDir().mkpath(QFileInfo(bakedDiskPath).absolutePath());
                QSaveFile sf(bakedDiskPath);
                if (sf.open(QIODevice::WriteOnly)) {
                    img.save(&sf, "JPEG", jpegQuality);
                    sf.commit();
                }
            }
            // Pre-bake the 76x112 DP-1 list thumbnail from the crisp 300x450 Stage cover
            if (!thumbAlsoPath.isEmpty() && (needBake || alsoEmitListThumb || !QFileInfo::exists(thumbAlsoPath))) {
                const QSize thumbSz = artTierSize(ArtTier::ListThumb);
                QImage scaledT = img.scaled(thumbSz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                const int ox = std::max(0, (scaledT.width() - thumbSz.width()) / 2);
                const int oy = std::max(0, (scaledT.height() - thumbSz.height()) / 2);
                thumbImg = scaledT.copy(ox, oy, std::min(thumbSz.width(), scaledT.width()),
                                        std::min(thumbSz.height(), scaledT.height()));
                if (!QFileInfo::exists(thumbAlsoPath) || needBake) {
                    QDir().mkpath(QFileInfo(thumbAlsoPath).absolutePath());
                    QSaveFile tsf(thumbAlsoPath);
                    if (tsf.open(QIODevice::WriteOnly)) {
                        thumbImg.save(&tsf, "JPEG", artTierJpegQuality(ArtTier::ListThumb));
                        tsf.commit();
                    }
                }
            }
        }

        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, gameId, tier, isHero, img, thumbImg, memKey, thumbMemKey, bakedDiskPath, alsoEmitListThumb]() {
            if (!self)
                return;
            self->m_inFlightDecode.remove(memKey);
            if (img.isNull())
                return;
            QPixmap pm = QPixmap::fromImage(img);
            self->m_artMemCache.insert(memKey, new QPixmap(pm));

            if (!thumbImg.isNull() && !thumbMemKey.isEmpty()) {
                QPixmap thumbPm = QPixmap::fromImage(thumbImg);
                self->m_artMemCache.insert(thumbMemKey, new QPixmap(thumbPm));
                if (alsoEmitListThumb)
                    Q_EMIT self->artworkReady(gameId, false, thumbPm);
            }

            // ONLY persist StageCover or HeroBlur path — NEVER overwrite boxArtPath with a 76x112 ListThumb!
            auto it = self->m_games.find(gameId);
            if (it != self->m_games.end() && !bakedDiskPath.isEmpty()) {
                if (tier == ArtTier::HeroBlur)
                    it->heroArtPath = bakedDiskPath;
                else if (tier == ArtTier::StageCover)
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

    // 1. Check pre-baked versioned exact-tier JPEG on disk (_stage_v2.jpg / _hero_v2.jpg / _thumb76.jpg)
    const QString bakedPath = artDiskPath(game.id, tier);
    if (QFileInfo::exists(bakedPath) && QFileInfo(bakedPath).size() > 64) {
        bakeAndDecodeOffThread(game.id, tier, {}, bakedPath, bakedPath);
        return;
    }

    // 2. If requesting 76x112 list thumb and crisp 300x450 stage_v2 cover is already on disk, bake locally!
    if (tier == ArtTier::ListThumb) {
        const QString stagePath = artDiskPath(game.id, ArtTier::StageCover);
        if (QFileInfo::exists(stagePath) && QFileInfo(stagePath).size() > 64) {
            bakeAndDecodeOffThread(game.id, tier, {}, stagePath, bakedPath);
            return;
        }
    }

    // 3. Explicit user-provided local art file path ONLY (NEVER upscale stale low-res cache files!)
    const QString explicitPath = hero ? game.heroArtPath : game.boxArtPath;
    const QString cacheDir = QDir::cleanPath(artworkCacheDir());
    const bool insideCache = !explicitPath.isEmpty() && QDir::cleanPath(explicitPath).startsWith(cacheDir);
    if (!explicitPath.isEmpty() && !insideCache && QFileInfo::exists(explicitPath) && QFileInfo(explicitPath).size() > 64) {
        bakeAndDecodeOffThread(game.id, tier, {}, explicitPath, bakedPath);
        return;
    }

    // 4. Queue viewport-prioritized CDN fetch (deduplicated per gameId + hero/box!)
    QString primaryUrl = hero ? game.heroArtUrl : game.boxArtUrl;
    QStringList fallbacks;
    if (game.appId > 0) {
        const QString cdn = m_cfg.steamCdnBaseUrl;
        if (!hero) {
            // Upgrade legacy library_600x900.jpg URLs to crisp 2x primary -> 1x -> header.jpg fallback chain!
            const QString url2x = QStringLiteral("%1/%2/library_600x900_2x.jpg").arg(cdn).arg(game.appId);
            const QString url1x = QStringLiteral("%1/%2/library_600x900.jpg").arg(cdn).arg(game.appId);
            const QString urlHdr = QStringLiteral("%1/%2/header.jpg").arg(cdn).arg(game.appId);
            if (primaryUrl.isEmpty() || primaryUrl.endsWith(QLatin1String("/library_600x900.jpg"))) {
                primaryUrl = url2x;
                fallbacks << url1x << urlHdr;
            } else if (primaryUrl == url2x) {
                fallbacks << url1x << urlHdr;
            } else {
                fallbacks << url2x << url1x << urlHdr;
            }
        } else {
            const QString urlHero = QStringLiteral("%1/%2/library_hero.jpg").arg(cdn).arg(game.appId);
            const QString urlHdr = QStringLiteral("%1/%2/header.jpg").arg(cdn).arg(game.appId);
            if (primaryUrl.isEmpty())
                primaryUrl = urlHero;
            if (primaryUrl != urlHdr)
                fallbacks << urlHdr;
        }
    }
    if (primaryUrl.isEmpty())
        return;

    const QString netKey = game.id + (hero ? QStringLiteral("_hero") : QStringLiteral("_box"));
    if (m_inFlightNet.contains(netKey))
        return;

    PendingArtRequest req;
    req.gameId = game.id;
    req.appId = game.appId;
    req.tier = tier;
    req.url = primaryUrl;
    req.fallbackUrls = fallbacks;

    // Avoid duplicate queued entry for same netKey (upgrade tier to StageCover if Stage requests while ListThumb queued!)
    for (PendingArtRequest &qItem : m_pendingArtQueue) {
        const QString qNetKey = qItem.gameId + (qItem.tier == ArtTier::HeroBlur ? QStringLiteral("_hero") : QStringLiteral("_box"));
        if (qNetKey == netKey) {
            if (tier == ArtTier::StageCover && qItem.tier == ArtTier::ListThumb)
                qItem.tier = ArtTier::StageCover;
            return;
        }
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
        startArtNetworkFetch(req, -1);
    }
}

void SteamLibrary::startArtNetworkFetch(const PendingArtRequest &req, int fallbackIndex) {
    const QString targetUrl = (fallbackIndex < 0)
                                  ? req.url
                                  : req.fallbackUrls.value(fallbackIndex);
    if (targetUrl.isEmpty()) {
        const QString netKey = req.gameId + (req.tier == ArtTier::HeroBlur ? QStringLiteral("_hero") : QStringLiteral("_box"));
        m_inFlightNet.remove(netKey);
        m_activeNetFetches = std::max(0, m_activeNetFetches - 1);
        pumpArtQueue();
        return;
    }

    QNetworkRequest netReq{QUrl(targetUrl)};
    netReq.setTransferTimeout(10000);
    netReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    netReq.setRawHeader("User-Agent", "DuoSteam/2.0 (RetroidPocketDuoLite ARM64)");

    QNetworkReply *reply = m_nam->get(netReq);
    const QString netKey = req.gameId + (req.tier == ArtTier::HeroBlur ? QStringLiteral("_hero") : QStringLiteral("_box"));
    QPointer<SteamLibrary> self(this);

    connect(reply, &QNetworkReply::finished, this, [self, reply, req, fallbackIndex, netKey]() {
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = (reply->error() == QNetworkReply::NoError) && (httpCode == 0 || (httpCode >= 200 && httpCode < 300));
        const QByteArray bytes = ok ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (!self)
            return;

        // Multi-step fallback: library_600x900_2x.jpg -> library_600x900.jpg -> header.jpg (or library_hero.jpg -> header.jpg)
        const int nextFb = fallbackIndex + 1;
        if ((!ok || bytes.size() < 64) && nextFb < req.fallbackUrls.size()) {
            self->startArtNetworkFetch(req, nextFb);
            return;
        }

        self->m_inFlightNet.remove(netKey);
        self->m_activeNetFetches = std::max(0, self->m_activeNetFetches - 1);

        if (bytes.size() >= 64) {
            if (req.tier == ArtTier::HeroBlur) {
                self->bakeAndDecodeOffThread(req.gameId, ArtTier::HeroBlur, bytes, {},
                                             self->artDiskPath(req.gameId, ArtTier::HeroBlur));
            } else {
                // ALWAYS bake crisp 300x450 StageCover + 76x112 ListThumb together from the high-res CDN bytes!
                self->bakeAndDecodeOffThread(req.gameId, ArtTier::StageCover, bytes, {},
                                             self->artDiskPath(req.gameId, ArtTier::StageCover), true);
            }
        }
        self->pumpArtQueue();
    });
}

// ---------------------------------------------------------------------------
// Bidirectional Steam Cloud Sync SQLite WAL Persistence
// ---------------------------------------------------------------------------

CloudUfsCacheEntry SteamLibrary::loadCloudUfsCache(quint32 appId) const {
    CloudUfsCacheEntry out;
    if (appId == 0)
        return out;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return out;

    static constexpr const char *kSql =
        "SELECT change_number, ufs_json, fetched_epoch_ms FROM steam_cloud_ufs_cache WHERE app_id = ?1 LIMIT 1;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return out;
    StmtGuard st(api, raw);
    api->bind_int64(st.get(), 1, static_cast<std::int64_t>(appId));
    if (api->step(st.get()) == kSqliteRow) {
        out.appId = appId;
        out.changeNumber = static_cast<quint32>(api->column_int64(st.get(), 0));
        out.ufsJson = colText(api, st.get(), 1);
        out.fetchedEpochMs = api->column_int64(st.get(), 2);
        out.valid = true;
    }
    return out;
}

bool SteamLibrary::saveCloudUfsCache(quint32 appId,
                                     quint32 changeNumber,
                                     const QString &ufsJson,
                                     qint64 fetchedEpochMs) {
    if (appId == 0)
        return false;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;

    const qint64 ts = fetchedEpochMs > 0 ? fetchedEpochMs : QDateTime::currentMSecsSinceEpoch();
    static constexpr const char *kSql =
        "INSERT INTO steam_cloud_ufs_cache(app_id, change_number, ufs_json, fetched_epoch_ms) "
        "VALUES(?1, ?2, ?3, ?4) "
        "ON CONFLICT(app_id) DO UPDATE SET "
        "  change_number=excluded.change_number,"
        "  ufs_json=excluded.ufs_json,"
        "  fetched_epoch_ms=excluded.fetched_epoch_ms;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    api->bind_int64(st.get(), 1, static_cast<std::int64_t>(appId));
    api->bind_int64(st.get(), 2, static_cast<std::int64_t>(changeNumber));
    bindText(api, st.get(), 3, ufsJson.isEmpty() ? QStringLiteral("{}") : ufsJson);
    api->bind_int64(st.get(), 4, ts);
    return api->step(st.get()) == kSqliteDone;
}

CloudGameState SteamLibrary::loadCloudState(quint32 appId) const {
    CloudGameState out;
    out.appId = appId;
    if (appId == 0)
        return out;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return out;

    static constexpr const char *kSql =
        "SELECT steam_id64, last_change_number, last_sync_epoch_ms, sync_status, "
        "status_detail, quota_used_bytes, quota_max_bytes, file_count "
        "FROM steam_cloud_state WHERE app_id = ?1 LIMIT 1;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return out;
    StmtGuard st(api, raw);
    api->bind_int64(st.get(), 1, static_cast<std::int64_t>(appId));
    if (api->step(st.get()) == kSqliteRow) {
        out.steamId64 = colText(api, st.get(), 0);
        out.lastChangeNumber = static_cast<quint64>(std::max<std::int64_t>(0, api->column_int64(st.get(), 1)));
        out.lastSyncEpochMs = api->column_int64(st.get(), 2);
        out.status = parseCloudSyncStatus(colText(api, st.get(), 3));
        out.statusDetail = colText(api, st.get(), 4);
        out.quotaUsedBytes = api->column_int64(st.get(), 5);
        out.quotaMaxBytes = api->column_int64(st.get(), 6);
        out.fileCount = api->column_int(st.get(), 7);
    }
    return out;
}

bool SteamLibrary::saveCloudState(const CloudGameState &state) {
    if (state.appId == 0)
        return false;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;

    static constexpr const char *kSql =
        "INSERT INTO steam_cloud_state("
        "  app_id, steam_id64, last_change_number, last_sync_epoch_ms, sync_status,"
        "  status_detail, quota_used_bytes, quota_max_bytes, file_count"
        ") VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9) "
        "ON CONFLICT(app_id) DO UPDATE SET "
        "  steam_id64=excluded.steam_id64,"
        "  last_change_number=excluded.last_change_number,"
        "  last_sync_epoch_ms=excluded.last_sync_epoch_ms,"
        "  sync_status=excluded.sync_status,"
        "  status_detail=excluded.status_detail,"
        "  quota_used_bytes=excluded.quota_used_bytes,"
        "  quota_max_bytes=excluded.quota_max_bytes,"
        "  file_count=excluded.file_count;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return false;
    StmtGuard st(api, raw);
    api->bind_int64(st.get(), 1, static_cast<std::int64_t>(state.appId));
    bindText(api, st.get(), 2, state.steamId64);
    api->bind_int64(st.get(), 3, static_cast<std::int64_t>(state.lastChangeNumber));
    api->bind_int64(st.get(), 4, state.lastSyncEpochMs);
    bindText(api, st.get(), 5, cloudSyncStatusKey(state.status));
    bindText(api, st.get(), 6, state.statusDetail);
    api->bind_int64(st.get(), 7, state.quotaUsedBytes);
    api->bind_int64(st.get(), 8, state.quotaMaxBytes);
    api->bind_int(st.get(), 9, state.fileCount);
    return api->step(st.get()) == kSqliteDone;
}

QHash<quint32, CloudGameState> SteamLibrary::loadAllCloudStates() const {
    QHash<quint32, CloudGameState> out;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return out;

    static constexpr const char *kSql =
        "SELECT app_id, steam_id64, last_change_number, last_sync_epoch_ms, sync_status, "
        "status_detail, quota_used_bytes, quota_max_bytes, file_count FROM steam_cloud_state;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return out;
    StmtGuard st(api, raw);
    while (api->step(st.get()) == kSqliteRow) {
        CloudGameState s;
        s.appId = static_cast<quint32>(api->column_int64(st.get(), 0));
        if (s.appId == 0)
            continue;
        s.steamId64 = colText(api, st.get(), 1);
        s.lastChangeNumber = static_cast<quint64>(std::max<std::int64_t>(0, api->column_int64(st.get(), 2)));
        s.lastSyncEpochMs = api->column_int64(st.get(), 3);
        s.status = parseCloudSyncStatus(colText(api, st.get(), 4));
        s.statusDetail = colText(api, st.get(), 5);
        s.quotaUsedBytes = api->column_int64(st.get(), 6);
        s.quotaMaxBytes = api->column_int64(st.get(), 7);
        s.fileCount = api->column_int(st.get(), 8);
        out.insert(s.appId, std::move(s));
    }
    return out;
}

QVector<CloudFileBaseline> SteamLibrary::loadCloudFileBaselines(quint32 appId) const {
    QVector<CloudFileBaseline> out;
    if (appId == 0)
        return out;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return out;

    static constexpr const char *kSql =
        "SELECT cloud_path, local_path, baseline_sha1, baseline_size, baseline_mtime, last_synced_epoch_ms "
        "FROM steam_cloud_files WHERE app_id = ?1 ORDER BY cloud_path ASC;";
    sqlite3_stmt *raw = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_sqlite), kSql, -1, &raw, nullptr) != kSqliteOk)
        return out;
    StmtGuard st(api, raw);
    api->bind_int64(st.get(), 1, static_cast<std::int64_t>(appId));
    while (api->step(st.get()) == kSqliteRow) {
        CloudFileBaseline b;
        b.appId = appId;
        b.cloudPath = colText(api, st.get(), 0);
        b.localPath = colText(api, st.get(), 1);
        b.baselineSha1 = colText(api, st.get(), 2);
        b.baselineSize = api->column_int64(st.get(), 3);
        b.baselineMtime = api->column_int64(st.get(), 4);
        b.lastSyncedEpochMs = api->column_int64(st.get(), 5);
        if (!b.cloudPath.isEmpty())
            out.append(std::move(b));
    }
    return out;
}

bool SteamLibrary::replaceCloudFileBaselines(quint32 appId, const QVector<CloudFileBaseline> &baselines) {
    if (appId == 0)
        return false;
    const Sqlite3Api *api = sqliteApi();
    std::lock_guard<std::mutex> lock(m_dbMutex);
    if (!api || !m_sqlite)
        return false;

    auto *db = static_cast<sqlite3 *>(m_sqlite);
    if (!execSql(api, db, "BEGIN IMMEDIATE;"))
        return false;

    bool ok = true;
    {
        sqlite3_stmt *delRaw = nullptr;
        if (api->prepare_v2(db, "DELETE FROM steam_cloud_files WHERE app_id = ?1;", -1, &delRaw, nullptr) == kSqliteOk) {
            StmtGuard delSt(api, delRaw);
            api->bind_int64(delSt.get(), 1, static_cast<std::int64_t>(appId));
            ok = (api->step(delSt.get()) == kSqliteDone);
        } else {
            ok = false;
        }
    }

    if (ok && !baselines.isEmpty()) {
        static constexpr const char *kInsSql =
            "INSERT INTO steam_cloud_files("
            "  app_id, cloud_path, local_path, baseline_sha1, baseline_size, baseline_mtime, last_synced_epoch_ms"
            ") VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7);";
        sqlite3_stmt *insRaw = nullptr;
        if (api->prepare_v2(db, kInsSql, -1, &insRaw, nullptr) == kSqliteOk) {
            StmtGuard insSt(api, insRaw);
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            for (const CloudFileBaseline &b : baselines) {
                if (b.cloudPath.isEmpty())
                    continue;
                api->reset(insSt.get());
                api->clear_bindings(insSt.get());
                api->bind_int64(insSt.get(), 1, static_cast<std::int64_t>(appId));
                bindText(api, insSt.get(), 2, b.cloudPath);
                bindText(api, insSt.get(), 3, b.localPath);
                bindText(api, insSt.get(), 4, b.baselineSha1);
                api->bind_int64(insSt.get(), 5, b.baselineSize);
                api->bind_int64(insSt.get(), 6, b.baselineMtime);
                api->bind_int64(insSt.get(), 7, b.lastSyncedEpochMs > 0 ? b.lastSyncedEpochMs : nowMs);
                if (api->step(insSt.get()) != kSqliteDone) {
                    ok = false;
                    break;
                }
            }
        } else {
            ok = false;
        }
    }

    if (ok) {
        return execSql(api, db, "COMMIT;");
    }
    execSql(api, db, "ROLLBACK;");
    return false;
}

} // namespace duosteam
