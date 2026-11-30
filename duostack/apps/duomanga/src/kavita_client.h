#pragma once

#include "kavita_models.h"

#include <QCache>
#include <QObject>
#include <QPixmap>
#include <QSet>

class QNetworkAccessManager;
class QNetworkRequest;

namespace duomanga {

class KavitaClient : public QObject {
    Q_OBJECT
public:
    explicit KavitaClient(QObject *parent = nullptr);

    void setConfig(const KavitaConfig &cfg);
    const KavitaConfig &config() const { return m_cfg; }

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

    void requestCover(const QString &cacheKey, const QString &url, const QMap<QString, QString> &extraHeaders = {});
    void requestPageImage(const KavitaChapter &ch, int pageIndex);
    void clearCaches();

    void downloadChapterOffline(const KavitaChapter &chapter);
    void refreshOfflineIndex();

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
    void offlineDownloadProgress(const QString &chapterKey, int donePages, int totalPages);
    void offlineDownloadFinished(const QString &chapterKey, bool ok, const QString &error);

private:
    QNetworkAccessManager *m_nam = nullptr;
    KavitaConfig m_cfg;
    QSet<QString> m_inflightCovers;
    QSet<QString> m_inflightPages;
    QCache<QString, QPixmap> m_pageCache;
    QHash<QString, KavitaChapter> m_offlineByKey;
    QString m_activeOfflineDownloadKey;

    QNetworkRequest makeRequest(const QString &url, bool withAuth = true, bool jsonBody = false) const;
    QNetworkRequest makePageRequest(const KavitaChapter &ch, int pageIndex) const;
    void pingCandidates(const QStringList &candidates, int index, bool opdsMode, const QString &firstError);
    void fetchOnDeckPage(int pageNumber, QVector<KavitaSeries> acc);
    void fetchLibrarySeriesPage(int libraryId, int pageNumber, QVector<KavitaSeries> acc);
    void fetchOpdsCatalogPage(const QString &feedUrl, int depth, QString firstTitle, QVector<KavitaSeries> acc);
    QVector<KavitaSeries> parseSeriesArray(const QByteArray &data) const;
    void annotateOfflineChapter(KavitaChapter &ch) const;
    void downloadNextPage(const KavitaChapter &chapter, int pageIdx);
};

} // namespace duomanga
