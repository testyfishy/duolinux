#pragma once

#include "duo_sqlite_store.h"
#include "retroid_models.h"
#include "romm_client.h"
#include "romm_models.h"

#include <QHash>
#include <QObject>
#include <QVector>

#include <functional>

class QTimer;

namespace duoretroid {

enum class SyncConflictChoice {
    Skip = 0,
    UseServer = 1,
    KeepLocal = 2,
};

class RommSyncManager : public QObject {
    Q_OBJECT
public:
    using ConflictResolver = std::function<SyncConflictChoice(const RommSyncOperation &op,
                                                              const QString &localPath,
                                                              qint64 localSizeBytes,
                                                              const QString &localUpdatedIso)>;
    using EmulatorResolver = std::function<QString(const RomEntry &rom)>;

    explicit RommSyncManager(RommClient *client,
                             duoshared::DuoSqliteStore *store,
                             QObject *parent = nullptr);

    static QString saveBackupsDir();
    static QString backupLocalFile(const QString &localFilePath, const QString &systemId);
    static QString locateLocalSaveFile(const RomEntry &rom);
    static QVector<SaveSlotInfo> locateLocalStateSlots(const RomEntry &rom);

    void setConfig(const RommConfig &cfg);
    void setConflictResolver(ConflictResolver resolver) { m_conflictResolver = std::move(resolver); }
    void setEmulatorResolver(EmulatorResolver resolver) { m_emulatorResolver = std::move(resolver); }
    void loadPersistedQueue();

    int pendingQueueCount() const { return m_pendingOps.size(); }
    QVector<RommPendingSyncOp> pendingOps() const { return m_pendingOps; }
    bool isOffline() const { return m_offline; }

    // Pre-launch pull (never blocks gameplay on offline/error!)
    void pullBeforeLaunch(const RomEntry &rom,
                          const QString &emulatorName,
                          std::function<void(bool pulledAny, const QString &statusMsg)> onReady);

    // Periodic save sync during long gameplay sessions
    void startPeriodicSessionSync(const RomEntry &rom, const QString &emulatorName);
    void stopPeriodicSessionSync();

    // Post-exit save + state push (queues into DuoSqliteStore automatically if offline or mid-sync failure!)
    void pushAfterSession(const RomEntry &rom,
                          const QString &emulatorName,
                          const QString &sessionStartIso,
                          qint64 sessionDurationMs,
                          std::function<void(bool ok, const QString &statusMsg)> cb = {});

    // Full 3-way save negotiation for one or more RomM-linked ROMs
    void syncSavesNegotiated(const QVector<RomEntry> &roms,
                             std::function<void(bool ok, int uploaded, int downloaded, const QString &summary)> cb = {});

    // Flush queued offline uploads (auto-invoked on heartbeat reconnect)
    void flushPendingQueue(std::function<void(int flushed, int remaining)> cb = {});
    void checkReconnectNow();

Q_SIGNALS:
    void pendingQueueChanged(int count);
    void offlineModeChanged(bool offline, int pendingCount);
    void syncStatusMessage(const QString &msg);
    void deviceIdAssigned(const QString &deviceId);

private:
    RommClient *m_client = nullptr;
    duoshared::DuoSqliteStore *m_store = nullptr;
    RommConfig m_cfg;
    ConflictResolver m_conflictResolver;
    EmulatorResolver m_emulatorResolver;

    QVector<RommPendingSyncOp> m_pendingOps;
    bool m_offline = false;
    bool m_flushing = false;
    QString m_detectedServerHashHint; // Auto-adapts to 32 (MD5), 40 (SHA1), or 64 (SHA256) hex

    // Active play session periodic sync tracking
    RomEntry m_activeSessionRom;
    QString m_activeSessionEmulator;
    qint64 m_sessionStartEpochMs = 0;
    QString m_lastPushedSaveHash;
    QHash<int, QString> m_lastPushedStateHashes;
    QTimer *m_periodicTimer = nullptr;
    QTimer *m_reconnectTimer = nullptr;

    void setOffline(bool offline);
    void enqueuePendingOp(const RommPendingSyncOp &op);
    void removePendingOp(const QString &opId);
    void persistPendingOp(const RommPendingSyncOp &op);
    void updateReconnectTimer();
    void runPeriodicSaveCheck();
    void ensureDeviceRegistered(std::function<void(bool ok, const QString &deviceId)> cb);
    QString computePreferredHash(const QString &filePath) const;
};

} // namespace duoretroid
