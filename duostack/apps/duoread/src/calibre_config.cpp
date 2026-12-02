#include "calibre_config.h"
#include "duo_chapter_pack.h"
#include "duo_paths.h"
#include "duo_theme.h"
#include "entity_memory.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <condition_variable>
#include <limits>
#include <memory>
#include <mutex>
#include <thread>

namespace duoread {

namespace {

QString sanitizeKey(const QString &key) {
    QString out;
    out.reserve(key.size());
    for (const QChar c : key) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("item") : out;
}

QJsonObject readJsonFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeJsonFile(const QString &path, const QJsonObject &obj, bool secret = false, bool compact = false) {
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray payload = QJsonDocument(obj).toJson(compact ? QJsonDocument::Compact : QJsonDocument::Indented);
    if (f.write(payload) != payload.size() || !f.commit())
        return false;
    if (secret)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QMutex &chapterPackMutex() {
    static QMutex m;
    return m;
}

struct CachedPackIndex {
    qint64 size = -1;
    qint64 mtimeMs = -1;
    QSet<QString> keys;
};

struct CachedPackReader {
    qint64 size = -1;
    qint64 mtimeMs = -1;
    quint64 lastUseSeq = 0;
    std::shared_ptr<duoshared::DuoZstdPackReader> reader;
};

QHash<QString, CachedPackIndex> &packIndexCacheMap() {
    static QHash<QString, CachedPackIndex> s_map;
    return s_map;
}

QHash<QString, CachedPackReader> &packReaderCacheMap() {
    static QHash<QString, CachedPackReader> s_map;
    return s_map;
}

quint64 &packReaderUseSeq() {
    static quint64 s_seq = 0;
    return s_seq;
}

std::shared_ptr<duoshared::DuoZstdPackReader> cachedPackReaderLocked(const QString &packPath) {
    auto &rcache = packReaderCacheMap();
    const QFileInfo fi(packPath);
    if (!fi.exists() || fi.size() <= 0) {
        rcache.remove(packPath);
        return {};
    }
    const qint64 sz = fi.size();
    const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
    auto it = rcache.find(packPath);
    if (it != rcache.end() && it.value().size == sz && it.value().mtimeMs == mt &&
        it.value().reader && it.value().reader->isOpen()) {
        it.value().lastUseSeq = ++packReaderUseSeq();
        return it.value().reader;
    }

    auto reader = std::make_shared<duoshared::DuoZstdPackReader>();
    if (!reader->open(packPath)) {
        rcache.remove(packPath);
        return {};
    }

    // Keep up to 4 open mmap'd .duopack readers (O(1) chapter lookup across active novels)
    constexpr int kMaxCachedReaders = 4;
    if (rcache.size() >= kMaxCachedReaders && !rcache.contains(packPath)) {
        QString oldestKey;
        quint64 oldestSeq = std::numeric_limits<quint64>::max();
        for (auto oit = rcache.cbegin(); oit != rcache.cend(); ++oit) {
            if (oit.value().lastUseSeq < oldestSeq) {
                oldestSeq = oit.value().lastUseSeq;
                oldestKey = oit.key();
            }
        }
        if (!oldestKey.isEmpty())
            rcache.remove(oldestKey);
    }

    CachedPackReader entry;
    entry.size = sz;
    entry.mtimeMs = mt;
    entry.lastUseSeq = ++packReaderUseSeq();
    entry.reader = reader;
    rcache.insert(packPath, entry);
    return reader;
}

QSet<QString> packEntryKeySetLocked(const QString &packPath) {
    auto &cache = packIndexCacheMap();
    const QFileInfo fi(packPath);
    if (!fi.exists() || fi.size() <= 0) {
        cache.remove(packPath);
        packReaderCacheMap().remove(packPath);
        return {};
    }
    const qint64 sz = fi.size();
    const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
    auto it = cache.find(packPath);
    if (it != cache.end() && it.value().size == sz && it.value().mtimeMs == mt)
        return it.value().keys;

    QSet<QString> keys;
    if (const auto reader = cachedPackReaderLocked(packPath)) {
        const QStringList list = reader->entryKeys();
        keys.reserve(list.size());
        for (const QString &k : list)
            keys.insert(k);
    }
    if (cache.size() > 64)
        cache.clear();
    cache.insert(packPath, CachedPackIndex{sz, mt, keys});
    return keys;
}

void invalidatePackIndexCacheLocked(const QString &packPath) {
    packIndexCacheMap().remove(packPath);
    packReaderCacheMap().remove(packPath);
}

QMutex &configFileMutex() {
    static QMutex m;
    return m;
}

QMutex &novelsFileMutex() {
    static QMutex m;
    return m;
}

QMutex &stateFileMutex() {
    static QMutex m;
    return m;
}

QMutex &healthFileMutex() {
    static QMutex m;
    return m;
}

QMutex &ftsIndexCacheMutex() {
    static QMutex m;
    return m;
}

struct VerifiedFtsIndexSig {
    QString dbPath;
    qint64 packSize = -1;
    qint64 packMtimeMs = -1;
    qint64 dirMtimeMs = -1;
    int chapterListCount = 0;
};

QHash<QString, VerifiedFtsIndexSig> &verifiedFtsIndexCache() {
    static QHash<QString, VerifiedFtsIndexSig> s_cache;
    return s_cache;
}

void invalidateVerifiedFtsIndexCache(const QString &bookKey) {
    if (bookKey.isEmpty())
        return;
    QMutexLocker lk(&ftsIndexCacheMutex());
    verifiedFtsIndexCache().remove(bookKey);
}

struct PendingProgressEntry {
    int chapterIndex = 0;
    double scrollRatio = 0.0;
    bool isRead = false;
};

bool saveConfigDirectLocked(const CalibreConfig &cfg);
bool saveLnNovelDirectLocked(const LnNovel &novel);
void saveReadingProgressBatchDirectLocked(const QHash<QString, PendingProgressEntry> &batch);
bool saveNovelHealthMapDirectLocked(const QHash<QString, NovelHealthRecord> &map);

// Coalescing background writer for non-blocking config, novel metadata, progress & health persistence.
// Keeps UI open/scroll/jump latency at 0 ms while maintaining strict linearizability with
// synchronous loaders/savers and clean exit flush.
class AsyncSaveWorker {
public:
    static AsyncSaveWorker &instance() {
        static AsyncSaveWorker s_worker;
        return s_worker;
    }

    void enqueueConfig(const CalibreConfig &cfg) {
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingConfig = cfg;
        m_hasPendingConfig = true;
        m_cv.notify_one();
    }

    void enqueueNovel(const LnNovel &novel) {
        const QString key = novel.uniqueKey();
        if (key.isEmpty())
            return;
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingNovels.insert(key, novel);
        m_cv.notify_one();
    }

    void enqueueProgress(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead) {
        if (bookKey.isEmpty())
            return;
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingProgress.insert(bookKey, PendingProgressEntry{chapterIndex, scrollRatio, isRead});
        m_cv.notify_one();
    }

    void enqueueHealth(const QHash<QString, NovelHealthRecord> &map) {
        std::unique_lock<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_pendingHealth = map;
        m_hasPendingHealth = true;
        m_cv.notify_one();
    }

    void cancelNovel(const QString &novelKey) {
        if (novelKey.isEmpty())
            return;
        std::unique_lock<std::mutex> lk(m_mu);
        m_pendingNovels.remove(novelKey);
        m_idleCv.wait(lk, [&]() { return !m_writing || m_writingNovelKey != novelKey; });
    }

    void flushConfig() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return !m_hasPendingConfig && !m_writingConfig; });
    }

    void flushNovels() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return m_pendingNovels.isEmpty() && !m_writingNovel; });
    }

    void flushProgress() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return m_pendingProgress.isEmpty() && !m_writingProgress; });
    }

    void flushHealth() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() { return !m_hasPendingHealth && !m_writingHealth; });
    }

    void flushAll() {
        std::unique_lock<std::mutex> lk(m_mu);
        m_idleCv.wait(lk, [&]() {
            return !m_hasPendingConfig && m_pendingNovels.isEmpty() &&
                   m_pendingProgress.isEmpty() && !m_hasPendingHealth && !m_writing;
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
            CalibreConfig cfgCopy;
            bool doNovel = false;
            LnNovel novelCopy;
            QString novelKeyCopy;
            bool doProgress = false;
            QHash<QString, PendingProgressEntry> progressCopy;
            bool doHealth = false;
            QHash<QString, NovelHealthRecord> healthCopy;

            {
                std::unique_lock<std::mutex> lk(m_mu);
                m_cv.wait(lk, [&]() {
                    return m_stopping || m_hasPendingConfig || !m_pendingNovels.isEmpty() ||
                           !m_pendingProgress.isEmpty() || m_hasPendingHealth;
                });
                if (m_hasPendingConfig) {
                    cfgCopy = m_pendingConfig;
                    m_hasPendingConfig = false;
                    m_writing = true;
                    m_writingConfig = true;
                    doConfig = true;
                } else if (!m_pendingProgress.isEmpty()) {
                    progressCopy = std::move(m_pendingProgress);
                    m_pendingProgress.clear();
                    m_writing = true;
                    m_writingProgress = true;
                    doProgress = true;
                } else if (m_hasPendingHealth) {
                    healthCopy = m_pendingHealth;
                    m_hasPendingHealth = false;
                    m_writing = true;
                    m_writingHealth = true;
                    doHealth = true;
                } else if (!m_pendingNovels.isEmpty()) {
                    auto it = m_pendingNovels.begin();
                    novelKeyCopy = it.key();
                    novelCopy = it.value();
                    m_pendingNovels.erase(it);
                    m_writing = true;
                    m_writingNovel = true;
                    m_writingNovelKey = novelKeyCopy;
                    doNovel = true;
                } else if (m_stopping) {
                    return;
                }
            }

            if (doConfig) {
                QMutexLocker flk(&configFileMutex());
                saveConfigDirectLocked(cfgCopy);
            } else if (doProgress) {
                QMutexLocker flk(&stateFileMutex());
                saveReadingProgressBatchDirectLocked(progressCopy);
            } else if (doHealth) {
                QMutexLocker flk(&healthFileMutex());
                saveNovelHealthMapDirectLocked(healthCopy);
            } else if (doNovel) {
                QMutexLocker flk(&novelsFileMutex());
                saveLnNovelDirectLocked(novelCopy);
            }

            {
                std::unique_lock<std::mutex> lk(m_mu);
                m_writing = false;
                m_writingConfig = false;
                m_writingNovel = false;
                m_writingProgress = false;
                m_writingHealth = false;
                m_writingNovelKey.clear();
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
    bool m_writingNovel = false;
    bool m_writingProgress = false;
    bool m_writingHealth = false;
    QString m_writingNovelKey;
    bool m_hasPendingConfig = false;
    CalibreConfig m_pendingConfig;
    QHash<QString, LnNovel> m_pendingNovels;
    QHash<QString, PendingProgressEntry> m_pendingProgress;
    bool m_hasPendingHealth = false;
    QHash<QString, NovelHealthRecord> m_pendingHealth;
};

} // namespace

QString CalibreConfigStore::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duoread"));
}

QString CalibreConfigStore::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString CalibreConfigStore::statePath() {
    return configDir() + QStringLiteral("/reading_state.json");
}

QString CalibreConfigStore::novelHealthPath() {
    return configDir() + QStringLiteral("/novel_health.json");
}

QString CalibreConfigStore::downloadQueuePath() {
    return configDir() + QStringLiteral("/download_queue.json");
}

QString CalibreConfigStore::coverCacheDir() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoread")) + QStringLiteral("/covers");
    QDir().mkpath(d);
    return d;
}

QString CalibreConfigStore::offlineBooksDir() {
    return duoshared::DuoPaths::booksDir();
}

QString CalibreConfigStore::offlineEpubPath(const QString &bookKey) {
    return offlineBooksDir() + QLatin1Char('/') + sanitizeKey(bookKey) + QStringLiteral(".epub");
}

QString CalibreConfigStore::lnReaderRootDir() {
    return duoshared::DuoPaths::novelsDir();
}

QString CalibreConfigStore::lnReaderLibraryDir(const QString &libraryId) {
    const QString d = lnReaderRootDir() + QLatin1Char('/') + sanitizeKey(libraryId);
    QDir().mkpath(d);
    return d;
}

QString CalibreConfigStore::lnReaderPluginFile(const QString &libraryId, const QString &pluginId) {
    const QString d = lnReaderLibraryDir(libraryId) + QStringLiteral("/plugins/") + sanitizeKey(pluginId);
    QDir().mkpath(d);
    return d + QStringLiteral("/index.js");
}

QString CalibreConfigStore::lnReaderPluginStorageFile(const QString &libraryId, const QString &pluginId) {
    const QString d = lnReaderLibraryDir(libraryId) + QStringLiteral("/storage");
    QDir().mkpath(d);
    return d + QLatin1Char('/') + sanitizeKey(pluginId) + QStringLiteral(".json");
}

QString CalibreConfigStore::lnReaderLibraryNovelsFile(const QString &libraryId) {
    return lnReaderLibraryDir(libraryId) + QStringLiteral("/novels.json");
}

QString CalibreConfigStore::lnReaderInstalledPluginsFile(const QString &libraryId) {
    return lnReaderLibraryDir(libraryId) + QStringLiteral("/installed_plugins.json");
}

QString CalibreConfigStore::lnReaderNovelArchiveDir(const QString &novelKey) {
    return lnReaderRootDir() + QStringLiteral("/chapters/") + sanitizeKey(novelKey);
}

QString CalibreConfigStore::lnReaderNovelCoverFile(const QString &novelKey) {
    return lnReaderNovelArchiveDir(novelKey) + QStringLiteral("/cover.bin");
}

QString CalibreConfigStore::lnReaderNovelPackFile(const QString &novelKey) {
    return lnReaderNovelArchiveDir(novelKey) + QStringLiteral("/chapters.duopack");
}

QString CalibreConfigStore::lnReaderChapterEntryKey(const QString &chapterPath) {
    const QByteArray digest = QCryptographicHash::hash(chapterPath.toUtf8(), QCryptographicHash::Sha1).toHex().left(20);
    return QString::fromLatin1(digest);
}

QString CalibreConfigStore::lnReaderChapterCacheFile(const QString &novelKey, const QString &chapterPath) {
    const QString d = lnReaderNovelArchiveDir(novelKey);
    return d + QLatin1Char('/') + lnReaderChapterEntryKey(chapterPath) + QStringLiteral(".html");
}

QString CalibreConfigStore::ftsDatabasePath() {
    const QString d = configDir();
    QDir().mkpath(d);
    return d + QStringLiteral("/chapters_fts.sqlite3");
}

QString CalibreConfigStore::suggestedExportEpubPath(const LnNovel &novel) {
    auto cleanFilename = [](const QString &raw) {
        QString out;
        out.reserve(raw.size());
        for (const QChar c : raw.trimmed()) {
            if (c == QLatin1Char('/') || c == QLatin1Char('\\') || c == QLatin1Char(':') ||
                c == QLatin1Char('*') || c == QLatin1Char('?') || c == QLatin1Char('"') ||
                c == QLatin1Char('<') || c == QLatin1Char('>') || c == QLatin1Char('|')) {
                out.append(QLatin1Char(' '));
            } else if (c.isPrint()) {
                out.append(c);
            }
        }
        return out.simplified().left(88);
    };
    QString base = cleanFilename(novel.displayTitle());
    if (base.isEmpty())
        base = sanitizeKey(novel.uniqueKey());
    const QString src = cleanFilename(novel.pluginName.isEmpty() ? novel.pluginId : novel.pluginName);
    if (!src.isEmpty())
        base += QStringLiteral(" [") + src.left(28) + QLatin1Char(']');
    return offlineBooksDir() + QLatin1Char('/') + base + QStringLiteral(".epub");
}

CalibreConfig CalibreConfigStore::loadConfig() {
    AsyncSaveWorker::instance().flushConfig();
    QMutexLocker lk(&configFileMutex());
    CalibreConfig cfg;
    const QJsonObject obj = readJsonFile(configPath());
    if (obj.isEmpty()) {
        LibraryProfile defLn;
        defLn.id = QStringLiteral("lnreader-default");
        defLn.name = QStringLiteral("Light Novels");
        defLn.type = LibraryType::LnReader;
        cfg.libraries.append(defLn);

        LibraryProfile defLocal;
        defLocal.id = QStringLiteral("local-default");
        defLocal.name = QStringLiteral("Local EPUBs");
        defLocal.type = LibraryType::LocalEpubs;
        defLocal.localDir = offlineBooksDir();
        cfg.libraries.append(defLocal);

        cfg.activeLibraryId = defLn.id;
        return cfg;
    }
    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    cfg.username = obj.value(QStringLiteral("username")).toString();
    cfg.password = obj.value(QStringLiteral("password")).toString();
    cfg.themeMode = duoshared::themeModeKey(duoshared::parseThemeMode(
        obj.value(QStringLiteral("themeMode")).toString(cfg.themeMode)));
    cfg.readerTheme = readerThemeKey(parseReaderTheme(
        obj.value(QStringLiteral("readerTheme")).toString(cfg.readerTheme)));
    cfg.scrollStick = obj.value(QStringLiteral("scrollStick")).toString(cfg.scrollStick);
    cfg.dpadScrollMode = obj.value(QStringLiteral("dpadScrollMode")).toString(cfg.dpadScrollMode);
    cfg.readingViewMode = readingViewModeKey(parseReadingViewMode(
        obj.value(QStringLiteral("readingViewMode")).toString(cfg.readingViewMode)));
    cfg.pageDpadMode = pageDpadModeKey(parsePageDpadMode(
        obj.value(QStringLiteral("pageDpadMode")).toString(cfg.pageDpadMode)));
    cfg.downloadConcurrency = downloadConcurrencyKey(parseDownloadConcurrency(
        obj.value(QStringLiteral("downloadConcurrency")).toString(cfg.downloadConcurrency)));
    cfg.continuousScroll = obj.value(QStringLiteral("continuousScroll")).toBool(true);
    cfg.scrollSpeed = std::clamp(obj.value(QStringLiteral("scrollSpeed")).toInt(cfg.scrollSpeed), 1, 10);
    cfg.stickAcceleration = std::clamp(obj.value(QStringLiteral("stickAcceleration")).toInt(cfg.stickAcceleration), 0, 100);
    cfg.trackpadAccel = std::clamp(obj.value(QStringLiteral("trackpadAccel")).toInt(cfg.trackpadAccel), 0, 100);
    cfg.autoScrollSpeed = std::clamp(obj.value(QStringLiteral("autoScrollSpeed")).toInt(cfg.autoScrollSpeed), 1, 10);
    cfg.fontSizePx = std::clamp(obj.value(QStringLiteral("fontSizePx")).toInt(cfg.fontSizePx), 16, 36);
    cfg.lineHeightPct = std::clamp(obj.value(QStringLiteral("lineHeightPct")).toInt(cfg.lineHeightPct), 125, 200);
    cfg.readerFontFamily = obj.value(QStringLiteral("readerFontFamily")).toString(cfg.readerFontFamily).trimmed().toLower();
    if (cfg.readerFontFamily != QLatin1String("sans") && cfg.readerFontFamily != QLatin1String("mono"))
        cfg.readerFontFamily = QStringLiteral("serif");
    cfg.readerMarginPx = std::clamp(obj.value(QStringLiteral("readerMarginPx")).toInt(cfg.readerMarginPx), 16, 120);
    cfg.readerTextAlign = obj.value(QStringLiteral("readerTextAlign")).toString(cfg.readerTextAlign).trimmed().toLower();
    if (cfg.readerTextAlign != QLatin1String("justify"))
        cfg.readerTextAlign = QStringLiteral("left");
    cfg.readerParagraphSpacing = std::clamp(obj.value(QStringLiteral("readerParagraphSpacing")).toInt(cfg.readerParagraphSpacing), 30, 130);
    cfg.allowSelfSignedSsl = obj.value(QStringLiteral("allowSelfSignedSsl")).toBool(false);
    cfg.mirrorOskToTop = obj.value(QStringLiteral("mirrorOskToTop")).toBool(true);
    cfg.autoSyncReadState = obj.value(QStringLiteral("autoSyncReadState")).toBool(true);
    cfg.autoExportCompletedEpub = obj.value(QStringLiteral("autoExportCompletedEpub")).toBool(true);
    cfg.autoUploadCompletedEpub = obj.value(QStringLiteral("autoUploadCompletedEpub")).toBool(false);
    cfg.uploadCalibreLibraryId = obj.value(QStringLiteral("uploadCalibreLibraryId")).toString();
    cfg.lastBookKey = obj.value(QStringLiteral("lastBookKey")).toString();
    cfg.libraryViewMode = obj.value(QStringLiteral("libraryViewMode")).toString(cfg.libraryViewMode).trimmed().toLower();
    if (cfg.libraryViewMode != QLatin1String("cards") &&
        cfg.libraryViewMode != QLatin1String("compact") &&
        cfg.libraryViewMode != QLatin1String("list")) {
        cfg.libraryViewMode = QStringLiteral("list");
    }
    cfg.trackpadOnLeft = obj.value(QStringLiteral("trackpadOnLeft")).toBool(false);
    cfg.autoDimDeck = obj.value(QStringLiteral("autoDimDeck")).toBool(false);
    if (obj.contains(QStringLiteral("customTags")) && obj.value(QStringLiteral("customTags")).isArray()) {
        QStringList loadedTags;
        for (const QJsonValue &tv : obj.value(QStringLiteral("customTags")).toArray()) {
            const QString t = tv.toString().trimmed();
            if (!t.isEmpty() && !loadedTags.contains(t, Qt::CaseInsensitive))
                loadedTags.append(t);
        }
        cfg.customTags = loadedTags.isEmpty() ? CalibreConfig::defaultCustomTags() : loadedTags;
    }
    cfg.activeLibraryId = obj.value(QStringLiteral("activeLibraryId")).toString();

    const QJsonArray libsArr = obj.value(QStringLiteral("libraries")).toArray();
    for (const QJsonValue &lv : libsArr) {
        const QJsonObject lo = lv.toObject();
        LibraryProfile p;
        p.id = lo.value(QStringLiteral("id")).toString();
        p.name = lo.value(QStringLiteral("name")).toString();
        p.type = parseLibraryType(lo.value(QStringLiteral("type")).toString());
        p.serverUrl = lo.value(QStringLiteral("serverUrl")).toString();
        p.username = lo.value(QStringLiteral("username")).toString();
        p.password = lo.value(QStringLiteral("password")).toString();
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

    // Seamless upgrade for legacy single-server Calibre-Web configs (and DuoSetup)
    if (cfg.libraries.isEmpty() && !cfg.serverUrl.trimmed().isEmpty()) {
        LibraryProfile defCal;
        defCal.id = QStringLiteral("calibre-default");
        defCal.name = QStringLiteral("Calibre-Web");
        defCal.type = LibraryType::CalibreOpds;
        defCal.serverUrl = cfg.serverUrl;
        defCal.username = cfg.username;
        defCal.password = cfg.password;
        defCal.allowSelfSignedSsl = cfg.allowSelfSignedSsl;
        cfg.libraries.append(defCal);
        if (cfg.activeLibraryId.isEmpty())
            cfg.activeLibraryId = defCal.id;
    }

    // Predetermined built-in libraries on fresh launch: DuoRead goes straight to Library
    // without blocking behind a Calibre server setup page (Calibre can be added anytime in Settings -> Libraries).
    if (cfg.libraries.isEmpty()) {
        LibraryProfile defLn;
        defLn.id = QStringLiteral("lnreader-default");
        defLn.name = QStringLiteral("Light Novels");
        defLn.type = LibraryType::LnReader;
        cfg.libraries.append(defLn);

        LibraryProfile defLocal;
        defLocal.id = QStringLiteral("local-default");
        defLocal.name = QStringLiteral("Local EPUBs");
        defLocal.type = LibraryType::LocalEpubs;
        defLocal.localDir = offlineBooksDir();
        cfg.libraries.append(defLocal);

        cfg.activeLibraryId = defLn.id;
    }

    if (cfg.activeLibraryId.isEmpty() && !cfg.libraries.isEmpty())
        cfg.activeLibraryId = cfg.libraries.first().id;

    // Keep top-level legacy serverUrl synced with active (or first) Calibre library
    if (cfg.serverUrl.trimmed().isEmpty()) {
        for (const auto &lib : cfg.libraries) {
            if (lib.type == LibraryType::CalibreOpds && !lib.serverUrl.trimmed().isEmpty()) {
                cfg.serverUrl = lib.serverUrl;
                cfg.username = lib.username;
                cfg.password = lib.password;
                cfg.allowSelfSignedSsl = lib.allowSelfSignedSsl;
                break;
            }
        }
    }

    return cfg;
}

namespace {

bool saveConfigDirectLocked(const CalibreConfig &cfg) {
    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("username"), cfg.username);
    obj.insert(QStringLiteral("password"), cfg.password);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("readerTheme"), cfg.readerTheme);
    obj.insert(QStringLiteral("scrollStick"), cfg.scrollStick);
    obj.insert(QStringLiteral("dpadScrollMode"), cfg.dpadScrollMode);
    obj.insert(QStringLiteral("readingViewMode"), cfg.readingViewMode);
    obj.insert(QStringLiteral("pageDpadMode"), cfg.pageDpadMode);
    obj.insert(QStringLiteral("downloadConcurrency"), cfg.downloadConcurrency);
    obj.insert(QStringLiteral("continuousScroll"), cfg.continuousScroll);
    obj.insert(QStringLiteral("scrollSpeed"), cfg.scrollSpeed);
    obj.insert(QStringLiteral("stickAcceleration"), cfg.stickAcceleration);
    obj.insert(QStringLiteral("trackpadAccel"), cfg.trackpadAccel);
    obj.insert(QStringLiteral("autoScrollSpeed"), cfg.autoScrollSpeed);
    obj.insert(QStringLiteral("fontSizePx"), cfg.fontSizePx);
    obj.insert(QStringLiteral("lineHeightPct"), cfg.lineHeightPct);
    obj.insert(QStringLiteral("readerFontFamily"), cfg.readerFontFamily);
    obj.insert(QStringLiteral("readerMarginPx"), cfg.readerMarginPx);
    obj.insert(QStringLiteral("readerTextAlign"), cfg.readerTextAlign);
    obj.insert(QStringLiteral("readerParagraphSpacing"), cfg.readerParagraphSpacing);
    obj.insert(QStringLiteral("allowSelfSignedSsl"), cfg.allowSelfSignedSsl);
    obj.insert(QStringLiteral("mirrorOskToTop"), cfg.mirrorOskToTop);
    obj.insert(QStringLiteral("autoSyncReadState"), cfg.autoSyncReadState);
    obj.insert(QStringLiteral("autoExportCompletedEpub"), cfg.autoExportCompletedEpub);
    obj.insert(QStringLiteral("autoUploadCompletedEpub"), cfg.autoUploadCompletedEpub);
    obj.insert(QStringLiteral("uploadCalibreLibraryId"), cfg.uploadCalibreLibraryId);
    obj.insert(QStringLiteral("lastBookKey"), cfg.lastBookKey);
    obj.insert(QStringLiteral("libraryViewMode"), cfg.libraryViewMode);
    obj.insert(QStringLiteral("trackpadOnLeft"), cfg.trackpadOnLeft);
    obj.insert(QStringLiteral("autoDimDeck"), cfg.autoDimDeck);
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
        lo.insert(QStringLiteral("type"), libraryTypeKey(p.type));
        if (p.type == LibraryType::CalibreOpds) {
            lo.insert(QStringLiteral("serverUrl"), p.serverUrl);
            lo.insert(QStringLiteral("username"), p.username);
            lo.insert(QStringLiteral("password"), p.password);
            lo.insert(QStringLiteral("allowSelfSignedSsl"), p.allowSelfSignedSsl);
        } else if (p.type == LibraryType::LnReader) {
            QJsonArray repos;
            for (const QString &u : p.repoUrls)
                repos.append(u);
            lo.insert(QStringLiteral("repoUrls"), repos);
            lo.insert(QStringLiteral("preferredLang"), p.preferredLang);
        } else if (p.type == LibraryType::LocalEpubs) {
            lo.insert(QStringLiteral("localDir"), p.localDir);
        }
        libsArr.append(lo);
    }
    obj.insert(QStringLiteral("libraries"), libsArr);
    return writeJsonFile(CalibreConfigStore::configPath(), obj, true);
}

} // namespace

bool CalibreConfigStore::saveConfig(const CalibreConfig &cfg) {
    AsyncSaveWorker::instance().flushConfig();
    QMutexLocker lk(&configFileMutex());
    return saveConfigDirectLocked(cfg);
}

void CalibreConfigStore::saveConfigAsync(const CalibreConfig &cfg) {
    AsyncSaveWorker::instance().enqueueConfig(cfg);
}

QVector<CalibreBook> CalibreConfigStore::loadOfflineBooks() {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QVector<CalibreBook> out;
    const QJsonObject root = readJsonFile(statePath());
    const QJsonArray arr = root.value(QStringLiteral("offlineBooks")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        CalibreBook b;
        b.id = o.value(QStringLiteral("id")).toString();
        b.calibreId = o.value(QStringLiteral("calibreId")).toString();
        b.title = o.value(QStringLiteral("title")).toString();
        b.author = o.value(QStringLiteral("author")).toString();
        b.summary = o.value(QStringLiteral("summary")).toString();
        b.coverUrl = o.value(QStringLiteral("coverUrl")).toString();
        b.downloadUrl = o.value(QStringLiteral("downloadUrl")).toString();
        b.offlineEpubPath = o.value(QStringLiteral("offlineEpubPath")).toString();
        b.isRead = o.value(QStringLiteral("isRead")).toBool(false);
        b.lastChapter = o.value(QStringLiteral("lastChapter")).toInt(0);
        b.lastScrollRatio = o.value(QStringLiteral("lastScrollRatio")).toDouble(0.0);
        b.isDownloadedOffline = !b.offlineEpubPath.isEmpty() && QFileInfo::exists(b.offlineEpubPath);
        if (b.isDownloadedOffline)
            out.append(b);
    }
    return out;
}

bool CalibreConfigStore::saveOfflineBook(const CalibreBook &book) {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("offlineBooks")).toArray();
    QJsonArray next;
    const QString targetKey = book.uniqueKey();
    for (const QJsonValue &v : existing) {
        const QJsonObject o = v.toObject();
        CalibreBook cur;
        cur.id = o.value(QStringLiteral("id")).toString();
        cur.calibreId = o.value(QStringLiteral("calibreId")).toString();
        cur.title = o.value(QStringLiteral("title")).toString();
        cur.offlineEpubPath = o.value(QStringLiteral("offlineEpubPath")).toString();
        if (cur.uniqueKey() != targetKey)
            next.append(o);
    }
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), book.id);
    obj.insert(QStringLiteral("calibreId"), book.calibreId);
    obj.insert(QStringLiteral("title"), book.title);
    obj.insert(QStringLiteral("author"), book.author);
    obj.insert(QStringLiteral("summary"), book.summary);
    obj.insert(QStringLiteral("coverUrl"), book.coverUrl);
    obj.insert(QStringLiteral("downloadUrl"), book.downloadUrl);
    obj.insert(QStringLiteral("offlineEpubPath"), book.offlineEpubPath);
    obj.insert(QStringLiteral("isRead"), book.isRead);
    obj.insert(QStringLiteral("lastChapter"), book.lastChapter);
    obj.insert(QStringLiteral("lastScrollRatio"), book.lastScrollRatio);
    next.append(obj);
    root.insert(QStringLiteral("offlineBooks"), next);
    return writeJsonFile(statePath(), root);
}

bool CalibreConfigStore::removeOfflineBook(const QString &bookKey) {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("offlineBooks")).toArray();
    QJsonArray next;
    for (const QJsonValue &v : existing) {
        const QJsonObject o = v.toObject();
        CalibreBook cur;
        cur.id = o.value(QStringLiteral("id")).toString();
        cur.calibreId = o.value(QStringLiteral("calibreId")).toString();
        cur.title = o.value(QStringLiteral("title")).toString();
        cur.offlineEpubPath = o.value(QStringLiteral("offlineEpubPath")).toString();
        if (cur.uniqueKey() == bookKey) {
            const QString epub = o.value(QStringLiteral("offlineEpubPath")).toString();
            if (!epub.isEmpty())
                QFile::remove(epub);
        } else {
            next.append(o);
        }
    }
    root.insert(QStringLiteral("offlineBooks"), next);
    return writeJsonFile(statePath(), root);
}

QVector<ReadBookmark> CalibreConfigStore::loadBookmarks(const QString &bookKey) {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QVector<ReadBookmark> out;
    const QJsonObject root = readJsonFile(statePath());
    const QJsonArray arr = root.value(QStringLiteral("bookmarks")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        ReadBookmark bm;
        bm.id = o.value(QStringLiteral("id")).toString();
        bm.bookKey = o.value(QStringLiteral("bookKey")).toString();
        bm.chapterIndex = o.value(QStringLiteral("chapterIndex")).toInt(0);
        bm.chapterTitle = o.value(QStringLiteral("chapterTitle")).toString();
        bm.scrollRatio = o.value(QStringLiteral("scrollRatio")).toDouble(0.0);
        bm.note = o.value(QStringLiteral("note")).toString();
        bm.createdEpochMs = static_cast<qint64>(o.value(QStringLiteral("createdEpochMs")).toDouble(0));
        if (bookKey.isEmpty() || bm.bookKey == bookKey)
            out.append(bm);
    }
    return out;
}

bool CalibreConfigStore::addBookmark(const ReadBookmark &bm) {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QJsonObject root = readJsonFile(statePath());
    QJsonArray arr = root.value(QStringLiteral("bookmarks")).toArray();
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), bm.id);
    obj.insert(QStringLiteral("bookKey"), bm.bookKey);
    obj.insert(QStringLiteral("chapterIndex"), bm.chapterIndex);
    obj.insert(QStringLiteral("chapterTitle"), bm.chapterTitle);
    obj.insert(QStringLiteral("scrollRatio"), bm.scrollRatio);
    obj.insert(QStringLiteral("note"), bm.note);
    obj.insert(QStringLiteral("createdEpochMs"), static_cast<double>(bm.createdEpochMs));
    arr.append(obj);
    root.insert(QStringLiteral("bookmarks"), arr);
    return writeJsonFile(statePath(), root);
}

bool CalibreConfigStore::removeBookmark(const QString &bookmarkId) {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("bookmarks")).toArray();
    QJsonArray next;
    for (const QJsonValue &v : existing) {
        if (v.toObject().value(QStringLiteral("id")).toString() != bookmarkId)
            next.append(v);
    }
    root.insert(QStringLiteral("bookmarks"), next);
    return writeJsonFile(statePath(), root);
}

int CalibreConfigStore::migrateBookBookmarks(const QString &oldBookKey,
                                             const QString &newBookKey,
                                             const QHash<int, int> &chapterIndexMap) {
    if (oldBookKey.isEmpty() || newBookKey.isEmpty() || oldBookKey == newBookKey)
        return 0;
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("bookmarks")).toArray();
    QJsonArray next;
    int migrated = 0;
    for (const QJsonValue &v : existing) {
        QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("bookKey")).toString() == oldBookKey) {
            o.insert(QStringLiteral("bookKey"), newBookKey);
            const int oldIdx = o.value(QStringLiteral("chapterIndex")).toInt(0);
            if (chapterIndexMap.contains(oldIdx))
                o.insert(QStringLiteral("chapterIndex"), chapterIndexMap.value(oldIdx));
            ++migrated;
        }
        next.append(o);
    }
    if (migrated > 0) {
        root.insert(QStringLiteral("bookmarks"), next);
        writeJsonFile(statePath(), root);
    }
    return migrated;
}

namespace {

void saveReadingProgressBatchDirectLocked(const QHash<QString, PendingProgressEntry> &batch) {
    if (batch.isEmpty())
        return;
    QJsonObject root = readJsonFile(CalibreConfigStore::statePath());
    QJsonObject progMap = root.value(QStringLiteral("progress")).toObject();
    for (auto it = batch.cbegin(); it != batch.cend(); ++it) {
        QJsonObject item;
        item.insert(QStringLiteral("chapter"), it.value().chapterIndex);
        item.insert(QStringLiteral("scrollRatio"), it.value().scrollRatio);
        item.insert(QStringLiteral("isRead"), it.value().isRead);
        progMap.insert(it.key(), item);
    }
    root.insert(QStringLiteral("progress"), progMap);
    writeJsonFile(CalibreConfigStore::statePath(), root);
}

} // namespace

void CalibreConfigStore::saveReadingProgress(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead) {
    if (bookKey.isEmpty())
        return;
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    QHash<QString, PendingProgressEntry> single;
    single.insert(bookKey, PendingProgressEntry{chapterIndex, scrollRatio, isRead});
    saveReadingProgressBatchDirectLocked(single);
}

void CalibreConfigStore::saveReadingProgressAsync(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead) {
    if (bookKey.isEmpty())
        return;
    AsyncSaveWorker::instance().enqueueProgress(bookKey, chapterIndex, scrollRatio, isRead);
}

bool CalibreConfigStore::loadReadingProgress(const QString &bookKey, int *chapterOut, double *scrollOut, bool *isReadOut) {
    AsyncSaveWorker::instance().flushProgress();
    QMutexLocker lk(&stateFileMutex());
    const QJsonObject root = readJsonFile(statePath());
    const QJsonObject progMap = root.value(QStringLiteral("progress")).toObject();
    if (!progMap.contains(bookKey))
        return false;
    const QJsonObject item = progMap.value(bookKey).toObject();
    if (chapterOut)
        *chapterOut = item.value(QStringLiteral("chapter")).toInt(0);
    if (scrollOut)
        *scrollOut = item.value(QStringLiteral("scrollRatio")).toDouble(0.0);
    if (isReadOut)
        *isReadOut = item.value(QStringLiteral("isRead")).toBool(false);
    return true;
}

// ---------------------------------------------------------------------------
// LNReader Persistence Helpers
// ---------------------------------------------------------------------------

QVector<LnPluginMeta> CalibreConfigStore::loadInstalledPlugins(const QString &libraryId) {
    QVector<LnPluginMeta> out;
    const QJsonObject root = readJsonFile(lnReaderInstalledPluginsFile(libraryId));
    for (const QJsonValue &v : root.value(QStringLiteral("plugins")).toArray()) {
        const QJsonObject o = v.toObject();
        LnPluginMeta p;
        p.id = o.value(QStringLiteral("id")).toString();
        p.name = o.value(QStringLiteral("name")).toString();
        p.site = o.value(QStringLiteral("site")).toString();
        p.lang = o.value(QStringLiteral("lang")).toString();
        p.version = o.value(QStringLiteral("version")).toString();
        p.url = o.value(QStringLiteral("url")).toString();
        p.iconUrl = o.value(QStringLiteral("iconUrl")).toString();
        p.customJs = o.value(QStringLiteral("customJs")).toString();
        p.customCss = o.value(QStringLiteral("customCss")).toString();
        p.repoUrl = o.value(QStringLiteral("repoUrl")).toString();
        p.localPath = lnReaderPluginFile(libraryId, p.id);
        p.installed = !p.id.isEmpty() && QFileInfo::exists(p.localPath);
        if (p.installed)
            out.append(p);
    }
    return out;
}

bool CalibreConfigStore::saveInstalledPlugins(const QString &libraryId, const QVector<LnPluginMeta> &plugins) {
    QJsonArray arr;
    for (const auto &p : plugins) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), p.id);
        o.insert(QStringLiteral("name"), p.name);
        o.insert(QStringLiteral("site"), p.site);
        o.insert(QStringLiteral("lang"), p.lang);
        o.insert(QStringLiteral("version"), p.version);
        o.insert(QStringLiteral("url"), p.url);
        o.insert(QStringLiteral("iconUrl"), p.iconUrl);
        o.insert(QStringLiteral("customJs"), p.customJs);
        o.insert(QStringLiteral("customCss"), p.customCss);
        o.insert(QStringLiteral("repoUrl"), p.repoUrl);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("plugins"), arr);
    return writeJsonFile(lnReaderInstalledPluginsFile(libraryId), root);
}

QString CalibreConfigStore::cleanScrapedText(const QString &raw) {
    if (raw.isEmpty())
        return {};
    QString s = raw;
    s.remove(QChar(0x200B));
    s.remove(QChar(0xFEFF));
    s = s.simplified();
    s.replace(QStringLiteral(" ,"), QStringLiteral(","));
    s.replace(QStringLiteral(" ;"), QStringLiteral(";"));
    s.replace(QStringLiteral(" :"), QStringLiteral(":"));
    return s;
}

QVector<LnNovel> CalibreConfigStore::loadLnNovels(const QString &libraryId) {
    AsyncSaveWorker::instance().flushNovels();
    QMutexLocker lk(&novelsFileMutex());
    QVector<LnNovel> out;
    const QJsonObject root = readJsonFile(lnReaderLibraryNovelsFile(libraryId));
    for (const QJsonValue &v : root.value(QStringLiteral("novels")).toArray()) {
        const QJsonObject o = v.toObject();
        LnNovel n;
        n.libraryId = libraryId;
        n.pluginId = o.value(QStringLiteral("pluginId")).toString();
        n.pluginName = cleanScrapedText(o.value(QStringLiteral("pluginName")).toString());
        n.path = o.value(QStringLiteral("path")).toString();
        n.name = cleanScrapedText(o.value(QStringLiteral("name")).toString());
        n.cover = o.value(QStringLiteral("cover")).toString();
        n.summary = cleanScrapedText(o.value(QStringLiteral("summary")).toString());
        n.author = cleanScrapedText(o.value(QStringLiteral("author")).toString());
        n.artist = cleanScrapedText(o.value(QStringLiteral("artist")).toString());
        n.status = cleanScrapedText(o.value(QStringLiteral("status")).toString());
        n.genres = cleanScrapedText(o.value(QStringLiteral("genres")).toString());
        n.totalPages = o.value(QStringLiteral("totalPages")).toInt(0);
        n.inLibrary = o.value(QStringLiteral("inLibrary")).toBool(true);
        n.favorite = o.value(QStringLiteral("favorite")).toBool(false);
        n.lastChapter = o.value(QStringLiteral("lastChapter")).toInt(0);
        n.lastScrollRatio = o.value(QStringLiteral("lastScrollRatio")).toDouble(0.0);
        n.lastReadEpochMs = static_cast<qint64>(o.value(QStringLiteral("lastReadEpochMs")).toDouble(0));
        n.downloadedAtEpochMs = static_cast<qint64>(o.value(QStringLiteral("downloadedAtEpochMs")).toDouble(0));
        n.exportedEpubPath = o.value(QStringLiteral("exportedEpubPath")).toString();
        n.uploadedCalibreLibraryId = o.value(QStringLiteral("uploadedCalibreLibraryId")).toString();
        n.uploadedCalibreBookId = o.value(QStringLiteral("uploadedCalibreBookId")).toString();
        n.uploadedAtEpochMs = static_cast<qint64>(o.value(QStringLiteral("uploadedAtEpochMs")).toDouble(0));
        for (const QJsonValue &tv : o.value(QStringLiteral("tags")).toArray()) {
            const QString t = tv.toString().trimmed();
            if (!t.isEmpty() && !n.hasTag(t))
                n.tags.append(t);
        }
        const QJsonObject tsObj = o.value(QStringLiteral("tagTimestamps")).toObject();
        for (auto it = tsObj.begin(); it != tsObj.end(); ++it) {
            const qint64 ms = static_cast<qint64>(it.value().toDouble(0));
            if (ms > 0)
                n.tagTimestamps.insert(it.key(), ms);
        }
        if (n.favorite && !n.hasTag(QStringLiteral("Favorite")))
            n.tags.prepend(QStringLiteral("Favorite"));
        const QString nKey = n.uniqueKey();
        // Fast single directory/pack index read (auto-migrating any legacy loose .html files to Zstd .duopack!)
        QSet<QString> cachedEntryKeys;
        {
            const QDir chDir(lnReaderNovelArchiveDir(nKey));
            if (chDir.exists()) {
                const QFileInfoList looseHtml = chDir.entryInfoList({QStringLiteral("*.html")}, QDir::Files);
                if (!looseHtml.isEmpty())
                    migrateLegacyLooseChaptersToPack(nKey);
                {
                    QMutexLocker lk(&chapterPackMutex());
                    cachedEntryKeys = packEntryKeySetLocked(lnReaderNovelPackFile(nKey));
                }
                for (const QFileInfo &fi : chDir.entryInfoList({QStringLiteral("*.html")}, QDir::Files)) {
                    if (fi.size() > 0)
                        cachedEntryKeys.insert(fi.completeBaseName());
                }
            }
        }
        for (const QJsonValue &cv : o.value(QStringLiteral("chapters")).toArray()) {
            const QJsonObject co = cv.toObject();
            LnChapterItem ch;
            ch.name = cleanScrapedText(co.value(QStringLiteral("name")).toString());
            ch.path = co.value(QStringLiteral("path")).toString();
            ch.releaseTime = cleanScrapedText(co.value(QStringLiteral("releaseTime")).toString());
            ch.chapterNumber = co.value(QStringLiteral("chapterNumber")).toDouble(0.0);
            ch.page = co.value(QStringLiteral("page")).toString();
            ch.read = co.value(QStringLiteral("read")).toBool(false);
            if (!cachedEntryKeys.isEmpty() && !ch.path.isEmpty()) {
                ch.downloaded = cachedEntryKeys.contains(lnReaderChapterEntryKey(ch.path));
            } else {
                ch.downloaded = false;
            }
            if (!ch.path.isEmpty())
                n.chapters.append(ch);
        }
        if (!n.pluginId.isEmpty() && !n.path.isEmpty())
            out.append(n);
    }
    return out;
}

namespace {

QJsonObject serializeLnNovelObj(const LnNovel &n) {
    QJsonObject o;
    o.insert(QStringLiteral("pluginId"), n.pluginId);
    o.insert(QStringLiteral("pluginName"), n.pluginName);
    o.insert(QStringLiteral("path"), n.path);
    o.insert(QStringLiteral("name"), n.name);
    o.insert(QStringLiteral("cover"), n.cover);
    o.insert(QStringLiteral("summary"), n.summary);
    o.insert(QStringLiteral("author"), n.author);
    o.insert(QStringLiteral("artist"), n.artist);
    o.insert(QStringLiteral("status"), n.status);
    o.insert(QStringLiteral("genres"), n.genres);
    o.insert(QStringLiteral("totalPages"), n.totalPages);
    o.insert(QStringLiteral("inLibrary"), n.inLibrary);
    o.insert(QStringLiteral("favorite"), n.favorite);
    o.insert(QStringLiteral("lastChapter"), n.lastChapter);
    o.insert(QStringLiteral("lastScrollRatio"), n.lastScrollRatio);
    o.insert(QStringLiteral("lastReadEpochMs"), static_cast<double>(n.lastReadEpochMs));
    o.insert(QStringLiteral("downloadedAtEpochMs"), static_cast<double>(n.downloadedAtEpochMs));
    o.insert(QStringLiteral("exportedEpubPath"), n.exportedEpubPath);
    o.insert(QStringLiteral("uploadedCalibreLibraryId"), n.uploadedCalibreLibraryId);
    o.insert(QStringLiteral("uploadedCalibreBookId"), n.uploadedCalibreBookId);
    o.insert(QStringLiteral("uploadedAtEpochMs"), static_cast<double>(n.uploadedAtEpochMs));
    QJsonArray tagsArr;
    for (const QString &t : n.tags) {
        if (!t.trimmed().isEmpty())
            tagsArr.append(t.trimmed());
    }
    o.insert(QStringLiteral("tags"), tagsArr);
    QJsonObject tsObj;
    for (auto it = n.tagTimestamps.cbegin(); it != n.tagTimestamps.cend(); ++it) {
        if (it.value() > 0)
            tsObj.insert(it.key(), static_cast<double>(it.value()));
    }
    o.insert(QStringLiteral("tagTimestamps"), tsObj);
    QJsonArray chs;
    for (const auto &ch : n.chapters) {
        QJsonObject co;
        co.insert(QStringLiteral("name"), ch.name);
        co.insert(QStringLiteral("path"), ch.path);
        co.insert(QStringLiteral("releaseTime"), ch.releaseTime);
        co.insert(QStringLiteral("chapterNumber"), ch.chapterNumber);
        co.insert(QStringLiteral("page"), ch.page);
        co.insert(QStringLiteral("read"), ch.read);
        chs.append(co);
    }
    o.insert(QStringLiteral("chapters"), chs);
    return o;
}

bool saveLnNovelDirectLocked(const LnNovel &novel) {
    if (novel.libraryId.isEmpty() || novel.pluginId.isEmpty() || novel.path.isEmpty())
        return false;
    // Patch ONLY the matching novel entry in the raw JSON array without calling loadLnNovels()
    // (which would deserialize all other novels, scan chapter directories & SHA-1 hash 13,000+ chapters).
    const QString filePath = CalibreConfigStore::lnReaderLibraryNovelsFile(novel.libraryId);
    const QJsonObject existingRoot = readJsonFile(filePath);
    const QJsonArray existingArr = existingRoot.value(QStringLiteral("novels")).toArray();

    QJsonArray nextArr;
    bool replaced = false;
    for (const QJsonValue &v : existingArr) {
        const QJsonObject o = v.toObject();
        const QString pid = o.value(QStringLiteral("pluginId")).toString();
        const QString pth = o.value(QStringLiteral("path")).toString();
        if (pid.isEmpty() || pth.isEmpty())
            continue;
        if (pid == novel.pluginId && pth == novel.path) {
            if (!replaced) {
                nextArr.append(serializeLnNovelObj(novel));
                replaced = true;
            }
        } else {
            nextArr.append(v);
        }
    }
    if (!replaced)
        nextArr.append(serializeLnNovelObj(novel));

    QJsonObject root;
    root.insert(QStringLiteral("novels"), nextArr);
    return writeJsonFile(filePath, root, false, true);
}

} // namespace

bool CalibreConfigStore::saveLnNovel(const LnNovel &novel) {
    if (novel.libraryId.isEmpty() || novel.pluginId.isEmpty() || novel.path.isEmpty())
        return false;
    AsyncSaveWorker::instance().cancelNovel(novel.uniqueKey());
    AsyncSaveWorker::instance().flushNovels();
    QMutexLocker lk(&novelsFileMutex());
    return saveLnNovelDirectLocked(novel);
}

void CalibreConfigStore::saveLnNovelAsync(const LnNovel &novel) {
    if (novel.libraryId.isEmpty() || novel.pluginId.isEmpty() || novel.path.isEmpty())
        return;
    AsyncSaveWorker::instance().enqueueNovel(novel);
}

void CalibreConfigStore::cancelPendingLnNovelSave(const QString &novelKey) {
    AsyncSaveWorker::instance().cancelNovel(novelKey);
}

void CalibreConfigStore::flushAsyncSaves() {
    AsyncSaveWorker::instance().flushAll();
}

bool CalibreConfigStore::removeLnNovel(const QString &libraryId, const QString &novelKey) {
    AsyncSaveWorker::instance().cancelNovel(novelKey);
    AsyncSaveWorker::instance().flushNovels();
    QMutexLocker lk(&novelsFileMutex());
    const QString filePath = lnReaderLibraryNovelsFile(libraryId);
    const QJsonObject existingRoot = readJsonFile(filePath);
    const QJsonArray existingArr = existingRoot.value(QStringLiteral("novels")).toArray();

    QJsonArray nextArr;
    for (const QJsonValue &v : existingArr) {
        const QJsonObject o = v.toObject();
        LnNovel probe;
        probe.pluginId = o.value(QStringLiteral("pluginId")).toString();
        probe.path = o.value(QStringLiteral("path")).toString();
        if (probe.pluginId.isEmpty() || probe.path.isEmpty())
            continue;
        if (probe.uniqueKey() == novelKey)
            continue;
        nextArr.append(v);
    }
    QJsonObject root;
    root.insert(QStringLiteral("novels"), nextArr);
    return writeJsonFile(filePath, root, false, true);
}

bool CalibreConfigStore::hasCachedChapterHtml(const QString &novelKey, const QString &chapterPath) {
    if (novelKey.isEmpty() || chapterPath.isEmpty())
        return false;
    const QString entryKey = lnReaderChapterEntryKey(chapterPath);
    const QString packPath = lnReaderNovelPackFile(novelKey);
    {
        QMutexLocker lk(&chapterPackMutex());
        if (const auto reader = cachedPackReaderLocked(packPath)) {
            if (reader->contains(entryKey))
                return true;
        }
    }
    const QString path = lnReaderChapterCacheFile(novelKey, chapterPath);
    return QFileInfo::exists(path) && QFileInfo(path).size() > 0;
}

QString CalibreConfigStore::loadCachedChapterHtml(const QString &novelKey, const QString &chapterPath) {
    if (novelKey.isEmpty() || chapterPath.isEmpty())
        return {};
    const QString entryKey = lnReaderChapterEntryKey(chapterPath);
    const QString packPath = lnReaderNovelPackFile(novelKey);
    {
        QMutexLocker lk(&chapterPackMutex());
        if (const auto reader = cachedPackReaderLocked(packPath)) {
            bool found = false;
            const QByteArray blob = reader->readEntry(entryKey, &found);
            if (found && !blob.isEmpty())
                return QString::fromUtf8(blob);
        }
    }
    // Transparent read fallback to legacy loose .html file
    QFile f(lnReaderChapterCacheFile(novelKey, chapterPath));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

bool CalibreConfigStore::saveCachedChapterHtml(const QString &novelKey,
                                               const QString &chapterPath,
                                               const QString &html,
                                               const QString &chapterTitle) {
    if (novelKey.isEmpty() || chapterPath.isEmpty())
        return false;
    const QString archiveDir = lnReaderNovelArchiveDir(novelKey);
    QDir().mkpath(archiveDir);
    const QString packPath = lnReaderNovelPackFile(novelKey);
    const QString entryKey = lnReaderChapterEntryKey(chapterPath);
    const QByteArray bytes = html.toUtf8();

    bool saved = false;
    {
        QMutexLocker lk(&chapterPackMutex());
        invalidatePackIndexCacheLocked(packPath);
        QVector<duoshared::PackEntry> updates;
        updates.append(duoshared::PackEntry{entryKey, bytes});
        saved = duoshared::DuoChapterPack::upsertZstdPackEntries(packPath, updates, 3);
        invalidatePackIndexCacheLocked(packPath);
    }
    if (saved) {
        // Remove any legacy loose .html copy so flash footprint shrinks immediately
        const QString legacyPath = lnReaderChapterCacheFile(novelKey, chapterPath);
        if (QFile::exists(legacyPath))
            QFile::remove(legacyPath);
    } else {
        // Fallback if pack write fails for any reason
        const QString path = lnReaderChapterCacheFile(novelKey, chapterPath);
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly))
            return false;
        saved = (f.write(bytes) == bytes.size() && f.commit());
    }
    if (saved) {
        invalidateVerifiedFtsIndexCache(novelKey);
        indexChapterForSearch(novelKey, chapterPath, chapterTitle, html);
    }
    return saved;
}

bool CalibreConfigStore::removeCachedChapterHtml(const QString &novelKey, const QString &chapterPath) {
    if (novelKey.isEmpty() || chapterPath.isEmpty())
        return false;
    bool removedAny = false;
    const QString entryKey = lnReaderChapterEntryKey(chapterPath);
    const QString packPath = lnReaderNovelPackFile(novelKey);
    {
        QMutexLocker lk(&chapterPackMutex());
        if (QFileInfo::exists(packPath)) {
            duoshared::DuoZstdPackReader reader;
            if (reader.open(packPath) && reader.contains(entryKey)) {
                QVector<duoshared::PackEntry> remaining;
                const QStringList keys = reader.entryKeys();
                remaining.reserve(std::max(0, static_cast<int>(keys.size()) - 1));
                for (const QString &k : keys) {
                    if (k == entryKey)
                        continue;
                    bool ok = false;
                    const QByteArray data = reader.readEntry(k, &ok);
                    if (ok)
                        remaining.append(duoshared::PackEntry{k, data});
                }
                reader.close();
                invalidatePackIndexCacheLocked(packPath);
                if (remaining.isEmpty()) {
                    removedAny = QFile::remove(packPath) || removedAny;
                } else {
                    removedAny = duoshared::DuoChapterPack::writeZstdPack(packPath, remaining, 3) || removedAny;
                }
                invalidatePackIndexCacheLocked(packPath);
            }
        }
    }
    const QString legacyPath = lnReaderChapterCacheFile(novelKey, chapterPath);
    if (QFile::exists(legacyPath) && QFile::remove(legacyPath))
        removedAny = true;

    invalidateVerifiedFtsIndexCache(novelKey);
    auto &fts = chapterFtsStore();
    if (fts.isOpen())
        fts.removeChapter(novelKey, chapterPath);
    return removedAny;
}

int CalibreConfigStore::migrateLegacyLooseChaptersToPack(const QString &novelKey) {
    if (novelKey.isEmpty())
        return 0;
    const QDir dir(lnReaderNovelArchiveDir(novelKey));
    if (!dir.exists())
        return 0;
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.html")}, QDir::Files);
    if (files.isEmpty())
        return 0;

    QVector<duoshared::PackEntry> entries;
    entries.reserve(files.size());
    QStringList migratedPaths;
    migratedPaths.reserve(files.size());
    for (const QFileInfo &fi : files) {
        if (fi.size() <= 0)
            continue;
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray blob = f.readAll();
        if (blob.isEmpty())
            continue;
        entries.append(duoshared::PackEntry{fi.completeBaseName(), blob});
        migratedPaths.append(fi.absoluteFilePath());
    }
    if (entries.isEmpty())
        return 0;

    const QString packPath = lnReaderNovelPackFile(novelKey);
    bool ok = false;
    {
        QMutexLocker lk(&chapterPackMutex());
        invalidatePackIndexCacheLocked(packPath);
        ok = duoshared::DuoChapterPack::upsertZstdPackEntries(packPath, entries, 3);
        invalidatePackIndexCacheLocked(packPath);
    }
    if (!ok)
        return 0;

    int removed = 0;
    for (const QString &p : migratedPaths) {
        if (QFile::remove(p))
            ++removed;
    }
    return removed;
}

int CalibreConfigStore::countCachedChaptersForNovel(const QString &novelKey) {
    if (novelKey.isEmpty())
        return 0;
    QSet<QString> keys;
    {
        QMutexLocker lk(&chapterPackMutex());
        keys = packEntryKeySetLocked(lnReaderNovelPackFile(novelKey));
    }
    const QDir dir(lnReaderNovelArchiveDir(novelKey));
    if (dir.exists()) {
        for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.html")}, QDir::Files)) {
            if (fi.size() > 0)
                keys.insert(fi.completeBaseName());
        }
    }
    return keys.size();
}

qint64 CalibreConfigStore::cachedBytesForNovel(const QString &novelKey) {
    if (novelKey.isEmpty())
        return 0;
    qint64 total = 0;
    const QFileInfo packFi(lnReaderNovelPackFile(novelKey));
    if (packFi.exists() && packFi.size() > 0)
        total += packFi.size();
    const QDir dir(lnReaderNovelArchiveDir(novelKey));
    if (dir.exists()) {
        for (const QFileInfo &fi : dir.entryInfoList({QStringLiteral("*.html")}, QDir::Files)) {
            if (fi.size() > 0)
                total += fi.size();
        }
    }
    return total;
}

QString CalibreConfigStore::formatByteSize(qint64 bytes) {
    if (bytes <= 0)
        return QStringLiteral("0 B");
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QStringLiteral("%1 KB").arg(QString::number(static_cast<double>(bytes) / 1024.0, 'f', bytes < 10240 ? 1 : 0));
    return QStringLiteral("%1 MB").arg(QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1));
}

int CalibreConfigStore::removeCachedChaptersForNovel(const QString &novelKey) {
    if (novelKey.isEmpty())
        return 0;
    int removed = 0;
    const QString packPath = lnReaderNovelPackFile(novelKey);
    {
        QMutexLocker lk(&chapterPackMutex());
        if (QFileInfo::exists(packPath)) {
            removed += packEntryKeySetLocked(packPath).size();
            invalidatePackIndexCacheLocked(packPath);
            QFile::remove(packPath);
            invalidatePackIndexCacheLocked(packPath);
        }
    }
    const QDir dir(lnReaderNovelArchiveDir(novelKey));
    if (dir.exists()) {
        const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.html")}, QDir::Files);
        for (const auto &fi : files) {
            if (QFile::remove(fi.absoluteFilePath()))
                ++removed;
        }
    }
    removeBookFromSearchIndex(novelKey);
    return removed;
}

duoshared::DuoSqliteStore &CalibreConfigStore::chapterFtsStore() {
    static QMutex s_initMutex;
    static duoshared::DuoSqliteStore s_store;
    QMutexLocker lk(&s_initMutex);
    const QString desiredPath = ftsDatabasePath();
    if (!s_store.isOpen() || s_store.dbPath() != desiredPath) {
        if (s_store.isOpen())
            s_store.close();
        if (duoshared::DuoSqliteStore::isAvailable())
            s_store.open(desiredPath);
    }
    return s_store;
}

bool CalibreConfigStore::indexChapterForSearch(const QString &bookKey,
                                               const QString &chapterKey,
                                               const QString &chapterTitle,
                                               const QString &html) {
    if (bookKey.isEmpty() || chapterKey.isEmpty() || html.isEmpty())
        return false;
    auto &store = chapterFtsStore();
    if (!store.isOpen())
        return false;
    const QString plain = EntityMemoryEngine::htmlToPlainText(html);
    if (plain.isEmpty())
        return false;
    invalidateVerifiedFtsIndexCache(bookKey);
    return store.indexChapterText(bookKey, chapterKey, chapterTitle, plain);
}

namespace {

VerifiedFtsIndexSig currentNovelIndexSig(const QString &bookKey, int chapterListCount, const QString &dbPath) {
    VerifiedFtsIndexSig sig;
    sig.dbPath = dbPath;
    sig.chapterListCount = chapterListCount;
    const QFileInfo packFi(CalibreConfigStore::lnReaderNovelPackFile(bookKey));
    if (packFi.exists()) {
        sig.packSize = packFi.size();
        sig.packMtimeMs = packFi.lastModified().toMSecsSinceEpoch();
    }
    const QFileInfo dirFi(CalibreConfigStore::lnReaderNovelArchiveDir(bookKey));
    if (dirFi.exists())
        sig.dirMtimeMs = dirFi.lastModified().toMSecsSinceEpoch();
    return sig;
}

bool sigEquals(const VerifiedFtsIndexSig &a, const VerifiedFtsIndexSig &b) {
    return a.dbPath == b.dbPath &&
           a.packSize == b.packSize &&
           a.packMtimeMs == b.packMtimeMs &&
           a.dirMtimeMs == b.dirMtimeMs &&
           a.chapterListCount == b.chapterListCount;
}

QString sigToKvString(const VerifiedFtsIndexSig &sig) {
    return QStringLiteral("%1:%2:%3:%4")
        .arg(sig.packSize)
        .arg(sig.packMtimeMs)
        .arg(sig.dirMtimeMs)
        .arg(sig.chapterListCount);
}

QString ftsVerifiedKvKey(const QString &bookKey) {
    return QStringLiteral("fts_verified_sig:") + bookKey;
}

} // namespace

bool CalibreConfigStore::isNovelSearchIndexUpToDateFast(const LnNovel &novel) {
    const QString bookKey = novel.uniqueKey();
    if (bookKey.isEmpty() || novel.chapters.isEmpty())
        return true;
    auto &store = chapterFtsStore();
    if (!store.isOpen())
        return true;

    const VerifiedFtsIndexSig sig = currentNovelIndexSig(bookKey, static_cast<int>(novel.chapters.size()), store.dbPath());
    {
        QMutexLocker lk(&ftsIndexCacheMutex());
        const auto it = verifiedFtsIndexCache().constFind(bookKey);
        if (it != verifiedFtsIndexCache().cend() && sigEquals(it.value(), sig))
            return true;
    }

    // Persistent O(1) cold-start check via duo_kv inside chapters_fts.sqlite3 (~0.1 ms):
    // Handles novels where a few chapters failed/had empty HTML so indexedCount < packKeys.size().
    const QString kvSig = store.getValue(ftsVerifiedKvKey(bookKey));
    if (!kvSig.isEmpty() && kvSig == sigToKvString(sig)) {
        QMutexLocker lk(&ftsIndexCacheMutex());
        verifiedFtsIndexCache().insert(bookKey, sig);
        return true;
    }

    // Cold-start O(1) verification (no 3,500x SQLite queries!):
    // If there are loose legacy .html files, background indexer should migrate + index them.
    const QDir chDir(lnReaderNovelArchiveDir(bookKey));
    if (chDir.exists() && !chDir.entryList({QStringLiteral("*.html")}, QDir::Files).isEmpty())
        return false;

    QSet<QString> packKeys;
    {
        QMutexLocker lk(&chapterPackMutex());
        packKeys = packEntryKeySetLocked(lnReaderNovelPackFile(bookKey));
    }
    if (packKeys.isEmpty()) {
        QMutexLocker lk(&ftsIndexCacheMutex());
        verifiedFtsIndexCache().insert(bookKey, sig);
        return true;
    }

    const int indexedCount = store.chapterCount(bookKey);
    if (indexedCount < packKeys.size())
        return false;

    // Spot-check first and last cached chapters in O(log N) to confirm key alignment,
    // or verify exact set for small novels (<= 64 chapters).
    if (novel.chapters.size() <= 64) {
        const QSet<QString> indexedKeys = store.indexedChapterKeys(bookKey);
        for (const auto &ch : novel.chapters) {
            if (!ch.path.isEmpty() && packKeys.contains(lnReaderChapterEntryKey(ch.path)) &&
                !indexedKeys.contains(ch.path)) {
                return false;
            }
        }
    } else {
        QString firstCachedPath;
        QString lastCachedPath;
        for (const auto &ch : novel.chapters) {
            if (!ch.path.isEmpty() && packKeys.contains(lnReaderChapterEntryKey(ch.path))) {
                firstCachedPath = ch.path;
                break;
            }
        }
        for (int i = static_cast<int>(novel.chapters.size()) - 1; i >= 0; --i) {
            const auto &ch = novel.chapters.at(i);
            if (!ch.path.isEmpty() && packKeys.contains(lnReaderChapterEntryKey(ch.path))) {
                lastCachedPath = ch.path;
                break;
            }
        }
        if ((!firstCachedPath.isEmpty() && !store.hasChapter(bookKey, firstCachedPath)) ||
            (!lastCachedPath.isEmpty() && lastCachedPath != firstCachedPath && !store.hasChapter(bookKey, lastCachedPath))) {
            return false;
        }
    }

    {
        QMutexLocker lk(&ftsIndexCacheMutex());
        verifiedFtsIndexCache().insert(bookKey, sig);
    }
    return true;
}

int CalibreConfigStore::ensureNovelIndexedForSearch(const LnNovel &novel) {
    const QString bookKey = novel.uniqueKey();
    if (bookKey.isEmpty() || novel.chapters.isEmpty())
        return 0;
    if (isNovelSearchIndexUpToDateFast(novel))
        return 0;

    migrateLegacyLooseChaptersToPack(bookKey);
    auto &store = chapterFtsStore();
    if (!store.isOpen())
        return 0;

    // Collect cached entry keys in ONE O(1) pack index read + ONE single SQLite query
    // (replaces 3,500+ individual hasChapter() / stat() round-trips!).
    QSet<QString> cachedEntryKeys;
    {
        QMutexLocker lk(&chapterPackMutex());
        cachedEntryKeys = packEntryKeySetLocked(lnReaderNovelPackFile(bookKey));
    }
    const QDir chDir(lnReaderNovelArchiveDir(bookKey));
    if (chDir.exists()) {
        for (const QFileInfo &fi : chDir.entryInfoList({QStringLiteral("*.html")}, QDir::Files)) {
            if (fi.size() > 0)
                cachedEntryKeys.insert(fi.completeBaseName());
        }
    }

    QVector<int> missingIndices;
    if (!cachedEntryKeys.isEmpty()) {
        const QSet<QString> indexedKeys = store.indexedChapterKeys(bookKey);
        missingIndices.reserve(std::max(0, static_cast<int>(cachedEntryKeys.size() - indexedKeys.size())));
        for (int i = 0; i < novel.chapters.size(); ++i) {
            const auto &ch = novel.chapters.at(i);
            if (ch.path.isEmpty())
                continue;
            if (!cachedEntryKeys.contains(lnReaderChapterEntryKey(ch.path)))
                continue;
            if (!indexedKeys.contains(ch.path))
                missingIndices.append(i);
        }
    }

    int indexed = 0;
    if (!missingIndices.isEmpty()) {
        store.beginTransaction();
        for (int idx : missingIndices) {
            const auto &ch = novel.chapters.at(idx);
            const QString html = loadCachedChapterHtml(bookKey, ch.path);
            if (html.isEmpty())
                continue;
            const QString title = ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(idx + 1) : ch.name;
            const QString plain = EntityMemoryEngine::htmlToPlainText(html);
            if (!plain.isEmpty() && store.indexChapterText(bookKey, ch.path, title, plain))
                ++indexed;
        }
        store.commit();
    }

    const VerifiedFtsIndexSig sig = currentNovelIndexSig(bookKey, static_cast<int>(novel.chapters.size()), store.dbPath());
    store.setValue(ftsVerifiedKvKey(bookKey), sigToKvString(sig));
    {
        QMutexLocker lk(&ftsIndexCacheMutex());
        verifiedFtsIndexCache().insert(bookKey, sig);
    }
    return indexed;
}

QVector<duoshared::FtsSearchHit> CalibreConfigStore::searchInsideBook(const QString &bookKey,
                                                                      const QString &query,
                                                                      int limit) {
    if (bookKey.isEmpty() || query.trimmed().isEmpty())
        return {};
    auto &store = chapterFtsStore();
    if (!store.isOpen())
        return {};
    return store.searchBook(bookKey, query, limit);
}

void CalibreConfigStore::removeBookFromSearchIndex(const QString &bookKey) {
    if (bookKey.isEmpty())
        return;
    invalidateVerifiedFtsIndexCache(bookKey);
    auto &store = chapterFtsStore();
    if (store.isOpen()) {
        store.removeBook(bookKey);
        store.removeValue(ftsVerifiedKvKey(bookKey));
    }
}

QVector<DownloadJob> CalibreConfigStore::loadDownloadQueue() {
    QVector<DownloadJob> out;
    const QJsonObject root = readJsonFile(downloadQueuePath());
    for (const QJsonValue &v : root.value(QStringLiteral("jobs")).toArray()) {
        const QJsonObject o = v.toObject();
        DownloadJob j;
        j.novelKey = o.value(QStringLiteral("novelKey")).toString();
        j.libraryId = o.value(QStringLiteral("libraryId")).toString();
        j.pluginId = o.value(QStringLiteral("pluginId")).toString();
        j.title = o.value(QStringLiteral("title")).toString();
        j.doneCount = o.value(QStringLiteral("doneCount")).toInt(0);
        j.totalCount = o.value(QStringLiteral("totalCount")).toInt(0);
        j.failedCount = o.value(QStringLiteral("failedCount")).toInt(0);
        j.retriesUsed = o.value(QStringLiteral("retriesUsed")).toInt(0);
        j.status = o.value(QStringLiteral("status")).toString(QStringLiteral("Paused"));
        j.lastNote = o.value(QStringLiteral("lastNote")).toString();
        j.updatedAtMs = static_cast<qint64>(o.value(QStringLiteral("updatedAtMs")).toDouble(0));
        auto readChArr = [](const QJsonArray &arr) -> QVector<LnChapterItem> {
            QVector<LnChapterItem> chs;
            chs.reserve(arr.size());
            for (const QJsonValue &cv : arr) {
                const QJsonObject co = cv.toObject();
                LnChapterItem ch;
                ch.name = co.value(QStringLiteral("name")).toString();
                ch.path = co.value(QStringLiteral("path")).toString();
                ch.releaseTime = co.value(QStringLiteral("releaseTime")).toString();
                ch.chapterNumber = co.value(QStringLiteral("chapterNumber")).toDouble(0.0);
                ch.page = co.value(QStringLiteral("page")).toString();
                if (!ch.path.isEmpty())
                    chs.append(ch);
            }
            return chs;
        };
        j.chapters = readChArr(o.value(QStringLiteral("chapters")).toArray());
        j.failedChapters = readChArr(o.value(QStringLiteral("failedChapters")).toArray());
        if (j.totalCount <= 0)
            j.totalCount = j.chapters.size();
        if (!j.novelKey.isEmpty() && !j.pluginId.isEmpty() && !j.chapters.isEmpty())
            out.append(j);
    }
    return out;
}

bool CalibreConfigStore::saveDownloadQueue(const QVector<DownloadJob> &queue) {
    QJsonArray arr;
    auto writeChArr = [](const QVector<LnChapterItem> &chs) -> QJsonArray {
        QJsonArray ca;
        for (const auto &ch : chs) {
            QJsonObject co;
            co.insert(QStringLiteral("name"), ch.name);
            co.insert(QStringLiteral("path"), ch.path);
            if (!ch.releaseTime.isEmpty()) co.insert(QStringLiteral("releaseTime"), ch.releaseTime);
            if (ch.chapterNumber != 0.0) co.insert(QStringLiteral("chapterNumber"), ch.chapterNumber);
            if (!ch.page.isEmpty()) co.insert(QStringLiteral("page"), ch.page);
            ca.append(co);
        }
        return ca;
    };
    for (const auto &j : queue) {
        if (j.novelKey.isEmpty() || j.chapters.isEmpty())
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("novelKey"), j.novelKey);
        o.insert(QStringLiteral("libraryId"), j.libraryId);
        o.insert(QStringLiteral("pluginId"), j.pluginId);
        o.insert(QStringLiteral("title"), j.title);
        o.insert(QStringLiteral("doneCount"), j.doneCount);
        o.insert(QStringLiteral("totalCount"), j.totalCount);
        o.insert(QStringLiteral("failedCount"), j.failedCount);
        o.insert(QStringLiteral("retriesUsed"), j.retriesUsed);
        o.insert(QStringLiteral("status"), j.status);
        o.insert(QStringLiteral("lastNote"), j.lastNote);
        o.insert(QStringLiteral("updatedAtMs"), static_cast<double>(j.updatedAtMs));
        o.insert(QStringLiteral("chapters"), writeChArr(j.chapters));
        if (!j.failedChapters.isEmpty())
            o.insert(QStringLiteral("failedChapters"), writeChArr(j.failedChapters));
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("jobs"), arr);
    return writeJsonFile(downloadQueuePath(), root);
}

bool CalibreConfigStore::saveNovelArchivedCover(const QString &novelKey, const QByteArray &bytes) {
    if (novelKey.isEmpty() || bytes.isEmpty())
        return false;
    const QString p = lnReaderNovelCoverFile(novelKey);
    QDir().mkpath(QFileInfo(p).absolutePath());
    QSaveFile f(p);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    return f.write(bytes) == bytes.size() && f.commit();
}

QByteArray CalibreConfigStore::loadNovelArchivedCover(const QString &novelKey) {
    if (novelKey.isEmpty())
        return {};
    QFile f(lnReaderNovelCoverFile(novelKey));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
}

QString CalibreConfigStore::readabilityKey(const QString &pluginId, const QString &novelPath) {
    return normalizedNovelIdentityKey(pluginId, novelPath);
}

NovelHealthRecord CalibreConfigStore::lookupNovelHealth(const QHash<QString, NovelHealthRecord> &map,
                                                        const QString &pluginId,
                                                        const QString &novelPath,
                                                        const QString &legacyNovelKey) {
    const QString rk = readabilityKey(pluginId, novelPath);
    if (!rk.isEmpty()) {
        const auto it = map.constFind(rk);
        if (it != map.cend())
            return it.value();
    }
    if (!legacyNovelKey.isEmpty()) {
        const auto it = map.constFind(legacyNovelKey);
        if (it != map.cend())
            return it.value();
    }
    if (!pluginId.isEmpty() && !novelPath.isEmpty()) {
        LnNovel probe;
        probe.pluginId = pluginId;
        probe.path = novelPath;
        const QString uk = probe.uniqueKey();
        if (!uk.isEmpty() && uk != legacyNovelKey) {
            const auto it = map.constFind(uk);
            if (it != map.cend())
                return it.value();
        }
    }
    return {};
}

NovelHealthRecord CalibreConfigStore::lookupNovelHealth(const QHash<QString, NovelHealthRecord> &map,
                                                        const LnNovel &novel) {
    return lookupNovelHealth(map, novel.pluginId, novel.path, novel.uniqueKey());
}

namespace {

bool saveNovelHealthMapDirectLocked(const QHash<QString, NovelHealthRecord> &map) {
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
    root.insert(QStringLiteral("novels"), items);
    return writeJsonFile(CalibreConfigStore::novelHealthPath(), root);
}

} // namespace

QHash<QString, NovelHealthRecord> CalibreConfigStore::loadNovelHealthMap() {
    AsyncSaveWorker::instance().flushHealth();
    QMutexLocker lk(&healthFileMutex());
    QHash<QString, NovelHealthRecord> out;
    const QJsonObject root = readJsonFile(novelHealthPath());
    const QJsonObject items = root.value(QStringLiteral("novels")).toObject();
    for (auto it = items.begin(); it != items.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        NovelHealthRecord rec;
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

bool CalibreConfigStore::saveNovelHealthMap(const QHash<QString, NovelHealthRecord> &map) {
    AsyncSaveWorker::instance().flushHealth();
    QMutexLocker lk(&healthFileMutex());
    return saveNovelHealthMapDirectLocked(map);
}

void CalibreConfigStore::saveNovelHealthMapAsync(const QHash<QString, NovelHealthRecord> &map) {
    AsyncSaveWorker::instance().enqueueHealth(map);
}

} // namespace duoread
