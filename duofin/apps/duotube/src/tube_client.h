#pragma once

#include "tube_models.h"

#include <QObject>
#include <QPixmap>
#include <QSet>

class QNetworkAccessManager;
class QNetworkRequest;

namespace duotube {

class TubeClient : public QObject {
    Q_OBJECT
public:
    explicit TubeClient(QObject *parent = nullptr);

    void setConfig(const TubeConfig &cfg);
    const TubeConfig &config() const { return m_cfg; }
    static bool isYtDlpAvailable();

    void probeServer(const QString &rawUrl);
    void fetchTrending();
    void fetchPlaylists();
    void fetchPlaylistTracks(const QString &playlistId);
    void searchTracks(const QString &query);
    void resolveAudioStream(const TubeTrack &track);
    void requestArtwork(const QString &cacheKey, const QString &url);

Q_SIGNALS:
    void serverProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void tracksLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeTrack> &tracks, const QString &error);
    void playlistsLoaded(bool ok, const QVector<duotube::TubePlaylist> &playlists, const QString &error);
    void streamResolved(const duotube::TubeTrack &track, bool ok, const QString &streamUrl, const QString &error);
    void artworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    QNetworkAccessManager *m_nam = nullptr;
    TubeConfig m_cfg;
    QSet<QString> m_inflightArt;

    QNetworkRequest makeRequest(const QString &url) const;
    void probeCandidates(const QStringList &candidates, int index, const QString &firstError);
    QString resolveUrl(const QString &href) const;
    TubeTrack parseTrackObject(const QJsonObject &obj) const;
    void searchViaYtDlp(const QString &query);
    void resolveViaYtDlp(const TubeTrack &track);
};

} // namespace duotube
