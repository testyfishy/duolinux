#pragma once

#include "abs_models.h"

#include <QCache>
#include <QHash>
#include <QObject>
#include <QPair>
#include <QPixmap>
#include <QSet>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace duobooks {

class AbsClient : public QObject {
    Q_OBJECT
public:
    explicit AbsClient(QObject *parent = nullptr);

    void setConfig(const AbsConfig &cfg);
    const AbsConfig &config() const { return m_config; }

    static QString normalizeUrl(const QString &rawUrl);

    void pingServer(const QString &rawUrl);
    void login(const QString &serverUrl, const QString &username, const QString &password);
    void authorize();

    void fetchLibraries();
    void fetchInProgress();
    void fetchLibraryItems(const QString &libraryId, int page = 0);
    void searchLibrary(const QString &libraryId, const QString &query);
    void fetchBookDetails(const QString &itemId);
    void refreshUserProgress();

    void startPlaySession(const QString &itemId, const QString &episodeId = {});
    void syncSession(const QString &sessionId, double currentTimeSec, double timeListenedSec, double durationSec);
    void closeSession(const QString &sessionId, double currentTimeSec, double timeListenedSec, double durationSec);
    void updateProgressFallback(const QString &itemId, double currentTimeSec, double durationSec, bool isFinished = false);

    void createBookmark(const QString &itemId, double timeSec, const QString &title);
    void deleteBookmark(const QString &itemId, double timeSec, const QString &rawTimeStr = {});

    void requestCover(const QString &itemId, int width = 400);
    void clearCoverCache();

    bool isDownloadingOffline() const { return !m_downloadingItemId.isEmpty(); }
    QString downloadingItemId() const { return m_downloadingItemId; }
    void downloadBookOffline(const AbsBookItem &book);
    QVector<AbsBookmark> bookmarksForItem(const QString &itemId) const;
    QPair<double, bool> cachedProgressForItem(const QString &itemId) const;
    void setCachedProgress(const QString &itemId, double currentTimeSec, bool isFinished);

Q_SIGNALS:
    void serverPinged(bool ok, const QString &normalizedUrl, const QString &message);
    void authenticated(bool ok,
                       const QString &userId,
                       const QString &username,
                       const QString &token,
                       const QString &error);
    void librariesLoaded(bool ok, const QVector<duobooks::AbsLibrary> &libs, const QString &error);
    void inProgressLoaded(bool ok, const QVector<duobooks::AbsBookItem> &items, const QString &error);
    void libraryItemsLoaded(const QString &libraryId,
                            bool ok,
                            const QVector<duobooks::AbsBookItem> &items,
                            const QString &error);
    void searchResultsLoaded(bool ok, const QVector<duobooks::AbsBookItem> &items, const QString &error);
    void bookDetailsLoaded(bool ok, const duobooks::AbsBookItem &book, const QString &error);
    void playSessionStarted(bool ok, const duobooks::AbsPlaybackSession &session, const QString &error);
    void bookmarkCreated(bool ok, const duobooks::AbsBookmark &bm, const QString &error);
    void bookmarkDeleted(bool ok, const QString &itemId, double timeSec, const QString &error);
    void coverReady(const QString &cacheKey, const QPixmap &pixmap);
    void offlineDownloadProgress(const QString &itemId, int completedTracks, int totalTracks);
    void offlineDownloadFinished(const QString &itemId, bool ok, const QString &error);

private:
    QNetworkAccessManager *m_nam = nullptr;

    void pingCandidates(const QStringList &candidates, int index, const QString &firstError);
    void fetchLibraryItemsPage(const QString &libraryId, int page, QVector<AbsBookItem> accumulated);
    AbsConfig m_config;
    QCache<QString, QPixmap> m_coverCache;
    QSet<QString> m_inFlightCovers;
    QString m_downloadingItemId;

    struct ProgressEntry {
        double currentTime = 0.0;
        double progress = 0.0;
        bool isFinished = false;
    };
    QHash<QString, ProgressEntry> m_progressByItem;
    QHash<QString, QVector<AbsBookmark>> m_bookmarksByItem;

    QNetworkRequest makeRequest(const QString &urlStr,
                                bool includeToken = true,
                                bool sendJsonBody = false,
                                bool isImage = false) const;
    void ingestUserObject(const QJsonObject &userObj);
    AbsBookItem parseBookObject(const QJsonObject &obj) const;
    QVector<AbsAudioTrack> parseTracksFromMediaOrSession(const QJsonObject &obj,
                                                         const QString &itemId,
                                                         const QString &sessionId) const;
    void downloadNextOfflineTrack(const AbsBookItem &book, int idx);
    static QString replyError(QNetworkReply *reply, const QByteArray &body);
};

} // namespace duobooks
