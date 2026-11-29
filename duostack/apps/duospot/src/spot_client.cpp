#include "spot_client.h"
#include "duo_osk.h"
#include "spot_config.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <memory>

namespace duospot {

namespace {

QString sanitizeKey(const QString &k) {
    QString s;
    for (const QChar c : k) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            s.append(c);
        else
            s.append(QLatin1Char('_'));
    }
    return s;
}

QString randomPkceVerifier(int len = 64) {
    static constexpr char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    constexpr int kCount = sizeof(kChars) - 1;
    QString out;
    out.reserve(len);
    auto *rng = QRandomGenerator::system();
    for (int i = 0; i < len; ++i)
        out.append(QLatin1Char(kChars[rng->bounded(kCount)]));
    return out;
}

QString randomHexState() {
    auto *rng = QRandomGenerator::system();
    return QString::number(rng->generate64(), 16) + QString::number(rng->generate64(), 16);
}

QString parseSpotifyError(int httpCode, const QByteArray &bytes, const QString &fallbackErr) {
    const QJsonDocument doc = QJsonDocument::fromJson(bytes);
    if (doc.isObject()) {
        const QJsonObject root = doc.object();
        const QJsonValue errVal = root.value(QStringLiteral("error"));
        if (errVal.isObject()) {
            const QJsonObject eo = errVal.toObject();
            const QString msg = eo.value(QStringLiteral("message")).toString().trimmed();
            const QString reason = eo.value(QStringLiteral("reason")).toString().trimmed();
            if (!msg.isEmpty() && !reason.isEmpty())
                return QStringLiteral("%1 (%2)").arg(msg, reason);
            if (!msg.isEmpty())
                return msg;
        } else if (errVal.isString() && !errVal.toString().isEmpty()) {
            const QString desc = root.value(QStringLiteral("error_description")).toString().trimmed();
            return desc.isEmpty() ? errVal.toString() : QStringLiteral("%1: %2").arg(errVal.toString(), desc);
        }
    }
    if (httpCode > 0)
        return QStringLiteral("HTTP %1%2").arg(httpCode).arg(fallbackErr.isEmpty() ? QString() : (QStringLiteral(": ") + fallbackErr));
    return fallbackErr.isEmpty() ? QStringLiteral("Request failed") : fallbackErr;
}

} // namespace

SpotClient::SpotClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {}

SpotClient::~SpotClient() {
    cancelOAuthPkce();
}

void SpotClient::setConfig(const SpotConfig &cfg) {
    m_cfg = cfg;
    while (m_cfg.apiBaseUrl.endsWith(QLatin1Char('/')))
        m_cfg.apiBaseUrl.chop(1);
    while (m_cfg.accountsBaseUrl.endsWith(QLatin1Char('/')))
        m_cfg.accountsBaseUrl.chop(1);
}

bool SpotClient::isLibrespotAvailable() {
    return !QStandardPaths::findExecutable(QStringLiteral("librespot")).isEmpty();
}

QString SpotClient::accountsRootUrl(const QString &apiBaseOverride) const {
    if (!m_cfg.accountsBaseUrl.trimmed().isEmpty()) {
        QString a = m_cfg.accountsBaseUrl.trimmed();
        while (a.endsWith(QLatin1Char('/')))
            a.chop(1);
        return a;
    }
    const QString base = apiBaseOverride.trimmed().isEmpty() ? m_cfg.apiBaseUrl : apiBaseOverride.trimmed();
    const QUrl u(base);
    if (u.host().contains(QLatin1String("spotify.com"), Qt::CaseInsensitive))
        return QStringLiteral("https://accounts.spotify.com");
    if (u.isValid() && !u.scheme().isEmpty() && !u.host().isEmpty()) {
        QString origin = u.scheme() + QStringLiteral("://") + u.host();
        if (u.port() > 0)
            origin += QLatin1Char(':') + QString::number(u.port());
        return origin;
    }
    return QStringLiteral("https://accounts.spotify.com");
}

QString SpotClient::resolveUrl(const QString &href) const {
    if (href.isEmpty())
        return {};
    const QUrl u(href);
    if (!u.isRelative())
        return href;
    return QUrl(m_cfg.apiBaseUrl + QLatin1Char('/')).resolved(u).toString();
}

QString SpotClient::connectPathWithDevice(const QString &basePath) const {
    QString url = basePath.startsWith(QLatin1Char('/')) ? (m_cfg.apiBaseUrl + basePath) : basePath;
    const QString dev = m_cfg.preferredDeviceId.trimmed();
    if (!dev.isEmpty() && dev != QLatin1String("__local__") && !url.contains(QLatin1String("device_id="))) {
        url += (url.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?')) +
               QStringLiteral("device_id=") + QString::fromUtf8(QUrl::toPercentEncoding(dev));
    }
    return url;
}

QNetworkRequest SpotClient::makeRequest(const QString &url,
                                        const QString &tokenOverride,
                                        bool jsonBody,
                                        bool includeAuth) const {
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(12000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json, */*");
    if (jsonBody)
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (includeAuth) {
        const QString tok = tokenOverride.isEmpty() ? m_cfg.accessToken : tokenOverride;
        if (!tok.trimmed().isEmpty())
            req.setRawHeader("Authorization", QByteArray("Bearer ") + tok.trimmed().toUtf8());
    }
    return req;
}

void SpotClient::probeEndpoint(const QString &rawUrl) {
    ++m_probeGen;
    QString clean = rawUrl.trimmed();
    if (clean.isEmpty())
        clean = QStringLiteral("https://api.spotify.com/v1");
    QStringList candidates = duoshared::buildServerUrlCandidates(clean);
    for (QString &c : candidates) {
        if (!c.endsWith(QLatin1String("/v1"), Qt::CaseInsensitive) && c.contains(QLatin1String("api.spotify.com")))
            c += QStringLiteral("/v1");
    }
    probeCandidates(candidates, 0, {}, m_probeGen);
}

void SpotClient::cancelPendingProbe() {
    ++m_probeGen;
}

void SpotClient::probeCandidates(const QStringList &candidates, int index, const QString &firstError, quint64 probeGen) {
    if (probeGen != m_probeGen)
        return;
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT endpointProbed(false, {}, firstError);
        return;
    }
    const QString candidate = candidates.at(index);
    const QString baseNoTrail = candidate.endsWith(QLatin1String("/v1")) ? candidate : (candidate + QStringLiteral("/v1"));
    QNetworkRequest req = makeRequest(baseNoTrail + QStringLiteral("/me"));
    req.setTransferTimeout(6000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, baseNoTrail, firstError, probeGen]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QUrl finalUrl = reply->url();
        const QByteArray body = reply->readAll();
        reply->deleteLater();
        if (probeGen != m_probeGen)
            return;

        QString effectiveBase = baseNoTrail;
        if (finalUrl.isValid() && !finalUrl.scheme().isEmpty() && !finalUrl.host().isEmpty()) {
            QString path = finalUrl.path();
            if (path.endsWith(QLatin1String("/me")))
                path.chop(3);
            while (path.endsWith(QLatin1Char('/')))
                path.chop(1);
            if (!path.isEmpty()) {
                effectiveBase = finalUrl.scheme() + QStringLiteral("://") + finalUrl.authority() + path;
            }
        }

        const QJsonDocument doc = QJsonDocument::fromJson(body);
        const bool looksSpotifyJson = doc.isObject() &&
                                      (doc.object().contains(QStringLiteral("id")) ||
                                       doc.object().contains(QStringLiteral("display_name")) ||
                                       doc.object().contains(QStringLiteral("error")));

        // Spotify Web API responds 200 (valid token) or 401/403 JSON (endpoint reachable, token needed)
        if ((code == 200 || code == 401 || code == 403) && looksSpotifyJson) {
            const QString msg = (code == 200)
                                    ? QStringLiteral("Spotify API connected")
                                    : QStringLiteral("Spotify API reachable (sign in via OAuth PKCE or Bearer token)");
            Q_EMIT endpointProbed(true, effectiveBase, msg);
            return;
        }
        const QString reason = (err == QNetworkReply::NoError) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, reason) : firstError;
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, primary, probeGen);
            return;
        }
        Q_EMIT endpointProbed(false, candidate, primary);
    });
}

void SpotClient::cancelOAuthPkce() {
    if (m_oauthServer) {
        m_oauthServer->close();
        m_oauthServer->deleteLater();
        m_oauthServer = nullptr;
    }
    m_oauthVerifier.clear();
    m_oauthState.clear();
}

void SpotClient::startOAuthPkce(const QString &baseUrl, const QString &clientId, bool openBrowser) {
    QString base = baseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    const QString cid = clientId.trimmed();
    if (base.isEmpty() || cid.isEmpty()) {
        Q_EMIT authenticated(false, {}, QStringLiteral("API base URL and Client ID are required for OAuth PKCE"));
        return;
    }

    cancelOAuthPkce();
    m_oauthBaseUrl = base;
    m_oauthClientId = cid;
    m_oauthVerifier = randomPkceVerifier(64);
    m_oauthState = randomHexState();

    const QUrl cfgRedir(m_cfg.oauthRedirectUri.trimmed().isEmpty()
                            ? QStringLiteral("http://127.0.0.1:8888/callback")
                            : m_cfg.oauthRedirectUri.trimmed());
    const quint16 wantPort = static_cast<quint16>(cfgRedir.port(8888));
    const QString cbPath = cfgRedir.path().isEmpty() ? QStringLiteral("/callback") : cfgRedir.path();

    m_oauthServer = new QTcpServer(this);
    if (!m_oauthServer->listen(QHostAddress::LocalHost, wantPort)) {
        if (wantPort == 0 || !m_oauthServer->listen(QHostAddress::LocalHost, 0)) {
            const QString listenErr = m_oauthServer->errorString();
            cancelOAuthPkce();
            Q_EMIT authenticated(false, {}, QStringLiteral("Cannot bind 127.0.0.1 loopback callback: %1").arg(listenErr));
            return;
        }
    }
    m_oauthRedirect = QStringLiteral("http://127.0.0.1:%1%2").arg(m_oauthServer->serverPort()).arg(cbPath);

    connect(m_oauthServer, &QTcpServer::newConnection, this, [this, cbPath]() {
        while (m_oauthServer && m_oauthServer->hasPendingConnections()) {
            QTcpSocket *sock = m_oauthServer->nextPendingConnection();
            auto buf = std::make_shared<QByteArray>();
            connect(sock, &QTcpSocket::readyRead, this, [this, sock, buf, cbPath]() {
                buf->append(sock->readAll());
                const int hdrEnd = buf->indexOf("\r\n\r\n");
                if (hdrEnd < 0)
                    return;

                const QByteArray firstLine = buf->left(buf->indexOf("\r\n"));
                const QList<QByteArray> parts = firstLine.split(' ');
                const QString reqTarget = (parts.size() >= 2) ? QString::fromUtf8(parts.at(1)) : QStringLiteral("/");
                const QUrl targetUrl(QStringLiteral("http://127.0.0.1") + reqTarget);

                if (targetUrl.path() != cbPath) {
                    sock->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    sock->flush();
                    sock->disconnectFromHost();
                    sock->deleteLater();
                    return;
                }

                const QUrlQuery qs(targetUrl);
                const QString errParam = qs.queryItemValue(QStringLiteral("error"));
                const QString state = qs.queryItemValue(QStringLiteral("state"));
                const QString code = qs.queryItemValue(QStringLiteral("code"));

                const bool okState = (!m_oauthState.isEmpty() && state == m_oauthState);
                const QByteArray html = (errParam.isEmpty() && okState && !code.isEmpty())
                                            ? QByteArray("<html><body style='background:#121212;color:#eee;font-family:sans-serif;padding:32px'>"
                                                         "<h2>DuoSpot signed in</h2><p>Authorization complete. You may close this tab.</p></body></html>")
                                            : QByteArray("<html><body style='background:#121212;color:#f87171;font-family:sans-serif;padding:32px'>"
                                                         "<h2>DuoSpot login failed</h2><p>Return to DuoSpot for details.</p></body></html>");

                const QByteArray resp = "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                                        "Connection: close\r\nContent-Length: " + QByteArray::number(html.size()) + "\r\n\r\n" + html;
                sock->write(resp);
                sock->flush();
                sock->disconnectFromHost();
                sock->deleteLater();

                if (m_oauthServer) {
                    m_oauthServer->close();
                    m_oauthServer->deleteLater();
                    m_oauthServer = nullptr;
                }

                if (!okState) {
                    m_oauthVerifier.clear();
                    m_oauthState.clear();
                    Q_EMIT authenticated(false, {}, QStringLiteral("OAuth state mismatch"));
                    return;
                }
                if (!errParam.isEmpty()) {
                    m_oauthVerifier.clear();
                    m_oauthState.clear();
                    Q_EMIT authenticated(false, {}, QStringLiteral("Spotify authorization denied: %1").arg(errParam));
                    return;
                }
                exchangeOAuthCode(code);
            });
        }
    });

    const QString challenge = QString::fromLatin1(
        QCryptographicHash::hash(m_oauthVerifier.toLatin1(), QCryptographicHash::Sha256)
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));

    QUrl authUrl(accountsRootUrl(base) + QStringLiteral("/authorize"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("client_id"), cid);
    q.addQueryItem(QStringLiteral("response_type"), QStringLiteral("code"));
    q.addQueryItem(QStringLiteral("redirect_uri"), m_oauthRedirect);
    q.addQueryItem(QStringLiteral("code_challenge_method"), QStringLiteral("S256"));
    q.addQueryItem(QStringLiteral("code_challenge"), challenge);
    q.addQueryItem(QStringLiteral("state"), m_oauthState);
    q.addQueryItem(QStringLiteral("scope"),
                   QStringLiteral("user-read-private user-read-playback-state user-modify-playback-state "
                                  "user-read-currently-playing playlist-read-private playlist-read-collaborative "
                                  "user-library-read"));
    authUrl.setQuery(q);

    Q_EMIT oauthAuthorizeUrlReady(authUrl.toString());
    if (openBrowser && qEnvironmentVariableIsEmpty("DUOSPOT_NO_BROWSER"))
        QDesktopServices::openUrl(authUrl);
}

void SpotClient::exchangeOAuthCode(const QString &code) {
    const QString verifier = m_oauthVerifier;
    m_oauthVerifier.clear();
    m_oauthState.clear();

    QUrl tokenUrl(accountsRootUrl(m_oauthBaseUrl) + QStringLiteral("/api/token"));
    QNetworkRequest req{tokenUrl};
    req.setTransferTimeout(12000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));

    QUrlQuery form;
    form.addQueryItem(QStringLiteral("client_id"), m_oauthClientId);
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("authorization_code"));
    form.addQueryItem(QStringLiteral("code"), code);
    form.addQueryItem(QStringLiteral("redirect_uri"), m_oauthRedirect);
    form.addQueryItem(QStringLiteral("code_verifier"), verifier);

    QNetworkReply *reply = m_nam->post(req, form.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError || httpCode < 200 || httpCode >= 300) {
            Q_EMIT authenticated(false, {}, QStringLiteral("Token exchange failed: %1").arg(parseSpotifyError(httpCode, bytes, errStr)));
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
        const QString access = obj.value(QStringLiteral("access_token")).toString().trimmed();
        const QString refresh = obj.value(QStringLiteral("refresh_token")).toString().trimmed();
        const qint64 expiresIn = obj.value(QStringLiteral("expires_in")).toInteger(3600);
        if (access.isEmpty()) {
            Q_EMIT authenticated(false, {}, QStringLiteral("Token exchange returned empty access_token"));
            return;
        }
        m_cfg.clientId = m_oauthClientId;
        m_cfg.oauthRedirectUri = m_oauthRedirect;
        if (!refresh.isEmpty())
            m_cfg.refreshToken = refresh;
        m_cfg.tokenExpiresAtEpoch = QDateTime::currentSecsSinceEpoch() + std::max<qint64>(60, expiresIn);
        m_cfg.accessToken = access;
        m_cfg.apiBaseUrl = m_oauthBaseUrl;
        SpotConfigStore::saveConfig(m_cfg);
        verifyToken(m_oauthBaseUrl, access);
    });
}

void SpotClient::refreshAccessToken(const std::function<void(bool)> &done) {
    if (m_cfg.refreshToken.trimmed().isEmpty() || m_cfg.clientId.trimmed().isEmpty()) {
        if (done) done(false);
        return;
    }
    if (done)
        m_refreshWaiters.append(done);
    if (m_refreshInFlight)
        return;
    m_refreshInFlight = true;

    QNetworkRequest req{QUrl(accountsRootUrl() + QStringLiteral("/api/token"))};
    req.setTransferTimeout(12000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));

    QUrlQuery form;
    form.addQueryItem(QStringLiteral("grant_type"), QStringLiteral("refresh_token"));
    form.addQueryItem(QStringLiteral("refresh_token"), m_cfg.refreshToken.trimmed());
    form.addQueryItem(QStringLiteral("client_id"), m_cfg.clientId.trimmed());

    QNetworkReply *reply = m_nam->post(req, form.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        m_refreshInFlight = false;
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        bool ok = false;
        if (err == QNetworkReply::NoError && httpCode >= 200 && httpCode < 300) {
            const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
            const QString nextAccess = obj.value(QStringLiteral("access_token")).toString().trimmed();
            if (!nextAccess.isEmpty()) {
                m_cfg.accessToken = nextAccess;
                const QString nextRefresh = obj.value(QStringLiteral("refresh_token")).toString().trimmed();
                if (!nextRefresh.isEmpty())
                    m_cfg.refreshToken = nextRefresh;
                const qint64 expiresIn = obj.value(QStringLiteral("expires_in")).toInteger(3600);
                m_cfg.tokenExpiresAtEpoch = QDateTime::currentSecsSinceEpoch() + std::max<qint64>(60, expiresIn);
                SpotConfigStore::saveConfig(m_cfg);
                ok = true;
            }
        }
        const auto waiters = m_refreshWaiters;
        m_refreshWaiters.clear();
        for (const auto &cb : waiters) {
            if (cb) cb(ok);
        }
    });
}

void SpotClient::sendAuthedRequest(
    const QString &method,
    const QString &url,
    const QByteArray &body,
    const std::function<void(int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr)> &done,
    bool allowRetry) {
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (allowRetry && m_cfg.tokenExpiresAtEpoch > 0 && now >= m_cfg.tokenExpiresAtEpoch - 60 &&
        !m_cfg.refreshToken.trimmed().isEmpty() && !m_cfg.clientId.trimmed().isEmpty()) {
        refreshAccessToken([this, method, url, body, done](bool) {
            sendAuthedRequest(method, url, body, done, false);
        });
        return;
    }

    QNetworkRequest req = makeRequest(url, {}, !body.isEmpty(), true);
    QNetworkReply *reply = (method == QLatin1String("GET") && body.isEmpty())
                               ? m_nam->get(req)
                               : m_nam->sendCustomRequest(req, method.toUtf8(), body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, method, url, body, done, allowRetry]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (code == 401 && allowRetry && !m_cfg.refreshToken.trimmed().isEmpty() && !m_cfg.clientId.trimmed().isEmpty()) {
            refreshAccessToken([this, method, url, body, done, code, bytes, err, errStr](bool ok) {
                if (ok) {
                    sendAuthedRequest(method, url, body, done, false);
                } else if (done) {
                    done(code, bytes, err, errStr);
                }
            });
            return;
        }
        if (done)
            done(code, bytes, err, errStr);
    });
}

void SpotClient::verifyToken(const QString &baseUrl, const QString &accessToken) {
    QString base = baseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    if (base.isEmpty()) {
        Q_EMIT authenticated(false, {}, QStringLiteral("API base URL is empty"));
        return;
    }
    const QString tok = accessToken.trimmed();
    if (tok.isEmpty() && !m_cfg.refreshToken.trimmed().isEmpty() && !m_cfg.clientId.trimmed().isEmpty()) {
        m_cfg.apiBaseUrl = base;
        refreshAccessToken([this, base](bool ok) {
            if (!ok)
                Q_EMIT authenticated(false, {}, QStringLiteral("Session expired; please sign in again"));
            else
                verifyToken(base, m_cfg.accessToken);
        });
        return;
    }
    QNetworkRequest req = makeRequest(base + QStringLiteral("/me"), tok, false, true);
    req.setTransferTimeout(8000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, base, tok]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
            QString name = obj.value(QStringLiteral("display_name")).toString();
            if (name.isEmpty())
                name = obj.value(QStringLiteral("id")).toString(QStringLiteral("Spotify User"));
            m_cfg.apiBaseUrl = base;
            m_cfg.accessToken = tok;
            m_cfg.userDisplayName = name;
            SpotConfigStore::saveConfig(m_cfg);
            Q_EMIT authenticated(true, name, {});
            return;
        }
        Q_EMIT authenticated(false, {}, parseSpotifyError(code, bytes, errStr));
    });
}

SpotTrack SpotClient::parseTrackObject(const QJsonObject &obj,
                                       const QString &fallbackAlbum,
                                       const QString &fallbackArt) const {
    SpotTrack t;
    t.id = obj.value(QStringLiteral("id")).toString();
    t.uri = obj.value(QStringLiteral("uri")).toString();
    if (t.uri.isEmpty() && !t.id.isEmpty())
        t.uri = QStringLiteral("spotify:track:") + t.id;
    t.title = obj.value(QStringLiteral("name")).toString();

    const QJsonArray artists = obj.value(QStringLiteral("artists")).toArray();
    QStringList aNames;
    for (const QJsonValue &av : artists)
        aNames.append(av.toObject().value(QStringLiteral("name")).toString());
    aNames.removeAll(QString());
    t.artist = aNames.join(QStringLiteral(", "));

    const QJsonObject album = obj.value(QStringLiteral("album")).toObject();
    t.album = album.value(QStringLiteral("name")).toString(fallbackAlbum);
    const QJsonArray imgs = album.value(QStringLiteral("images")).toArray();
    if (!imgs.isEmpty())
        t.artworkUrl = resolveUrl(imgs.first().toObject().value(QStringLiteral("url")).toString());
    else
        t.artworkUrl = resolveUrl(fallbackArt);

    t.previewUrl = resolveUrl(obj.value(QStringLiteral("preview_url")).toString());
    t.durationSeconds = obj.value(QStringLiteral("duration_ms")).toDouble(0.0) / 1000.0;
    return t;
}

void SpotClient::fetchPlaylists() {
    if (m_cfg.apiBaseUrl.isEmpty())
        return;
    fetchPlaylistsPage(m_cfg.apiBaseUrl + QStringLiteral("/me/playlists?limit=30"), {}, 4);
}

void SpotClient::fetchPlaylistsPage(const QString &url, QVector<SpotPlaylist> accum, int remainingPages) {
    sendAuthedRequest(QStringLiteral("GET"), url, {},
                      [this, accum = std::move(accum), remainingPages](int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) mutable {
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (!accum.isEmpty())
                Q_EMIT playlistsLoaded(true, accum, {});
            else
                Q_EMIT playlistsLoaded(false, {}, parseSpotifyError(code, bytes, errStr));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        const QJsonArray items = root.value(QStringLiteral("items")).toArray();
        for (const QJsonValue &v : items) {
            const QJsonObject o = v.toObject();
            SpotPlaylist pl;
            pl.id = o.value(QStringLiteral("id")).toString();
            pl.uri = o.value(QStringLiteral("uri")).toString();
            pl.name = o.value(QStringLiteral("name")).toString();
            pl.owner = o.value(QStringLiteral("owner")).toObject().value(QStringLiteral("display_name")).toString();
            const int itemsTotal = o.value(QStringLiteral("items")).toObject().value(QStringLiteral("total")).toInt(-1);
            pl.totalTracks = (itemsTotal >= 0) ? itemsTotal : o.value(QStringLiteral("tracks")).toObject().value(QStringLiteral("total")).toInt(0);
            const QJsonArray imgs = o.value(QStringLiteral("images")).toArray();
            if (!imgs.isEmpty())
                pl.artworkUrl = resolveUrl(imgs.first().toObject().value(QStringLiteral("url")).toString());
            if (!pl.id.isEmpty())
                accum.append(pl);
        }
        const QString nextUrl = resolveUrl(root.value(QStringLiteral("next")).toString());
        if (!nextUrl.isEmpty() && remainingPages > 1) {
            fetchPlaylistsPage(nextUrl, std::move(accum), remainingPages - 1);
            return;
        }
        // Check Saved/Liked Songs (/me/tracks) so users can browse and play Liked Songs seamlessly
        sendAuthedRequest(QStringLiteral("GET"), m_cfg.apiBaseUrl + QStringLiteral("/me/tracks?limit=1"), {},
                          [this, accum = std::move(accum)](int lc, const QByteArray &lbytes, QNetworkReply::NetworkError lerr, const QString &) mutable {
            if (lerr == QNetworkReply::NoError && lc >= 200 && lc < 300) {
                const QJsonObject lobj = QJsonDocument::fromJson(lbytes).object();
                const int total = lobj.value(QStringLiteral("total")).toInt(lobj.value(QStringLiteral("items")).toArray().size());
                if (total > 0) {
                    SpotPlaylist liked;
                    liked.id = QStringLiteral("__liked__");
                    liked.uri = QStringLiteral("spotify:collection:tracks");
                    liked.name = QStringLiteral("Liked Songs");
                    liked.owner = m_cfg.userDisplayName;
                    liked.totalTracks = total;
                    accum.append(liked);
                }
            }
            Q_EMIT playlistsLoaded(true, accum, {});
        });
    });
}

void SpotClient::fetchPlaylistTracks(const QString &playlistId) {
    if (m_cfg.apiBaseUrl.isEmpty() || playlistId.isEmpty())
        return;
    if (playlistId == QLatin1String("__liked__")) {
        fetchTracksPage(QStringLiteral("playlist"),
                        m_cfg.apiBaseUrl + QStringLiteral("/me/tracks?limit=50"),
                        {},
                        4);
        return;
    }
    const QString enc = QString::fromUtf8(QUrl::toPercentEncoding(playlistId));
    const QString modernUrl = QStringLiteral("%1/playlists/%2/items?limit=50").arg(m_cfg.apiBaseUrl, enc);
    const QString legacyUrl = QStringLiteral("%1/playlists/%2/tracks?limit=50").arg(m_cfg.apiBaseUrl, enc);
    fetchTracksPage(QStringLiteral("playlist"), modernUrl, {}, 4, legacyUrl);
}

void SpotClient::fetchTracksPage(const QString &sourceTag,
                                 const QString &url,
                                 QVector<SpotTrack> accum,
                                 int remainingPages,
                                 const QString &fallbackLegacyUrl) {
    sendAuthedRequest(QStringLiteral("GET"), url, {},
                      [this, sourceTag, accum = std::move(accum), remainingPages, fallbackLegacyUrl](
                          int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) mutable {
        if ((code == 400 || code == 404) && !fallbackLegacyUrl.isEmpty()) {
            fetchTracksPage(sourceTag, fallbackLegacyUrl, std::move(accum), remainingPages, {});
            return;
        }
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (!accum.isEmpty())
                Q_EMIT tracksLoaded(sourceTag, true, accum, {});
            else
                Q_EMIT tracksLoaded(sourceTag, false, {}, parseSpotifyError(code, bytes, errStr));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        const QJsonArray items = root.value(QStringLiteral("items")).toArray();
        for (const QJsonValue &v : items) {
            const QJsonObject vo = v.toObject();
            const QJsonObject trObj = vo.contains(QStringLiteral("item"))
                                          ? vo.value(QStringLiteral("item")).toObject()
                                          : (vo.contains(QStringLiteral("track"))
                                                 ? vo.value(QStringLiteral("track")).toObject()
                                                 : vo);
            const SpotTrack t = parseTrackObject(trObj);
            if (!t.id.isEmpty())
                accum.append(t);
        }
        const QString nextUrl = resolveUrl(root.value(QStringLiteral("next")).toString());
        if (!nextUrl.isEmpty() && remainingPages > 1) {
            fetchTracksPage(sourceTag, nextUrl, std::move(accum), remainingPages - 1, {});
            return;
        }
        Q_EMIT tracksLoaded(sourceTag, true, accum, {});
    });
}

void SpotClient::fetchSavedAlbums() {
    if (m_cfg.apiBaseUrl.isEmpty())
        return;
    fetchAlbumsPage(m_cfg.apiBaseUrl + QStringLiteral("/me/albums?limit=30"), {}, 3);
}

void SpotClient::fetchAlbumsPage(const QString &url, QVector<SpotTrack> accum, int remainingPages) {
    sendAuthedRequest(QStringLiteral("GET"), url, {},
                      [this, accum = std::move(accum), remainingPages](
                          int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) mutable {
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (!accum.isEmpty())
                Q_EMIT tracksLoaded(QStringLiteral("albums"), true, accum, {});
            else
                Q_EMIT tracksLoaded(QStringLiteral("albums"), false, {}, parseSpotifyError(code, bytes, errStr));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        const QJsonArray items = root.value(QStringLiteral("items")).toArray();
        for (const QJsonValue &v : items) {
            const QJsonObject alb = v.toObject().contains(QStringLiteral("album"))
                                        ? v.toObject().value(QStringLiteral("album")).toObject()
                                        : v.toObject();
            const QString albName = alb.value(QStringLiteral("name")).toString();
            const QJsonArray imgs = alb.value(QStringLiteral("images")).toArray();
            const QString albArt = imgs.isEmpty() ? QString() : imgs.first().toObject().value(QStringLiteral("url")).toString();
            const QJsonArray tracks = alb.value(QStringLiteral("tracks")).toObject().value(QStringLiteral("items")).toArray();
            for (const QJsonValue &tv : tracks) {
                const SpotTrack t = parseTrackObject(tv.toObject(), albName, albArt);
                if (!t.id.isEmpty())
                    accum.append(t);
            }
        }
        const QString nextUrl = resolveUrl(root.value(QStringLiteral("next")).toString());
        if (!nextUrl.isEmpty() && remainingPages > 1) {
            fetchAlbumsPage(nextUrl, std::move(accum), remainingPages - 1);
            return;
        }
        Q_EMIT tracksLoaded(QStringLiteral("albums"), true, accum, {});
    });
}

void SpotClient::searchTracks(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty() || m_cfg.apiBaseUrl.isEmpty())
        return;
    QUrl u(m_cfg.apiBaseUrl + QStringLiteral("/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), trimmed);
    q.addQueryItem(QStringLiteral("type"), QStringLiteral("track"));
    q.addQueryItem(QStringLiteral("limit"), QStringLiteral("10")); // Spotify Web API dev-mode max limit=10
    u.setQuery(q);

    sendAuthedRequest(QStringLiteral("GET"), u.toString(), {},
                      [this](int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) {
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            Q_EMIT tracksLoaded(QStringLiteral("search"), false, {}, parseSpotifyError(code, bytes, errStr));
            return;
        }
        const QJsonArray items = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("tracks")).toObject().value(QStringLiteral("items")).toArray();
        QVector<SpotTrack> out;
        for (const QJsonValue &v : items) {
            const SpotTrack t = parseTrackObject(v.toObject());
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("search"), true, out, {});
    });
}

void SpotClient::fetchDevices() {
    if (m_cfg.apiBaseUrl.isEmpty())
        return;
    sendAuthedRequest(QStringLiteral("GET"), m_cfg.apiBaseUrl + QStringLiteral("/me/player/devices"), {},
                      [this](int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) {
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            Q_EMIT devicesLoaded(false, {}, parseSpotifyError(code, bytes, errStr));
            return;
        }
        const QJsonArray arr = QJsonDocument::fromJson(bytes).object().value(QStringLiteral("devices")).toArray();
        QVector<SpotDevice> out;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            SpotDevice d;
            d.id = o.value(QStringLiteral("id")).toString();
            d.name = o.value(QStringLiteral("name")).toString();
            d.type = o.value(QStringLiteral("type")).toString();
            d.isActive = o.value(QStringLiteral("is_active")).toBool(false);
            d.volumePercent = o.value(QStringLiteral("volume_percent")).toInt(80);
            if (!d.id.isEmpty())
                out.append(d);
        }
        Q_EMIT devicesLoaded(true, out, {});
    });
}

void SpotClient::fetchPlayerState() {
    if (m_cfg.apiBaseUrl.isEmpty())
        return;
    sendAuthedRequest(QStringLiteral("GET"), m_cfg.apiBaseUrl + QStringLiteral("/me/player"), {},
                      [this](int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) {
        if (code == 204) {
            Q_EMIT playerStateLoaded(true, SpotPlayerState{}, {});
            return;
        }
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            Q_EMIT playerStateLoaded(false, {}, parseSpotifyError(code, bytes, errStr));
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        SpotPlayerState st;
        st.hasActivePlayback = true;
        st.isPlaying = root.value(QStringLiteral("is_playing")).toBool(false);
        st.progressSeconds = root.value(QStringLiteral("progress_ms")).toDouble(0.0) / 1000.0;
        st.shuffleState = root.value(QStringLiteral("shuffle_state")).toBool(false);
        st.repeatState = root.value(QStringLiteral("repeat_state")).toString(QStringLiteral("off"));
        const QJsonObject dev = root.value(QStringLiteral("device")).toObject();
        st.deviceId = dev.value(QStringLiteral("id")).toString();
        st.deviceName = dev.value(QStringLiteral("name")).toString();
        st.volumePercent = dev.value(QStringLiteral("volume_percent")).toInt(-1);
        const QJsonObject item = root.value(QStringLiteral("item")).toObject();
        if (!item.isEmpty()) {
            st.track = parseTrackObject(item);
            st.durationSeconds = st.track.durationSeconds;
        }
        Q_EMIT playerStateLoaded(true, st, {});
    });
}

void SpotClient::transferPlayback(const QString &deviceId, bool startPlay) {
    if (m_cfg.apiBaseUrl.isEmpty() || deviceId.trimmed().isEmpty() || deviceId == QLatin1String("__local__"))
        return;
    QJsonObject body;
    QJsonArray ids;
    ids.append(deviceId.trimmed());
    body.insert(QStringLiteral("device_ids"), ids);
    body.insert(QStringLiteral("play"), startPlay);
    sendConnectCommand(QStringLiteral("PUT"),
                       QStringLiteral("/me/player"),
                       QJsonDocument(body).toJson(QJsonDocument::Compact),
                       false);
}

void SpotClient::sendConnectCommand(const QString &method,
                                    const QString &path,
                                    const QByteArray &jsonBody,
                                    bool appendPreferredDevice) {
    if (m_cfg.apiBaseUrl.isEmpty())
        return;
    const QString url = appendPreferredDevice
                            ? connectPathWithDevice(path)
                            : (path.startsWith(QLatin1Char('/')) ? (m_cfg.apiBaseUrl + path) : path);
    sendAuthedRequest(method, url, jsonBody,
                      [this, path](int code, const QByteArray &bytes, QNetworkReply::NetworkError err, const QString &errStr) {
        const bool ok = (err == QNetworkReply::NoError && code >= 200 && code < 300);
        Q_EMIT connectCommandResult(path, ok, ok ? QString() : parseSpotifyError(code, bytes, errStr));
    });
}

void SpotClient::requestArtwork(const QString &cacheKey, const QString &url) {
    if (cacheKey.isEmpty() || url.isEmpty())
        return;
    const QString path = SpotConfigStore::coverCacheDir() + QLatin1Char('/') + sanitizeKey(cacheKey) + QStringLiteral(".img");
    if (QFileInfo::exists(path)) {
        QPixmap px;
        if (px.load(path)) {
            Q_EMIT artworkReady(cacheKey, px);
            return;
        }
    }
    if (m_inflightArt.contains(cacheKey))
        return;
    m_inflightArt.insert(cacheKey);
    // Never forward Spotify Bearer Authorization to public CDN hosts (i.scdn.co)
    QNetworkReply *reply = m_nam->get(makeRequest(url, {}, false, false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey, path]() {
        m_inflightArt.remove(cacheKey);
        const QByteArray bytes = reply->readAll();
        const auto err = reply->error();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || bytes.isEmpty())
            return;
        QPixmap px;
        if (px.loadFromData(bytes)) {
            QSaveFile f(path);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(bytes);
                f.commit();
            }
            Q_EMIT artworkReady(cacheKey, px);
        }
    });
}

} // namespace duospot
