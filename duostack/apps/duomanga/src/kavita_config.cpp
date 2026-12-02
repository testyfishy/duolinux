#include "kavita_config.h"
#include "duo_chapter_pack.h"
#include "duo_paths.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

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

QMutex &configFileMutex() {
    static QMutex m;
    return m;
}

QMutex &jsMangaFileMutex() {
    static QMutex m;
    return m;
}

QMutex &healthFileMutex() {
    static QMutex m;
    return m;
}

QMutex &seriesMetaFileMutex() {
    static QMutex m;
    return m;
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

QJsonObject jsSeriesToJson(const KavitaSeries &s) {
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
    if (s.favorite)
        o.insert(QStringLiteral("favorite"), true);
    if (!s.tags.isEmpty()) {
        QJsonArray tArr;
        for (const QString &t : s.tags) {
            const QString trimmed = t.trimmed();
            if (!trimmed.isEmpty())
                tArr.append(trimmed);
        }
        if (!tArr.isEmpty())
            o.insert(QStringLiteral("tags"), tArr);
    }
    if (!s.tagTimestamps.isEmpty()) {
        QJsonObject tsObj;
        for (auto it = s.tagTimestamps.cbegin(); it != s.tagTimestamps.cend(); ++it)
            tsObj.insert(it.key(), static_cast<double>(it.value()));
        o.insert(QStringLiteral("tagTimestamps"), tsObj);
    }
    if (s.lastReadEpochMs > 0)
        o.insert(QStringLiteral("lastReadEpochMs"), static_cast<double>(s.lastReadEpochMs));
    if (s.lastChapterIndex > 0)
        o.insert(QStringLiteral("lastChapterIndex"), s.lastChapterIndex);
    if (s.lastPageRead > 0)
        o.insert(QStringLiteral("lastPageRead"), s.lastPageRead);
    if (s.totalChapters > 0)
        o.insert(QStringLiteral("totalChapters"), s.totalChapters);
    return o;
}

KavitaSeries jsSeriesFromJson(const QString &libraryId, const QJsonObject &o) {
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
    s.favorite = o.value(QStringLiteral("favorite")).toBool(false);
    for (const QJsonValue &tv : o.value(QStringLiteral("tags")).toArray()) {
        const QString t = tv.toString().trimmed();
        if (!t.isEmpty() && !s.tags.contains(t, Qt::CaseInsensitive))
            s.tags.append(t);
    }
    const QJsonObject tsObj = o.value(QStringLiteral("tagTimestamps")).toObject();
    for (auto it = tsObj.begin(); it != tsObj.end(); ++it)
        s.tagTimestamps.insert(it.key(), static_cast<qint64>(it.value().toDouble(0)));
    s.lastReadEpochMs = static_cast<qint64>(o.value(QStringLiteral("lastReadEpochMs")).toDouble(0));
    s.lastChapterIndex = std::max(0, o.value(QStringLiteral("lastChapterIndex")).toInt(0));
    s.lastPageRead = std::max(0, o.value(QStringLiteral("lastPageRead")).toInt(0));
    s.totalChapters = std::max(0, o.value(QStringLiteral("totalChapters")).toInt(0));
    return s;
}

QJsonObject seriesMetaToJson(const SeriesUserMeta &m) {
    QJsonObject o;
    if (m.favorite)
        o.insert(QStringLiteral("favorite"), true);
    if (!m.tags.isEmpty()) {
        QJsonArray arr;
        for (const QString &t : m.tags) {
            const QString trimmed = t.trimmed();
            if (!trimmed.isEmpty())
                arr.append(trimmed);
        }
        if (!arr.isEmpty())
            o.insert(QStringLiteral("tags"), arr);
    }
    if (!m.tagTimestamps.isEmpty()) {
        QJsonObject ts;
        for (auto it = m.tagTimestamps.cbegin(); it != m.tagTimestamps.cend(); ++it)
            ts.insert(it.key(), static_cast<double>(it.value()));
        o.insert(QStringLiteral("tagTimestamps"), ts);
    }
    if (m.lastReadEpochMs > 0)
        o.insert(QStringLiteral("lastReadEpochMs"), static_cast<double>(m.lastReadEpochMs));
    if (m.lastChapterIndex > 0)
        o.insert(QStringLiteral("lastChapterIndex"), m.lastChapterIndex);
    if (m.lastPageRead > 0)
        o.insert(QStringLiteral("lastPageRead"), m.lastPageRead);
    if (m.totalChapters > 0)
        o.insert(QStringLiteral("totalChapters"), m.totalChapters);
    return o;
}

SeriesUserMeta seriesMetaFromJson(const QJsonObject &o) {
    SeriesUserMeta m;
    m.favorite = o.value(QStringLiteral("favorite")).toBool(false);
    for (const QJsonValue &tv : o.value(QStringLiteral("tags")).toArray()) {
        const QString t = tv.toString().trimmed();
        if (!t.isEmpty() && !m.tags.contains(t, Qt::CaseInsensitive))
            m.tags.append(t);
    }
    const QJsonObject ts = o.value(QStringLiteral("tagTimestamps")).toObject();
    for (auto it = ts.begin(); it != ts.end(); ++it)
        m.tagTimestamps.insert(it.key(), static_cast<qint64>(it.value().toDouble(0)));
    m.lastReadEpochMs = static_cast<qint64>(o.value(QStringLiteral("lastReadEpochMs")).toDouble(0));
    m.lastChapterIndex = std::max(0, o.value(QStringLiteral("lastChapterIndex")).toInt(0));
    m.lastPageRead = std::max(0, o.value(QStringLiteral("lastPageRead")).toInt(0));
    m.totalChapters = std::max(0, o.value(QStringLiteral("totalChapters")).toInt(0));
    return m;
}

bool saveConfigDirectLocked(const KavitaConfig &cfg);
bool saveJsMangaDirectLocked(const QString &libraryId, const KavitaSeries &series);
bool saveMangaHealthMapDirectLocked(const QHash<QString, MangaHealthRecord> &map);
bool saveSeriesMetaMapDirectLocked(const QHash<QString, SeriesUserMeta> &map);
QHash<QString, SeriesUserMeta> loadSeriesMetaMapDirectLocked();

struct PendingJsMangaItem {
    QString libraryId;
    KavitaSeries series;
};

// Coalescing background writer for non-blocking config, JS manga, health & series-meta persistence.
// Keeps slider drags, tag toggles, chapter opens & readability probes at 0 ms UI latency while
// maintaining strict linearizability with synchronous loaders/savers and clean exit flush.
class AsyncSaveWorker {
public:
    static AsyncSaveWorker &instance() {
        static AsyncSaveWorker s_worker;
        return s_worker;
    }

    void enqueueConfig(const KavitaConfig &cfg) {
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingConfig = cfg;
        m_hasPendingConfig = true;
        m_cv.notify_one();
    }

    void enqueueJsManga(const QString &libraryId, const KavitaSeries &series) {
        const QString extKey = series.externalUniqueKey();
        if (libraryId.isEmpty() || extKey.isEmpty())
            return;
        const QString compoundKey = libraryId + QLatin1Char('|') + extKey;
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingJsManga.insert(compoundKey, PendingJsMangaItem{libraryId, series});
        m_cv.notify_one();
    }

    void cancelJsManga(const QString &libraryId, const QString &extKey) {
        if (libraryId.isEmpty() || extKey.isEmpty())
            return;
        const QString compoundKey = libraryId + QLatin1Char('|') + extKey;
        std::unique_lock<std::mutex> lk(m_mu);
        m_pendingJsManga.remove(compoundKey);
        m_idleCv.wait(lk, [&]() { return !m_writing || m_writingJsMangaKey != compoundKey; });
    }

    void enqueueHealth(const QHash<QString, MangaHealthRecord> &map) {
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingHealth = map;
        m_hasPendingHealth = true;
        m_cv.notify_one();
    }

    void enqueueSeriesMetaMap(const QHash<QString, SeriesUserMeta> &map) {
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingSeriesMetaMap = map;
        m_hasPendingSeriesMetaMap = true;
        m_pendingSeriesMetaUpserts.clear();
        m_cv.notify_one();
    }

    void enqueueSeriesMetaUpsert(const QString &seriesKey, const SeriesUserMeta &meta) {
        if (seriesKey.isEmpty())
            return;
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        if (m_hasPendingSeriesMetaMap)
            m_pendingSeriesMetaMap.insert(seriesKey, meta);
        else
            m_pendingSeriesMetaUpserts.insert(seriesKey, meta);
        m_cv.notify_one();
    }

    void flushConfig() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return !m_hasPendingConfig && !m_writingConfig; });
    }

    void flushJsManga() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return m_pendingJsManga.isEmpty() && !m_writingJsManga; });
    }

    void flushHealth() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return !m_hasPendingHealth && !m_writingHealth; });
    }

    void flushSeriesMeta() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() {
            return !m_hasPendingSeriesMetaMap && m_pendingSeriesMetaUpserts.isEmpty() && !m_writingSeriesMeta;
        });
    }

    void flushAll() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() {
            return !m_hasPendingConfig && m_pendingJsManga.isEmpty() &&
                   !m_hasPendingHealth && !m_hasPendingSeriesMetaMap &&
                   m_pendingSeriesMetaUpserts.isEmpty() && !m_writing;
        });
    }

    ~AsyncSaveWorker() {
        {
            std::unique_lock<std::mutex> lk(m_mu);
            m_stopping = true;
            m_cv.notify_one();
        }
        if (m_thread.joinable())
            m_thread.join();
    }

private:
    AsyncSaveWorker() = default;

    void ensureStartedLocked() {
        if (m_started)
            return;
        m_started = true;
        m_thread = std::thread([this]() { runLoop(); });
    }

    void runLoop() {
        for (;;) {
            bool doConfig = false;
            KavitaConfig cfgCopy;
            bool doHealth = false;
            QHash<QString, MangaHealthRecord> healthCopy;
            bool doSeriesMetaFull = false;
            QHash<QString, SeriesUserMeta> seriesMetaFullCopy;
            bool doSeriesMetaUpserts = false;
            QHash<QString, SeriesUserMeta> seriesMetaUpsertsCopy;
            bool doJsManga = false;
            PendingJsMangaItem jsMangaCopy;
            QString jsMangaKeyCopy;

            {
                std::unique_lock<std::mutex> lk(m_mu);
                m_cv.wait(lk, [&]() {
                    return m_stopping || m_hasPendingConfig || !m_pendingJsManga.isEmpty() ||
                           m_hasPendingHealth || m_hasPendingSeriesMetaMap || !m_pendingSeriesMetaUpserts.isEmpty();
                });
                if (m_hasPendingConfig) {
                    cfgCopy = m_pendingConfig;
                    m_hasPendingConfig = false;
                    m_writing = true;
                    m_writingConfig = true;
                    doConfig = true;
                } else if (m_hasPendingHealth) {
                    healthCopy = m_pendingHealth;
                    m_hasPendingHealth = false;
                    m_writing = true;
                    m_writingHealth = true;
                    doHealth = true;
                } else if (m_hasPendingSeriesMetaMap) {
                    seriesMetaFullCopy = m_pendingSeriesMetaMap;
                    m_hasPendingSeriesMetaMap = false;
                    m_writing = true;
                    m_writingSeriesMeta = true;
                    doSeriesMetaFull = true;
                } else if (!m_pendingSeriesMetaUpserts.isEmpty()) {
                    seriesMetaUpsertsCopy = std::move(m_pendingSeriesMetaUpserts);
                    m_pendingSeriesMetaUpserts.clear();
                    m_writing = true;
                    m_writingSeriesMeta = true;
                    doSeriesMetaUpserts = true;
                } else if (!m_pendingJsManga.isEmpty()) {
                    auto it = m_pendingJsManga.begin();
                    jsMangaKeyCopy = it.key();
                    jsMangaCopy = it.value();
                    m_pendingJsManga.erase(it);
                    m_writing = true;
                    m_writingJsManga = true;
                    m_writingJsMangaKey = jsMangaKeyCopy;
                    doJsManga = true;
                } else if (m_stopping) {
                    return;
                }
            }

            if (doConfig) {
                QMutexLocker flk(&configFileMutex());
                saveConfigDirectLocked(cfgCopy);
            } else if (doHealth) {
                QMutexLocker flk(&healthFileMutex());
                saveMangaHealthMapDirectLocked(healthCopy);
            } else if (doSeriesMetaFull) {
                QMutexLocker flk(&seriesMetaFileMutex());
                saveSeriesMetaMapDirectLocked(seriesMetaFullCopy);
            } else if (doSeriesMetaUpserts) {
                QMutexLocker flk(&seriesMetaFileMutex());
                QHash<QString, SeriesUserMeta> cur = loadSeriesMetaMapDirectLocked();
                for (auto it = seriesMetaUpsertsCopy.cbegin(); it != seriesMetaUpsertsCopy.cend(); ++it)
                    cur.insert(it.key(), it.value());
                saveSeriesMetaMapDirectLocked(cur);
            } else if (doJsManga) {
                QMutexLocker flk(&jsMangaFileMutex());
                saveJsMangaDirectLocked(jsMangaCopy.libraryId, jsMangaCopy.series);
            }

            {
                std::unique_lock<std::mutex> lk(m_mu);
                m_writing = false;
                m_writingConfig = false;
                m_writingJsManga = false;
                m_writingHealth = false;
                m_writingSeriesMeta = false;
                m_writingJsMangaKey.clear();
                m_idleCv.notify_all();
            }
        }
    }

    std::mutex m_mu;
    std::condition_variable m_cv;
    std::condition_variable m_idleCv;
    std::thread m_thread;
    bool m_started = false;
    bool m_stopping = false;
    bool m_writing = false;
    bool m_writingConfig = false;
    bool m_writingJsManga = false;
    bool m_writingHealth = false;
    bool m_writingSeriesMeta = false;
    QString m_writingJsMangaKey;
    bool m_hasPendingConfig = false;
    KavitaConfig m_pendingConfig;
    QHash<QString, PendingJsMangaItem> m_pendingJsManga;
    bool m_hasPendingHealth = false;
    QHash<QString, MangaHealthRecord> m_pendingHealth;
    bool m_hasPendingSeriesMetaMap = false;
    QHash<QString, SeriesUserMeta> m_pendingSeriesMetaMap;
    QHash<QString, SeriesUserMeta> m_pendingSeriesMetaUpserts;
};

bool saveConfigDirectLocked(const KavitaConfig &cfg) {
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
    obj.insert(QStringLiteral("autoDimDeck"), cfg.autoDimDeck);
    obj.insert(QStringLiteral("autoSleepBottomDeck"), cfg.autoDimDeck);
    obj.insert(QStringLiteral("continuousChapters"), cfg.continuousChapters);
    obj.insert(QStringLiteral("scrollSpeed"), std::clamp(cfg.scrollSpeed, 1, 10));
    obj.insert(QStringLiteral("autoScrollSpeed"), std::clamp(cfg.autoScrollSpeed, 1, 10));
    obj.insert(QStringLiteral("stickAcceleration"), std::clamp(cfg.stickAcceleration, 0, 100));
    obj.insert(QStringLiteral("trackpadAccel"), std::clamp(cfg.trackpadAccel, 0, 100));
    obj.insert(QStringLiteral("trackpadOnLeft"), cfg.trackpadOnLeft);
    obj.insert(QStringLiteral("zoomPercent"), std::clamp(cfg.zoomPercent, 100, 175));
    obj.insert(QStringLiteral("mirrorTopOnKeyboard"), cfg.mirrorTopOnKeyboard);
    obj.insert(QStringLiteral("allowSelfSignedSsl"), cfg.allowSelfSignedSsl);
    obj.insert(QStringLiteral("libraryViewMode"), cfg.libraryViewMode);
    {
        QJsonArray tagsArr;
        for (const QString &t : cfg.customTags) {
            const QString trimmed = t.trimmed();
            if (!trimmed.isEmpty())
                tagsArr.append(trimmed);
        }
        obj.insert(QStringLiteral("customTags"), tagsArr);
    }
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
            lo.insert(QStringLiteral("allowSelfSignedSsl"), p.allowSelfSignedSsl);
        } else if (p.type == MangaLibraryType::Suwayomi) {
            lo.insert(QStringLiteral("serverUrl"), p.serverUrl);
            lo.insert(QStringLiteral("username"), p.username);
            lo.insert(QStringLiteral("password"), p.password);
            lo.insert(QStringLiteral("allowSelfSignedSsl"), p.allowSelfSignedSsl);
            if (!p.preferredLang.isEmpty())
                lo.insert(QStringLiteral("preferredLang"), p.preferredLang);
        } else if (p.type == MangaLibraryType::MangayomiJs) {
            QJsonArray repos;
            for (const QString &u : p.repoUrls)
                repos.append(u);
            lo.insert(QStringLiteral("repoUrls"), repos);
            if (!p.preferredLang.isEmpty())
                lo.insert(QStringLiteral("preferredLang"), p.preferredLang);
        } else if (p.type == MangaLibraryType::LocalCbz) {
            lo.insert(QStringLiteral("localDir"), p.localDir);
        }
        libsArr.append(lo);
    }
    obj.insert(QStringLiteral("libraries"), libsArr);
    return writeJsonObj(KavitaConfigStore::configPath(), obj, true);
}

QVector<KavitaSeries> loadSavedJsMangaDirectLocked(const QString &libraryId) {
    QVector<KavitaSeries> out;
    const QJsonObject root = readJsonObj(KavitaConfigStore::jsSavedMangaFile(libraryId));
    for (const QJsonValue &v : root.value(QStringLiteral("series")).toArray()) {
        KavitaSeries s = jsSeriesFromJson(libraryId, v.toObject());
        if (!s.externalSourceId.isEmpty() && !s.externalUrl.isEmpty())
            out.append(s);
    }
    return out;
}

bool saveJsMangaDirectLocked(const QString &libraryId, const KavitaSeries &series) {
    QVector<KavitaSeries> all = loadSavedJsMangaDirectLocked(libraryId);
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
    for (const auto &s : all)
        arr.append(jsSeriesToJson(s));
    QJsonObject root;
    root.insert(QStringLiteral("series"), arr);
    return writeJsonObj(KavitaConfigStore::jsSavedMangaFile(libraryId), root);
}

bool saveMangaHealthMapDirectLocked(const QHash<QString, MangaHealthRecord> &map) {
    QJsonObject items;
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        QJsonObject o;
        o.insert(QStringLiteral("broken"), it.value().broken);
        o.insert(QStringLiteral("status"), it.value().statusString());
        if (!it.value().reason.isEmpty())
            o.insert(QStringLiteral("reason"), it.value().reason);
        o.insert(QStringLiteral("checkedAtEpochMs"), static_cast<double>(it.value().checkedAtEpochMs));
        items.insert(it.key(), o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("mangas"), items);
    return writeJsonObj(KavitaConfigStore::mangaHealthPath(), root);
}

QHash<QString, SeriesUserMeta> loadSeriesMetaMapDirectLocked() {
    QHash<QString, SeriesUserMeta> out;
    const QJsonObject root = readJsonObj(KavitaConfigStore::seriesMetaPath());
    const QJsonObject items = root.value(QStringLiteral("series")).toObject();
    for (auto it = items.begin(); it != items.end(); ++it)
        out.insert(it.key(), seriesMetaFromJson(it.value().toObject()));
    return out;
}

bool saveSeriesMetaMapDirectLocked(const QHash<QString, SeriesUserMeta> &map) {
    QJsonObject items;
    for (auto it = map.cbegin(); it != map.cend(); ++it) {
        const QJsonObject o = seriesMetaToJson(it.value());
        if (!o.isEmpty())
            items.insert(it.key(), o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("series"), items);
    return writeJsonObj(KavitaConfigStore::seriesMetaPath(), root);
}

bool isCbzOrZipFile(const QFileInfo &fi) {
    if (!fi.isFile())
        return false;
    const QString ext = fi.suffix().toLower();
    return ext == QLatin1String("cbz") || ext == QLatin1String("zip");
}

QString extractChapterNumStr(const QString &baseName) {
    static const QRegularExpression re(QStringLiteral("(?:ch(?:apter|\\.)?\\s*|#)(\\d+(?:\\.\\d+)?)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(baseName);
    if (m.hasMatch())
        return m.captured(1);
    static const QRegularExpression anyNum(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    const auto m2 = anyNum.match(baseName);
    if (m2.hasMatch())
        return m2.captured(1);
    return {};
}

} // namespace

QString KavitaConfigStore::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duomanga"));
}

QString KavitaConfigStore::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString KavitaConfigStore::mangaHealthPath() {
    return configDir() + QStringLiteral("/manga_health.json");
}

QString KavitaConfigStore::seriesMetaPath() {
    return configDir() + QStringLiteral("/series_meta.json");
}

QString KavitaConfigStore::defaultBackupPath() {
    return duoshared::DuoPaths::backupsDir() + QStringLiteral("/duomanga-backup.json");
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
    AsyncSaveWorker::instance().flushConfig();
    QMutexLocker lk(&configFileMutex());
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
    cfg.themeMode = duoshared::themeModeKey(duoshared::parseThemeMode(
        obj.value(QStringLiteral("themeMode")).toString(QStringLiteral("midnight"))));
    {
        const QString rawCanvas = obj.value(QStringLiteral("canvasTheme")).toString(QStringLiteral("softdark")).trimmed().toLower();
        if (rawCanvas == QLatin1String("paper") || rawCanvas == QLatin1String("white"))
            cfg.canvasTheme = QStringLiteral("paper");
        else if (rawCanvas == QLatin1String("midnight") || rawCanvas == QLatin1String("black") ||
                 rawCanvas == QLatin1String("amoled") || rawCanvas == QLatin1String("pure_black") ||
                 rawCanvas == QLatin1String("amoled_black"))
            cfg.canvasTheme = QStringLiteral("midnight");
        else
            cfg.canvasTheme = QStringLiteral("softdark");
    }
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
    // Strict v4 rule: autoDimDeck defaults to false and NEVER inherits legacy autoSleepBottomDeck: true!
    cfg.autoDimDeck = obj.value(QStringLiteral("autoDimDeck")).toBool(false);
    cfg.autoSleepBottomDeck = cfg.autoDimDeck;
    cfg.continuousChapters = obj.value(QStringLiteral("continuousChapters")).toBool(true);
    cfg.scrollSpeed = std::clamp(obj.value(QStringLiteral("scrollSpeed")).toInt(5), 1, 10);
    cfg.autoScrollSpeed = std::clamp(obj.value(QStringLiteral("autoScrollSpeed")).toInt(3), 1, 10);
    cfg.stickAcceleration = std::clamp(obj.value(QStringLiteral("stickAcceleration")).toInt(50), 0, 100);
    cfg.trackpadAccel = std::clamp(obj.value(QStringLiteral("trackpadAccel")).toInt(65), 0, 100);
    cfg.trackpadOnLeft = obj.value(QStringLiteral("trackpadOnLeft")).toBool(false);
    cfg.zoomPercent = std::clamp(obj.value(QStringLiteral("zoomPercent")).toInt(100), 100, 175);
    cfg.mirrorTopOnKeyboard = obj.value(QStringLiteral("mirrorTopOnKeyboard")).toBool(true);
    cfg.allowSelfSignedSsl = obj.value(QStringLiteral("allowSelfSignedSsl")).toBool(false);
    cfg.libraryViewMode = obj.value(QStringLiteral("libraryViewMode")).toString(QStringLiteral("cards")).trimmed().toLower();
    if (cfg.libraryViewMode != QLatin1String("cards") &&
        cfg.libraryViewMode != QLatin1String("list") &&
        cfg.libraryViewMode != QLatin1String("compact")) {
        cfg.libraryViewMode = QStringLiteral("cards");
    }
    if (obj.contains(QStringLiteral("customTags")) && obj.value(QStringLiteral("customTags")).isArray()) {
        QStringList loadedTags;
        for (const QJsonValue &tv : obj.value(QStringLiteral("customTags")).toArray()) {
            const QString t = tv.toString().trimmed();
            if (!t.isEmpty() && !loadedTags.contains(t, Qt::CaseInsensitive))
                loadedTags.append(t);
        }
        cfg.customTags = loadedTags.isEmpty() ? KavitaConfig::defaultCustomTags() : loadedTags;
    }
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
        p.allowSelfSignedSsl = lo.value(QStringLiteral("allowSelfSignedSsl")).toBool(false);
        for (const QJsonValue &rv : lo.value(QStringLiteral("repoUrls")).toArray()) {
            const QString u = rv.toString().trimmed();
            if (!u.isEmpty())
                p.repoUrls.append(u);
        }
        p.preferredLang = lo.value(QStringLiteral("preferredLang")).toString();
        p.localDir = lo.value(QStringLiteral("localDir")).toString();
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
        defKav.allowSelfSignedSsl = cfg.allowSelfSignedSsl;
        cfg.libraries.append(defKav);
        if (cfg.activeLibraryId.isEmpty())
            cfg.activeLibraryId = defKav.id;
    }

    if (cfg.activeLibraryId.isEmpty() && !cfg.libraries.isEmpty())
        cfg.activeLibraryId = cfg.libraries.first().id;
    return cfg;
}

bool KavitaConfigStore::save(const KavitaConfig &cfg) {
    AsyncSaveWorker::instance().flushConfig();
    QMutexLocker lk(&configFileMutex());
    return saveConfigDirectLocked(cfg);
}

void KavitaConfigStore::saveAsync(const KavitaConfig &cfg) {
    AsyncSaveWorker::instance().enqueueConfig(cfg);
}

void KavitaConfigStore::saveConfigAsync(const KavitaConfig &cfg) {
    saveAsync(cfg);
}

void KavitaConfigStore::flushAsyncSaves() {
    AsyncSaveWorker::instance().flushAll();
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

QString KavitaConfigStore::formatByteSize(qint64 bytes) {
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(std::max<qint64>(0, bytes));
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0)
        return QStringLiteral("%1 KB").arg(kb, 0, 'f', kb < 10.0 ? 1 : 0);
    const double mb = kb / 1024.0;
    if (mb < 1024.0)
        return QStringLiteral("%1 MB").arg(mb, 0, 'f', mb < 10.0 ? 1 : 0);
    const double gb = mb / 1024.0;
    return QStringLiteral("%1 GB").arg(gb, 0, 'f', 2);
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
    AsyncSaveWorker::instance().flushJsManga();
    QMutexLocker lk(&jsMangaFileMutex());
    return loadSavedJsMangaDirectLocked(libraryId);
}

bool KavitaConfigStore::saveJsManga(const QString &libraryId, const KavitaSeries &series) {
    AsyncSaveWorker::instance().flushJsManga();
    QMutexLocker lk(&jsMangaFileMutex());
    return saveJsMangaDirectLocked(libraryId, series);
}

void KavitaConfigStore::saveJsMangaAsync(const QString &libraryId, const KavitaSeries &series) {
    AsyncSaveWorker::instance().enqueueJsManga(libraryId, series);
}

void KavitaConfigStore::cancelPendingJsMangaSave(const QString &libraryId, const QString &extKey) {
    AsyncSaveWorker::instance().cancelJsManga(libraryId, extKey);
}

bool KavitaConfigStore::removeJsManga(const QString &libraryId, const QString &extKey) {
    AsyncSaveWorker::instance().cancelJsManga(libraryId, extKey);
    AsyncSaveWorker::instance().flushJsManga();
    QMutexLocker lk(&jsMangaFileMutex());
    const QVector<KavitaSeries> all = loadSavedJsMangaDirectLocked(libraryId);
    QJsonArray arr;
    for (const auto &s : all) {
        if (s.externalUniqueKey() == extKey)
            continue;
        arr.append(jsSeriesToJson(s));
    }
    QJsonObject root;
    root.insert(QStringLiteral("series"), arr);
    return writeJsonObj(jsSavedMangaFile(libraryId), root);
}

// ---------------------------------------------------------------------------
// Persistent Readability Health Store (manga_health.json)
// ---------------------------------------------------------------------------

QString KavitaConfigStore::readabilityKey(const QString &sourceId, const QString &pathOrUrl) {
    return normalizedMangaIdentityKey(sourceId, pathOrUrl);
}

QString KavitaConfigStore::readabilityKey(const KavitaSeries &series) {
    const QString rk = series.readabilityIdentityKey();
    if (!rk.isEmpty())
        return rk;
    return series.externalUniqueKey();
}

MangaHealthRecord KavitaConfigStore::lookupMangaHealth(const QHash<QString, MangaHealthRecord> &map,
                                                       const QString &sourceId,
                                                       const QString &pathOrUrl,
                                                       const QString &legacyKey) {
    const QString rk = readabilityKey(sourceId, pathOrUrl);
    if (!rk.isEmpty()) {
        const auto it = map.constFind(rk);
        if (it != map.cend())
            return it.value();
    }
    if (!legacyKey.isEmpty()) {
        const auto it = map.constFind(legacyKey);
        if (it != map.cend())
            return it.value();
    }
    if (!sourceId.isEmpty() && !pathOrUrl.isEmpty()) {
        KavitaSeries probe;
        probe.externalSourceId = sourceId;
        probe.externalUrl = pathOrUrl;
        const QString uk = probe.externalUniqueKey();
        if (!uk.isEmpty() && uk != legacyKey) {
            const auto it = map.constFind(uk);
            if (it != map.cend())
                return it.value();
        }
    }
    return {};
}

MangaHealthRecord KavitaConfigStore::lookupMangaHealth(const QHash<QString, MangaHealthRecord> &map,
                                                       const KavitaSeries &series) {
    const QString rk = series.readabilityIdentityKey();
    if (!rk.isEmpty()) {
        const auto it = map.constFind(rk);
        if (it != map.cend())
            return it.value();
    }
    const QString legacy = series.externalUniqueKey();
    if (!legacy.isEmpty()) {
        const auto it = map.constFind(legacy);
        if (it != map.cend())
            return it.value();
    }
    return {};
}

QHash<QString, MangaHealthRecord> KavitaConfigStore::loadMangaHealthMap() {
    AsyncSaveWorker::instance().flushHealth();
    QMutexLocker lk(&healthFileMutex());
    QHash<QString, MangaHealthRecord> out;
    const QJsonObject root = readJsonObj(mangaHealthPath());
    const QJsonObject items = root.value(QStringLiteral("mangas")).toObject();
    for (auto it = items.begin(); it != items.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        MangaHealthRecord rec;
        const QString statusStr = o.value(QStringLiteral("status")).toString().trimmed().toLower();
        if (statusStr == QLatin1String("broken"))
            rec.broken = true;
        else if (statusStr == QLatin1String("ok"))
            rec.broken = false;
        else
            rec.broken = o.value(QStringLiteral("broken")).toBool(false);
        rec.reason = o.value(QStringLiteral("reason")).toString();
        rec.checkedAtEpochMs = static_cast<qint64>(o.value(QStringLiteral("checkedAtEpochMs")).toDouble(0));
        out.insert(it.key(), rec);
    }
    return out;
}

bool KavitaConfigStore::saveMangaHealthMap(const QHash<QString, MangaHealthRecord> &map) {
    AsyncSaveWorker::instance().flushHealth();
    QMutexLocker lk(&healthFileMutex());
    return saveMangaHealthMapDirectLocked(map);
}

void KavitaConfigStore::saveMangaHealthMapAsync(const QHash<QString, MangaHealthRecord> &map) {
    AsyncSaveWorker::instance().enqueueHealth(map);
}

// ---------------------------------------------------------------------------
// Per-Series Metadata Store (series_meta.json)
// ---------------------------------------------------------------------------

QHash<QString, SeriesUserMeta> KavitaConfigStore::loadSeriesMetaMap() {
    AsyncSaveWorker::instance().flushSeriesMeta();
    QMutexLocker lk(&seriesMetaFileMutex());
    return loadSeriesMetaMapDirectLocked();
}

bool KavitaConfigStore::saveSeriesMetaMap(const QHash<QString, SeriesUserMeta> &map) {
    AsyncSaveWorker::instance().flushSeriesMeta();
    QMutexLocker lk(&seriesMetaFileMutex());
    return saveSeriesMetaMapDirectLocked(map);
}

void KavitaConfigStore::saveSeriesMetaMapAsync(const QHash<QString, SeriesUserMeta> &map) {
    AsyncSaveWorker::instance().enqueueSeriesMetaMap(map);
}

void KavitaConfigStore::upsertSeriesMetaAsync(const QString &seriesKey, const SeriesUserMeta &meta) {
    AsyncSaveWorker::instance().enqueueSeriesMetaUpsert(seriesKey, meta);
}

void KavitaConfigStore::applySeriesMeta(KavitaSeries &series, const QHash<QString, SeriesUserMeta> &map) {
    const auto it = map.constFind(series.seriesMetaKey());
    if (it == map.cend())
        return;
    const SeriesUserMeta &m = it.value();
    series.favorite = m.favorite;
    series.tags = m.tags;
    series.tagTimestamps = m.tagTimestamps;
    if (m.lastReadEpochMs > series.lastReadEpochMs)
        series.lastReadEpochMs = m.lastReadEpochMs;
    if (m.lastChapterIndex > 0)
        series.lastChapterIndex = m.lastChapterIndex;
    if (m.lastPageRead > 0)
        series.lastPageRead = m.lastPageRead;
    if (m.totalChapters > 0 && series.totalChapters <= 0)
        series.totalChapters = m.totalChapters;
}

SeriesUserMeta KavitaConfigStore::extractSeriesMeta(const KavitaSeries &series) {
    SeriesUserMeta m;
    m.favorite = series.favorite;
    m.tags = series.tags;
    m.tagTimestamps = series.tagTimestamps;
    m.lastReadEpochMs = series.lastReadEpochMs;
    m.lastChapterIndex = series.lastChapterIndex;
    m.lastPageRead = series.lastPageRead;
    m.totalChapters = series.totalChapters;
    return m;
}

// ---------------------------------------------------------------------------
// Local CBZ / ZIP Library Scanner
// ---------------------------------------------------------------------------

QVector<KavitaSeries> KavitaConfigStore::scanLocalCbzLibrary(const QString &dirPath, const QString &libraryId) {
    const QString rootPath = dirPath.trimmed().isEmpty() ? offlineRootDir() : dirPath.trimmed();
    QDir rootDir(rootPath);
    if (!rootDir.exists())
        return {};

    // Collect internal offline cache CBZ paths when scanning the shared offlineRootDir()
    // so cached server chapters (rest_101.cbz, mjs_*.cbz, etc.) are not duplicated as local series.
    QSet<QString> internalOfflineCbzPaths;
    const QString canonRoot = QFileInfo(rootPath).canonicalFilePath();
    const QString canonOffline = QFileInfo(offlineRootDir()).canonicalFilePath();
    if (!canonRoot.isEmpty() && canonRoot == canonOffline) {
        const QVector<KavitaChapter> offlineChs = loadOfflineChapters();
        for (const auto &ch : offlineChs) {
            if (!ch.offlineCbzPath.isEmpty())
                internalOfflineCbzPaths.insert(QFileInfo(ch.offlineCbzPath).canonicalFilePath());
        }
    }

    QCollator natSort;
    natSort.setNumericMode(true);
    natSort.setCaseSensitivity(Qt::CaseInsensitive);

    QVector<KavitaSeries> out;

    // 1. Subdirectories: each subfolder containing .cbz/.zip archives becomes one multi-chapter series
    const QFileInfoList subDirs = rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &subInfo : subDirs) {
        const QString folderName = subInfo.fileName();
        if (folderName.startsWith(QLatin1Char('.')) ||
            folderName.compare(QLatin1String("Extensions"), Qt::CaseInsensitive) == 0) {
            continue;
        }
        QDir subDir(subInfo.absoluteFilePath());
        if (QFileInfo::exists(subDir.filePath(QStringLiteral("meta.json"))))
            continue; // Internal legacy offline chapter folder

        QFileInfoList cbzFiles;
        const QFileInfoList entries = subDir.entryInfoList(QDir::Files | QDir::Readable);
        for (const QFileInfo &fi : entries) {
            if (isCbzOrZipFile(fi))
                cbzFiles.append(fi);
        }
        if (cbzFiles.isEmpty())
            continue;

        std::sort(cbzFiles.begin(), cbzFiles.end(), [&natSort](const QFileInfo &a, const QFileInfo &b) {
            return natSort.compare(a.fileName(), b.fileName()) < 0;
        });

        KavitaSeries s;
        s.externalBackend = QStringLiteral("local_cbz");
        s.externalLibraryId = libraryId;
        s.externalSourceId = QStringLiteral("local_cbz");
        s.externalSourceName = QStringLiteral("Local CBZ");
        s.name = folderName;
        s.localCbzPath = subInfo.absoluteFilePath();
        s.externalUrl = s.localCbzPath;
        s.inLibrary = true;

        int totalPages = 0;
        int chIdx = 0;
        for (const QFileInfo &fi : cbzFiles) {
            const QString absPath = fi.absoluteFilePath();
            const int pgCount = duoshared::DuoChapterPack::cbzPageCount(absPath);
            if (pgCount <= 0)
                continue;
            ++chIdx;
            KavitaChapter ch;
            ch.externalBackend = QStringLiteral("local_cbz");
            ch.externalLibraryId = libraryId;
            ch.externalSourceId = QStringLiteral("local_cbz");
            ch.seriesTitle = s.name;
            ch.title = fi.completeBaseName();
            ch.number = extractChapterNumStr(ch.title);
            if (ch.number.isEmpty())
                ch.number = QString::number(chIdx);
            ch.pages = pgCount;
            ch.isDownloadedOffline = true;
            ch.offlineCbzPath = absPath;
            ch.coverUrl = QStringLiteral("cbz://") + absPath;
            ch.offlineKey = ch.uniqueKey();
            s.inlineChapters.append(ch);
            totalPages += pgCount;
        }
        if (!s.inlineChapters.isEmpty()) {
            s.pages = totalPages;
            s.totalChapters = s.inlineChapters.size();
            s.coverUrl = s.inlineChapters.first().coverUrl;
            out.append(s);
        }
    }

    // 2. Standalone .cbz / .zip files directly in rootPath
    QFileInfoList topFiles;
    for (const QFileInfo &fi : rootDir.entryInfoList(QDir::Files | QDir::Readable)) {
        if (!isCbzOrZipFile(fi))
            continue;
        if (!internalOfflineCbzPaths.isEmpty() && internalOfflineCbzPaths.contains(fi.canonicalFilePath()))
            continue;
        topFiles.append(fi);
    }
    std::sort(topFiles.begin(), topFiles.end(), [&natSort](const QFileInfo &a, const QFileInfo &b) {
        return natSort.compare(a.fileName(), b.fileName()) < 0;
    });

    for (const QFileInfo &fi : topFiles) {
        const QString absPath = fi.absoluteFilePath();
        const int pgCount = duoshared::DuoChapterPack::cbzPageCount(absPath);
        if (pgCount <= 0)
            continue;

        KavitaSeries s;
        s.externalBackend = QStringLiteral("local_cbz");
        s.externalLibraryId = libraryId;
        s.externalSourceId = QStringLiteral("local_cbz");
        s.externalSourceName = QStringLiteral("Local CBZ");
        s.name = fi.completeBaseName();
        s.localCbzPath = absPath;
        s.externalUrl = absPath;
        s.coverUrl = QStringLiteral("cbz://") + absPath;
        s.inLibrary = true;
        s.pages = pgCount;
        s.totalChapters = 1;

        KavitaChapter ch;
        ch.externalBackend = QStringLiteral("local_cbz");
        ch.externalLibraryId = libraryId;
        ch.externalSourceId = QStringLiteral("local_cbz");
        ch.seriesTitle = s.name;
        ch.title = s.name;
        ch.number = QStringLiteral("1");
        ch.pages = pgCount;
        ch.isDownloadedOffline = true;
        ch.offlineCbzPath = absPath;
        ch.coverUrl = s.coverUrl;
        ch.offlineKey = ch.uniqueKey();
        s.inlineChapters.append(ch);
        out.append(s);
    }

    std::sort(out.begin(), out.end(), [&natSort](const KavitaSeries &a, const KavitaSeries &b) {
        return natSort.compare(a.displayTitle(), b.displayTitle()) < 0;
    });
    return out;
}

// ---------------------------------------------------------------------------
// Backup & Sync JSON Export / Restore Helpers
// ---------------------------------------------------------------------------

bool KavitaConfigStore::exportBackupJson(const QString &destPath, QString *errorOut) {
    flushAsyncSaves();
    const QString outPath = destPath.trimmed().isEmpty() ? defaultBackupPath() : destPath.trimmed();

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("app"), QStringLiteral("duomanga"));
    root.insert(QStringLiteral("exportedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));

    const KavitaConfig cfg = load();
    {
        QMutexLocker lk(&configFileMutex());
        root.insert(QStringLiteral("config"), readJsonObj(configPath()));
    }
    {
        QMutexLocker lk(&seriesMetaFileMutex());
        root.insert(QStringLiteral("seriesMeta"), readJsonObj(seriesMetaPath()));
    }
    {
        QMutexLocker lk(&healthFileMutex());
        root.insert(QStringLiteral("mangaHealth"), readJsonObj(mangaHealthPath()));
    }

    QJsonObject jsMangaByLib;
    QJsonObject jsPluginsByLib;
    {
        QMutexLocker lk(&jsMangaFileMutex());
        for (const auto &lib : cfg.libraries) {
            if (lib.type == MangaLibraryType::MangayomiJs) {
                const QJsonObject savedObj = readJsonObj(jsSavedMangaFile(lib.id));
                if (!savedObj.isEmpty())
                    jsMangaByLib.insert(lib.id, savedObj);
                const QJsonObject plugObj = readJsonObj(jsInstalledPluginsFile(lib.id));
                if (!plugObj.isEmpty())
                    jsPluginsByLib.insert(lib.id, plugObj);
            }
        }
    }
    root.insert(QStringLiteral("jsSavedManga"), jsMangaByLib);
    root.insert(QStringLiteral("jsInstalledPlugins"), jsPluginsByLib);

    if (!writeJsonObj(outPath, root, true)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to write backup file: %1").arg(outPath);
        return false;
    }
    return true;
}

bool KavitaConfigStore::importBackupJson(const QString &srcPath, QString *errorOut) {
    flushAsyncSaves();
    const QString inPath = srcPath.trimmed().isEmpty() ? defaultBackupPath() : srcPath.trimmed();
    if (!QFileInfo::exists(inPath)) {
        if (errorOut)
            *errorOut = QStringLiteral("No backup found at %1").arg(inPath);
        return false;
    }

    const QJsonObject root = readJsonObj(inPath);
    if (root.isEmpty() ||
        (!root.contains(QStringLiteral("config")) &&
         !root.contains(QStringLiteral("seriesMeta")) &&
         !root.contains(QStringLiteral("jsSavedManga")))) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid DuoManga backup JSON format");
        return false;
    }

    const QJsonObject cfgObj = root.value(QStringLiteral("config")).toObject();
    if (!cfgObj.isEmpty()) {
        QMutexLocker lk(&configFileMutex());
        if (!writeJsonObj(configPath(), cfgObj, true)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to restore config.json");
            return false;
        }
    }

    const QJsonObject metaObj = root.value(QStringLiteral("seriesMeta")).toObject();
    if (!metaObj.isEmpty()) {
        QMutexLocker lk(&seriesMetaFileMutex());
        writeJsonObj(seriesMetaPath(), metaObj);
    }

    const QJsonObject healthObj = root.value(QStringLiteral("mangaHealth")).toObject();
    if (!healthObj.isEmpty()) {
        QMutexLocker lk(&healthFileMutex());
        writeJsonObj(mangaHealthPath(), healthObj);
    }

    const QJsonObject jsMangaMap = root.value(QStringLiteral("jsSavedManga")).toObject();
    if (!jsMangaMap.isEmpty()) {
        QMutexLocker lk(&jsMangaFileMutex());
        for (auto it = jsMangaMap.begin(); it != jsMangaMap.end(); ++it) {
            const QJsonObject libObj = it.value().toObject();
            if (!libObj.isEmpty())
                writeJsonObj(jsSavedMangaFile(it.key()), libObj);
        }
    }

    return true;
}

} // namespace duomanga
