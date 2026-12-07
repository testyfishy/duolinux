#pragma once

#include "retroid_models.h"

#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QVector>

class QNetworkAccessManager;

namespace duoretroid {

class RetroidLibrary : public QObject {
    Q_OBJECT
public:
    explicit RetroidLibrary(QObject *parent = nullptr);

    // Unified DuoStack paths
    static QString configDir();
    static QString configPath();
    static QString indexPath();       // Fast binary CBOR index
    static QString userCoresDir();    // ~/.local/share/duostack/duoretroid/cores
    static QString romsRootDir();     // ~/DuoLibrary/Games/ROMs
    static QString biosDir();         // ~/DuoLibrary/Games/BIOS
    static QString savesDir();        // ~/DuoLibrary/Games/Saves
    static QString statesDir();       // ~/DuoLibrary/Games/States
    static QString mediaDir();        // ~/DuoLibrary/Games/Media
    static QString thumbCacheDir();   // ~/.cache/duostack/duoretroid/thumbs
    static QString rommAuthPath();    // ~/.config/duostack/duoretroid/romm_auth.json (strict 0600)
    static QString rommCatalogCachePath(); // ~/.cache/duostack/duoretroid/romm_catalog.cbor
    static QString rommStateDbPath(); // ~/.config/duostack/duoretroid/romm_state.db

    static RetroidConfig loadConfig();
    static bool saveConfig(const RetroidConfig &cfg);
    static QString loadRommToken();
    static bool saveRommToken(const QString &token);
    static void ensureDefaultFolders();
    static QString cleanRomTitle(const QString &fileName);

    const RetroidConfig &config() const { return m_cfg; }
    void setConfig(const RetroidConfig &cfg);

    const QVector<SystemSpec> &systems() const { return m_systems; }
    const SystemSpec *findSystem(const QString &systemId) const;

    // Library index
    void loadIndex();
    bool saveIndex() const;
    int rescanRoms(); // Scans ~/DuoLibrary/Games/ROMs + extraRomRoots + platform overrides, preserves metadata & RomM catalog
    const QVector<RomEntry> &allRoms() const { return m_roms; }
    QVector<RomEntry> romsForSystem(const QString &systemId,
                                    const QString &searchFilter = {},
                                    bool favoritesOnly = false,
                                    LibrarySourceFilter sourceFilter = LibrarySourceFilter::All) const;
    QVector<RomEntry> recentRoms(int maxCount = 24) const;
    RomEntry *findRomById(const QString &romId);
    RomEntry *findRomByRommId(int rommId);
    void toggleFavorite(const QString &romId);
    void recordPlaySession(const QString &romId, qint64 addedSeconds);

    // RomM 5.4.1 offline catalog cache + unified Local/Cloud merge
    bool loadRommCatalogCache();
    bool saveRommCatalogCache() const;
    void mergeRommCatalog(const QVector<RommRomItem> &remoteRoms, bool deltaMode = false);
    const QVector<RommRomItem> &rommCatalog() const { return m_rommCatalog; }
    const RommRomItem *findRommCatalogItem(int rommId) const;
    void setBoxArtForRommId(int rommId, const QString &localPath);
    void linkLocalRomToRommId(const QString &localRomId, int rommId);

    // Save states (6 slots per game)
    static QString saveRamPathForRom(const RomEntry &rom);
    static QVector<SaveSlotInfo> saveSlotsForRom(const RomEntry &rom);

    // BIOS MD5 verifier
    QVector<BiosStatus> verifyBiosFiles() const;

    // Core discovery + Buildbot ARM64 Core Downloader
    QVector<CoreInfo> listKnownCores() const;
    QString resolveCorePathForRom(const RomEntry &rom) const;
    QString resolveStandaloneBinaryForSystem(const QString &systemId) const;
    void downloadCoreFromBuildbot(const QString &coreName);

    // Zero-key thumbnails.libretro.com Box-Art & Screenshot Scraper
    void scrapeBoxArtForRom(const RomEntry &rom);
    void scrapeMissingForSystem(const QString &systemId);
    void cancelScraping();

    // Cached off-thread-friendly scaled thumbnail loader
    QPixmap loadScaledBoxArt(const RomEntry &rom, const QSize &targetSize) const;

Q_SIGNALS:
    void libraryUpdated();
    void boxArtUpdated(const QString &romId, const QString &localPath);
    void scrapeProgress(const QString &status);
    void coreDownloadProgress(const QString &coreName, const QString &status);
    void coreDownloadFinished(const QString &coreName, bool ok, const QString &message);

private:
    RetroidConfig m_cfg;
    QVector<SystemSpec> m_systems;
    QVector<RomEntry> m_localRoms;
    QVector<RommRomItem> m_rommCatalog;
    QVector<RomEntry> m_roms; // Unified Local + RomM view
    QNetworkAccessManager *m_nam = nullptr;
    QSet<QString> m_inflightScrape;
    QVector<QString> m_scrapeQueue;
    bool m_scrapingBatch = false;

    void rebuildUnifiedRoms();
    void pumpScrapeQueue();
    static bool extractSoFromZipBytes(const QByteArray &zipBytes, const QString &destDir, QString &outSoPath, QString &errMsg);
};

} // namespace duoretroid
