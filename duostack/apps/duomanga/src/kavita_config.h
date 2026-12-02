#pragma once

#include "kavita_models.h"

#include <QHash>
#include <QPair>
#include <QString>
#include <QVector>

namespace duomanga {

class KavitaConfigStore {
public:
    static QString configDir();
    static QString configPath();
    static QString mangaHealthPath();
    static QString seriesMetaPath();
    static QString defaultBackupPath();
    static QString coverCacheDir();
    static QString offlineRootDir();
    static QString offlineDbPath();
    static QString chapterOfflineDir(const QString &offlineKey);
    static QString chapterCbzPath(const QString &offlineKey);
    static QString offlinePagePath(const QString &offlineDir, int pageIdx);

    // Mangayomi JS plugin per-library storage paths
    static QString jsPluginsRootDir();
    static QString jsLibraryDir(const QString &libraryId);
    static QString jsPluginFile(const QString &libraryId, const QString &extId);
    static QString jsPluginPrefsFile(const QString &libraryId, const QString &extId);
    static QString jsInstalledPluginsFile(const QString &libraryId);
    static QString jsSavedMangaFile(const QString &libraryId);

    // Config persistence (synchronous + coalescing async background writer)
    static KavitaConfig load();
    static bool save(const KavitaConfig &cfg);
    static void saveAsync(const KavitaConfig &cfg);
    static void saveConfigAsync(const KavitaConfig &cfg);
    static void flushAsyncSaves();

    // Offline chapters & storage
    static QVector<KavitaChapter> loadOfflineChapters();
    static bool saveOfflineChapter(const KavitaChapter &chapter);
    static bool removeOfflineChapter(const QString &offlineKey);
    static QPair<int, qint64> offlineStorageForSeries(const QString &seriesTitle);
    static int removeOfflineChaptersForSeries(const QString &seriesTitle);
    static QString formatByteSize(qint64 bytes);

    // Mangayomi JS plugin persistence
    static QVector<MangaExtensionMeta> loadInstalledJsPlugins(const QString &libraryId);
    static bool saveInstalledJsPlugins(const QString &libraryId, const QVector<MangaExtensionMeta> &plugins);
    static QVector<KavitaSeries> loadSavedJsManga(const QString &libraryId);
    static bool saveJsManga(const QString &libraryId, const KavitaSeries &series);
    static void saveJsMangaAsync(const QString &libraryId, const KavitaSeries &series);
    static void cancelPendingJsMangaSave(const QString &libraryId, const QString &extKey);
    static bool removeJsManga(const QString &libraryId, const QString &extKey);

    // Persistent Readability Health Store (manga_health.json)
    static QString readabilityKey(const QString &sourceId, const QString &pathOrUrl);
    static QString readabilityKey(const KavitaSeries &series);
    static MangaHealthRecord lookupMangaHealth(const QHash<QString, MangaHealthRecord> &map,
                                               const QString &sourceId,
                                               const QString &pathOrUrl,
                                               const QString &legacyKey = {});
    static MangaHealthRecord lookupMangaHealth(const QHash<QString, MangaHealthRecord> &map,
                                               const KavitaSeries &series);
    static QHash<QString, MangaHealthRecord> loadMangaHealthMap();
    static bool saveMangaHealthMap(const QHash<QString, MangaHealthRecord> &map);
    static void saveMangaHealthMapAsync(const QHash<QString, MangaHealthRecord> &map);

    // Per-Series Metadata Store (series_meta.json: favorites, tags, tagTimestamps, history)
    static QHash<QString, SeriesUserMeta> loadSeriesMetaMap();
    static bool saveSeriesMetaMap(const QHash<QString, SeriesUserMeta> &map);
    static void saveSeriesMetaMapAsync(const QHash<QString, SeriesUserMeta> &map);
    static void upsertSeriesMetaAsync(const QString &seriesKey, const SeriesUserMeta &meta);
    static void applySeriesMeta(KavitaSeries &series, const QHash<QString, SeriesUserMeta> &map);
    static SeriesUserMeta extractSeriesMeta(const KavitaSeries &series);

    // Local CBZ / ZIP Library Scanner
    static QVector<KavitaSeries> scanLocalCbzLibrary(const QString &dirPath = {},
                                                     const QString &libraryId = {});

    // Backup & Sync JSON export / restore helpers
    static bool exportBackupJson(const QString &destPath = {}, QString *errorOut = nullptr);
    static bool importBackupJson(const QString &srcPath = {}, QString *errorOut = nullptr);
};

} // namespace duomanga
