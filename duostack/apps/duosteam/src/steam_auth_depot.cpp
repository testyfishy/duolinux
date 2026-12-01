#include "steam_auth_depot.h"
#include "duo_power.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QXmlStreamReader>

#include <algorithm>

namespace duosteam {

namespace {

QString sanitizeDirName(const QString &title, quint32 appId) {
    QString out;
    out.reserve(title.size());
    for (const QChar c : title) {
        if (c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_'))
            out.append(c);
    }
    out = out.trimmed().simplified();
    if (out.isEmpty())
        out = QStringLiteral("app_%1").arg(appId);
    return out;
}

CompatTier inferCompatTier(quint32 appId, const QString &title) {
    // Well-known lightweight 2D / indie / classic DX9-DX11 titles verified great on SM6125 Adreno 610.
    static const QSet<quint32> kVerifiedIds = {
        413150,  // Stardew Valley
        367520,  // Hollow Knight
        504230,  // Celeste
        1145360, // Hades
        1794680, // Vampire Survivors
        646570,  // Slay the Spire
        2379780, // Balatro
        391540,  // Undertale
        105600,  // Terraria
        588650,  // Dead Cells
        250900,  // Binding of Isaac: Rebirth
        268910,  // Cuphead
        220,     // Half-Life 2
        400,     // Portal
        620,     // Portal 2
    };
    if (kVerifiedIds.contains(appId))
        return CompatTier::Verified;
    const QString low = title.toLower();
    if (low.contains(QLatin1String("pixel")) || low.contains(QLatin1String("indie")) ||
        low.contains(QLatin1String("retro")) || low.contains(QLatin1String("classic")))
        return CompatTier::Verified;
    return CompatTier::Playable;
}

} // namespace

SteamAuthDepotManager::SteamAuthDepotManager(SteamLibrary *lib, QObject *parent)
    : QObject(parent),
      m_lib(lib),
      m_nam(new QNetworkAccessManager(this)) {}

SteamAuthDepotManager::~SteamAuthDepotManager() {
    if (m_authProc) {
        m_authProc->kill();
        m_authProc->waitForFinished(800);
    }
    if (m_dlProc) {
        m_dlProc->kill();
        m_dlProc->waitForFinished(800);
    }
    duoshared::syncDownloadKeepAwakePid(false);
}

QString SteamAuthDepotManager::resolveDepotDownloaderBinary() const {
    const QString configured = m_lib ? m_lib->config().depotDownloaderCmd.trimmed() : QString();
    if (!configured.isEmpty()) {
        if (QFileInfo::exists(configured))
            return configured;
        const QString found = QStandardPaths::findExecutable(configured);
        if (!found.isEmpty())
            return found;
        return configured;
    }

    static const QStringList kCandidates = {
        QStringLiteral("/usr/local/bin/DepotDownloader"),
        QStringLiteral("/usr/local/bin/depotdownloader"),
        QStringLiteral("/opt/duosteam/DepotDownloader/DepotDownloader"),
        QStringLiteral("/usr/local/bin/steamcmd"),
        QStringLiteral("/usr/games/steamcmd"),
    };
    for (const QString &c : kCandidates) {
        if (QFileInfo::exists(c))
            return c;
    }
    for (const QString &name : {QStringLiteral("DepotDownloader"), QStringLiteral("depotdownloader"), QStringLiteral("steamcmd")}) {
        const QString found = QStandardPaths::findExecutable(name);
        if (!found.isEmpty())
            return found;
    }
    return {};
}

bool SteamAuthDepotManager::isDepotDownloaderAvailable() const {
    const QString bin = resolveDepotDownloaderBinary();
    return !bin.isEmpty() && QFileInfo::exists(bin);
}

bool SteamAuthDepotManager::isSteamCmdBinary(const QString &bin) const {
    return QFileInfo(bin).fileName().contains(QLatin1String("steamcmd"), Qt::CaseInsensitive);
}

QStringList SteamAuthDepotManager::buildAuthProbeArgs(bool qrMode,
                                                      const QString &username,
                                                      const QString &password,
                                                      const QString &guardCode) const {
    const QString bin = resolveDepotDownloaderBinary();
    if (isSteamCmdBinary(bin)) {
        QStringList args;
        args << QStringLiteral("+login") << username;
        if (!password.isEmpty())
            args << password;
        if (!guardCode.isEmpty())
            args << guardCode;
        args << QStringLiteral("+quit");
        return args;
    }

    // Native ARM64 DepotDownloader CLI contract (supports -qr, -username, -password, -remember-password)
    QStringList args;
    if (qrMode) {
        args << QStringLiteral("-qr") << QStringLiteral("-remember-password");
        if (!username.isEmpty())
            args << QStringLiteral("-username") << username;
    } else {
        args << QStringLiteral("-username") << username;
        if (!password.isEmpty())
            args << QStringLiteral("-password") << password;
        args << QStringLiteral("-remember-password");
    }
    if (!guardCode.isEmpty())
        args << QStringLiteral("-twofactor") << guardCode;
    args << QStringLiteral("-auth-only");
    return args;
}

QStringList SteamAuthDepotManager::buildDownloaderArgs(const DepotDownloadItem &item) const {
    const QString bin = resolveDepotDownloaderBinary();
    const SteamAccountState acc = m_lib ? m_lib->account() : SteamAccountState{};

    if (isSteamCmdBinary(bin)) {
        QStringList args;
        args << QStringLiteral("+@sSteamCmdForcePlatformType") << QStringLiteral("windows")
             << QStringLiteral("+force_install_dir") << item.targetDir;
        if (!acc.username.isEmpty()) {
            args << QStringLiteral("+login") << acc.username;
            if (!m_sessionPassword.isEmpty())
                args << m_sessionPassword;
        } else {
            args << QStringLiteral("+login") << QStringLiteral("anonymous");
        }
        args << QStringLiteral("+app_update") << QString::number(item.appId) << QStringLiteral("validate")
             << QStringLiteral("+quit");
        return args;
    }

    // Native ARM64 DepotDownloader (fast, zero-Electron, low-RAM)
    QStringList args;
    args << QStringLiteral("-app") << QString::number(item.appId)
         << QStringLiteral("-os") << QStringLiteral("windows")
         << QStringLiteral("-osarch") << QStringLiteral("64")
         << QStringLiteral("-dir") << item.targetDir
         << QStringLiteral("-max-downloads") << QStringLiteral("4");
    if (!acc.username.isEmpty()) {
        args << QStringLiteral("-username") << acc.username
             << QStringLiteral("-remember-password");
        if (!m_sessionPassword.isEmpty())
            args << QStringLiteral("-password") << m_sessionPassword;
    }
    return args;
}

void SteamAuthDepotManager::signInWithCredentials(const QString &username,
                                                  const QString &password,
                                                  const QString &guardCode,
                                                  const QString &steamId64,
                                                  const QString &webApiKey) {
    if (!m_lib)
        return;

    SteamAccountState acc = m_lib->account();
    acc.username = username.trimmed();
    if (!steamId64.trimmed().isEmpty())
        acc.steamId64 = steamId64.trimmed();
    if (!webApiKey.trimmed().isEmpty())
        acc.webApiKey = webApiKey.trimmed();
    if (!password.isEmpty())
        m_sessionPassword = password;

    // Fast path: Steam WebAPI / SteamID64 library sign-in (works immediately with zero CLI blocking)
    if (!acc.steamId64.isEmpty() && (!acc.webApiKey.isEmpty() || password.isEmpty())) {
        acc.authenticated = true;
        acc.personaName = acc.username.isEmpty() ? acc.steamId64 : acc.username;
        acc.authMethod = acc.webApiKey.isEmpty() ? QStringLiteral("community") : QStringLiteral("webapi");
        m_lib->setAccount(acc);
        Q_EMIT authStatusChanged(true, QStringLiteral("Signed in as %1").arg(acc.personaName));
        syncOwnedLibrary();
        return;
    }

    if (acc.username.isEmpty()) {
        Q_EMIT authStatusChanged(false, QStringLiteral("Enter a Steam username or SteamID64."));
        return;
    }

    // If a headless downloader binary is present, authenticate through it (handles 2FA prompts cleanly!)
    const QString bin = resolveDepotDownloaderBinary();
    if (bin.isEmpty() || !QFileInfo::exists(bin)) {
        // Store credentials for WebAPI sync if downloader isn't installed yet
        acc.authenticated = !acc.steamId64.isEmpty();
        acc.personaName = acc.username;
        acc.authMethod = QStringLiteral("credentials");
        m_lib->setAccount(acc);
        Q_EMIT authStatusChanged(acc.authenticated,
                                 QStringLiteral("DepotDownloader not found — enter SteamID64 + WebAPI Key to sync library."));
        return;
    }

    if (m_authProc) {
        m_authProc->kill();
        m_authProc->deleteLater();
    }

    m_pendingGuardUsername = acc.username;
    m_lib->setAccount(acc);

    auto *proc = new QProcess(this);
    m_authProc = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);

    QPointer<SteamAuthDepotManager> self(this);
    connect(proc, &QProcess::readyReadStandardOutput, this, [self, proc]() {
        if (!self)
            return;
        const QString text = QString::fromUtf8(proc->readAllStandardOutput());
        const QStringList lines = text.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &rawLine : lines) {
            const QString line = rawLine.trimmed();
            if (line.contains(QLatin1String("STEAM_GUARD_REQUIRED"), Qt::CaseInsensitive) ||
                line.contains(QLatin1String("2-factor"), Qt::CaseInsensitive) ||
                line.contains(QLatin1String("two-factor"), Qt::CaseInsensitive) ||
                line.contains(QLatin1String("auth code"), Qt::CaseInsensitive) ||
                line.contains(QLatin1String("Steam Guard"), Qt::CaseInsensitive)) {
                Q_EMIT self->steamGuardPrompted(line, false, {});
            } else if (line.contains(QLatin1String("https://s.team/q/"), Qt::CaseInsensitive) ||
                       line.contains(QLatin1String("QR_AUTH_URL="), Qt::CaseInsensitive)) {
                QString url = line;
                const int idx = line.indexOf(QLatin1String("http"));
                if (idx >= 0)
                    url = line.mid(idx).trimmed();
                Q_EMIT self->steamGuardPrompted(QStringLiteral("Scan QR with Steam Mobile App"), true, url);
            } else if (line.startsWith(QLatin1String("STEAMID64="))) {
                SteamAccountState a = self->m_lib->account();
                a.steamId64 = line.mid(10).trimmed();
                self->m_lib->setAccount(a);
            }
        }
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [self, proc](int exitCode, QProcess::ExitStatus status) {
                proc->deleteLater();
                if (!self || !self->m_lib)
                    return;
                SteamAccountState a = self->m_lib->account();
                if (status == QProcess::NormalExit && exitCode == 0) {
                    a.authenticated = true;
                    a.personaName = a.username.isEmpty() ? a.steamId64 : a.username;
                    a.authMethod = QStringLiteral("2fa");
                    self->m_lib->setAccount(a);
                    Q_EMIT self->authStatusChanged(true, QStringLiteral("Steam Guard verified: %1").arg(a.personaName));
                    if (!a.steamId64.isEmpty())
                        self->syncOwnedLibrary();
                } else {
                    Q_EMIT self->authStatusChanged(false,
                                                   QStringLiteral("Steam auth exited with code %1 (check credentials / 2FA code).").arg(exitCode));
                }
            });

    Q_EMIT authStatusChanged(false, QStringLiteral("Authenticating %1 with Steam...").arg(acc.username));
    proc->start(bin, buildAuthProbeArgs(false, acc.username, password, guardCode));
}

void SteamAuthDepotManager::signInWithQr(const QString &usernameHint) {
    const QString bin = resolveDepotDownloaderBinary();
    if (bin.isEmpty() || !QFileInfo::exists(bin)) {
        Q_EMIT authStatusChanged(false, QStringLiteral("Headless DepotDownloader not installed — cannot start QR auth."));
        return;
    }

    if (m_authProc) {
        m_authProc->kill();
        m_authProc->deleteLater();
    }

    auto *proc = new QProcess(this);
    m_authProc = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);

    QPointer<SteamAuthDepotManager> self(this);
    connect(proc, &QProcess::readyReadStandardOutput, this, [self, proc]() {
        if (!self)
            return;
        const QString text = QString::fromUtf8(proc->readAllStandardOutput());
        for (const QString &rawLine : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
            const QString line = rawLine.trimmed();
            if (line.contains(QLatin1String("https://s.team/q/"), Qt::CaseInsensitive) ||
                line.contains(QLatin1String("QR_AUTH_URL="), Qt::CaseInsensitive)) {
                const int idx = line.indexOf(QLatin1String("http"));
                const QString qrUrl = (idx >= 0) ? line.mid(idx).trimmed() : line;
                Q_EMIT self->steamGuardPrompted(QStringLiteral("Approve QR login in Steam Mobile App"), true, qrUrl);
            } else if (line.startsWith(QLatin1String("STEAMID64="))) {
                SteamAccountState a = self->m_lib->account();
                a.steamId64 = line.mid(10).trimmed();
                self->m_lib->setAccount(a);
            }
        }
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [self, proc, usernameHint](int exitCode, QProcess::ExitStatus status) {
                proc->deleteLater();
                if (!self || !self->m_lib)
                    return;
                if (status == QProcess::NormalExit && exitCode == 0) {
                    SteamAccountState a = self->m_lib->account();
                    a.authenticated = true;
                    if (a.username.isEmpty() && !usernameHint.isEmpty())
                        a.username = usernameHint;
                    a.personaName = a.username.isEmpty() ? QStringLiteral("Steam QR User") : a.username;
                    a.authMethod = QStringLiteral("qr");
                    self->m_lib->setAccount(a);
                    Q_EMIT self->authStatusChanged(true, QStringLiteral("QR Login Approved: %1").arg(a.personaName));
                    if (!a.steamId64.isEmpty())
                        self->syncOwnedLibrary();
                } else {
                    Q_EMIT self->authStatusChanged(false, QStringLiteral("QR login expired or cancelled (exit %1).").arg(exitCode));
                }
            });

    Q_EMIT authStatusChanged(false, QStringLiteral("Starting Steam Mobile QR session..."));
    proc->start(bin, buildAuthProbeArgs(true, usernameHint, {}, {}));
}

void SteamAuthDepotManager::submitSteamGuardCode(const QString &code) {
    const QString trimmed = code.trimmed();
    if (trimmed.isEmpty())
        return;

    if (m_authProc && m_authProc->state() == QProcess::Running) {
        m_authProc->write((trimmed + QStringLiteral("\n")).toUtf8());
        Q_EMIT authStatusChanged(false, QStringLiteral("Submitted Steam Guard code..."));
        return;
    }

    const SteamAccountState acc = m_lib ? m_lib->account() : SteamAccountState{};
    signInWithCredentials(acc.username.isEmpty() ? m_pendingGuardUsername : acc.username,
                          m_sessionPassword, trimmed, acc.steamId64, acc.webApiKey);
}

void SteamAuthDepotManager::signOut() {
    m_sessionPassword.clear();
    if (m_authProc) {
        m_authProc->kill();
        m_authProc->deleteLater();
    }
    if (m_lib) {
        SteamAccountState empty;
        m_lib->setAccount(empty);
    }
    Q_EMIT authStatusChanged(false, QStringLiteral("Signed out of Steam."));
}

void SteamAuthDepotManager::syncOwnedLibrary() {
    if (!m_lib)
        return;
    const SteamAccountState acc = m_lib->account();
    if (acc.steamId64.trimmed().isEmpty()) {
        Q_EMIT librarySyncFinished(false, 0, QStringLiteral("Set SteamID64 in Account tab to sync Steam library."));
        return;
    }

    const DuoSteamConfig cfg = m_lib->config();
    if (acc.webApiKey.trimmed().isEmpty()) {
        fetchSteamCommunityLibraryXml(acc.steamId64.trimmed());
        return;
    }

    QUrl url(cfg.steamApiBaseUrl + QStringLiteral("/IPlayerService/GetOwnedGames/v1/"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("key"), acc.webApiKey.trimmed());
    q.addQueryItem(QStringLiteral("steamid"), acc.steamId64.trimmed());
    q.addQueryItem(QStringLiteral("include_appinfo"), QStringLiteral("1"));
    q.addQueryItem(QStringLiteral("include_played_free_games"), QStringLiteral("1"));
    q.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "DuoSteam/1.0");

    QNetworkReply *reply = m_nam->get(req);
    QPointer<SteamAuthDepotManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, acc]() {
        const QByteArray payload = (reply->error() == QNetworkReply::NoError) ? reply->readAll() : QByteArray();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (!self || !self->m_lib)
            return;

        if (payload.isEmpty()) {
            // Fallback to public Steam Community XML profile if WebAPI fails
            self->fetchSteamCommunityLibraryXml(acc.steamId64.trimmed());
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(payload);
        const QJsonObject resp = doc.object().value(QStringLiteral("response")).toObject();
        const QJsonArray arr = resp.value(QStringLiteral("games")).toArray();
        const QString cdnBase = self->m_lib->config().steamCdnBaseUrl;

        QVector<SteamGameEntry> parsed;
        parsed.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const quint32 appId = static_cast<quint32>(o.value(QStringLiteral("appid")).toVariant().toULongLong());
            const QString name = o.value(QStringLiteral("name")).toString().trimmed();
            if (appId == 0 || name.isEmpty())
                continue;

            SteamGameEntry g;
            g.id = QStringLiteral("steam_%1").arg(appId);
            g.appId = appId;
            g.title = name;
            g.playtimeMinutes = o.value(QStringLiteral("playtime_forever")).toVariant().toLongLong();
            g.lastPlayedEpoch = o.value(QStringLiteral("rtime_last_played")).toVariant().toLongLong();
            g.compatTier = inferCompatTier(appId, name);
            g.compatNotes = QStringLiteral("Steam AppID %1").arg(appId);
            g.boxArtUrl = QStringLiteral("%1/%2/library_600x900.jpg").arg(cdnBase).arg(appId);
            g.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(cdnBase).arg(appId);
            parsed.append(g);
        }

        if (parsed.isEmpty() && !errStr.isEmpty()) {
            Q_EMIT self->librarySyncFinished(false, 0, QStringLiteral("Steam API returned 0 games (%1)").arg(errStr));
            return;
        }
        self->finishLibrarySync(parsed, QStringLiteral("Steam WebAPI"));
    });
}

void SteamAuthDepotManager::fetchSteamCommunityLibraryXml(const QString &steamId64) {
    if (!m_lib)
        return;
    const DuoSteamConfig cfg = m_lib->config();
    QUrl url(QStringLiteral("%1/profiles/%2/games?tab=all&xml=1").arg(cfg.steamCommunityBaseUrl, steamId64));
    QNetworkRequest req(url);
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);

    QNetworkReply *reply = m_nam->get(req);
    QPointer<SteamAuthDepotManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply]() {
        const QByteArray body = (reply->error() == QNetworkReply::NoError) ? reply->readAll() : QByteArray();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (!self || !self->m_lib)
            return;
        if (body.isEmpty()) {
            Q_EMIT self->librarySyncFinished(false, 0, QStringLiteral("Steam sync failed: %1").arg(errStr));
            return;
        }

        QVector<SteamGameEntry> parsed;
        const QString cdnBase = self->m_lib->config().steamCdnBaseUrl;
        QXmlStreamReader xml(body);
        SteamGameEntry current;
        bool inGame = false;
        while (!xml.atEnd()) {
            const auto token = xml.readNext();
            if (token == QXmlStreamReader::StartElement) {
                if (xml.name() == QLatin1String("game")) {
                    current = SteamGameEntry{};
                    inGame = true;
                } else if (inGame) {
                    if (xml.name() == QLatin1String("appID")) {
                        current.appId = xml.readElementText().trimmed().toUInt();
                    } else if (xml.name() == QLatin1String("name")) {
                        current.title = xml.readElementText().trimmed();
                    } else if (xml.name() == QLatin1String("hoursOnRecord")) {
                        const double hrs = xml.readElementText().trimmed().remove(QLatin1Char(',')).toDouble();
                        current.playtimeMinutes = static_cast<qint64>(hrs * 60.0);
                    }
                }
            } else if (token == QXmlStreamReader::EndElement && xml.name() == QLatin1String("game")) {
                inGame = false;
                if (current.appId > 0 && !current.title.isEmpty()) {
                    current.id = QStringLiteral("steam_%1").arg(current.appId);
                    current.compatTier = inferCompatTier(current.appId, current.title);
                    current.compatNotes = QStringLiteral("Steam AppID %1").arg(current.appId);
                    current.boxArtUrl = QStringLiteral("%1/%2/library_600x900.jpg").arg(cdnBase).arg(current.appId);
                    current.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(cdnBase).arg(current.appId);
                    parsed.append(current);
                }
            }
        }
        self->finishLibrarySync(parsed, QStringLiteral("Steam Community"));
    });
}

void SteamAuthDepotManager::finishLibrarySync(const QVector<SteamGameEntry> &parsedGames, const QString &sourceLabel) {
    if (!m_lib)
        return;
    m_lib->upsertGamesBulk(parsedGames);
    SteamAccountState acc = m_lib->account();
    acc.lastSyncEpoch = QDateTime::currentSecsSinceEpoch();
    m_lib->setAccount(acc);
    Q_EMIT librarySyncFinished(true, static_cast<int>(parsedGames.size()),
                               QStringLiteral("Synced %1 games via %2").arg(parsedGames.size()).arg(sourceLabel));
}

QString SteamAuthDepotManager::enqueueDownload(quint32 appId, const QString &title, const QString &customTargetDir) {
    if (appId == 0 || !m_lib)
        return {};

    for (const auto &existing : m_queue) {
        if (existing.appId == appId &&
            (existing.status == QLatin1String("queued") ||
             existing.status == QLatin1String("downloading") ||
             existing.status == QLatin1String("paused"))) {
            return existing.jobId;
        }
    }

    DepotDownloadItem item;
    item.jobId = QStringLiteral("dl_%1_%2").arg(appId).arg(QDateTime::currentMSecsSinceEpoch());
    item.appId = appId;
    item.title = title.isEmpty() ? QStringLiteral("Steam App %1").arg(appId) : title;
    item.targetDir = customTargetDir.trimmed().isEmpty()
                         ? (m_lib->config().libraryInstallRoot + QLatin1Char('/') + sanitizeDirName(item.title, appId))
                         : customTargetDir.trimmed();
    item.status = QStringLiteral("queued");
    m_queue.append(item);
    Q_EMIT queueChanged();

    startNextQueuedDownload();
    updateKeepAwakeState();
    return item.jobId;
}

bool SteamAuthDepotManager::pauseDownload(const QString &jobId) {
    const int idx = indexOfJob(jobId);
    if (idx < 0)
        return false;

    if (m_queue[idx].status == QLatin1String("downloading") && m_activeJobId == jobId) {
        stopActiveDownloadProcess(QStringLiteral("paused"));
        startNextQueuedDownload();
        updateKeepAwakeState();
        return true;
    }
    if (m_queue[idx].status == QLatin1String("queued")) {
        m_queue[idx].status = QStringLiteral("paused");
        Q_EMIT queueChanged();
        updateKeepAwakeState();
        return true;
    }
    return false;
}

bool SteamAuthDepotManager::resumeDownload(const QString &jobId) {
    const int idx = indexOfJob(jobId);
    if (idx < 0)
        return false;
    if (m_queue[idx].status != QLatin1String("paused") && m_queue[idx].status != QLatin1String("failed"))
        return false;

    m_queue[idx].status = QStringLiteral("queued");
    m_queue[idx].errorMsg.clear();
    Q_EMIT queueChanged();
    startNextQueuedDownload();
    updateKeepAwakeState();
    return true;
}

bool SteamAuthDepotManager::cancelDownload(const QString &jobId) {
    const int idx = indexOfJob(jobId);
    if (idx < 0)
        return false;

    if (m_activeJobId == jobId && m_dlProc) {
        stopActiveDownloadProcess(QStringLiteral("cancelled"));
        startNextQueuedDownload();
    } else {
        m_queue[idx].status = QStringLiteral("cancelled");
        m_queue[idx].speedMBps = 0.0;
        Q_EMIT queueChanged();
    }
    updateKeepAwakeState();
    return true;
}

void SteamAuthDepotManager::clearFinishedDownloads() {
    QVector<DepotDownloadItem> kept;
    for (const auto &it : m_queue) {
        if (it.status == QLatin1String("queued") ||
            it.status == QLatin1String("downloading") ||
            it.status == QLatin1String("paused")) {
            kept.append(it);
        }
    }
    m_queue = kept;
    Q_EMIT queueChanged();
    updateKeepAwakeState();
}

bool SteamAuthDepotManager::hasActiveDownload() const {
    for (const auto &it : m_queue) {
        if (it.status == QLatin1String("downloading") || it.status == QLatin1String("queued"))
            return true;
    }
    return false;
}

int SteamAuthDepotManager::indexOfJob(const QString &jobId) const {
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].jobId == jobId)
            return i;
    }
    return -1;
}

int SteamAuthDepotManager::indexOfActiveJob() const {
    return m_activeJobId.isEmpty() ? -1 : indexOfJob(m_activeJobId);
}

void SteamAuthDepotManager::updateKeepAwakeState() {
    const bool active = hasActiveDownload();
    if (active != m_keepAwakeActive) {
        m_keepAwakeActive = active;
        duoshared::syncDownloadKeepAwakePid(active);
        Q_EMIT keepAwakeStateChanged(active);
    }
}

void SteamAuthDepotManager::stopActiveDownloadProcess(const QString &newStatus) {
    const int idx = indexOfActiveJob();
    if (m_dlProc) {
        QProcess *proc = m_dlProc;
        m_dlProc = nullptr;
        proc->disconnect(this);
        proc->terminate();
        if (!proc->waitForFinished(1200))
            proc->kill();
        proc->deleteLater();
    }
    m_activeJobId.clear();
    if (idx >= 0) {
        m_queue[idx].status = newStatus;
        m_queue[idx].speedMBps = 0.0;
    }
    Q_EMIT queueChanged();
}

void SteamAuthDepotManager::startNextQueuedDownload() {
    if (m_dlProc && m_dlProc->state() != QProcess::NotRunning)
        return;

    int nextIdx = -1;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].status == QLatin1String("queued")) {
            nextIdx = i;
            break;
        }
    }
    if (nextIdx < 0) {
        m_activeJobId.clear();
        updateKeepAwakeState();
        return;
    }

    const QString bin = resolveDepotDownloaderBinary();
    if (bin.isEmpty() || !QFileInfo::exists(bin)) {
        m_queue[nextIdx].status = QStringLiteral("failed");
        m_queue[nextIdx].errorMsg = QStringLiteral("Headless depot downloader binary not found.");
        const quint32 appId = m_queue[nextIdx].appId;
        const QString err = m_queue[nextIdx].errorMsg;
        Q_EMIT queueChanged();
        Q_EMIT downloadFailed(appId, err);
        updateKeepAwakeState();
        return;
    }

    QDir().mkpath(m_queue[nextIdx].targetDir);
    m_queue[nextIdx].status = QStringLiteral("downloading");
    m_queue[nextIdx].errorMsg.clear();
    m_activeJobId = m_queue[nextIdx].jobId;
    m_lastSpeedSampleMs = QDateTime::currentMSecsSinceEpoch();
    m_lastSampleBytes = m_queue[nextIdx].downloadedBytes;
    Q_EMIT queueChanged();
    updateKeepAwakeState();

    auto *proc = new QProcess(this);
    m_dlProc = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);

    const QString jobId = m_activeJobId;
    QPointer<SteamAuthDepotManager> self(this);
    connect(proc, &QProcess::readyReadStandardOutput, this, [self, proc]() {
        if (!self)
            return;
        const QString chunk = QString::fromUtf8(proc->readAllStandardOutput());
        const QStringList lines = chunk.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
        for (const QString &line : lines)
            self->parseDownloaderOutputLine(line.trimmed());
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [self, proc, jobId](int exitCode, QProcess::ExitStatus status) {
                proc->deleteLater();
                if (!self)
                    return;
                if (self->m_dlProc == proc)
                    self->m_dlProc = nullptr;
                if (self->m_activeJobId == jobId)
                    self->m_activeJobId.clear();

                const int idx = self->indexOfJob(jobId);
                if (idx >= 0 && self->m_queue[idx].status == QLatin1String("downloading")) {
                    if (status == QProcess::NormalExit && exitCode == 0) {
                        self->m_queue[idx].status = QStringLiteral("completed");
                        self->m_queue[idx].progressPct = 100.0;
                        self->m_queue[idx].speedMBps = 0.0;
                        const QString targetDir = self->m_queue[idx].targetDir;
                        const quint32 appId = self->m_queue[idx].appId;
                        const QString exePath = SteamLibrary::detectMainExecutable(targetDir);
                        const qint64 sz = SteamLibrary::computeDirectorySizeBytes(targetDir);
                        if (self->m_lib)
                            self->m_lib->markGameInstalled(appId, targetDir, exePath, sz);
                        Q_EMIT self->queueChanged();
                        Q_EMIT self->downloadCompleted(appId, targetDir, exePath);
                    } else {
                        self->m_queue[idx].status = QStringLiteral("failed");
                        self->m_queue[idx].speedMBps = 0.0;
                        if (self->m_queue[idx].errorMsg.isEmpty())
                            self->m_queue[idx].errorMsg = QStringLiteral("Downloader exited with code %1").arg(exitCode);
                        const quint32 appId = self->m_queue[idx].appId;
                        const QString err = self->m_queue[idx].errorMsg;
                        Q_EMIT self->queueChanged();
                        Q_EMIT self->downloadFailed(appId, err);
                    }
                }
                self->startNextQueuedDownload();
                self->updateKeepAwakeState();
            });

    // Pin background depot downloads to Cortex-A53 little cores (0-3) so A73 big cores stay free for UI/games!
    const QString tasksetBin = QStandardPaths::findExecutable(QStringLiteral("taskset"));
    const QStringList dlArgs = buildDownloaderArgs(m_queue[nextIdx]);
    if (!tasksetBin.isEmpty() && QFileInfo::exists(QStringLiteral("/sys/devices/system/cpu/cpu4"))) {
        QStringList wrappedArgs;
        wrappedArgs << QStringLiteral("-c") << QStringLiteral("0-3") << bin;
        wrappedArgs.append(dlArgs);
        proc->start(tasksetBin, wrappedArgs);
    } else {
        proc->start(bin, dlArgs);
    }
}

void SteamAuthDepotManager::parseDownloaderOutputLine(const QString &line) {
    const int idx = indexOfActiveJob();
    if (idx < 0 || line.isEmpty())
        return;

    // Match DepotDownloader "42.50% ..." or steamcmd "progress: 42.50 (1234 / 5678)"
    static const QRegularExpression pctRe(QStringLiteral(R"((\d{1,3}(?:\.\d{1,2})?)\s*%)"));
    static const QRegularExpression speedRe(QStringLiteral(R"((\d+(?:\.\d+)?)\s*(MB/s|MiB/s|KB/s|KiB/s))"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bytesRe(QStringLiteral(R"(\((\d+)\s*/\s*(\d+)\))"));

    bool changed = false;
    const auto pctMatch = pctRe.match(line);
    if (pctMatch.hasMatch()) {
        const double pct = std::clamp(pctMatch.captured(1).toDouble(), 0.0, 100.0);
        m_queue[idx].progressPct = pct;
        changed = true;
    }

    const auto speedMatch = speedRe.match(line);
    if (speedMatch.hasMatch()) {
        double val = speedMatch.captured(1).toDouble();
        const QString unit = speedMatch.captured(2).toLower();
        if (unit.startsWith(QLatin1Char('k')))
            val /= 1024.0;
        m_queue[idx].speedMBps = val;
        changed = true;
    }

    const auto bytesMatch = bytesRe.match(line);
    if (bytesMatch.hasMatch()) {
        const qint64 doneB = bytesMatch.captured(1).toLongLong();
        const qint64 totB = bytesMatch.captured(2).toLongLong();
        m_queue[idx].downloadedBytes = doneB;
        m_queue[idx].totalBytes = totB;
        if (totB > 0 && !pctMatch.hasMatch())
            m_queue[idx].progressPct = std::clamp(100.0 * static_cast<double>(doneB) / static_cast<double>(totB), 0.0, 100.0);
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - m_lastSpeedSampleMs >= 250 && !speedMatch.hasMatch()) {
            const double dtSec = static_cast<double>(nowMs - m_lastSpeedSampleMs) / 1000.0;
            const qint64 dBytes = std::max<qint64>(0, doneB - m_lastSampleBytes);
            m_queue[idx].speedMBps = (static_cast<double>(dBytes) / (1024.0 * 1024.0)) / std::max(0.05, dtSec);
            m_lastSpeedSampleMs = nowMs;
            m_lastSampleBytes = doneB;
        }
        changed = true;
    }

    if (line.contains(QLatin1String("STEAM_GUARD_REQUIRED"), Qt::CaseInsensitive) ||
        line.contains(QLatin1String("2-factor"), Qt::CaseInsensitive)) {
        Q_EMIT steamGuardPrompted(line, false, {});
    }

    if (changed)
        Q_EMIT queueChanged();
}

} // namespace duosteam
