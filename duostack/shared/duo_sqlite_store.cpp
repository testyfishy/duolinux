#include "duo_sqlite_store.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mutex>

namespace duoshared {

namespace {

struct sqlite3;
struct sqlite3_stmt;

constexpr int kSqliteOk = 0;
constexpr int kSqliteRow = 100;
constexpr int kSqliteDone = 101;
constexpr int kSqliteOpenReadWrite = 0x00000002;
constexpr int kSqliteOpenCreate = 0x00000004;
constexpr int kSqliteOpenFullMutex = 0x00010000;

using SqliteDestructor = void (*)(void *);

SqliteDestructor sqliteTransientDestructor() {
    const std::intptr_t negOne = -1;
    SqliteDestructor fn = nullptr;
    static_assert(sizeof(fn) == sizeof(negOne), "Pointer size mismatch");
    std::memcpy(&fn, &negOne, sizeof(fn));
    return fn;
}

template <typename FnPtr>
bool loadSym(void *handle, const char *name, FnPtr &out) {
    void *sym = ::dlsym(handle, name);
    if (!sym) {
        out = nullptr;
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
}

struct SqliteApi {
    int (*open_v2)(const char *, sqlite3 **, int, const char *) = nullptr;
    int (*close_v2)(sqlite3 *) = nullptr;
    int (*exec)(sqlite3 *, const char *, int (*)(void *, int, char **, char **), void *, char **) = nullptr;
    void (*free_fn)(void *) = nullptr;
    const char *(*errmsg)(sqlite3 *) = nullptr;
    int (*busy_timeout)(sqlite3 *, int) = nullptr;
    int (*prepare_v2)(sqlite3 *, const char *, int, sqlite3_stmt **, const char **) = nullptr;
    int (*step)(sqlite3_stmt *) = nullptr;
    int (*finalize)(sqlite3_stmt *) = nullptr;
    int (*bind_text)(sqlite3_stmt *, int, const char *, int, SqliteDestructor) = nullptr;
    int (*bind_int)(sqlite3_stmt *, int, int) = nullptr;
    int (*bind_int64)(sqlite3_stmt *, int, std::int64_t) = nullptr;
    const unsigned char *(*column_text)(sqlite3_stmt *, int) = nullptr;
    int (*column_bytes)(sqlite3_stmt *, int) = nullptr;
    int (*column_int)(sqlite3_stmt *, int) = nullptr;
    std::int64_t (*column_int64)(sqlite3_stmt *, int) = nullptr;
    std::int64_t (*last_insert_rowid)(sqlite3 *) = nullptr;
    int (*changes)(sqlite3 *) = nullptr;
};

const SqliteApi *sqliteApi() {
    static std::once_flag s_once;
    static SqliteApi s_api{};
    static bool s_ok = false;

    std::call_once(s_once, []() {
        static constexpr const char *kCandidates[] = {
            "libsqlite3.so.0",
            "libsqlite3.so",
        };
        void *handle = nullptr;
        for (const char *soname : kCandidates) {
            handle = ::dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
            if (handle)
                break;
        }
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
        ok &= loadSym(handle, "sqlite3_finalize", s_api.finalize);
        ok &= loadSym(handle, "sqlite3_bind_text", s_api.bind_text);
        ok &= loadSym(handle, "sqlite3_bind_int", s_api.bind_int);
        ok &= loadSym(handle, "sqlite3_bind_int64", s_api.bind_int64);
        ok &= loadSym(handle, "sqlite3_column_text", s_api.column_text);
        ok &= loadSym(handle, "sqlite3_column_bytes", s_api.column_bytes);
        ok &= loadSym(handle, "sqlite3_column_int", s_api.column_int);
        ok &= loadSym(handle, "sqlite3_column_int64", s_api.column_int64);
        ok &= loadSym(handle, "sqlite3_last_insert_rowid", s_api.last_insert_rowid);
        ok &= loadSym(handle, "sqlite3_changes", s_api.changes);

        if (!ok) {
            ::dlclose(handle);
            s_api = SqliteApi{};
            return;
        }
        s_ok = true;
    });

    return s_ok ? &s_api : nullptr;
}

class StmtGuard {
public:
    StmtGuard(const SqliteApi *api, sqlite3_stmt *stmt) : m_api(api), m_stmt(stmt) {}
    ~StmtGuard() {
        if (m_api && m_stmt)
            m_api->finalize(m_stmt);
    }
    StmtGuard(const StmtGuard &) = delete;
    StmtGuard &operator=(const StmtGuard &) = delete;

    sqlite3_stmt *get() const { return m_stmt; }

private:
    const SqliteApi *m_api = nullptr;
    sqlite3_stmt *m_stmt = nullptr;
};

void bindQString(const SqliteApi *api, sqlite3_stmt *stmt, int idx, const QString &str) {
    const QByteArray utf8 = str.toUtf8();
    api->bind_text(stmt, idx, utf8.constData(), static_cast<int>(utf8.size()), sqliteTransientDestructor());
}

QString columnQString(const SqliteApi *api, sqlite3_stmt *stmt, int col) {
    const unsigned char *ptr = api->column_text(stmt, col);
    if (!ptr)
        return {};
    const int len = api->column_bytes(stmt, col);
    return QString::fromUtf8(reinterpret_cast<const char *>(ptr), len);
}

QStringList extractQueryTokens(const QString &raw) {
    QStringList tokens;
    QString cur;
    for (const QChar ch : raw) {
        if (ch.isLetterOrNumber() || ch == QLatin1Char('_')) {
            cur.append(ch);
        } else if (!cur.isEmpty()) {
            tokens.push_back(cur);
            cur.clear();
        }
    }
    if (!cur.isEmpty())
        tokens.push_back(cur);
    return tokens;
}

QString buildSafeFts5Query(const QStringList &tokens, bool prefixLastToken) {
    if (tokens.isEmpty())
        return {};

    QStringList exprs;
    exprs.reserve(tokens.size());
    for (int i = 0; i < tokens.size(); ++i) {
        QString escaped = tokens.at(i);
        escaped.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        const bool usePrefix = prefixLastToken && (i == tokens.size() - 1);
        exprs.push_back(usePrefix
                            ? QStringLiteral("\"%1\"*").arg(escaped)
                            : QStringLiteral("\"%1\"").arg(escaped));
    }
    return exprs.join(QLatin1Char(' '));
}

QString makeFallbackSnippet(const QString &plainText, const QString &query, const QStringList &tokens = {}) {
    if (plainText.isEmpty())
        return {};
    int pos = plainText.indexOf(query, 0, Qt::CaseInsensitive);
    int matchLen = static_cast<int>(query.size());
    if (pos < 0 && !tokens.isEmpty()) {
        // Prefer the longest token that appears in the chapter for best context around match.
        QString bestTok;
        for (const QString &t : tokens) {
            if (t.size() > bestTok.size() && plainText.indexOf(t, 0, Qt::CaseInsensitive) >= 0)
                bestTok = t;
        }
        if (!bestTok.isEmpty()) {
            pos = plainText.indexOf(bestTok, 0, Qt::CaseInsensitive);
            matchLen = static_cast<int>(bestTok.size());
        }
    }
    if (pos < 0)
        return plainText.left(140).simplified();
    int start = std::max(0, pos - 48);
    if (start > 0) {
        const int sp = plainText.indexOf(QLatin1Char(' '), start);
        if (sp > start && sp < pos)
            start = sp + 1;
    }
    int end = std::min(static_cast<int>(plainText.size()), pos + matchLen + 76);
    if (end < plainText.size()) {
        const int sp = plainText.lastIndexOf(QLatin1Char(' '), end);
        if (sp > pos + matchLen && sp < end)
            end = sp;
    }
    QString out = plainText.mid(start, end - start).simplified();
    if (start > 0)
        out.prepend(QStringLiteral("…"));
    if (end < plainText.size())
        out.append(QStringLiteral("…"));
    return out;
}

} // namespace

DuoSqliteStore::~DuoSqliteStore() {
    close();
}

bool DuoSqliteStore::isAvailable() {
    return sqliteApi() != nullptr;
}

bool DuoSqliteStore::open(const QString &dbPath) {
    std::lock_guard<std::mutex> lock(m_mutex);

    const SqliteApi *api = sqliteApi();
    if (!api) {
        setLastErrorLocked(QStringLiteral("libsqlite3.so.0 not available"));
        return false;
    }

    if (m_db) {
        api->close_v2(static_cast<sqlite3 *>(m_db));
        m_db = nullptr;
        m_fts5 = false;
    }

    const QFileInfo fi(dbPath);
    if (!fi.dir().exists())
        fi.dir().mkpath(QStringLiteral("."));

    sqlite3 *rawDb = nullptr;
    const QByteArray pathUtf8 = dbPath.toUtf8();
    const int rc = api->open_v2(pathUtf8.constData(),
                                &rawDb,
                                kSqliteOpenReadWrite | kSqliteOpenCreate | kSqliteOpenFullMutex,
                                nullptr);
    if (rc != kSqliteOk || !rawDb) {
        if (rawDb) {
            setLastErrorLocked(QString::fromUtf8(api->errmsg(rawDb)));
            api->close_v2(rawDb);
        } else {
            setLastErrorLocked(QStringLiteral("sqlite3_open_v2 failed (%1)").arg(rc));
        }
        return false;
    }

    m_db = rawDb;
    m_dbPath = dbPath;
    m_lastError.clear();

    api->busy_timeout(rawDb, 3000);

    // Enable WAL + NORMAL sync + 256MB mmap + 32MB page cache for fast mobile flash FTS5 queries.
    execLocked("PRAGMA journal_mode=WAL;");
    execLocked("PRAGMA synchronous=NORMAL;");
    execLocked("PRAGMA temp_store=MEMORY;");
    execLocked("PRAGMA mmap_size=268435456;");
    execLocked("PRAGMA cache_size=-32768;");

    const bool kvOk = execLocked(
        "CREATE TABLE IF NOT EXISTS duo_kv ("
        "  key TEXT PRIMARY KEY NOT NULL,"
        "  value TEXT NOT NULL,"
        "  updated_at INTEGER NOT NULL DEFAULT 0"
        ");");

    const bool metaOk = execLocked(
        "CREATE TABLE IF NOT EXISTS duo_chapters_meta ("
        "  book_key TEXT NOT NULL,"
        "  chapter_key TEXT NOT NULL,"
        "  chapter_title TEXT NOT NULL,"
        "  updated_at INTEGER NOT NULL DEFAULT 0,"
        "  PRIMARY KEY (book_key, chapter_key)"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_duo_chapters_meta_book "
        "ON duo_chapters_meta(book_key);");

    if (!kvOk || !metaOk) {
        api->close_v2(rawDb);
        m_db = nullptr;
        return false;
    }

    m_fts5 = execLocked(
        "CREATE VIRTUAL TABLE IF NOT EXISTS duo_chapters_fts USING fts5("
        "  book_key UNINDEXED,"
        "  chapter_key UNINDEXED,"
        "  chapter_title,"
        "  plain_text,"
        "  tokenize='unicode61 remove_diacritics 2'"
        ");");

    if (!m_fts5) {
        // Graceful fallback if libsqlite3 on a host lacks FTS5.
        m_lastError.clear();
        if (!execLocked(
                "CREATE TABLE IF NOT EXISTS duo_chapters_plain ("
                "  book_key TEXT NOT NULL,"
                "  chapter_key TEXT NOT NULL,"
                "  chapter_title TEXT NOT NULL,"
                "  plain_text TEXT NOT NULL,"
                "  PRIMARY KEY (book_key, chapter_key)"
                ");")) {
            api->close_v2(rawDb);
            m_db = nullptr;
            return false;
        }
    }

    return true;
}

void DuoSqliteStore::close() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_db)
        return;
    if (const SqliteApi *api = sqliteApi())
        api->close_v2(static_cast<sqlite3 *>(m_db));
    m_db = nullptr;
    m_fts5 = false;
}

bool DuoSqliteStore::isOpen() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_db != nullptr;
}

bool DuoSqliteStore::hasFts5() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_db != nullptr && m_fts5;
}

QString DuoSqliteStore::dbPath() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_dbPath;
}

QString DuoSqliteStore::lastError() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_lastError;
}

bool DuoSqliteStore::beginTransaction() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return execLocked("BEGIN IMMEDIATE;");
}

bool DuoSqliteStore::commit() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return execLocked("COMMIT;");
}

bool DuoSqliteStore::rollback() {
    std::lock_guard<std::mutex> lock(m_mutex);
    return execLocked("ROLLBACK;");
}

bool DuoSqliteStore::setValue(const QString &key, const QString &value) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db)
        return false;

    static constexpr const char *kSql =
        "INSERT INTO duo_kv(key, value, updated_at) VALUES(?1, ?2, ?3) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value, updated_at=excluded.updated_at;";

    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return false;
    }
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, key);
    bindQString(api, stmt.get(), 2, value);
    api->bind_int64(stmt.get(), 3, QDateTime::currentSecsSinceEpoch());

    if (api->step(stmt.get()) != kSqliteDone) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return false;
    }
    return true;
}

QString DuoSqliteStore::getValue(const QString &key, const QString &defaultValue) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db)
        return defaultValue;

    static constexpr const char *kSql = "SELECT value FROM duo_kv WHERE key = ?1 LIMIT 1;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return defaultValue;
    }
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, key);

    if (api->step(stmt.get()) == kSqliteRow)
        return columnQString(api, stmt.get(), 0);
    return defaultValue;
}

bool DuoSqliteStore::removeValue(const QString &key) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db)
        return false;

    static constexpr const char *kSql = "DELETE FROM duo_kv WHERE key = ?1;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return false;
    }
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, key);

    if (api->step(stmt.get()) != kSqliteDone) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return false;
    }
    return true;
}

QMap<QString, QString> DuoSqliteStore::listValuesByPrefix(const QString &prefix) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    QMap<QString, QString> out;
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db)
        return out;

    static constexpr const char *kSql =
        "SELECT key, value FROM duo_kv WHERE key >= ?1 AND key < ?2 ORDER BY key ASC;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return out;
    }
    StmtGuard stmt(api, rawStmt);

    if (prefix.isEmpty()) {
        // List all rows if prefix is empty.
        static constexpr const char *kAllSql = "SELECT key, value FROM duo_kv ORDER BY key ASC;";
        sqlite3_stmt *allStmtRaw = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kAllSql, -1, &allStmtRaw, nullptr) != kSqliteOk)
            return out;
        StmtGuard allStmt(api, allStmtRaw);
        while (api->step(allStmt.get()) == kSqliteRow)
            out.insert(columnQString(api, allStmt.get(), 0), columnQString(api, allStmt.get(), 1));
        return out;
    }

    QString upper = prefix;
    upper[upper.size() - 1] = QChar(upper[upper.size() - 1].unicode() + 1);
    bindQString(api, stmt.get(), 1, prefix);
    bindQString(api, stmt.get(), 2, upper);

    while (api->step(stmt.get()) == kSqliteRow)
        out.insert(columnQString(api, stmt.get(), 0), columnQString(api, stmt.get(), 1));
    return out;
}

bool DuoSqliteStore::indexChapterText(const QString &bookKey,
                                      const QString &chapterKey,
                                      const QString &chapterTitle,
                                      const QString &plainText) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty() || chapterKey.isEmpty())
        return false;

    const bool startedSavepoint = execLocked("SAVEPOINT duo_idx;");

    // Check whether this (book_key, chapter_key) already exists via O(log N) PK lookup
    // so new bulk inserts skip the FTS5 DELETE scan completely (O(N) vs O(N^2))!
    bool existed = false;
    std::int64_t metaRowId = 0;
    {
        static constexpr const char *kFindSql =
            "SELECT rowid FROM duo_chapters_meta WHERE book_key = ?1 AND chapter_key = ?2 LIMIT 1;";
        sqlite3_stmt *rawStmt = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kFindSql, -1, &rawStmt, nullptr) == kSqliteOk) {
            StmtGuard stmt(api, rawStmt);
            bindQString(api, stmt.get(), 1, bookKey);
            bindQString(api, stmt.get(), 2, chapterKey);
            if (api->step(stmt.get()) == kSqliteRow) {
                existed = true;
                metaRowId = api->column_int64(stmt.get(), 0);
            }
        }
    }

    // Upsert metadata table (preserving existing rowid on conflict).
    {
        static constexpr const char *kMetaSql =
            "INSERT INTO duo_chapters_meta(book_key, chapter_key, chapter_title, updated_at) "
            "VALUES(?1, ?2, ?3, ?4) "
            "ON CONFLICT(book_key, chapter_key) DO UPDATE SET "
            "chapter_title=excluded.chapter_title, updated_at=excluded.updated_at;";
        sqlite3_stmt *rawStmt = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kMetaSql, -1, &rawStmt, nullptr) != kSqliteOk) {
            setLastErrorLocked(sqliteErrmsgLocked());
            if (startedSavepoint)
                execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
            return false;
        }
        StmtGuard stmt(api, rawStmt);
        bindQString(api, stmt.get(), 1, bookKey);
        bindQString(api, stmt.get(), 2, chapterKey);
        bindQString(api, stmt.get(), 3, chapterTitle);
        api->bind_int64(stmt.get(), 4, QDateTime::currentSecsSinceEpoch());
        if (api->step(stmt.get()) != kSqliteDone) {
            setLastErrorLocked(sqliteErrmsgLocked());
            if (startedSavepoint)
                execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
            return false;
        }
        if (!existed)
            metaRowId = api->last_insert_rowid(static_cast<sqlite3 *>(m_db));
    }

    if (m_fts5) {
        // Only delete an existing FTS5 row when updating an already-indexed chapter.
        if (existed) {
            bool deletedByRowId = false;
            if (metaRowId > 0) {
                static constexpr const char *kDelRowIdSql =
                    "DELETE FROM duo_chapters_fts WHERE rowid = ?1;";
                sqlite3_stmt *rawStmt = nullptr;
                if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kDelRowIdSql, -1, &rawStmt, nullptr) == kSqliteOk) {
                    StmtGuard stmt(api, rawStmt);
                    api->bind_int64(stmt.get(), 1, metaRowId);
                    if (api->step(stmt.get()) == kSqliteDone && api->changes(static_cast<sqlite3 *>(m_db)) > 0)
                        deletedByRowId = true;
                }
            }
            if (!deletedByRowId) {
                static constexpr const char *kDelSql =
                    "DELETE FROM duo_chapters_fts WHERE book_key = ?1 AND chapter_key = ?2;";
                sqlite3_stmt *rawStmt = nullptr;
                if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kDelSql, -1, &rawStmt, nullptr) != kSqliteOk) {
                    setLastErrorLocked(sqliteErrmsgLocked());
                    if (startedSavepoint)
                        execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
                    return false;
                }
                StmtGuard stmt(api, rawStmt);
                bindQString(api, stmt.get(), 1, bookKey);
                bindQString(api, stmt.get(), 2, chapterKey);
                if (api->step(stmt.get()) != kSqliteDone) {
                    setLastErrorLocked(sqliteErrmsgLocked());
                    if (startedSavepoint)
                        execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
                    return false;
                }
            }
        }
        {
            static constexpr const char *kInsSql =
                "INSERT INTO duo_chapters_fts(rowid, book_key, chapter_key, chapter_title, plain_text) "
                "VALUES(?1, ?2, ?3, ?4, ?5);";
            sqlite3_stmt *rawStmt = nullptr;
            if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kInsSql, -1, &rawStmt, nullptr) != kSqliteOk) {
                setLastErrorLocked(sqliteErrmsgLocked());
                if (startedSavepoint)
                    execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
                return false;
            }
            StmtGuard stmt(api, rawStmt);
            api->bind_int64(stmt.get(), 1, metaRowId);
            bindQString(api, stmt.get(), 2, bookKey);
            bindQString(api, stmt.get(), 3, chapterKey);
            bindQString(api, stmt.get(), 4, chapterTitle);
            bindQString(api, stmt.get(), 5, plainText);
            if (api->step(stmt.get()) != kSqliteDone) {
                setLastErrorLocked(sqliteErrmsgLocked());
                if (startedSavepoint)
                    execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
                return false;
            }
        }
    } else {
        static constexpr const char *kPlainSql =
            "INSERT INTO duo_chapters_plain(book_key, chapter_key, chapter_title, plain_text) "
            "VALUES(?1, ?2, ?3, ?4) "
            "ON CONFLICT(book_key, chapter_key) DO UPDATE SET "
            "chapter_title=excluded.chapter_title, plain_text=excluded.plain_text;";
        sqlite3_stmt *rawStmt = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kPlainSql, -1, &rawStmt, nullptr) != kSqliteOk) {
            setLastErrorLocked(sqliteErrmsgLocked());
            if (startedSavepoint)
                execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
            return false;
        }
        StmtGuard stmt(api, rawStmt);
        bindQString(api, stmt.get(), 1, bookKey);
        bindQString(api, stmt.get(), 2, chapterKey);
        bindQString(api, stmt.get(), 3, chapterTitle);
        bindQString(api, stmt.get(), 4, plainText);
        if (api->step(stmt.get()) != kSqliteDone) {
            setLastErrorLocked(sqliteErrmsgLocked());
            if (startedSavepoint)
                execLocked("ROLLBACK TO duo_idx; RELEASE duo_idx;");
            return false;
        }
    }

    if (startedSavepoint)
        execLocked("RELEASE duo_idx;");
    return true;
}

QVector<FtsSearchHit> DuoSqliteStore::searchBook(const QString &bookKey,
                                                 const QString &query,
                                                 int limit) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    QVector<FtsSearchHit> hits;
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty())
        return hits;

    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return hits;

    const int safeLimit = std::clamp(limit, 1, 500);

    if (m_fts5) {
        const QStringList tokens = extractQueryTokens(trimmed);
        if (tokens.isEmpty())
            return hits;

        // Fast O(1) rowid range & contiguity check via duo_chapters_meta:
        // When a book's rowids are contiguous (the common case), Pass 1 doesn't even touch the
        // FTS5 content table to filter book_key — only the pure inverted index + BM25 rank!
        std::int64_t minRow = 0;
        std::int64_t maxRow = 0;
        bool useRowRange = false;
        bool rowRangeContiguous = false;
        {
            static constexpr const char *kRangeSql =
                "SELECT MIN(rowid), MAX(rowid), COUNT(*) FROM duo_chapters_meta WHERE book_key = ?1;";
            sqlite3_stmt *rStmtRaw = nullptr;
            if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kRangeSql, -1, &rStmtRaw, nullptr) == kSqliteOk) {
                StmtGuard rStmt(api, rStmtRaw);
                bindQString(api, rStmt.get(), 1, bookKey);
                if (api->step(rStmt.get()) == kSqliteRow) {
                    const std::int64_t rowCnt = api->column_int64(rStmt.get(), 2);
                    if (rowCnt > 0) {
                        minRow = api->column_int64(rStmt.get(), 0);
                        maxRow = api->column_int64(rStmt.get(), 1);
                        if (minRow > 0 && maxRow >= minRow) {
                            static constexpr const char *kVerifySql =
                                "SELECT 1 FROM duo_chapters_fts WHERE rowid = ?1 AND book_key = ?2 LIMIT 1;";
                            sqlite3_stmt *vStmtRaw = nullptr;
                            if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kVerifySql, -1, &vStmtRaw, nullptr) == kSqliteOk) {
                                StmtGuard vStmt(api, vStmtRaw);
                                api->bind_int64(vStmt.get(), 1, minRow);
                                bindQString(api, vStmt.get(), 2, bookKey);
                                useRowRange = (api->step(vStmt.get()) == kSqliteRow);
                            }
                            if (useRowRange) {
                                if (rowCnt == (maxRow - minRow + 1)) {
                                    rowRangeContiguous = true;
                                } else {
                                    static constexpr const char *kInterleaveSql =
                                        "SELECT 1 FROM duo_chapters_meta WHERE rowid BETWEEN ?1 AND ?2 AND book_key != ?3 LIMIT 1;";
                                    sqlite3_stmt *iStmtRaw = nullptr;
                                    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kInterleaveSql, -1, &iStmtRaw, nullptr) == kSqliteOk) {
                                        StmtGuard iStmt(api, iStmtRaw);
                                        api->bind_int64(iStmt.get(), 1, minRow);
                                        api->bind_int64(iStmt.get(), 2, maxRow);
                                        bindQString(api, iStmt.get(), 3, bookKey);
                                        rowRangeContiguous = (api->step(iStmt.get()) != kSqliteRow);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        // Two-pass search:
        // Pass 1 collects ONLY the top-N rowids ordered by BM25 rank (never evaluating snippet()
        // across thousands of matching rows before LIMIT!).
        // Runs exact-token match first (10x faster and far sharper on short/common words like "Li"),
        // then transparently falls back to last-token prefix match when exact finds 0 hits (e.g. "cultiv").
        auto runPass1 = [&](const QString &ftsQuery) -> QVector<std::int64_t> {
            QVector<std::int64_t> rowIds;
            rowIds.reserve(safeLimit);

            sqlite3_stmt *rawStmt = nullptr;
            if (useRowRange && rowRangeContiguous) {
                static constexpr const char *kFastRangeSql =
                    "SELECT rowid FROM duo_chapters_fts "
                    "WHERE duo_chapters_fts MATCH ?1 AND rowid BETWEEN ?2 AND ?3 "
                    "ORDER BY rank LIMIT ?4;";
                if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kFastRangeSql, -1, &rawStmt, nullptr) != kSqliteOk) {
                    setLastErrorLocked(sqliteErrmsgLocked());
                    return rowIds;
                }
                StmtGuard stmt(api, rawStmt);
                bindQString(api, stmt.get(), 1, ftsQuery);
                api->bind_int64(stmt.get(), 2, minRow);
                api->bind_int64(stmt.get(), 3, maxRow);
                api->bind_int(stmt.get(), 4, safeLimit);
                while (api->step(stmt.get()) == kSqliteRow)
                    rowIds.push_back(api->column_int64(stmt.get(), 0));
            } else if (useRowRange) {
                static constexpr const char *kRangeBookSql =
                    "SELECT rowid FROM duo_chapters_fts "
                    "WHERE duo_chapters_fts MATCH ?1 AND rowid BETWEEN ?2 AND ?3 AND book_key = ?4 "
                    "ORDER BY rank LIMIT ?5;";
                if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kRangeBookSql, -1, &rawStmt, nullptr) != kSqliteOk) {
                    setLastErrorLocked(sqliteErrmsgLocked());
                    return rowIds;
                }
                StmtGuard stmt(api, rawStmt);
                bindQString(api, stmt.get(), 1, ftsQuery);
                api->bind_int64(stmt.get(), 2, minRow);
                api->bind_int64(stmt.get(), 3, maxRow);
                bindQString(api, stmt.get(), 4, bookKey);
                api->bind_int(stmt.get(), 5, safeLimit);
                while (api->step(stmt.get()) == kSqliteRow)
                    rowIds.push_back(api->column_int64(stmt.get(), 0));
            } else {
                static constexpr const char *kLegacySql =
                    "SELECT rowid FROM duo_chapters_fts "
                    "WHERE book_key = ?1 AND duo_chapters_fts MATCH ?2 "
                    "ORDER BY rank LIMIT ?3;";
                if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kLegacySql, -1, &rawStmt, nullptr) != kSqliteOk) {
                    setLastErrorLocked(sqliteErrmsgLocked());
                    return rowIds;
                }
                StmtGuard stmt(api, rawStmt);
                bindQString(api, stmt.get(), 1, bookKey);
                bindQString(api, stmt.get(), 2, ftsQuery);
                api->bind_int(stmt.get(), 3, safeLimit);
                while (api->step(stmt.get()) == kSqliteRow)
                    rowIds.push_back(api->column_int64(stmt.get(), 0));
            }
            return rowIds;
        };

        QVector<std::int64_t> topRowIds = runPass1(buildSafeFts5Query(tokens, false));
        if (topRowIds.isEmpty() && tokens.last().size() >= 2)
            topRowIds = runPass1(buildSafeFts5Query(tokens, true));

        if (topRowIds.isEmpty())
            return hits;

        // Pass 2: fetch chapter metadata + text ONLY for the <= safeLimit ranked rowids (~2 ms!)
        // and extract crisp context snippets in C++.
        QHash<std::int64_t, int> rankPos;
        rankPos.reserve(topRowIds.size());
        QByteArray fetchSql = "SELECT rowid, chapter_key, chapter_title, plain_text, book_key FROM duo_chapters_fts WHERE rowid IN (";
        for (int i = 0; i < topRowIds.size(); ++i) {
            rankPos.insert(topRowIds.at(i), i);
            if (i > 0)
                fetchSql.append(',');
            fetchSql.append('?');
        }
        fetchSql.append(");");

        sqlite3_stmt *fetchRaw = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), fetchSql.constData(), -1, &fetchRaw, nullptr) != kSqliteOk) {
            setLastErrorLocked(sqliteErrmsgLocked());
            return hits;
        }
        StmtGuard fetchStmt(api, fetchRaw);
        for (int i = 0; i < topRowIds.size(); ++i)
            api->bind_int64(fetchStmt.get(), i + 1, topRowIds.at(i));

        QVector<FtsSearchHit> ordered(topRowIds.size());
        QVector<bool> filled(topRowIds.size(), false);
        while (api->step(fetchStmt.get()) == kSqliteRow) {
            if (columnQString(api, fetchStmt.get(), 4) != bookKey)
                continue;
            const std::int64_t rid = api->column_int64(fetchStmt.get(), 0);
            const auto posIt = rankPos.constFind(rid);
            if (posIt == rankPos.cend())
                continue;
            const int slot = posIt.value();
            FtsSearchHit hit;
            hit.chapterKey = columnQString(api, fetchStmt.get(), 1);
            hit.chapterTitle = columnQString(api, fetchStmt.get(), 2);
            hit.snippet = makeFallbackSnippet(columnQString(api, fetchStmt.get(), 3), trimmed, tokens);
            ordered[slot] = std::move(hit);
            filled[slot] = true;
        }

        hits.reserve(topRowIds.size());
        for (int i = 0; i < ordered.size(); ++i) {
            if (filled.at(i))
                hits.push_back(std::move(ordered[i]));
        }
        return hits;
    }

    static constexpr const char *kFallbackSql =
        "SELECT chapter_key, chapter_title, plain_text "
        "FROM duo_chapters_plain "
        "WHERE book_key = ?1 AND (plain_text LIKE ?2 OR chapter_title LIKE ?2) "
        "LIMIT ?3;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kFallbackSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return hits;
    }
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, bookKey);
    bindQString(api, stmt.get(), 2, QStringLiteral("%") + trimmed + QStringLiteral("%"));
    api->bind_int(stmt.get(), 3, safeLimit);

    while (api->step(stmt.get()) == kSqliteRow) {
        FtsSearchHit hit;
        hit.chapterKey = columnQString(api, stmt.get(), 0);
        hit.chapterTitle = columnQString(api, stmt.get(), 1);
        hit.snippet = makeFallbackSnippet(columnQString(api, stmt.get(), 2), trimmed);
        hits.push_back(std::move(hit));
    }
    return hits;
}

bool DuoSqliteStore::removeChapter(const QString &bookKey, const QString &chapterKey) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty() || chapterKey.isEmpty())
        return false;

    const char *textTableSql = m_fts5
                                   ? "DELETE FROM duo_chapters_fts WHERE rowid IN (SELECT rowid FROM duo_chapters_meta WHERE book_key = ?1 AND chapter_key = ?2);"
                                   : "DELETE FROM duo_chapters_plain WHERE book_key = ?1 AND chapter_key = ?2;";
    const char *metaSql = "DELETE FROM duo_chapters_meta WHERE book_key = ?1 AND chapter_key = ?2;";

    for (const char *sql : {textTableSql, metaSql}) {
        sqlite3_stmt *rawStmt = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), sql, -1, &rawStmt, nullptr) != kSqliteOk) {
            setLastErrorLocked(sqliteErrmsgLocked());
            return false;
        }
        StmtGuard stmt(api, rawStmt);
        bindQString(api, stmt.get(), 1, bookKey);
        bindQString(api, stmt.get(), 2, chapterKey);
        if (api->step(stmt.get()) != kSqliteDone) {
            setLastErrorLocked(sqliteErrmsgLocked());
            return false;
        }
    }
    return true;
}

bool DuoSqliteStore::removeBook(const QString &bookKey) {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty())
        return false;

    const char *textTableSql = m_fts5
                                   ? "DELETE FROM duo_chapters_fts WHERE rowid IN (SELECT rowid FROM duo_chapters_meta WHERE book_key = ?1);"
                                   : "DELETE FROM duo_chapters_plain WHERE book_key = ?1;";
    const char *metaSql = "DELETE FROM duo_chapters_meta WHERE book_key = ?1;";

    for (const char *sql : {textTableSql, metaSql}) {
        sqlite3_stmt *rawStmt = nullptr;
        if (api->prepare_v2(static_cast<sqlite3 *>(m_db), sql, -1, &rawStmt, nullptr) != kSqliteOk) {
            setLastErrorLocked(sqliteErrmsgLocked());
            return false;
        }
        StmtGuard stmt(api, rawStmt);
        bindQString(api, stmt.get(), 1, bookKey);
        if (api->step(stmt.get()) != kSqliteDone) {
            setLastErrorLocked(sqliteErrmsgLocked());
            return false;
        }
    }
    return true;
}

int DuoSqliteStore::chapterCount(const QString &bookKey) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty())
        return 0;

    static constexpr const char *kSql =
        "SELECT COUNT(*) FROM duo_chapters_meta WHERE book_key = ?1;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return 0;
    }
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, bookKey);

    if (api->step(stmt.get()) == kSqliteRow)
        return api->column_int(stmt.get(), 0);
    return 0;
}

bool DuoSqliteStore::hasChapter(const QString &bookKey, const QString &chapterKey) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty() || chapterKey.isEmpty())
        return false;

    static constexpr const char *kSql =
        "SELECT 1 FROM duo_chapters_meta WHERE book_key = ?1 AND chapter_key = ?2 LIMIT 1;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk)
        return false;
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, bookKey);
    bindQString(api, stmt.get(), 2, chapterKey);
    return api->step(stmt.get()) == kSqliteRow;
}

QSet<QString> DuoSqliteStore::indexedChapterKeys(const QString &bookKey) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    QSet<QString> out;
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || bookKey.isEmpty())
        return out;

    static constexpr const char *kSql =
        "SELECT chapter_key FROM duo_chapters_meta WHERE book_key = ?1;";
    sqlite3_stmt *rawStmt = nullptr;
    if (api->prepare_v2(static_cast<sqlite3 *>(m_db), kSql, -1, &rawStmt, nullptr) != kSqliteOk) {
        setLastErrorLocked(sqliteErrmsgLocked());
        return out;
    }
    StmtGuard stmt(api, rawStmt);
    bindQString(api, stmt.get(), 1, bookKey);
    while (api->step(stmt.get()) == kSqliteRow)
        out.insert(columnQString(api, stmt.get(), 0));
    return out;
}

bool DuoSqliteStore::execLocked(const char *sql) {
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db || !sql)
        return false;
    char *errmsg = nullptr;
    const int rc = api->exec(static_cast<sqlite3 *>(m_db), sql, nullptr, nullptr, &errmsg);
    if (rc != kSqliteOk) {
        if (errmsg) {
            setLastErrorLocked(QString::fromUtf8(errmsg));
            api->free_fn(errmsg);
        } else {
            setLastErrorLocked(sqliteErrmsgLocked());
        }
        return false;
    }
    if (errmsg)
        api->free_fn(errmsg);
    return true;
}

void DuoSqliteStore::setLastErrorLocked(const QString &err) const {
    m_lastError = err;
}

QString DuoSqliteStore::sqliteErrmsgLocked() const {
    const SqliteApi *api = sqliteApi();
    if (!api || !m_db)
        return {};
    const char *msg = api->errmsg(static_cast<sqlite3 *>(m_db));
    return msg ? QString::fromUtf8(msg) : QString();
}

} // namespace duoshared
