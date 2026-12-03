#pragma once

#include "steam_cloud_paths.h"
#include "steam_models.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVector>

#include <memory>

class QNetworkAccessManager;
class QNetworkReply;

namespace duosteam {

class SteamAuthDepotManager;
class SteamCmSocket;
class SteamLibrary;

// High-level 3-way bidirectional Steam Cloud Sync Engine (Stage 2A).
// Orchestrates Steam CM WebSocket auth, PICS UFS discovery + fallback, 3-way SHA-1 diffing,
// mandatory pre-download SaveSnapshotter backups across all 4 runtimes, encrypted/compressed
// CDN downloads with atomic fsync+rename+utimensat writes, and atomic upload/delete batches.
class SteamCloudManager : public QObject {
    Q_OBJECT
public:
    enum class SyncMode {
        PreLaunch = 0,
        PostExit = 1,
        Manual = 2,
        ReadOnlyProbe = 3,
    };
    Q_ENUM(SyncMode)

    enum class ConflictResolution {
        UseCloud = 0,
        KeepLocal = 1,
        Cancel = 2,
    };
    Q_ENUM(ConflictResolution)

    SteamCloudManager(SteamLibrary *lib,
                      SteamAuthDepotManager *authDepot,
                      QObject *parent = nullptr);
    ~SteamCloudManager() override;

    void syncGame(const SteamGameEntry &game, SyncMode mode);
    void resolveConflict(quint32 appId, ConflictResolution choice);
    void cancelActiveSync();

    CloudGameState cachedState(quint32 appId) const;
    bool isSyncing() const;

    // Fallback UFS metadata base URL (defaults to https://api.steamcmd.net; overrideable in selftest).
    void setUfsFallbackBaseUrl(const QString &url);
    QString ufsFallbackBaseUrl() const;

    // Optional CM connect/RPC timeout override (default 10000 ms).
    void setTimeoutMs(int timeoutMs);
    int timeoutMs() const { return m_timeoutMs; }

Q_SIGNALS:
    void syncStarted(quint32 appId, duosteam::SteamCloudManager::SyncMode mode);
    void syncProgress(quint32 appId, const QString &message, int current, int total);
    void conflictDetected(quint32 appId, const duosteam::CloudConflictSummary &summary);
    void syncFinished(quint32 appId, const duosteam::CloudSyncResult &result);
    void gameCloudStateChanged(quint32 appId, const duosteam::CloudGameState &state);

private:
    struct RemoteCloudFile {
        QString cloudPath;
        QString fileName;
        QString pathPrefix;
        QString sha1Hex;
        QByteArray sha1Raw;
        qint64 rawFileSize = 0;
        qint64 timestampSecs = 0;
        quint32 persistState = 0; // 0 = Persisted, 1 = Forgotten, 2 = Deleted
        quint32 platformsToSync = 0xFFFFFFFFu;
        QString machineName;
        bool reuploadRequested = false;
        QString mappedLocalPath;
    };

    struct UploadBlockReq {
        QString urlHost;
        QString urlPath;
        bool useHttps = true;
        int httpMethod = 4; // 4 = PUT
        QVector<QPair<QString, QString>> headers;
        quint64 blockOffset = 0;
        quint32 blockLength = 0;
        QByteArray explicitBody;
    };

    struct ActiveSession {
        quint64 sessionToken = 0;
        SteamGameEntry game;
        SyncMode mode = SyncMode::Manual;
        CloudPathContext pathCtx;
        CloudGameState prevState;
        CloudUfsConfig ufs;
        quint32 ufsChangeNumber = 0;

        quint64 cloudChangeNumber = 0;
        qint64 quotaUsedBytes = 0;
        qint64 quotaMaxBytes = 0;
        int quotaMaxFiles = 0;

        QHash<QString, RemoteCloudFile> remoteFiles;   // keyed by canonical cloudPath
        QHash<QString, CloudLocalFile> localFiles;     // keyed by canonical cloudPath
        QHash<QString, CloudFileBaseline> baselines;   // keyed by canonical cloudPath

        // Planned actions from 3-way diff (or conflict resolution)
        QVector<RemoteCloudFile> toDownload;
        QVector<QString> toDeleteLocalCloudPaths;
        QVector<CloudLocalFile> toUpload;
        QVector<QString> toDeleteCloudPaths;
        QVector<CloudConflictFileInfo> conflicts;
        bool waitingForConflict = false;
        bool isConflictResolution = false;

        // Runtime transfer state
        QByteArray encryptionKey32;
        quint64 activeBatchId = 0;
        int totalOps = 0;
        int completedOps = 0;
        int downloadedCount = 0;
        int uploadedCount = 0;
        int deletedLocalCount = 0;
        int deletedCloudCount = 0;
        QString backupSnapshotId;
        QStringList pendingRemoteMachines;
        QString activeBackupReason = QStringLiteral("pre-cloud-download");
    };

    bool isSessionCurrent(quint64 token) const;
    void setAndPersistState(const CloudGameState &state);
    void finishSession(quint64 token, CloudSyncResult result, CloudSyncStatus persistStatus, const QString &detail);
    void handleOfflineOrConnectFailure(quint64 token, int eResult, const QString &errMsg);

    // State machine steps
    void stepEnsureCmConnected(quint64 token, const QString &steamId64, const QString &accountName, const QString &refreshToken);
    void stepEnsureUfs(quint64 token);
    void stepFetchUfsFromFallback(quint64 token, const CloudUfsCacheEntry &staleCache);
    void stepSignalLaunchIntentIfNeeded(quint64 token);
    void stepFetchQuotaAndChangelist(quint64 token);
    void stepFetchChangelist(quint64 token);
    void stepComputeDiffAndExecute(quint64 token);

    // Execution phases
    void startDownloadAndDeleteLocalPhase(quint64 token);
    void executeNextDownload(quint64 token, int index);
    void fetchEncryptionKeyAndDecrypt(quint64 token,
                                      int index,
                                      const RemoteCloudFile &rf,
                                      const QByteArray &httpBody,
                                      quint32 transferSize,
                                      quint32 rawSize,
                                      const QByteArray &expectedSha1,
                                      quint64 timestampSecs);
    void finalizeDownloadedFile(quint64 token,
                                int index,
                                const RemoteCloudFile &rf,
                                const QByteArray &rawBytes,
                                const QByteArray &expectedSha1,
                                quint64 timestampSecs);
    void applyLocalDeletions(quint64 token);

    void startUploadBatchPhase(quint64 token);
    void executeNextUploadFile(quint64 token, int index);
    void executeUploadBlocks(quint64 token,
                             int fileIndex,
                             const CloudLocalFile &lf,
                             const QByteArray &rawBytes,
                             const QByteArray &sha1Raw,
                             const QVector<UploadBlockReq> &blocks,
                             int blockIndex);
    void commitSingleUpload(quint64 token,
                            int fileIndex,
                            const CloudLocalFile &lf,
                            const QByteArray &sha1Raw,
                            bool transferSucceeded);
    void executeNextCloudDelete(quint64 token, int index);
    void completeUploadBatch(quint64 token, bool success, const QString &errorMsg, bool quotaExceeded = false);
    void finalizeSyncedBaselinesAndComplete(quint64 token);

    static bool writeFileAtomically(const QString &destPath,
                                    const QByteArray &data,
                                    qint64 mtimeSecs,
                                    QString *errorOut = nullptr);

    SteamLibrary *m_lib = nullptr;
    SteamAuthDepotManager *m_authDepot = nullptr;
    SteamCmSocket *m_cm = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_activeHttpReply;

    QString m_ufsFallbackBaseUrl = QStringLiteral("https://api.steamcmd.net");
    int m_timeoutMs = 10000;

    mutable QHash<quint32, CloudGameState> m_stateCache;
    quint64 m_nextSessionToken = 1;
    std::unique_ptr<ActiveSession> m_session;
};

} // namespace duosteam
