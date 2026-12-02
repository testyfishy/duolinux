#pragma once

#include "kavita_models.h"

#include <QCache>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace duomanga {

class KavitaClient : public QObject {
    Q_OBJECT
public:
    explicit KavitaClient(QObject *parent = nullptr);
    ~KavitaClient() override;

    void setConfig(const KavitaConfig &cfg);
    const KavitaConfig &config() const { return m_cfg; }
    void setAllowSelfSignedSsl(bool allow);
    bool allowSelfSignedSsl() const { return m_allowSelfSignedSsl; }

    static QString normalizeUrl(const QString &raw);
    QString seriesCoverUrl(int seriesId) const;
    QString readerPageUrl(const KavitaChapter &ch, int pageIndex) const;

    void pingServer(const QString &rawUrl, bool opdsMode);
    void login(const QString &rawUrl, const QString &username, const QString &password);
    void fetchLibraries();
    void fetchOnDeck();
    void fetchLibrarySeries(int libraryId);
    void searchSeries(const QString &query);
    void fetchSeriesVolumes(int seriesId, const QString &seriesTitle = {}, int seriesFormat = 0);
    void fetchOpdsCatalog(const QString &feedUrl);

    void fetchChapterInfo(int chapterId);
    void fetchChapterProgress(int chapterId);
    void saveChapterProgress(const KavitaChapter &ch, int pageNum); // 1-indexed pageNum (1..pages)
    void syncPendingOfflineProgress();

    // Off-thread QImageReader::setScaledSize() DCT cover decoder (240x340 max, zero main-thread hitch!)
    void requestCover(const QString &cacheKey, const QString &url, const QMap<QString, QString> &extraHeaders = {});
    void requestPageImage(const KavitaChapter &ch, int pageIndex);
    void clearCaches();

    // Multi-chapter resilient anti-block parallel download queue (Safe 1x / Smart 2x / Fast 3x)
    void downloadChapterOffline(const KavitaChapter &chapter);
    void setDownloadConcurrency(DownloadConcurrencyMode mode);
    DownloadConcurrencyMode downloadConcurrency() const { return m_dlConcurrency; }
    void pauseDownloads();
    void resumeDownloads();
    bool isDownloadsPaused() const { return m_dlPaused; }
    void cancelDownload(const QString &chapterKey);
    void cancelAllDownloads();
    void retryFailedDownloads();
    QVector<MangaDownloadJob> downloadQueue() const { return m_dlQueue; }
    int pendingDownloadCount() const;
    bool isChapterQueuedOrActive(const QString &chapterKey) const;
    void refreshOfflineIndex();
    int offlineCountForSeries(const QString &seriesTitle) const;
    qint64 offlineBytesForSeries(const QString &seriesTitle) const;
    bool isChapterOffline(const QString &chapterKey) const;
    QVector<KavitaChapter> offlineChaptersSnapshot() const;

Q_SIGNALS:
    void serverPinged(bool ok, const QString &normalizedUrl, const QString &message);
    void authenticated(bool ok, const QString &username, const QString &token, const QString &apiKey, const QString &error);
    void librariesLoaded(bool ok, const QVector<duomanga::KavitaLibrary> &libraries, const QString &error);
    void onDeckLoaded(bool ok, const QVector<duomanga::KavitaSeries> &series, const QString &error);
    void librarySeriesLoaded(int libraryId, bool ok, const QVector<duomanga::KavitaSeries> &series, const QString &error);
    void searchResultsLoaded(bool ok, const QVector<duomanga::KavitaSeries> &series, const QString &error);
    void seriesVolumesLoaded(int seriesId, bool ok, const QVector<duomanga::KavitaVolume> &volumes, const QString &error);
    void opdsCatalogLoaded(const QString &feedTitle, bool ok, const QVector<duomanga::KavitaSeries> &entries, const QString &error);
    void chapterInfoLoaded(int chapterId, bool ok, int pages, int seriesFormat, const QString &error);
    void chapterProgressLoaded(int chapterId, int pageNum);
    void coverReady(const QString &cacheKey, const QPixmap &pixmap);
    void pageReady(const QString &chapterKey, int pageIndex, const QPixmap &pixmap, bool ok, const QString &error);
    void pageDecodedReady(const QString &chapterKey, int pageIndex, const duomanga::DecodedMangaPage &page, bool ok, const QString &error);
    void offlineDownloadProgress(const QString &chapterKey, int donePages, int totalPages);
    void offlineDownloadFinished(const QString &chapterKey, bool ok, const QString &error);
    void downloadQueueChanged();

private:
    QNetworkAccessManager *m_nam = nullptr;
    KavitaConfig m_cfg;
    bool m_allowSelfSignedSsl = false;
    QSet<QString> m_inflightCovers;
    QSet<QString> m_inflightPages;
    QCache<QString, DecodedMangaPage> m_pageCache;
    QHash<QString, KavitaChapter> m_offlineByKey;
    QHash<QString, int> m_offlineCountBySeries;
    QHash<QString, qint64> m_offlineBytesBySeries;

    // Resilient multi-chapter parallel page download queue state
    QVector<MangaDownloadJob> m_dlQueue;
    DownloadConcurrencyMode m_dlConcurrency = DownloadConcurrencyMode::Smart2x;
    bool m_dlPaused = false;
    int m_activeJobIdx = -1;
    int m_nextPageToDispatch = 0;
    int m_activePageWorkers = 0;
    bool m_jobThrottledTo1x = false;
    QSet<QNetworkReply *> m_activeDlReplies;
    QHash<int, int> m_pageRetries;
    QSet<int> m_donePagesSet;
    bool m_jobFailedAny = false;
    QString m_jobFirstError;

    QNetworkRequest makeRequest(const QString &url, bool withAuth = true, bool jsonBody = false) const;
    QNetworkRequest makePageRequest(const KavitaChapter &ch, int pageIndex) const;
    void pingCandidates(const QStringList &candidates, int index, bool opdsMode, const QString &firstError);
    void fetchOnDeckPage(int pageNumber, QVector<KavitaSeries> acc);
    void fetchLibrarySeriesPage(int libraryId, int pageNumber, QVector<KavitaSeries> acc);
    void fetchOpdsCatalogPage(const QString &feedUrl, int depth, QString firstTitle, QVector<KavitaSeries> acc);
    QVector<KavitaSeries> parseSeriesArray(const QByteArray &data) const;
    void annotateOfflineChapter(KavitaChapter &ch) const;
    void pumpDownloadQueue();
    void dispatchNextDownloadPages();
    void startDownloadPageWorker(int jobIdx, int pageIdx);
    void finishActiveDownloadJob(bool ok, const QString &err);
    void syncKeepAwakeState() const;
};

} // namespace duomanga
