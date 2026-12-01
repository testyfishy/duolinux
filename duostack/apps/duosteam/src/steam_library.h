#pragma once

#include "duo_sqlite_store.h"
#include "steam_models.h"

#include <QCache>
#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QSize>
#include <QString>
#include <QVector>

class QNetworkAccessManager;

namespace duosteam {

// SQLite WAL-backed local Steam/Windows game library with off-thread DCT cover/hero decoding.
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
    static void ensureDefaultFolders();

    bool isDatabaseOpen() const { return m_db.isOpen(); }
    QString databaseError() const { return m_db.lastError(); }

    DuoSteamConfig config() const { return m_cfg; }
    void setConfig(const DuoSteamConfig &cfg);

    SteamAccountState account() const { return m_account; }
    void setAccount(const SteamAccountState &acc);

    QVector<SteamGameEntry> allGames() const;
    QVector<SteamGameEntry> filterGames(const QString &filterMode, const QString &searchQuery) const;
    const SteamGameEntry *findById(const QString &id) const;
    const SteamGameEntry *findByAppId(quint32 appId) const;

    // Inserts or updates a game in SQLite WAL + FTS5 index.
    bool upsertGame(const SteamGameEntry &game, bool emitChanged = true);
    bool upsertGamesBulk(const QVector<SteamGameEntry> &games);
    bool removeGame(const QString &id);

    // Per-game mutations persisted directly to SQLite WAL.
    bool updateLaunchConfig(const QString &id, const GameLaunchConfig &cfg);
    bool setFavorite(const QString &id, bool favorite);
    bool recordPlaySession(const QString &id, qint64 elapsedSeconds);
    bool markGameInstalled(quint32 appId, const QString &installDir, const QString &exePath, qint64 sizeBytes);

    // Add a local / DRM-free Windows .exe game directly.
    SteamGameEntry addLocalExeGame(const QString &exePath, const QString &customTitle = {});

    // Scan installRoot for local/installed Windows .exe directories.
    int scanInstalledFolders();

    // Off-thread DCT-scaled cover/hero artwork loader (never decodes full JPEG on GUI thread).
    QPixmap cachedArtwork(const QString &gameId, bool hero) const;
    void requestArtwork(const SteamGameEntry &game, bool hero, const QSize &targetSize);

    // Helper: detect best candidate .exe inside a game directory.
    static QString detectMainExecutable(const QString &dirPath);
    static qint64 computeDirectorySizeBytes(const QString &dirPath);

Q_SIGNALS:
    void libraryChanged();
    void configChanged();
    void accountChanged();
    void artworkReady(const QString &gameId, bool hero, const QPixmap &pixmap);

private:
    void openAndLoadDatabase();
    void saveConfigLocked();
    void saveAccountLocked();
    void indexGameFts(const SteamGameEntry &g);
    void decodeImageFileOffThread(const QString &gameId, bool hero, const QString &filePath, const QSize &targetSize);
    QString artCachePath(const QString &gameId, bool hero) const;

    duoshared::DuoSqliteStore m_db;
    DuoSteamConfig m_cfg;
    SteamAccountState m_account;
    QHash<QString, SteamGameEntry> m_games;
    QNetworkAccessManager *m_nam = nullptr;
    mutable QCache<QString, QPixmap> m_artMemCache;
    QSet<QString> m_inFlightArt;
};

} // namespace duosteam
