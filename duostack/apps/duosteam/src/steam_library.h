#pragma once

#include "steam_models.h"

#include <QCache>
#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <deque>
#include <mutex>

class QNetworkAccessManager;
class QThreadPool;

namespace duosteam {

// Normalized SQLite WAL-backed Steam/Windows game library (P3A), two-tier viewport-priority
// pre-baked JPEG q82 / blurred-hero cover pipeline (P3B), and async manifest-aware scanner (P3C).
class SteamLibrary : public QObject {
    Q_OBJECT
public:
    explicit SteamLibrary(QObject *parent = nullptr);
    ~SteamLibrary() override;

    static QString configDir();
    static QString databasePath();
    static QString artworkCacheDir();
    static QString defaultInstallRoot();
    static QString defaultPrefixesRoot();
    static QString defaultBundledLedgerPath();
    static void ensureDefaultFolders();

    bool isDatabaseOpen() const;
    QString databaseError() const;

    DuoSteamConfig config() const { return m_cfg; }
    void setConfig(const DuoSteamConfig &cfg);

    SteamAccountState account() const { return m_account; }
    void setAccount(const SteamAccountState &acc);

    // Fast O(1) counts (avoids copying/sorting full game list on row selection).
    int totalCount() const { return static_cast<int>(m_games.size()); }
    int installedCount() const;
    int favoriteCount() const;

    // Indexed SQLite queries (< 2 ms at 2,000 games) + convenience lookups.
    QVector<SteamGameEntry> allGames() const;
    QVector<SteamGameEntry> queryGames(const QString &filterMode = QStringLiteral("all"),
                                       const QString &searchText = {},
                                       const QString &sortMode = QStringLiteral("default"),
                                       int limit = -1) const;
    QVector<SteamGameEntry> filterGames(const QString &filterMode, const QString &searchQuery) const;
    const SteamGameEntry *findById(const QString &id) const;
    const SteamGameEntry *findByAppId(quint32 appId) const;

    // Single upsert & high-speed transactional delta sync (P3A).
    bool upsertGame(const SteamGameEntry &game, bool emitChanged = true);
    int syncGamesDelta(const QVector<SteamGameEntry> &games);
    bool upsertGamesBulk(const QVector<SteamGameEntry> &games);
    bool removeGame(const QString &id);

    // Per-game mutations persisted directly to SQLite WAL.
    bool updateLaunchConfig(const QString &id, const GameLaunchConfig &cfg);
    bool setGameExecutable(const QString &id, const QString &exePath);
    bool setFavorite(const QString &id, bool favorite);
    bool recordPlaySession(const QString &id, qint64 elapsedSeconds);
    bool markGameInstalled(quint32 appId,
                           const QString &installDir,
                           const QString &exePath = {},
                           qint64 sizeBytes = 0,
                           const QString &fallbackTitle = {});
    bool inspectAndApplyProfile(const QString &id);

    // Honest Hardware-Tested Compatibility Ledger (steam_compat_tests + bundled ledger).
    // Untested games ALWAYS default to CompatTestStatus::Untested (zero guessed badges!).
    HardwareTestRecord hardwareTestRecord(const QString &gameId, quint32 appId = 0) const;
    QVector<HardwareTestRecord> allHardwareTestRecords() const;
    bool saveHardwareTestRecord(const HardwareTestRecord &record);
    bool removeHardwareTestRecord(const QString &gameId, quint32 appId = 0);
    int seedBundledHardwareLedger(const QVector<HardwareTestRecord> &records);
    int loadBundledHardwareLedgerFromJsonFile(const QString &jsonPath);

    // Persistent Download Queue storage (steam_downloads table, P4B).
    QVector<DownloadQueueItem> loadDownloadQueue() const;
    bool upsertDownloadQueueItem(const DownloadQueueItem &item);
    bool removeDownloadQueueItem(const QString &jobId);
    bool clearFinishedDownloadQueueItems();

    // Add a local / DRM-free Windows .exe game directly (with PE auto-profiling).
    SteamGameEntry addLocalExeGame(const QString &exePath, const QString &customTitle = {});

    // Installed game discovery (P3C): scans internal + SD library roots, appmanifest_*.acf,
    // and .DepotDownloader metadata without the legacy 4,000-file cap.
    int scanInstalledFolders();
    void scanInstalledFoldersAsync();

    // Multi-tier viewport-priority cover & smooth blurred-hero artwork pipeline (v2):
    //   hero == true                 -> 600x338 smooth blurred + vignette JPEG q88 (_hero_v2.jpg)
    //   hero == false && w <= 140    -> 76x112 JPEG q85 list thumbnail (_thumb76.jpg)
    //   hero == false && w > 140     -> 300x450 HiDPI JPEG q90 stage cover (_stage_v2.jpg)
    void prioritizeVisible(const QStringList &gameIds);
    void prioritizeVisibleAppIds(const QVector<quint32> &appIds);
    QPixmap cachedArtwork(const QString &gameId, bool hero) const;
    QPixmap cachedArtwork(const QString &gameId, bool hero, const QSize &targetSize) const;
    void requestArtwork(const SteamGameEntry &game, bool hero, const QSize &targetSize);

    // Helpers (now backed by PeInspector + uncapped recursive sizing).
    static QString detectMainExecutable(const QString &dirPath);
    static qint64 computeDirectorySizeBytes(const QString &dirPath);
    static QStringList detectMountedSdRoots();

Q_SIGNALS:
    void libraryChanged();
    void configChanged();
    void themeChanged(const QString &themeMode);
    void accountChanged();
    void artworkReady(const QString &gameId, bool hero, const QPixmap &pixmap);
    void installedScanFinished(int discoveredCount, int updatedCount);

private:
    enum class ArtTier {
        ListThumb = 0,  // 76x112 JPEG q85
        StageCover = 1, // 300x450 JPEG q90 (_stage_v2.jpg)
        HeroBlur = 2,   // 600x338 smooth multi-pass blurred + vignette JPEG q88 (_hero_v2.jpg)
    };

    struct PendingArtRequest {
        QString gameId;
        quint32 appId = 0;
        ArtTier tier = ArtTier::ListThumb;
        QString url;
        QStringList fallbackUrls;
        QString explicitPath;
    };

    bool openDatabase();
    void closeDatabase();
    void migrateLegacyDuoKvIfNeeded();
    void loadAllFromDatabase();
    void loadHardwareTestsLocked();
    void applyHardwareTestToEntry(SteamGameEntry &g) const;
    bool persistHardwareTestRowLocked(const HardwareTestRecord &rec);
    bool setKvValue(const QString &key, const QString &value);
    QString getKvValue(const QString &key, const QString &defaultValue = {}) const;
    bool persistGameRowLocked(const SteamGameEntry &g);
    void saveConfigLocked();
    void saveAccountLocked();
    void enforceSecureDbPermissions() const;

    static ArtTier resolveArtTier(bool hero, const QSize &targetSize);
    static QString artTierSuffix(ArtTier tier);
    static QSize artTierSize(ArtTier tier);
    static int artTierJpegQuality(ArtTier tier);
    static QString artMemKey(const QString &gameId, ArtTier tier);
    QString artDiskPath(const QString &gameId, ArtTier tier) const;
    void pumpArtQueue();
    void startArtNetworkFetch(const PendingArtRequest &req, int fallbackIndex);
    void bakeAndDecodeOffThread(const QString &gameId,
                                ArtTier tier,
                                const QByteArray &rawBytes,
                                const QString &sourceFilePath,
                                const QString &bakedDiskPath,
                                bool alsoEmitListThumb = false);

    mutable std::mutex m_dbMutex;
    void *m_sqlite = nullptr; // opaque sqlite3*
    QString m_dbPath;
    mutable QString m_dbError;

    DuoSteamConfig m_cfg;
    SteamAccountState m_account;
    QHash<QString, SteamGameEntry> m_games;
    QHash<QString, HardwareTestRecord> m_userCompatTests;     // keyed by effectiveGameId()
    QHash<quint32, HardwareTestRecord> m_userCompatByAppId;   // keyed by appId (>0)
    QHash<QString, HardwareTestRecord> m_bundledCompatTests;  // keyed by effectiveGameId()
    QHash<quint32, HardwareTestRecord> m_bundledCompatByAppId;// keyed by appId (>0)

    QNetworkAccessManager *m_nam = nullptr;
    QThreadPool *m_artPool = nullptr;
    mutable QCache<QString, QPixmap> m_artMemCache;
    QSet<QString> m_inFlightNet;    // deduplicated by gameId + (hero?"_h":"_b")
    QSet<QString> m_inFlightDecode; // deduplicated by artMemKey
    std::deque<PendingArtRequest> m_pendingArtQueue;
    QSet<QString> m_priorityGameIds;
    int m_activeNetFetches = 0;
    bool m_scanRunning = false;
};

} // namespace duosteam
