#pragma once

#include "tube_models.h"

#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QSet>

class QNetworkAccessManager;
class QNetworkRequest;

namespace duotube {

class TubeClient : public QObject {
    Q_OBJECT
public:
    explicit TubeClient(QObject *parent = nullptr);
    ~TubeClient() override;

    void setConfig(const TubeConfig &cfg);
    const TubeConfig &config() const { return m_cfg; }
    static bool isYtDlpAvailable();

    void probeServer(const QString &rawUrl);
    void cancelPendingProbe();
    void fetchTrending();
    void fetchPlaylists();
    void fetchPlaylistTracks(const QString &playlistId, bool saveImported = false);
    void fetchChannelVideos(const QString &channelId);
    void searchTracks(const QString &query);
    void resolveStream(const TubeTrack &track, bool forceAudioOnly = false);
    void resolveAudioStream(const TubeTrack &track) { resolveStream(track, true); }
    void fetchSponsorSegments(const QString &videoId);
    void requestArtwork(const QString &cacheKey, const QString &url);

Q_SIGNALS:
    void serverProbed(bool ok, const QString &resolvedUrl, const QString &detectedFlavor, const QString &message);
    void tracksLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeTrack> &tracks, const QString &error);
    void playlistsLoaded(bool ok, const QVector<duotube::TubePlaylist> &playlists, const QString &error);
    void playlistImported(const duotube::TubePlaylist &playlist);
    void playbackResolved(const duotube::ResolvedPlayback &playback, bool ok, const QString &error);
    void sponsorSegmentsLoaded(const QString &videoId, const QVector<duotube::TubeSponsorSegment> &segments);
    void artworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    QNetworkAccessManager *m_nam = nullptr;
    TubeConfig m_cfg;
    QSet<QString> m_inflightArt;
    quint64 m_probeGen = 0;
    quint64 m_resolveGen = 0;
    QPointer<QProcess> m_ytdlpSearchProc;
    QPointer<QProcess> m_ytdlpResolveProc;

    QNetworkRequest makeRequest(const QString &url) const;
    void probeCandidates(const QStringList &candidates, int index, const QString &firstError, quint64 probeGen);
    void probeInvidiousFallback(const QStringList &candidates, int index, const QString &candidate, const QString &firstError, quint64 probeGen);
    QString resolveUrl(const QString &href) const;
    TubeTrack parseTrackObject(const QJsonObject &obj) const;
    void searchViaYtDlp(const QString &sourceTag, const QString &query);
    void resolveViaYtDlp(const TubeTrack &track, bool audioOnly, quint64 resolveGen);
    ResolvedPlayback parsePipedStreamResponse(const TubeTrack &track, const QJsonObject &obj, bool audioOnly) const;
    ResolvedPlayback parseInvidiousStreamResponse(const TubeTrack &track, const QJsonObject &obj, bool audioOnly) const;
};

} // namespace duotube
