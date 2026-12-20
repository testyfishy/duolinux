#include "steam_cloud_manager.h"
#include "save_snapshotter.h"
#include "steam_auth_depot.h"
#include "steam_cm_socket.h"
#include "steam_library.h"
#include "steam_pb_wire.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <cstdio>

#if defined(__linux__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace duosteam {

namespace {

using namespace duosteam::pb;

constexpr qint64 kUfsCacheTtlMs = 7LL * 24 * 3600 * 1000; // 7 days
constexpr qint32 kSteamOsTypeLinux = -203;
constexpr qint32 kSteamDeviceTypeHandheld = 528;

bool isAuthFailureEResult(int eResult) {
    return eResult == 5 || eResult == 15 || eResult == 27;
}

bool isQuotaExceededEResult(int eResult) {
    return eResult == 25 || eResult == 54;
}

bool looksLikeCompressedPayload(const QByteArray &data) {
    if (data.size() >= 4 && data.at(0) == 'P' && data.at(1) == 'K' && data.at(2) == 0x03 && data.at(3) == 0x04)
        return true;
    if (data.size() >= 2 &&
        static_cast<unsigned char>(data.at(0)) == 0x1Fu &&
        static_cast<unsigned char>(data.at(1)) == 0x8Bu) {
        return true;
    }
    if (data.size() >= 2 && static_cast<unsigned char>(data.at(0)) == 0x78u) {
        const unsigned int hdr =
            (static_cast<unsigned int>(static_cast<unsigned char>(data.at(0))) << 8) |
            static_cast<unsigned int>(static_cast<unsigned char>(data.at(1)));
        if ((hdr % 31u) == 0u)
            return true;
    }
    return false;
}

QByteArray httpVerbFromSteamMethod(int method) {
    switch (method) {
    case 1: return QByteArrayLiteral("GET");
    case 2: return QByteArrayLiteral("HEAD");
    case 3: return QByteArrayLiteral("POST");
    case 4: return QByteArrayLiteral("PUT");
    case 5: return QByteArrayLiteral("DELETE");
    case 6: return QByteArrayLiteral("OPTIONS");
    case 7: return QByteArrayLiteral("PATCH");
    default: return QByteArrayLiteral("PUT");
    }
}

QString buildCdnUrl(bool useHttps, const QString &host, const QString &path) {
    QString cleanHost = host.trimmed();
    QString cleanPath = path.trimmed();
    if (!cleanPath.isEmpty() && !cleanPath.startsWith(QLatin1Char('/')))
        cleanPath.prepend(QLatin1Char('/'));
    return QStringLiteral("%1://%2%3")
        .arg(useHttps ? QStringLiteral("https") : QStringLiteral("http"), cleanHost, cleanPath);
}

QByteArray computeSha1Raw(const QByteArray &data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1);
}

QString formatErrorFromEResult(const QString &op, int eResult, const QString &errMsg) {
    if (!errMsg.trimmed().isEmpty())
        return QStringLiteral("%1 failed (EResult=%2): %3").arg(op).arg(eResult).arg(errMsg.trimmed());
    return QStringLiteral("%1 failed (EResult=%2)").arg(op).arg(eResult);
}

} // namespace

SteamCloudManager::SteamCloudManager(SteamLibrary *lib,
                                     SteamAuthDepotManager *authDepot,
                                     QObject *parent)
    : QObject(parent)
    , m_lib(lib)
    , m_authDepot(authDepot)
    , m_cm(new SteamCmSocket(this))
    , m_nam(new QNetworkAccessManager(this)) {
    if (m_lib)
        m_stateCache = m_lib->loadAllCloudStates();
}

SteamCloudManager::~SteamCloudManager() {
    cancelActiveSync();
    if (m_cm)
        m_cm->disconnectFromCm();
}

void SteamCloudManager::setUfsFallbackBaseUrl(const QString &url) {
    m_ufsFallbackBaseUrl = url.trimmed();
    while (m_ufsFallbackBaseUrl.endsWith(QLatin1Char('/')))
        m_ufsFallbackBaseUrl.chop(1);
}

QString SteamCloudManager::ufsFallbackBaseUrl() const {
    return m_ufsFallbackBaseUrl.isEmpty() ? QStringLiteral("https://api.steamcmd.net") : m_ufsFallbackBaseUrl;
}

void SteamCloudManager::setTimeoutMs(int timeoutMs) {
    m_timeoutMs = std::clamp(timeoutMs, 1500, 60000);
}

CloudGameState SteamCloudManager::cachedState(quint32 appId) const {
    if (appId == 0)
        return {};
    auto it = m_stateCache.constFind(appId);
    if (it != m_stateCache.constEnd())
        return it.value();
    if (m_lib) {
        const CloudGameState loaded = m_lib->loadCloudState(appId);
        if (loaded.appId > 0)
            m_stateCache.insert(appId, loaded);
        return loaded;
    }
    CloudGameState empty;
    empty.appId = appId;
    return empty;
}

bool SteamCloudManager::isSyncing() const {
    return m_session != nullptr;
}

bool SteamCloudManager::isSessionCurrent(quint64 token) const {
    return m_session && m_session->sessionToken == token;
}

void SteamCloudManager::setAndPersistState(const CloudGameState &state) {
    if (state.appId == 0)
        return;
    m_stateCache.insert(state.appId, state);
    if (m_lib)
        m_lib->saveCloudState(state);
    Q_EMIT gameCloudStateChanged(state.appId, state);
}

void SteamCloudManager::cancelActiveSync() {
    if (m_activeHttpReply) {
        m_activeHttpReply->disconnect(this);
        m_activeHttpReply->abort();
        m_activeHttpReply->deleteLater();
        m_activeHttpReply = nullptr;
    }
    if (!m_session)
        return;

    const quint32 appId = m_session->game.appId;
    const bool hadActiveBatch = (m_session->activeBatchId != 0 && m_cm && m_cm->isLoggedOn());
    const quint64 batchId = m_session->activeBatchId;
    CloudGameState restoreState = m_session->prevState;
    restoreState.appId = appId;
    if (restoreState.status == CloudSyncStatus::Syncing)
        restoreState.status = CloudSyncStatus::Idle;

    m_session.reset();

    if (hadActiveBatch) {
        QByteArray body;
        pbAppendVarintField(body, 1, appId);
        pbAppendVarintField(body, 2, batchId);
        pbAppendVarintField(body, 3, 2); // EResult::Fail -> atomic rollback
        m_cm->sendServiceNotification(QStringLiteral("Cloud.CompleteAppUploadBatchBlocking#1"), body);
    }

    setAndPersistState(restoreState);

    CloudSyncResult res;
    res.appId = appId;
    res.status = restoreState.status;
    res.ok = false;
    res.cancelled = true;
    res.message = QStringLiteral("Cloud sync cancelled");
    Q_EMIT syncFinished(appId, res);
}

void SteamCloudManager::syncGame(const SteamGameEntry &game, SyncMode mode) {
    if (!m_lib || !m_authDepot || game.appId == 0) {
        CloudSyncResult res;
        res.appId = game.appId;
        res.status = CloudSyncStatus::Unsupported;
        res.ok = false;
        res.message = QStringLiteral("Steam Cloud unavailable for non-Steam game");
        Q_EMIT syncFinished(game.appId, res);
        return;
    }

    if (m_session) {
        CloudSyncResult res;
        res.appId = game.appId;
        res.status = CloudSyncStatus::Error;
        res.ok = false;
        res.message = QStringLiteral("Another Steam Cloud sync is already in progress");
        Q_EMIT syncFinished(game.appId, res);
        return;
    }

    QString steamId64;
    QString accountName;
    QString refreshToken;
    const bool hasCreds = m_authDepot->cmCredentials(steamId64, accountName, refreshToken);

    auto sess = std::make_unique<ActiveSession>();
    sess->sessionToken = m_nextSessionToken++;
    sess->game = game;
    sess->mode = mode;
    sess->prevState = cachedState(game.appId);
    sess->prevState.appId = game.appId;
    sess->pathCtx = CloudPathContext::fromGame(game,
                                               hasCreds ? steamId64 : m_lib->account().steamId64,
                                               hasCreds ? accountName : m_lib->account().accountName,
                                               m_lib->config().prefixesRoot);
    const quint64 token = sess->sessionToken;
    m_session = std::move(sess);

    Q_EMIT syncStarted(game.appId, mode);

    if (!hasCreds) {
        handleOfflineOrConnectFailure(token, 40, QStringLiteral("Not signed in to Steam"));
        return;
    }

    CloudGameState syncingState = m_session->prevState;
    syncingState.appId = game.appId;
    syncingState.steamId64 = steamId64;
    syncingState.status = CloudSyncStatus::Syncing;
    syncingState.statusDetail = QStringLiteral("Connecting to Steam Cloud...");
    setAndPersistState(syncingState);
    Q_EMIT syncProgress(game.appId, QStringLiteral("Connecting to Steam Cloud..."), 0, 0);

    if (m_authDepot && m_authDepot->isTokenRefreshInFlight()) {
        QPointer<SteamCloudManager> self(this);
        m_authDepot->waitForTokenRefreshIfNeeded([self, token]() {
            if (!self || !self->isSessionCurrent(token) || !self->m_authDepot)
                return;
            QString sid, acct, rt;
            if (!self->m_authDepot->cmCredentials(sid, acct, rt)) {
                self->handleOfflineOrConnectFailure(token, 15, QStringLiteral("Steam session requires sign-in"));
                return;
            }
            self->stepEnsureCmConnected(token, sid, acct, rt);
        });
        return;
    }

    stepEnsureCmConnected(token, steamId64, accountName, refreshToken);
}

void SteamCloudManager::stepEnsureCmConnected(quint64 token,
                                              const QString &steamId64,
                                              const QString &accountName,
                                              const QString &refreshToken) {
    if (!isSessionCurrent(token))
        return;

    bool idOk = false;
    const quint64 steamIdNum = steamId64.toULongLong(&idOk);
    if (!idOk || steamIdNum == 0) {
        finishSession(token,
                      CloudSyncResult{m_session->game.appId, CloudSyncStatus::Error, false, false, 0, 0, 0, 0, 0,
                                      QStringLiteral("Invalid SteamID64"), {}, {}, {}},
                      CloudSyncStatus::Error,
                      QStringLiteral("Invalid SteamID64"));
        return;
    }

    if (m_cm->isLoggedOn() && !m_cm->isAnonymous() && m_cm->steamId64() == steamIdNum) {
        stepEnsureUfs(token);
        return;
    }

    // Disconnect previous signal listeners from m_cm before starting fresh connect.
    m_cm->disconnect(this);

    QPointer<SteamCloudManager> self(this);
    connect(m_cm, &SteamCmSocket::loggedOn, this, [self, token](int, quint32, quint64) {
        if (!self || !self->isSessionCurrent(token))
            return;
        self->stepEnsureUfs(token);
    });
    connect(m_cm, &SteamCmSocket::logonFailed, this, [self, token](int eResult, const QString &errMsg) {
        if (!self || !self->isSessionCurrent(token))
            return;
        self->handleOfflineOrConnectFailure(token, eResult, errMsg);
    });
    connect(m_cm, &SteamCmSocket::disconnected, this, [self, token](const QString &reason) {
        if (!self || !self->isSessionCurrent(token))
            return;
        if (self->m_session->waitingForConflict)
            return;
        self->handleOfflineOrConnectFailure(token, 40, reason);
    });

    const QString apiBase = m_authDepot->authApiBaseUrl();
    const QString wsOverride = m_lib->config().steamCmWsUrlOverride.trimmed();
    m_cm->connectAuthenticated(apiBase, wsOverride, steamIdNum, accountName, refreshToken, m_timeoutMs);
}

void SteamCloudManager::handleOfflineOrConnectFailure(quint64 token, int eResult, const QString &errMsg) {
    if (!isSessionCurrent(token))
        return;

    const quint32 appId = m_session->game.appId;
    const SyncMode mode = m_session->mode;

    if (isAuthFailureEResult(eResult)) {
        CloudSyncResult res;
        res.appId = appId;
        res.status = CloudSyncStatus::Error;
        res.ok = false;
        res.message = QStringLiteral("Steam Cloud authentication rejected (EResult=%1) — sign in again with QR").arg(eResult);
        finishSession(token, res, CloudSyncStatus::Error, res.message);
        if (m_authDepot)
            m_authDepot->notifyCmAuthRejected(eResult, errMsg);
        return;
    }

    // On PostExit while offline: check if local saves changed relative to SQLite baseline -> mark PendingUpload!
    bool localDirty = false;
    if (mode == SyncMode::PostExit && m_lib) {
        const CloudUfsCacheEntry cache = m_lib->loadCloudUfsCache(appId);
        CloudUfsConfig ufs;
        if (cache.valid && !cache.ufsJson.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(cache.ufsJson.toUtf8());
            if (doc.isObject())
                ufs = SteamCloudPaths::parseUfsConfig(doc.object());
        }
        const QVector<CloudLocalFile> localList = SteamCloudPaths::scanLocalSaveFiles(m_session->pathCtx, ufs);
        const QVector<CloudFileBaseline> baseList = m_lib->loadCloudFileBaselines(appId);

        QHash<QString, QString> baseMap;
        for (const CloudFileBaseline &b : baseList) {
            const QString k = SteamCloudPaths::cloudLookupKey(b.cloudPath);
            if (!k.isEmpty())
                baseMap.insert(k, b.baselineSha1);
        }

        QHash<QString, QString> localMap;
        for (const CloudLocalFile &lf : localList) {
            const QString k = SteamCloudPaths::cloudLookupKey(lf.cloudPath);
            if (!k.isEmpty())
                localMap.insert(k, lf.sha1Hex);
        }

        if (localMap.size() != baseMap.size()) {
            localDirty = true;
        } else {
            for (auto it = localMap.constBegin(); it != localMap.constEnd(); ++it) {
                if (baseMap.value(it.key()) != it.value()) {
                    localDirty = true;
                    break;
                }
            }
        }
    }

    if (mode == SyncMode::PostExit && localDirty) {
        CloudSyncResult res;
        res.appId = appId;
        res.status = CloudSyncStatus::PendingUpload;
        res.ok = false;
        res.message = QStringLiteral("Offline — local save changes queued for upload");
        finishSession(token, res, CloudSyncStatus::PendingUpload, res.message);
        return;
    }

    // Preserve PendingUpload in DB if a prior session queued an upload, while reporting Offline for this attempt.
    const CloudSyncStatus persistStatus =
        (m_session->prevState.status == CloudSyncStatus::PendingUpload)
            ? CloudSyncStatus::PendingUpload
            : CloudSyncStatus::Offline;
    CloudSyncResult res;
    res.appId = appId;
    res.status = CloudSyncStatus::Offline;
    res.ok = false;
    res.message = errMsg.trimmed().isEmpty() ? QStringLiteral("Steam Cloud offline") : errMsg.trimmed();
    finishSession(token, res, persistStatus, res.message);
}

void SteamCloudManager::stepEnsureUfs(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    const quint32 appId = m_session->game.appId;
    const CloudUfsCacheEntry cache = m_lib->loadCloudUfsCache(appId);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const bool cacheFresh = cache.valid &&
                            !cache.ufsJson.isEmpty() &&
                            m_session->mode != SyncMode::Manual &&
                            (nowMs - cache.fetchedEpochMs) < kUfsCacheTtlMs;

    if (cacheFresh) {
        const QJsonDocument doc = QJsonDocument::fromJson(cache.ufsJson.toUtf8());
        if (doc.isObject()) {
            m_session->ufs = SteamCloudPaths::parseUfsConfig(doc.object());
            m_session->ufsChangeNumber = cache.changeNumber;
            stepSignalLaunchIntentIfNeeded(token);
            return;
        }
    }

    Q_EMIT syncProgress(appId, QStringLiteral("Fetching Steam Cloud rules..."), 0, 0);

    QPointer<SteamCloudManager> self(this);
    m_cm->requestPicsProductInfo(
        {appId},
        [self, token, cache](bool ok, const QString &, const QVector<PicsAppInfoResult> &apps) {
            if (!self || !self->isSessionCurrent(token))
                return;

            const quint32 targetAppId = self->m_session->game.appId;
            for (const PicsAppInfoResult &app : apps) {
                if (app.appId != targetAppId)
                    continue;
                if (ok && !app.missingToken && !app.vdfBuffer.isEmpty()) {
                    const QJsonObject ufsObj = extractUfsJsonFromAppInfoVdf(app.vdfBuffer);
                    const QString ufsJsonStr = QString::fromUtf8(QJsonDocument(ufsObj).toJson(QJsonDocument::Compact));
                    self->m_lib->saveCloudUfsCache(targetAppId, app.changeNumber, ufsJsonStr);
                    self->m_session->ufs = SteamCloudPaths::parseUfsConfig(ufsObj);
                    self->m_session->ufsChangeNumber = app.changeNumber;
                    self->stepSignalLaunchIntentIfNeeded(token);
                    return;
                }
            }

            // Fallback to HTTPS api.steamcmd.net/v1/info/<appid>
            self->stepFetchUfsFromFallback(token, cache);
        },
        m_timeoutMs);
}

void SteamCloudManager::stepFetchUfsFromFallback(quint64 token, const CloudUfsCacheEntry &staleCache) {
    if (!isSessionCurrent(token))
        return;

    const quint32 appId = m_session->game.appId;
    const QUrl url(QStringLiteral("%1/v1/info/%2").arg(ufsFallbackBaseUrl()).arg(appId));
    QNetworkRequest req(url);
    req.setTransferTimeout(m_timeoutMs);
    req.setRawHeader("User-Agent", "DuoSteam/2.0");

    QNetworkReply *reply = m_nam->get(req);
    m_activeHttpReply = reply;
    QPointer<SteamCloudManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, token, staleCache, appId]() {
        const bool ok = (reply->error() == QNetworkReply::NoError);
        const QByteArray raw = ok ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (!self)
            return;
        if (self->m_activeHttpReply == reply)
            self->m_activeHttpReply = nullptr;
        if (!self->isSessionCurrent(token))
            return;

        if (ok && !raw.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            const QJsonObject appObj = doc.object()
                                           .value(QStringLiteral("data"))
                                           .toObject()
                                           .value(QString::number(appId))
                                           .toObject();
            if (!appObj.isEmpty()) {
                const QJsonObject ufsObj = appObj.value(QStringLiteral("ufs")).toObject();
                const quint32 chNum = static_cast<quint32>(
                    appObj.value(QStringLiteral("_change_number")).toVariant().toULongLong());
                const QString ufsJsonStr = QString::fromUtf8(QJsonDocument(ufsObj).toJson(QJsonDocument::Compact));
                self->m_lib->saveCloudUfsCache(appId, chNum, ufsJsonStr);
                self->m_session->ufs = SteamCloudPaths::parseUfsConfig(ufsObj);
                self->m_session->ufsChangeNumber = chNum;
                self->stepSignalLaunchIntentIfNeeded(token);
                return;
            }
        }

        // If fallback failed, use stale cache if present; otherwise proceed with empty UFS (Root 0 still works).
        if (staleCache.valid && !staleCache.ufsJson.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(staleCache.ufsJson.toUtf8());
            if (doc.isObject()) {
                self->m_session->ufs = SteamCloudPaths::parseUfsConfig(doc.object());
                self->m_session->ufsChangeNumber = staleCache.changeNumber;
            }
        }
        self->stepSignalLaunchIntentIfNeeded(token);
    });
}

void SteamCloudManager::stepSignalLaunchIntentIfNeeded(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    if (m_session->mode != SyncMode::PreLaunch) {
        stepFetchQuotaAndChangelist(token);
        return;
    }

    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, m_session->game.appId);
    pbAppendVarintField(reqBody, 2, m_cm->clientInstanceId());
    pbAppendString(reqBody, 3, QStringLiteral("DuoSteam"));
    pbAppendBoolField(reqBody, 4, false);
    pbAppendInt32Field(reqBody, 5, kSteamOsTypeLinux);
    pbAppendInt32Field(reqBody, 6, kSteamDeviceTypeHandheld);

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.SignalAppLaunchIntent#1"),
        reqBody,
        [self, token](int eResult, const QString &, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult == 1 && !respBody.isEmpty()) {
                for (const PbField &f : pbDecodeMessage(respBody)) {
                    if (f.fieldNum == 1 && f.wireType == 2) {
                        quint32 op = 0;
                        QString machine;
                        for (const PbField &pf : pbDecodeMessage(f.bytesVal)) {
                            if (pf.fieldNum == 1 && pf.wireType == 0)
                                op = static_cast<quint32>(pf.varintVal);
                            else if (pf.fieldNum == 2 && pf.wireType == 2)
                                machine = QString::fromUtf8(pf.bytesVal).trimmed();
                        }
                        if (op != 0 && !machine.isEmpty() && !self->m_session->pendingRemoteMachines.contains(machine)) {
                            self->m_session->pendingRemoteMachines.append(machine);
                            qWarning() << "[DuoSteam] Steam Cloud reports pending remote operation on:" << machine
                                       << "op=" << op;
                        }
                    }
                }
            }
            self->stepFetchQuotaAndChangelist(token);
        },
        m_timeoutMs);
}

void SteamCloudManager::stepFetchQuotaAndChangelist(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    const quint32 appId = m_session->game.appId;
    Q_EMIT syncProgress(appId, QStringLiteral("Checking Steam Cloud files..."), 0, 0);

    QByteArray quotaReq;
    pbAppendVarintField(quotaReq, 1, appId);

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.ClientGetAppQuotaUsage#1"),
        quotaReq,
        [self, token](int eResult, const QString &, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult == 1) {
                for (const PbField &f : pbDecodeMessage(respBody)) {
                    if (f.fieldNum == 2 && f.wireType == 0)
                        self->m_session->quotaUsedBytes = static_cast<qint64>(f.varintVal);
                    else if (f.fieldNum == 3 && f.wireType == 0)
                        self->m_session->quotaMaxFiles = static_cast<int>(f.varintVal);
                    else if (f.fieldNum == 4 && f.wireType == 0)
                        self->m_session->quotaMaxBytes = static_cast<qint64>(f.varintVal);
                }
            }
            self->stepFetchChangelist(token);
        },
        m_timeoutMs);
}

void SteamCloudManager::stepFetchChangelist(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    const quint32 appId = m_session->game.appId;
    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, appId);
    pbAppendVarintField(reqBody, 2, 0); // Always 0 for full authoritative changelist view.

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.GetAppFileChangelist#1"),
        reqBody,
        [self, token](int eResult, const QString &errMsg, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult != 1) {
                if (isAuthFailureEResult(eResult)) {
                    CloudSyncResult res;
                    res.appId = self->m_session->game.appId;
                    res.status = CloudSyncStatus::Error;
                    res.ok = false;
                    res.message = formatErrorFromEResult(QStringLiteral("GetAppFileChangelist"), eResult, errMsg);
                    self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                } else {
                    self->handleOfflineOrConnectFailure(token, eResult,
                                                        formatErrorFromEResult(QStringLiteral("GetAppFileChangelist"), eResult, errMsg));
                }
                return;
            }

            quint64 currentChangeNum = 0;
            QStringList pathPrefixes;
            QStringList machineNames;
            QVector<QByteArray> rawFileMsgs;

            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 1 && f.wireType == 0)
                    currentChangeNum = f.varintVal;
                else if (f.fieldNum == 2 && f.wireType == 2)
                    rawFileMsgs.append(f.bytesVal);
                else if (f.fieldNum == 4 && f.wireType == 2)
                    pathPrefixes.append(QString::fromUtf8(f.bytesVal));
                else if (f.fieldNum == 5 && f.wireType == 2)
                    machineNames.append(QString::fromUtf8(f.bytesVal));
            }

            self->m_session->cloudChangeNumber = currentChangeNum;
            self->m_session->remoteFiles.clear();

            for (const QByteArray &fm : rawFileMsgs) {
                RemoteCloudFile rf;
                quint32 prefixIdx = 0;
                quint32 machineIdx = 0;
                bool hasPrefixIdx = false;
                bool hasMachineIdx = false;
                for (const PbField &ff : pbDecodeMessage(fm)) {
                    if (ff.fieldNum == 1 && ff.wireType == 2)
                        rf.fileName = QString::fromUtf8(ff.bytesVal);
                    else if (ff.fieldNum == 2 && ff.wireType == 2) {
                        rf.sha1Raw = ff.bytesVal;
                        rf.sha1Hex = QString::fromLatin1(ff.bytesVal.toHex());
                    } else if (ff.fieldNum == 3 && ff.wireType == 0)
                        rf.timestampSecs = static_cast<qint64>(ff.varintVal);
                    else if (ff.fieldNum == 4 && ff.wireType == 0)
                        rf.rawFileSize = static_cast<qint64>(ff.varintVal);
                    else if (ff.fieldNum == 5 && ff.wireType == 0)
                        rf.persistState = static_cast<quint32>(ff.varintVal);
                    else if (ff.fieldNum == 6 && ff.wireType == 0)
                        rf.platformsToSync = static_cast<quint32>(ff.varintVal);
                    else if (ff.fieldNum == 7 && ff.wireType == 0) {
                        prefixIdx = static_cast<quint32>(ff.varintVal);
                        hasPrefixIdx = true;
                    } else if (ff.fieldNum == 8 && ff.wireType == 0) {
                        machineIdx = static_cast<quint32>(ff.varintVal);
                        hasMachineIdx = true;
                    } else if (ff.fieldNum == 9 && ff.wireType == 0)
                        rf.reuploadRequested = (ff.varintVal != 0);
                }

                if (hasPrefixIdx && prefixIdx < static_cast<quint32>(pathPrefixes.size()))
                    rf.pathPrefix = pathPrefixes.at(static_cast<int>(prefixIdx));
                if (hasMachineIdx && machineIdx < static_cast<quint32>(machineNames.size()))
                    rf.machineName = machineNames.at(static_cast<int>(machineIdx));

                rf.cloudPath = SteamCloudPaths::buildFullCloudName(rf.pathPrefix, rf.fileName);
                const QString lookupKey = SteamCloudPaths::cloudLookupKey(rf.cloudPath);
                if (rf.cloudPath.isEmpty() || lookupKey.isEmpty())
                    continue;
                if (rf.persistState != 0u) // Forgotten (1) or Deleted (2) -> absent on cloud
                    continue;

                rf.mappedLocalPath = SteamCloudPaths::mapCloudFileToLocalPath(
                    self->m_session->pathCtx, self->m_session->ufs, rf.cloudPath);
                self->m_session->remoteFiles.insert(lookupKey, std::move(rf));
            }

            self->stepComputeDiffAndExecute(token);
        },
        m_timeoutMs);
}

void SteamCloudManager::stepComputeDiffAndExecute(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    const quint32 appId = s.game.appId;

    // Detect unsupported game: empty UFS AND 0 cloud files AND quotaMaxBytes == 0.
    if (s.ufs.isEmpty() && s.remoteFiles.isEmpty() && s.quotaMaxBytes <= 0) {
        CloudSyncResult res;
        res.appId = appId;
        res.status = CloudSyncStatus::Unsupported;
        res.ok = true;
        res.message = QStringLiteral("Steam Cloud not configured for this title");
        finishSession(token, res, CloudSyncStatus::Unsupported, res.message);
        return;
    }

    // ReadOnlyProbe mode: map every cloud file without touching disk or mutating SQLite baselines.
    if (s.mode == SyncMode::ReadOnlyProbe) {
        CloudSyncResult res;
        res.appId = appId;
        res.status = CloudSyncStatus::Synced;
        res.ok = true;
        res.pendingRemoteMachines = s.pendingRemoteMachines;
        for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it) {
            if (!it->mappedLocalPath.isEmpty()) {
                res.mappedCloudToLocal.append(qMakePair(it->cloudPath, it->mappedLocalPath));
                ++res.mappedCloudFileCount;
            }
        }
        std::sort(res.mappedCloudToLocal.begin(), res.mappedCloudToLocal.end(),
                  [](const QPair<QString, QString> &a, const QPair<QString, QString> &b) {
                      return a.first < b.first;
                  });
        res.message = QStringLiteral("Probe OK: %1/%2 cloud file(s) mapped cleanly")
                          .arg(res.mappedCloudFileCount)
                          .arg(s.remoteFiles.size());

        CloudGameState st = s.prevState;
        st.appId = appId;
        st.steamId64 = s.pathCtx.steamId64;
        st.lastChangeNumber = s.cloudChangeNumber;
        st.quotaUsedBytes = s.quotaUsedBytes;
        st.quotaMaxBytes = s.quotaMaxBytes > 0 ? s.quotaMaxBytes : s.ufs.quotaBytes;
        st.fileCount = static_cast<int>(s.remoteFiles.size());
        if (st.status == CloudSyncStatus::Syncing)
            st.status = CloudSyncStatus::Idle;
        st.statusDetail = res.message;
        m_session.reset();
        setAndPersistState(st);
        Q_EMIT syncFinished(appId, res);
        return;
    }

    // Scan local save files + load SQLite baselines (all maps keyed by case-insensitive canonical lookupKey).
    s.localFiles.clear();
    QSet<QString> seenLocalAbsPaths;
    const QVector<CloudLocalFile> scanned = SteamCloudPaths::scanLocalSaveFiles(s.pathCtx, s.ufs);
    for (CloudLocalFile lf : scanned) {
        const QString key = SteamCloudPaths::cloudLookupKey(lf.cloudPath);
        const QString cleanLocal = QDir::cleanPath(lf.localPath);
        if (key.isEmpty() || s.localFiles.contains(key) || seenLocalAbsPaths.contains(cleanLocal))
            continue;
        // Preserve exact wire filename casing already tracked by Valve CM if present.
        const auto cit = s.remoteFiles.constFind(key);
        if (cit != s.remoteFiles.constEnd() && !cit->cloudPath.isEmpty())
            lf.cloudPath = cit->cloudPath;
        seenLocalAbsPaths.insert(cleanLocal);
        s.localFiles.insert(key, std::move(lf));
    }

    // Also inspect localPath for every mappable remote file in case it already exists on disk outside glob scan.
    for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it) {
        const QString cleanMapped = QDir::cleanPath(it->mappedLocalPath);
        if (cleanMapped.isEmpty() || s.localFiles.contains(it.key()) || seenLocalAbsPaths.contains(cleanMapped))
            continue;
        const QFileInfo fi(cleanMapped);
        if (fi.exists() && fi.isFile()) {
            qint64 sz = 0;
            const QString sha1 = SteamCloudPaths::computeFileSha1Hex(cleanMapped, &sz);
            if (!sha1.isEmpty()) {
                CloudLocalFile lf;
                lf.cloudPath = it->cloudPath;
                lf.localPath = cleanMapped;
                lf.sha1Hex = sha1;
                lf.sizeBytes = sz;
                lf.mtimeSecs = fi.lastModified().toSecsSinceEpoch();
                lf.platformsToSync = it->platformsToSync;
                seenLocalAbsPaths.insert(cleanMapped);
                s.localFiles.insert(it.key(), std::move(lf));
            }
        }
    }

    s.baselines.clear();
    for (CloudFileBaseline b : m_lib->loadCloudFileBaselines(appId)) {
        b.cloudPath = SteamCloudPaths::canonicalizeCloudPath(b.cloudPath);
        const QString key = SteamCloudPaths::cloudLookupKey(b.cloudPath);
        if (key.isEmpty())
            continue;
        auto existing = s.baselines.constFind(key);
        if (existing == s.baselines.constEnd() || b.lastSyncedEpochMs >= existing->lastSyncedEpochMs)
            s.baselines.insert(key, std::move(b));
    }

    // Build union of all tracked cloud keys.
    QSet<QString> allKeys;
    for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it)
        allKeys.insert(it.key());
    for (auto it = s.baselines.constBegin(); it != s.baselines.constEnd(); ++it)
        allKeys.insert(it.key());
    for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it) {
        if (!it->mappedLocalPath.isEmpty())
            allKeys.insert(it.key());
    }

    QStringList sortedKeys = allKeys.values();
    sortedKeys.sort();

    s.toDownload.clear();
    s.toDeleteLocalCloudPaths.clear();
    s.toUpload.clear();
    s.toDeleteCloudPaths.clear();
    s.conflicts.clear();

    // Evaluate Exact 3-Way Truth Table (Blueprint §5.2)
    for (const QString &key : sortedKeys) {
        const auto lit = s.localFiles.constFind(key);
        const auto bit = s.baselines.constFind(key);
        const auto cit = s.remoteFiles.constFind(key);

        const bool hasL = (lit != s.localFiles.constEnd());
        const bool hasB = (bit != s.baselines.constEnd() && !bit->baselineSha1.isEmpty());
        const bool hasC = (cit != s.remoteFiles.constEnd() && !cit->mappedLocalPath.isEmpty());

        const QString L = hasL ? lit->sha1Hex : QString();
        const QString B = hasB ? bit->baselineSha1 : QString();
        const QString C = hasC ? cit->sha1Hex : QString();

        // Case 1: In Sync (or both absent)
        if ((!hasL && !hasC) || (hasL && hasC && L == C))
            continue;

        // Case 2: Cloud-Only (L=∅, B=∅, C=Y)
        if (!hasL && !hasB && hasC) {
            s.toDownload.append(cit.value());
            continue;
        }

        // Case 3: Cloud Fast-Forward (L=X, B=X, C=Y != X)
        if (hasL && hasB && L == B && hasC && C != B) {
            s.toDownload.append(cit.value());
            continue;
        }

        // Case 4: Cloud Deleted (L=X, B=X, C=∅)
        if (hasL && hasB && L == B && !hasC) {
            s.toDeleteLocalCloudPaths.append(key);
            continue;
        }

        // Case 5: Local-Only (L=X, B=∅, C=∅)
        if (hasL && !hasB && !hasC) {
            s.toUpload.append(lit.value());
            continue;
        }

        // Case 6: Local Fast-Forward (L=Y != X, B=X, C=X)
        if (hasL && hasB && L != B && hasC && C == B) {
            s.toUpload.append(lit.value());
            continue;
        }

        // Case 7: Local Deleted (L=∅, B=X, C=X)
        if (!hasL && hasB && hasC && C == B) {
            s.toDeleteCloudPaths.append(cit->cloudPath);
            continue;
        }

        // Case 8 (True Conflict) & Case 9 (Delete vs Modify Conflict)
        CloudConflictFileInfo ci;
        ci.cloudPath = hasC ? cit->cloudPath : (hasL ? lit->cloudPath : bit->cloudPath);
        if (hasL) {
            ci.localPath = lit->localPath;
            ci.localSha1 = lit->sha1Hex;
            ci.localSize = lit->sizeBytes;
            ci.localMtime = lit->mtimeSecs;
            ci.localExists = true;
        } else if (hasC) {
            ci.localPath = cit->mappedLocalPath;
        } else if (hasB) {
            ci.localPath = bit->localPath;
        }
        if (hasC) {
            ci.cloudSha1 = cit->sha1Hex;
            ci.cloudSize = cit->rawFileSize;
            ci.cloudMtime = cit->timestampSecs;
            ci.cloudExists = true;
            ci.cloudMachineName = cit->machineName;
        }
        s.conflicts.append(std::move(ci));
    }

    // Halt immediately on ANY conflict — ZERO silent overwrite!
    if (!s.conflicts.isEmpty()) {
        s.waitingForConflict = true;

        CloudConflictSummary summary;
        summary.appId = appId;
        summary.gameId = s.game.id;
        summary.gameTitle = s.game.title;
        summary.conflictedFiles = s.conflicts;

        for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it) {
            ++summary.localFileCount;
            summary.localTotalBytes += it->sizeBytes;
            summary.localLatestMtime = std::max(summary.localLatestMtime, it->mtimeSecs);
        }
        for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it) {
            if (it->mappedLocalPath.isEmpty())
                continue;
            ++summary.cloudFileCount;
            summary.cloudTotalBytes += it->rawFileSize;
            if (it->timestampSecs >= summary.cloudLatestMtime) {
                summary.cloudLatestMtime = it->timestampSecs;
                if (!it->machineName.isEmpty())
                    summary.cloudMachineName = it->machineName;
            }
        }
        if (summary.cloudMachineName.isEmpty())
            summary.cloudMachineName = QStringLiteral("Steam Cloud");

        CloudGameState st = s.prevState;
        st.appId = appId;
        st.steamId64 = s.pathCtx.steamId64;
        st.lastChangeNumber = s.cloudChangeNumber;
        st.status = CloudSyncStatus::Conflict;
        st.statusDetail = QStringLiteral("%1 conflicted save file(s)").arg(s.conflicts.size());
        st.quotaUsedBytes = s.quotaUsedBytes;
        st.quotaMaxBytes = s.quotaMaxBytes > 0 ? s.quotaMaxBytes : s.ufs.quotaBytes;
        st.fileCount = static_cast<int>(s.remoteFiles.size());
        setAndPersistState(st);

        Q_EMIT conflictDetected(appId, summary);
        return;
    }

    // Filter action direction based on SyncMode (Blueprint §5.2 Invariant 5)
    if (s.mode == SyncMode::PreLaunch) {
        if (s.prevState.status != CloudSyncStatus::PendingUpload) {
            // Normal PreLaunch only pulls from cloud; keep local-only uploads for PostExit/Manual.
            s.toUpload.clear();
            s.toDeleteCloudPaths.clear();
        }
    } else if (s.mode == SyncMode::PostExit) {
        // PostExit only pushes local mutations; do not pull over local state on exit.
        s.toDownload.clear();
        s.toDeleteLocalCloudPaths.clear();
    }

    s.totalOps = static_cast<int>(s.toDownload.size() + s.toDeleteLocalCloudPaths.size() +
                                  s.toUpload.size() + s.toDeleteCloudPaths.size());
    s.completedOps = 0;

    if (s.totalOps == 0) {
        if (s.mode == SyncMode::PostExit) {
            QByteArray exitBody;
            pbAppendVarintField(exitBody, 1, appId);
            pbAppendVarintField(exitBody, 2, m_cm->clientInstanceId());
            pbAppendBoolField(exitBody, 3, true);
            pbAppendBoolField(exitBody, 4, false);
            m_cm->sendServiceNotification(QStringLiteral("Cloud.SignalAppExitSyncDone#1"), exitBody);
        }
        finalizeSyncedBaselinesAndComplete(token);
        return;
    }

    s.activeBackupReason = QStringLiteral("pre-cloud-download");
    startDownloadAndDeleteLocalPhase(token);
}

void SteamCloudManager::resolveConflict(quint32 appId, ConflictResolution choice) {
    if (!m_session || m_session->game.appId != appId || !m_session->waitingForConflict)
        return;

    const quint64 token = m_session->sessionToken;
    m_session->waitingForConflict = false;
    m_session->isConflictResolution = true;

    if (choice == ConflictResolution::Cancel) {
        CloudSyncResult res;
        res.appId = appId;
        res.status = CloudSyncStatus::Conflict;
        res.ok = false;
        res.cancelled = true;
        res.message = QStringLiteral("Sync cancelled — local saves left untouched");
        finishSession(token, res, CloudSyncStatus::Conflict, res.message);
        return;
    }

    auto &s = *m_session;
    s.toDownload.clear();
    s.toDeleteLocalCloudPaths.clear();
    s.toUpload.clear();
    s.toDeleteCloudPaths.clear();

    if (choice == ConflictResolution::UseCloud) {
        // Download all cloud files that differ from local; remove ONLY local files genuinely absent on cloud.
        // Never mark a localPath for deletion if ANY remote cloud file maps to that same physical file!
        QSet<QString> protectedLocalPaths;
        for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it) {
            if (it->mappedLocalPath.isEmpty())
                continue;
            protectedLocalPaths.insert(QDir::cleanPath(it->mappedLocalPath));
            const auto lit = s.localFiles.constFind(it.key());
            if (lit == s.localFiles.constEnd() || lit->sha1Hex != it->sha1Hex)
                s.toDownload.append(it.value());
        }
        for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it) {
            const QString cleanLocal = QDir::cleanPath(it->localPath);
            if (!s.remoteFiles.contains(it.key()) && !protectedLocalPaths.contains(cleanLocal))
                s.toDeleteLocalCloudPaths.append(it.key());
        }
        s.activeBackupReason = QStringLiteral("pre-cloud-conflict");
    } else if (choice == ConflictResolution::KeepLocal) {
        // Upload all local files that differ from cloud; delete cloud files absent locally.
        for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it) {
            const auto cit = s.remoteFiles.constFind(it.key());
            if (cit == s.remoteFiles.constEnd() || cit->sha1Hex != it->sha1Hex)
                s.toUpload.append(it.value());
        }
        for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it) {
            if (!it->mappedLocalPath.isEmpty() && !s.localFiles.contains(it.key()))
                s.toDeleteCloudPaths.append(it->cloudPath);
        }
    }

    s.totalOps = static_cast<int>(s.toDownload.size() + s.toDeleteLocalCloudPaths.size() +
                                  s.toUpload.size() + s.toDeleteCloudPaths.size());
    s.completedOps = 0;

    CloudGameState syncingState = s.prevState;
    syncingState.appId = appId;
    syncingState.steamId64 = s.pathCtx.steamId64;
    syncingState.status = CloudSyncStatus::Syncing;
    syncingState.statusDetail = (choice == ConflictResolution::UseCloud)
                                    ? QStringLiteral("Backing up local saves & downloading cloud...")
                                    : QStringLiteral("Uploading local saves to Steam Cloud...");
    setAndPersistState(syncingState);

    startDownloadAndDeleteLocalPhase(token);
}

void SteamCloudManager::startDownloadAndDeleteLocalPhase(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    if (s.toDownload.isEmpty() && s.toDeleteLocalCloudPaths.isEmpty()) {
        startUploadBatchPhase(token);
        return;
    }

    // MANDATORY Pre-Download Safety Backup via SaveSnapshotter (all 4 runtimes!)
    QVector<QPair<QString, QString>> filesToBackUp;
    QSet<QString> seenPaths;
    for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it) {
        if (QFileInfo::exists(it->localPath) && !seenPaths.contains(it->localPath)) {
            seenPaths.insert(it->localPath);
            filesToBackUp.append(qMakePair(it->cloudPath, it->localPath));
        }
    }
    for (const RemoteCloudFile &rf : s.toDownload) {
        if (!rf.mappedLocalPath.isEmpty() && QFileInfo::exists(rf.mappedLocalPath) && !seenPaths.contains(rf.mappedLocalPath)) {
            seenPaths.insert(rf.mappedLocalPath);
            filesToBackUp.append(qMakePair(rf.cloudPath, rf.mappedLocalPath));
        }
    }

    if (!filesToBackUp.isEmpty()) {
        Q_EMIT syncProgress(s.game.appId, QStringLiteral("Creating pre-download safety backup..."), s.completedOps, s.totalOps);
        QString snapErr;
        bool dedupSkipped = false;
        const int maxKeep = m_lib ? std::max(5, m_lib->config().maxSnapshotsPerGame) : 5;
        const QString gameKey = s.game.id.trimmed().isEmpty()
                                    ? QStringLiteral("steam_%1").arg(s.game.appId)
                                    : s.game.id.trimmed();
        const SaveSnapshotMeta snap = SaveSnapshotter::createCloudBackupSnapshot(
            gameKey,
            s.game.appId,
            filesToBackUp,
            s.activeBackupReason,
            maxKeep,
            &snapErr,
            &dedupSkipped);
        if (!snapErr.isEmpty() || (snap.snapshotId.isEmpty() && !dedupSkipped)) {
            CloudSyncResult res;
            res.appId = s.game.appId;
            res.status = CloudSyncStatus::Error;
            res.ok = false;
            res.message = QStringLiteral("Pre-download safety backup failed: %1")
                              .arg(snapErr.isEmpty() ? QStringLiteral("unknown snapshot error") : snapErr);
            finishSession(token, res, CloudSyncStatus::Error, res.message);
            return;
        }
        s.backupSnapshotId = snap.snapshotId;
    }

    executeNextDownload(token, 0);
}

void SteamCloudManager::executeNextDownload(quint64 token, int index) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    if (index >= s.toDownload.size()) {
        applyLocalDeletions(token);
        return;
    }

    const RemoteCloudFile rf = s.toDownload.at(index);
    Q_EMIT syncProgress(s.game.appId,
                        QStringLiteral("Downloading %1 (%2/%3)...")
                            .arg(QFileInfo(rf.fileName).fileName())
                            .arg(s.completedOps + 1)
                            .arg(std::max(1, s.totalOps)),
                        s.completedOps,
                        s.totalOps);

    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, s.game.appId);
    pbAppendString(reqBody, 2, rf.cloudPath);
    pbAppendVarintField(reqBody, 3, 1); // k_ESteamRealmGlobal
    pbAppendBoolField(reqBody, 4, false);

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.ClientFileDownload#1"),
        reqBody,
        [self, token, index, rf](int eResult, const QString &errMsg, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult != 1) {
                CloudSyncResult res;
                res.appId = self->m_session->game.appId;
                res.status = CloudSyncStatus::Error;
                res.ok = false;
                res.backupSnapshotId = self->m_session->backupSnapshotId;
                res.message = formatErrorFromEResult(QStringLiteral("ClientFileDownload"), eResult, errMsg);
                self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                return;
            }

            quint32 fileSize = 0;
            quint32 rawFileSize = 0;
            QByteArray shaFile = rf.sha1Raw;
            quint64 timeStamp = static_cast<quint64>(std::max<qint64>(0, rf.timestampSecs));
            bool isExplicitDelete = false;
            QString urlHost;
            QString urlPath;
            bool useHttps = true;
            bool encrypted = false;
            QVector<QPair<QString, QString>> headers;

            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 2 && f.wireType == 0)
                    fileSize = static_cast<quint32>(f.varintVal);
                else if (f.fieldNum == 3 && f.wireType == 0)
                    rawFileSize = static_cast<quint32>(f.varintVal);
                else if (f.fieldNum == 4 && f.wireType == 2)
                    shaFile = f.bytesVal;
                else if (f.fieldNum == 5 && f.wireType == 0)
                    timeStamp = f.varintVal;
                else if (f.fieldNum == 6 && f.wireType == 0)
                    isExplicitDelete = (f.varintVal != 0);
                else if (f.fieldNum == 7 && f.wireType == 2)
                    urlHost = QString::fromUtf8(f.bytesVal);
                else if (f.fieldNum == 8 && f.wireType == 2)
                    urlPath = QString::fromUtf8(f.bytesVal);
                else if (f.fieldNum == 9 && f.wireType == 0)
                    useHttps = (f.varintVal != 0);
                else if (f.fieldNum == 10 && f.wireType == 2) {
                    QString hk;
                    QString hv;
                    for (const PbField &hf : pbDecodeMessage(f.bytesVal)) {
                        if (hf.fieldNum == 1 && hf.wireType == 2)
                            hk = QString::fromUtf8(hf.bytesVal);
                        else if (hf.fieldNum == 2 && hf.wireType == 2)
                            hv = QString::fromUtf8(hf.bytesVal);
                    }
                    if (!hk.isEmpty())
                        headers.append(qMakePair(hk, hv));
                } else if (f.fieldNum == 11 && f.wireType == 0) {
                    encrypted = (f.varintVal != 0);
                }
            }

            if (isExplicitDelete) {
                if (!rf.mappedLocalPath.isEmpty() && QFileInfo::exists(rf.mappedLocalPath)) {
                    QFile::remove(rf.mappedLocalPath);
                    ++self->m_session->deletedLocalCount;
                }
                self->m_session->localFiles.remove(SteamCloudPaths::cloudLookupKey(rf.cloudPath));
                ++self->m_session->completedOps;
                self->executeNextDownload(token, index + 1);
                return;
            }

            if (urlHost.isEmpty()) {
                CloudSyncResult res;
                res.appId = self->m_session->game.appId;
                res.status = CloudSyncStatus::Error;
                res.ok = false;
                res.backupSnapshotId = self->m_session->backupSnapshotId;
                res.message = QStringLiteral("Steam Cloud returned empty CDN URL for %1").arg(rf.cloudPath);
                self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                return;
            }

            const QUrl cdnUrl(buildCdnUrl(useHttps, urlHost, urlPath));
            QNetworkRequest req(cdnUrl);
            req.setTransferTimeout(std::max(15000, self->m_timeoutMs));
            req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            for (const auto &kv : headers)
                req.setRawHeader(kv.first.toUtf8(), kv.second.toUtf8());

            QNetworkReply *reply = self->m_nam->get(req);
            self->m_activeHttpReply = reply;
            connect(reply, &QNetworkReply::finished, self,
                    [self, reply, token, index, rf, fileSize, rawFileSize, shaFile, timeStamp, encrypted]() {
                        const auto netErr = reply->error();
                        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                        const QString errStr = reply->errorString();
                        const QByteArray payload = reply->readAll();
                        reply->deleteLater();
                        if (!self)
                            return;
                        if (self->m_activeHttpReply == reply)
                            self->m_activeHttpReply = nullptr;
                        if (!self->isSessionCurrent(token))
                            return;

                        if (netErr != QNetworkReply::NoError || (httpCode >= 400)) {
                            CloudSyncResult res;
                            res.appId = self->m_session->game.appId;
                            res.status = CloudSyncStatus::Error;
                            res.ok = false;
                            res.backupSnapshotId = self->m_session->backupSnapshotId;
                            res.message = QStringLiteral("CDN download failed for %1 (HTTP %2): %3")
                                              .arg(rf.cloudPath)
                                              .arg(httpCode)
                                              .arg(errStr);
                            self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                            return;
                        }

                        if (encrypted) {
                            self->fetchEncryptionKeyAndDecrypt(token, index, rf, payload, fileSize, rawFileSize,
                                                               shaFile, timeStamp);
                            return;
                        }

                        // Optional decompression (PKZIP / gzip / zlib)
                        QByteArray finalBytes = payload;
                        const bool alreadyMatchesSha =
                            (!shaFile.isEmpty() && computeSha1Raw(finalBytes) == shaFile);
                        if (!alreadyMatchesSha &&
                            ((fileSize != rawFileSize && rawFileSize > 0) || looksLikeCompressedPayload(payload))) {
                            QByteArray decomp;
                            QString decompErr;
                            if (!SteamCmSocket::decompressPayload(payload, decomp, &decompErr)) {
                                CloudSyncResult res;
                                res.appId = self->m_session->game.appId;
                                res.status = CloudSyncStatus::Error;
                                res.ok = false;
                                res.backupSnapshotId = self->m_session->backupSnapshotId;
                                res.message = QStringLiteral("Decompression failed for %1: %2").arg(rf.cloudPath, decompErr);
                                self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                                return;
                            }
                            finalBytes = std::move(decomp);
                        }

                        self->finalizeDownloadedFile(token, index, rf, finalBytes, shaFile, timeStamp);
                    });
        },
        m_timeoutMs);
}

void SteamCloudManager::fetchEncryptionKeyAndDecrypt(quint64 token,
                                                     int index,
                                                     const RemoteCloudFile &rf,
                                                     const QByteArray &httpBody,
                                                     quint32 transferSize,
                                                     quint32 rawSize,
                                                     const QByteArray &expectedSha1,
                                                     quint64 timestampSecs) {
    if (!isSessionCurrent(token))
        return;

    auto decryptAndFinish = [this, token, index, rf, httpBody, transferSize, rawSize, expectedSha1, timestampSecs]() {
        if (!isSessionCurrent(token))
            return;
        QByteArray decrypted;
        QString decErr;
        if (!SteamCmSocket::steamSymmetricDecrypt(httpBody, m_session->encryptionKey32, decrypted, &decErr)) {
            CloudSyncResult res;
            res.appId = m_session->game.appId;
            res.status = CloudSyncStatus::Error;
            res.ok = false;
            res.backupSnapshotId = m_session->backupSnapshotId;
            res.message = QStringLiteral("Decryption failed for %1: %2").arg(rf.cloudPath, decErr);
            finishSession(token, res, CloudSyncStatus::Error, res.message);
            return;
        }

        QByteArray finalBytes = decrypted;
        const bool alreadyMatchesSha =
            (!expectedSha1.isEmpty() && computeSha1Raw(finalBytes) == expectedSha1);
        if (!alreadyMatchesSha &&
            ((transferSize != rawSize && rawSize > 0) || looksLikeCompressedPayload(decrypted))) {
            QByteArray decomp;
            QString decompErr;
            if (!SteamCmSocket::decompressPayload(decrypted, decomp, &decompErr)) {
                CloudSyncResult res;
                res.appId = m_session->game.appId;
                res.status = CloudSyncStatus::Error;
                res.ok = false;
                res.backupSnapshotId = m_session->backupSnapshotId;
                res.message = QStringLiteral("Post-decrypt decompression failed for %1: %2").arg(rf.cloudPath, decompErr);
                finishSession(token, res, CloudSyncStatus::Error, res.message);
                return;
            }
            finalBytes = std::move(decomp);
        }

        finalizeDownloadedFile(token, index, rf, finalBytes, expectedSha1, timestampSecs);
    };

    if (m_session->encryptionKey32.size() == 32) {
        decryptAndFinish();
        return;
    }

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.GetClientEncryptionKey#1"),
        {},
        [self, token, decryptAndFinish](int eResult, const QString &errMsg, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult != 1) {
                CloudSyncResult res;
                res.appId = self->m_session->game.appId;
                res.status = CloudSyncStatus::Error;
                res.ok = false;
                res.backupSnapshotId = self->m_session->backupSnapshotId;
                res.message = formatErrorFromEResult(QStringLiteral("GetClientEncryptionKey"), eResult, errMsg);
                self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                return;
            }

            QByteArray key;
            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 1 && f.wireType == 2)
                    key = f.bytesVal;
            }
            if (key.size() != 32) {
                CloudSyncResult res;
                res.appId = self->m_session->game.appId;
                res.status = CloudSyncStatus::Error;
                res.ok = false;
                res.backupSnapshotId = self->m_session->backupSnapshotId;
                res.message = QStringLiteral("Steam Cloud returned invalid encryption key size");
                self->finishSession(token, res, CloudSyncStatus::Error, res.message);
                return;
            }

            self->m_session->encryptionKey32 = std::move(key);
            decryptAndFinish();
        },
        m_timeoutMs);
}

void SteamCloudManager::finalizeDownloadedFile(quint64 token,
                                               int index,
                                               const RemoteCloudFile &rf,
                                               const QByteArray &rawBytes,
                                               const QByteArray &expectedSha1,
                                               quint64 timestampSecs) {
    if (!isSessionCurrent(token))
        return;

    const QByteArray actualSha1 = computeSha1Raw(rawBytes);
    if (!expectedSha1.isEmpty() && actualSha1 != expectedSha1) {
        CloudSyncResult res;
        res.appId = m_session->game.appId;
        res.status = CloudSyncStatus::Error;
        res.ok = false;
        res.backupSnapshotId = m_session->backupSnapshotId;
        res.message = QStringLiteral("SHA-1 verification failed for %1").arg(rf.cloudPath);
        finishSession(token, res, CloudSyncStatus::Error, res.message);
        return;
    }

    QString writeErr;
    if (!writeFileAtomically(rf.mappedLocalPath, rawBytes, static_cast<qint64>(timestampSecs), &writeErr)) {
        CloudSyncResult res;
        res.appId = m_session->game.appId;
        res.status = CloudSyncStatus::Error;
        res.ok = false;
        res.backupSnapshotId = m_session->backupSnapshotId;
        res.message = QStringLiteral("Failed writing save file %1: %2").arg(rf.cloudPath, writeErr);
        finishSession(token, res, CloudSyncStatus::Error, res.message);
        return;
    }

    CloudLocalFile updated;
    updated.cloudPath = rf.cloudPath;
    updated.localPath = rf.mappedLocalPath;
    updated.sha1Hex = QString::fromLatin1(actualSha1.toHex());
    updated.sizeBytes = rawBytes.size();
    updated.mtimeSecs = static_cast<qint64>(timestampSecs);
    updated.platformsToSync = rf.platformsToSync;
    m_session->localFiles.insert(SteamCloudPaths::cloudLookupKey(rf.cloudPath), std::move(updated));

    ++m_session->downloadedCount;
    ++m_session->completedOps;
    executeNextDownload(token, index + 1);
}

void SteamCloudManager::applyLocalDeletions(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;

    // Defense-in-depth invariant: NEVER delete a physical local save file that was just downloaded
    // or is still mapped by any active remote cloud file!
    QSet<QString> protectedLocalPaths;
    auto markProtected = [&protectedLocalPaths](const QString &p) {
        if (p.trimmed().isEmpty())
            return;
        const QString clean = QDir::cleanPath(p);
        protectedLocalPaths.insert(clean);
        const QString canon = QFileInfo(clean).canonicalFilePath();
        if (!canon.isEmpty())
            protectedLocalPaths.insert(canon);
    };
    for (const RemoteCloudFile &rf : s.toDownload)
        markProtected(rf.mappedLocalPath);
    for (auto it = s.remoteFiles.constBegin(); it != s.remoteFiles.constEnd(); ++it)
        markProtected(it->mappedLocalPath);

    for (const QString &lookupKey : s.toDeleteLocalCloudPaths) {
        auto lit = s.localFiles.find(lookupKey);
        if (lit != s.localFiles.end()) {
            const QString cleanLocal = QDir::cleanPath(lit->localPath);
            const QString canonLocal = QFileInfo(cleanLocal).canonicalFilePath();
            if (protectedLocalPaths.contains(cleanLocal) ||
                (!canonLocal.isEmpty() && protectedLocalPaths.contains(canonLocal))) {
                qWarning() << "[DuoSteam] Refusing to delete protected local save file:" << cleanLocal
                           << "key=" << lookupKey;
            } else if (QFileInfo::exists(cleanLocal)) {
                QFile::remove(cleanLocal);
                ++s.deletedLocalCount;
                s.localFiles.erase(lit);
            } else {
                s.localFiles.erase(lit);
            }
        }
        ++s.completedOps;
    }

    startUploadBatchPhase(token);
}

void SteamCloudManager::startUploadBatchPhase(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;

    // Deduplicate upload & delete lists by Valve's case-insensitive cloud key space and physical localPath
    // to prevent EResult=29 (DuplicateRequest) in BeginAppUploadBatch / ClientBeginFileUpload.
    {
        QVector<CloudLocalFile> uniqueUploads;
        uniqueUploads.reserve(s.toUpload.size());
        QSet<QString> seenUploadKeys;
        QSet<QString> seenUploadLocals;
        for (CloudLocalFile lf : s.toUpload) {
            lf.cloudPath = SteamCloudPaths::canonicalizeCloudPath(lf.cloudPath);
            const QString key = SteamCloudPaths::cloudLookupKey(lf.cloudPath);
            const QString cleanLocal = QDir::cleanPath(lf.localPath);
            if (key.isEmpty() || seenUploadKeys.contains(key) || seenUploadLocals.contains(cleanLocal))
                continue;
            const auto cit = s.remoteFiles.constFind(key);
            if (cit != s.remoteFiles.constEnd() && !cit->cloudPath.isEmpty())
                lf.cloudPath = cit->cloudPath;
            seenUploadKeys.insert(key);
            seenUploadLocals.insert(cleanLocal);
            uniqueUploads.append(std::move(lf));
        }
        s.toUpload = std::move(uniqueUploads);

        QVector<QString> uniqueDeletes;
        uniqueDeletes.reserve(s.toDeleteCloudPaths.size());
        QSet<QString> seenDeleteKeys;
        for (const QString &rawDel : s.toDeleteCloudPaths) {
            const QString delPath = SteamCloudPaths::canonicalizeCloudPath(rawDel);
            const QString key = SteamCloudPaths::cloudLookupKey(delPath);
            if (key.isEmpty() || seenUploadKeys.contains(key) || seenDeleteKeys.contains(key))
                continue;
            seenDeleteKeys.insert(key);
            const auto cit = s.remoteFiles.constFind(key);
            uniqueDeletes.append((cit != s.remoteFiles.constEnd() && !cit->cloudPath.isEmpty()) ? cit->cloudPath : delPath);
        }
        s.toDeleteCloudPaths = std::move(uniqueDeletes);
    }

    if (s.toUpload.isEmpty() && s.toDeleteCloudPaths.isEmpty()) {
        if (s.mode == SyncMode::PostExit) {
            QByteArray exitBody;
            pbAppendVarintField(exitBody, 1, s.game.appId);
            pbAppendVarintField(exitBody, 2, m_cm->clientInstanceId());
            pbAppendBoolField(exitBody, 3, true);
            pbAppendBoolField(exitBody, 4, false);
            m_cm->sendServiceNotification(QStringLiteral("Cloud.SignalAppExitSyncDone#1"), exitBody);
        }
        finalizeSyncedBaselinesAndComplete(token);
        return;
    }

    // Quota preflight check
    const qint64 effectiveQuotaMax = (s.quotaMaxBytes > 0) ? s.quotaMaxBytes : s.ufs.quotaBytes;
    const int effectiveMaxFiles = (s.quotaMaxFiles > 0) ? s.quotaMaxFiles : s.ufs.maxNumFiles;
    if (effectiveQuotaMax > 0) {
        qint64 projectedBytes = 0;
        for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it)
            projectedBytes += it->sizeBytes;
        if (projectedBytes > effectiveQuotaMax) {
            CloudSyncResult res;
            res.appId = s.game.appId;
            res.status = CloudSyncStatus::Error;
            res.ok = false;
            res.message = QStringLiteral("Steam Cloud quota full");
            finishSession(token, res, CloudSyncStatus::Error, res.message);
            return;
        }
    }
    if (effectiveMaxFiles > 0 && static_cast<int>(s.localFiles.size()) > effectiveMaxFiles) {
        CloudSyncResult res;
        res.appId = s.game.appId;
        res.status = CloudSyncStatus::Error;
        res.ok = false;
        res.message = QStringLiteral("Steam Cloud max file count exceeded");
        finishSession(token, res, CloudSyncStatus::Error, res.message);
        return;
    }

    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, s.game.appId);
    pbAppendString(reqBody, 2, QStringLiteral("DuoSteam"));
    for (const CloudLocalFile &lf : s.toUpload)
        pbAppendString(reqBody, 3, lf.cloudPath);
    for (const QString &delPath : s.toDeleteCloudPaths)
        pbAppendString(reqBody, 4, delPath);
    pbAppendVarintField(reqBody, 5, m_cm->clientInstanceId());
    pbAppendVarintField(reqBody, 6, 0); // app_build_id

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.BeginAppUploadBatch#1"),
        reqBody,
        [self, token](int eResult, const QString &errMsg, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult != 1) {
                const bool quotaFull = isQuotaExceededEResult(eResult);
                const QString msg = quotaFull
                                        ? QStringLiteral("Steam Cloud quota full")
                                        : formatErrorFromEResult(QStringLiteral("BeginAppUploadBatch"), eResult, errMsg);
                const CloudSyncStatus st = (quotaFull || isAuthFailureEResult(eResult))
                                               ? CloudSyncStatus::Error
                                               : CloudSyncStatus::PendingUpload;
                CloudSyncResult res;
                res.appId = self->m_session->game.appId;
                res.status = st;
                res.ok = false;
                res.message = msg;
                self->finishSession(token, res, st, msg);
                return;
            }

            quint64 batchId = 0;
            quint64 changeNum = 0;
            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 1 && f.wireType == 0)
                    batchId = f.varintVal;
                else if (f.fieldNum == 4 && f.wireType == 0)
                    changeNum = f.varintVal;
            }
            if (batchId == 0) {
                CloudSyncResult res;
                res.appId = self->m_session->game.appId;
                res.status = CloudSyncStatus::PendingUpload;
                res.ok = false;
                res.message = QStringLiteral("Steam Cloud returned empty upload batch_id");
                self->finishSession(token, res, CloudSyncStatus::PendingUpload, res.message);
                return;
            }

            self->m_session->activeBatchId = batchId;
            if (changeNum > 0)
                self->m_session->cloudChangeNumber = changeNum;
            self->executeNextUploadFile(token, 0);
        },
        m_timeoutMs);
}

void SteamCloudManager::executeNextUploadFile(quint64 token, int index) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    if (index >= s.toUpload.size()) {
        executeNextCloudDelete(token, 0);
        return;
    }

    CloudLocalFile lf = s.toUpload.at(index);
    Q_EMIT syncProgress(s.game.appId,
                        QStringLiteral("Uploading %1 (%2/%3)...")
                            .arg(QFileInfo(lf.localPath).fileName())
                            .arg(s.completedOps + 1)
                            .arg(std::max(1, s.totalOps)),
                        s.completedOps,
                        s.totalOps);

    QFile f(lf.localPath);
    if (!f.open(QIODevice::ReadOnly)) {
        completeUploadBatch(token, false, QStringLiteral("Failed reading local save file: %1").arg(lf.localPath));
        return;
    }
    const QByteArray rawBytes = f.readAll();
    f.close();
    const QByteArray sha1Raw = computeSha1Raw(rawBytes);
    lf.sizeBytes = rawBytes.size();
    lf.sha1Hex = QString::fromLatin1(sha1Raw.toHex());

    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, s.game.appId);
    pbAppendVarintField(reqBody, 2, static_cast<quint64>(rawBytes.size())); // file_size
    pbAppendVarintField(reqBody, 3, static_cast<quint64>(rawBytes.size())); // raw_file_size
    pbAppendBytes(reqBody, 4, sha1Raw);                                     // file_sha (20B)
    pbAppendVarintField(reqBody, 5, static_cast<quint64>(std::max<qint64>(0, lf.mtimeSecs)));
    pbAppendString(reqBody, 6, lf.cloudPath);
    pbAppendVarintField(reqBody, 7, lf.platformsToSync);
    pbAppendVarintField(reqBody, 9, m_cm->cellId());
    pbAppendBoolField(reqBody, 10, false); // can_encrypt
    pbAppendBoolField(reqBody, 11, false); // is_shared_file
    pbAppendVarintField(reqBody, 13, s.activeBatchId);

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.ClientBeginFileUpload#1"),
        reqBody,
        [self, token, index, lf, rawBytes, sha1Raw](int eResult, const QString &errMsg, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;
            if (eResult != 1) {
                qWarning() << "[DuoSteam] ClientBeginFileUpload failed:" << lf.cloudPath
                           << "appId=" << self->m_session->game.appId
                           << "batchId=" << self->m_session->activeBatchId
                           << "size=" << rawBytes.size()
                           << "eResult=" << eResult << errMsg;
                const bool quotaFull = isQuotaExceededEResult(eResult);
                const QString msg = quotaFull
                                        ? QStringLiteral("Steam Cloud quota full")
                                        : formatErrorFromEResult(QStringLiteral("ClientBeginFileUpload"), eResult, errMsg);
                self->completeUploadBatch(token, false, msg, quotaFull);
                return;
            }

            QVector<UploadBlockReq> blocks;
            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 2 && f.wireType == 2) {
                    UploadBlockReq blk;
                    for (const PbField &bf : pbDecodeMessage(f.bytesVal)) {
                        if (bf.fieldNum == 1 && bf.wireType == 2)
                            blk.urlHost = QString::fromUtf8(bf.bytesVal);
                        else if (bf.fieldNum == 2 && bf.wireType == 2)
                            blk.urlPath = QString::fromUtf8(bf.bytesVal);
                        else if (bf.fieldNum == 3 && bf.wireType == 0)
                            blk.useHttps = (bf.varintVal != 0);
                        else if (bf.fieldNum == 4 && bf.wireType == 0)
                            blk.httpMethod = static_cast<int>(static_cast<qint32>(bf.varintVal));
                        else if (bf.fieldNum == 5 && bf.wireType == 2) {
                            QString hk;
                            QString hv;
                            for (const PbField &hf : pbDecodeMessage(bf.bytesVal)) {
                                if (hf.fieldNum == 1 && hf.wireType == 2)
                                    hk = QString::fromUtf8(hf.bytesVal);
                                else if (hf.fieldNum == 2 && hf.wireType == 2)
                                    hv = QString::fromUtf8(hf.bytesVal);
                            }
                            if (!hk.isEmpty())
                                blk.headers.append(qMakePair(hk, hv));
                        } else if (bf.fieldNum == 6 && bf.wireType == 0) {
                            blk.blockOffset = bf.varintVal;
                        } else if (bf.fieldNum == 7 && bf.wireType == 0) {
                            blk.blockLength = static_cast<quint32>(bf.varintVal);
                        } else if (bf.fieldNum == 8 && bf.wireType == 2) {
                            blk.explicitBody = bf.bytesVal;
                        }
                    }
                    if (!blk.urlHost.isEmpty())
                        blocks.append(std::move(blk));
                }
            }

            if (blocks.isEmpty()) {
                // Server already has this SHA-1 deduplicated on CDN; commit immediately.
                self->commitSingleUpload(token, index, lf, sha1Raw, true);
                return;
            }

            self->executeUploadBlocks(token, index, lf, rawBytes, sha1Raw, blocks, 0);
        },
        m_timeoutMs);
}

void SteamCloudManager::executeUploadBlocks(quint64 token,
                                            int fileIndex,
                                            const CloudLocalFile &lf,
                                            const QByteArray &rawBytes,
                                            const QByteArray &sha1Raw,
                                            const QVector<UploadBlockReq> &blocks,
                                            int blockIndex) {
    if (!isSessionCurrent(token))
        return;

    if (blockIndex >= blocks.size()) {
        commitSingleUpload(token, fileIndex, lf, sha1Raw, true);
        return;
    }

    const UploadBlockReq &blk = blocks.at(blockIndex);
    QByteArray slice;
    if (!blk.explicitBody.isEmpty()) {
        slice = blk.explicitBody;
    } else if (blk.blockLength > 0 && static_cast<qint64>(blk.blockOffset) <= rawBytes.size()) {
        slice = rawBytes.mid(static_cast<int>(blk.blockOffset), static_cast<int>(blk.blockLength));
    } else if (blk.blockOffset == 0 && blk.blockLength == 0) {
        slice = rawBytes;
    }

    const QUrl cdnUrl(buildCdnUrl(blk.useHttps, blk.urlHost, blk.urlPath));
    QNetworkRequest req(cdnUrl);
    req.setTransferTimeout(std::max(15000, m_timeoutMs));
    bool hasContentLength = false;
    for (const auto &kv : blk.headers) {
        if (kv.first.compare(QLatin1String("Content-Length"), Qt::CaseInsensitive) == 0)
            hasContentLength = true;
        req.setRawHeader(kv.first.toUtf8(), kv.second.toUtf8());
    }
    if (!hasContentLength)
        req.setHeader(QNetworkRequest::ContentLengthHeader, slice.size());

    const QByteArray verb = httpVerbFromSteamMethod(blk.httpMethod);
    QNetworkReply *reply = nullptr;
    if (verb == "PUT") {
        reply = m_nam->put(req, slice);
    } else if (verb == "POST") {
        reply = m_nam->post(req, slice);
    } else {
        auto *buf = new QBuffer();
        buf->setData(slice);
        buf->open(QIODevice::ReadOnly);
        reply = m_nam->sendCustomRequest(req, verb, buf);
        buf->setParent(reply);
    }

    m_activeHttpReply = reply;
    QPointer<SteamCloudManager> self(this);
    connect(reply, &QNetworkReply::finished, this,
            [self, reply, token, fileIndex, lf, rawBytes, sha1Raw, blocks, blockIndex]() {
                const auto netErr = reply->error();
                const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const QString errStr = reply->errorString();
                reply->deleteLater();
                if (!self)
                    return;
                if (self->m_activeHttpReply == reply)
                    self->m_activeHttpReply = nullptr;
                if (!self->isSessionCurrent(token))
                    return;

                if (netErr != QNetworkReply::NoError || httpCode >= 400) {
                    qWarning() << "[DuoSteam] Cloud CDN upload failed:" << lf.cloudPath
                               << "http=" << httpCode << errStr;
                    self->commitSingleUpload(token, fileIndex, lf, sha1Raw, false);
                    return;
                }

                self->executeUploadBlocks(token, fileIndex, lf, rawBytes, sha1Raw, blocks, blockIndex + 1);
            });
}

void SteamCloudManager::commitSingleUpload(quint64 token,
                                           int fileIndex,
                                           const CloudLocalFile &lf,
                                           const QByteArray &sha1Raw,
                                           bool transferSucceeded) {
    if (!isSessionCurrent(token))
        return;

    QByteArray reqBody;
    pbAppendBoolField(reqBody, 1, transferSucceeded);
    pbAppendVarintField(reqBody, 2, m_session->game.appId);
    pbAppendBytes(reqBody, 3, sha1Raw);
    pbAppendString(reqBody, 4, lf.cloudPath);

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.ClientCommitFileUpload#1"),
        reqBody,
        [self, token, fileIndex, lf, sha1Raw, transferSucceeded](int eResult, const QString &errMsg, const QByteArray &respBody) {
            if (!self || !self->isSessionCurrent(token))
                return;

            bool fileCommitted = false;
            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 1 && f.wireType == 0)
                    fileCommitted = (f.varintVal != 0);
            }

            if (!transferSucceeded || eResult != 1 || !fileCommitted) {
                const QString msg = !transferSucceeded
                                        ? QStringLiteral("CDN upload failed for %1").arg(lf.cloudPath)
                                        : formatErrorFromEResult(QStringLiteral("ClientCommitFileUpload"), eResult, errMsg);
                self->completeUploadBatch(token, false, msg);
                return;
            }

            // Update remote & local mirrors in session so baseline calculation reflects newly uploaded file.
            const QString lookupKey = SteamCloudPaths::cloudLookupKey(lf.cloudPath);
            RemoteCloudFile rf;
            rf.cloudPath = lf.cloudPath;
            rf.fileName = QFileInfo(lf.localPath).fileName();
            rf.sha1Raw = sha1Raw;
            rf.sha1Hex = QString::fromLatin1(sha1Raw.toHex());
            rf.rawFileSize = lf.sizeBytes;
            rf.timestampSecs = lf.mtimeSecs;
            rf.persistState = 0;
            rf.platformsToSync = lf.platformsToSync;
            rf.machineName = QStringLiteral("DuoSteam");
            rf.mappedLocalPath = lf.localPath;
            self->m_session->remoteFiles.insert(lookupKey, std::move(rf));
            self->m_session->localFiles.insert(lookupKey, lf);

            ++self->m_session->uploadedCount;
            ++self->m_session->completedOps;
            self->executeNextUploadFile(token, fileIndex + 1);
        },
        m_timeoutMs);
}

void SteamCloudManager::executeNextCloudDelete(quint64 token, int index) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    if (index >= s.toDeleteCloudPaths.size()) {
        completeUploadBatch(token, true, {});
        return;
    }

    const QString cloudPath = s.toDeleteCloudPaths.at(index);
    Q_EMIT syncProgress(s.game.appId,
                        QStringLiteral("Removing deleted save %1 (%2/%3)...")
                            .arg(QFileInfo(cloudPath).fileName())
                            .arg(s.completedOps + 1)
                            .arg(std::max(1, s.totalOps)),
                        s.completedOps,
                        s.totalOps);

    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, s.game.appId);
    pbAppendString(reqBody, 2, cloudPath);
    pbAppendBoolField(reqBody, 3, true); // is_explicit_delete
    pbAppendVarintField(reqBody, 4, s.activeBatchId);

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.ClientDeleteFile#1"),
        reqBody,
        [self, token, index, cloudPath](int eResult, const QString &errMsg, const QByteArray &) {
            if (!self || !self->isSessionCurrent(token))
                return;
            // EResult 8 (InvalidParam) / 9 (FileNotFound) means already deleted on cloud -> treat as success.
            if (eResult != 1 && eResult != 8 && eResult != 9) {
                self->completeUploadBatch(token, false,
                                          formatErrorFromEResult(QStringLiteral("ClientDeleteFile"), eResult, errMsg));
                return;
            }
            self->m_session->remoteFiles.remove(SteamCloudPaths::cloudLookupKey(cloudPath));
            ++self->m_session->deletedCloudCount;
            ++self->m_session->completedOps;
            self->executeNextCloudDelete(token, index + 1);
        },
        m_timeoutMs);
}

void SteamCloudManager::completeUploadBatch(quint64 token, bool success, const QString &errorMsg, bool quotaExceeded) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    const quint32 appId = s.game.appId;
    const quint64 batchId = s.activeBatchId;
    s.activeBatchId = 0;

    QByteArray reqBody;
    pbAppendVarintField(reqBody, 1, appId);
    pbAppendVarintField(reqBody, 2, batchId);
    pbAppendVarintField(reqBody, 3, success ? 1u : 2u); // 1 = OK, 2 = Fail (atomic rollback!)

    QPointer<SteamCloudManager> self(this);
    m_cm->callServiceMethod(
        QStringLiteral("Cloud.CompleteAppUploadBatchBlocking#1"),
        reqBody,
        [self, token, success, errorMsg, quotaExceeded](int eResult, const QString &completeErr, const QByteArray &) {
            if (!self || !self->isSessionCurrent(token))
                return;

            const quint32 curAppId = self->m_session->game.appId;
            const bool overallOk = success && (eResult == 1);

            if (self->m_session->mode == SyncMode::PostExit) {
                QByteArray exitBody;
                pbAppendVarintField(exitBody, 1, curAppId);
                pbAppendVarintField(exitBody, 2, self->m_cm->clientInstanceId());
                pbAppendBoolField(exitBody, 3, overallOk);
                pbAppendBoolField(exitBody, 4, true);
                self->m_cm->sendServiceNotification(QStringLiteral("Cloud.SignalAppExitSyncDone#1"), exitBody);
            }

            if (!overallOk) {
                const bool isQuota = quotaExceeded || isQuotaExceededEResult(eResult);
                const CloudSyncStatus st = isQuota ? CloudSyncStatus::Error : CloudSyncStatus::PendingUpload;
                const QString msg = !errorMsg.isEmpty()
                                        ? errorMsg
                                        : formatErrorFromEResult(QStringLiteral("CompleteAppUploadBatchBlocking"), eResult, completeErr);
                CloudSyncResult res;
                res.appId = curAppId;
                res.status = st;
                res.ok = false;
                res.backupSnapshotId = self->m_session->backupSnapshotId;
                res.message = msg;
                self->finishSession(token, res, st, msg);
                return;
            }

            self->finalizeSyncedBaselinesAndComplete(token);
        },
        m_timeoutMs);
}

void SteamCloudManager::finalizeSyncedBaselinesAndComplete(quint64 token) {
    if (!isSessionCurrent(token))
        return;

    auto &s = *m_session;
    const quint32 appId = s.game.appId;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();

    // Build updated SQLite baselines for all files currently in sync (L == C),
    // and preserve existing baseline entries for any files intentionally skipped by direction filter.
    QVector<CloudFileBaseline> newBaselines;
    qint64 totalUsedBytes = 0;
    QSet<QString> recorded;

    for (auto it = s.localFiles.constBegin(); it != s.localFiles.constEnd(); ++it) {
        totalUsedBytes += it->sizeBytes;
        const auto cit = s.remoteFiles.constFind(it.key());
        if (cit != s.remoteFiles.constEnd() && cit->sha1Hex == it->sha1Hex) {
            CloudFileBaseline b;
            b.appId = appId;
            b.cloudPath = cit->cloudPath.isEmpty() ? it->cloudPath : cit->cloudPath;
            b.localPath = it->localPath;
            b.baselineSha1 = it->sha1Hex;
            b.baselineSize = it->sizeBytes;
            b.baselineMtime = it->mtimeSecs;
            b.lastSyncedEpochMs = nowMs;
            newBaselines.append(std::move(b));
            recorded.insert(it.key());
        }
    }

    // Preserve previous baselines for files that weren't part of this unidirectional pass.
    for (auto it = s.baselines.constBegin(); it != s.baselines.constEnd(); ++it) {
        if (recorded.contains(it.key()))
            continue;
        const bool stillLocal = s.localFiles.contains(it.key());
        const bool stillRemote = s.remoteFiles.contains(it.key());
        if (stillLocal && stillRemote)
            newBaselines.append(it.value());
    }

    if (m_lib)
        m_lib->replaceCloudFileBaselines(appId, newBaselines);

    CloudSyncResult res;
    res.appId = appId;
    res.status = CloudSyncStatus::Synced;
    res.ok = true;
    res.downloadedCount = s.downloadedCount;
    res.uploadedCount = s.uploadedCount;
    res.deletedLocalCount = s.deletedLocalCount;
    res.deletedCloudCount = s.deletedCloudCount;
    res.mappedCloudFileCount = static_cast<int>(s.remoteFiles.size());
    res.backupSnapshotId = s.backupSnapshotId;
    res.pendingRemoteMachines = s.pendingRemoteMachines;

    QStringList summaryParts;
    if (res.downloadedCount > 0)
        summaryParts << QStringLiteral("%1 downloaded").arg(res.downloadedCount);
    if (res.uploadedCount > 0)
        summaryParts << QStringLiteral("%1 uploaded").arg(res.uploadedCount);
    if (res.deletedLocalCount > 0)
        summaryParts << QStringLiteral("%1 local removed").arg(res.deletedLocalCount);
    if (res.deletedCloudCount > 0)
        summaryParts << QStringLiteral("%1 cloud removed").arg(res.deletedCloudCount);
    res.message = summaryParts.isEmpty()
                      ? QStringLiteral("Cloud saves up to date")
                      : QStringLiteral("Cloud synced (%1)").arg(summaryParts.join(QStringLiteral(", ")));

    s.quotaUsedBytes = std::max(s.quotaUsedBytes, totalUsedBytes);
    finishSession(token, res, CloudSyncStatus::Synced, res.message);
}

void SteamCloudManager::finishSession(quint64 token,
                                      CloudSyncResult result,
                                      CloudSyncStatus persistStatus,
                                      const QString &detail) {
    if (!isSessionCurrent(token))
        return;

    const ActiveSession finished = *m_session;
    m_session.reset();

    CloudGameState st = finished.prevState;
    st.appId = finished.game.appId;
    if (!finished.pathCtx.steamId64.isEmpty())
        st.steamId64 = finished.pathCtx.steamId64;
    if (finished.cloudChangeNumber > 0)
        st.lastChangeNumber = finished.cloudChangeNumber;
    if (persistStatus == CloudSyncStatus::Synced || persistStatus == CloudSyncStatus::Unsupported)
        st.lastSyncEpochMs = QDateTime::currentMSecsSinceEpoch();
    st.status = persistStatus;
    st.statusDetail = detail;
    if (finished.quotaUsedBytes > 0 || persistStatus == CloudSyncStatus::Synced)
        st.quotaUsedBytes = finished.quotaUsedBytes;
    if (finished.quotaMaxBytes > 0)
        st.quotaMaxBytes = finished.quotaMaxBytes;
    else if (finished.ufs.quotaBytes > 0)
        st.quotaMaxBytes = finished.ufs.quotaBytes;
    if (!finished.remoteFiles.isEmpty() || persistStatus == CloudSyncStatus::Synced)
        st.fileCount = static_cast<int>(finished.remoteFiles.size());

    setAndPersistState(st);
    Q_EMIT syncFinished(result.appId, result);
}

bool SteamCloudManager::writeFileAtomically(const QString &destPath,
                                            const QByteArray &data,
                                            qint64 mtimeSecs,
                                            QString *errorOut) {
    if (errorOut)
        errorOut->clear();
    if (destPath.trimmed().isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Empty destination path");
        return false;
    }

    const QString parentDir = QFileInfo(destPath).absolutePath();
    if (!QDir().mkpath(parentDir)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create parent directory: %1").arg(parentDir);
        return false;
    }

    const QString tmpPath = destPath + QStringLiteral(".duocloud.tmp");
    QFile f(tmpPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to open temp file: %1").arg(f.errorString());
        return false;
    }

    if (!data.isEmpty() && f.write(data) != data.size()) {
        const QString err = f.errorString();
        f.close();
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QStringLiteral("Short write to temp file: %1").arg(err);
        return false;
    }

    if (!f.flush()) {
        const QString err = f.errorString();
        f.close();
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QStringLiteral("Flush failed: %1").arg(err);
        return false;
    }

#if defined(__linux__)
    const int fd = f.handle();
    if (fd >= 0 && ::fsync(fd) != 0) {
        f.close();
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QStringLiteral("fsync failed for temp file");
        return false;
    }
#endif
    f.close();

#if defined(__linux__)
    const QByteArray tmpNative = QFile::encodeName(tmpPath);
    const QByteArray dstNative = QFile::encodeName(destPath);
    if (::rename(tmpNative.constData(), dstNative.constData()) != 0) {
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QStringLiteral("Atomic rename failed for %1").arg(destPath);
        return false;
    }
    if (mtimeSecs > 0) {
        struct timespec ts[2];
        ts[0].tv_sec = static_cast<time_t>(mtimeSecs);
        ts[0].tv_nsec = 0;
        ts[1].tv_sec = static_cast<time_t>(mtimeSecs);
        ts[1].tv_nsec = 0;
        ::utimensat(AT_FDCWD, dstNative.constData(), ts, 0);
    }
#else
    QFile::remove(destPath);
    if (!QFile::rename(tmpPath, destPath)) {
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QStringLiteral("Rename failed for %1").arg(destPath);
        return false;
    }
    Q_UNUSED(mtimeSecs);
#endif
    return true;
}

} // namespace duosteam
