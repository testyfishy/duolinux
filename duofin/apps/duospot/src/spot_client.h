#pragma once

#include "spot_models.h"

#include <QObject>
#include <QPixmap>
#include <QSet>

class QNetworkAccessManager;
class QNetworkRequest;

namespace duospot {

class SpotClient : public QObject {
    Q_OBJECT
public:
    explicit SpotClient(QObject *parent = nullptr);

    void setConfig(const SpotConfig &cfg);
    const SpotConfig &config() const { return m_cfg; }
    static bool isLibrespotAvailable();

    void probeEndpoint(const QString &rawUrl);
    void verifyToken(const QString &baseUrl, const QString &accessToken);

    void fetchPlaylists();
    void fetchPlaylistTracks(const QString &playlistId);
    void fetchSavedAlbums();
    void searchTracks(const QString &query);
    void fetchDevices();

    void sendConnectCommand(const QString &method, const QString &path, const QByteArray &jsonBody = {});
    void requestArtwork(const QString &cacheKey, const QString &url);

Q_SIGNALS:
    void endpointProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void authenticated(bool ok, const QString &displayName, const QString &error);
    void playlistsLoaded(bool ok, const QVector<duospot::SpotPlaylist> &playlists, const QString &error);
    void tracksLoaded(const QString &sourceTag, bool ok, const QVector<duospot::SpotTrack> &tracks, const QString &error);
    void devicesLoaded(bool ok, const QVector<duospot::SpotDevice> &devices, const QString &error);
    void connectCommandResult(const QString &action, bool ok, const QString &error);
    void artworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    QNetworkAccessManager *m_nam = nullptr;
    SpotConfig m_cfg;
    QSet<QString> m_inflightArt;

    QNetworkRequest makeRequest(const QString &url, const QString &tokenOverride = {}, bool jsonBody = false) const;
    void probeCandidates(const QStringList &candidates, int index, const QString &firstError);
    QString resolveUrl(const QString &href) const;
    SpotTrack parseTrackObject(const QJsonObject &obj, const QString &fallbackAlbum = {}, const QString &fallbackArt = {}) const;
};

} // namespace duospot
