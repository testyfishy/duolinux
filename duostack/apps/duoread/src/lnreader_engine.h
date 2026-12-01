#pragma once

#include "calibre_models.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QThread>
#include <QVector>

#include <memory>

namespace duoread {

class LnReaderWorker;
struct BatchCoordinator;

// Native C++ / QuickJS-NG LNReader v3 plugin engine.
// Runs interactive plugin JS execution & HTTP requests on a dedicated worker thread,
// AND runs batch chapter downloads on a separate lazy 3-slot parallel worker pool
// so background downloads NEVER block reading, browsing, or queueing additional novels.
class LnReaderEngine : public QObject {
    Q_OBJECT
public:
    explicit LnReaderEngine(QObject *parent = nullptr);
    ~LnReaderEngine() override;

    void setAllowSelfSignedSsl(bool allow);

    void fetchRepository(const QString &libraryId, const QString &repoUrl);
    void installPlugin(const QString &libraryId, const LnPluginMeta &meta);
    void uninstallPlugin(const QString &libraryId, const QString &pluginId);

    void fetchPopularNovels(const QString &libraryId,
                            const QString &pluginId,
                            int pageNo,
                            bool showLatest);
    void globalBrowse(const QString &libraryId,
                      int pageNo,
                      bool showLatest);
    void searchNovels(const QString &libraryId,
                      const QString &pluginId,
                      const QString &query,
                      int pageNo);
    void globalSearch(const QString &libraryId, const QString &query);

    void fetchNovelDetails(const QString &libraryId,
                           const QString &pluginId,
                           const QString &novelPath);
    void fetchChapterContent(const QString &libraryId,
                             const QString &pluginId,
                             const QString &novelKey,
                             const QString &chapterPath,
                             int chapterIndex,
                             const QString &requestTag);
    void prefetchChapter(const QString &libraryId,
                         const QString &pluginId,
                         const QString &novelKey,
                         const QString &chapterPath,
                         int chapterIndex);
    void downloadAllChapters(const QString &libraryId,
                             const QString &pluginId,
                             const QString &novelKey,
                             const QVector<LnChapterItem> &chapters,
                             int maxWorkers = 2);
    void pauseDownload(const QString &novelKey = {});
    void cancelDownload(const QString &novelKey = {});
    void pauseDownloadAll();
    void cancelDownloadAll();
    int activeDownloadSlotCount() const;
    int freeDownloadSlotCount() const;
    int maxDownloadSlotCount() const { return kMaxDownloadSlots; }
    void probeDiscoverNovels(const QString &libraryId, const QVector<LnNovel> &novels);
    void cancelDiscoverProbes();

    // Cross-Source Migration helpers (1-tap search across other installed plugins + fuzzy chapter matching)
    void searchMigrationCandidates(const QString &libraryId,
                                   const QString &excludePluginId,
                                   const QString &titleQuery);
    static double extractChapterNumber(const QString &chapterTitle, double explicitNumber = 0.0);
    static int fuzzyMatchChapterIndex(const QVector<LnChapterItem> &targetChapters,
                                      const LnChapterItem &sourceChapter,
                                      int fallbackIndex);

Q_SIGNALS:
    void repositoryLoaded(const QString &libraryId,
                          const QString &repoUrl,
                          bool ok,
                          const QVector<duoread::LnPluginMeta> &plugins,
                          const QString &error);
    void pluginInstalled(const QString &libraryId,
                         bool ok,
                         const duoread::LnPluginMeta &plugin,
                         const QString &error);
    void pluginUninstalled(const QString &libraryId, const QString &pluginId);

    void novelsListed(const QString &libraryId,
                      const QString &pluginId,
                      const QString &mode,
                      int pageNo,
                      bool ok,
                      const QVector<duoread::LnNovel> &novels,
                      const QString &error);
    void globalBrowseChunk(const QString &libraryId,
                           const QString &pluginId,
                           const QString &pluginName,
                           int pageNo,
                           bool showLatest,
                           const QVector<duoread::LnNovel> &novels);
    void globalBrowseFinished(const QString &libraryId,
                              int pageNo,
                              bool showLatest,
                              int totalNovels,
                              int okSources,
                              int failedSources);
    void globalSearchChunk(const QString &libraryId,
                           const QString &pluginId,
                           const QString &pluginName,
                           const QVector<duoread::LnNovel> &novels);
    void globalSearchFinished(const QString &libraryId, int totalMatches);

    void novelDetailsLoaded(const QString &libraryId,
                            const QString &pluginId,
                            bool ok,
                            const duoread::LnNovel &novel,
                            const QString &error);
    void chapterContentLoaded(const QString &novelKey,
                              int chapterIndex,
                              const QString &chapterPath,
                              const QString &requestTag,
                              bool ok,
                              const QString &html,
                              const QString &error);
    void chapterPrefetched(const QString &novelKey,
                           int chapterIndex,
                           const QString &chapterPath,
                           bool ok,
                           const QString &html);
    void novelDownloadProgress(const QString &novelKey,
                               int doneCount,
                               int totalCount,
                               int skippedCached,
                               int failedCount,
                               int retriesUsed,
                               int activeWorkers,
                               bool throttled,
                               const QString &statusNote);
    void novelDownloadFinished(const QString &novelKey,
                               int okCount,
                               int totalCount,
                               int failedCount,
                               bool cancelled,
                               bool paused,
                               const QString &pauseReason,
                               const QVector<duoread::LnChapterItem> &failedChapters);
    void novelHealthProbed(const QString &novelKey,
                           bool broken,
                           const QString &reason);
    void novelHealthProbeProgress(int doneCount,
                                  int totalCount,
                                  int brokenCount);
    void novelHealthProbeFinished(int checkedCount,
                                  int brokenCount,
                                  bool cancelled);
    void migrationCandidatesLoaded(const QString &libraryId,
                                   const QString &titleQuery,
                                   const QVector<duoread::LnNovel> &candidates);

private:
    static constexpr int kMaxDownloadSlots = 3;
    struct DownloadSlot {
        QThread *thread = nullptr;
        LnReaderWorker *worker = nullptr;
        bool busy = false;
        QString activeNovelKey;
    };

    void ensureDownloadSlot(int idx);

    QThread m_thread;
    LnReaderWorker *m_worker = nullptr;
    bool m_allowSelfSignedSsl = false;
    QVector<DownloadSlot> m_dlSlots;
    QHash<QString, std::shared_ptr<BatchCoordinator>> m_activeBatches;
};

} // namespace duoread
