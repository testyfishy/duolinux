#pragma once

#include "steam_library.h"
#include "steam_models.h"

#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QVector>

class QNetworkAccessManager;

namespace duosteam {

// Native C++20 Steam WebAPI + Headless Depot Downloader & Active Queue Manager.
// Zero Electron / zero 1.5 GB Steam client required; integrates duoshared::syncDownloadKeepAwakePid().
class SteamAuthDepotManager : public QObject {
    Q_OBJECT
public:
    explicit SteamAuthDepotManager(SteamLibrary *lib, QObject *parent = nullptr);
    ~SteamAuthDepotManager() override;

    // Auto-detects installed headless downloader (DepotDownloader / steamcmd / custom config override).
    QString resolveDepotDownloaderBinary() const;
    bool isDepotDownloaderAvailable() const;

    // Interactive Steam login with username + password (+ optional Steam Guard 2FA code) or QR auth.
    void signInWithCredentials(const QString &username,
                               const QString &password,
                               const QString &guardCode = {},
                               const QString &steamId64 = {},
                               const QString &webApiKey = {});
    void signInWithQr(const QString &usernameHint = {});
    void submitSteamGuardCode(const QString &code);
    void signOut();

    // Syncs owned Steam library via Steam WebAPI (GetOwnedGames) or public Steam Community XML/JSON.
    void syncOwnedLibrary();

    // Multi-game Active Depot Downloads Queue.
    QString enqueueDownload(quint32 appId, const QString &title, const QString &customTargetDir = {});
    bool pauseDownload(const QString &jobId);
    bool resumeDownload(const QString &jobId);
    bool cancelDownload(const QString &jobId);
    void clearFinishedDownloads();

    QVector<DepotDownloadItem> queue() const { return m_queue; }
    bool hasActiveDownload() const;
    bool keepAwakeActive() const { return m_keepAwakeActive; }

    // Setters for password kept only in-memory (never persisted to SQLite plaintext).
    void setSessionPassword(const QString &password) { m_sessionPassword = password; }

Q_SIGNALS:
    void authStatusChanged(bool authenticated, const QString &statusMessage);
    void steamGuardPrompted(const QString &promptText, bool isQrCode, const QString &qrPayload);
    void librarySyncFinished(bool ok, int gameCount, const QString &message);
    void queueChanged();
    void downloadCompleted(quint32 appId, const QString &installDir, const QString &exePath);
    void downloadFailed(quint32 appId, const QString &errorMsg);
    void keepAwakeStateChanged(bool active);

private:
    void startNextQueuedDownload();
    void stopActiveDownloadProcess(const QString &newStatus);
    void parseDownloaderOutputLine(const QString &line);
    void updateKeepAwakeState();
    void fetchSteamCommunityLibraryXml(const QString &steamId64);
    void finishLibrarySync(const QVector<SteamGameEntry> &parsedGames, const QString &sourceLabel);
    QStringList buildDownloaderArgs(const DepotDownloadItem &item) const;
    QStringList buildAuthProbeArgs(bool qrMode, const QString &username, const QString &password, const QString &guardCode) const;
    bool isSteamCmdBinary(const QString &bin) const;
    int indexOfJob(const QString &jobId) const;
    int indexOfActiveJob() const;

    SteamLibrary *m_lib = nullptr;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QProcess> m_authProc;
    QPointer<QProcess> m_dlProc;

    QString m_sessionPassword;
    QString m_pendingGuardUsername;
    QString m_activeJobId;
    QVector<DepotDownloadItem> m_queue;
    bool m_keepAwakeActive = false;
    qint64 m_lastSpeedSampleMs = 0;
    qint64 m_lastSampleBytes = 0;
};

} // namespace duosteam
