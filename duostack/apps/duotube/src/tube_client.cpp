#include "tube_client.h"
#include "duo_osk.h"
#include "tube_config.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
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
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace duotube {

namespace {

constexpr qint64 kInstanceCooldownMs = 120000;
constexpr const char *kWebClientVersion = "2.20250101.00.00";
constexpr const char *kIosClientVersion = "20.10.4";
constexpr const char *kWebUserAgent =
    "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
constexpr const char *kIosUserAgent =
    "com.google.ios.youtube/20.10.4 (iPhone16,2; U; CPU iOS 18_3_2 like Mac OS X;)";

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

QString stripTrailingSlash(QString s) {
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

QString normalizeImageUrl(QString u) {
    u = u.trimmed();
    if (u.startsWith(QLatin1String("//")))
        u.prepend(QStringLiteral("https:"));
    return u;
}

QString normalizeVideoId(QString id) {
    id = id.trimmed();
    const int vIdx = id.indexOf(QStringLiteral("v="));
    if (vIdx >= 0) {
        id = id.mid(vIdx + 2);
        const int amp = id.indexOf(QLatin1Char('&'));
        if (amp >= 0) id = id.left(amp);
    }
    if (id.contains(QLatin1String("youtu.be/"))) {
        const QUrl u(id);
        const QString p = u.path().mid(1);
        const int sl = p.indexOf(QLatin1Char('/'));
        id = (sl > 0) ? p.left(sl) : p;
    } else if (id.contains(QLatin1String("/shorts/"))) {
        id = id.mid(id.indexOf(QLatin1String("/shorts/")) + 8);
    } else if (id.contains(QLatin1String("/live/"))) {
        id = id.mid(id.indexOf(QLatin1String("/live/")) + 6);
    }
    if (id.startsWith(QStringLiteral("/watch/")))
        id = id.mid(7);
    const int qm = id.indexOf(QLatin1Char('?'));
    if (qm >= 0) id = id.left(qm);
    const int sl = id.indexOf(QLatin1Char('/'));
    if (sl > 0) id = id.left(sl);
    return id.trimmed();
}

QString normalizeChannelId(const QString &urlOrId) {
    QString s = urlOrId.trimmed();
    if (s.isEmpty())
        return {};
    if (s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
        s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        s = QUrl(s).path();
    }
    if (s.startsWith(QLatin1String("/channel/"), Qt::CaseInsensitive))
        s = s.mid(9);
    else if (s.startsWith(QLatin1String("/@")))
        s = s.mid(1);
    else if (s.startsWith(QLatin1String("/c/"), Qt::CaseInsensitive))
        s = s.mid(3);
    else if (s.startsWith(QLatin1String("/user/"), Qt::CaseInsensitive))
        s = s.mid(6);
    while (s.startsWith(QLatin1Char('/')))
        s.remove(0, 1);
    const int slash = s.indexOf(QLatin1Char('/'));
    if (slash > 0)
        s = s.left(slash);
    const int qm = s.indexOf(QLatin1Char('?'));
    if (qm >= 0)
        s = s.left(qm);
    return s.trimmed();
}

QString normalizePlaylistId(const QString &raw) {
    QString s = raw.trimmed();
    const int listIdx = s.indexOf(QLatin1String("list="));
    if (listIdx >= 0) {
        s = s.mid(listIdx + 5);
        const int amp = s.indexOf(QLatin1Char('&'));
        if (amp >= 0) s = s.left(amp);
    }
    if (s.startsWith(QLatin1String("/playlist/")))
        s = s.mid(10);
    return s.trimmed();
}

bool isCanonicalYouTubeChannelId(const QString &cid) {
    return cid.startsWith(QLatin1String("UC")) && cid.size() >= 12 && !cid.contains(QLatin1Char(' '));
}

QString extractTextRuns(const QJsonValue &val) {
    if (val.isString())
        return val.toString().trimmed();
    if (!val.isObject())
        return {};
    const QJsonObject obj = val.toObject();
    if (obj.contains(QStringLiteral("simpleText")))
        return obj.value(QStringLiteral("simpleText")).toString().trimmed();
    if (obj.contains(QStringLiteral("content")))
        return obj.value(QStringLiteral("content")).toString().trimmed();
    const QJsonArray runs = obj.value(QStringLiteral("runs")).toArray();
    if (!runs.isEmpty()) {
        QString out;
        for (const QJsonValue &r : runs)
            out.append(r.toObject().value(QStringLiteral("text")).toString());
        return out.trimmed();
    }
    return {};
}

double parseClockDuration(const QString &text) {
    const QString s = text.trimmed();
    if (s.isEmpty())
        return 0.0;
    const QStringList parts = s.split(QLatin1Char(':'));
    if (parts.size() < 2 || parts.size() > 3)
        return 0.0;
    double total = 0.0;
    for (const QString &p : parts) {
        bool ok = false;
        const int v = p.trimmed().toInt(&ok);
        if (!ok || v < 0)
            return 0.0;
        total = total * 60.0 + static_cast<double>(v);
    }
    return total;
}

qint64 parseHumanViews(const QString &text) {
    const QString low = text.trimmed().toLower();
    if (low.isEmpty())
        return -1;
    static const QRegularExpression suffixRe(QStringLiteral("([\\d.,]+)\\s*([kmb])?"));
    const auto m = suffixRe.match(low);
    if (!m.hasMatch())
        return -1;
    QString numStr = m.captured(1);
    const QString suf = m.captured(2);
    if (suf.isEmpty()) {
        numStr.remove(QLatin1Char(','));
        numStr.remove(QLatin1Char('.'));
        bool ok = false;
        const qint64 v = numStr.toLongLong(&ok);
        return ok ? v : -1;
    }
    numStr.remove(QLatin1Char(','));
    bool ok = false;
    double val = numStr.toDouble(&ok);
    if (!ok)
        return -1;
    if (suf == QLatin1String("k")) val *= 1000.0;
    else if (suf == QLatin1String("m")) val *= 1000000.0;
    else if (suf == QLatin1String("b")) val *= 1000000000.0;
    return static_cast<qint64>(std::llround(val));
}

QString pickInnerTubeThumb(const QJsonObject &thumbObj, const QString &videoId = {}) {
    const QJsonArray arr = thumbObj.value(QStringLiteral("thumbnails")).toArray();
    QString best;
    int bestW = -1;
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        const QString u = normalizeImageUrl(o.value(QStringLiteral("url")).toString());
        const int w = o.value(QStringLiteral("width")).toInt(0);
        if (u.isEmpty())
            continue;
        // Prefer 320..640px crisp thumbs for cards (fast download, sharp 16:9)
        if (best.isEmpty() || (w >= 280 && w <= 720 && (bestW < 280 || bestW > 720 || w > bestW)) ||
            (bestW < 280 && w > bestW)) {
            best = u;
            bestW = w;
        }
    }
    if (!best.isEmpty())
        return best;
    if (!videoId.isEmpty())
        return QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(videoId);
    return {};
}

bool parseInnerTubeVideoRenderer(const QJsonObject &vr, TubeTrack &out) {
    const QString vid = vr.value(QStringLiteral("videoId")).toString().trimmed();
    if (vid.isEmpty())
        return false;
    out = TubeTrack{};
    out.id = vid;
    out.title = extractTextRuns(vr.value(QStringLiteral("title")));
    if (out.title.isEmpty())
        out.title = extractTextRuns(vr.value(QStringLiteral("headline")));
    if (out.title.isEmpty())
        return false;

    auto readByline = [&](const QJsonObject &byObj) {
        if (out.artist.isEmpty())
            out.artist = extractTextRuns(byObj);
        const QJsonArray runs = byObj.value(QStringLiteral("runs")).toArray();
        for (const QJsonValue &rv : runs) {
            const QJsonObject ro = rv.toObject();
            const QJsonObject be = ro.value(QStringLiteral("navigationEndpoint"))
                                       .toObject()
                                       .value(QStringLiteral("browseEndpoint"))
                                       .toObject();
            const QString bid = be.value(QStringLiteral("browseId")).toString().trimmed();
            const QString base = be.value(QStringLiteral("canonicalBaseUrl")).toString().trimmed();
            if (!bid.isEmpty() && out.channelId.isEmpty())
                out.channelId = normalizeChannelId(bid);
            if (!base.isEmpty() && out.channelUrl.isEmpty())
                out.channelUrl = base;
        }
    };
    if (vr.contains(QStringLiteral("ownerText")))
        readByline(vr.value(QStringLiteral("ownerText")).toObject());
    if (vr.contains(QStringLiteral("longBylineText")))
        readByline(vr.value(QStringLiteral("longBylineText")).toObject());
    if (vr.contains(QStringLiteral("shortBylineText")))
        readByline(vr.value(QStringLiteral("shortBylineText")).toObject());
    if (out.channelUrl.isEmpty() && !out.channelId.isEmpty())
        out.channelUrl = QStringLiteral("/channel/") + out.channelId;

    out.artworkUrl = pickInnerTubeThumb(vr.value(QStringLiteral("thumbnail")).toObject(), vid);
    const QString lenText = extractTextRuns(vr.value(QStringLiteral("lengthText")));
    out.durationSeconds = parseClockDuration(lenText);
    if (out.durationSeconds <= 0.0) {
        const QJsonArray overlays = vr.value(QStringLiteral("thumbnailOverlays")).toArray();
        for (const QJsonValue &ov : overlays) {
            const QJsonObject ts = ov.toObject().value(QStringLiteral("thumbnailOverlayTimeStatusRenderer")).toObject();
            if (!ts.isEmpty()) {
                const QString style = ts.value(QStringLiteral("style")).toString().toUpper();
                if (style == QLatin1String("SHORTS"))
                    out.isShort = true;
                const double d = parseClockDuration(extractTextRuns(ts.value(QStringLiteral("text"))));
                if (d > 0.0)
                    out.durationSeconds = d;
            }
        }
    }

    const QString viewStr = extractTextRuns(vr.value(QStringLiteral("viewCountText")));
    out.views = parseHumanViews(viewStr.isEmpty() ? extractTextRuns(vr.value(QStringLiteral("shortViewCountText"))) : viewStr);
    out.publishedText = extractTextRuns(vr.value(QStringLiteral("publishedTimeText")));

    const QJsonObject nav = vr.value(QStringLiteral("navigationEndpoint")).toObject();
    if (nav.contains(QStringLiteral("reelWatchEndpoint")))
        out.isShort = true;
    const QString webUrl = nav.value(QStringLiteral("commandMetadata"))
                               .toObject()
                               .value(QStringLiteral("webCommandMetadata"))
                               .toObject()
                               .value(QStringLiteral("url"))
                               .toString();
    if (webUrl.contains(QLatin1String("/shorts/")))
        out.isShort = true;
    if (out.title.contains(QLatin1String("#shorts"), Qt::CaseInsensitive) &&
        out.durationSeconds > 0.0 && out.durationSeconds <= 65.0) {
        out.isShort = true;
    }
    return true;
}

void extractInnerTubeVideos(const QJsonValue &val,
                            QVector<TubeTrack> &out,
                            QSet<QString> &seenIds,
                            int maxCount) {
    if (out.size() >= maxCount)
        return;
    if (val.isArray()) {
        const QJsonArray arr = val.toArray();
        for (const QJsonValue &item : arr) {
            extractInnerTubeVideos(item, out, seenIds, maxCount);
            if (out.size() >= maxCount)
                return;
        }
        return;
    }
    if (!val.isObject())
        return;
    const QJsonObject obj = val.toObject();
    for (const QString &key : {QStringLiteral("videoRenderer"),
                               QStringLiteral("gridVideoRenderer"),
                               QStringLiteral("compactVideoRenderer"),
                               QStringLiteral("playlistVideoRenderer")}) {
        if (obj.contains(key)) {
            TubeTrack t;
            if (parseInnerTubeVideoRenderer(obj.value(key).toObject(), t) && !seenIds.contains(t.id)) {
                seenIds.insert(t.id);
                out.append(t);
            }
            return;
        }
    }
    if (obj.contains(QStringLiteral("reelItemRenderer"))) {
        const QJsonObject rr = obj.value(QStringLiteral("reelItemRenderer")).toObject();
        TubeTrack t;
        if (parseInnerTubeVideoRenderer(rr, t) && !seenIds.contains(t.id)) {
            t.isShort = true;
            seenIds.insert(t.id);
            out.append(t);
        }
        return;
    }
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.value().isObject() || it.value().isArray()) {
            extractInnerTubeVideos(it.value(), out, seenIds, maxCount);
            if (out.size() >= maxCount)
                return;
        }
    }
}

void extractInnerTubeChannels(const QJsonValue &val,
                              QVector<TubeChannel> &out,
                              QSet<QString> &seenIds,
                              int maxCount) {
    if (out.size() >= maxCount)
        return;
    if (val.isArray()) {
        for (const QJsonValue &item : val.toArray()) {
            extractInnerTubeChannels(item, out, seenIds, maxCount);
            if (out.size() >= maxCount)
                return;
        }
        return;
    }
    if (!val.isObject())
        return;
    const QJsonObject obj = val.toObject();
    if (obj.contains(QStringLiteral("channelRenderer"))) {
        const QJsonObject cr = obj.value(QStringLiteral("channelRenderer")).toObject();
        TubeChannel ch;
        ch.id = normalizeChannelId(cr.value(QStringLiteral("channelId")).toString());
        ch.name = extractTextRuns(cr.value(QStringLiteral("title")));
        const QString canon = cr.value(QStringLiteral("navigationEndpoint"))
                                  .toObject()
                                  .value(QStringLiteral("browseEndpoint"))
                                  .toObject()
                                  .value(QStringLiteral("canonicalBaseUrl"))
                                  .toString()
                                  .trimmed();
        if (canon.startsWith(QLatin1String("/@")))
            ch.handle = canon.mid(1);
        else if (canon.startsWith(QLatin1Char('@')))
            ch.handle = canon;
        ch.url = canon.isEmpty() ? (QStringLiteral("/channel/") + ch.id) : canon;
        ch.avatarUrl = pickInnerTubeThumb(cr.value(QStringLiteral("thumbnail")).toObject());
        QString subTxt = extractTextRuns(cr.value(QStringLiteral("videoCountText")));
        const QString subTxt2 = extractTextRuns(cr.value(QStringLiteral("subscriberCountText")));
        if (subTxt2.contains(QLatin1String("subscriber"), Qt::CaseInsensitive))
            subTxt = subTxt2;
        else if (subTxt.startsWith(QLatin1Char('@')) && !subTxt2.isEmpty()) {
            if (ch.handle.isEmpty())
                ch.handle = subTxt;
            subTxt = subTxt2;
        }
        ch.subscriberText = subTxt;
        if (!ch.id.isEmpty() && !ch.name.isEmpty() && !seenIds.contains(ch.id)) {
            seenIds.insert(ch.id);
            out.append(ch);
        }
        return;
    }
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.value().isObject() || it.value().isArray()) {
            extractInnerTubeChannels(it.value(), out, seenIds, maxCount);
            if (out.size() >= maxCount)
                return;
        }
    }
}

void extractInnerTubeChapters(const QJsonValue &val, QVector<TubeChapter> &out) {
    if (val.isArray()) {
        for (const QJsonValue &item : val.toArray())
            extractInnerTubeChapters(item, out);
        return;
    }
    if (!val.isObject())
        return;
    const QJsonObject obj = val.toObject();
    if (obj.contains(QStringLiteral("chapterRenderer"))) {
        const QJsonObject cr = obj.value(QStringLiteral("chapterRenderer")).toObject();
        TubeChapter ch;
        ch.title = extractTextRuns(cr.value(QStringLiteral("title")));
        ch.startSeconds = cr.value(QStringLiteral("timeRangeStartMillis")).toDouble(0.0) / 1000.0;
        if (!ch.title.isEmpty())
            out.append(ch);
        return;
    }
    for (auto it = obj.begin(); it != obj.end(); ++it) {
        if (it.value().isObject() || it.value().isArray())
            extractInnerTubeChapters(it.value(), out);
    }
}

int parseHeightLabel(const QJsonObject &so) {
    const int h = so.value(QStringLiteral("height")).toInt(0);
    if (h > 0)
        return h;
    const QString qLabel = so.value(QStringLiteral("qualityLabel")).toString();
    const QString q = so.value(QStringLiteral("quality")).toString();
    const QString res = so.value(QStringLiteral("resolution")).toString();
    const QString size = so.value(QStringLiteral("size")).toString();

    static const QRegularExpression pRe(QStringLiteral("(\\d{3,4})p"));
    for (const QString &cand : {qLabel, q, res}) {
        const auto m = pRe.match(cand);
        if (m.hasMatch())
            return m.captured(1).toInt();
    }
    static const QRegularExpression whRe(QStringLiteral("\\d{3,4}\\s*[xX]\\s*(\\d{3,4})"));
    for (const QString &cand : {res, size}) {
        const auto m = whRe.match(cand);
        if (m.hasMatch())
            return m.captured(1).toInt();
    }
    const QString qLow = q.toLower();
    if (qLow == QLatin1String("hd1080")) return 1080;
    if (qLow == QLatin1String("hd720")) return 720;
    if (qLow == QLatin1String("large")) return 480;
    if (qLow == QLatin1String("medium")) return 360;
    if (qLow == QLatin1String("small")) return 240;
    if (qLow == QLatin1String("tiny")) return 144;
    return 0;
}

int videoCodecBonus(const QString &codecOrType, bool preferHardwareVp9 = true) {
    const QString c = codecOrType.toLower();
    if (c.contains(QLatin1String("vp9")) || c.contains(QLatin1String("vp09")))
        return preferHardwareVp9 ? 440 : 120;
    if (c.contains(QLatin1String("avc1")) || c.contains(QLatin1String("h264")))
        return 400;
    if (c.contains(QLatin1String("hev1")) || c.contains(QLatin1String("hvc1")) ||
        c.contains(QLatin1String("h265")) || c.contains(QLatin1String("hevc")))
        return preferHardwareVp9 ? 360 : 100;
    if (c.contains(QLatin1String("av01")) || c.contains(QLatin1String("av1")))
        return -800; // Snapdragon 665 lacks AV1 HW decode
    if (c.contains(QLatin1String("mp4")))
        return 50;
    return 0;
}

int parseAudioSampleRate(const QJsonObject &ao) {
    const QJsonValue v = ao.value(QStringLiteral("audioSampleRate"));
    if (v.isDouble())
        return v.toInt(0);
    if (v.isString())
        return v.toString().trimmed().toInt();
    const QJsonValue asr = ao.value(QStringLiteral("asr"));
    if (asr.isDouble())
        return asr.toInt(0);
    if (asr.isString())
        return asr.toString().trimmed().toInt();
    return 0;
}

QString detectAudioCodecName(const QJsonObject &ao, const QString &mimeOrType) {
    const QString low = (mimeOrType + QLatin1Char(' ') +
                         ao.value(QStringLiteral("codec")).toString() + QLatin1Char(' ') +
                         ao.value(QStringLiteral("encoding")).toString())
                            .toLower();
    const int itag = ao.value(QStringLiteral("itag")).toInt(0);
    if (low.contains(QLatin1String("opus")) || itag == 251 || itag == 250 || itag == 249)
        return QStringLiteral("opus");
    if (low.contains(QLatin1String("mp4a")) || low.contains(QLatin1String("aac")) || itag == 140 || itag == 139)
        return QStringLiteral("aac");
    if (low.contains(QLatin1String("vorbis")))
        return QStringLiteral("vorbis");
    return {};
}

int scoreAudioObject(const QJsonObject &ao, const QString &mimeOrType, int bitrate) {
    int score = bitrate;
    const QString trackType = ao.value(QStringLiteral("audioTrackType")).toString().toUpper();
    if (trackType.contains(QLatin1String("DUBBED")))
        score -= 500000;
    else if (trackType.contains(QLatin1String("ORIGINAL")) || trackType.contains(QLatin1String("DEFAULT")))
        score += 200000;
    const QJsonObject at = ao.value(QStringLiteral("audioTrack")).toObject();
    if (!at.isEmpty()) {
        if (at.value(QStringLiteral("audioIsDefault")).toBool(false))
            score += 250000;
        const QString dname = at.value(QStringLiteral("displayName")).toString().toLower();
        if (dname.contains(QLatin1String("original")))
            score += 200000;
    }

    // Rec #2/#3: Prefer native 48 kHz Opus (itag 251) over 44.1 kHz AAC (itag 140)
    // to match SM6125 LPASS / AW88166 48 kHz hardware natively with zero PipeWire resampling.
    const int itag = ao.value(QStringLiteral("itag")).toInt(0);
    const int sampleRate = parseAudioSampleRate(ao);
    const QString codec = detectAudioCodecName(ao, mimeOrType);
    if (codec == QLatin1String("opus")) {
        score += 120000;
        if (itag == 251)
            score += 35000;
        if (sampleRate == 48000 || sampleRate == 0)
            score += 25000; // YouTube Opus streams are natively 48 kHz
    } else if (codec == QLatin1String("aac") || mimeOrType.contains(QLatin1String("mp4"), Qt::CaseInsensitive)) {
        score += 40000;
        if (sampleRate == 48000)
            score += 15000;
    }
    return score;
}

QString pickInvidiousThumb(const QJsonArray &thumbs) {
    QString mediumUrl;
    QString hqUrl;
    QString firstUrl;
    for (const QJsonValue &v : thumbs) {
        const QJsonObject o = v.toObject();
        const QString q = o.value(QStringLiteral("quality")).toString().toLower();
        const QString u = o.value(QStringLiteral("url")).toString();
        if (u.isEmpty())
            continue;
        if (firstUrl.isEmpty())
            firstUrl = u;
        if (q == QLatin1String("medium"))
            mediumUrl = u;
        else if (q == QLatin1String("high"))
            hqUrl = u;
    }
    if (!hqUrl.isEmpty()) return hqUrl;
    if (!mediumUrl.isEmpty()) return mediumUrl;
    return firstUrl;
}

QString pickYtDlpThumb(const QJsonObject &o) {
    const QString single = o.value(QStringLiteral("thumbnail")).toString();
    if (!single.isEmpty())
        return single;
    const QJsonArray thumbs = o.value(QStringLiteral("thumbnails")).toArray();
    if (!thumbs.isEmpty()) {
        const int idx = std::min<int>(thumbs.size() - 1, thumbs.size() / 2);
        const QString mid = thumbs.at(idx).toObject().value(QStringLiteral("url")).toString();
        if (!mid.isEmpty())
            return mid;
        return thumbs.last().toObject().value(QStringLiteral("url")).toString();
    }
    return {};
}

QVector<TubeChapter> parseChaptersFromDescription(const QString &desc) {
    QVector<TubeChapter> out;
    if (desc.isEmpty())
        return out;
    static const QRegularExpression lineRe(
        QStringLiteral("^\\s*(?:[-*]\\s*)?(?:(\\d{1,2}):)?(\\d{1,2}):(\\d{2})\\s+(.+?)\\s*$"),
        QRegularExpression::MultilineOption);
    auto it = lineRe.globalMatch(desc);
    while (it.hasNext()) {
        const auto m = it.next();
        const double hrs = m.captured(1).isEmpty() ? 0.0 : m.captured(1).toDouble();
        const double mins = m.captured(2).toDouble();
        const double secs = m.captured(3).toDouble();
        TubeChapter ch;
        ch.startSeconds = hrs * 3600.0 + mins * 60.0 + secs;
        ch.title = m.captured(4).trimmed();
        if (!ch.title.isEmpty())
            out.append(ch);
    }
    return (out.size() >= 2) ? out : QVector<TubeChapter>{};
}

QString baseUrlFromReply(const QUrl &finalUrl, const QString &suffixPath, const QString &fallback) {
    QString s = finalUrl.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
    if (s.endsWith(suffixPath, Qt::CaseInsensitive))
        s.chop(suffixPath.size());
    return stripTrailingSlash(s.isEmpty() ? fallback : s);
}

bool isJsonArrayOrObject(const QByteArray &bytes) {
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    return err.error == QJsonParseError::NoError && (doc.isArray() || doc.isObject());
}

QString formatRelativeDate(qint64 epochSec) {
    if (epochSec <= 0)
        return {};
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const qint64 diff = std::max<qint64>(0, now - epochSec);
    if (diff < 3600)
        return QStringLiteral("%1m ago").arg(std::max<qint64>(1, diff / 60));
    if (diff < 86400)
        return QStringLiteral("%1h ago").arg(diff / 3600);
    if (diff < 86400 * 30)
        return QStringLiteral("%1d ago").arg(diff / 86400);
    return QDateTime::fromSecsSinceEpoch(epochSec).date().toString(QStringLiteral("MMM d"));
}

struct ParsedAtomFeed {
    QString channelName;
    QVector<TubeTrack> tracks;
};

ParsedAtomFeed parseAtomFeedXml(const QByteArray &xmlBytes, const QString &fallbackChannelId) {
    ParsedAtomFeed res;
    QXmlStreamReader xml(xmlBytes);
    QString feedAuthor;
    QString feedTitle;
    QString feedChannelId = fallbackChannelId;
    bool inEntry = false;
    bool inAuthor = false;
    TubeTrack cur;

    while (!xml.atEnd()) {
        const auto tok = xml.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString name = xml.name().toString();
            const QString ns = xml.namespaceUri().toString();
            if (name == QLatin1String("entry")) {
                inEntry = true;
                cur = TubeTrack{};
                cur.channelId = feedChannelId;
                cur.artist = feedAuthor.isEmpty() ? feedTitle : feedAuthor;
            } else if (name == QLatin1String("author")) {
                inAuthor = true;
            } else if (!inEntry) {
                if (name == QLatin1String("channelId") && feedChannelId.isEmpty()) {
                    feedChannelId = xml.readElementText().trimmed();
                } else if (inAuthor && name == QLatin1String("name")) {
                    feedAuthor = xml.readElementText().trimmed();
                } else if (name == QLatin1String("title") && feedTitle.isEmpty()) {
                    feedTitle = xml.readElementText().trimmed();
                }
            } else {
                if (name == QLatin1String("videoId")) {
                    cur.id = xml.readElementText().trimmed();
                } else if (name == QLatin1String("channelId")) {
                    cur.channelId = xml.readElementText().trimmed();
                } else if (name == QLatin1String("title") && cur.title.isEmpty()) {
                    cur.title = xml.readElementText().trimmed();
                } else if (name == QLatin1String("published")) {
                    const QString pub = xml.readElementText().trimmed();
                    const QDateTime dt = QDateTime::fromString(pub, Qt::ISODate);
                    if (dt.isValid()) {
                        cur.publishedEpochSec = dt.toSecsSinceEpoch();
                        cur.publishedText = formatRelativeDate(cur.publishedEpochSec);
                    }
                } else if (inAuthor && name == QLatin1String("name")) {
                    cur.artist = xml.readElementText().trimmed();
                } else if (name == QLatin1String("thumbnail") && ns.contains(QLatin1String("mrss"))) {
                    const QString u = xml.attributes().value(QStringLiteral("url")).toString().trimmed();
                    if (!u.isEmpty() && cur.artworkUrl.isEmpty())
                        cur.artworkUrl = u;
                } else if (name == QLatin1String("thumbnail") && cur.artworkUrl.isEmpty()) {
                    const QString u = xml.attributes().value(QStringLiteral("url")).toString().trimmed();
                    if (!u.isEmpty())
                        cur.artworkUrl = u;
                } else if (name == QLatin1String("statistics")) {
                    const QString v = xml.attributes().value(QStringLiteral("views")).toString();
                    bool ok = false;
                    const qint64 vi = v.toLongLong(&ok);
                    if (ok) cur.views = vi;
                } else if (name == QLatin1String("link")) {
                    const QString href = xml.attributes().value(QStringLiteral("href")).toString();
                    if (href.contains(QLatin1String("/shorts/")))
                        cur.isShort = true;
                    if (cur.id.isEmpty() && href.contains(QLatin1String("v=")))
                        cur.id = normalizeVideoId(href);
                }
            }
        } else if (tok == QXmlStreamReader::EndElement) {
            const QString name = xml.name().toString();
            if (name == QLatin1String("author")) {
                inAuthor = false;
            } else if (name == QLatin1String("entry") && inEntry) {
                inEntry = false;
                if (!cur.id.isEmpty()) {
                    if (cur.channelId.isEmpty())
                        cur.channelId = feedChannelId;
                    if (cur.artist.isEmpty())
                        cur.artist = feedAuthor.isEmpty() ? feedTitle : feedAuthor;
                    if (cur.channelUrl.isEmpty() && !cur.channelId.isEmpty())
                        cur.channelUrl = QStringLiteral("/channel/") + cur.channelId;
                    if (cur.artworkUrl.isEmpty())
                        cur.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/mqdefault.jpg").arg(cur.id);
                    res.tracks.append(cur);
                }
            }
        }
    }
    res.channelName = feedAuthor.isEmpty() ? feedTitle : feedAuthor;
    return res;
}

QVector<TubeTrack> parseWorkerTrackArray(const QJsonArray &arr) {
    QVector<TubeTrack> out;
    out.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        TubeTrack t;
        t.id = o.value(QStringLiteral("id")).toString().trimmed();
        t.title = o.value(QStringLiteral("title")).toString();
        t.artist = o.value(QStringLiteral("artist")).toString();
        t.channelId = normalizeChannelId(o.value(QStringLiteral("channelId")).toString());
        t.channelUrl = o.value(QStringLiteral("channelUrl")).toString();
        t.artworkUrl = o.value(QStringLiteral("artworkUrl")).toString();
        t.durationSeconds = o.value(QStringLiteral("durationSeconds")).toDouble(0.0);
        t.views = o.value(QStringLiteral("views")).toInteger(-1);
        t.isShort = o.value(QStringLiteral("isShort")).toBool(false);
        if (!t.id.isEmpty())
            out.append(t);
    }
    return out;
}

// Map curated topic names to verified official YouTube topic browseIds or fresh weekly search queries
QString officialBrowseIdForTopic(const QString &topic) {
    const QString t = topic.trimmed().toLower();
    if (t == QLatin1String("gaming")) return QStringLiteral("UCOpNcN46UbXVtpKMrmU4Abg");
    if (t == QLatin1String("music")) return QStringLiteral("UC-9-kyTW8ZkZNDHQJ6FgpwQ");
    if (t == QLatin1String("news")) return QStringLiteral("UCYfdidRxbB8Qhf0Nx7ioOYw");
    if (t == QLatin1String("sports")) return QStringLiteral("UCEgdi0XIXXZ-qJOFPf4JSKw");
    if (t == QLatin1String("learning")) return QStringLiteral("UCtFRv9O2AHqOZjjynzrv-xg");
    if (t == QLatin1String("live")) return QStringLiteral("UC4R8DWoMoI7CAwX8_LjQHig");
    if (t == QLatin1String("movies")) return QStringLiteral("UClgRkhTL3_hImCAmdLfDE4g");
    return {};
}

QString searchQueryForTopic(const QString &topic) {
    const QString t = topic.trimmed().toLower();
    if (t == QLatin1String("trending")) return QStringLiteral("trending popular videos");
    if (t == QLatin1String("tech")) return QStringLiteral("tech review hardware linux gadgets");
    if (t == QLatin1String("science")) return QStringLiteral("science documentary space physics explained");
    return topic.trimmed();
}

} // namespace

QStringList TubeClient::availableHomeTopics() {
    return {
        QStringLiteral("Trending"),
        QStringLiteral("Gaming"),
        QStringLiteral("Tech"),
        QStringLiteral("Music"),
        QStringLiteral("Science"),
        QStringLiteral("News"),
        QStringLiteral("Sports"),
        QStringLiteral("Learning"),
        QStringLiteral("Live"),
        QStringLiteral("Movies"),
    };
}

int TubeClient::scoreAudioCandidate(const QJsonObject &ao, const QString &mimeOrType, int bitrate) {
    return scoreAudioObject(ao, mimeOrType, bitrate);
}

int TubeClient::scoreVideoCandidate(const QString &codec,
                                    int height,
                                    double fps,
                                    int maxHeight,
                                    bool allow1080p60,
                                    bool preferHardwareVp9) {
    if (height <= 0 || height > maxHeight)
        return std::numeric_limits<int>::min();

    const QString c = codec.trimmed().toLower();
    const bool isVp9 = c.contains(QLatin1String("vp9")) || c.contains(QLatin1String("vp09"));
    const bool isAvc = c.contains(QLatin1String("avc1")) || c.contains(QLatin1String("h264"));
    const bool isHevc = c.contains(QLatin1String("hev1")) || c.contains(QLatin1String("hvc1")) ||
                        c.contains(QLatin1String("h265")) || c.contains(QLatin1String("hevc"));
    const bool isAv1 = c.contains(QLatin1String("av01")) || c.contains(QLatin1String("av1"));

    // When duotube-sink (Venus zero-copy DMABUF) is active, both VP9 (v4l2vp9dec) and H.264 (v4l2h264dec)
    // are hardware-accelerated on SM6125, with VP9 preferred for 30-40% lower bitrate & cleaner quality.
    // When libmpv fallback is active, H.264 remains Tier 1 because libmpv v4l2m2m-copy targets H.264.
    // AV1 is always deprioritized because SM6125 Venus has no AV1 HW decoder.
    const bool isVenusTier1 = preferHardwareVp9 ? (isVp9 || isAvc || isHevc) : isAvc;
    const int codecTieBonus = preferHardwareVp9
                                  ? (isVp9 ? 20000 : (isAvc ? 10000 : (isHevc ? 5000 : 0)))
                                  : (isAvc ? 20000 : (isVp9 ? 5000 : 0));

    if (maxHeight >= 1080 && !allow1080p60) {
        if (isVenusTier1 && height <= 1080 && height > 720 && fps <= 32.0)
            return 1000000 + codecTieBonus + height * 100;
        if (isVenusTier1 && height <= 720 && fps <= 62.0)
            return 900000 + codecTieBonus + height * 100 + static_cast<int>(fps * 10);
        if (isVenusTier1 && height <= 1080)
            return 700000 + codecTieBonus + height * 100;
        if (!isAv1)
            return 400000 + codecTieBonus + height * 100;
        return 100000 + height * 10;
    }

    const int base = isVenusTier1 ? 900000 : (!isAv1 ? 400000 : 100000);
    return base + codecTieBonus + height * 100 + static_cast<int>(fps * 5);
}

TubeClient::TubeClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {}

TubeClient::~TubeClient() {
    stopWorker();
    auto killProc = [](QPointer<QProcess> &proc) {
        if (proc && proc->state() != QProcess::NotRunning) {
            proc->kill();
            proc->waitForFinished(500);
        }
    };
    killProc(m_ytdlpSearchProc);
    killProc(m_ytdlpResolveProc);
}

void TubeClient::setConfig(const TubeConfig &cfg) {
    m_cfg = cfg;
    m_cfg.serverUrl = stripTrailingSlash(m_cfg.serverUrl);
    for (QString &fb : m_cfg.fallbackServers)
        fb = stripTrailingSlash(fb);
    m_cfg.fallbackServers.removeAll(QString{});
}

QString TubeClient::locateBackendWorkerScript() {
    const QString envPath = qEnvironmentVariable("DUOTUBE_WORKER_PATH").trimmed();
    if (!envPath.isEmpty() && QFileInfo::exists(envPath))
        return envPath;

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        appDir + QStringLiteral("/../lib/duotube/duotube-backend-worker.py"),
        QStringLiteral("/usr/local/lib/duotube/duotube-backend-worker.py"),
        QStringLiteral("/usr/lib/duotube/duotube-backend-worker.py"),
        appDir + QStringLiteral("/backend/duotube-backend-worker.py"),
        appDir + QStringLiteral("/../../../apps/duotube/backend/duotube-backend-worker.py"),
    };
    for (const QString &cand : candidates) {
        const QFileInfo fi(cand);
        if (fi.exists() && fi.isFile())
            return fi.canonicalFilePath();
    }
    return {};
}

bool TubeClient::isYtDlpAvailable() {
    if (!locateBackendWorkerScript().isEmpty() &&
        !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()) {
        return true;
    }
    return !QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty();
}

void TubeClient::cancelPendingProbe() {
    ++m_probeGen;
}

QStringList TubeClient::configuredServerPool() const {
    QStringList pool;
    auto addRaw = [&pool](const QString &raw) {
        static const QRegularExpression splitRe(QStringLiteral("[,;\\r\\n]+"));
        for (const QString &tok : raw.split(splitRe, Qt::SkipEmptyParts)) {
            const QString s = stripTrailingSlash(tok);
            if (!s.isEmpty() && !pool.contains(s))
                pool.append(s);
        }
    };
    addRaw(m_cfg.serverUrl);
    for (const QString &fb : m_cfg.fallbackServers)
        addRaw(fb);
    return pool;
}

bool TubeClient::isServerInCooldown(const QString &baseUrl) const {
    const qint64 until = m_serverCooldownUntilMs.value(stripTrailingSlash(baseUrl), 0);
    return until > QDateTime::currentMSecsSinceEpoch();
}

void TubeClient::resetServerHealth() {
    m_serverCooldownUntilMs.clear();
}

QStringList TubeClient::healthyOrderedServers() const {
    const QStringList all = configuredServerPool();
    QStringList healthy;
    QStringList cooled;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (const QString &s : all) {
        if (m_serverCooldownUntilMs.value(s, 0) > now)
            cooled.append(s);
        else
            healthy.append(s);
    }
    healthy.append(cooled);
    return healthy;
}

void TubeClient::markServerFailure(const QString &baseUrl) {
    const QString key = stripTrailingSlash(baseUrl);
    if (!key.isEmpty())
        m_serverCooldownUntilMs.insert(key, QDateTime::currentMSecsSinceEpoch() + kInstanceCooldownMs);
}

void TubeClient::markServerSuccess(const QString &baseUrl) {
    m_serverCooldownUntilMs.remove(stripTrailingSlash(baseUrl));
}

QString TubeClient::resolveUrlForServer(const QString &baseUrl, const QString &href) const {
    if (href.isEmpty())
        return {};
    const QUrl u(href);
    if (!u.isRelative())
        return href;
    const QString base = baseUrl.isEmpty() ? m_cfg.serverUrl : baseUrl;
    if (base.isEmpty())
        return href;
    return QUrl(stripTrailingSlash(base) + QLatin1Char('/')).resolved(u).toString();
}

QString TubeClient::resolveUrl(const QString &href) const {
    return resolveUrlForServer(m_cfg.serverUrl, href);
}

QNetworkRequest TubeClient::makeRequest(const QString &url) const {
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(12000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json, application/atom+xml, application/xml, */*");
    return req;
}

QNetworkRequest TubeClient::makeInnerTubeRequest(const QString &endpointPath, bool iosClient) const {
    const QString base = m_cfg.innertubeBaseUrl.trimmed().isEmpty()
                             ? QStringLiteral("https://www.youtube.com")
                             : stripTrailingSlash(m_cfg.innertubeBaseUrl);
    QNetworkRequest req{QUrl(base + endpointPath + QStringLiteral("?prettyPrint=false"))};
    req.setTransferTimeout(10000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    if (iosClient) {
        req.setRawHeader("User-Agent", kIosUserAgent);
        req.setRawHeader("X-YouTube-Client-Name", "5");
        req.setRawHeader("X-YouTube-Client-Version", kIosClientVersion);
    } else {
        req.setRawHeader("User-Agent", kWebUserAgent);
        req.setRawHeader("X-YouTube-Client-Name", "1");
        req.setRawHeader("X-YouTube-Client-Version", kWebClientVersion);
        req.setRawHeader("Origin", "https://www.youtube.com");
    }
    return req;
}

QJsonObject TubeClient::makeInnerTubeContext(bool iosClient) const {
    QJsonObject client;
    const QString gl = m_cfg.region.trimmed().isEmpty() ? QStringLiteral("US") : m_cfg.region.trimmed().toUpper();
    client.insert(QStringLiteral("hl"), QStringLiteral("en"));
    client.insert(QStringLiteral("gl"), gl);
    if (iosClient) {
        client.insert(QStringLiteral("clientName"), QStringLiteral("IOS"));
        client.insert(QStringLiteral("clientVersion"), QString::fromLatin1(kIosClientVersion));
        client.insert(QStringLiteral("deviceMake"), QStringLiteral("Apple"));
        client.insert(QStringLiteral("deviceModel"), QStringLiteral("iPhone16,2"));
        client.insert(QStringLiteral("osName"), QStringLiteral("iPhone"));
        client.insert(QStringLiteral("osVersion"), QStringLiteral("18.3.2.22D82"));
    } else {
        client.insert(QStringLiteral("clientName"), QStringLiteral("WEB"));
        client.insert(QStringLiteral("clientVersion"), QString::fromLatin1(kWebClientVersion));
    }
    QJsonObject ctx;
    ctx.insert(QStringLiteral("client"), client);
    return ctx;
}

// ---------------------------------------------------------------------------
// Persistent Warm Upstream JSON-RPC Worker (Lazy-started fallback + playlists)
// ---------------------------------------------------------------------------

bool TubeClient::ensureWorkerStarted() {
    if (m_workerProc && m_workerProc->state() == QProcess::Running)
        return true;

    const QString script = locateBackendWorkerScript();
    const QString py = QStandardPaths::findExecutable(QStringLiteral("python3"));
    if (script.isEmpty() || py.isEmpty())
        return false;

    stopWorker();

    auto *proc = new QProcess(this);
    m_workerProc = proc;
    m_workerReadBuf.clear();

    connect(proc, &QProcess::readyReadStandardOutput, this, &TubeClient::onWorkerReadyRead);
    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus status) {
        if (m_workerProc == proc)
            m_workerProc = nullptr;
        const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        proc->deleteLater();
        failAllPendingRpcs(err.isEmpty()
                               ? QStringLiteral("Upstream worker exited (code=%1, status=%2)")
                                     .arg(exitCode)
                                     .arg(static_cast<int>(status))
                               : err);
    });
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError) {
        if (m_workerProc == proc && proc->state() == QProcess::NotRunning) {
            m_workerProc = nullptr;
            const QString err = proc->errorString();
            proc->deleteLater();
            failAllPendingRpcs(QStringLiteral("Upstream worker error: %1").arg(err));
        }
    });

    proc->start(py, {QStringLiteral("-u"), script});
    if (!proc->waitForStarted(3000)) {
        m_workerProc = nullptr;
        proc->deleteLater();
        return false;
    }
    return true;
}

void TubeClient::stopWorker() {
    failAllPendingRpcs(QStringLiteral("Upstream worker restarted"));
    if (m_workerProc) {
        QProcess *proc = m_workerProc.data();
        m_workerProc = nullptr;
        proc->disconnect(this);
        if (proc->state() != QProcess::NotRunning) {
            proc->closeWriteChannel();
            if (!proc->waitForFinished(600)) {
                proc->kill();
                proc->waitForFinished(400);
            }
        }
        proc->deleteLater();
    }
    m_workerReadBuf.clear();
}

void TubeClient::failAllPendingRpcs(const QString &reason) {
    if (m_pendingRpcs.isEmpty())
        return;
    const auto copy = m_pendingRpcs;
    m_pendingRpcs.clear();
    for (auto it = copy.cbegin(); it != copy.cend(); ++it) {
        if (it.value().timeoutTimer) {
            it.value().timeoutTimer->stop();
            it.value().timeoutTimer->deleteLater();
        }
        if (it.value().callback)
            it.value().callback(false, {}, reason);
    }
}

void TubeClient::sendWorkerRpc(const QJsonObject &payload,
                               int timeoutMs,
                               std::function<void(bool ok, const QJsonObject &resp, const QString &err)> callback) {
    if (!ensureWorkerStarted()) {
        if (callback)
            callback(false, {}, QStringLiteral("Upstream Python worker unavailable"));
        return;
    }

    const quint64 rpcId = m_nextRpcId++;
    QJsonObject req = payload;
    req.insert(QStringLiteral("id"), static_cast<qint64>(rpcId));

    PendingRpc pending;
    pending.id = rpcId;
    pending.op = payload.value(QStringLiteral("op")).toString();
    pending.callback = std::move(callback);
    pending.timeoutTimer = new QTimer(this);
    pending.timeoutTimer->setSingleShot(true);
    pending.timeoutTimer->setInterval(timeoutMs);
    connect(pending.timeoutTimer, &QTimer::timeout, this, [this, rpcId]() {
        if (!m_pendingRpcs.contains(rpcId))
            return;
        const PendingRpc p = m_pendingRpcs.take(rpcId);
        if (p.timeoutTimer)
            p.timeoutTimer->deleteLater();
        if (p.callback)
            p.callback(false, {}, QStringLiteral("Upstream worker timed out (%1)").arg(p.op));
    });
    pending.timeoutTimer->start();
    m_pendingRpcs.insert(rpcId, pending);

    QByteArray line = QJsonDocument(req).toJson(QJsonDocument::Compact);
    line.append('\n');
    m_workerProc->write(line);
}

void TubeClient::onWorkerReadyRead() {
    if (!m_workerProc)
        return;
    m_workerReadBuf.append(m_workerProc->readAllStandardOutput());
    while (true) {
        const int nl = m_workerReadBuf.indexOf('\n');
        if (nl < 0)
            break;
        const QByteArray line = m_workerReadBuf.left(nl).trimmed();
        m_workerReadBuf.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        QJsonParseError perr;
        const QJsonDocument doc = QJsonDocument::fromJson(line, &perr);
        if (perr.error != QJsonParseError::NoError || !doc.isObject())
            continue;
        const QJsonObject resp = doc.object();
        const quint64 rpcId = static_cast<quint64>(resp.value(QStringLiteral("id")).toInteger(0));
        if (!m_pendingRpcs.contains(rpcId))
            continue;
        const PendingRpc p = m_pendingRpcs.take(rpcId);
        if (p.timeoutTimer) {
            p.timeoutTimer->stop();
            p.timeoutTimer->deleteLater();
        }
        const bool ok = resp.value(QStringLiteral("ok")).toBool(false);
        const QString err = resp.value(QStringLiteral("error")).toString();
        if (p.callback)
            p.callback(ok, resp, err);
    }
}

void TubeClient::checkUpstreamStatus() {
    const QString script = locateBackendWorkerScript();
    if (script.isEmpty() || QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()) {
        TubeUpstreamStatus st;
        st.available = !QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty();
        st.sourceKind = QStringLiteral("cli");
        st.ytdlpVersion = st.available ? QStringLiteral("system-cli") : QStringLiteral("unavailable");
        if (!st.available)
            st.error = QStringLiteral("yt-dlp not installed");
        Q_EMIT upstreamStatusReady(st);
        return;
    }

    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("status"));
    req.insert(QStringLiteral("poTokenServer"), m_cfg.poTokenServer);
    // 15 s timeout so cold zipapp import on LITTLE cores never false-fails
    sendWorkerRpc(req, 15000, [this, script](bool ok, const QJsonObject &resp, const QString &err) {
        TubeUpstreamStatus st;
        st.available = ok;
        st.workerPath = script;
        st.ytdlpVersion = resp.value(QStringLiteral("version")).toString();
        st.sourceKind = resp.value(QStringLiteral("source")).toString();
        st.jsRuntime = resp.value(QStringLiteral("jsRuntime")).toString();
        st.jsRuntimePath = resp.value(QStringLiteral("jsRuntimePath")).toString();
        st.poTokenReachable = resp.value(QStringLiteral("poTokenReachable")).toBool(false);
        st.error = ok ? QString{} : (err.isEmpty() ? resp.value(QStringLiteral("error")).toString() : err);
        Q_EMIT upstreamStatusReady(st);
    });
}

void TubeClient::updateUpstreamBackend(const QString &overrideUrl) {
    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("update_upstream"));
    const QString u = overrideUrl.trimmed().isEmpty() ? m_cfg.upstreamUpdateUrl.trimmed() : overrideUrl.trimmed();
    if (!u.isEmpty())
        req.insert(QStringLiteral("url"), u);

    sendWorkerRpc(req, 45000, [this](bool ok, const QJsonObject &resp, const QString &err) {
        if (!ok) {
            Q_EMIT upstreamUpdateFinished(false, err.isEmpty() ? QStringLiteral("Upstream update failed") : err, {});
            return;
        }
        const QString newVer = resp.value(QStringLiteral("version")).toString();
        const QString prevVer = resp.value(QStringLiteral("previousVersion")).toString();
        const bool restart = resp.value(QStringLiteral("restartRequired")).toBool(true);
        if (restart)
            stopWorker();
        const QString msg = prevVer.isEmpty()
                                ? QStringLiteral("Updated upstream yt-dlp to %1").arg(newVer)
                                : QStringLiteral("Updated upstream yt-dlp: %1 → %2").arg(prevVer, newVer);
        Q_EMIT upstreamUpdateFinished(true, msg, newVer);
        checkUpstreamStatus();
    });
}

// ---------------------------------------------------------------------------
// Native InnerTube JSON API Helpers (Browse / Search / Next / Player IOS)
// ---------------------------------------------------------------------------

void TubeClient::fetchInnerTubeBrowse(const QString &browseId,
                                      const QString &params,
                                      std::function<void(bool ok, const QJsonObject &root, const QString &err)> cb) {
    QJsonObject body;
    body.insert(QStringLiteral("context"), makeInnerTubeContext(false));
    body.insert(QStringLiteral("browseId"), browseId);
    if (!params.isEmpty())
        body.insert(QStringLiteral("params"), params);

    QNetworkReply *reply = m_nam->post(makeInnerTubeRequest(QStringLiteral("/youtubei/v1/browse"), false),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, cb = std::move(cb)]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, code > 0 ? QStringLiteral("HTTP %1").arg(code) : errStr);
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        if (!doc.isObject()) {
            if (cb) cb(false, {}, QStringLiteral("Invalid InnerTube browse JSON"));
            return;
        }
        if (cb) cb(true, doc.object(), {});
    });
}

void TubeClient::fetchInnerTubeSearch(const QString &query,
                                      const QString &params,
                                      int,
                                      std::function<void(bool ok, const QJsonObject &root, const QString &err)> cb) {
    QJsonObject body;
    body.insert(QStringLiteral("context"), makeInnerTubeContext(false));
    body.insert(QStringLiteral("query"), query);
    if (!params.isEmpty())
        body.insert(QStringLiteral("params"), params);

    QNetworkReply *reply = m_nam->post(makeInnerTubeRequest(QStringLiteral("/youtubei/v1/search"), false),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, cb = std::move(cb)]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, code > 0 ? QStringLiteral("HTTP %1").arg(code) : errStr);
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        if (!doc.isObject()) {
            if (cb) cb(false, {}, QStringLiteral("Invalid InnerTube search JSON"));
            return;
        }
        if (cb) cb(true, doc.object(), {});
    });
}

void TubeClient::fetchInnerTubeTopic(const QString &topic,
                                     std::function<void(bool ok, const QVector<TubeTrack> &tracks, const QString &err)> cb) {
    const QString browseId = officialBrowseIdForTopic(topic);
    if (!browseId.isEmpty()) {
        fetchInnerTubeBrowse(browseId, {}, [cb = std::move(cb)](bool ok, const QJsonObject &root, const QString &err) {
            if (!ok) {
                if (cb) cb(false, {}, err);
                return;
            }
            QVector<TubeTrack> out;
            QSet<QString> seen;
            extractInnerTubeVideos(root, out, seen, 24);
            if (cb) cb(!out.isEmpty(), out, out.isEmpty() ? QStringLiteral("Empty topic feed") : QString{});
        });
        return;
    }

    const QString q = searchQueryForTopic(topic);
    // params="EgQIAxAB" = Videos uploaded this week (fresh topic feed)
    fetchInnerTubeSearch(q, QStringLiteral("EgQIAxAB"), 20, [cb = std::move(cb)](bool ok, const QJsonObject &root, const QString &err) {
        if (!ok) {
            if (cb) cb(false, {}, err);
            return;
        }
        QVector<TubeTrack> out;
        QSet<QString> seen;
        extractInnerTubeVideos(root, out, seen, 20);
        if (cb) cb(!out.isEmpty(), out, out.isEmpty() ? QStringLiteral("No topic videos") : QString{});
    });
}

void TubeClient::fetchInnerTubeNextExtras(const QString &videoId) {
    if (videoId.trimmed().isEmpty())
        return;
    QJsonObject body;
    body.insert(QStringLiteral("context"), makeInnerTubeContext(false));
    body.insert(QStringLiteral("videoId"), videoId.trimmed());

    QNetworkReply *reply = m_nam->post(makeInnerTubeRequest(QStringLiteral("/youtubei/v1/next"), false),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, videoId]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300)
            return;
        const QJsonObject root = QJsonDocument::fromJson(bytes).object();
        if (root.isEmpty())
            return;
        QVector<TubeChapter> chapters;
        extractInnerTubeChapters(root, chapters);
        QVector<TubeTrack> related;
        QSet<QString> seen{videoId};
        extractInnerTubeVideos(root, related, seen, 16);
        if (!chapters.isEmpty() || !related.isEmpty())
            Q_EMIT videoExtrasLoaded(videoId, chapters, related);
    });
}

// ---------------------------------------------------------------------------
// Server Probing (Piped / Invidious / Invidious Companion)
// ---------------------------------------------------------------------------

void TubeClient::probeServer(const QString &rawUrl) {
    const quint64 gen = ++m_probeGen;
    static const QRegularExpression splitRe(QStringLiteral("[,;\\r\\n]+"));
    const QStringList entries = rawUrl.split(splitRe, Qt::SkipEmptyParts);
    const QString primaryRaw = entries.isEmpty() ? rawUrl : entries.first().trimmed();
    const QStringList candidates = duoshared::buildServerUrlCandidates(primaryRaw);
    if (candidates.isEmpty()) {
        Q_EMIT serverProbed(false, {}, {}, QStringLiteral("Enter a Piped / Invidious / Companion URL"));
        return;
    }
    probeCandidates(candidates, 0, {}, gen);
}

void TubeClient::probeCandidates(const QStringList &candidates, int index, const QString &firstError, quint64 probeGen) {
    if (probeGen != m_probeGen)
        return;
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverProbed(false, {}, {}, firstError);
        return;
    }
    const QString candidate = candidates.at(index);
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/trending?region=US"));
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError, probeGen]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();
        if (probeGen != m_probeGen)
            return;

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && isJsonArrayOrObject(body)) {
            const QString resolved = baseUrlFromReply(finalUrl, QStringLiteral("/trending"), candidate);
            m_cfg.apiFlavor = QStringLiteral("piped");
            Q_EMIT serverProbed(true, resolved, QStringLiteral("piped"),
                                QStringLiteral("Piped API reachable (%1)").arg(resolved));
            return;
        }
        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, reason) : firstError;

        if (code > 0) {
            probeInvidiousFallback(candidates, index, candidate, primary, probeGen);
            return;
        }
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, primary, probeGen);
            return;
        }
        Q_EMIT serverProbed(false, candidate, {}, primary);
    });
}

void TubeClient::probeInvidiousFallback(const QStringList &candidates,
                                        int index,
                                        const QString &candidate,
                                        const QString &firstError,
                                        quint64 probeGen) {
    if (probeGen != m_probeGen)
        return;
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/api/v1/trending?region=US"));
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError, probeGen]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();
        if (probeGen != m_probeGen)
            return;

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && isJsonArrayOrObject(body)) {
            const QString resolved = baseUrlFromReply(finalUrl, QStringLiteral("/api/v1/trending"), candidate);
            m_cfg.apiFlavor = QStringLiteral("invidious");
            Q_EMIT serverProbed(true, resolved, QStringLiteral("invidious"),
                                QStringLiteral("Invidious API reachable (%1)").arg(resolved));
            return;
        }
        probeCompanionFallback(candidates, index, candidate, firstError, probeGen);
    });
}

void TubeClient::probeCompanionFallback(const QStringList &candidates,
                                        int index,
                                        const QString &candidate,
                                        const QString &firstError,
                                        quint64 probeGen) {
    if (probeGen != m_probeGen)
        return;
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/companion/latest_version"));
    req.setTransferTimeout(4000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError, probeGen]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->readAll().trimmed();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();
        if (probeGen != m_probeGen)
            return;

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && !body.isEmpty()) {
            const QString resolved = baseUrlFromReply(finalUrl, QStringLiteral("/companion/latest_version"), candidate);
            m_cfg.apiFlavor = QStringLiteral("companion");
            Q_EMIT serverProbed(true, resolved, QStringLiteral("companion"),
                                QStringLiteral("Invidious Companion reachable (%1)").arg(resolved));
            return;
        }
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, firstError, probeGen);
            return;
        }
        Q_EMIT serverProbed(false, candidate, {}, firstError);
    });
}

TubeTrack TubeClient::parseTrackObject(const QJsonObject &obj, const QString &baseUrl) const {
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
    t.channelId = normalizeChannelId(obj.value(QStringLiteral("uploaderId")).toString());
    if (t.channelId.isEmpty())
        t.channelId = normalizeChannelId(obj.value(QStringLiteral("authorId")).toString());
    if (t.channelId.isEmpty() && !t.channelUrl.isEmpty())
        t.channelId = normalizeChannelId(t.channelUrl);

    t.album = obj.value(QStringLiteral("uploader")).toString();
    t.artworkUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("thumbnail")).toString());
    if (t.artworkUrl.isEmpty())
        t.artworkUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("thumbnailUrl")).toString());
    if (t.artworkUrl.isEmpty())
        t.artworkUrl = resolveUrlForServer(baseUrl, pickInvidiousThumb(obj.value(QStringLiteral("videoThumbnails")).toArray()));
    t.durationSeconds = obj.value(QStringLiteral("duration")).toDouble(0.0);
    if (t.durationSeconds <= 0.0)
        t.durationSeconds = obj.value(QStringLiteral("lengthSeconds")).toDouble(0.0);
    t.views = obj.value(QStringLiteral("views")).toInteger(-1);
    if (t.views < 0)
        t.views = obj.value(QStringLiteral("viewCount")).toInteger(-1);
    t.publishedText = obj.value(QStringLiteral("uploadedDate")).toString(obj.value(QStringLiteral("publishedText")).toString());
    t.isShort = obj.value(QStringLiteral("isShort")).toBool(false);
    t.streamUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("streamUrl")).toString());
    t.videoUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("videoUrl")).toString());
    return t;
}

// ---------------------------------------------------------------------------
// Home Feed Aggregator (Parallel Atom/RSS Subs + Native InnerTube Topics)
// ---------------------------------------------------------------------------

void TubeClient::fetchTrending() {
    fetchHomeFeed({}, {});
}

void TubeClient::fetchHomeFeed(const QVector<TubeChannel> &subs, const QString &topicFilter) {
    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::Piped) {
        const QStringList pool = healthyOrderedServers();
        if (pool.isEmpty()) {
            Q_EMIT tracksLoaded(QStringLiteral("home"), false, {}, QStringLiteral("No server configured"));
            return;
        }
        fetchTrendingFromPool(pool, 0, {});
        return;
    }

    const quint64 gen = ++m_homeGen;
    const QString filter = topicFilter.trimmed();
    const bool isAll = filter.isEmpty() || filter.compare(QLatin1String("All"), Qt::CaseInsensitive) == 0;
    const bool isSubsOnly = filter.compare(QLatin1String("Subscriptions"), Qt::CaseInsensitive) == 0;

    if (isSubsOnly) {
        if (subs.isEmpty()) {
            Q_EMIT tracksLoaded(QStringLiteral("home"), true, {}, {});
            return;
        }
        fetchSubscriptionsFeed(subs, QStringLiteral("home"));
        return;
    }

    struct HomeGather {
        int remaining = 0;
        bool finished = false;
        QVector<TubeTrack> favSubTracks;
        QVector<TubeTrack> regSubTracks;
        QVector<QVector<TubeTrack>> topicBuckets;
        QString lastError;
        bool hideShorts = true;
        bool prioritizeFavorites = true;
    };

    auto gather = std::make_shared<HomeGather>();
    gather->hideShorts = m_cfg.homeHideShorts;
    gather->prioritizeFavorites = m_cfg.homePrioritizeFavorites;

    QStringList topicsToFetch;
    if (isAll) {
        if (m_cfg.musicOnlyMode) {
            topicsToFetch.append(QStringLiteral("Music"));
        } else {
            for (const QString &t : m_cfg.homeTopics) {
                if (!t.trimmed().isEmpty() && topicsToFetch.size() < 5)
                    topicsToFetch.append(t.trimmed());
            }
            for (const QString &kw : m_cfg.homeCustomKeywords) {
                if (!kw.trimmed().isEmpty() && topicsToFetch.size() < 7)
                    topicsToFetch.append(kw.trimmed());
            }
            if (topicsToFetch.isEmpty())
                topicsToFetch = {QStringLiteral("Trending"), QStringLiteral("Tech"), QStringLiteral("Gaming")};
        }
    } else {
        topicsToFetch.append(filter);
    }

    QVector<TubeChannel> rssChannels;
    if (isAll && m_cfg.homeIncludeSubscriptions && !subs.isEmpty()) {
        QVector<TubeChannel> sorted = subs;
        TubeConfigStore::sortSubscriptions(sorted);
        for (const auto &ch : sorted) {
            if (isCanonicalYouTubeChannelId(ch.id) && rssChannels.size() < 10)
                rssChannels.append(ch);
        }
    }

    gather->topicBuckets.resize(topicsToFetch.size());
    gather->remaining = topicsToFetch.size() + rssChannels.size();

    auto finishHome = [this, gen, gather, mode]() {
        if (gather->finished || gen != m_homeGen)
            return;
        gather->finished = true;

        auto sortByDate = [](QVector<TubeTrack> &list) {
            std::stable_sort(list.begin(), list.end(), [](const TubeTrack &a, const TubeTrack &b) {
                return a.publishedEpochSec > b.publishedEpochSec;
            });
        };
        sortByDate(gather->favSubTracks);
        sortByDate(gather->regSubTracks);

        QVector<TubeTrack> merged;
        QSet<QString> seen;
        auto pushTrack = [&](const TubeTrack &t) {
            if (t.id.isEmpty() || seen.contains(t.id))
                return;
            if (gather->hideShorts && t.isShort)
                return;
            seen.insert(t.id);
            merged.append(t);
        };

        if (gather->prioritizeFavorites) {
            for (int i = 0; i < std::min<int>(8, gather->favSubTracks.size()); ++i)
                pushTrack(gather->favSubTracks.at(i));
            for (int i = 0; i < std::min<int>(6, gather->regSubTracks.size()); ++i)
                pushTrack(gather->regSubTracks.at(i));
        } else {
            QVector<TubeTrack> combined = gather->favSubTracks;
            combined.append(gather->regSubTracks);
            sortByDate(combined);
            for (int i = 0; i < std::min<int>(12, combined.size()); ++i)
                pushTrack(combined.at(i));
        }

        // Round-robin interleave topics so every chosen topic is visible right away
        int maxBucket = 0;
        for (const auto &b : gather->topicBuckets)
            maxBucket = std::max(maxBucket, static_cast<int>(b.size()));
        for (int row = 0; row < maxBucket && merged.size() < 48; ++row) {
            for (const auto &b : gather->topicBuckets) {
                if (row < b.size())
                    pushTrack(b.at(row));
                if (merged.size() >= 48)
                    break;
            }
        }

        if (!merged.isEmpty()) {
            Q_EMIT tracksLoaded(QStringLiteral("home"), true, merged, {});
            return;
        }
        if (mode == TubeBackendMode::Auto) {
            const QStringList pool = healthyOrderedServers();
            if (!pool.isEmpty()) {
                fetchTrendingFromPool(pool, 0, gather->lastError);
                return;
            }
        }
        // Final fallback: yt-dlp worker search if InnerTube returned nothing
        const QString q = m_cfg.musicOnlyMode
                              ? QStringLiteral("ytsearch10:top music tracks")
                              : QStringLiteral("ytsearch10:featured tech gaming music videos");
        searchViaYtDlp(QStringLiteral("home"), q, false);
    };

    // Safety ceiling so one slow network leg never delays Home past 5 seconds
    QTimer::singleShot(5000, this, [finishHome]() { finishHome(); });

    for (const auto &ch : rssChannels) {
        const bool isFav = ch.favorite;
        fetchSingleChannelRss(ch.id, [gen, this, gather, isFav, finishHome](bool ok, const QString &, const QVector<TubeTrack> &tracks) {
            if (gen != m_homeGen || gather->finished)
                return;
            if (ok) {
                if (isFav)
                    gather->favSubTracks.append(tracks);
                else
                    gather->regSubTracks.append(tracks);
            }
            if (--gather->remaining <= 0)
                finishHome();
        });
    }

    for (int i = 0; i < topicsToFetch.size(); ++i) {
        const QString topic = topicsToFetch.at(i);
        fetchInnerTubeTopic(topic, [gen, this, gather, i, finishHome](bool ok, const QVector<TubeTrack> &tracks, const QString &err) {
            if (gen != m_homeGen || gather->finished)
                return;
            if (ok)
                gather->topicBuckets[i] = tracks;
            else if (!err.isEmpty())
                gather->lastError = err;
            if (--gather->remaining <= 0)
                finishHome();
        });
    }
}

void TubeClient::fetchTrendingFromPool(const QStringList &pool, int idx, const QString &lastErr) {
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT tracksLoaded(QStringLiteral("home"), false, {},
                            lastErr.isEmpty() ? QStringLiteral("All remote instances failed") : lastErr);
        return;
    }
    const QString base = pool.at(idx);
    const bool useInvidious = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
    QUrl u;
    if (useInvidious) {
        u = QUrl(base + QStringLiteral("/api/v1/trending"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("region"), m_cfg.region);
        u.setQuery(q);
    } else {
        u = QUrl(QStringLiteral("%1/trending?region=%2")
                     .arg(base, QString::fromUtf8(QUrl::toPercentEncoding(m_cfg.region))));
    }

    QNetworkReply *reply = m_nam->get(makeRequest(u.toString()));
    connect(reply, &QNetworkReply::finished, this, [this, reply, pool, idx, base]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError || (code > 0 && code >= 400)) {
            markServerFailure(base);
            const QString reason = (code > 0) ? QStringLiteral("%1 (HTTP %2)").arg(base).arg(code)
                                              : QStringLiteral("%1 (%2)").arg(base, errStr);
            fetchTrendingFromPool(pool, idx + 1, reason);
            return;
        }
        markServerSuccess(base);
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("items")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject(), base);
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("home"), true, out, {});
    });
}

// ---------------------------------------------------------------------------
// Playlists
// ---------------------------------------------------------------------------

void TubeClient::fetchPlaylists() {
    Q_EMIT playlistsLoaded(true, TubeConfigStore::loadPlaylists(), {});
}

void TubeClient::fetchPlaylistTracks(const QString &playlistId, bool saveImported) {
    const QString pid = normalizePlaylistId(playlistId);
    if (pid.isEmpty())
        return;

    const QVector<TubePlaylist> localList = TubeConfigStore::loadPlaylists();
    for (const auto &pl : localList) {
        if (pl.id == pid && !pl.tracks.isEmpty()) {
            Q_EMIT tracksLoaded(QStringLiteral("playlist"), true, pl.tracks, {});
            return;
        }
    }

    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto) {
        // Fast native InnerTube browse for VL<playlistId>, fallback to yt-dlp worker
        const QString browseId = pid.startsWith(QLatin1String("VL")) ? pid : (QStringLiteral("VL") + pid);
        fetchInnerTubeBrowse(browseId, {}, [this, pid, saveImported, mode](bool ok, const QJsonObject &root, const QString &) {
            if (ok) {
                QVector<TubeTrack> tracks;
                QSet<QString> seen;
                extractInnerTubeVideos(root, tracks, seen, 50);
                if (!tracks.isEmpty()) {
                    if (saveImported) {
                        TubePlaylist pl;
                        pl.id = pid;
                        pl.name = extractTextRuns(root.value(QStringLiteral("metadata"))
                                                      .toObject()
                                                      .value(QStringLiteral("playlistMetadataRenderer"))
                                                      .toObject()
                                                      .value(QStringLiteral("title")));
                        if (pl.name.isEmpty())
                            pl.name = pid;
                        pl.thumbnailUrl = tracks.first().artworkUrl;
                        pl.trackCount = tracks.size();
                        pl.tracks = tracks;
                        Q_EMIT playlistImported(pl);
                    }
                    Q_EMIT tracksLoaded(QStringLiteral("playlist"), true, tracks, {});
                    return;
                }
            }
            searchViaYtDlp(QStringLiteral("playlist"),
                           QStringLiteral("https://www.youtube.com/playlist?list=") + pid,
                           mode == TubeBackendMode::Auto,
                           pid,
                           saveImported);
        });
        return;
    }

    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty())
        return;
    fetchPlaylistFromPool(pid, saveImported, pool, 0, {});
}

void TubeClient::fetchPlaylistFromPool(const QString &pid, bool saveImported, const QStringList &pool, int idx, const QString &lastErr) {
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT tracksLoaded(QStringLiteral("playlist"), false, {},
                            lastErr.isEmpty() ? QStringLiteral("All remote instances failed") : lastErr);
        return;
    }
    const QString base = pool.at(idx);
    const bool useInvidious = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
    const QString url = useInvidious
                            ? QStringLiteral("%1/api/v1/playlists/%2").arg(base, pid)
                            : QStringLiteral("%1/playlists/%2").arg(base, pid);

    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, pid, saveImported, pool, idx, base]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError || (code > 0 && code >= 400)) {
            markServerFailure(base);
            fetchPlaylistFromPool(pid, saveImported, pool, idx + 1,
                                  (code > 0) ? QStringLiteral("%1 (HTTP %2)").arg(base).arg(code) : errStr);
            return;
        }
        markServerSuccess(base);
        const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
        const QJsonArray arr = obj.contains(QStringLiteral("videos"))
                                   ? obj.value(QStringLiteral("videos")).toArray()
                                   : obj.value(QStringLiteral("relatedStreams")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject(), base);
            if (!t.id.isEmpty())
                out.append(t);
        }
        if (saveImported && !out.isEmpty()) {
            TubePlaylist pl;
            pl.id = pid;
            pl.name = obj.value(QStringLiteral("name")).toString(obj.value(QStringLiteral("title")).toString(pid));
            pl.thumbnailUrl = out.first().artworkUrl;
            pl.trackCount = out.size();
            pl.tracks = out;
            Q_EMIT playlistImported(pl);
        }
        Q_EMIT tracksLoaded(QStringLiteral("playlist"), true, out, {});
    });
}

// ---------------------------------------------------------------------------
// Subscriptions & Channels (Parallel Atom/RSS + InnerTube Browse/Resolve)
// ---------------------------------------------------------------------------

void TubeClient::fetchSingleChannelRss(const QString &channelId,
                                       std::function<void(bool ok, const QString &channelName, const QVector<TubeTrack> &tracks)> cb) {
    if (!m_cfg.useRssChannelFastPath || !isCanonicalYouTubeChannelId(channelId) || m_cfg.rssFeedBaseUrl.isEmpty()) {
        if (cb) cb(false, {}, {});
        return;
    }

    const QString rssUrl = QStringLiteral("%1/feeds/videos.xml?channel_id=%2")
                               .arg(stripTrailingSlash(m_cfg.rssFeedBaseUrl),
                                    QString::fromUtf8(QUrl::toPercentEncoding(channelId)));
    QNetworkRequest req = makeRequest(rssUrl);
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, channelId, cb = std::move(cb)]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const ParsedAtomFeed parsed = parseAtomFeedXml(bytes, channelId);
            if (!parsed.tracks.isEmpty()) {
                if (cb) cb(true, parsed.channelName, parsed.tracks);
                return;
            }
        }
        if (cb) cb(false, {}, {});
    });
}

void TubeClient::fetchSubscriptionsFeed(const QVector<TubeChannel> &channels, const QString &sourceTag) {
    const quint64 gen = ++m_subsFeedGen;
    if (channels.isEmpty()) {
        Q_EMIT tracksLoaded(sourceTag, true, {}, {});
        return;
    }

    struct SubGather {
        int remaining = 0;
        bool done = false;
        QVector<TubeTrack> tracks;
    };
    auto gather = std::make_shared<SubGather>();
    const int count = std::min<int>(channels.size(), 20);
    gather->remaining = count;

    auto finish = [this, gen, sourceTag, gather]() {
        if (gather->done || gen != m_subsFeedGen)
            return;
        gather->done = true;

        std::stable_sort(gather->tracks.begin(), gather->tracks.end(), [](const TubeTrack &a, const TubeTrack &b) {
            return a.publishedEpochSec > b.publishedEpochSec;
        });
        QVector<TubeTrack> dedup;
        QSet<QString> seen;
        for (const auto &t : gather->tracks) {
            if (!t.id.isEmpty() && !seen.contains(t.id)) {
                seen.insert(t.id);
                dedup.append(t);
            }
        }
        Q_EMIT tracksLoaded(sourceTag, true, dedup, {});
    };

    QTimer::singleShot(6000, this, [finish]() { finish(); });

    const auto mode = parseBackendMode(m_cfg.backendMode);
    for (int i = 0; i < count; ++i) {
        const TubeChannel ch = channels.at(i);
        if (isCanonicalYouTubeChannelId(ch.id) && m_cfg.useRssChannelFastPath) {
            fetchSingleChannelRss(ch.id, [this, gen, gather, ch, finish](bool ok, const QString &, const QVector<TubeTrack> &tracks) {
                if (gen != m_subsFeedGen || gather->done)
                    return;
                if (ok && !tracks.isEmpty()) {
                    gather->tracks.append(tracks);
                    if (--gather->remaining <= 0)
                        finish();
                } else {
                    // Fallback to InnerTube browse for this channel (matches single-channel tryFetchChannelViaRss)
                    fetchInnerTubeBrowse(ch.id, QStringLiteral("EgZ2aWRlb3PyBgQKAjoA"),
                                         [this, gen, gather, finish](bool bok, const QJsonObject &root, const QString &) {
                                             if (gen != m_subsFeedGen || gather->done)
                                                 return;
                                             if (bok) {
                                                 QVector<TubeTrack> out;
                                                 QSet<QString> seen;
                                                 extractInnerTubeVideos(root, out, seen, 15);
                                                 gather->tracks.append(out);
                                             }
                                             if (--gather->remaining <= 0)
                                                 finish();
                                         });
                }
            });
        } else if (mode == TubeBackendMode::Piped) {
            const QStringList pool = healthyOrderedServers();
            if (pool.isEmpty()) {
                if (--gather->remaining <= 0) finish();
            } else {
                const QString base = pool.first();
                const bool useInv = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
                const QString url = useInv
                                        ? QStringLiteral("%1/api/v1/channels/%2/videos").arg(base, ch.id)
                                        : QStringLiteral("%1/channel/%2").arg(base, ch.id);
                QNetworkReply *reply = m_nam->get(makeRequest(url));
                connect(reply, &QNetworkReply::finished, this, [this, reply, gen, gather, base, finish]() {
                    const QByteArray bytes = reply->readAll();
                    const auto err = reply->error();
                    reply->deleteLater();
                    if (gen != m_subsFeedGen || gather->done)
                        return;
                    if (err == QNetworkReply::NoError) {
                        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
                        const QJsonArray arr = doc.isArray()
                                                   ? doc.array()
                                                   : (doc.object().contains(QStringLiteral("videos"))
                                                          ? doc.object().value(QStringLiteral("videos")).toArray()
                                                          : doc.object().value(QStringLiteral("relatedStreams")).toArray());
                        for (const QJsonValue &v : arr) {
                            const TubeTrack t = parseTrackObject(v.toObject(), base);
                            if (!t.id.isEmpty())
                                gather->tracks.append(t);
                        }
                    }
                    if (--gather->remaining <= 0)
                        finish();
                });
            }
        } else {
            fetchInnerTubeBrowse(ch.id, QStringLiteral("EgZ2aWRlb3PyBgQKAjoA"),
                                 [this, gen, gather, finish](bool bok, const QJsonObject &root, const QString &) {
                                     if (gen != m_subsFeedGen || gather->done)
                                         return;
                                     if (bok) {
                                         QVector<TubeTrack> out;
                                         QSet<QString> seen;
                                         extractInnerTubeVideos(root, out, seen, 15);
                                         gather->tracks.append(out);
                                     }
                                     if (--gather->remaining <= 0)
                                         finish();
                                 });
        }
    }
}

bool TubeClient::tryFetchChannelViaRss(const QString &channelId) {
    if (!m_cfg.useRssChannelFastPath || !isCanonicalYouTubeChannelId(channelId) || m_cfg.rssFeedBaseUrl.isEmpty())
        return false;

    fetchSingleChannelRss(channelId, [this, channelId](bool ok, const QString &, const QVector<TubeTrack> &rssTracks) {
        if (ok && !rssTracks.isEmpty()) {
            Q_EMIT tracksLoaded(QStringLiteral("channel"), true, rssTracks, {});
            return;
        }
        const auto mode = parseBackendMode(m_cfg.backendMode);
        if (mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto) {
            fetchInnerTubeBrowse(channelId, QStringLiteral("EgZ2aWRlb3PyBgQKAjoA"),
                                 [this, channelId, mode](bool bok, const QJsonObject &root, const QString &) {
                                     if (bok) {
                                         QVector<TubeTrack> out;
                                         QSet<QString> seen;
                                         extractInnerTubeVideos(root, out, seen, 30);
                                         if (!out.isEmpty()) {
                                             Q_EMIT tracksLoaded(QStringLiteral("channel"), true, out, {});
                                             return;
                                         }
                                     }
                                     const QString chanUrl = QStringLiteral("https://www.youtube.com/channel/%1/videos").arg(channelId);
                                     searchViaYtDlp(QStringLiteral("channel"), chanUrl, mode == TubeBackendMode::Auto, channelId);
                                 });
            return;
        }
        const QStringList pool = healthyOrderedServers();
        if (!pool.isEmpty())
            fetchChannelFromPool(channelId, pool, 0, {});
        else
            Q_EMIT tracksLoaded(QStringLiteral("channel"), false, {}, QStringLiteral("Channel RSS feed empty"));
    });
    return true;
}

void TubeClient::fetchChannelVideos(const QString &rawChannelId, bool forceInnerTube) {
    const QString channelId = normalizeChannelId(rawChannelId);
    if (channelId.isEmpty())
        return;

    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (!forceInnerTube) {
        const bool customLocalRss = !m_cfg.rssFeedBaseUrl.isEmpty() &&
                                    !m_cfg.rssFeedBaseUrl.contains(QLatin1String("youtube.com"), Qt::CaseInsensitive);
        if ((mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto || customLocalRss) &&
            tryFetchChannelViaRss(channelId)) {
            return;
        }
    }

    if (mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto) {
        if (isCanonicalYouTubeChannelId(channelId)) {
            fetchInnerTubeBrowse(channelId, QStringLiteral("EgZ2aWRlb3PyBgQKAjoA"),
                                 [this, channelId, mode](bool ok, const QJsonObject &root, const QString &) {
                                     if (ok) {
                                         QVector<TubeTrack> out;
                                         QSet<QString> seen;
                                         extractInnerTubeVideos(root, out, seen, 30);
                                         if (!out.isEmpty()) {
                                             Q_EMIT tracksLoaded(QStringLiteral("channel"), true, out, {});
                                             return;
                                         }
                                     }
                                     const QString chanUrl = QStringLiteral("https://www.youtube.com/channel/%1/videos").arg(channelId);
                                     searchViaYtDlp(QStringLiteral("channel"), chanUrl, mode == TubeBackendMode::Auto, channelId);
                                 });
            return;
        }
        const QString chanUrl = channelId.startsWith(QLatin1Char('@'))
                                    ? QStringLiteral("https://www.youtube.com/%1/videos").arg(channelId)
                                    : QStringLiteral("https://www.youtube.com/channel/%1/videos").arg(channelId);
        searchViaYtDlp(QStringLiteral("channel"), chanUrl, mode == TubeBackendMode::Auto, channelId);
        return;
    }

    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty())
        return;
    fetchChannelFromPool(channelId, pool, 0, {});
}

void TubeClient::fetchChannelFromPool(const QString &channelId, const QStringList &pool, int idx, const QString &lastErr) {
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT tracksLoaded(QStringLiteral("channel"), false, {},
                            lastErr.isEmpty() ? QStringLiteral("All remote instances failed") : lastErr);
        return;
    }
    const QString base = pool.at(idx);
    const bool useInvidious = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
    const QString url = useInvidious
                            ? QStringLiteral("%1/api/v1/channels/%2/videos").arg(base, channelId)
                            : QStringLiteral("%1/channel/%2").arg(base, channelId);

    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, channelId, pool, idx, base]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError || (code > 0 && code >= 400)) {
            markServerFailure(base);
            fetchChannelFromPool(channelId, pool, idx + 1,
                                 (code > 0) ? QStringLiteral("%1 (HTTP %2)").arg(base).arg(code) : errStr);
            return;
        }
        markServerSuccess(base);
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
            const TubeTrack t = parseTrackObject(v.toObject(), base);
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("channel"), true, out, {});
    });
}

void TubeClient::resolveChannelHandle(const QString &rawHandleOrUrl) {
    const QString trimmed = rawHandleOrUrl.trimmed();
    if (trimmed.isEmpty()) {
        Q_EMIT channelResolved(false, {}, QStringLiteral("Enter a channel @handle, URL, or UC... ID"));
        return;
    }

    const QString norm = normalizeChannelId(trimmed);
    if (isCanonicalYouTubeChannelId(norm)) {
        // Fast RSS metadata lookup for canonical UC... ID
        fetchSingleChannelRss(norm, [this, norm](bool ok, const QString &name, const QVector<TubeTrack> &) {
            TubeChannel ch;
            ch.id = norm;
            ch.name = (ok && !name.isEmpty()) ? name : norm;
            ch.url = QStringLiteral("/channel/") + norm;
            ch.addedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
            Q_EMIT channelResolved(true, ch, {});
        });
        return;
    }

    // Try InnerTube navigation/resolve_url for @handles & full URLs, fallback to channel search
    QString urlToResolve = trimmed;
    if (!urlToResolve.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !urlToResolve.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        if (!urlToResolve.startsWith(QLatin1Char('@')))
            urlToResolve.prepend(QLatin1Char('@'));
        urlToResolve = QStringLiteral("https://www.youtube.com/") + urlToResolve;
    }

    QJsonObject body;
    body.insert(QStringLiteral("context"), makeInnerTubeContext(false));
    body.insert(QStringLiteral("url"), urlToResolve);

    QNetworkReply *reply = m_nam->post(makeInnerTubeRequest(QStringLiteral("/youtubei/v1/navigation/resolve_url"), false),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, trimmed, norm]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const QJsonObject root = QJsonDocument::fromJson(bytes).object();
            const QJsonObject be = root.value(QStringLiteral("endpoint"))
                                       .toObject()
                                       .value(QStringLiteral("browseEndpoint"))
                                       .toObject();
            const QString bid = normalizeChannelId(be.value(QStringLiteral("browseId")).toString());
            const QString canon = be.value(QStringLiteral("canonicalBaseUrl")).toString().trimmed();
            if (isCanonicalYouTubeChannelId(bid)) {
                fetchSingleChannelRss(bid, [this, bid, canon, norm](bool ok, const QString &name, const QVector<TubeTrack> &) {
                    TubeChannel ch;
                    ch.id = bid;
                    ch.name = (ok && !name.isEmpty()) ? name : (norm.isEmpty() ? bid : norm);
                    if (canon.startsWith(QLatin1String("/@")))
                        ch.handle = canon.mid(1);
                    else if (norm.startsWith(QLatin1Char('@')))
                        ch.handle = norm;
                    ch.url = canon.isEmpty() ? (QStringLiteral("/channel/") + bid) : canon;
                    ch.addedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
                    Q_EMIT channelResolved(true, ch, {});
                });
                return;
            }
        }

        // Fallback: InnerTube channel search picking top result
        fetchInnerTubeSearch(trimmed, QStringLiteral("EgIQAg=="), 5,
                             [this, trimmed](bool ok, const QJsonObject &root, const QString &serr) {
                                 if (ok) {
                                     QVector<TubeChannel> chans;
                                     QSet<QString> seen;
                                     extractInnerTubeChannels(root, chans, seen, 5);
                                     if (!chans.isEmpty()) {
                                         TubeChannel ch = chans.first();
                                         ch.addedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
                                         Q_EMIT channelResolved(true, ch, {});
                                         return;
                                     }
                                 }
                                 Q_EMIT channelResolved(false, {}, serr.isEmpty() ? QStringLiteral("Channel not found: %1").arg(trimmed) : serr);
                             });
    });
}

// ---------------------------------------------------------------------------
// Search (Videos + Channels)
// ---------------------------------------------------------------------------

void TubeClient::searchTracks(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto) {
        const QString effectiveQuery = m_cfg.musicOnlyMode ? (trimmed + QStringLiteral(" official audio")) : trimmed;
        fetchInnerTubeSearch(effectiveQuery, {}, 24, [this, trimmed, mode](bool ok, const QJsonObject &root, const QString &) {
            if (ok) {
                QVector<TubeTrack> out;
                QSet<QString> seen;
                extractInnerTubeVideos(root, out, seen, 24);
                if (!out.isEmpty()) {
                    Q_EMIT tracksLoaded(QStringLiteral("search"), true, out, {});
                    return;
                }
            }
            const QString prefix = QStringLiteral("ytsearch10:");
            searchViaYtDlp(QStringLiteral("search"),
                           m_cfg.musicOnlyMode ? (prefix + trimmed + QStringLiteral(" official audio")) : (prefix + trimmed),
                           mode == TubeBackendMode::Auto,
                           trimmed);
        });
        return;
    }

    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty()) {
        Q_EMIT tracksLoaded(QStringLiteral("search"), false, {}, QStringLiteral("No backend configured"));
        return;
    }
    searchTracksFromPool(trimmed, pool, 0, {});
}

void TubeClient::searchChannels(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto) {
        fetchInnerTubeSearch(trimmed, QStringLiteral("EgIQAg=="), 20,
                             [this, trimmed, mode](bool ok, const QJsonObject &root, const QString &err) {
                                 if (ok) {
                                     QVector<TubeChannel> out;
                                     QSet<QString> seen;
                                     extractInnerTubeChannels(root, out, seen, 20);
                                     if (!out.isEmpty()) {
                                         Q_EMIT channelsLoaded(QStringLiteral("search_channels"), true, out, {});
                                         return;
                                     }
                                 }
                                 if (mode == TubeBackendMode::Auto) {
                                     const QStringList pool = healthyOrderedServers();
                                     if (!pool.isEmpty()) {
                                         searchChannelsFromPool(trimmed, pool, 0, err);
                                         return;
                                     }
                                 }
                                 Q_EMIT channelsLoaded(QStringLiteral("search_channels"), false, {},
                                                       err.isEmpty() ? QStringLiteral("No channels found") : err);
                             });
        return;
    }
    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty()) {
        Q_EMIT channelsLoaded(QStringLiteral("search_channels"), false, {}, QStringLiteral("No backend configured"));
        return;
    }
    searchChannelsFromPool(trimmed, pool, 0, {});
}

void TubeClient::searchChannelsFromPool(const QString &trimmed, const QStringList &pool, int idx, const QString &lastErr) {
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT channelsLoaded(QStringLiteral("search_channels"), false, {},
                              lastErr.isEmpty() ? QStringLiteral("All remote instances failed") : lastErr);
        return;
    }
    const QString base = pool.at(idx);
    const bool useInvidious = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
    QUrl u;
    if (useInvidious) {
        u = QUrl(base + QStringLiteral("/api/v1/search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), trimmed);
        q.addQueryItem(QStringLiteral("type"), QStringLiteral("channel"));
        u.setQuery(q);
    } else {
        u = QUrl(base + QStringLiteral("/search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), trimmed);
        q.addQueryItem(QStringLiteral("filter"), QStringLiteral("channels"));
        u.setQuery(q);
    }

    QNetworkReply *reply = m_nam->get(makeRequest(u.toString()));
    connect(reply, &QNetworkReply::finished, this, [this, reply, trimmed, pool, idx, base]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || (code > 0 && code >= 400)) {
            markServerFailure(base);
            searchChannelsFromPool(trimmed, pool, idx + 1, code > 0 ? QStringLiteral("HTTP %1").arg(code) : errStr);
            return;
        }
        markServerSuccess(base);
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("items")).toArray();
        QVector<TubeChannel> out;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            TubeChannel ch;
            ch.id = normalizeChannelId(o.value(QStringLiteral("authorId")).toString(
                o.value(QStringLiteral("id")).toString(o.value(QStringLiteral("url")).toString())));
            ch.name = o.value(QStringLiteral("name")).toString(o.value(QStringLiteral("author")).toString());
            ch.url = o.value(QStringLiteral("url")).toString(o.value(QStringLiteral("authorUrl")).toString());
            ch.avatarUrl = resolveUrlForServer(base, o.value(QStringLiteral("thumbnail")).toString());
            const qint64 subs = o.value(QStringLiteral("subscribers")).toInteger(o.value(QStringLiteral("subCount")).toInteger(-1));
            if (subs >= 0)
                ch.subscriberText = QStringLiteral("%1 subscribers").arg(subs);
            if (!ch.id.isEmpty() && !ch.name.isEmpty())
                out.append(ch);
        }
        Q_EMIT channelsLoaded(QStringLiteral("search_channels"), true, out, {});
    });
}

void TubeClient::searchTracksFromPool(const QString &trimmed, const QStringList &pool, int idx, const QString &lastErr) {
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT tracksLoaded(QStringLiteral("search"), false, {},
                            lastErr.isEmpty() ? QStringLiteral("All remote instances failed") : lastErr);
        return;
    }
    const QString base = pool.at(idx);
    const bool useInvidious = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
    QUrl u;
    if (useInvidious) {
        u = QUrl(base + QStringLiteral("/api/v1/search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), trimmed);
        q.addQueryItem(QStringLiteral("type"), QStringLiteral("video"));
        u.setQuery(q);
    } else {
        u = QUrl(base + QStringLiteral("/search"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("q"), trimmed);
        q.addQueryItem(QStringLiteral("filter"),
                       m_cfg.musicOnlyMode ? QStringLiteral("music_songs") : QStringLiteral("videos"));
        u.setQuery(q);
    }

    QNetworkReply *reply = m_nam->get(makeRequest(u.toString()));
    connect(reply, &QNetworkReply::finished, this, [this, reply, trimmed, pool, idx, base]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError || (code > 0 && code >= 400)) {
            markServerFailure(base);
            searchTracksFromPool(trimmed, pool, idx + 1,
                                 (code > 0) ? QStringLiteral("%1 (HTTP %2)").arg(base).arg(code) : errStr);
            return;
        }
        markServerSuccess(base);
        const QJsonDocument doc = QJsonDocument::fromJson(bytes);
        const QJsonArray arr = doc.isArray() ? doc.array() : doc.object().value(QStringLiteral("items")).toArray();
        QVector<TubeTrack> out;
        for (const QJsonValue &v : arr) {
            const TubeTrack t = parseTrackObject(v.toObject(), base);
            if (!t.id.isEmpty())
                out.append(t);
        }
        Q_EMIT tracksLoaded(QStringLiteral("search"), true, out, {});
    });
}

void TubeClient::searchViaYtDlp(const QString &sourceTag,
                                const QString &query,
                                bool allowRemoteFallback,
                                const QString &fallbackArg,
                                bool saveImported) {
    if (!locateBackendWorkerScript().isEmpty() &&
        !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()) {
        QJsonObject req;
        req.insert(QStringLiteral("op"), sourceTag == QLatin1String("home") ? QStringLiteral("trending") : sourceTag);
        req.insert(QStringLiteral("query"), query);
        req.insert(QStringLiteral("limit"), 12);
        req.insert(QStringLiteral("poTokenServer"), m_cfg.poTokenServer);
        if (!m_cfg.cookiesFile.isEmpty())
            req.insert(QStringLiteral("cookiesFile"), m_cfg.cookiesFile);

        sendWorkerRpc(req, 25000, [this, sourceTag, allowRemoteFallback, fallbackArg, saveImported](bool ok, const QJsonObject &resp, const QString &err) {
            if (ok) {
                const QVector<TubeTrack> tracks = parseWorkerTrackArray(resp.value(QStringLiteral("tracks")).toArray());
                if (saveImported && sourceTag == QLatin1String("playlist") && !tracks.isEmpty()) {
                    TubePlaylist pl;
                    pl.id = fallbackArg;
                    pl.name = resp.value(QStringLiteral("playlistTitle")).toString(fallbackArg);
                    pl.thumbnailUrl = tracks.first().artworkUrl;
                    pl.trackCount = tracks.size();
                    pl.tracks = tracks;
                    Q_EMIT playlistImported(pl);
                }
                Q_EMIT tracksLoaded(sourceTag, true, tracks, {});
                return;
            }
            if (allowRemoteFallback) {
                const QStringList pool = healthyOrderedServers();
                if (!pool.isEmpty()) {
                    if (sourceTag == QLatin1String("trending") || sourceTag == QLatin1String("home"))
                        fetchTrendingFromPool(pool, 0, err);
                    else if (sourceTag == QLatin1String("search"))
                        searchTracksFromPool(fallbackArg, pool, 0, err);
                    else if (sourceTag == QLatin1String("channel"))
                        fetchChannelFromPool(fallbackArg, pool, 0, err);
                    else if (sourceTag == QLatin1String("playlist"))
                        fetchPlaylistFromPool(fallbackArg, saveImported, pool, 0, err);
                    return;
                }
            }
            Q_EMIT tracksLoaded(sourceTag, false, {}, err.isEmpty() ? QStringLiteral("Upstream yt-dlp query failed") : err);
        });
        return;
    }

    searchViaLegacyCli(sourceTag, query);
}

void TubeClient::searchViaLegacyCli(const QString &sourceTag, const QString &query) {
    if (QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty()) {
        Q_EMIT tracksLoaded(sourceTag, false, {}, QStringLiteral("yt-dlp is not installed on device"));
        return;
    }
    if (m_ytdlpSearchProc) {
        m_ytdlpSearchProc->disconnect(this);
        m_ytdlpSearchProc->kill();
        m_ytdlpSearchProc->deleteLater();
    }
    auto *proc = new QProcess(this);
    m_ytdlpSearchProc = proc;
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    timer->setInterval(25000);
    connect(timer, &QTimer::timeout, proc, [this, proc, sourceTag]() {
        if (proc->state() != QProcess::NotRunning)
            proc->kill();
        Q_EMIT tracksLoaded(sourceTag, false, {}, QStringLiteral("yt-dlp timed out"));
    });
    timer->start();

    connect(proc, &QProcess::finished, this, [this, proc, timer, sourceTag](int exitCode, QProcess::ExitStatus exitStatus) {
        timer->stop();
        const QByteArray outBytes = proc->readAllStandardOutput();
        const QByteArray errBytes = proc->readAllStandardError();
        if (m_ytdlpSearchProc == proc)
            m_ytdlpSearchProc = nullptr;
        proc->deleteLater();
        if (exitStatus != QProcess::NormalExit || exitCode != 0) {
            Q_EMIT tracksLoaded(sourceTag, false, {},
                                errBytes.trimmed().isEmpty() ? QStringLiteral("yt-dlp query failed")
                                                             : QString::fromUtf8(errBytes).trimmed());
            return;
        }
        const QJsonObject root = QJsonDocument::fromJson(outBytes).object();
        const QString rootChannel = root.value(QStringLiteral("channel")).toString(root.value(QStringLiteral("uploader")).toString());
        const QString rootChanId = normalizeChannelId(root.value(QStringLiteral("channel_id")).toString());
        const QString rootChanUrl = root.value(QStringLiteral("channel_url")).toString();

        const QJsonArray entries = root.value(QStringLiteral("entries")).toArray();
        QVector<TubeTrack> tracks;
        for (const QJsonValue &v : entries) {
            const QJsonObject o = v.toObject();
            TubeTrack t;
            t.id = o.value(QStringLiteral("id")).toString();
            t.title = o.value(QStringLiteral("title")).toString();
            t.artist = o.value(QStringLiteral("channel")).toString();
            if (t.artist.isEmpty()) t.artist = o.value(QStringLiteral("uploader")).toString();
            if (t.artist.isEmpty()) t.artist = rootChannel;
            t.channelId = normalizeChannelId(o.value(QStringLiteral("channel_id")).toString());
            if (t.channelId.isEmpty()) t.channelId = rootChanId;
            t.channelUrl = o.value(QStringLiteral("channel_url")).toString(rootChanUrl);
            t.artworkUrl = pickYtDlpThumb(o);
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

// ---------------------------------------------------------------------------
// Stream Resolution (InnerTube IOS Fast-Path -> Warm yt-dlp -> Remote Pool)
// ---------------------------------------------------------------------------

ResolvedPlayback TubeClient::parseInnerTubePlayerResponse(const TubeTrack &track,
                                                          const QJsonObject &root,
                                                          bool audioOnly) const {
    ResolvedPlayback pb;
    pb.track = track;
    pb.isVideo = !audioOnly;
    pb.providerTag = QStringLiteral("InnerTube (IOS)");

    const QJsonObject playStatus = root.value(QStringLiteral("playabilityStatus")).toObject();
    if (playStatus.value(QStringLiteral("status")).toString().compare(QLatin1String("OK"), Qt::CaseInsensitive) != 0)
        return pb;

    const QJsonObject vd = root.value(QStringLiteral("videoDetails")).toObject();
    if (pb.track.title.isEmpty())
        pb.track.title = vd.value(QStringLiteral("title")).toString();
    if (pb.track.artist.isEmpty())
        pb.track.artist = vd.value(QStringLiteral("author")).toString();
    if (pb.track.channelId.isEmpty())
        pb.track.channelId = normalizeChannelId(vd.value(QStringLiteral("channelId")).toString());
    if (pb.track.channelUrl.isEmpty() && !pb.track.channelId.isEmpty())
        pb.track.channelUrl = QStringLiteral("/channel/") + pb.track.channelId;
    if (pb.track.artworkUrl.isEmpty())
        pb.track.artworkUrl = pickInnerTubeThumb(vd.value(QStringLiteral("thumbnail")).toObject(), pb.track.id);
    pb.chapters = parseChaptersFromDescription(vd.value(QStringLiteral("shortDescription")).toString());

    const QJsonObject sd = root.value(QStringLiteral("streamingData")).toObject();
    const QJsonArray adaptive = sd.value(QStringLiteral("adaptiveFormats")).toArray();
    const QJsonArray formats = sd.value(QStringLiteral("formats")).toArray();

    QString bestAudio;
    QString bestAudioCodec;
    int bestAudioSampleRate = 0;
    int bestAudioScore = std::numeric_limits<int>::min();

    struct VidCand {
        QString url;
        int w = 0;
        int h = 0;
        double fps = 0.0;
        QString codec;
        bool progressive = false;
        int score = std::numeric_limits<int>::min();
    };
    VidCand bestVid;

    const int capH = m_cfg.maxVideoHeight;
    const bool allow1080p60 = m_cfg.allow1080p60;
    const bool preferHwVp9 = m_cfg.useHardwareSink;

    auto scoreVideoFormat = [capH, allow1080p60, preferHwVp9](const QJsonObject &fo, bool progressive) -> VidCand {
        VidCand c;
        c.url = fo.value(QStringLiteral("url")).toString().trimmed();
        if (c.url.isEmpty())
            return c;
        const QString mime = fo.value(QStringLiteral("mimeType")).toString();
        if (!mime.startsWith(QLatin1String("video/"), Qt::CaseInsensitive))
            return {};
        c.w = fo.value(QStringLiteral("width")).toInt(0);
        c.h = parseHeightLabel(fo);
        c.fps = fo.value(QStringLiteral("fps")).toDouble(30.0);
        c.progressive = progressive;

        const QString lowMime = mime.toLower();
        if (lowMime.contains(QLatin1String("avc1"))) c.codec = QStringLiteral("avc1");
        else if (lowMime.contains(QLatin1String("vp9")) || lowMime.contains(QLatin1String("vp09"))) c.codec = QStringLiteral("vp9");
        else if (lowMime.contains(QLatin1String("hev1")) || lowMime.contains(QLatin1String("hvc1")) || lowMime.contains(QLatin1String("h265"))) c.codec = QStringLiteral("hevc");
        else if (lowMime.contains(QLatin1String("av01"))) c.codec = QStringLiteral("av01");
        else c.codec = QStringLiteral("mp4");

        if (c.h <= 0 || c.h > capH)
            return {};

        int score = TubeClient::scoreVideoCandidate(c.codec, c.h, c.fps, capH, allow1080p60, preferHwVp9);
        if (progressive)
            score += 50; // tie-breaker only
        c.score = score;
        return c;
    };

    for (const QJsonValue &fv : adaptive) {
        const QJsonObject fo = fv.toObject();
        const QString url = fo.value(QStringLiteral("url")).toString().trimmed();
        if (url.isEmpty())
            continue;
        const QString mime = fo.value(QStringLiteral("mimeType")).toString();
        if (mime.startsWith(QLatin1String("audio/"), Qt::CaseInsensitive)) {
            const int br = fo.value(QStringLiteral("bitrate")).toInt(0);
            const int sc = scoreAudioObject(fo, mime, br);
            if (sc > bestAudioScore) {
                bestAudioScore = sc;
                bestAudio = url;
                bestAudioCodec = detectAudioCodecName(fo, mime);
                bestAudioSampleRate = parseAudioSampleRate(fo);
                if (bestAudioSampleRate == 0 && bestAudioCodec == QLatin1String("opus"))
                    bestAudioSampleRate = 48000;
            }
        } else if (!audioOnly && mime.startsWith(QLatin1String("video/"), Qt::CaseInsensitive)) {
            const VidCand cand = scoreVideoFormat(fo, false);
            if (!cand.url.isEmpty() && cand.score > bestVid.score)
                bestVid = cand;
        }
    }

    for (const QJsonValue &fv : formats) {
        const QJsonObject fo = fv.toObject();
        if (!audioOnly) {
            const VidCand cand = scoreVideoFormat(fo, true);
            if (!cand.url.isEmpty() && cand.score > bestVid.score)
                bestVid = cand;
        } else if (bestAudio.isEmpty()) {
            const QString u = fo.value(QStringLiteral("url")).toString().trimmed();
            if (!u.isEmpty())
                bestAudio = u;
        }
    }

    pb.httpHeaders = {QStringLiteral("User-Agent: %1").arg(QString::fromLatin1(kIosUserAgent))};
    pb.audioCodec = bestAudioCodec;
    pb.audioSampleRate = bestAudioSampleRate;
    if (audioOnly) {
        pb.primaryUrl = bestAudio;
        return pb;
    }

    if (!bestVid.url.isEmpty() && (bestVid.progressive || !bestAudio.isEmpty())) {
        pb.primaryUrl = bestVid.url;
        if (!bestVid.progressive)
            pb.separateAudioUrl = bestAudio;
        pb.videoWidth = bestVid.w;
        pb.videoHeight = bestVid.h;
        pb.videoFps = bestVid.fps;
        pb.videoCodec = bestVid.codec;
    } else if (!sd.value(QStringLiteral("hlsManifestUrl")).toString().isEmpty()) {
        pb.primaryUrl = sd.value(QStringLiteral("hlsManifestUrl")).toString();
    }
    return pb;
}

void TubeClient::resolveViaInnerTubePlayer(const TubeTrack &track,
                                           bool audioOnly,
                                           quint64 resolveGen,
                                           bool allowRemoteFallback) {
    QJsonObject body;
    body.insert(QStringLiteral("context"), makeInnerTubeContext(true));
    body.insert(QStringLiteral("videoId"), track.id);
    body.insert(QStringLiteral("contentCheckOk"), true);
    body.insert(QStringLiteral("racyCheckOk"), true);

    QNetworkRequest req = makeInnerTubeRequest(QStringLiteral("/youtubei/v1/player"), true);
    req.setTransferTimeout(6000);
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, track, audioOnly, resolveGen, allowRemoteFallback]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (resolveGen != m_resolveGen)
            return;

        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const QJsonObject root = QJsonDocument::fromJson(bytes).object();
            const ResolvedPlayback pb = parseInnerTubePlayerResponse(track, root, audioOnly);
            if (!pb.primaryUrl.isEmpty()) {
                Q_EMIT playbackResolved(pb, true, {});
                // Fetch chapters & related videos asynchronously without blocking video start!
                fetchInnerTubeNextExtras(track.id);
                return;
            }
        }
        // Seamless automatic fallback to warm persistent yt-dlp worker!
        resolveViaYtDlp(track, audioOnly, resolveGen, allowRemoteFallback);
    });
}

ResolvedPlayback TubeClient::parsePipedStreamResponse(const TubeTrack &track,
                                                      const QJsonObject &obj,
                                                      bool audioOnly,
                                                      const QString &baseUrl) const {
    ResolvedPlayback pb;
    pb.track = track;
    pb.isVideo = !audioOnly;
    pb.providerTag = QStringLiteral("Piped");

    if (pb.track.title.isEmpty())
        pb.track.title = obj.value(QStringLiteral("title")).toString();
    if (pb.track.artist.isEmpty())
        pb.track.artist = obj.value(QStringLiteral("uploader")).toString();
    if (pb.track.channelUrl.isEmpty())
        pb.track.channelUrl = obj.value(QStringLiteral("uploaderUrl")).toString();
    if (pb.track.channelId.isEmpty() && !pb.track.channelUrl.isEmpty())
        pb.track.channelId = normalizeChannelId(pb.track.channelUrl);
    if (pb.track.artworkUrl.isEmpty())
        pb.track.artworkUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("thumbnailUrl")).toString());

    for (const QJsonValue &cv : obj.value(QStringLiteral("chapters")).toArray()) {
        const QJsonObject co = cv.toObject();
        TubeChapter ch;
        ch.title = co.value(QStringLiteral("title")).toString();
        ch.startSeconds = co.value(QStringLiteral("start")).toDouble(0.0);
        if (!ch.title.isEmpty())
            pb.chapters.append(ch);
    }
    for (const QJsonValue &rv : obj.value(QStringLiteral("relatedStreams")).toArray()) {
        const TubeTrack rt = parseTrackObject(rv.toObject(), baseUrl);
        if (!rt.id.isEmpty())
            pb.related.append(rt);
    }

    QString bestAudio;
    int bestAudioScore = std::numeric_limits<int>::min();
    for (const QJsonValue &av : obj.value(QStringLiteral("audioStreams")).toArray()) {
        const QJsonObject ao = av.toObject();
        const QString u = resolveUrlForServer(baseUrl, ao.value(QStringLiteral("url")).toString());
        if (u.isEmpty())
            continue;
        const QString mime = ao.value(QStringLiteral("mimeType")).toString();
        const int br = ao.value(QStringLiteral("bitrate")).toInt(0);
        const int score = scoreAudioObject(ao, mime, br);
        if (score > bestAudioScore) {
            bestAudioScore = score;
            bestAudio = u;
        }
    }

    if (audioOnly) {
        pb.primaryUrl = bestAudio.isEmpty() ? resolveUrlForServer(baseUrl, obj.value(QStringLiteral("hls")).toString()) : bestAudio;
        return pb;
    }

    const int capH = m_cfg.maxVideoHeight;
    QString bestProgUrl;
    int bestProgScore = std::numeric_limits<int>::min();
    QString bestDashUrl;
    int bestDashScore = std::numeric_limits<int>::min();
    QString fallbackAnyUrl;
    bool fallbackVideoOnly = false;
    int fallbackAnyScore = std::numeric_limits<int>::max();

    for (const QJsonValue &vv : obj.value(QStringLiteral("videoStreams")).toArray()) {
        const QJsonObject vo = vv.toObject();
        const QString u = resolveUrlForServer(baseUrl, vo.value(QStringLiteral("url")).toString());
        if (u.isEmpty())
            continue;
        const int h = parseHeightLabel(vo);
        const bool videoOnly = vo.value(QStringLiteral("videoOnly")).toBool(false);
        const QString codecStr = vo.value(QStringLiteral("codec")).toString() + QLatin1Char(' ') +
                                 vo.value(QStringLiteral("mimeType")).toString();
        const int cBonus = videoCodecBonus(codecStr, m_cfg.useHardwareSink);

        if (h > 0 && h <= capH) {
            const int score = h * 1000 + cBonus;
            if (!videoOnly && score > bestProgScore) {
                bestProgScore = score;
                bestProgUrl = u;
                pb.videoHeight = h;
                pb.videoCodec = vo.value(QStringLiteral("codec")).toString();
            } else if (videoOnly && score > bestDashScore) {
                bestDashScore = score;
                bestDashUrl = u;
                pb.videoHeight = h;
                pb.videoCodec = vo.value(QStringLiteral("codec")).toString();
            }
        }
        const int fScore = (h > 0 ? h * 1000 : 99999000) - cBonus;
        if (fallbackAnyUrl.isEmpty() || fScore < fallbackAnyScore) {
            fallbackAnyScore = fScore;
            fallbackAnyUrl = u;
            fallbackVideoOnly = videoOnly;
        }
    }

    if (!bestProgUrl.isEmpty() && bestProgScore >= bestDashScore - 500) {
        pb.primaryUrl = bestProgUrl;
    } else if (!bestDashUrl.isEmpty()) {
        pb.primaryUrl = bestDashUrl;
        pb.separateAudioUrl = bestAudio;
    } else if (!bestProgUrl.isEmpty()) {
        pb.primaryUrl = bestProgUrl;
    } else {
        pb.primaryUrl = fallbackAnyUrl;
        if (!pb.primaryUrl.isEmpty() && fallbackVideoOnly)
            pb.separateAudioUrl = bestAudio;
    }
    if (pb.primaryUrl.isEmpty()) {
        pb.primaryUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("hls")).toString());
    }
    return pb;
}

ResolvedPlayback TubeClient::parseInvidiousStreamResponse(const TubeTrack &track,
                                                          const QJsonObject &obj,
                                                          bool audioOnly,
                                                          const QString &baseUrl) const {
    ResolvedPlayback pb;
    pb.track = track;
    pb.isVideo = !audioOnly;
    pb.providerTag = (m_cfg.apiFlavor == QLatin1String("companion"))
                         ? QStringLiteral("Invidious Companion")
                         : QStringLiteral("Invidious");

    if (pb.track.title.isEmpty())
        pb.track.title = obj.value(QStringLiteral("title")).toString();
    if (pb.track.artist.isEmpty())
        pb.track.artist = obj.value(QStringLiteral("author")).toString();
    if (pb.track.channelId.isEmpty())
        pb.track.channelId = normalizeChannelId(obj.value(QStringLiteral("authorId")).toString());
    if (pb.track.artworkUrl.isEmpty())
        pb.track.artworkUrl = resolveUrlForServer(baseUrl, pickInvidiousThumb(obj.value(QStringLiteral("videoThumbnails")).toArray()));

    pb.chapters = parseChaptersFromDescription(obj.value(QStringLiteral("description")).toString());

    for (const QJsonValue &rv : obj.value(QStringLiteral("recommendedVideos")).toArray()) {
        const TubeTrack rt = parseTrackObject(rv.toObject(), baseUrl);
        if (!rt.id.isEmpty())
            pb.related.append(rt);
    }

    QString bestAudio;
    int bestAudioScore = std::numeric_limits<int>::min();
    QString bestDashVideo;
    int bestDashScore = std::numeric_limits<int>::min();
    const int capH = m_cfg.maxVideoHeight;

    for (const QJsonValue &fv : obj.value(QStringLiteral("adaptiveFormats")).toArray()) {
        const QJsonObject fo = fv.toObject();
        const QString u = resolveUrlForServer(baseUrl, fo.value(QStringLiteral("url")).toString());
        const QString typ = fo.value(QStringLiteral("type")).toString();
        if (u.isEmpty())
            continue;
        if (typ.startsWith(QLatin1String("audio/"))) {
            const int br = fo.value(QStringLiteral("bitrate")).toString().toInt();
            const int sc = scoreAudioObject(fo, typ, br);
            if (sc > bestAudioScore) {
                bestAudioScore = sc;
                bestAudio = u;
            }
        } else if (typ.startsWith(QLatin1String("video/"))) {
            const int h = parseHeightLabel(fo);
            const QString enc = fo.value(QStringLiteral("encoding")).toString() + QLatin1Char(' ') + typ;
            const int sc = h * 1000 + videoCodecBonus(enc, m_cfg.useHardwareSink);
            if (h > 0 && h <= capH && sc > bestDashScore) {
                bestDashScore = sc;
                bestDashVideo = u;
                pb.videoHeight = h;
                pb.videoCodec = fo.value(QStringLiteral("encoding")).toString();
            }
        }
    }

    QString bestProg;
    int bestProgScore = std::numeric_limits<int>::min();
    for (const QJsonValue &fv : obj.value(QStringLiteral("formatStreams")).toArray()) {
        const QJsonObject fo = fv.toObject();
        const QString u = resolveUrlForServer(baseUrl, fo.value(QStringLiteral("url")).toString());
        if (u.isEmpty())
            continue;
        const int h = parseHeightLabel(fo);
        const QString typ = fo.value(QStringLiteral("encoding")).toString() + QLatin1Char(' ') +
                            fo.value(QStringLiteral("type")).toString();
        const int sc = h * 1000 + videoCodecBonus(typ, m_cfg.useHardwareSink);
        if (h > 0 && h <= capH && sc > bestProgScore) {
            bestProgScore = sc;
            bestProg = u;
            pb.videoHeight = h;
            pb.videoCodec = fo.value(QStringLiteral("encoding")).toString();
        }
    }

    if (audioOnly) {
        pb.primaryUrl = bestAudio.isEmpty() ? bestProg : bestAudio;
        return pb;
    }
    if (!bestProg.isEmpty() && bestProgScore >= bestDashScore - 500) {
        pb.primaryUrl = bestProg;
    } else if (!bestDashVideo.isEmpty()) {
        pb.primaryUrl = bestDashVideo;
        pb.separateAudioUrl = bestAudio;
    } else {
        pb.primaryUrl = bestProg;
    }
    if (pb.primaryUrl.isEmpty())
        pb.primaryUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("hlsUrl")).toString());
    return pb;
}

void TubeClient::resolveStream(const TubeTrack &track, bool forceAudioOnly, bool skipInnerTubeFastPath) {
    const quint64 gen = ++m_resolveGen;
    const bool audioOnly = forceAudioOnly || m_cfg.musicOnlyMode;

    if (!audioOnly && !track.videoUrl.isEmpty()) {
        ResolvedPlayback pb;
        pb.track = track;
        pb.primaryUrl = track.videoUrl;
        pb.separateAudioUrl = track.audioUrl;
        pb.httpHeaders = track.httpHeaders;
        pb.isVideo = true;
        pb.videoWidth = track.videoWidth;
        pb.videoHeight = track.videoHeight;
        pb.videoFps = track.videoFps;
        pb.videoCodec = track.videoCodec;
        pb.providerTag = QStringLiteral("Direct");
        pb.chapters = track.chapters;
        Q_EMIT playbackResolved(pb, true, {});
        return;
    }
    if (audioOnly && !track.streamUrl.isEmpty()) {
        ResolvedPlayback pb;
        pb.track = track;
        pb.primaryUrl = track.streamUrl;
        pb.httpHeaders = track.httpHeaders;
        pb.isVideo = false;
        pb.providerTag = QStringLiteral("Direct");
        pb.chapters = track.chapters;
        Q_EMIT playbackResolved(pb, true, {});
        return;
    }

    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::Builtin || mode == TubeBackendMode::Auto) {
        // Real youtube.com InnerTube IOS adaptive URLs now require a GVS PO Token and return HTTP 403.
        // Go straight to the pre-warmed yt-dlp + deno worker for real YouTube so clicks never hit
        // a 403 -> "loading failed" -> fallback error loop, while preserving the InnerTube player
        // fast-path for custom/local mock endpoints (e.g. selftest) or when yt-dlp is unavailable.
        const QString itBase = m_cfg.innertubeBaseUrl.trimmed().toLower();
        const bool isCustomInnerTubeHost = !itBase.isEmpty() &&
                                           !itBase.contains(QLatin1String("youtube.com")) &&
                                           !itBase.contains(QLatin1String("youtu.be"));
        const bool hasYtDlpWorker = !locateBackendWorkerScript().isEmpty() &&
                                    !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty();
        if (!skipInnerTubeFastPath && (isCustomInnerTubeHost || !hasYtDlpWorker)) {
            resolveViaInnerTubePlayer(track, audioOnly, gen, mode == TubeBackendMode::Auto);
        } else {
            resolveViaYtDlp(track, audioOnly, gen, mode == TubeBackendMode::Auto);
        }
        return;
    }

    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty()) {
        Q_EMIT playbackResolved({}, false, QStringLiteral("No backend configured"));
        return;
    }
    resolveStreamFromPool(track, audioOnly, gen, pool, 0, {});
}

void TubeClient::prefetchTracks(const QVector<TubeTrack> &tracks, bool audioOnly) {
    if (tracks.isEmpty())
        return;
    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode != TubeBackendMode::Builtin && mode != TubeBackendMode::Auto)
        return;
    const QString itBase = m_cfg.innertubeBaseUrl.trimmed().toLower();
    const bool isCustomInnerTubeHost = !itBase.isEmpty() &&
                                       !itBase.contains(QLatin1String("youtube.com")) &&
                                       !itBase.contains(QLatin1String("youtu.be"));
    if (isCustomInnerTubeHost)
        return;
    if (locateBackendWorkerScript().isEmpty() ||
        QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty())
        return;

    QJsonArray ids;
    for (const TubeTrack &t : tracks) {
        if (!t.id.trimmed().isEmpty() && ids.size() < 4)
            ids.append(t.id.trimmed());
    }
    if (ids.isEmpty())
        return;

    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("prefetch"));
    req.insert(QStringLiteral("videoIds"), ids);
    req.insert(QStringLiteral("audioOnly"), audioOnly);
    req.insert(QStringLiteral("maxVideoHeight"), m_cfg.maxVideoHeight);
    req.insert(QStringLiteral("allow1080p60"), m_cfg.allow1080p60);
    req.insert(QStringLiteral("useHardwareSink"), m_cfg.useHardwareSink);
    req.insert(QStringLiteral("poTokenServer"), m_cfg.poTokenServer);
    if (!m_cfg.cookiesFile.isEmpty())
        req.insert(QStringLiteral("cookiesFile"), m_cfg.cookiesFile);
    QJsonArray clients;
    for (const QString &c : m_cfg.playerClients)
        clients.append(c);
    req.insert(QStringLiteral("playerClients"), clients);

    sendWorkerRpc(req, 5000, {});
}

void TubeClient::resolveStreamFromPool(const TubeTrack &track,
                                       bool audioOnly,
                                       quint64 gen,
                                       const QStringList &pool,
                                       int idx,
                                       const QString &lastErr) {
    if (gen != m_resolveGen)
        return;
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT playbackResolved({}, false, lastErr.isEmpty() ? QStringLiteral("All remote instances failed") : lastErr);
        return;
    }
    const QString base = pool.at(idx);
    const bool useInvidious = (m_cfg.apiFlavor == QLatin1String("invidious") || m_cfg.apiFlavor == QLatin1String("companion"));
    const QString url = useInvidious
                            ? QStringLiteral("%1/api/v1/videos/%2?local=true").arg(base, track.id)
                            : QStringLiteral("%1/streams/%2").arg(base, track.id);

    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, track, audioOnly, gen, pool, idx, base, useInvidious]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (gen != m_resolveGen)
            return;

        if (err != QNetworkReply::NoError || (code > 0 && code >= 400)) {
            markServerFailure(base);
            const QString reason = (code > 0) ? QStringLiteral("%1 (HTTP %2)").arg(base).arg(code)
                                              : QStringLiteral("%1 (%2)").arg(base, errStr);
            resolveStreamFromPool(track, audioOnly, gen, pool, idx + 1, reason);
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(bytes).object();
        ResolvedPlayback pb = useInvidious
                                  ? parseInvidiousStreamResponse(track, obj, audioOnly, base)
                                  : parsePipedStreamResponse(track, obj, audioOnly, base);
        if (pb.primaryUrl.isEmpty()) {
            markServerFailure(base);
            resolveStreamFromPool(track, audioOnly, gen, pool, idx + 1,
                                  QStringLiteral("%1 returned no playable stream").arg(base));
            return;
        }
        markServerSuccess(base);
        if (idx > 0)
            pb.providerTag = QStringLiteral("%1 (fallback #%2)").arg(pb.providerTag).arg(idx + 1);
        Q_EMIT playbackResolved(pb, true, {});
    });
}

void TubeClient::resolveViaYtDlp(const TubeTrack &track, bool audioOnly, quint64 resolveGen, bool allowRemoteFallback) {
    if (!locateBackendWorkerScript().isEmpty() &&
        !QStandardPaths::findExecutable(QStringLiteral("python3")).isEmpty()) {
        QJsonObject req;
        req.insert(QStringLiteral("op"), QStringLiteral("resolve"));
        req.insert(QStringLiteral("videoId"), track.id);
        req.insert(QStringLiteral("audioOnly"), audioOnly);
        req.insert(QStringLiteral("maxVideoHeight"), m_cfg.maxVideoHeight);
        req.insert(QStringLiteral("allow1080p60"), m_cfg.allow1080p60);
        req.insert(QStringLiteral("useHardwareSink"), m_cfg.useHardwareSink);
        req.insert(QStringLiteral("poTokenServer"), m_cfg.poTokenServer);
        if (!m_cfg.cookiesFile.isEmpty())
            req.insert(QStringLiteral("cookiesFile"), m_cfg.cookiesFile);
        QJsonArray clients;
        for (const QString &c : m_cfg.playerClients)
            clients.append(c);
        req.insert(QStringLiteral("playerClients"), clients);

        sendWorkerRpc(req, 30000, [this, track, audioOnly, resolveGen, allowRemoteFallback](bool ok, const QJsonObject &resp, const QString &err) {
            if (resolveGen != m_resolveGen)
                return;
            if (!ok) {
                if (allowRemoteFallback) {
                    const QStringList pool = healthyOrderedServers();
                    if (!pool.isEmpty()) {
                        resolveStreamFromPool(track, audioOnly, resolveGen, pool, 0, err);
                        return;
                    }
                }
                Q_EMIT playbackResolved({}, false, err.isEmpty() ? QStringLiteral("Upstream yt-dlp extraction failed") : err);
                return;
            }
            ResolvedPlayback pb;
            pb.track = track;
            pb.isVideo = resp.value(QStringLiteral("isVideo")).toBool(!audioOnly);
            pb.primaryUrl = resp.value(QStringLiteral("primaryUrl")).toString();
            pb.separateAudioUrl = resp.value(QStringLiteral("separateAudioUrl")).toString();
            pb.videoWidth = resp.value(QStringLiteral("videoWidth")).toInt(0);
            pb.videoHeight = resp.value(QStringLiteral("videoHeight")).toInt(0);
            pb.videoFps = resp.value(QStringLiteral("videoFps")).toDouble(0.0);
            pb.videoCodec = resp.value(QStringLiteral("videoCodec")).toString();
            pb.audioCodec = resp.value(QStringLiteral("audioCodec")).toString();
            pb.audioSampleRate = resp.value(QStringLiteral("audioSampleRate")).toInt(0);
            pb.providerTag = resp.value(QStringLiteral("provider")).toString(QStringLiteral("yt-dlp"));
            for (const QJsonValue &hv : resp.value(QStringLiteral("httpHeaders")).toArray())
                pb.httpHeaders.append(hv.toString());

            if (pb.track.title.isEmpty())
                pb.track.title = resp.value(QStringLiteral("title")).toString();
            if (pb.track.artist.isEmpty())
                pb.track.artist = resp.value(QStringLiteral("artist")).toString();
            if (pb.track.channelId.isEmpty())
                pb.track.channelId = normalizeChannelId(resp.value(QStringLiteral("channelId")).toString());
            if (pb.track.channelUrl.isEmpty())
                pb.track.channelUrl = resp.value(QStringLiteral("channelUrl")).toString();
            if (pb.track.artworkUrl.isEmpty())
                pb.track.artworkUrl = resp.value(QStringLiteral("artworkUrl")).toString();

            for (const QJsonValue &cv : resp.value(QStringLiteral("chapters")).toArray()) {
                const QJsonObject co = cv.toObject();
                TubeChapter ch;
                ch.title = co.value(QStringLiteral("title")).toString();
                ch.startSeconds = co.value(QStringLiteral("startSeconds")).toDouble(0.0);
                if (!ch.title.isEmpty())
                    pb.chapters.append(ch);
            }

            if (pb.primaryUrl.isEmpty()) {
                Q_EMIT playbackResolved(pb, false, QStringLiteral("No playable URL returned by upstream worker"));
                return;
            }
            Q_EMIT playbackResolved(pb, true, {});
        });
        return;
    }

    resolveViaLegacyCli(track, audioOnly, resolveGen);
}

void TubeClient::resolveViaLegacyCli(const TubeTrack &track, bool audioOnly, quint64 resolveGen) {
    if (QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty()) {
        Q_EMIT playbackResolved({}, false, QStringLiteral("yt-dlp is not installed"));
        return;
    }
    if (m_ytdlpResolveProc) {
        m_ytdlpResolveProc->disconnect(this);
        m_ytdlpResolveProc->kill();
        m_ytdlpResolveProc->deleteLater();
    }
    auto *proc = new QProcess(this);
    m_ytdlpResolveProc = proc;
    auto *timer = new QTimer(proc);
    timer->setSingleShot(true);
    timer->setInterval(25000);
    connect(timer, &QTimer::timeout, proc, [this, proc, resolveGen]() {
        if (proc->state() != QProcess::NotRunning)
            proc->kill();
        if (resolveGen == m_resolveGen)
            Q_EMIT playbackResolved({}, false, QStringLiteral("yt-dlp stream extraction timed out"));
    });
    timer->start();

    connect(proc, &QProcess::finished, this, [this, proc, timer, track, audioOnly, resolveGen](int exitCode, QProcess::ExitStatus exitStatus) {
        timer->stop();
        const QByteArray outBytes = proc->readAllStandardOutput();
        const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        if (m_ytdlpResolveProc == proc)
            m_ytdlpResolveProc = nullptr;
        proc->deleteLater();
        if (resolveGen != m_resolveGen)
            return;
        if (exitStatus != QProcess::NormalExit || exitCode != 0 || outBytes.trimmed().isEmpty()) {
            Q_EMIT playbackResolved({}, false, err.isEmpty() ? QStringLiteral("yt-dlp extraction failed") : err);
            return;
        }

        const QJsonObject root = QJsonDocument::fromJson(outBytes).object();
        ResolvedPlayback pb;
        pb.track = track;
        pb.isVideo = !audioOnly;
        pb.providerTag = QStringLiteral("yt-dlp");
        if (pb.track.title.isEmpty())
            pb.track.title = root.value(QStringLiteral("title")).toString();
        if (pb.track.artist.isEmpty())
            pb.track.artist = root.value(QStringLiteral("channel")).toString(root.value(QStringLiteral("uploader")).toString());
        if (pb.track.channelId.isEmpty())
            pb.track.channelId = normalizeChannelId(root.value(QStringLiteral("channel_id")).toString());
        if (pb.track.channelUrl.isEmpty())
            pb.track.channelUrl = root.value(QStringLiteral("channel_url")).toString();
        if (pb.track.artworkUrl.isEmpty())
            pb.track.artworkUrl = pickYtDlpThumb(root);

        for (const QJsonValue &cv : root.value(QStringLiteral("chapters")).toArray()) {
            const QJsonObject co = cv.toObject();
            TubeChapter ch;
            ch.title = co.value(QStringLiteral("title")).toString();
            ch.startSeconds = co.value(QStringLiteral("start_time")).toDouble(0.0);
            if (!ch.title.isEmpty())
                pb.chapters.append(ch);
        }

        auto extractHeaders = [](const QJsonObject &obj) {
            QStringList hdrs;
            const QJsonObject hm = obj.value(QStringLiteral("http_headers")).toObject();
            for (auto it = hm.begin(); it != hm.end(); ++it)
                hdrs.append(QStringLiteral("%1: %2").arg(it.key(), it.value().toString()));
            return hdrs;
        };

        const QJsonArray reqFormats = root.value(QStringLiteral("requested_formats")).toArray();
        const QJsonArray reqDownloads = root.value(QStringLiteral("requested_downloads")).toArray();
        if (!reqFormats.isEmpty()) {
            const QJsonObject f0 = reqFormats.first().toObject();
            pb.primaryUrl = f0.value(QStringLiteral("url")).toString();
            pb.videoWidth = f0.value(QStringLiteral("width")).toInt(0);
            pb.videoHeight = f0.value(QStringLiteral("height")).toInt(0);
            pb.videoFps = f0.value(QStringLiteral("fps")).toDouble(0.0);
            pb.videoCodec = f0.value(QStringLiteral("vcodec")).toString();
            pb.httpHeaders = extractHeaders(f0);
            if (!audioOnly && reqFormats.size() >= 2) {
                const QJsonObject f1 = reqFormats.at(1).toObject();
                pb.separateAudioUrl = f1.value(QStringLiteral("url")).toString();
                pb.audioCodec = f1.value(QStringLiteral("acodec")).toString();
                pb.audioSampleRate = f1.value(QStringLiteral("asr")).toInt(0);
            } else if (audioOnly) {
                pb.audioCodec = f0.value(QStringLiteral("acodec")).toString();
                pb.audioSampleRate = f0.value(QStringLiteral("asr")).toInt(0);
            }
        } else if (!reqDownloads.isEmpty()) {
            pb.primaryUrl = reqDownloads.first().toObject().value(QStringLiteral("url")).toString();
            pb.httpHeaders = extractHeaders(reqDownloads.first().toObject());
        } else {
            pb.primaryUrl = root.value(QStringLiteral("url")).toString();
            pb.httpHeaders = extractHeaders(root);
        }

        if (pb.httpHeaders.isEmpty())
            pb.httpHeaders = extractHeaders(root);

        if (pb.primaryUrl.isEmpty()) {
            Q_EMIT playbackResolved(pb, false, QStringLiteral("No playable URL in yt-dlp JSON"));
            return;
        }
        Q_EMIT playbackResolved(pb, true, {});
    });

    // Prefer native 48 kHz Opus (itag 251) over 44.1 kHz AAC (itag 140) to avoid PipeWire resampling
    const QString audioSel = QStringLiteral(
        "bestaudio[acodec^=opus][asr=48000][protocol^=http]/"
        "bestaudio[acodec^=opus][protocol^=http]/"
        "bestaudio[acodec^=mp4a][protocol^=http]/"
        "bestaudio[protocol^=http]/bestaudio");
    QString fmt;
    if (audioOnly) {
        fmt = audioSel + QStringLiteral("/best");
    } else if (m_cfg.maxVideoHeight >= 1080 && !m_cfg.allow1080p60) {
        const QString vidSel = m_cfg.useHardwareSink
                                   ? QStringLiteral(
                                         "bestvideo[vcodec^=vp9][height>720][height<=1080][fps<=32][protocol^=http]/"
                                         "bestvideo[vcodec^=vp09][height>720][height<=1080][fps<=32][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height>720][height<=1080][fps<=32][protocol^=http]/"
                                         "bestvideo[vcodec^=vp9][height<=720][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=vp09][height<=720][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height<=720][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=vp9][height<=1080][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height<=1080][protocol^=http]")
                                   : QStringLiteral(
                                         "bestvideo[vcodec^=avc1][height>720][height<=1080][fps<=32][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height<=720][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height<=1080][protocol^=http]");
        fmt = QStringLiteral("(%1)+(%2)/best[ext=mp4][height<=720]/best").arg(vidSel, audioSel);
    } else {
        const QString vidSel = m_cfg.useHardwareSink
                                   ? QStringLiteral(
                                         "bestvideo[vcodec^=vp9][height<=%1][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=vp09][height<=%1][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height<=%1][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=vp9][height<=%1]/"
                                         "bestvideo[vcodec^=avc1][height<=%1]")
                                         .arg(m_cfg.maxVideoHeight)
                                   : QStringLiteral(
                                         "bestvideo[vcodec^=avc1][height<=%1][fps<=62][protocol^=http]/"
                                         "bestvideo[vcodec^=avc1][height<=%1]")
                                         .arg(m_cfg.maxVideoHeight);
        fmt = QStringLiteral("(%1)+(%2)/best[ext=mp4][height<=%3]/best")
                  .arg(vidSel, audioSel)
                  .arg(m_cfg.maxVideoHeight);
    }
    const QString watchUrl = QStringLiteral("https://www.youtube.com/watch?v=") + track.id;

    proc->start(QStringLiteral("yt-dlp"),
                {QStringLiteral("-f"), fmt, QStringLiteral("-j"), QStringLiteral("--no-warnings"),
                 QStringLiteral("--no-playlist"), watchUrl});
}

void TubeClient::fetchSponsorSegments(const QString &videoId) {
    if (!m_cfg.sponsorBlockEnabled || videoId.trimmed().isEmpty() || m_cfg.sponsorBlockServer.trimmed().isEmpty())
        return;
    const QString base = stripTrailingSlash(m_cfg.sponsorBlockServer);

    QString cats;
    if (m_cfg.musicOnlyMode && m_cfg.sponsorBlockSkipExtras)
        cats = QStringLiteral("[\"sponsor\",\"selfpromo\",\"music_offtopic\"]");
    else if (m_cfg.sponsorBlockSkipExtras)
        cats = QStringLiteral("[\"sponsor\",\"selfpromo\"]");
    else
        cats = QStringLiteral("[\"sponsor\"]");

    const QString url = QStringLiteral("%1/api/skipSegments?videoID=%2&categories=%3")
                            .arg(base,
                                 QString::fromUtf8(QUrl::toPercentEncoding(videoId.trimmed())),
                                 QString::fromUtf8(QUrl::toPercentEncoding(cats)));

    QNetworkRequest req = makeRequest(url);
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
