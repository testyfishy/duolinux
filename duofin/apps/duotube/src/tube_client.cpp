#include "tube_client.h"
#include "duo_osk.h"
#include "tube_config.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>

namespace duotube {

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

QString normalizeVideoId(QString id) {
    const int idx = id.indexOf(QStringLiteral("v="));
    if (idx >= 0) {
        id = id.mid(idx + 2);
        const int amp = id.indexOf(QLatin1Char('&'));
        if (amp >= 0) id = id.left(amp);
    }
    if (id.startsWith(QStringLiteral("/watch/")))
        id = id.mid(7);
    return id.trimmed();
}

} // namespace

TubeClient::TubeClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {}

void TubeClient::setConfig(const TubeConfig &cfg) {
    m_cfg = cfg;
    while (m_cfg.serverUrl.endsWith(QLatin1Char('/')))
        m_cfg.serverUrl.chop(1);
}

bool TubeClient::isYtDlpAvailable() {
    return !QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty();
}

QString TubeClient::resolveUrl(const QString &href) const {
    if (href.isEmpty())
        return {};
    const QUrl u(href);
    if (!u.isRelative())
        return href;
    return QUrl(m_cfg.serverUrl + QLatin1Char('/')).resolved(u).toString();
}

QNetworkRequest TubeClient::makeRequest(const QString &url) const {
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(12000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json, */*");
    return req;
}

void TubeClient::probeServer(const QString &rawUrl) {
    const QStringList candidates = duoshared::buildServerUrlCandidates(rawUrl);
    if (candidates.isEmpty()) {
        Q_EMIT serverProbed(false, {}, QStringLiteral("Enter a Piped / Invidious URL or choose local yt-dlp mode"));
        return;
    }
    probeCandidates(candidates, 0, {});
}

void TubeClient::probeCandidates(const QStringList &candidates, int index, const QString &firstError) {
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverProbed(false, {}, firstError);
        return;
    }
    const QString candidate = candidates.at(index);
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/trending?region=US"));
    req.setTransferTimeout(6000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && !body.isEmpty()) {
            Q_EMIT serverProbed(true, candidate, QStringLiteral("Piped/Invidious music API reachable"));
            return;
        }

        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, reason) : firstError;
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, primary);
            return;
        }
        Q_EMIT serverProbed(false, candidate, primary);
    });
}

TubeTrack TubeClient::parseTrackObject(const QJsonObject &obj) const {
    TubeTrack t;
    QString rawUrl = obj.value(QStringLiteral("url")).toString();
    t.id = obj.value(QStringLiteral("id")).toString();
    if (t.id.isEmpty())
        t.id = obj.value(QStringLiteral("videoId")).toString();
    if (t.id.isEmpty() && !rawUrl.isEmpty())
        t.id = normalizeVideoId(rawUrl);

    t.title = obj.value(QStringLiteral("title")).toString();
    t.artist = obj.value(QStringLiteral("uploaderName")).toString();
    if (t.artist.isEmpty())
        t.artist = obj.value(QStringLiteral("author")).toString();
    if (t.artist.isEmpty())
        t.artist = obj.value(QStringLiteral("channel")).toString();
    t.album = obj.value(QStringLiteral("uploader")).toString();
    t.artworkUrl = resolveUrl(obj.value(QStringLiteral("thumbnail")).toString());
    if (t.artworkUrl.isEmpty()) {
        const QJsonArray thumbs = obj.value(QStringLiteral("videoThumbnails")).toArray();
        if (!thumbs.isEmpty())
            t.artworkUrl = resolveUrl(thumbs.first().toObject().value(QStringLiteral("url")).toString());
    }
    t.durationSeconds = obj.value(QStringLiteral("duration")).toDouble(0.0);
    if (t.durationSeconds <= 0.0)
        t.durationSeconds = obj.value(QStringLiteral("lengthSeconds")).toDouble(0.0);
    t.streamUrl = resolveUrl(obj.value(QStringLiteral("streamUrl")).toString());
    return t;
}

void TubeClient::fetchTrending() {
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        searchViaYtDlp(QStringLiteral("ytsearch8:top music tracks"));
        return;
    }
    if (m_cfg.serverUrl.isEmpty()) {
        Q_EMIT tracksLoaded(QStringLiteral("trending"), false, {}, QStringLiteral("No backend configured"));
        return;
    }
    const QString url = QStringLiteral("%1/trending?region=%2")
                            .arg(m_cfg.serverUrl, QString::fromUtf8(QUrl::toPercentEncoding(m_cfg.region)));
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT tracksLoaded(QStringLiteral("trending"), false, {}, errStr);
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("items")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject());
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("trending"), true, out, {});
    });
}

void TubeClient::fetchPlaylists() {
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp || m_cfg.serverUrl.isEmpty()) {
        Q_EMIT playlistsLoaded(true, {}, {});
        return;
    }
    QNetworkReply *reply = m_nam->get(makeRequest(m_cfg.serverUrl + QStringLiteral("/playlists")));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT playlistsLoaded(false, {}, errStr);
            return;
        }
        const QJsonArray arr = QJsonDocument::fromJson(bytes).array();
        QVector<TubePlaylist> out;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            TubePlaylist pl;
            pl.id = o.value(QStringLiteral("id")).toString();
            pl.name = o.value(QStringLiteral("name")).toString();
            pl.thumbnailUrl = resolveUrl(o.value(QStringLiteral("thumbnail")).toString());
            pl.trackCount = o.value(QStringLiteral("videos")).toInt(0);
            if (!pl.id.isEmpty())
                out.append(pl);
        }
        Q_EMIT playlistsLoaded(true, out, {});
    });
}

void TubeClient::fetchPlaylistTracks(const QString &playlistId) {
    if (m_cfg.serverUrl.isEmpty() || playlistId.isEmpty())
        return;
    const QString url = QStringLiteral("%1/playlists/%2").arg(m_cfg.serverUrl, playlistId);
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT tracksLoaded(QStringLiteral("playlist"), false, {}, errStr);
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
        const QJsonArray arr = obj.value(QStringLiteral("relatedStreams")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject());
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("playlist"), true, out, {});
    });
}

void TubeClient::searchTracks(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        searchViaYtDlp(QStringLiteral("ytsearch10:") + trimmed);
        return;
    }
    QUrl u(m_cfg.serverUrl + QStringLiteral("/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), trimmed);
    q.addQueryItem(QStringLiteral("filter"), QStringLiteral("music_songs"));
    u.setQuery(q);
    QNetworkReply *reply = m_nam->get(makeRequest(u.toString()));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT tracksLoaded(QStringLiteral("search"), false, {}, errStr);
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("items")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject());
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("search"), true, out, {});
    });
}

void TubeClient::searchViaYtDlp(const QString &query) {
    if (!isYtDlpAvailable()) {
        Q_EMIT tracksLoaded(QStringLiteral("search"), false, {}, QStringLiteral("yt-dlp is not installed on device"));
        return;
    }
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus) {
        const QByteArray outBytes = proc->readAllStandardOutput();
        const QByteArray errBytes = proc->readAllStandardError();
        proc->deleteLater();
        if (exitCode != 0) {
            Q_EMIT tracksLoaded(QStringLiteral("search"), false, {}, QString::fromUtf8(errBytes).trimmed());
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(outBytes).object();
        const QJsonArray entries = root.value(QStringLiteral("entries")).toArray();
        QVector<TubeTrack> tracks;
        for (const QJsonValue &v : entries) {
            const QJsonObject o = v.toObject();
            TubeTrack t;
            t.id = o.value(QStringLiteral("id")).toString();
            t.title = o.value(QStringLiteral("title")).toString();
            t.artist = o.value(QStringLiteral("channel")).toString();
            if (t.artist.isEmpty())
                t.artist = o.value(QStringLiteral("uploader")).toString();
            t.artworkUrl = o.value(QStringLiteral("thumbnail")).toString();
            t.durationSeconds = o.value(QStringLiteral("duration")).toDouble(0.0);
            if (!t.id.isEmpty())
                tracks.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("search"), true, tracks, {});
    });
    proc->start(QStringLiteral("yt-dlp"),
                {QStringLiteral("--dump-single-json"), QStringLiteral("--flat-playlist"),
                 QStringLiteral("--no-warnings"), query});
}

void TubeClient::resolveAudioStream(const TubeTrack &track) {
    if (!track.streamUrl.isEmpty()) {
        Q_EMIT streamResolved(track, true, track.streamUrl, {});
        return;
    }
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        resolveViaYtDlp(track);
        return;
    }
    const QString url = QStringLiteral("%1/streams/%2").arg(m_cfg.serverUrl, track.id);
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, track]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT streamResolved(track, false, {}, errStr);
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
        const QJsonArray streams = obj.value(QStringLiteral("audioStreams")).toArray();
        QString bestUrl;
        int bestBitrate = -1;
        for (const QJsonValue &v : streams) {
            const QJsonObject so = v.toObject();
            const QString u = resolveUrl(so.value(QStringLiteral("url")).toString());
            const int br = so.value(QStringLiteral("bitrate")).toInt(0);
            if (!u.isEmpty() && br >= bestBitrate) {
                bestBitrate = br;
                bestUrl = u;
            }
        }
        if (bestUrl.isEmpty())
            bestUrl = resolveUrl(obj.value(QStringLiteral("hls")).toString());
        if (bestUrl.isEmpty()) {
            Q_EMIT streamResolved(track, false, {}, QStringLiteral("No playable audio stream returned"));
            return;
        }
        Q_EMIT streamResolved(track, true, bestUrl, {});
    });
}

void TubeClient::resolveViaYtDlp(const TubeTrack &track) {
    if (!isYtDlpAvailable()) {
        Q_EMIT streamResolved(track, false, {}, QStringLiteral("yt-dlp is not installed"));
        return;
    }
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::finished, this, [this, proc, track](int exitCode, QProcess::ExitStatus) {
        const QString url = QString::fromUtf8(proc->readAllStandardOutput()).trimmed().section(QLatin1Char('\n'), 0, 0);
        const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        proc->deleteLater();
        if (exitCode != 0 || url.isEmpty()) {
            Q_EMIT streamResolved(track, false, {}, err.isEmpty() ? QStringLiteral("yt-dlp failed") : err);
            return;
        }
        Q_EMIT streamResolved(track, true, url, {});
    });
    proc->start(QStringLiteral("yt-dlp"),
                {QStringLiteral("-f"), QStringLiteral("bestaudio/best"),
                 QStringLiteral("-g"), QStringLiteral("--no-playlist"),
                 QStringLiteral("https://music.youtube.com/watch?v=") + track.id});
}

void TubeClient::requestArtwork(const QString &cacheKey, const QString &url) {
    if (cacheKey.isEmpty() || url.isEmpty())
        return;
    const QString path = TubeConfigStore::coverCacheDir() + QLatin1Char('/') + sanitizeKey(cacheKey) + QStringLiteral(".img");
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
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey, path]() {
        m_inflightArt.remove(cacheKey);
        const QByteArray bytes = reply->readAll();
        const auto err = reply->error();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || bytes.isEmpty())
            return;
        QPixmap px;
        if (px.loadFromData(bytes)) {
            QFile f(path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(bytes);
            Q_EMIT artworkReady(cacheKey, px);
        }
    });
}

} // namespace duotube
