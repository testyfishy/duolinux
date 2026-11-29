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
#include <QRegularExpression>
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

QString normalizeChannelId(const QString &urlOrId) {
    QString s = urlOrId.trimmed();
    if (s.startsWith(QStringLiteral("/channel/")))
        s = s.mid(9);
    const int slash = s.indexOf(QLatin1Char('/'));
    if (slash > 0 && !s.startsWith(QStringLiteral("UC")))
        s = s.left(slash);
    return s.trimmed();
}

int parseHeightLabel(const QJsonObject &so) {
    const int h = so.value(QStringLiteral("height")).toInt(0);
    if (h > 0)
        return h;
    const QString q = so.value(QStringLiteral("quality")).toString();
    const QString res = so.value(QStringLiteral("resolution")).toString();
    const QString combined = q.isEmpty() ? res : q;
    static const QRegularExpression re(QStringLiteral("(\\d{3,4})p?"));
    const auto m = re.match(combined);
    if (m.hasMatch())
        return m.captured(1).toInt();
    return 0;
}

bool isJsonArrayOrObject(const QByteArray &bytes) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    return err.error == QJsonParseError::NoError && (doc.isArray() || doc.isObject());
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
        Q_EMIT serverProbed(false, {}, {}, QStringLiteral("Enter a Piped / Invidious URL or choose local yt-dlp mode"));
        return;
    }
    probeCandidates(candidates, 0, {});
}

void TubeClient::probeCandidates(const QStringList &candidates, int index, const QString &firstError) {
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverProbed(false, {}, {}, firstError);
        return;
    }
    const QString candidate = candidates.at(index);
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/trending?region=US"));
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && isJsonArrayOrObject(body)) {
            m_cfg.apiFlavor = QStringLiteral("piped");
            Q_EMIT serverProbed(true, candidate, QStringLiteral("piped"),
                                QStringLiteral("Piped API reachable (%1)").arg(candidate));
            return;
        }
        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, reason) : firstError;

        // If TCP/HTTP spoke (or returned 404 for /trending), try Invidious /api/v1/trending before advancing scheme/candidate
        if (code > 0) {
            probeInvidiousFallback(candidates, index, candidate, primary);
            return;
        }
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, primary);
            return;
        }
        Q_EMIT serverProbed(false, candidate, {}, primary);
    });
}

void TubeClient::probeInvidiousFallback(const QStringList &candidates, int index, const QString &candidate, const QString &firstError) {
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/api/v1/trending?region=US"));
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && isJsonArrayOrObject(body)) {
            m_cfg.apiFlavor = QStringLiteral("invidious");
            Q_EMIT serverProbed(true, candidate, QStringLiteral("invidious"),
                                QStringLiteral("Invidious API reachable (%1)").arg(candidate));
            return;
        }
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, firstError);
            return;
        }
        Q_EMIT serverProbed(false, candidate, {}, firstError);
    });
}

TubeTrack TubeClient::parseTrackObject(const QJsonObject &obj) const {
    TubeTrack t;
    const QString rawUrl = obj.value(QStringLiteral("url")).toString();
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

    t.channelUrl = obj.value(QStringLiteral("uploaderUrl")).toString();
    if (t.channelUrl.isEmpty())
        t.channelUrl = obj.value(QStringLiteral("authorUrl")).toString();
    t.channelId = obj.value(QStringLiteral("uploaderId")).toString();
    if (t.channelId.isEmpty())
        t.channelId = obj.value(QStringLiteral("authorId")).toString();
    if (t.channelId.isEmpty() && !t.channelUrl.isEmpty())
        t.channelId = normalizeChannelId(t.channelUrl);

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
    t.views = obj.value(QStringLiteral("views")).toInteger(-1);
    if (t.views < 0)
        t.views = obj.value(QStringLiteral("viewCount")).toInteger(-1);
    t.isShort = obj.value(QStringLiteral("isShort")).toBool(false);
    t.streamUrl = resolveUrl(obj.value(QStringLiteral("streamUrl")).toString());
    t.videoUrl = resolveUrl(obj.value(QStringLiteral("videoUrl")).toString());
    return t;
}

void TubeClient::fetchTrending() {
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        const QString q = m_cfg.musicOnlyMode
                              ? QStringLiteral("ytsearch8:top music tracks")
                              : QStringLiteral("ytsearch8:featured tech science music videos");
        searchViaYtDlp(QStringLiteral("trending"), q);
        return;
    }
    if (m_cfg.serverUrl.isEmpty()) {
        Q_EMIT tracksLoaded(QStringLiteral("trending"), false, {}, QStringLiteral("No backend configured"));
        return;
    }

    QUrl u;
    if (m_cfg.apiFlavor == QLatin1String("invidious")) {
        u = QUrl(m_cfg.serverUrl + QStringLiteral("/api/v1/trending"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("region"), m_cfg.region);
        if (m_cfg.musicOnlyMode)
            q.addQueryItem(QStringLiteral("type"), QStringLiteral("music"));
        u.setQuery(q);
    } else {
        u = QUrl(QStringLiteral("%1/trending?region=%2")
                     .arg(m_cfg.serverUrl, QString::fromUtf8(QUrl::toPercentEncoding(m_cfg.region))));
    }

    QNetworkReply *reply = m_nam->get(makeRequest(u.toString()));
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
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp ||
        m_cfg.serverUrl.isEmpty() ||
        m_cfg.apiFlavor == QLatin1String("invidious")) {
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
    const QString url = (m_cfg.apiFlavor == QLatin1String("invidious"))
                            ? QStringLiteral("%1/api/v1/playlists/%2").arg(m_cfg.serverUrl, playlistId)
                            : QStringLiteral("%1/playlists/%2").arg(m_cfg.serverUrl, playlistId);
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
        const QJsonArray arr = obj.contains(QStringLiteral("videos"))
                                   ? obj.value(QStringLiteral("videos")).toArray()
                                   : obj.value(QStringLiteral("relatedStreams")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject());
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("playlist"), true, out, {});
    });
}

void TubeClient::fetchChannelVideos(const QString &channelId) {
    if (channelId.isEmpty())
        return;
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        searchViaYtDlp(QStringLiteral("channel"),
                       QStringLiteral("https://www.youtube.com/channel/") + channelId + QStringLiteral("/videos"));
        return;
    }
    if (m_cfg.serverUrl.isEmpty())
        return;
    const QString url = (m_cfg.apiFlavor == QLatin1String("invidious"))
                            ? QStringLiteral("%1/api/v1/channels/%2/videos").arg(m_cfg.serverUrl, channelId)
                            : QStringLiteral("%1/channel/%2").arg(m_cfg.serverUrl, channelId);
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT tracksLoaded(QStringLiteral("channel"), false, {}, errStr);
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        QJsonArray arr;
        if (doc.isObject()) {
            const QJsonObject obj = doc.object();
            arr = obj.contains(QStringLiteral("videos"))
                      ? obj.value(QStringLiteral("videos")).toArray()
                      : obj.value(QStringLiteral("relatedStreams")).toArray();
        } else if (doc.isArray()) {
            arr = doc.array();
        }
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject());
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("channel"), true, out, {});
    });
}

void TubeClient::searchTracks(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        const QString prefix = QStringLiteral("ytsearch10:");
        searchViaYtDlp(QStringLiteral("search"),
                       m_cfg.musicOnlyMode ? (prefix + trimmed + QStringLiteral(" official audio")) : (prefix + trimmed));
        return;
    }

    QUrl u;
    if (m_cfg.apiFlavor == QLatin1String("invidious")) {
        u = QUrl(m_cfg.serverUrl + QStringLiteral("/api/v1/search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), trimmed);
        q.addQueryItem(QStringLiteral("type"), QStringLiteral("video"));
        u.setQuery(q);
    } else {
        u = QUrl(m_cfg.serverUrl + QStringLiteral("/search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), trimmed);
        q.addQueryItem(QStringLiteral("filter"),
                       m_cfg.musicOnlyMode ? QStringLiteral("music_songs") : QStringLiteral("videos"));
        u.setQuery(q);
    }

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

void TubeClient::searchViaYtDlp(const QString &sourceTag, const QString &query) {
    if (!isYtDlpAvailable()) {
        Q_EMIT tracksLoaded(sourceTag, false, {}, QStringLiteral("yt-dlp is not installed on device"));
        return;
    }
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::finished, this, [this, proc, sourceTag](int exitCode, QProcess::ExitStatus) {
        const QByteArray outBytes = proc->readAllStandardOutput();
        const QByteArray errBytes = proc->readAllStandardError();
        proc->deleteLater();
        if (exitCode != 0) {
            Q_EMIT tracksLoaded(sourceTag, false, {}, QString::fromUtf8(errBytes).trimmed());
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
            t.channelId = o.value(QStringLiteral("channel_id")).toString();
            t.channelUrl = o.value(QStringLiteral("channel_url")).toString();
            t.artworkUrl = o.value(QStringLiteral("thumbnail")).toString();
            t.durationSeconds = o.value(QStringLiteral("duration")).toDouble(0.0);
            if (!t.id.isEmpty())
                tracks.append(t);
        }
        Q_EMIT tracksLoaded(sourceTag, true, tracks, {});
    });
    proc->start(QStringLiteral("yt-dlp"),
                {QStringLiteral("--dump-single-json"), QStringLiteral("--flat-playlist"),
                 QStringLiteral("--playlist-end"), QStringLiteral("12"),
                 QStringLiteral("--no-warnings"), query});
}

ResolvedPlayback TubeClient::parsePipedStreamResponse(const TubeTrack &track, const QJsonObject &obj, bool audioOnly) const {
    ResolvedPlayback pb;
    pb.track = track;
    pb.isVideo = !audioOnly;

    if (pb.track.title.isEmpty())
        pb.track.title = obj.value(QStringLiteral("title")).toString();
    if (pb.track.artist.isEmpty())
        pb.track.artist = obj.value(QStringLiteral("uploader")).toString();
    if (pb.track.channelUrl.isEmpty())
        pb.track.channelUrl = obj.value(QStringLiteral("uploaderUrl")).toString();
    if (pb.track.channelId.isEmpty() && !pb.track.channelUrl.isEmpty())
        pb.track.channelId = normalizeChannelId(pb.track.channelUrl);

    for (const QJsonValue &cv : obj.value(QStringLiteral("chapters")).toArray()) {
        const QJsonObject co = cv.toObject();
        TubeChapter ch;
        ch.title = co.value(QStringLiteral("title")).toString();
        ch.startSeconds = co.value(QStringLiteral("start")).toDouble(0.0);
        if (!ch.title.isEmpty())
            pb.chapters.append(ch);
    }
    for (const QJsonValue &rv : obj.value(QStringLiteral("relatedStreams")).toArray()) {
        const TubeTrack rt = parseTrackObject(rv.toObject());
        if (!rt.id.isEmpty())
            pb.related.append(rt);
    }

    // Best audio stream (for audioOnly mode or pairing with videoOnly DASH video)
    QString bestAudio;
    int bestAudioScore = -1;
    for (const QJsonValue &av : obj.value(QStringLiteral("audioStreams")).toArray()) {
        const QJsonObject ao = av.toObject();
        const QString u = resolveUrl(ao.value(QStringLiteral("url")).toString());
        if (u.isEmpty())
            continue;
        int score = ao.value(QStringLiteral("bitrate")).toInt(0);
        if (ao.value(QStringLiteral("mimeType")).toString().contains(QLatin1String("mp4")))
            score += 50000;
        if (score >= bestAudioScore) {
            bestAudioScore = score;
            bestAudio = u;
        }
    }

    if (audioOnly) {
        pb.primaryUrl = bestAudio.isEmpty() ? resolveUrl(obj.value(QStringLiteral("hls")).toString()) : bestAudio;
        return pb;
    }

    // Video mode: prefer progressive <= maxVideoHeight, else adaptive video <= maxVideoHeight paired with bestAudio
    const int capH = m_cfg.maxVideoHeight;
    QString bestProgUrl;
    int bestProgH = -1;
    QString bestDashUrl;
    int bestDashH = -1;
    QString fallbackAnyUrl;
    int fallbackAnyH = 99999;

    for (const QJsonValue &vv : obj.value(QStringLiteral("videoStreams")).toArray()) {
        const QJsonObject vo = vv.toObject();
        const QString u = resolveUrl(vo.value(QStringLiteral("url")).toString());
        if (u.isEmpty())
            continue;
        const int h = parseHeightLabel(vo);
        const bool videoOnly = vo.value(QStringLiteral("videoOnly")).toBool(false);
        const QString mime = vo.value(QStringLiteral("mimeType")).toString();
        const int codecBonus = mime.contains(QLatin1String("mp4")) ? 1 : 0;

        if (h > 0 && h <= capH) {
            const int score = h * 10 + codecBonus;
            if (!videoOnly && score > bestProgH) {
                bestProgH = score;
                bestProgUrl = u;
            } else if (videoOnly && score > bestDashH) {
                bestDashH = score;
                bestDashUrl = u;
            }
        }
        if (h > 0 && h < fallbackAnyH) {
            fallbackAnyH = h;
            fallbackAnyUrl = u;
        } else if (fallbackAnyUrl.isEmpty()) {
            fallbackAnyUrl = u;
        }
    }

    if (!bestProgUrl.isEmpty() && bestProgH >= bestDashH - 1) {
        pb.primaryUrl = bestProgUrl;
    } else if (!bestDashUrl.isEmpty()) {
        pb.primaryUrl = bestDashUrl;
        pb.separateAudioUrl = bestAudio;
    } else if (!bestProgUrl.isEmpty()) {
        pb.primaryUrl = bestProgUrl;
    } else {
        pb.primaryUrl = fallbackAnyUrl;
        if (!pb.primaryUrl.isEmpty())
            pb.separateAudioUrl = bestAudio;
    }
    if (pb.primaryUrl.isEmpty()) {
        pb.primaryUrl = resolveUrl(obj.value(QStringLiteral("hls")).toString());
    }
    return pb;
}

ResolvedPlayback TubeClient::parseInvidiousStreamResponse(const TubeTrack &track, const QJsonObject &obj, bool audioOnly) const {
    ResolvedPlayback pb;
    pb.track = track;
    pb.isVideo = !audioOnly;

    if (pb.track.title.isEmpty())
        pb.track.title = obj.value(QStringLiteral("title")).toString();
    if (pb.track.artist.isEmpty())
        pb.track.artist = obj.value(QStringLiteral("author")).toString();
    if (pb.track.channelId.isEmpty())
        pb.track.channelId = obj.value(QStringLiteral("authorId")).toString();

    for (const QJsonValue &rv : obj.value(QStringLiteral("recommendedVideos")).toArray()) {
        const TubeTrack rt = parseTrackObject(rv.toObject());
        if (!rt.id.isEmpty())
            pb.related.append(rt);
    }

    QString bestAudio;
    int bestAudioBr = -1;
    QString bestDashVideo;
    int bestDashH = -1;
    const int capH = m_cfg.maxVideoHeight;

    for (const QJsonValue &fv : obj.value(QStringLiteral("adaptiveFormats")).toArray()) {
        const QJsonObject fo = fv.toObject();
        const QString u = resolveUrl(fo.value(QStringLiteral("url")).toString());
        const QString typ = fo.value(QStringLiteral("type")).toString();
        if (u.isEmpty())
            continue;
        if (typ.startsWith(QLatin1String("audio/"))) {
            const int br = fo.value(QStringLiteral("bitrate")).toString().toInt();
            if (br >= bestAudioBr) {
                bestAudioBr = br;
                bestAudio = u;
            }
        } else if (typ.startsWith(QLatin1String("video/"))) {
            const int h = parseHeightLabel(fo);
            if (h > 0 && h <= capH && h >= bestDashH) {
                bestDashH = h;
                bestDashVideo = u;
            }
        }
    }

    QString bestProg;
    int bestProgH = -1;
    for (const QJsonValue &fv : obj.value(QStringLiteral("formatStreams")).toArray()) {
        const QJsonObject fo = fv.toObject();
        const QString u = resolveUrl(fo.value(QStringLiteral("url")).toString());
        if (u.isEmpty())
            continue;
        const int h = parseHeightLabel(fo);
        if (h <= capH && h >= bestProgH) {
            bestProgH = h;
            bestProg = u;
        }
    }

    if (audioOnly) {
        pb.primaryUrl = bestAudio.isEmpty() ? bestProg : bestAudio;
        return pb;
    }
    if (!bestProg.isEmpty() && bestProgH >= bestDashH) {
        pb.primaryUrl = bestProg;
    } else if (!bestDashVideo.isEmpty()) {
        pb.primaryUrl = bestDashVideo;
        pb.separateAudioUrl = bestAudio;
    } else {
        pb.primaryUrl = bestProg;
    }
    if (pb.primaryUrl.isEmpty())
        pb.primaryUrl = resolveUrl(obj.value(QStringLiteral("hlsUrl")).toString());
    return pb;
}

void TubeClient::resolveStream(const TubeTrack &track, bool forceAudioOnly) {
    const bool audioOnly = forceAudioOnly || m_cfg.musicOnlyMode;

    if (!audioOnly && !track.videoUrl.isEmpty()) {
        ResolvedPlayback pb;
        pb.track = track;
        pb.primaryUrl = track.videoUrl;
        pb.separateAudioUrl = track.audioUrl;
        pb.isVideo = true;
        pb.chapters = track.chapters;
        Q_EMIT playbackResolved(pb, true, {});
        return;
    }
    if (audioOnly && !track.streamUrl.isEmpty()) {
        ResolvedPlayback pb;
        pb.track = track;
        pb.primaryUrl = track.streamUrl;
        pb.isVideo = false;
        pb.chapters = track.chapters;
        Q_EMIT playbackResolved(pb, true, {});
        return;
    }

    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp) {
        resolveViaYtDlp(track, audioOnly);
        return;
    }

    const QString url = (m_cfg.apiFlavor == QLatin1String("invidious"))
                            ? QStringLiteral("%1/api/v1/videos/%2").arg(m_cfg.serverUrl, track.id)
                            : QStringLiteral("%1/streams/%2").arg(m_cfg.serverUrl, track.id);

    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, track, audioOnly]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError) {
            Q_EMIT playbackResolved({}, false, errStr);
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
        const ResolvedPlayback pb = (m_cfg.apiFlavor == QLatin1String("invidious"))
                                        ? parseInvidiousStreamResponse(track, obj, audioOnly)
                                        : parsePipedStreamResponse(track, obj, audioOnly);
        if (pb.primaryUrl.isEmpty()) {
            Q_EMIT playbackResolved(pb, false, QStringLiteral("No playable stream returned"));
            return;
        }
        Q_EMIT playbackResolved(pb, true, {});
    });
}

void TubeClient::resolveViaYtDlp(const TubeTrack &track, bool audioOnly) {
    if (!isYtDlpAvailable()) {
        Q_EMIT playbackResolved({}, false, QStringLiteral("yt-dlp is not installed"));
        return;
    }
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::finished, this, [this, proc, track, audioOnly](int exitCode, QProcess::ExitStatus) {
        const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
        const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        proc->deleteLater();
        const QStringList lines = out.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        if (exitCode != 0 || lines.isEmpty()) {
            Q_EMIT playbackResolved({}, false, err.isEmpty() ? QStringLiteral("yt-dlp extraction failed") : err);
            return;
        }
        ResolvedPlayback pb;
        pb.track = track;
        pb.isVideo = !audioOnly;
        pb.primaryUrl = lines.at(0).trimmed();
        if (!audioOnly && lines.size() >= 2)
            pb.separateAudioUrl = lines.at(1).trimmed();
        Q_EMIT playbackResolved(pb, true, {});
    });

    const QString fmt = audioOnly
                            ? QStringLiteral("bestaudio[ext=m4a]/bestaudio/best")
                            : QStringLiteral("bestvideo[height<=%1][vcodec^=avc1]+bestaudio[ext=m4a]/"
                                             "bestvideo[height<=%1]+bestaudio/"
                                             "best[height<=%1]/best")
                                  .arg(m_cfg.maxVideoHeight);
    const QString watchUrl = (audioOnly ? QStringLiteral("https://music.youtube.com/watch?v=")
                                        : QStringLiteral("https://www.youtube.com/watch?v=")) +
                             track.id;

    proc->start(QStringLiteral("yt-dlp"),
                {QStringLiteral("-f"), fmt, QStringLiteral("-g"), QStringLiteral("--no-playlist"), watchUrl});
}

void TubeClient::fetchSponsorSegments(const QString &videoId) {
    if (!m_cfg.sponsorBlockEnabled || videoId.isEmpty() || m_cfg.sponsorBlockServer.trimmed().isEmpty())
        return;
    QString base = m_cfg.sponsorBlockServer.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);

    QUrl u(base + QStringLiteral("/api/skipSegments"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("videoID"), videoId);
    q.addQueryItem(QStringLiteral("categories"), QStringLiteral("[\"sponsor\",\"selfpromo\"]"));
    u.setQuery(q);

    QNetworkRequest req = makeRequest(u.toString());
    req.setTransferTimeout(4000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, videoId]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code != 200)
            return;
        QVector<TubeSponsorSegment> segs;
        for (const QJsonValue &v : QJsonDocument::fromJson(bytes).array()) {
            const QJsonObject o = v.toObject();
            const QJsonArray range = o.value(QStringLiteral("segment")).toArray();
            if (range.size() >= 2) {
                TubeSponsorSegment s;
                s.startSec = range.at(0).toDouble(0.0);
                s.endSec = range.at(1).toDouble(0.0);
                s.category = o.value(QStringLiteral("category")).toString();
                if (s.endSec > s.startSec + 0.5)
                    segs.append(s);
            }
        }
        if (!segs.isEmpty())
            Q_EMIT sponsorSegmentsLoaded(videoId, segs);
    });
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
