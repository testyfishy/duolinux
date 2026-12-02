#include "jellyfin_client.h"
#include "config.h"
#include "duo_osk.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>

namespace duofin {

namespace {

constexpr int kImageCacheMaxBytes = 64 * 1024 * 1024;
constexpr qint64 kTicksPerSecond = 10000000LL;

QString codecToSubExt(const QString &codec) {
    const QString low = codec.toLower();
    if (low == QLatin1String("subrip") || low == QLatin1String("srt"))
        return QStringLiteral("srt");
    if (low == QLatin1String("ass") || low == QLatin1String("ssa"))
        return QStringLiteral("ass");
    if (low == QLatin1String("vtt") || low == QLatin1String("webvtt"))
        return QStringLiteral("vtt");
    return low.isEmpty() ? QStringLiteral("srt") : low;
}

QVector<ChapterInfo> parseChapters(const QJsonArray &arr) {
    QVector<ChapterInfo> out;
    out.reserve(arr.size());
    for (int i = 0; i < arr.size(); ++i) {
        const auto obj = arr[i].toObject();
        ChapterInfo ch;
        ch.name = obj.value(QStringLiteral("Name")).toString();
        if (ch.name.isEmpty())
            ch.name = QStringLiteral("Chapter %1").arg(i + 1);
        ch.startSeconds = obj.value(QStringLiteral("StartPositionTicks")).toDouble(0.0) /
                          static_cast<double>(kTicksPerSecond);
        out.append(ch);
    }
    return out;
}

QJsonObject buildDeviceProfile(int maxBitrateMbps) {
    // Hardware-matched profile for Retroid Pocket Duo Lite:
    // DSI-1 top display is 1920x1080 SDR; Qualcomm Venus AR50 hardware-decodes H.264/HEVC/VP8/VP9
    // (no HW AV1 decoder). Capping resolution to 1920x1080 lets <=1080p streams Direct Play while
    // automatically downscaling 4K/AV1/remuxes cleanly on the server.
    QJsonArray directProfiles;
    for (const char *cont : {"mp4", "m4v", "mkv", "webm", "mov", "avi", "ts", "wmv"}) {
        QJsonObject dp;
        dp.insert(QStringLiteral("Container"), QString::fromLatin1(cont));
        dp.insert(QStringLiteral("Type"), QStringLiteral("Video"));
        dp.insert(QStringLiteral("VideoCodec"), QStringLiteral("h264,hevc,vp8,vp9,mpeg4,mpeg2video"));
        dp.insert(QStringLiteral("AudioCodec"), QStringLiteral("aac,mp3,opus,flac,vorbis,ac3,eac3,dts,dca,truehd,pcm,mp2,alac"));
        directProfiles.append(dp);
    }
    {
        QJsonObject dpAudio;
        dpAudio.insert(QStringLiteral("Container"), QStringLiteral("mp3,flac,ogg,opus,m4a,aac,wav,alac,wma,webm"));
        dpAudio.insert(QStringLiteral("Type"), QStringLiteral("Audio"));
        directProfiles.append(dpAudio);
    }

    QJsonObject hlsTranscode;
    hlsTranscode.insert(QStringLiteral("Container"), QStringLiteral("ts"));
    hlsTranscode.insert(QStringLiteral("Type"), QStringLiteral("Video"));
    hlsTranscode.insert(QStringLiteral("VideoCodec"), QStringLiteral("h264"));
    hlsTranscode.insert(QStringLiteral("AudioCodec"), QStringLiteral("aac,mp3"));
    hlsTranscode.insert(QStringLiteral("Protocol"), QStringLiteral("hls"));
    hlsTranscode.insert(QStringLiteral("Context"), QStringLiteral("Streaming"));
    hlsTranscode.insert(QStringLiteral("MaxAudioChannels"), QStringLiteral("2"));
    hlsTranscode.insert(QStringLiteral("MinSegments"), 1);
    hlsTranscode.insert(QStringLiteral("BreakOnNonKeyFrames"), true);

    QJsonArray transProfiles;
    transProfiles.append(hlsTranscode);

    // Cap Direct Play video resolution to the DSI-1 1920x1080 panel when bitrate cap is active
    QJsonArray codecProfiles;
    if (maxBitrateMbps > 0) {
        QJsonArray conds;
        auto addCond = [&conds](const QString &prop, const QString &val) {
            QJsonObject c;
            c.insert(QStringLiteral("Condition"), QStringLiteral("LessThanEqual"));
            c.insert(QStringLiteral("Property"), prop);
            c.insert(QStringLiteral("Value"), val);
            c.insert(QStringLiteral("IsRequired"), false);
            conds.append(c);
        };
        addCond(QStringLiteral("Width"), QStringLiteral("1920"));
        addCond(QStringLiteral("Height"), QStringLiteral("1080"));
        addCond(QStringLiteral("VideoBitrate"), QString::number(maxBitrateMbps * 1000000));

        QJsonObject vp;
        vp.insert(QStringLiteral("Type"), QStringLiteral("Video"));
        vp.insert(QStringLiteral("Conditions"), conds);
        codecProfiles.append(vp);
    }

    QJsonArray subProfiles;
    for (const char *fmt : {"subrip", "srt", "ass", "ssa", "vtt", "pgssub", "dvdsub", "sub"}) {
        QJsonObject sp;
        sp.insert(QStringLiteral("Format"), QString::fromLatin1(fmt));
        sp.insert(QStringLiteral("Method"), QStringLiteral("Embed"));
        subProfiles.append(sp);
    }
    for (const char *fmt : {"subrip", "srt", "ass", "ssa", "vtt", "smi"}) {
        QJsonObject sp;
        sp.insert(QStringLiteral("Format"), QString::fromLatin1(fmt));
        sp.insert(QStringLiteral("Method"), QStringLiteral("External"));
        subProfiles.append(sp);
    }

    QJsonObject profile;
    profile.insert(QStringLiteral("Name"), QStringLiteral("DuoFin-1080p"));
    if (maxBitrateMbps > 0) {
        profile.insert(QStringLiteral("MaxStreamingBitrate"), maxBitrateMbps * 1000000);
        profile.insert(QStringLiteral("MaxStaticBitrate"), maxBitrateMbps * 1000000);
    } else {
        profile.insert(QStringLiteral("MaxStreamingBitrate"), 120000000);
        profile.insert(QStringLiteral("MaxStaticBitrate"), 120000000);
    }
    profile.insert(QStringLiteral("DirectPlayProfiles"), directProfiles);
    profile.insert(QStringLiteral("TranscodingProfiles"), transProfiles);
    if (!codecProfiles.isEmpty())
        profile.insert(QStringLiteral("CodecProfiles"), codecProfiles);
    profile.insert(QStringLiteral("SubtitleProfiles"), subProfiles);
    return profile;
}

} // namespace

JellyfinClient::JellyfinClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_imageCache(kImageCacheMaxBytes) {}

void JellyfinClient::setConfig(const AppConfig &cfg) {
    const QString prevServer = m_config.serverUrl;
    m_config = cfg;
    m_config.serverUrl = normalizeUrl(m_config.serverUrl);
    if (!prevServer.isEmpty() && prevServer != m_config.serverUrl)
        m_imageCache.clear();
}

QString JellyfinClient::normalizeUrl(const QString &rawUrl) {
    QString url = rawUrl.trimmed();
    if (url.isEmpty())
        return {};
    if (!url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !url.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        url.prepend(QStringLiteral("http://"));
    }
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    return url;
}

QString JellyfinClient::authHeaderValue(bool includeToken) const {
    const QString devId = m_config.deviceId.isEmpty() ? QStringLiteral("duofin-device") : m_config.deviceId;
    QString header = QStringLiteral("MediaBrowser Client=\"DuoFin\", Device=\"Retroid Pocket Duo Lite\", "
                                    "DeviceId=\"%1\", Version=\"%2\"")
                         .arg(devId, QStringLiteral(DUOFIN_VERSION));
    if (includeToken && !m_config.accessToken.isEmpty())
        header += QStringLiteral(", Token=\"%1\"").arg(m_config.accessToken);
    return header;
}

QNetworkRequest JellyfinClient::makeRequest(const QString &urlStr,
                                            bool includeToken,
                                            bool sendJsonBody,
                                            bool isImage) const {
    QNetworkRequest req{QUrl(urlStr)};
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Authorization", authHeaderValue(includeToken).toUtf8());
    req.setRawHeader("X-Emby-Authorization", authHeaderValue(includeToken).toUtf8());
    if (includeToken && !m_config.accessToken.isEmpty())
        req.setRawHeader("X-Emby-Token", m_config.accessToken.toUtf8());
    if (sendJsonBody)
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", isImage ? "image/*, */*" : "application/json");
    return req;
}

QString JellyfinClient::replyError(QNetworkReply *reply, const QByteArray &body) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString trimmed = QString::fromUtf8(body).trimmed();
    if (status > 0) {
        if (!trimmed.isEmpty() && trimmed.size() < 200)
            return QStringLiteral("HTTP %1: %2").arg(status).arg(trimmed);
        return QStringLiteral("HTTP %1: %2").arg(status).arg(reply->errorString());
    }
    return reply->errorString();
}

void JellyfinClient::probeServer(const QString &rawUrl) {
    const QStringList candidates = duoshared::buildServerUrlCandidates(rawUrl);
    if (candidates.isEmpty()) {
        Q_EMIT serverProbed(false, {}, {}, QStringLiteral("Enter a valid Jellyfin server URL"));
        return;
    }
    probeServerCandidates(candidates, 0, {});
}

void JellyfinClient::probeServerCandidates(const QStringList &candidates, int index, const QString &firstError) {
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverProbed(false, {}, {}, firstError.isEmpty() ? QStringLiteral("Unable to reach server") : firstError);
        return;
    }

    const QString candidate = candidates.at(index);
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/System/Info/Public"), false);
    req.setTransferTimeout(6000);

    auto *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString err = okNet ? QString() : replyError(reply, body);
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        QString failReason = err;
        if (okNet && code == 200) {
            const auto doc = QJsonDocument::fromJson(body);
            if (doc.isObject()) {
                const auto obj = doc.object();
                ServerInfo info;
                info.serverName = obj.value(QStringLiteral("ServerName")).toString(QStringLiteral("Jellyfin Server"));
                info.version = obj.value(QStringLiteral("Version")).toString();
                info.id = obj.value(QStringLiteral("Id")).toString();

                QString resolved = finalUrl.toString();
                const QString suffix = QStringLiteral("/System/Info/Public");
                if (resolved.endsWith(suffix, Qt::CaseInsensitive))
                    resolved.chop(suffix.size());
                resolved = normalizeUrl(resolved);
                if (resolved.isEmpty())
                    resolved = candidate;

                Q_EMIT serverProbed(true, info, resolved, {});
                return;
            }
            failReason = QStringLiteral("Invalid JSON from /System/Info/Public");
        } else if (failReason.isEmpty()) {
            failReason = QStringLiteral("Unexpected HTTP %1").arg(code);
        }

        const QString primaryErr = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, failReason) : firstError;
        if (index + 1 < candidates.size()) {
            probeServerCandidates(candidates, index + 1, primaryErr);
            return;
        }
        Q_EMIT serverProbed(false, {}, candidate, primaryErr);
    });
}

void JellyfinClient::startQuickConnect(const QString &serverUrl) {
    const QString baseUrl = normalizeUrl(serverUrl);
    auto *reply = m_nam->post(makeRequest(baseUrl + QStringLiteral("/QuickConnect/Initiate"), false), QByteArray{});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();

        if (!okNet) {
            Q_EMIT quickConnectStarted(false, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        QuickConnectState state;
        state.code = obj.value(QStringLiteral("Code")).toString();
        state.secret = obj.value(QStringLiteral("Secret")).toString();
        state.authenticated = obj.value(QStringLiteral("Authenticated")).toBool(false);
        if (state.code.isEmpty() || state.secret.isEmpty()) {
            Q_EMIT quickConnectStarted(false, {}, QStringLiteral("Quick Connect may be disabled on this server"));
            return;
        }
        Q_EMIT quickConnectStarted(true, state, {});
    });
}

void JellyfinClient::pollQuickConnect(const QString &serverUrl, const QString &secret) {
    const QString baseUrl = normalizeUrl(serverUrl);
    QUrl url(baseUrl + QStringLiteral("/QuickConnect/Connect"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("secret"), secret);
    url.setQuery(q);

    auto *reply = m_nam->get(makeRequest(url.toString(), false));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();

        if (!okNet) {
            Q_EMIT quickConnectPolled(false, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        QuickConnectState state;
        state.code = obj.value(QStringLiteral("Code")).toString();
        state.secret = obj.value(QStringLiteral("Secret")).toString();
        state.authenticated = obj.value(QStringLiteral("Authenticated")).toBool(false);
        Q_EMIT quickConnectPolled(true, state, {});
    });
}

void JellyfinClient::authenticateWithQuickConnect(const QString &serverUrl, const QString &secret) {
    const QString baseUrl = normalizeUrl(serverUrl);
    QJsonObject payload;
    payload.insert(QStringLiteral("Secret"), secret);
    auto *reply = m_nam->post(makeRequest(baseUrl + QStringLiteral("/Users/AuthenticateWithQuickConnect"), false, true),
                              QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, baseUrl]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();

        if (!okNet) {
            Q_EMIT authenticated(false, {}, {}, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const QString token = obj.value(QStringLiteral("AccessToken")).toString();
        const auto user = obj.value(QStringLiteral("User")).toObject();
        const QString uid = user.value(QStringLiteral("Id")).toString();
        const QString uname = user.value(QStringLiteral("Name")).toString();
        if (token.isEmpty() || uid.isEmpty()) {
            Q_EMIT authenticated(false, {}, {}, {}, QStringLiteral("Empty token/user from Quick Connect auth"));
            return;
        }
        m_config.serverUrl = baseUrl;
        m_config.accessToken = token;
        m_config.userId = uid;
        m_config.userName = uname;
        Q_EMIT authenticated(true, uid, uname, token, {});
    });
}

void JellyfinClient::authenticateByName(const QString &serverUrl,
                                          const QString &username,
                                          const QString &password) {
    const QString baseUrl = normalizeUrl(serverUrl);
    QJsonObject payload;
    payload.insert(QStringLiteral("Username"), username);
    payload.insert(QStringLiteral("Pw"), password);
    auto *reply = m_nam->post(makeRequest(baseUrl + QStringLiteral("/Users/AuthenticateByName"), false, true),
                              QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, baseUrl]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();

        if (!okNet) {
            Q_EMIT authenticated(false, {}, {}, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const QString token = obj.value(QStringLiteral("AccessToken")).toString();
        const auto user = obj.value(QStringLiteral("User")).toObject();
        const QString uid = user.value(QStringLiteral("Id")).toString();
        const QString uname = user.value(QStringLiteral("Name")).toString();
        if (token.isEmpty() || uid.isEmpty()) {
            Q_EMIT authenticated(false, {}, {}, {}, QStringLiteral("Invalid login response"));
            return;
        }
        m_config.serverUrl = baseUrl;
        m_config.accessToken = token;
        m_config.userId = uid;
        m_config.userName = uname;
        Q_EMIT authenticated(true, uid, uname, token, {});
    });
}

void JellyfinClient::fetchHomeData() {
    if (!m_config.hasSession())
        return;

    // 1. User Views (libraries)
    {
        const QString url = QStringLiteral("%1/Users/%2/Views").arg(m_config.serverUrl, m_config.userId);
        auto *reply = m_nam->get(makeRequest(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply]() {
            const QByteArray body = reply->readAll();
            const bool okNet = (reply->error() == QNetworkReply::NoError);
            const QString err = okNet ? QString() : replyError(reply, body);
            reply->deleteLater();

            if (!okNet) {
                Q_EMIT viewsLoaded(false, {}, err);
                return;
            }
            QVector<LibraryView> views;
            const auto arr = QJsonDocument::fromJson(body).object().value(QStringLiteral("Items")).toArray();
            for (const auto &v : arr) {
                const auto o = v.toObject();
                LibraryView view;
                view.id = o.value(QStringLiteral("Id")).toString();
                view.name = o.value(QStringLiteral("Name")).toString();
                view.collectionType = o.value(QStringLiteral("CollectionType")).toString();
                if (!view.id.isEmpty())
                    views.append(view);
            }
            Q_EMIT viewsLoaded(true, views, {});
        });
    }

    // 2. Continue Watching (Resume)
    {
        const QString url = QStringLiteral(
            "%1/Users/%2/Items/Resume?Limit=20&Recursive=true&MediaTypes=Video"
            "&Fields=Overview,Genres,MediaSources,Chapters,ParentId,SeriesId,UserData,People,Taglines,Trickplay"
            "&ImageTypeLimit=1&EnableImageTypes=Primary,Backdrop")
                                .arg(m_config.serverUrl, m_config.userId);
        auto *reply = m_nam->get(makeRequest(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply]() {
            const QByteArray body = reply->readAll();
            const bool okNet = (reply->error() == QNetworkReply::NoError);
            const QString err = okNet ? QString() : replyError(reply, body);
            reply->deleteLater();
            if (!okNet) {
                Q_EMIT resumeLoaded(false, {}, err);
                return;
            }
            Q_EMIT resumeLoaded(true,
                                parseItemArray(QJsonDocument::fromJson(body).object().value(QStringLiteral("Items")).toArray()),
                                {});
        });
    }

    // 3. Next Up
    {
        const QString url = QStringLiteral(
            "%1/Shows/NextUp?UserId=%2&Limit=20"
            "&Fields=Overview,Genres,MediaSources,Chapters,UserData,People,Taglines,Trickplay"
            "&ImageTypeLimit=1&EnableImageTypes=Primary,Backdrop")
                                .arg(m_config.serverUrl, m_config.userId);
        auto *reply = m_nam->get(makeRequest(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply]() {
            const QByteArray body = reply->readAll();
            const bool okNet = (reply->error() == QNetworkReply::NoError);
            const QString err = okNet ? QString() : replyError(reply, body);
            reply->deleteLater();
            if (!okNet) {
                Q_EMIT nextUpLoaded(false, {}, err);
                return;
            }
            Q_EMIT nextUpLoaded(true,
                                parseItemArray(QJsonDocument::fromJson(body).object().value(QStringLiteral("Items")).toArray()),
                                {});
        });
    }

    // 4. Recently Added
    {
        const QString url = QStringLiteral(
            "%1/Users/%2/Items/Latest?Limit=20"
            "&IncludeItemTypes=Movie,Episode,Series"
            "&Fields=Overview,Genres,MediaSources,Chapters,UserData,People,Taglines,Trickplay"
            "&ImageTypeLimit=1&EnableImageTypes=Primary,Backdrop")
                                .arg(m_config.serverUrl, m_config.userId);
        auto *reply = m_nam->get(makeRequest(url));
        connect(reply, &QNetworkReply::finished, this, [this, reply]() {
            const QByteArray body = reply->readAll();
            const bool okNet = (reply->error() == QNetworkReply::NoError);
            const QString err = okNet ? QString() : replyError(reply, body);
            reply->deleteLater();
            if (!okNet) {
                Q_EMIT latestLoaded(false, {}, err);
                return;
            }
            const auto doc = QJsonDocument::fromJson(body);
            QJsonArray arr = doc.isArray() ? doc.array()
                                           : doc.object().value(QStringLiteral("Items")).toArray();
            Q_EMIT latestLoaded(true, parseItemArray(arr), {});
        });
    }
}

void JellyfinClient::fetchItems(const QString &contextKey,
                                const QString &parentId,
                                const QString &includeItemTypes,
                                const QString &searchTerm,
                                int startIndex,
                                int limit,
                                const QString &sortBy,
                                const QString &sortOrder,
                                const QString &filters) {
    if (!m_config.hasSession())
        return;

    QUrl url(QStringLiteral("%1/Users/%2/Items").arg(m_config.serverUrl, m_config.userId));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("StartIndex"), QString::number(startIndex));
    q.addQueryItem(QStringLiteral("Limit"), QString::number(limit));
    q.addQueryItem(QStringLiteral("Fields"),
                   QStringLiteral("Overview,Genres,MediaSources,Chapters,ChildCount,UserData,People,Taglines,Trickplay"));
    q.addQueryItem(QStringLiteral("ImageTypeLimit"), QString::number(1));
    q.addQueryItem(QStringLiteral("EnableImageTypes"), QStringLiteral("Primary,Backdrop"));

    if (!parentId.isEmpty())
        q.addQueryItem(QStringLiteral("ParentId"), parentId);

    if (!searchTerm.isEmpty()) {
        q.addQueryItem(QStringLiteral("SearchTerm"), searchTerm);
        q.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
        if (!includeItemTypes.isEmpty()) {
            q.addQueryItem(QStringLiteral("IncludeItemTypes"), includeItemTypes);
        } else if (parentId.isEmpty()) {
            q.addQueryItem(QStringLiteral("IncludeItemTypes"), QStringLiteral("Movie,Series,Episode"));
        }
    } else if (!includeItemTypes.isEmpty()) {
        q.addQueryItem(QStringLiteral("IncludeItemTypes"), includeItemTypes);
        if (includeItemTypes == QLatin1String("Movie") ||
            includeItemTypes == QLatin1String("Series") ||
            includeItemTypes == QLatin1String("MusicVideo") ||
            includeItemTypes == QLatin1String("BoxSet") ||
            includeItemTypes == QLatin1String("Playlist") ||
            includeItemTypes == QLatin1String("MusicAlbum") ||
            includeItemTypes == QLatin1String("MusicArtist")) {
            q.addQueryItem(QStringLiteral("Recursive"), QStringLiteral("true"));
        }
        if (includeItemTypes == QLatin1String("Movie")) {
            q.addQueryItem(QStringLiteral("CollapseBoxSetItems"), QStringLiteral("false"));
        }
    }

    if (!filters.isEmpty())
        q.addQueryItem(QStringLiteral("Filters"), filters);

    if (searchTerm.isEmpty()) {
        q.addQueryItem(QStringLiteral("SortBy"),
                       sortBy.isEmpty() ? QStringLiteral("ParentIndexNumber,IndexNumber,SortName") : sortBy);
        q.addQueryItem(QStringLiteral("SortOrder"),
                       sortOrder.isEmpty() ? QStringLiteral("Ascending") : sortOrder);
    }

    url.setQuery(q);
    auto *reply = m_nam->get(makeRequest(url.toString()));
    connect(reply, &QNetworkReply::finished, this, [this, reply, contextKey]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT itemsLoaded(contextKey, false, {}, 0, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const int total = obj.value(QStringLiteral("TotalRecordCount")).toInt();
        Q_EMIT itemsLoaded(contextKey,
                           true,
                           parseItemArray(obj.value(QStringLiteral("Items")).toArray()),
                           total,
                           {});
    });
}

void JellyfinClient::fetchItemDetails(const QString &contextKey, const QString &itemId) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/Users/%2/Items/%3")
                            .arg(m_config.serverUrl, m_config.userId, itemId);
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, contextKey]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT itemDetailsLoaded(contextKey, false, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        Q_EMIT itemDetailsLoaded(contextKey, true, parseItem(obj), {});
    });
}

void JellyfinClient::fetchMediaSegments(const QString &itemId) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/MediaSegments/%2").arg(m_config.serverUrl, itemId);
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        QVector<MediaSegment> out;
        if (okNet) {
            const auto doc = QJsonDocument::fromJson(body);
            const QJsonArray arr = doc.isArray() ? doc.array()
                                                 : doc.object().value(QStringLiteral("Items")).toArray();
            for (const auto &v : arr) {
                const auto o = v.toObject();
                MediaSegment seg;
                seg.type = o.value(QStringLiteral("Type")).toString();
                seg.startSeconds = static_cast<double>(o.value(QStringLiteral("StartTicks")).toVariant().toLongLong()) / kTicksPerSecond;
                seg.endSeconds = static_cast<double>(o.value(QStringLiteral("EndTicks")).toVariant().toLongLong()) / kTicksPerSecond;
                if (seg.endSeconds > seg.startSeconds + 1.0 && !seg.type.isEmpty())
                    out.append(seg);
            }
        }
        Q_EMIT mediaSegmentsLoaded(itemId, out);
    });
}

void JellyfinClient::fetchLyrics(const QString &itemId) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/Audio/%2/Lyrics").arg(m_config.serverUrl, itemId);
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        QVector<LyricLine> out;
        if (okNet) {
            const auto arr = QJsonDocument::fromJson(body).object().value(QStringLiteral("Lyrics")).toArray();
            out.reserve(arr.size());
            for (const auto &v : arr) {
                const auto o = v.toObject();
                LyricLine ln;
                ln.text = o.value(QStringLiteral("Text")).toString().trimmed();
                if (o.contains(QStringLiteral("Start")) && !o.value(QStringLiteral("Start")).isNull()) {
                    const qint64 ticks = o.value(QStringLiteral("Start")).toVariant().toLongLong();
                    ln.startSeconds = static_cast<double>(ticks) / kTicksPerSecond;
                }
                if (!ln.text.isEmpty())
                    out.append(ln);
            }
        }
        Q_EMIT lyricsLoaded(itemId, out);
    });
}

void JellyfinClient::fetchInstantMix(const QString &itemId, int limit) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral(
        "%1/Items/%2/InstantMix?UserId=%3&Limit=%4"
        "&Fields=Overview,Genres,MediaSources,UserData&ImageTypeLimit=1&EnableImageTypes=Primary")
                            .arg(m_config.serverUrl, itemId, m_config.userId)
                            .arg(std::clamp(limit, 10, 200));
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT instantMixLoaded(itemId, false, {}, err);
            return;
        }
        const auto arr = QJsonDocument::fromJson(body).object().value(QStringLiteral("Items")).toArray();
        Q_EMIT instantMixLoaded(itemId, true, parseItemArray(arr), {});
    });
}

void JellyfinClient::fetchSimilar(const QString &itemId, int limit) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral(
        "%1/Items/%2/Similar?UserId=%3&Limit=%4"
        "&Fields=Overview,Genres,MediaSources,Chapters,ChildCount,UserData,People,Taglines,Trickplay"
        "&ImageTypeLimit=1&EnableImageTypes=Primary,Backdrop")
                            .arg(m_config.serverUrl, itemId, m_config.userId)
                            .arg(std::clamp(limit, 6, 60));
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT similarItemsLoaded(itemId, false, {}, err);
            return;
        }
        const auto arr = QJsonDocument::fromJson(body).object().value(QStringLiteral("Items")).toArray();
        Q_EMIT similarItemsLoaded(itemId, true, parseItemArray(arr), {});
    });
}

void JellyfinClient::setItemPlayed(const QString &itemId, bool played) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/Users/%2/PlayedItems/%3")
                            .arg(m_config.serverUrl, m_config.userId, itemId);
    QNetworkReply *reply = played
                               ? m_nam->post(makeRequest(url, true, false), QByteArray{})
                               : m_nam->deleteResource(makeRequest(url, true, false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId, played]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        bool resPlayed = played;
        bool resFav = false;
        bool hasFav = false;
        if (okNet) {
            const auto obj = QJsonDocument::fromJson(body).object();
            if (obj.contains(QStringLiteral("Played")))
                resPlayed = obj.value(QStringLiteral("Played")).toBool(played);
            if (obj.contains(QStringLiteral("IsFavorite"))) {
                resFav = obj.value(QStringLiteral("IsFavorite")).toBool(false);
                hasFav = true;
            }
        }
        Q_EMIT itemUserDataUpdated(itemId, okNet, resPlayed, resFav, true, hasFav, err);
    });
}

void JellyfinClient::setItemFavorite(const QString &itemId, bool favorite) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/Users/%2/FavoriteItems/%3")
                            .arg(m_config.serverUrl, m_config.userId, itemId);
    QNetworkReply *reply = favorite
                               ? m_nam->post(makeRequest(url, true, false), QByteArray{})
                               : m_nam->deleteResource(makeRequest(url, true, false));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId, favorite]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        bool resPlayed = false;
        bool hasPlayed = false;
        bool resFav = favorite;
        if (okNet) {
            const auto obj = QJsonDocument::fromJson(body).object();
            if (obj.contains(QStringLiteral("IsFavorite")))
                resFav = obj.value(QStringLiteral("IsFavorite")).toBool(favorite);
            if (obj.contains(QStringLiteral("Played"))) {
                resPlayed = obj.value(QStringLiteral("Played")).toBool(false);
                hasPlayed = true;
            }
        }
        Q_EMIT itemUserDataUpdated(itemId, okNet, resPlayed, resFav, hasPlayed, true, err);
    });
}

void JellyfinClient::reportCapabilities() {
    if (!m_config.hasSession())
        return;

    QJsonObject caps;
    caps.insert(QStringLiteral("PlayableMediaTypes"),
                QJsonArray{QStringLiteral("Audio"), QStringLiteral("Video")});
    caps.insert(QStringLiteral("SupportedCommands"), QJsonArray{});
    caps.insert(QStringLiteral("SupportsMediaControl"), false);
    caps.insert(QStringLiteral("SupportsPersistentIdentifier"), true);
    caps.insert(QStringLiteral("DeviceProfile"), buildDeviceProfile(m_config.maxBitrateMbps));

    auto *reply = m_nam->post(
        makeRequest(m_config.serverUrl + QStringLiteral("/Sessions/Capabilities/Full"), true, true),
        QJsonDocument(caps).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void JellyfinClient::requestTrickplayTile(const QString &itemId,
                                          const QString &mediaSourceId,
                                          int width,
                                          int tileIndex) {
    if (!m_config.hasSession() || itemId.isEmpty() || width <= 0 || tileIndex < 0)
        return;

    const QString key = QStringLiteral("tp_%1_%2_%3").arg(itemId).arg(width).arg(tileIndex);
    if (QPixmap *cached = m_imageCache.object(key)) {
        Q_EMIT trickplayTileReady(key, *cached);
        return;
    }
    if (m_inFlightImages.contains(key))
        return;
    m_inFlightImages.insert(key);

    QString path = QStringLiteral("/Videos/%1/Trickplay/%2/%3.jpg?api_key=%4")
                       .arg(itemId)
                       .arg(width)
                       .arg(tileIndex)
                       .arg(m_config.accessToken);
    if (!mediaSourceId.isEmpty())
        path += QStringLiteral("&MediaSourceId=%1").arg(mediaSourceId);

    auto *reply = m_nam->get(makeRequest(m_config.serverUrl + path, true, false, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, key]() {
        m_inFlightImages.remove(key);
        const QByteArray bytes = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!okNet || bytes.isEmpty())
            return;
        QPixmap px;
        if (!px.loadFromData(bytes) || px.isNull())
            return;
        const int cost = std::max(1, px.width() * px.height() * 4);
        m_imageCache.insert(key, new QPixmap(px), cost);
        Q_EMIT trickplayTileReady(key, px);
    });
}

void JellyfinClient::requestPlayback(const MediaItem &item,
                                     int maxBitrateMbps,
                                     double overrideStartSec,
                                     int audioStreamIndex) {
    if (!m_config.hasSession() || item.id.isEmpty())
        return;

    const QString url = QStringLiteral("%1/Items/%2/PlaybackInfo?UserId=%3")
                            .arg(m_config.serverUrl, item.id, m_config.userId);
    const double startSec = (overrideStartSec >= 0.0) ? overrideStartSec : item.resumeSeconds();

    QJsonObject body;
    body.insert(QStringLiteral("UserId"), m_config.userId);
    body.insert(QStringLiteral("StartTimeTicks"), static_cast<qint64>(startSec * kTicksPerSecond));
    body.insert(QStringLiteral("IsPlayback"), true);
    body.insert(QStringLiteral("AutoOpenLiveStream"), true);
    body.insert(QStringLiteral("EnableDirectPlay"), true);
    body.insert(QStringLiteral("EnableDirectStream"), true);
    body.insert(QStringLiteral("AllowVideoStreamCopy"), true);
    body.insert(QStringLiteral("EnableTranscoding"), true);
    if (audioStreamIndex >= 0)
        body.insert(QStringLiteral("AudioStreamIndex"), audioStreamIndex);
    if (maxBitrateMbps > 0)
        body.insert(QStringLiteral("MaxStreamingBitrate"), maxBitrateMbps * 1000000);
    body.insert(QStringLiteral("DeviceProfile"), buildDeviceProfile(maxBitrateMbps));

    auto *reply = m_nam->post(makeRequest(url, true, true), QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, item, maxBitrateMbps, startSec, audioStreamIndex]() {
        const QByteArray raw = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, raw);
        reply->deleteLater();

        if (!okNet) {
            Q_EMIT playbackReady(false, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(raw).object();
        const auto sources = obj.value(QStringLiteral("MediaSources")).toArray();
        if (sources.isEmpty()) {
            Q_EMIT playbackReady(false, {}, QStringLiteral("No playable media source returned by server"));
            return;
        }

        const auto ms = sources.first().toObject();
        PlaybackSession sess;
        sess.item = item;
        sess.playSessionId = obj.value(QStringLiteral("PlaySessionId")).toString();
        sess.mediaSourceId = ms.value(QStringLiteral("Id")).toString(item.id);
        sess.startPositionSec = startSec;
        sess.maxBitrateMbps = maxBitrateMbps;
        sess.audioStreamIndex = audioStreamIndex;

        const bool hasDirectPlayField = ms.contains(QStringLiteral("SupportsDirectPlay"));
        const bool serverDirectPlay = hasDirectPlayField
                                          ? ms.value(QStringLiteral("SupportsDirectPlay")).toBool(false)
                                          : true;
        const QString transUrl = ms.value(QStringLiteral("TranscodingUrl")).toString();
        const bool isAudioItem = (item.type == QLatin1String("Audio"));
        sess.authHeader = authHeaderValue(true);

        if (isAudioItem && (serverDirectPlay || transUrl.isEmpty())) {
            sess.isDirectPlay = true;
            sess.streamUrl = QStringLiteral("%1/Audio/%2/stream?Static=true&MediaSourceId=%3&ApiKey=%4&api_key=%4")
                                 .arg(m_config.serverUrl, item.id, sess.mediaSourceId, m_config.accessToken);
        } else if (serverDirectPlay) {
            sess.isDirectPlay = true;
            sess.streamUrl = QStringLiteral("%1/Videos/%2/stream?Static=true&MediaSourceId=%3&ApiKey=%4&api_key=%4")
                                 .arg(m_config.serverUrl, item.id, sess.mediaSourceId, m_config.accessToken);
        } else if (!transUrl.isEmpty()) {
            sess.isDirectPlay = false;
            QString full = transUrl.startsWith(QLatin1String("http"), Qt::CaseInsensitive)
                               ? transUrl
                               : (m_config.serverUrl + (transUrl.startsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + transUrl);
            if (!full.contains(QLatin1String("api_key="), Qt::CaseInsensitive) &&
                !full.contains(QLatin1String("apikey="), Qt::CaseInsensitive)) {
                full += (full.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?'));
                full += QStringLiteral("ApiKey=%1").arg(m_config.accessToken);
            }
            if (audioStreamIndex >= 0 && !full.contains(QLatin1String("AudioStreamIndex="), Qt::CaseInsensitive))
                full += QStringLiteral("&AudioStreamIndex=%1").arg(audioStreamIndex);
            sess.streamUrl = full;
        } else {
            sess.isDirectPlay = false;
            const int bps = (maxBitrateMbps > 0 ? maxBitrateMbps : 10) * 1000000;
            sess.streamUrl = QStringLiteral(
                "%1/Videos/%2/master.m3u8?DeviceId=%3&MediaSourceId=%4&VideoCodec=h264&AudioCodec=aac"
                "&MaxWidth=1920&MaxHeight=1080&MaxStreamingBitrate=%5&TranscodingMaxAudioChannels=2"
                "&PlaySessionId=%6&ApiKey=%7&api_key=%7%8")
                                 .arg(m_config.serverUrl,
                                      item.id,
                                      m_config.deviceId,
                                      sess.mediaSourceId,
                                      QString::number(bps),
                                      sess.playSessionId,
                                      m_config.accessToken,
                                      audioStreamIndex >= 0
                                          ? QStringLiteral("&AudioStreamIndex=%1").arg(audioStreamIndex)
                                          : QString());
        }

        const auto streams = ms.value(QStringLiteral("MediaStreams")).toArray();
        for (const auto &sv : streams) {
            const auto st = sv.toObject();
            const QString stType = st.value(QStringLiteral("Type")).toString();
            if (stType != QLatin1String("Audio") && stType != QLatin1String("Subtitle"))
                continue;
            StreamTrack tr;
            tr.index = st.value(QStringLiteral("Index")).toInt(-1);
            tr.id = tr.index;
            tr.type = stType;
            tr.title = st.value(QStringLiteral("DisplayTitle")).toString();
            if (tr.title.isEmpty())
                tr.title = st.value(QStringLiteral("Title")).toString();
            tr.language = st.value(QStringLiteral("Language")).toString();
            tr.codec = st.value(QStringLiteral("Codec")).toString();
            tr.isDefault = st.value(QStringLiteral("IsDefault")).toBool(false);
            tr.isForced = st.value(QStringLiteral("IsForced")).toBool(false);
            const bool apiIsExternal = st.value(QStringLiteral("IsExternal")).toBool(false);
            const QString deliveryMethod = st.value(QStringLiteral("DeliveryMethod")).toString();
            // When DirectPlaying an MKV/MP4 container, embedded subs are read natively by libmpv;
            // only load external sidecars (unless server is transcoding and marked DeliveryMethod=External).
            tr.isExternal = apiIsExternal || (!sess.isDirectPlay && deliveryMethod == QLatin1String("External"));
            if (tr.isExternal && stType == QLatin1String("Subtitle")) {
                const QString deliv = st.value(QStringLiteral("DeliveryUrl")).toString();
                if (deliv.isEmpty()) {
                    tr.deliveryUrl = QStringLiteral("%1/Videos/%2/%3/Subtitles/%4/0/Stream.%5?api_key=%6")
                                         .arg(m_config.serverUrl,
                                              item.id,
                                              sess.mediaSourceId,
                                              QString::number(tr.index),
                                              codecToSubExt(tr.codec),
                                              m_config.accessToken);
                } else {
                    tr.deliveryUrl = deliv.startsWith(QLatin1String("http"), Qt::CaseInsensitive)
                                         ? deliv
                                         : (m_config.serverUrl +
                                            (deliv.startsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) +
                                            deliv);
                    if (!tr.deliveryUrl.contains(QLatin1String("api_key="), Qt::CaseInsensitive) &&
                        !m_config.accessToken.isEmpty()) {
                        tr.deliveryUrl += (tr.deliveryUrl.contains(QLatin1Char('?')) ? QLatin1Char('&') : QLatin1Char('?'));
                        tr.deliveryUrl += QStringLiteral("api_key=%1").arg(m_config.accessToken);
                    }
                }
            }
            if (stType == QLatin1String("Audio"))
                sess.audioTracks.append(tr);
            else
                sess.subtitleTracks.append(tr);
        }

        sess.chapters = parseChapters(obj.value(QStringLiteral("Chapters")).toArray());
        if (sess.chapters.isEmpty() && !item.chapters.isEmpty())
            sess.chapters = item.chapters;
        sess.trickplay = item.trickplay;
        if (sess.trickplay.isValid() && sess.trickplay.mediaSourceId.isEmpty())
            sess.trickplay.mediaSourceId = sess.mediaSourceId;

        Q_EMIT playbackReady(true, sess, {});
    });
}

void JellyfinClient::reportPlaybackStart(const PlaybackSession &session) {
    if (!m_config.hasSession() || session.isLocalTest || session.item.id.isEmpty())
        return;

    QJsonObject obj;
    obj.insert(QStringLiteral("ItemId"), session.item.id);
    obj.insert(QStringLiteral("MediaSourceId"), session.mediaSourceId);
    obj.insert(QStringLiteral("PlaySessionId"), session.playSessionId);
    obj.insert(QStringLiteral("PositionTicks"), static_cast<qint64>(session.startPositionSec * kTicksPerSecond));
    obj.insert(QStringLiteral("IsPaused"), false);
    obj.insert(QStringLiteral("PlayMethod"),
               session.isDirectPlay ? QStringLiteral("DirectPlay") : QStringLiteral("Transcode"));

    auto *reply = m_nam->post(makeRequest(m_config.serverUrl + QStringLiteral("/Sessions/Playing"), true, true),
                              QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void JellyfinClient::reportPlaybackProgress(const PlaybackSession &session, double positionSec, bool paused) {
    if (!m_config.hasSession() || session.isLocalTest || session.item.id.isEmpty())
        return;

    QJsonObject obj;
    obj.insert(QStringLiteral("ItemId"), session.item.id);
    obj.insert(QStringLiteral("MediaSourceId"), session.mediaSourceId);
    obj.insert(QStringLiteral("PlaySessionId"), session.playSessionId);
    obj.insert(QStringLiteral("PositionTicks"), static_cast<qint64>(std::max(0.0, positionSec) * kTicksPerSecond));
    obj.insert(QStringLiteral("IsPaused"), paused);
    obj.insert(QStringLiteral("PlayMethod"),
               session.isDirectPlay ? QStringLiteral("DirectPlay") : QStringLiteral("Transcode"));

    auto *reply = m_nam->post(makeRequest(m_config.serverUrl + QStringLiteral("/Sessions/Playing/Progress"), true, true),
                              QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void JellyfinClient::reportPlaybackStopped(const PlaybackSession &session, double positionSec) {
    if (!m_config.hasSession() || session.isLocalTest || session.item.id.isEmpty())
        return;

    QJsonObject obj;
    obj.insert(QStringLiteral("ItemId"), session.item.id);
    obj.insert(QStringLiteral("MediaSourceId"), session.mediaSourceId);
    obj.insert(QStringLiteral("PlaySessionId"), session.playSessionId);
    obj.insert(QStringLiteral("PositionTicks"), static_cast<qint64>(std::llround(std::max(0.0, positionSec) * kTicksPerSecond)));
    obj.insert(QStringLiteral("Failed"), false);
    obj.insert(QStringLiteral("PlayMethod"),
               session.isDirectPlay ? QStringLiteral("DirectPlay") : QStringLiteral("Transcode"));

    const QString itemId = session.item.id;
    auto *reply = m_nam->post(makeRequest(m_config.serverUrl + QStringLiteral("/Sessions/Playing/Stopped"), true, true),
                              QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId]() {
        reply->deleteLater();
        Q_EMIT playbackStoppedReported(itemId);
    });

    // Immediately terminate active server ffmpeg transcoding when stopping a transcoded stream
    if (!session.isDirectPlay && !session.playSessionId.isEmpty()) {
        const QString devId = m_config.deviceId.isEmpty() ? QStringLiteral("duofin-device") : m_config.deviceId;
        const QString encUrl = QStringLiteral("%1/Videos/ActiveEncodings?DeviceId=%2&PlaySessionId=%3")
                                   .arg(m_config.serverUrl, devId, session.playSessionId);
        auto *delReply = m_nam->deleteResource(makeRequest(encUrl, true, false));
        connect(delReply, &QNetworkReply::finished, delReply, &QObject::deleteLater);
    }
}

void JellyfinClient::requestImage(const QString &itemId, const QString &kind, int maxWidth) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString key = QStringLiteral("%1_%2_%3").arg(itemId, kind).arg(maxWidth);
    if (QPixmap *cached = m_imageCache.object(key)) {
        Q_EMIT imageReady(key, *cached);
        return;
    }

    const QString hostHash = QString::fromLatin1(
        QCryptographicHash::hash(m_config.serverUrl.toUtf8(), QCryptographicHash::Sha1).toHex().left(8));
    const QString dirPath = ConfigStore::cacheDir();
    const QString diskPath = QStringLiteral("%1/%2_%3.img").arg(dirPath, hostHash, key);
    if (QFile::exists(diskPath)) {
        QPixmap px(diskPath);
        if (!px.isNull()) {
            const int cost = std::max(1, px.width() * px.height() * 4);
            m_imageCache.insert(key, new QPixmap(px), cost);
            Q_EMIT imageReady(key, px);
            return;
        }
    }

    if (m_inFlightImages.contains(key))
        return;
    m_inFlightImages.insert(key);

    QString path = (kind == QLatin1String("Backdrop"))
                       ? QStringLiteral("/Items/%1/Images/Backdrop/0?maxWidth=%2&quality=86")
                             .arg(itemId)
                             .arg(maxWidth)
                       : QStringLiteral("/Items/%1/Images/Primary?maxWidth=%2&quality=88")
                             .arg(itemId)
                             .arg(maxWidth);

    auto *reply = m_nam->get(makeRequest(m_config.serverUrl + path, true, false, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, diskPath, dirPath]() {
        m_inFlightImages.remove(key);
        const QByteArray bytes = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!okNet || bytes.isEmpty())
            return;

        QPixmap px;
        if (!px.loadFromData(bytes) || px.isNull())
            return;

        QDir().mkpath(dirPath);
        QSaveFile f(diskPath);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(bytes);
            f.commit();
        }

        const int cost = std::max(1, px.width() * px.height() * 4);
        m_imageCache.insert(key, new QPixmap(px), cost);
        Q_EMIT imageReady(key, px);
    });
}

void JellyfinClient::clearImageCache() {
    m_imageCache.clear();
    QDir(ConfigStore::cacheDir()).removeRecursively();
}

MediaItem JellyfinClient::parseItem(const QJsonObject &obj) {
    MediaItem item;
    item.id = obj.value(QStringLiteral("Id")).toString();
    item.name = obj.value(QStringLiteral("Name")).toString();
    item.type = obj.value(QStringLiteral("Type")).toString();
    item.seriesId = obj.value(QStringLiteral("SeriesId")).toString();
    item.seriesName = obj.value(QStringLiteral("SeriesName")).toString();
    item.seasonId = obj.value(QStringLiteral("SeasonId")).toString();
    item.seasonNumber = obj.value(QStringLiteral("ParentIndexNumber")).toInt(0);
    item.episodeNumber = obj.value(QStringLiteral("IndexNumber")).toInt(0);
    item.productionYear = obj.value(QStringLiteral("ProductionYear")).toInt(0);
    item.childCount = obj.value(QStringLiteral("ChildCount")).toInt(0);
    item.runtimeTicks = static_cast<qint64>(obj.value(QStringLiteral("RunTimeTicks")).toDouble(0.0));
    item.isFolder = obj.value(QStringLiteral("IsFolder")).toBool(false);
    item.officialRating = obj.value(QStringLiteral("OfficialRating")).toString();
    item.communityRating = obj.value(QStringLiteral("CommunityRating")).toDouble(0.0);
    item.overview = obj.value(QStringLiteral("Overview")).toString();
    item.seriesPrimaryImageTag = obj.value(QStringLiteral("SeriesPrimaryImageTag")).toString();
    item.parentBackdropItemId = obj.value(QStringLiteral("ParentBackdropItemId")).toString();
    item.albumId = obj.value(QStringLiteral("AlbumId")).toString();
    item.albumName = obj.value(QStringLiteral("Album")).toString();
    item.albumArtist = obj.value(QStringLiteral("AlbumArtist")).toString();
    if (item.albumArtist.isEmpty()) {
        const auto artists = obj.value(QStringLiteral("Artists")).toArray();
        if (!artists.isEmpty())
            item.albumArtist = artists.first().toString();
    }
    item.albumPrimaryImageTag = obj.value(QStringLiteral("AlbumPrimaryImageTag")).toString();

    const auto userData = obj.value(QStringLiteral("UserData")).toObject();
    item.playbackPositionTicks =
        static_cast<qint64>(userData.value(QStringLiteral("PlaybackPositionTicks")).toDouble(0.0));
    item.played = userData.value(QStringLiteral("Played")).toBool(false);
    item.isFavorite = userData.value(QStringLiteral("IsFavorite")).toBool(false);

    const auto taglines = obj.value(QStringLiteral("Taglines")).toArray();
    if (!taglines.isEmpty())
        item.tagline = taglines.first().toString().trimmed();

    const auto people = obj.value(QStringLiteral("People")).toArray();
    QString director;
    QStringList actors;
    for (const auto &pv : people) {
        const auto po = pv.toObject();
        const QString pName = po.value(QStringLiteral("Name")).toString().trimmed();
        const QString pType = po.value(QStringLiteral("Type")).toString();
        if (pName.isEmpty())
            continue;
        if (pType == QLatin1String("Director") && director.isEmpty())
            director = pName;
        else if (pType == QLatin1String("Actor") && actors.size() < 4)
            actors.append(pName);
    }
    if (!director.isEmpty())
        item.topPeople.append(QStringLiteral("Dir. %1").arg(director));
    for (const auto &a : actors)
        item.topPeople.append(a);

    // Jellyfin 10.9+ native Trickplay sprite metadata: { "<mediaSourceId>": { "320": { ... } } }
    const auto tpRoot = obj.value(QStringLiteral("Trickplay")).toObject();
    if (!tpRoot.isEmpty()) {
        const QString msKey = tpRoot.keys().first();
        const auto resMap = tpRoot.value(msKey).toObject();
        TrickplayInfo best;
        for (auto it = resMap.constBegin(); it != resMap.constEnd(); ++it) {
            const auto t = it.value().toObject();
            TrickplayInfo cand;
            cand.width = t.value(QStringLiteral("Width")).toInt(it.key().toInt());
            cand.height = t.value(QStringLiteral("Height")).toInt();
            cand.tileWidth = t.value(QStringLiteral("TileWidth")).toInt();
            cand.tileHeight = t.value(QStringLiteral("TileHeight")).toInt();
            cand.thumbnailCount = t.value(QStringLiteral("ThumbnailCount")).toInt();
            cand.intervalMs = t.value(QStringLiteral("Interval")).toInt();
            cand.mediaSourceId = msKey;
            if (!cand.isValid())
                continue;
            // Prefer largest resolution <= 320px wide (crisp + fast), else smallest available
            if (!best.isValid() ||
                (cand.width <= 320 && (best.width > 320 || cand.width > best.width)) ||
                (best.width > 320 && cand.width < best.width)) {
                best = cand;
            }
        }
        if (best.isValid())
            item.trickplay = best;
    }

    const auto genres = obj.value(QStringLiteral("Genres")).toArray();
    for (const auto &g : genres)
        item.genres.append(g.toString());

    const auto imageTags = obj.value(QStringLiteral("ImageTags")).toObject();
    item.primaryImageTag = imageTags.value(QStringLiteral("Primary")).toString();

    const auto backdropTags = obj.value(QStringLiteral("BackdropImageTags")).toArray();
    if (!backdropTags.isEmpty())
        item.backdropImageTag = backdropTags.first().toString();

    const auto mediaSources = obj.value(QStringLiteral("MediaSources")).toArray();
    if (!mediaSources.isEmpty()) {
        const auto streams = mediaSources.first().toObject().value(QStringLiteral("MediaStreams")).toArray();
        QString vSummary;
        QString aSummary;
        for (const auto &sv : streams) {
            const auto st = sv.toObject();
            const QString t = st.value(QStringLiteral("Type")).toString();
            if (t == QLatin1String("Video") && vSummary.isEmpty()) {
                const int h = st.value(QStringLiteral("Height")).toInt();
                const QString vc = st.value(QStringLiteral("Codec")).toString().toUpper();
                if (h > 0 && !vc.isEmpty())
                    vSummary = QStringLiteral("%1p %2").arg(h).arg(vc);
                else if (!vc.isEmpty())
                    vSummary = vc;
            } else if (t == QLatin1String("Audio") && aSummary.isEmpty()) {
                const QString ac = st.value(QStringLiteral("Codec")).toString().toUpper();
                const int ch = st.value(QStringLiteral("Channels")).toInt();
                if (!ac.isEmpty())
                    aSummary = ch > 0 ? QStringLiteral("%1 %2ch").arg(ac).arg(ch) : ac;
            }
        }
        if (!vSummary.isEmpty() && !aSummary.isEmpty())
            item.mediaSummary = vSummary + QStringLiteral(" · ") + aSummary;
        else if (!vSummary.isEmpty())
            item.mediaSummary = vSummary;
        else if (!aSummary.isEmpty())
            item.mediaSummary = aSummary;
    }

    item.chapters = parseChapters(obj.value(QStringLiteral("Chapters")).toArray());
    return item;
}

QVector<MediaItem> JellyfinClient::parseItemArray(const QJsonArray &arr) {
    QVector<MediaItem> out;
    out.reserve(arr.size());
    QSet<QString> seenIds;
    seenIds.reserve(arr.size());
    for (const auto &v : arr) {
        if (!v.isObject())
            continue;
        MediaItem item = parseItem(v.toObject());
        if (!item.id.isEmpty()) {
            if (seenIds.contains(item.id))
                continue;
            seenIds.insert(item.id);
        }
        out.append(std::move(item));
    }
    return out;
}

} // namespace duofin
