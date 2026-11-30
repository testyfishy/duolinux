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
#include <limits>

namespace duotube {

namespace {

constexpr qint64 kInstanceCooldownMs = 120000;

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
    // Official YouTube Atom/RSS feeds work for canonical UC... channel IDs (typically 24 chars)
    return cid.startsWith(QLatin1String("UC")) && cid.size() >= 12 && !cid.contains(QLatin1Char(' '));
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

int videoCodecBonus(const QString &codecOrType) {
    const QString c = codecOrType.toLower();
    if (c.contains(QLatin1String("avc1")) || c.contains(QLatin1String("h264")))
        return 400;
    if (c.contains(QLatin1String("vp9")) || c.contains(QLatin1String("vp09")))
        return 250;
    if (c.contains(QLatin1String("hev1")) || c.contains(QLatin1String("hvc1")) || c.contains(QLatin1String("h265")))
        return 150;
    if (c.contains(QLatin1String("av01")) || c.contains(QLatin1String("av1")))
        return -800; // Snapdragon 665 lacks AV1 HW decode
    if (c.contains(QLatin1String("mp4")))
        return 50;
    return 0;
}

int scoreAudioObject(const QJsonObject &ao, const QString &mimeOrType, int bitrate) {
    int score = bitrate;
    const QString trackType = ao.value(QStringLiteral("audioTrackType")).toString().toUpper();
    if (trackType.contains(QLatin1String("DUBBED")))
        score -= 500000;
    else if (trackType.contains(QLatin1String("ORIGINAL")) || trackType.contains(QLatin1String("DEFAULT")))
        score += 200000;
    if (mimeOrType.contains(QLatin1String("mp4"), Qt::CaseInsensitive) ||
        mimeOrType.contains(QLatin1String("aac"), Qt::CaseInsensitive)) {
        score += 50000;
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

QVector<TubeTrack> parseAtomFeedXml(const QByteArray &xmlBytes, const QString &fallbackChannelId) {
    QVector<TubeTrack> out;
    QXmlStreamReader xml(xmlBytes);
    QString feedAuthor;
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
                cur.artist = feedAuthor;
            } else if (name == QLatin1String("author")) {
                inAuthor = true;
            } else if (!inEntry) {
                if (name == QLatin1String("channelId") && feedChannelId.isEmpty()) {
                    feedChannelId = xml.readElementText().trimmed();
                } else if (inAuthor && name == QLatin1String("name")) {
                    feedAuthor = xml.readElementText().trimmed();
                }
            } else {
                if (name == QLatin1String("videoId")) {
                    cur.id = xml.readElementText().trimmed();
                } else if (name == QLatin1String("channelId")) {
                    cur.channelId = xml.readElementText().trimmed();
                } else if (name == QLatin1String("title") && cur.title.isEmpty()) {
                    cur.title = xml.readElementText().trimmed();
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
                        cur.artist = feedAuthor;
                    if (cur.channelUrl.isEmpty() && !cur.channelId.isEmpty())
                        cur.channelUrl = QStringLiteral("/channel/") + cur.channelId;
                    if (cur.artworkUrl.isEmpty())
                        cur.artworkUrl = QStringLiteral("https://i.ytimg.com/vi/%1/hqdefault.jpg").arg(cur.id);
                    out.append(cur);
                }
            }
        }
    }
    return out;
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

} // namespace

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
    // Try healthy instances first, then fall back to cooled instances rather than deadlocking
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

// ---------------------------------------------------------------------------
// Persistent Warm Upstream JSON-RPC Worker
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
    sendWorkerRpc(req, 6000, [this, script](bool ok, const QJsonObject &resp, const QString &err) {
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
            stopWorker(); // Next request or status check boots directly onto the new upstream zipapp
        const QString msg = prevVer.isEmpty()
                                ? QStringLiteral("Updated upstream yt-dlp to %1").arg(newVer)
                                : QStringLiteral("Updated upstream yt-dlp: %1 → %2").arg(prevVer, newVer);
        Q_EMIT upstreamUpdateFinished(true, msg, newVer);
        checkUpstreamStatus();
    });
}

// ---------------------------------------------------------------------------
// Server Probing (Piped / Invidious / Invidious Companion)
// ---------------------------------------------------------------------------

void TubeClient::probeServer(const QString &rawUrl) {
    const quint64 gen = ++m_probeGen;
    // Allow comma-separated failover list: probe the primary entry first
    static const QRegularExpression splitRe(QStringLiteral("[,;\\r\\n]+"));
    const QStringList entries = rawUrl.split(splitRe, Qt::SkipEmptyParts);
    const QString primaryRaw = entries.isEmpty() ? rawUrl : entries.first().trimmed();
    const QStringList candidates = duoshared::buildServerUrlCandidates(primaryRaw);
    if (candidates.isEmpty()) {
        Q_EMIT serverProbed(false, {}, {}, QStringLiteral("Enter a Piped / Invidious / Companion URL or use local yt-dlp"));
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
    t.isShort = obj.value(QStringLiteral("isShort")).toBool(false);
    t.streamUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("streamUrl")).toString());
    t.videoUrl = resolveUrlForServer(baseUrl, obj.value(QStringLiteral("videoUrl")).toString());
    return t;
}

// ---------------------------------------------------------------------------
// Catalog Queries (Auto Hybrid, Persistent Upstream yt-dlp, RSS Fast-Path, Federated Pool)
// ---------------------------------------------------------------------------

void TubeClient::fetchTrending() {
    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto) {
        const QString q = m_cfg.musicOnlyMode
                              ? QStringLiteral("ytsearch8:top music tracks")
                              : QStringLiteral("ytsearch8:featured tech science music videos");
        searchViaYtDlp(QStringLiteral("trending"), q, mode == TubeBackendMode::Auto);
        return;
    }
    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty()) {
        Q_EMIT tracksLoaded(QStringLiteral("trending"), false, {}, QStringLiteral("No backend configured"));
        return;
    }
    fetchTrendingFromPool(pool, 0, {});
}

void TubeClient::fetchTrendingFromPool(const QStringList &pool, int idx, const QString &lastErr) {
    if (idx < 0 || idx >= pool.size()) {
        Q_EMIT tracksLoaded(QStringLiteral("trending"), false, {},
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
        Q_EMIT tracksLoaded(QStringLiteral("trending"), true, out, {});
    });
}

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
    if (mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto) {
        searchViaYtDlp(QStringLiteral("playlist"),
                       QStringLiteral("https://www.youtube.com/playlist?list=") + pid,
                       mode == TubeBackendMode::Auto,
                       pid,
                       saveImported);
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

bool TubeClient::tryFetchChannelViaRss(const QString &channelId) {
    if (!m_cfg.useRssChannelFastPath || !isCanonicalYouTubeChannelId(channelId) || m_cfg.rssFeedBaseUrl.isEmpty())
        return false;

    const QString rssUrl = QStringLiteral("%1/feeds/videos.xml?channel_id=%2")
                               .arg(stripTrailingSlash(m_cfg.rssFeedBaseUrl),
                                    QString::fromUtf8(QUrl::toPercentEncoding(channelId)));
    QNetworkRequest req = makeRequest(rssUrl);
    req.setTransferTimeout(5000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, channelId]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const QVector<TubeTrack> rssTracks = parseAtomFeedXml(bytes, channelId);
            if (!rssTracks.isEmpty()) {
                Q_EMIT tracksLoaded(QStringLiteral("channel"), true, rssTracks, {});
                return;
            }
        }

        // Seamless fallback to primary configured backend if RSS returned empty or failed
        const auto mode = parseBackendMode(m_cfg.backendMode);
        if (mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto) {
            const QString chanUrl = QStringLiteral("https://www.youtube.com/channel/%1/videos").arg(channelId);
            searchViaYtDlp(QStringLiteral("channel"), chanUrl, mode == TubeBackendMode::Auto, channelId);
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

void TubeClient::fetchChannelVideos(const QString &rawChannelId) {
    const QString channelId = normalizeChannelId(rawChannelId);
    if (channelId.isEmpty())
        return;

    const auto mode = parseBackendMode(m_cfg.backendMode);
    // FreeTube / NewPipe trick: canonical UC... channels use official Atom/RSS (~80ms, zero bot-check)
    const bool customLocalRss = !m_cfg.rssFeedBaseUrl.isEmpty() &&
                                !m_cfg.rssFeedBaseUrl.contains(QLatin1String("youtube.com"), Qt::CaseInsensitive);
    if ((mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto || customLocalRss) &&
        tryFetchChannelViaRss(channelId)) {
        return;
    }

    if (mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto) {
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

void TubeClient::searchTracks(const QString &query) {
    const QString trimmed = query.trimmed();
    if (trimmed.isEmpty())
        return;
    const auto mode = parseBackendMode(m_cfg.backendMode);
    if (mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto) {
        const QString prefix = QStringLiteral("ytsearch10:");
        searchViaYtDlp(QStringLiteral("search"),
                       m_cfg.musicOnlyMode ? (prefix + trimmed + QStringLiteral(" official audio")) : (prefix + trimmed),
                       mode == TubeBackendMode::Auto,
                       trimmed);
        return;
    }

    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty()) {
        Q_EMIT tracksLoaded(QStringLiteral("search"), false, {}, QStringLiteral("No backend configured"));
        return;
    }
    searchTracksFromPool(trimmed, pool, 0, {});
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
        req.insert(QStringLiteral("op"), sourceTag);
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
                    if (sourceTag == QLatin1String("trending"))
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
// Stream Resolution (Piped / Invidious / Companion / Warm yt-dlp Client Ladder)
// ---------------------------------------------------------------------------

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
        const int cBonus = videoCodecBonus(codecStr);

        if (h > 0 && h <= capH) {
            const int score = h * 1000 + cBonus;
            if (!videoOnly && score > bestProgScore) {
                bestProgScore = score;
                bestProgUrl = u;
            } else if (videoOnly && score > bestDashScore) {
                bestDashScore = score;
                bestDashUrl = u;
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
            const int sc = h * 1000 + videoCodecBonus(enc);
            if (h > 0 && h <= capH && sc > bestDashScore) {
                bestDashScore = sc;
                bestDashVideo = u;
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
        const int sc = h * 1000 + videoCodecBonus(typ);
        if (h > 0 && h <= capH && sc > bestProgScore) {
            bestProgScore = sc;
            bestProg = u;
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

void TubeClient::resolveStream(const TubeTrack &track, bool forceAudioOnly) {
    const quint64 gen = ++m_resolveGen;
    const bool audioOnly = forceAudioOnly || m_cfg.musicOnlyMode;

    if (!audioOnly && !track.videoUrl.isEmpty()) {
        ResolvedPlayback pb;
        pb.track = track;
        pb.primaryUrl = track.videoUrl;
        pb.separateAudioUrl = track.audioUrl;
        pb.httpHeaders = track.httpHeaders;
        pb.isVideo = true;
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
    if (mode == TubeBackendMode::YtDlp || mode == TubeBackendMode::Auto) {
        resolveViaYtDlp(track, audioOnly, gen, mode == TubeBackendMode::Auto);
        return;
    }

    const QStringList pool = healthyOrderedServers();
    if (pool.isEmpty()) {
        Q_EMIT playbackResolved({}, false, QStringLiteral("No backend configured"));
        return;
    }
    resolveStreamFromPool(track, audioOnly, gen, pool, 0, {});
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
            pb.primaryUrl = reqFormats.first().toObject().value(QStringLiteral("url")).toString();
            pb.httpHeaders = extractHeaders(reqFormats.first().toObject());
            if (!audioOnly && reqFormats.size() >= 2)
                pb.separateAudioUrl = reqFormats.at(1).toObject().value(QStringLiteral("url")).toString();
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

    const QString fmt = audioOnly
                            ? QStringLiteral("bestaudio[ext=m4a]/bestaudio/best")
                            : QStringLiteral("bestvideo[height<=%1][vcodec^=avc1]+bestaudio[ext=m4a]/"
                                             "bestvideo[height<=%1][vcodec!*=av01]+bestaudio/"
                                             "best[height<=%1][vcodec!*=av01]/best[height<=%1]/best")
                                  .arg(m_cfg.maxVideoHeight);
    const QString watchUrl = QStringLiteral("https://www.youtube.com/watch?v=") + track.id;

    proc->start(QStringLiteral("yt-dlp"),
                {QStringLiteral("-f"), fmt, QStringLiteral("-j"), QStringLiteral("--no-warnings"),
                 QStringLiteral("--no-playlist"), watchUrl});
}

void TubeClient::fetchSponsorSegments(const QString &videoId) {
    if (!m_cfg.sponsorBlockEnabled || videoId.trimmed().isEmpty() || m_cfg.sponsorBlockServer.trimmed().isEmpty())
        return;
    const QString base = stripTrailingSlash(m_cfg.sponsorBlockServer);

    const QString cats = m_cfg.musicOnlyMode
                             ? QStringLiteral("[\"sponsor\",\"selfpromo\",\"music_offtopic\"]")
                             : QStringLiteral("[\"sponsor\",\"selfpromo\"]");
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
