#pragma once

#include "calibre_models.h"
#include "duo_sqlite_store.h"

#include <QString>
#include <QVector>

namespace duoread {

class CalibreConfigStore {
public:
    static QString configDir();
    static QString configPath();
    static QString statePath();
    static QString novelHealthPath();
    static QString downloadQueuePath();
    static QString coverCacheDir();
    static QString offlineBooksDir();
    static QString offlineEpubPath(const QString &bookKey);

    // LNReader per-library storage & cache paths
    static QString lnReaderRootDir();
    static QString lnReaderLibraryDir(const QString &libraryId);
    static QString lnReaderPluginFile(const QString &libraryId, const QString &pluginId);
    static QString lnReaderPluginStorageFile(const QString &libraryId, const QString &pluginId);
    static QString lnReaderLibraryNovelsFile(const QString &libraryId);
    static QString lnReaderInstalledPluginsFile(const QString &libraryId);
    static QString lnReaderNovelArchiveDir(const QString &novelKey);
    static QString lnReaderNovelCoverFile(const QString &novelKey);
    static QString lnReaderNovelPackFile(const QString &novelKey);
    static QString lnReaderChapterCacheFile(const QString &novelKey, const QString &chapterPath);
    static QString lnReaderChapterEntryKey(const QString &chapterPath);
    static QString ftsDatabasePath();
    static QString suggestedExportEpubPath(const LnNovel &novel);

    static CalibreConfig loadConfig();
    static bool saveConfig(const CalibreConfig &cfg);
    static void saveConfigAsync(const CalibreConfig &cfg);

    static QVector<CalibreBook> loadOfflineBooks();
    static bool saveOfflineBook(const CalibreBook &book);
    static bool removeOfflineBook(const QString &bookKey);

    static QVector<ReadBookmark> loadBookmarks(const QString &bookKey = {});
    static bool addBookmark(const ReadBookmark &bm);
    static bool removeBookmark(const QString &bookmarkId);
    static int migrateBookBookmarks(const QString &oldBookKey,
                                    const QString &newBookKey,
                                    const QHash<int, int> &chapterIndexMap = {});

    static void saveReadingProgress(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead);
    static void saveReadingProgressAsync(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead);
    static bool loadReadingProgress(const QString &bookKey, int *chapterOut, double *scrollOut, bool *isReadOut);

    // LNReader persistence helpers
    static QVector<LnPluginMeta> loadInstalledPlugins(const QString &libraryId);
    static bool saveInstalledPlugins(const QString &libraryId, const QVector<LnPluginMeta> &plugins);
    static QVector<LnNovel> loadLnNovels(const QString &libraryId);
    static bool saveLnNovel(const LnNovel &novel);
    static void saveLnNovelAsync(const LnNovel &novel);
    static void cancelPendingLnNovelSave(const QString &novelKey);
    static void flushAsyncSaves();
    static bool removeLnNovel(const QString &libraryId, const QString &novelKey);
    static bool hasCachedChapterHtml(const QString &novelKey, const QString &chapterPath);
    static QString loadCachedChapterHtml(const QString &novelKey, const QString &chapterPath);
    static bool saveCachedChapterHtml(const QString &novelKey,
                                      const QString &chapterPath,
                                      const QString &html,
                                      const QString &chapterTitle = {});
    static bool removeCachedChapterHtml(const QString &novelKey, const QString &chapterPath);
    static int migrateLegacyLooseChaptersToPack(const QString &novelKey);
    static int countCachedChaptersForNovel(const QString &novelKey);
    static qint64 cachedBytesForNovel(const QString &novelKey);
    static QString formatByteSize(qint64 bytes);
    static int removeCachedChaptersForNovel(const QString &novelKey);

    // SQLite WAL + FTS5 full-text chapter search index
    static duoshared::DuoSqliteStore &chapterFtsStore();
    static bool indexChapterForSearch(const QString &bookKey,
                                      const QString &chapterKey,
                                      const QString &chapterTitle,
                                      const QString &html);
    static bool isNovelSearchIndexUpToDateFast(const LnNovel &novel);
    static int ensureNovelIndexedForSearch(const LnNovel &novel);
    static QVector<duoshared::FtsSearchHit> searchInsideBook(const QString &bookKey,
                                                             const QString &query,
                                                             int limit = 40);
    static void removeBookFromSearchIndex(const QString &bookKey);
    static QVector<DownloadJob> loadDownloadQueue();
    static bool saveDownloadQueue(const QVector<DownloadJob> &queue);
    static QString cleanScrapedText(const QString &raw);
    static bool saveNovelArchivedCover(const QString &novelKey, const QByteArray &bytes);
    static QByteArray loadNovelArchivedCover(const QString &novelKey);
    static QString readabilityKey(const QString &pluginId, const QString &novelPath);
    static NovelHealthRecord lookupNovelHealth(const QHash<QString, NovelHealthRecord> &map,
                                               const QString &pluginId,
                                               const QString &novelPath,
                                               const QString &legacyNovelKey = {});
    static NovelHealthRecord lookupNovelHealth(const QHash<QString, NovelHealthRecord> &map,
                                               const LnNovel &novel);
    static QHash<QString, NovelHealthRecord> loadNovelHealthMap();
    static bool saveNovelHealthMap(const QHash<QString, NovelHealthRecord> &map);
    static void saveNovelHealthMapAsync(const QHash<QString, NovelHealthRecord> &map);
};

} // namespace duoread
