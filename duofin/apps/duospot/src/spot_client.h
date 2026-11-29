#pragma once

#include "spot_models.h"

#include <QNetworkReply>
#include <QObject>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QVector>

#include <functional>

class QNetworkAccessManager;
class QNetworkRequest;
class QTcpServer;

namespace duospot {

class SpotClient : public QObject {
    Q_OBJECT
public:
    explicit SpotClient(QObject *parent = nullptr);
    ~SpotClient() override;

    void setConfig(const SpotConfig &cfg);
    const SpotConfig &config() const { return m_cfg; }
    static bool isLibrespotAvailable();

    void probeEndpoint(const QString &rawUrl);
    void cancelPendingProbe();
    void startOAuthPkce(const QString &baseUrl, const QString &clientId, bool openBrowser = true);
    void cancelOAuthPkce();
    void verifyToken(const QString &baseUrl, const QString &accessToken);

    void fetchPlaylists();
    void fetchPlaylistTracks(const QString &playlistId);
    void fetchSavedAlbums();
    void searchTracks(const QString &query);
    void fetchDevices();
    void fetchPlayerState();
    void transferPlayback(const QString &deviceId, bool startPlay = false);

    void sendConnectCommand(const QString &method, const QString &path, const QByteArray &jsonBody = {}, bool appendPreferredDevice = true);
    void requestArtwork(const QString &cacheKey, const QString &url);

Q_SIGNALS:
    void endpointProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void oauthAuthorizeUrlReady(const QString &authorizeUrl);
    void authenticated(bool ok, const QString &displayName, const QString &error);
    void playlistsLoaded(bool ok, const QVector<duospot::SpotPlaylist> &playlists, const QString &error);
    void tracksLoaded(const QString &sourceTag, bool ok, const QVector<duospot::SpotTrack> &tracks, const QString &error);
    void devicesLoaded(bool ok, const QVector<duospot::SpotDevice> &devices, const QString &error);
    void playerStateLoaded(bool ok, const duospot::SpotPlayerState &state, const QString &error);
    void connectCommandResult(const QString &action, bool ok, const QString &error);
    void artworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    QNetworkAccessManager *m_nam = nullptr;
    SpotConfig m_cfg;
    QSet<QString> m_inflightArt;
    quint64 m_probeGen = 0;

    QPointer<QTcpServer> m_oauthServer;
    QString m_oauthVerifier;
    QString m_oauthState;
    QString m_oauthRedirect;
    QString m_oauthBaseUrl;
    QString m_oauthClientId;

    bool m_refreshInFlight = false;
    QVector<std::function<void(bool)>> m_refreshWaiters;

    QNetworkRequest makeRequest(const QString &url,
                                const QString &tokenOverride = {},
                                bool jsonBody = false,
                                bool includeAuth = true) const;
    QString accountsRootUrl(const QString &apiBaseOverride = {}) const;
    QString resolveUrl(const QString &href) const;
    QString connectPathWithDevice(const QString &basePath) const;
    void probeCandidates(const QStringList &candidates, int index, const QString &firstError, quint64 probeGen);
    void refreshAccessToken(const std::function<void(bool)> &done);
    void sendAuthedRequest(const QString &method,
                           const QString &url,
                           const QByteArray &body,
                           const std::function<void(int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr)> &done,
                           bool allowRetry = true);
    void exchangeOAuthCode(const QString &code);
    void fetchPlaylistsPage(const QString &url, QVector<SpotPlaylist> accum, int remainingPages);
    void fetchTracksPage(const QString &sourceTag, const QString &url, QVector<SpotTrack> accum, int remainingPages, const QString &fallbackLegacyUrl = {});
    void fetchAlbumsPage(const QString &url, QVector<SpotTrack> accum, int remainingPages);
    SpotTrack parseTrackObject(const QJsonObject &obj, const QString &fallbackAlbum = {}, const QString &fallbackArt = {}) const;
};

} // namespace duospot
