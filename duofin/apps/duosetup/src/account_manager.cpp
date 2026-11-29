#include "account_manager.h"
#include "duo_osk.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QFile>

namespace duosetup {

namespace {

constexpr int kProbeTimeoutMs = 6000;
constexpr int kAuthTimeoutMs = 12000;
constexpr int kQcPollIntervalMs = 2000;

QString stripTrailingSlashes(QString s) {
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

QString replyErrorText(QNetworkReply *reply, const QByteArray &body) {
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString text = QString::fromUtf8(body).trimmed();
    if (code > 0) {
        if (!text.isEmpty() && text.size() < 160)
            return QStringLiteral("HTTP %1: %2").arg(code).arg(text);
        return QStringLiteral("HTTP %1: %2").arg(code).arg(reply->errorString());
    }
    return reply->errorString();
}

QStringList buildGuacCandidates(const QString &rawInput) {
    const QStringList baseCands = duoshared::buildServerUrlCandidates(rawInput);
    QStringList out;
    auto appendUnique = [&out](const QString &u) {
        if (!u.isEmpty() && !out.contains(u))
            out.append(u);
    };
    for (const QString &c : baseCands) {
        const QString noSlash = stripTrailingSlashes(c);
        const QUrl u(noSlash);
        const QString p = u.path();
        if (p.isEmpty() || p == QLatin1String("/")) {
            appendUnique(noSlash + QStringLiteral("/guacamole/"));
            appendUnique(noSlash + QLatin1Char('/'));
        } else if (p.endsWith(QLatin1String("/guacamole"), Qt::CaseInsensitive)) {
            appendUnique(noSlash + QLatin1Char('/'));
        } else {
            appendUnique(noSlash + QLatin1Char('/'));
            appendUnique(noSlash + QStringLiteral("/guacamole/"));
        }
    }
    return out;
}

QStringList buildSpotCandidates(const QString &rawInput) {
    const QString clean = rawInput.trimmed().isEmpty() ? QStringLiteral("https://api.spotify.com/v1") : rawInput.trimmed();
    const QStringList base = duoshared::buildServerUrlCandidates(clean);
    QStringList out;
    for (QString c : base) {
        c = stripTrailingSlashes(c);
        if (!c.endsWith(QLatin1String("/v1"), Qt::CaseInsensitive))
            c += QStringLiteral("/v1");
        if (!out.contains(c))
            out.append(c);
    }
    return out;
}

} // namespace

SuiteAccountManager::SuiteAccountManager(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_qcPollTimer(new QTimer(this)) {
    m_qcPollTimer->setInterval(kQcPollIntervalMs);
    connect(m_qcPollTimer, &QTimer::timeout, this, &SuiteAccountManager::onQuickConnectPollTick);
}

SuiteAccountManager::~SuiteAccountManager() {
    cancelPending();
}

bool SuiteAccountManager::isBusy() const {
    return !m_activeReply.isNull();
}

bool SuiteAccountManager::isQuickConnectActive() const {
    return m_qcPollTimer && m_qcPollTimer->isActive();
}

void SuiteAccountManager::cancelPending() {
    if (m_qcPollTimer)
        m_qcPollTimer->stop();
    m_qcSecret.clear();
    m_qcServerUrl.clear();
    m_qcInFlight = false;
    if (!m_activeReply.isNull()) {
        m_activeReply->disconnect(this);
        m_activeReply->abort();
        m_activeReply->deleteLater();
        m_activeReply = nullptr;
    }
    m_activeAppId.clear();
}

void SuiteAccountManager::trackReply(QNetworkReply *reply) {
    if (!m_activeReply.isNull() && m_activeReply != reply) {
        m_activeReply->disconnect(this);
        m_activeReply->abort();
        m_activeReply->deleteLater();
    }
    m_activeReply = reply;
}

void SuiteAccountManager::finishOp(const QString &appId, bool ok, const QString &message) {
    m_activeReply = nullptr;
    m_activeAppId.clear();
    Q_EMIT operationFinished(appId, ok, message);
}

QString SuiteAccountManager::ensureJellyfinDeviceId() {
    if (!m_jellyfinDeviceId.isEmpty())
        return m_jellyfinDeviceId;
    QFile f(SetupStore::appConfigPath(QStringLiteral("duofin")));
    if (f.open(QIODevice::ReadOnly)) {
        const auto obj = QJsonDocument::fromJson(f.readAll()).object();
        m_jellyfinDeviceId = obj.value(QStringLiteral("deviceId")).toString().trimmed();
    }
    if (m_jellyfinDeviceId.isEmpty())
        m_jellyfinDeviceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    return m_jellyfinDeviceId;
}

QString SuiteAccountManager::jellyfinAuthHeader(const QString &token) const {
    const QString devId = m_jellyfinDeviceId.isEmpty() ? QStringLiteral("duofin-device") : m_jellyfinDeviceId;
    QString h = QStringLiteral("MediaBrowser Client=\"DuoFin\", Device=\"Retroid Pocket Duo Lite\", "
                               "DeviceId=\"%1\", Version=\"0.1.0\"")
                    .arg(devId);
    if (!token.isEmpty())
        h += QStringLiteral(", Token=\"%1\"").arg(token);
    return h;
}

bool SuiteAccountManager::saveOffline(const AppCredentialDraft &draft, QString *statusOut) {
    cancelPending();
    AppCredentialDraft clean = draft;
    clean.clearStaleTokensOnChange = true;
    if (clean.appId == QLatin1String("duofin"))
        clean.deviceId = ensureJellyfinDeviceId();
    if (clean.appId == QLatin1String("duotube") && clean.mode.compare(QLatin1String("ytdlp"), Qt::CaseInsensitive) == 0) {
        if (QStandardPaths::findExecutable(QStringLiteral("yt-dlp")).isEmpty()) {
            if (statusOut) *statusOut = QStringLiteral("yt-dlp executable was not found on PATH.");
            return false;
        }
        QString err;
        if (!SetupStore::saveAccountDraft(clean, &err)) {
            if (statusOut) *statusOut = err;
            return false;
        }
        if (statusOut) *statusOut = QStringLiteral("Saved DuoTube local yt-dlp mode.");
        return true;
    }

    QStringList cands;
    if (clean.appId == QLatin1String("duoguac"))
        cands = buildGuacCandidates(clean.serverUrl);
    else if (clean.appId == QLatin1String("duospot"))
        cands = buildSpotCandidates(clean.serverUrl);
    else
        cands = duoshared::buildServerUrlCandidates(clean.serverUrl);

    if (cands.isEmpty()) {
        if (statusOut) *statusOut = QStringLiteral("Enter a server URL first.");
        return false;
    }
    clean.serverUrl = cands.first();

    QString err;
    if (!SetupStore::saveAccountDraft(clean, &err)) {
        if (statusOut) *statusOut = err;
        return false;
    }
    if (statusOut) {
        const bool tokenApp = (clean.appId == QLatin1String("duofin") ||
                               clean.appId == QLatin1String("duobooks") ||
                               (clean.appId == QLatin1String("duomanga") && clean.mode != QLatin1String("opds")));
        *statusOut = tokenApp
                         ? QStringLiteral("Saved server details offline (run Test + Save on LAN/VPN to acquire session token).")
                         : QStringLiteral("Saved configuration offline cleanly.");
    }
    return true;
}

void SuiteAccountManager::testAndSave(const AppCredentialDraft &draft) {
    cancelPending();
    m_activeAppId = draft.appId;

    if (draft.appId == QLatin1String("duotube") &&
        draft.mode.compare(QLatin1String("ytdlp"), Qt::CaseInsensitive) == 0) {
        const QString exe = QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
        if (exe.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("yt-dlp not found on PATH."));
            return;
        }
        QString err;
        if (!SetupStore::saveAccountDraft(draft, &err)) {
            finishOp(draft.appId, false, err);
            return;
        }
        finishOp(draft.appId, true, QStringLiteral("Verified yt-dlp (%1) and saved DuoTube config.").arg(exe));
        return;
    }

    if (draft.appId == QLatin1String("duoguac")) {
        const QStringList cands = buildGuacCandidates(draft.serverUrl);
        if (cands.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("Enter an Apache Guacamole URL or host:port."));
            return;
        }
        Q_EMIT operationStatus(draft.appId, QStringLiteral("Probing Guacamole HTTP/HTTPS endpoints..."));
        probeGuac(draft, cands, 0, {});
        return;
    }

    if (draft.appId == QLatin1String("duospot")) {
        const QStringList cands = buildSpotCandidates(draft.serverUrl);
        if (cands.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("Enter a Spotify API URL or use default."));
            return;
        }
        Q_EMIT operationStatus(draft.appId, QStringLiteral("Probing Spotify Web API endpoint..."));
        probeSpot(draft, cands, 0, {});
        return;
    }

    const QStringList cands = duoshared::buildServerUrlCandidates(draft.serverUrl);
    if (cands.isEmpty()) {
        finishOp(draft.appId, false, QStringLiteral("Enter a valid server URL or host:port."));
        return;
    }

    Q_EMIT operationStatus(draft.appId, QStringLiteral("Detecting HTTP / HTTPS endpoint..."));
    if (draft.appId == QLatin1String("duofin")) {
        probeFin(draft, cands, 0, {});
    } else if (draft.appId == QLatin1String("duobooks")) {
        probeBooks(draft, cands, 0, {});
    } else if (draft.appId == QLatin1String("duomanga")) {
        probeManga(draft, cands, 0, {});
    } else if (draft.appId == QLatin1String("duoread")) {
        probeRead(draft, cands, 0, {});
    } else if (draft.appId == QLatin1String("duotube")) {
        probeTubePiped(draft, cands, 0, {});
    } else {
        finishOp(draft.appId, false, QStringLiteral("Unsupported app: %1").arg(draft.appId));
    }
}

void SuiteAccountManager::probeFin(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr.isEmpty() ? QStringLiteral("Could not reach Jellyfin") : firstErr);
        return;
    }
    ensureJellyfinDeviceId();
    const QString cand = cands.at(idx);
    QNetworkRequest req{QUrl(cand + QStringLiteral("/System/Info/Public"))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, firstErr]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        if (okNet && code == 200) {
            const auto doc = QJsonDocument::fromJson(body);
            if (doc.isObject()) {
                QString resolved = finalUrl.toString();
                const QString suffix = QStringLiteral("/System/Info/Public");
                if (resolved.endsWith(suffix, Qt::CaseInsensitive))
                    resolved.chop(suffix.size());
                resolved = stripTrailingSlashes(resolved);
                if (resolved.isEmpty())
                    resolved = cand;
                Q_EMIT operationStatus(draft.appId, QStringLiteral("Connected to Jellyfin at %1 — signing in...").arg(resolved));
                authFinPassword(draft, resolved);
                return;
            }
        }
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, err.isEmpty() ? QStringLiteral("HTTP %1").arg(code) : err) : firstErr;
        if (idx + 1 < cands.size()) {
            probeFin(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::authFinPassword(const AppCredentialDraft &draft, const QString &resolvedUrl) {
    if (draft.username.trimmed().isEmpty()) {
        finishOp(draft.appId, false, QStringLiteral("Enter Jellyfin username (or use Quick Connect)."));
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("Username"), draft.username.trimmed());
    payload.insert(QStringLiteral("Pw"), draft.secret);

    QNetworkRequest req{QUrl(resolvedUrl + QStringLiteral("/Users/AuthenticateByName"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("X-Emby-Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, resolvedUrl]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        reply->deleteLater();

        if (!okNet) {
            finishOp(draft.appId, false, QStringLiteral("Jellyfin login failed: %1").arg(err));
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const QString token = obj.value(QStringLiteral("AccessToken")).toString();
        const auto user = obj.value(QStringLiteral("User")).toObject();
        const QString uid = user.value(QStringLiteral("Id")).toString();
        const QString uname = user.value(QStringLiteral("Name")).toString(draft.username.trimmed());
        if (token.isEmpty() || uid.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("Invalid Jellyfin auth response."));
            return;
        }
        AppCredentialDraft saved = draft;
        saved.serverUrl = resolvedUrl;
        saved.token = token;
        saved.userId = uid;
        saved.username = uname;
        saved.deviceId = ensureJellyfinDeviceId();
        QString saveErr;
        if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
            finishOp(draft.appId, false, saveErr);
            return;
        }
        finishOp(draft.appId, true, QStringLiteral("Verified & saved DuoFin session for %1 @ %2").arg(uname, resolvedUrl));
    });
}

void SuiteAccountManager::startJellyfinQuickConnect(const QString &rawServerUrl) {
    cancelPending();
    m_activeAppId = QStringLiteral("duofin");
    const QStringList cands = duoshared::buildServerUrlCandidates(rawServerUrl);
    if (cands.isEmpty()) {
        finishOp(QStringLiteral("duofin"), false, QStringLiteral("Enter Jellyfin server URL first."));
        return;
    }
    Q_EMIT operationStatus(QStringLiteral("duofin"), QStringLiteral("Probing Jellyfin for Quick Connect..."));
    probeFinQuickConnect(cands, 0, {});
}

void SuiteAccountManager::probeFinQuickConnect(const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(QStringLiteral("duofin"), false, firstErr);
        return;
    }
    ensureJellyfinDeviceId();
    const QString cand = cands.at(idx);
    QNetworkRequest req{QUrl(cand + QStringLiteral("/System/Info/Public"))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cands, idx, cand, firstErr]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        if (okNet && code == 200 && QJsonDocument::fromJson(body).isObject()) {
            QString resolved = finalUrl.toString();
            const QString suffix = QStringLiteral("/System/Info/Public");
            if (resolved.endsWith(suffix, Qt::CaseInsensitive))
                resolved.chop(suffix.size());
            resolved = stripTrailingSlashes(resolved);
            if (resolved.isEmpty())
                resolved = cand;
            initiateFinQuickConnect(resolved);
            return;
        }
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, err) : firstErr;
        if (idx + 1 < cands.size()) {
            probeFinQuickConnect(cands, idx + 1, primary);
            return;
        }
        finishOp(QStringLiteral("duofin"), false, primary);
    });
}

void SuiteAccountManager::initiateFinQuickConnect(const QString &resolvedUrl) {
    QNetworkRequest req{QUrl(resolvedUrl + QStringLiteral("/QuickConnect/Initiate"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("X-Emby-Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->post(req, QByteArray{});
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, resolvedUrl]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        reply->deleteLater();
        m_activeReply = nullptr;

        if (!okNet) {
            finishOp(QStringLiteral("duofin"), false, QStringLiteral("Quick Connect failed: %1").arg(err));
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const QString code = obj.value(QStringLiteral("Code")).toString();
        const QString secret = obj.value(QStringLiteral("Secret")).toString();
        if (code.isEmpty() || secret.isEmpty()) {
            finishOp(QStringLiteral("duofin"), false, QStringLiteral("Invalid Quick Connect response."));
            return;
        }
        m_qcServerUrl = resolvedUrl;
        m_qcSecret = secret;
        m_qcInFlight = false;
        Q_EMIT jellyfinQuickConnectCode(code, resolvedUrl);
        Q_EMIT operationStatus(QStringLiteral("duofin"),
                               QStringLiteral("Enter Quick Connect code %1 in Jellyfin dashboard — waiting...").arg(code));
        m_qcPollTimer->start();
    });
}

void SuiteAccountManager::onQuickConnectPollTick() {
    if (m_qcSecret.isEmpty() || m_qcServerUrl.isEmpty() || m_qcInFlight)
        return;
    m_qcInFlight = true;
    const QString url = QStringLiteral("%1/QuickConnect/Connect?secret=%2")
                            .arg(m_qcServerUrl, QString::fromUtf8(QUrl::toPercentEncoding(m_qcSecret)));
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setRawHeader("Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        m_qcInFlight = false;
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        m_activeReply = nullptr;
        if (!okNet)
            return;
        const auto obj = QJsonDocument::fromJson(body).object();
        if (obj.value(QStringLiteral("Authenticated")).toBool(false)) {
            m_qcPollTimer->stop();
            completeFinQuickConnect();
        }
    });
}

void SuiteAccountManager::completeFinQuickConnect() {
    QJsonObject payload;
    payload.insert(QStringLiteral("Secret"), m_qcSecret);
    QNetworkRequest req{QUrl(m_qcServerUrl + QStringLiteral("/Users/AuthenticateWithQuickConnect"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("X-Emby-Authorization", jellyfinAuthHeader().toUtf8());
    req.setRawHeader("Accept", "application/json");

    const QString srv = m_qcServerUrl;
    m_qcSecret.clear();
    m_qcServerUrl.clear();

    auto *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, srv]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        reply->deleteLater();

        if (!okNet) {
            finishOp(QStringLiteral("duofin"), false, QStringLiteral("Quick Connect auth failed: %1").arg(err));
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const QString token = obj.value(QStringLiteral("AccessToken")).toString();
        const auto user = obj.value(QStringLiteral("User")).toObject();
        const QString uid = user.value(QStringLiteral("Id")).toString();
        const QString uname = user.value(QStringLiteral("Name")).toString();
        if (token.isEmpty() || uid.isEmpty()) {
            finishOp(QStringLiteral("duofin"), false, QStringLiteral("Missing Quick Connect token/user."));
            return;
        }
        AppCredentialDraft saved;
        saved.appId = QStringLiteral("duofin");
        saved.serverUrl = srv;
        saved.token = token;
        saved.userId = uid;
        saved.username = uname;
        saved.deviceId = ensureJellyfinDeviceId();
        QString saveErr;
        if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
            finishOp(QStringLiteral("duofin"), false, saveErr);
            return;
        }
        finishOp(QStringLiteral("duofin"), true,
                 QStringLiteral("Quick Connect paired & saved DuoFin for %1 @ %2").arg(uname, srv));
    });
}

void SuiteAccountManager::probeBooks(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr);
        return;
    }
    const QString cand = cands.at(idx);
    QNetworkRequest req{QUrl(cand + QStringLiteral("/ping"))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, firstErr]() {
        const QByteArray body = reply->readAll();
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        if (okNet && code == 200) {
            const auto doc = QJsonDocument::fromJson(body);
            const bool okPing = doc.isObject() && doc.object().value(QStringLiteral("success")).toBool(false);
            if (okPing) {
                QString resolved = finalUrl.toString();
                const QString suffix = QStringLiteral("/ping");
                if (resolved.endsWith(suffix, Qt::CaseInsensitive))
                    resolved.chop(suffix.size());
                resolved = stripTrailingSlashes(resolved);
                if (resolved.isEmpty())
                    resolved = cand;
                Q_EMIT operationStatus(draft.appId, QStringLiteral("Audiobookshelf reachable — signing in..."));
                authBooks(draft, resolved);
                return;
            }
        }
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, err) : firstErr;
        if (idx + 1 < cands.size()) {
            probeBooks(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::authBooks(const AppCredentialDraft &draft, const QString &resolvedUrl) {
    if (draft.username.trimmed().isEmpty()) {
        finishOp(draft.appId, false, QStringLiteral("Enter Audiobookshelf username."));
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("username"), draft.username.trimmed());
    payload.insert(QStringLiteral("password"), draft.secret);

    QNetworkRequest req{QUrl(resolvedUrl + QStringLiteral("/login"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, resolvedUrl]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyErrorText(reply, body);
        reply->deleteLater();

        if (!okNet) {
            finishOp(draft.appId, false, QStringLiteral("Audiobookshelf login failed: %1").arg(err));
            return;
        }
        const auto userObj = QJsonDocument::fromJson(body).object().value(QStringLiteral("user")).toObject();
        const QString tok = userObj.value(QStringLiteral("token")).toString();
        const QString uid = userObj.value(QStringLiteral("id")).toString();
        const QString uname = userObj.value(QStringLiteral("username")).toString(draft.username.trimmed());
        if (tok.isEmpty() || uid.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("Missing token in Audiobookshelf /login response."));
            return;
        }
        AppCredentialDraft saved = draft;
        saved.serverUrl = resolvedUrl;
        saved.token = tok;
        saved.userId = uid;
        saved.username = uname;
        QString saveErr;
        if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
            finishOp(draft.appId, false, saveErr);
            return;
        }
        finishOp(draft.appId, true, QStringLiteral("Verified & saved DuoBooks session for %1 @ %2").arg(uname, resolvedUrl));
    });
}

void SuiteAccountManager::probeManga(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr);
        return;
    }
    const bool opdsMode = (draft.mode.compare(QLatin1String("opds"), Qt::CaseInsensitive) == 0);
    const QString cand = cands.at(idx);
    const QString url = opdsMode ? cand : (cand + QStringLiteral("/api/Server/server-info"));
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", opdsMode ? "application/atom+xml, application/xml, */*" : "application/json, */*");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, opdsMode, firstErr]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        QString resolved = finalUrl.toString();
        const QString suffix = QStringLiteral("/api/Server/server-info");
        if (!opdsMode && resolved.endsWith(suffix, Qt::CaseInsensitive))
            resolved.chop(suffix.size());
        resolved = stripTrailingSlashes(resolved);
        if (resolved.isEmpty())
            resolved = cand;

        if (!opdsMode && ((code == 200 && QJsonDocument::fromJson(body).isObject()) || code == 401 || code == 403)) {
            Q_EMIT operationStatus(draft.appId, QStringLiteral("Kavita reachable — signing in..."));
            authMangaRest(draft, resolved);
            return;
        }
        if (opdsMode && netErr == QNetworkReply::NoError && body.contains("<feed")) {
            AppCredentialDraft saved = draft;
            saved.mode = QStringLiteral("opds");
            saved.serverUrl = resolved;
            QString saveErr;
            if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
                finishOp(draft.appId, false, saveErr);
                return;
            }
            finishOp(draft.appId, true, QStringLiteral("Verified & saved Kavita OPDS feed: %1").arg(resolved));
            return;
        }

        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, reason) : firstErr;
        if (idx + 1 < cands.size()) {
            probeManga(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::authMangaRest(const AppCredentialDraft &draft, const QString &resolvedUrl) {
    if (draft.username.trimmed().isEmpty()) {
        finishOp(draft.appId, false, QStringLiteral("Enter Kavita username."));
        return;
    }
    QJsonObject body;
    body.insert(QStringLiteral("username"), draft.username.trimmed());
    body.insert(QStringLiteral("password"), draft.secret);

    QNetworkRequest req{QUrl(resolvedUrl + QStringLiteral("/api/Account/login"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, resolvedUrl]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll();
        const QString err = replyErrorText(reply, raw);
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        reply->deleteLater();

        if (bad) {
            finishOp(draft.appId, false, QStringLiteral("Kavita login failed: %1").arg(err));
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(raw).object();
        const QString tok = obj.value(QStringLiteral("token")).toString();
        const QString key = obj.value(QStringLiteral("apiKey")).toString();
        const QString uname = obj.value(QStringLiteral("username")).toString(draft.username.trimmed());
        if (tok.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("Kavita login response missing token."));
            return;
        }
        AppCredentialDraft saved = draft;
        saved.mode = QStringLiteral("rest");
        saved.serverUrl = resolvedUrl;
        saved.username = uname;
        saved.token = tok;
        saved.apiKey = key;
        QString saveErr;
        if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
            finishOp(draft.appId, false, saveErr);
            return;
        }
        finishOp(draft.appId, true, QStringLiteral("Verified & saved DuoManga session for %1 @ %2").arg(uname, resolvedUrl));
    });
}

void SuiteAccountManager::probeRead(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr);
        return;
    }
    const QString cand = cands.at(idx);
    QNetworkRequest req{QUrl(cand + QStringLiteral("/opds"))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/atom+xml, application/xml, */*");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, firstErr]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        QString resolved = finalUrl.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
        if (resolved.endsWith(QLatin1String("/opds"), Qt::CaseInsensitive))
            resolved.chop(5);
        resolved = stripTrailingSlashes(resolved);
        if (resolved.isEmpty())
            resolved = cand;

        const bool looksAtom = (code == 200 && body.contains("<feed"));
        if (looksAtom || code == 401 || code == 403) {
            if (!draft.username.trimmed().isEmpty() || code == 401 || code == 403) {
                Q_EMIT operationStatus(draft.appId, QStringLiteral("Calibre-Web OPDS reachable — verifying credentials..."));
                authRead(draft, resolved);
                return;
            }
            AppCredentialDraft saved = draft;
            saved.serverUrl = resolved;
            QString saveErr;
            if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
                finishOp(draft.appId, false, saveErr);
                return;
            }
            finishOp(draft.appId, true, QStringLiteral("Verified & saved open Calibre-Web OPDS @ %1").arg(resolved));
            return;
        }
        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, reason) : firstErr;
        if (idx + 1 < cands.size()) {
            probeRead(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::authRead(const AppCredentialDraft &draft, const QString &resolvedUrl) {
    QNetworkRequest req{QUrl(resolvedUrl + QStringLiteral("/opds"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/atom+xml, application/xml, */*");
    if (!draft.username.trimmed().isEmpty()) {
        const QByteArray token = (draft.username.trimmed() + QLatin1Char(':') + draft.secret).toUtf8().toBase64();
        req.setRawHeader("Authorization", QByteArray("Basic ") + token);
    }

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, resolvedUrl]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        QString finalBase = finalUrl.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
        if (finalBase.endsWith(QLatin1String("/opds"), Qt::CaseInsensitive))
            finalBase.chop(5);
        finalBase = stripTrailingSlashes(finalBase);
        if (finalBase.isEmpty())
            finalBase = resolvedUrl;

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && body.contains("<feed")) {
            AppCredentialDraft saved = draft;
            saved.serverUrl = finalBase;
            QString saveErr;
            if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
                finishOp(draft.appId, false, saveErr);
                return;
            }
            const QString u = draft.username.trimmed().isEmpty() ? QStringLiteral("Guest") : draft.username.trimmed();
            finishOp(draft.appId, true, QStringLiteral("Verified & saved DuoRead account (%1) @ %2").arg(u, finalBase));
            return;
        }
        finishOp(draft.appId, false,
                 QStringLiteral("Calibre-Web auth failed: %1").arg(code > 0 ? QStringLiteral("HTTP %1").arg(code) : errStr));
    });
}

void SuiteAccountManager::probeTubePiped(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr);
        return;
    }
    const QString cand = cands.at(idx);
    const QString reg = draft.region.trimmed().isEmpty() ? QStringLiteral("US") : draft.region.trimmed().toUpper();
    QNetworkRequest req{QUrl(QStringLiteral("%1/trending?region=%2")
                                .arg(cand, QString::fromUtf8(QUrl::toPercentEncoding(reg))))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json, */*");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, reg, firstErr]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        const QJsonDocument pipedDoc = QJsonDocument::fromJson(body);
        const bool isPipedJson = pipedDoc.isArray() ||
                                 (pipedDoc.isObject() &&
                                  (pipedDoc.object().contains(QStringLiteral("items")) ||
                                   pipedDoc.object().contains(QStringLiteral("trending"))));
        if (err == QNetworkReply::NoError && code >= 200 && code < 300 && isPipedJson) {
            QString resolved = finalUrl.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
            if (resolved.endsWith(QLatin1String("/trending"), Qt::CaseInsensitive))
                resolved.chop(9);
            resolved = stripTrailingSlashes(resolved);
            if (resolved.isEmpty())
                resolved = cand;

            AppCredentialDraft saved = draft;
            saved.mode = QStringLiteral("piped");
            saved.apiFlavor = QStringLiteral("piped");
            saved.serverUrl = resolved;
            QString saveErr;
            if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
                finishOp(draft.appId, false, saveErr);
                return;
            }
            finishOp(draft.appId, true, QStringLiteral("Verified & saved Piped backend @ %1").arg(resolved));
            return;
        }
        // Fallback check for Invidious /api/v1/trending on same host
        if (code > 0) {
            QNetworkRequest invReq{QUrl(QStringLiteral("%1/api/v1/trending?region=%2")
                                           .arg(cand, QString::fromUtf8(QUrl::toPercentEncoding(reg))))};
            invReq.setTransferTimeout(kProbeTimeoutMs);
            invReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            invReq.setRawHeader("Accept", "application/json, */*");
            auto *invReply = m_nam->get(invReq);
            trackReply(invReply);
            connect(invReply, &QNetworkReply::finished, this, [this, invReply, draft, cands, idx, cand, firstErr, code, errStr]() {
                const int ic = invReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const auto ie = invReply->error();
                const QByteArray ib = invReply->readAll();
                const QUrl invFinal = invReply->url();
                invReply->deleteLater();
                const QJsonDocument invDoc = QJsonDocument::fromJson(ib);
                const bool isInvJson = invDoc.isArray() ||
                                       (invDoc.isObject() &&
                                        (invDoc.object().contains(QStringLiteral("items")) ||
                                         invDoc.object().contains(QStringLiteral("videos"))));
                if (ie == QNetworkReply::NoError && ic >= 200 && ic < 300 && isInvJson) {
                    QString resolved = invFinal.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
                    if (resolved.endsWith(QLatin1String("/api/v1/trending"), Qt::CaseInsensitive))
                        resolved.chop(16);
                    resolved = stripTrailingSlashes(resolved);
                    if (resolved.isEmpty())
                        resolved = cand;

                    AppCredentialDraft saved = draft;
                    saved.mode = QStringLiteral("piped");
                    saved.apiFlavor = QStringLiteral("invidious");
                    saved.serverUrl = resolved;
                    QString saveErr;
                    if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
                        finishOp(draft.appId, false, saveErr);
                        return;
                    }
                    finishOp(draft.appId, true, QStringLiteral("Verified & saved Invidious backend @ %1").arg(resolved));
                    return;
                }
                const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
                const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, reason) : firstErr;
                if (idx + 1 < cands.size()) {
                    probeTubePiped(draft, cands, idx + 1, primary);
                    return;
                }
                finishOp(draft.appId, false, primary);
            });
            return;
        }
        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, reason) : firstErr;
        if (idx + 1 < cands.size()) {
            probeTubePiped(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::probeSpot(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr);
        return;
    }
    const QString cand = cands.at(idx);
    QNetworkRequest req{QUrl(cand + QStringLiteral("/me"))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json");
    if (!draft.secret.trimmed().isEmpty())
        req.setRawHeader("Authorization", QByteArray("Bearer ") + draft.secret.trimmed().toUtf8());

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, firstErr]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        const bool looksSpot = QJsonDocument::fromJson(body).isObject();
        if ((code == 200 || code == 401 || code == 403) && looksSpot) {
            QString resolved = finalUrl.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
            if (resolved.endsWith(QLatin1String("/me"), Qt::CaseInsensitive))
                resolved.chop(3);
            resolved = stripTrailingSlashes(resolved);
            if (resolved.isEmpty())
                resolved = cand;

            if (draft.secret.trimmed().isEmpty()) {
                finishOp(draft.appId, false, QStringLiteral("Endpoint %1 reachable — enter Spotify OAuth Bearer token.").arg(resolved));
                return;
            }
            Q_EMIT operationStatus(draft.appId, QStringLiteral("Spotify endpoint reachable — verifying Bearer token..."));
            authSpot(draft, resolved);
            return;
        }
        const QString reason = (err == QNetworkReply::NoError) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, reason) : firstErr;
        if (idx + 1 < cands.size()) {
            probeSpot(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::authSpot(const AppCredentialDraft &draft, const QString &resolvedBaseUrl) {
    QNetworkRequest req{QUrl(resolvedBaseUrl + QStringLiteral("/me"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("Authorization", QByteArray("Bearer ") + draft.secret.trimmed().toUtf8());

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, resolvedBaseUrl]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const auto obj = QJsonDocument::fromJson(bytes).object();
            QString name = obj.value(QStringLiteral("display_name")).toString();
            if (name.isEmpty())
                name = obj.value(QStringLiteral("id")).toString(QStringLiteral("Spotify User"));
            AppCredentialDraft saved = draft;
            saved.serverUrl = resolvedBaseUrl;
            saved.token = draft.secret.trimmed();
            saved.username = name;
            QString saveErr;
            if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
                finishOp(draft.appId, false, saveErr);
                return;
            }
            finishOp(draft.appId, true, QStringLiteral("Verified & saved DuoSpot session for %1").arg(name));
            return;
        }
        finishOp(draft.appId, false,
                 QStringLiteral("Spotify token rejected: %1").arg(code > 0 ? QStringLiteral("HTTP %1").arg(code) : errStr));
    });
}

void SuiteAccountManager::probeGuac(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr) {
    if (idx < 0 || idx >= cands.size()) {
        finishOp(draft.appId, false, firstErr);
        return;
    }
    const QString cand = cands.at(idx); // Guaranteed trailing slash
    QNetworkRequest req{QUrl(cand + QStringLiteral("api/languages"))};
    req.setTransferTimeout(kProbeTimeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json");

    auto *reply = m_nam->get(req);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, cands, idx, cand, firstErr]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QString err = replyErrorText(reply, body);
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        if (code == 200 && QJsonDocument::fromJson(body).isObject()) {
            QString resolved = cand;
            const QString pathSuffix = QStringLiteral("api/languages");
            const QString finalStr = finalUrl.toString(QUrl::RemoveQuery | QUrl::RemoveFragment);
            if (finalStr.endsWith(pathSuffix, Qt::CaseInsensitive))
                resolved = finalStr.left(finalStr.size() - pathSuffix.size());
            if (!resolved.endsWith(QLatin1Char('/')))
                resolved.append(QLatin1Char('/'));

            Q_EMIT operationStatus(draft.appId, QStringLiteral("Guacamole reachable at %1 — verifying login...").arg(resolved));
            authGuac(draft, resolved);
            return;
        }

        const QString primary = firstErr.isEmpty() ? QStringLiteral("%1 (%2)").arg(cand, err) : firstErr;
        if (idx + 1 < cands.size()) {
            probeGuac(draft, cands, idx + 1, primary);
            return;
        }
        finishOp(draft.appId, false, primary);
    });
}

void SuiteAccountManager::authGuac(const AppCredentialDraft &draft, const QString &resolvedBaseUrl) {
    if (draft.username.trimmed().isEmpty()) {
        finishOp(draft.appId, false, QStringLiteral("Enter Guacamole username."));
        return;
    }
    QNetworkRequest req{QUrl(resolvedBaseUrl + QStringLiteral("api/tokens"))};
    req.setTransferTimeout(kAuthTimeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded; charset=utf-8"));
    req.setRawHeader("Accept", "application/json");

    const QByteArray form = QByteArray("username=") + QUrl::toPercentEncoding(draft.username.trimmed()) +
                            QByteArray("&password=") + QUrl::toPercentEncoding(draft.secret);

    auto *reply = m_nam->post(req, form);
    trackReply(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, draft, resolvedBaseUrl]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QString err = replyErrorText(reply, body);
        reply->deleteLater();

        if (code != 200) {
            finishOp(draft.appId, false, QStringLiteral("Guacamole login failed: %1").arg(err));
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const QString authTok = obj.value(QStringLiteral("authToken")).toString();
        const QString resolvedUser = obj.value(QStringLiteral("username")).toString(draft.username.trimmed());
        if (authTok.isEmpty()) {
            finishOp(draft.appId, false, QStringLiteral("Guacamole /api/tokens missing authToken."));
            return;
        }

        AppCredentialDraft saved = draft;
        saved.serverUrl = resolvedBaseUrl;
        saved.username = resolvedUser;
        QString saveErr;
        if (!SetupStore::saveAccountDraft(saved, &saveErr)) {
            finishOp(draft.appId, false, saveErr);
            return;
        }
        finishOp(draft.appId, true,
                 QStringLiteral("Verified & saved DuoGuac profile '%1' (%2)")
                     .arg(saved.profileName.trimmed().isEmpty() ? QStringLiteral("Home Guacamole") : saved.profileName.trimmed(),
                          resolvedUser));
    });
}

} // namespace duosetup
