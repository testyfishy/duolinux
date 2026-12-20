#pragma once

#include "steam_library.h"
#include "steam_models.h"

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVector>

#include <functional>

class QNetworkAccessManager;

namespace duosteam {

class SteamCmSocket;

// 100% QR-Only Steam IAuthenticationService client (P1A), 0600 AES-256-GCM session.vault (P1B),
// zero-secret DepotDownloader v3.4.0 tmpfs account.config bridge (P1C), and dynamic-affinity
// persistent SQLite download queue with statvfs preflight, byte-delta speed & verify (P4A/P4B).
class SteamAuthDepotManager : public QObject {
    Q_OBJECT
public:
    explicit SteamAuthDepotManager(SteamLibrary *lib, QObject *parent = nullptr);
    ~SteamAuthDepotManager() override;

    // Auto-detects installed headless downloader (DepotDownloader / custom config override).
    QString resolveDepotDownloaderBinary() const;
    bool isDepotDownloaderAvailable() const;

    // Configurable Steam Auth/WebAPI base URL (defaults to SteamLibrary config / https://api.steampowered.com;
    // override in selftests to point at mock_steam_server.py).
    void setAuthApiBaseUrl(const QString &baseUrl);
    QString authApiBaseUrl() const;
    void setCmWsUrlOverride(const QString &wsUrl);
    QString cmWsUrlOverride() const { return m_cmWsUrlOverride; }

    // 100% QR-Only Steam Authentication Lifecycle (P1A + P1B)
    void beginQrAuth();
    void cancelQrAuth();
    bool isQrAuthInProgress() const { return m_qrAuthActive; }
    QrAuthChallenge activeQrChallenge() const { return m_activeChallenge; }

    // Session state & Hard Login Gate query
    bool isSignedIn() const;
    bool isOfflineCachedSession() const;
    QString sessionNotice() const { return m_sessionNotice; }
    void restoreOrValidateSession();
    void signOut();

    // Returns true iff JWT payload 'aud' claim contains "client" (k_EAuthTokenPlatformType_SteamClient).
    // Legacy web-only ("web") tokens are rejected by Steam CM / DepotDownloader.
    static bool isSteamClientRefreshToken(const QString &jwt);

    // Masks JWTs and secret token strings before logging or storing DepotDownloader error lines.
    static QString sanitizeDownloaderLogLine(const QString &line);

    // Encodes text into a 2D QR module matrix via runtime dlopen("libqrencode.so.4").
    static bool encodeQrMatrix(const QString &text, int &outWidth, QByteArray &outModules);

    // Encodes raw protobuf bytes as an application/x-www-form-urlencoded
    // input_protobuf_encoded=... body with '+', '/', and '=' percent-encoded (%2B/%2F/%3D).
    static QByteArray encodeProtobufFormBody(const QByteArray &pbBytes);

    // Syncs owned Steam library via IPlayerService/GetOwnedGames/v1/?access_token=... (zero WebAPI key!)
    void syncOwnedLibrary();

    // Multi-game Persistent Depot Downloads Queue (P4A + P4B)
    QString enqueueDownload(quint32 appId, const QString &title, const QString &customTargetDir = {});
    QString verifyGame(quint32 appId, const QString &title = {}, const QString &customTargetDir = {});
    bool pauseDownload(const QString &jobId);
    bool resumeDownload(const QString &jobId);
    bool cancelDownload(const QString &jobId);
    void clearFinishedDownloads();

    // Dynamic core affinity hook: unpinned (0-7) when idle, A53 (0-3) while a game is running!
    void setGameRunning(bool running);
    bool isGameRunning() const { return m_gameRunning; }

    // Vault & disk preflight helpers
    static QString sessionVaultPath();
    static qint64 freeBytesForPath(const QString &dirPath);

    QVector<DownloadQueueItem> queue() const { return m_queue; }
    bool hasActiveDownload() const;
    bool keepAwakeActive() const { return m_keepAwakeActive; }

Q_SIGNALS:
    void qrChallengeReady(const QrAuthChallenge &challenge);
    void qrChallengeExpired();
    void qrPollCompleted(int httpStatus, int eResult, bool hadRemoteInteraction);
    void authStatusChanged(bool authenticated, const QString &statusMessage);
    void signedOut();
    void sessionExpired(const QString &reason);
    void librarySyncFinished(bool ok, int gameCount, const QString &message);
    void queueChanged();
    void downloadCompleted(quint32 appId, const QString &installDir, const QString &exePath);
    void downloadFailed(quint32 appId, const QString &errorMsg);
    void keepAwakeStateChanged(bool active);

private:
    friend class DuoSteamSelfTest;
    friend class SteamCloudManager;

    // Narrow in-memory credential accessor strictly for SteamCloudManager CM logon (never logged).
    bool cmCredentials(QString &outSteamId64,
                       QString &outAccountName,
                       QString &outRefreshToken) const;
    bool isTokenRefreshInFlight() const { return m_refreshInFlight; }
    void waitForTokenRefreshIfNeeded(std::function<void()> onReady);
    void notifyCmAuthRejected(int eResult, const QString &reason);

    // Native Steam IAuthenticationService / CM RPC helpers
    void pollQrAuthStatus();
    void refreshAccessTokenAsync(bool isStartupValidation, std::function<void(bool)> onFinished = {});
    void onAuthCmLoggedOn();
    void onAuthCmLogonFailed(int eResult, const QString &errorMsg);
    void onAuthCmDisconnected(const QString &reason);
    void completeTokenRefreshCallbacks(bool ok);
    void handleGenuineSessionRevocation(const QString &reason);
    void fetchPlayerSummaryAsync(bool refreshedAfter401 = false);
    void completeSignIn(const QString &accountName,
                        const QString &refreshToken,
                        const QString &accessToken);
    void wipeSessionVaultAndMemory();

    // Encrypted 0600 AES-256-GCM session.vault persistence (P1B)
    bool saveSessionVault() const;
    void triggerRealSteamAuthBridgeAsync() const;
    bool loadSessionVault(QString &outRefreshToken,
                          QString &outAccessToken,
                          SteamAccountState &outAccount) const;

    // Zero-secret tmpfs IsolatedStorage account.config bridge for DepotDownloader v3.4.0 (P1C)
    QString prepareTmpfsAccountConfigDir() const;
    void cleanupTmpfsAccountConfigDir() const;
    static QByteArray buildRawDeflateLoginTokensPayload(const QString &accountName,
                                                        const QString &refreshToken);

    // Download queue execution & telemetry (P4A + P4B)
    void loadPersistedQueue();
    void persistJob(const DownloadQueueItem &item);
    void startNextQueuedDownload();
    void stopActiveDownloadProcessAsync(const QString &newStatus, bool cleanupPartialFiles);
    void applyDynamicAffinityToActiveProcess();
    void sampleActiveDownloadSpeed();
    void parseDownloaderOutputLine(const QString &line);
    void updateKeepAwakeState();
    QStringList buildDownloaderArgs(const DownloadQueueItem &item) const;
    void performLibrarySyncRequest(int retryAttempt, bool refreshedAfter401 = false);
    void finishLibrarySync(const QVector<SteamGameEntry> &parsedGames, const QString &sourceLabel);
    int indexOfJob(const QString &jobId) const;
    int indexOfActiveJob() const;

    SteamLibrary *m_lib = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<SteamCmSocket> m_authCm;
    QPointer<QProcess> m_dlProc;
    QTimer *m_qrPollTimer = nullptr;
    QTimer *m_speedTimer = nullptr;

    QString m_authApiBaseOverride;
    QString m_cmWsUrlOverride;
    bool m_qrAuthActive = false;
    bool m_qrPollInFlight = false;
    int m_qrAutoRefreshCount = 0;
    int m_qrConsecutiveErrors = 0;
    bool m_qrRemoteInteractionSeen = false;
    QrAuthChallenge m_activeChallenge;

    // In-memory secrets ONLY (never stored in SQLite duosteam.db or passed on CLI)
    QString m_refreshToken;
    QString m_accessToken;
    bool m_signedIn = false;
    bool m_refreshInFlight = false;
    bool m_refreshIsStartup = false;
    QVector<std::function<void(bool)>> m_pendingRefreshCallbacks;
    bool m_syncInFlight = false;
    bool m_gameRunning = false;

    QString m_activeJobId;
    QStringList m_activeJobLogTail;
    QString m_activeJobLastErrorLine;
    QString m_sessionNotice;
    QVector<DownloadQueueItem> m_queue;
    bool m_keepAwakeActive = false;
    qint64 m_lastSpeedSampleMs = 0;
    qint64 m_lastSampleBytes = 0;
    bool m_speedProbeRunning = false;
};

} // namespace duosteam
