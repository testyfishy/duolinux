#pragma once

#include <QMap>
#include <QSet>
#include <QString>
#include <QVector>

#include <mutex>

namespace duoshared {

struct FtsSearchHit {
    QString chapterKey;
    QString chapterTitle;
    QString snippet;
};

// Zero-dependency SQLite3 WAL + FTS5 wrapper loaded at runtime via dlopen("libsqlite3.so.0").
// Thread-safe for concurrent UI queries and background download/indexing threads.
class DuoSqliteStore {
public:
    DuoSqliteStore() = default;
    ~DuoSqliteStore();

    DuoSqliteStore(const DuoSqliteStore &) = delete;
    DuoSqliteStore &operator=(const DuoSqliteStore &) = delete;

    // Returns true if libsqlite3.so.0 (or libsqlite3.so) was loaded successfully at runtime.
    static bool isAvailable();

    // Opens (or creates) a SQLite3 database at dbPath with WAL + synchronous=NORMAL,
    // key-value metadata table, and FTS5 full-text chapter index.
    bool open(const QString &dbPath);
    void close();
    bool isOpen() const;
    bool hasFts5() const;
    QString dbPath() const;
    QString lastError() const;

    // Optional explicit transaction helpers for bulk indexing.
    bool beginTransaction();
    bool commit();
    bool rollback();

    // Key-value / metadata table helpers.
    bool setValue(const QString &key, const QString &value);
    QString getValue(const QString &key, const QString &defaultValue = QString()) const;
    bool removeValue(const QString &key);
    QMap<QString, QString> listValuesByPrefix(const QString &prefix) const;

    // FTS5 full-text chapter index helpers.
    bool indexChapterText(const QString &bookKey,
                          const QString &chapterKey,
                          const QString &chapterTitle,
                          const QString &plainText);
    QVector<FtsSearchHit> searchBook(const QString &bookKey,
                                     const QString &query,
                                     int limit = 50) const;
    bool removeChapter(const QString &bookKey, const QString &chapterKey);
    bool removeBook(const QString &bookKey);
    int chapterCount(const QString &bookKey) const;
    bool hasChapter(const QString &bookKey, const QString &chapterKey) const;
    QSet<QString> indexedChapterKeys(const QString &bookKey) const;

private:
    bool execLocked(const char *sql);
    void setLastErrorLocked(const QString &err) const;
    QString sqliteErrmsgLocked() const;

    mutable std::mutex m_mutex;
    void *m_db = nullptr; // opaque sqlite3*
    bool m_fts5 = false;
    QString m_dbPath;
    mutable QString m_lastError;
};

} // namespace duoshared
