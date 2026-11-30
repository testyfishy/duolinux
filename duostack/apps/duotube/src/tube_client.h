#pragma once

#include "tube_models.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QSet>

#include <functional>

class QNetworkAccessManager;
class QNetworkRequest;
class QTimer;

namespace duotube {

class TubeClient : public QObject {
    Q_OBJECT
public:
    explicit TubeClient(QObject *parent = nullptr);
    ~TubeClient() override;

    void setConfig(const TubeConfig &cfg);
    const TubeConfig &config() const { return m_cfg; }
    static bool isYtDlpAvailable();
    static QString locateBackendWorkerScript();

    void probeServer(const QString &rawUrl);
    void cancelPendingProbe();
    void checkUpstreamStatus();
    void updateUpstreamBackend(const QString &overrideUrl = {});

    void fetchTrending();
    void fetchPlaylists();
    void fetchPlaylistTracks(const QString &playlistId, bool saveImported = false);
    void fetchChannelVideos(const QString &channelId);
    void searchTracks(const QString &query);
    void resolveStream(const TubeTrack &track, bool forceAudioOnly = false);
    void resolveAudioStream(const TubeTrack &track) { resolveStream(track, true); }
    void fetchSponsorSegments(const QString &videoId);
    void requestArtwork(const QString &cacheKey, const QString &url);

    // Expose active server pool and circuit-breaker state for diagnostics & tests
    QStringList configuredServerPool() const;
    bool isServerInCooldown(const QString &baseUrl) const;
    void resetServerHealth();

Q_SIGNALS:
    void serverProbed(bool ok, const QString &resolvedUrl, const QString &detectedFlavor, const QString &message);
    void upstreamStatusReady(const duotube::TubeUpstreamStatus &status);
    void upstreamUpdateFinished(bool ok, const QString &message, const QString &newVersion);
    void tracksLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeTrack> &tracks, const QString &error);
    void playlistsLoaded(bool ok, const QVector<duotube::TubePlaylist> &playlists, const QString &error);
    void playlistImported(const duotube::TubePlaylist &playlist);
    void playbackResolved(const duotube::ResolvedPlayback &playback, bool ok, const QString &error);
    void sponsorSegmentsLoaded(const QString &videoId, const QVector<duotube::TubeSponsorSegment> &segments);
    void artworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    struct PendingRpc {
        quint64 id = 0;
        QString op;
        QTimer *timeoutTimer = nullptr;
        std::function<void(bool ok, const QJsonObject &resp, const QString &err)> callback;
    };

    QNetworkAccessManager *m_nam = nullptr;
    TubeConfig m_cfg;
    QSet<QString> m_inflightArt;
    quint64 m_probeGen = 0;
    quint64 m_resolveGen = 0;

    // Legacy CLI fallback processes (only used if Python worker script is absent)
    QPointer<QProcess> m_ytdlpSearchProc;
    QPointer<QProcess> m_ytdlpResolveProc;

    // Persistent warm upstream worker (zero Python cold-start tax)
    QPointer<QProcess> m_workerProc;
    QByteArray m_workerReadBuf;
    quint64 m_nextRpcId = 1;
    QHash<quint64, PendingRpc> m_pendingRpcs;

    // PipePipe-style federated instance circuit breaker (baseUrl -> cooldown expiry epoch ms)
    QHash<QString, qint64> m_serverCooldownUntilMs;

    QNetworkRequest makeRequest(const QString &url) const;
    void probeCandidates(const QStringList &candidates, int index, const QString &firstError, quint64 probeGen);
    void probeInvidiousFallback(const QStringList &candidates, int index, const QString &candidate, const QString &firstError, quint64 probeGen);
    void probeCompanionFallback(const QStringList &candidates, int index, const QString &candidate, const QString &firstError, quint64 probeGen);

    QStringList healthyOrderedServers() const;
    void markServerFailure(const QString &baseUrl);
    void markServerSuccess(const QString &baseUrl);
    QString resolveUrlForServer(const QString &baseUrl, const QString &href) const;
    QString resolveUrl(const QString &href) const;
    TubeTrack parseTrackObject(const QJsonObject &obj, const QString &baseUrl = {}) const;

    // Persistent warm JSON-RPC worker helpers
    bool ensureWorkerStarted();
    void stopWorker();
    void sendWorkerRpc(const QJsonObject &payload,
                       int timeoutMs,
                       std::function<void(bool ok, const QJsonObject &resp, const QString &err)> callback);
    void onWorkerReadyRead();
    void failAllPendingRpcs(const QString &reason);

    // Local yt-dlp & FreeTube Atom/RSS fast-path
    void searchViaYtDlp(const QString &sourceTag, const QString &query, bool allowRemoteFallback = false, const QString &fallbackChannelOrPlaylistId = {}, bool saveImported = false);
    void resolveViaYtDlp(const TubeTrack &track, bool audioOnly, quint64 resolveGen, bool allowRemoteFallback = false);
    void searchViaLegacyCli(const QString &sourceTag, const QString &query);
    void resolveViaLegacyCli(const TubeTrack &track, bool audioOnly, quint64 resolveGen);
    bool tryFetchChannelViaRss(const QString &channelId);

    // Federated remote Piped / Invidious / Companion requests with automatic instance failover
    void fetchTrendingFromPool(const QStringList &pool, int idx, const QString &lastErr);
    void searchTracksFromPool(const QString &trimmed, const QStringList &pool, int idx, const QString &lastErr);
    void fetchPlaylistFromPool(const QString &pid, bool saveImported, const QStringList &pool, int idx, const QString &lastErr);
    void fetchChannelFromPool(const QString &channelId, const QStringList &pool, int idx, const QString &lastErr);
    void resolveStreamFromPool(const TubeTrack &track, bool audioOnly, quint64 gen, const QStringList &pool, int idx, const QString &lastErr);

    ResolvedPlayback parsePipedStreamResponse(const TubeTrack &track, const QJsonObject &obj, bool audioOnly, const QString &baseUrl) const;
    ResolvedPlayback parseInvidiousStreamResponse(const TubeTrack &track, const QJsonObject &obj, bool audioOnly, const QString &baseUrl) const;
};

} // namespace duotube
