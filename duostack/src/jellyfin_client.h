#pragma once

#include "models.h"

#include <QCache>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QVector>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace duofin {

class JellyfinClient : public QObject {
    Q_OBJECT
public:
    explicit JellyfinClient(QObject *parent = nullptr);

    void setConfig(const AppConfig &cfg);
    const AppConfig &config() const { return m_config; }

    static QString normalizeUrl(const QString &rawUrl);

    void probeServer(const QString &rawUrl);
    void startQuickConnect(const QString &serverUrl);
    void pollQuickConnect(const QString &serverUrl, const QString &secret);
    void authenticateWithQuickConnect(const QString &serverUrl, const QString &secret);
    void authenticateByName(const QString &serverUrl, const QString &username, const QString &password);

    void fetchHomeData();
    void fetchItems(const QString &contextKey,
                    const QString &parentId,
                    const QString &includeItemTypes = {},
                    const QString &searchTerm = {},
                    int startIndex = 0,
                    int limit = 250,
                    const QString &sortBy = {},
                    const QString &sortOrder = {},
                    const QString &filters = {});
    void fetchItemDetails(const QString &contextKey, const QString &itemId);
    void fetchMediaSegments(const QString &itemId);
    void fetchLyrics(const QString &itemId);
    void fetchInstantMix(const QString &itemId, int limit = 50);
    void fetchSimilar(const QString &itemId, int limit = 24);
    void setItemPlayed(const QString &itemId, bool played);
    void setItemFavorite(const QString &itemId, bool favorite);
    void reportCapabilities();
    void requestTrickplayTile(const QString &itemId, const QString &mediaSourceId, int width, int tileIndex);
    void requestPlayback(const MediaItem &item,
                         int maxBitrateMbps,
                         double overrideStartSec = -1.0,
                         int audioStreamIndex = -1);

    void reportPlaybackStart(const PlaybackSession &session);
    void reportPlaybackProgress(const PlaybackSession &session, double positionSec, bool paused);
    void reportPlaybackStopped(const PlaybackSession &session, double positionSec);

    void requestImage(const QString &itemId, const QString &kind, int maxWidth);
    void clearImageCache();

Q_SIGNALS:
    void serverProbed(bool ok, const duofin::ServerInfo &info, const QString &normalizedUrl, const QString &error);
    void quickConnectStarted(bool ok, const duofin::QuickConnectState &state, const QString &error);
    void quickConnectPolled(bool ok, const duofin::QuickConnectState &state, const QString &error);
    void authenticated(bool ok,
                       const QString &userId,
                       const QString &userName,
                       const QString &token,
                       const QString &error);

    void viewsLoaded(bool ok, const QVector<duofin::LibraryView> &views, const QString &error);
    void resumeLoaded(bool ok, const QVector<duofin::MediaItem> &items, const QString &error);
    void nextUpLoaded(bool ok, const QVector<duofin::MediaItem> &items, const QString &error);
    void latestLoaded(bool ok, const QVector<duofin::MediaItem> &items, const QString &error);
    void itemsLoaded(const QString &contextKey,
                     bool ok,
                     const QVector<duofin::MediaItem> &items,
                     int totalCount,
                     const QString &error);
    void itemDetailsLoaded(const QString &contextKey,
                           bool ok,
                           const duofin::MediaItem &item,
                           const QString &error);
    void playbackReady(bool ok, const duofin::PlaybackSession &session, const QString &error);
    void playbackStoppedReported(const QString &itemId);
    void mediaSegmentsLoaded(const QString &itemId, const QVector<duofin::MediaSegment> &segments);
    void lyricsLoaded(const QString &itemId, const QVector<duofin::LyricLine> &lines);
    void instantMixLoaded(const QString &itemId,
                          bool ok,
                          const QVector<duofin::MediaItem> &items,
                          const QString &error);
    void similarItemsLoaded(const QString &itemId,
                            bool ok,
                            const QVector<duofin::MediaItem> &items,
                            const QString &error);
    void itemUserDataUpdated(const QString &itemId,
                             bool ok,
                             bool played,
                             bool isFavorite,
                             bool hasPlayed,
                             bool hasFavorite,
                             const QString &error);
    void trickplayTileReady(const QString &cacheKey, const QPixmap &tile);
    void imageReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    QNetworkAccessManager *m_nam = nullptr;
    AppConfig m_config;
    QCache<QString, QPixmap> m_imageCache;
    QSet<QString> m_inFlightImages;

    void probeServerCandidates(const QStringList &candidates, int index, const QString &firstError);
    QNetworkRequest makeRequest(const QString &urlStr,
                                bool includeToken = true,
                                bool sendJsonBody = false,
                                bool isImage = false) const;
    QString authHeaderValue(bool includeToken) const;

    static MediaItem parseItem(const QJsonObject &obj);
    static QVector<MediaItem> parseItemArray(const QJsonArray &arr);
    static QString replyError(QNetworkReply *reply, const QByteArray &body);
};

} // namespace duofin
