#pragma once

#include <QString>

namespace duoshared {

// Unified, self-migrating storage paths shared across all 7 DuoStack apps,
// DuoLite Control, and duo-backup.
//
//   Configs (small, always backed up):  ~/.config/duostack/<app>/
//   Offline Library (obvious, user-facing): ~/DuoLibrary/{Books,Novels,Audiobooks,Manga,Media,Backups}/
//   Disposable Caches (never backed up): ~/.cache/duostack/<app>/
class DuoPaths {
public:
    static QString xdgConfigHome();
    static QString xdgDataHome();
    static QString xdgCacheHome();

    // Unified config root (~/.config/duostack)
    static QString configRoot();
    static QString appConfigDir(const QString &appId);
    static QString globalSettingsPath();
    static QString backupConfigPath();
    static QString backupStatusPath();

    // Obvious user-visible offline library root (~/DuoLibrary)
    static QString libraryRoot();
    static QString booksDir();        // ~/DuoLibrary/Books
    static QString novelsDir();       // ~/DuoLibrary/Novels
    static QString audiobooksDir();   // ~/DuoLibrary/Audiobooks
    static QString mangaDir();        // ~/DuoLibrary/Manga
    static QString mangaPluginsDir(); // ~/DuoLibrary/Manga/Extensions
    static QString mediaDir();        // ~/DuoLibrary/Media
    static QString gamesDir();        // ~/DuoLibrary/Games
    static QString gamesRomsDir();    // ~/DuoLibrary/Games/ROMs
    static QString gamesBiosDir();    // ~/DuoLibrary/Games/BIOS
    static QString gamesSavesDir();   // ~/DuoLibrary/Games/Saves
    static QString gamesStatesDir();  // ~/DuoLibrary/Games/States
    static QString gamesMediaDir();   // ~/DuoLibrary/Games/Media
    static QString backupsDir();      // ~/DuoLibrary/Backups

    // Ephemeral caches (~/.cache/duostack/<app>)
    static QString cacheRoot();
    static QString appCacheDir(const QString &appId);

    // Safe, idempotent one-time migration helper (never overwrites existing destination files)
    static bool migrateLegacyDir(const QString &legacyPath, const QString &targetPath, bool createSymlink = true);

    // Global shared DuoStack preferences (~/.config/duostack/global.json)
    static QString globalThemeMode(const QString &fallback = QStringLiteral("midnight"));
    static bool globalMirrorOskToTop(bool fallback = true);
};

} // namespace duoshared
