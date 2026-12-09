#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace duoretroid {

enum class RommSaveSyncMode {
    Off = 0,
    Manual = 1,
    Auto = 2,
};

inline RommSaveSyncMode parseRommSaveSyncMode(const QString &v) {
    const QString s = v.trimmed().toLower();
    if (s == QLatin1String("auto"))
        return RommSaveSyncMode::Auto;
    if (s == QLatin1String("off") || s == QLatin1String("disabled"))
        return RommSaveSyncMode::Off;
    return RommSaveSyncMode::Manual;
}

inline QString rommSaveSyncModeKey(RommSaveSyncMode m) {
    switch (m) {
    case RommSaveSyncMode::Auto: return QStringLiteral("auto");
    case RommSaveSyncMode::Off:  return QStringLiteral("off");
    default:                     return QStringLiteral("manual");
    }
}

inline QString rommSaveSyncModeLabel(RommSaveSyncMode m) {
    switch (m) {
    case RommSaveSyncMode::Auto: return QStringLiteral("Auto (Pre-Launch & Post-Exit)");
    case RommSaveSyncMode::Off:  return QStringLiteral("Off");
    default:                     return QStringLiteral("Manual");
    }
}

enum class LibrarySourceFilter {
    All = 0,
    Local = 1,
    RomM = 2,
    Ports = 3,
};

enum class RommDownloadScope {
    All = 0,
    GameDataOnly = 1,
    RuntimeOnly = 2,
};

inline RommDownloadScope parseRommDownloadScope(const QString &v) {
    const QString s = v.trimmed().toLower();
    if (s == QLatin1String("gamedata") || s == QLatin1String("game_data") || s == QLatin1String("data"))
        return RommDownloadScope::GameDataOnly;
    if (s == QLatin1String("runtime") || s == QLatin1String("runtime_only"))
        return RommDownloadScope::RuntimeOnly;
    return RommDownloadScope::All;
}

inline QString rommDownloadScopeKey(RommDownloadScope sc) {
    switch (sc) {
    case RommDownloadScope::GameDataOnly: return QStringLiteral("gamedata");
    case RommDownloadScope::RuntimeOnly:  return QStringLiteral("runtime");
    default:                              return QStringLiteral("all");
    }
}

inline QString rommDownloadScopeLabel(RommDownloadScope sc) {
    switch (sc) {
    case RommDownloadScope::GameDataOnly: return QStringLiteral("Game Data Only");
    case RommDownloadScope::RuntimeOnly:  return QStringLiteral("Runtime Only");
    default:                              return QStringLiteral("All (Linux)");
    }
}

struct RommConfig {
    bool enabled = false;
    QString serverUrl;                                  // Primary RomM base URL (never hardcoded)
    QString fallbackUrl;                                // Optional fallback base URL
    bool allowSelfSignedSsl = false;
    QString username;                                   // Fetched from /api/users/me or user-configured
    QString deviceId;                                   // Registered via /api/devices or RFC-8628 pairing
    QString saveSyncMode = QStringLiteral("manual");    // off | manual | auto
    int periodicSyncMinutes = 5;                        // 0 = disabled; periodic background save push during play
    QString lastCatalogSyncIso;                         // ISO-8601 timestamp for updated_after delta sync
    QHash<QString, QString> platformLocalDirOverrides;  // duoSystemId -> custom local ROM directory
};

struct RommHeartbeatInfo {
    bool ok = false;
    QString version;
    QStringList fsPlatforms;
    bool deviceInstallEnabled = false;
    QString activeBaseUrl;
    QString errorMessage;
};

struct RommUserInfo {
    int id = 0;
    QString username;
    QString role;
    QStringList scopes;
    QString currentDeviceId;
    bool enabled = false;
};

struct RommDevicePairingInit {
    QString deviceCode;
    QString userCode;
    QString verificationPath;
    QString verificationPathComplete;
    int expiresIn = 300;
    int interval = 5;
};

struct RommDevicePairingToken {
    bool pending = false;
    bool ok = false;
    QString accessToken;
    QString deviceId;
    QStringList scopes;
    QString expiresAt;
    QString errorMessage;
};

struct RommPlatform {
    int id = 0;
    QString slug;
    QString fsSlug;
    QString name;
    QString displayName;
    QString duoSystemId;
    bool playableOnSm6125 = true;
    int romCount = 0;
    qint64 fsSizeBytes = 0;
    int firmwareCount = 0;
    QString updatedAt;
};

struct RommFile {
    int id = 0;           // CRITICAL: RomFileSchema.id (NOT rom.id!) for /api/roms/{id}/files/content/{file_name}
    int romId = 0;
    QString fileName;
    QString filePath;
    qint64 fileSizeBytes = 0;
    QString category;     // game | dlc | patch | update | mod | manual | ...
    QString crcHash;
    QString md5Hash;
    QString sha1Hash;
};

struct RommRomItem {
    int id = 0;
    int platformId = 0;
    QString platformSlug;
    QString platformFsSlug;
    QString platformDisplayName;
    QString duoSystemId;
    bool playableOnSm6125 = true;
    QString name;
    QString summary;
    QStringList regions;
    QStringList languages;
    QStringList genres;
    QString revision;
    QString fsName;
    QString fsNameNoTags;
    QString fsPath;
    QString fsExtension;
    qint64 fsSizeBytes = 0;
    bool hasSimpleSingleFile = true;
    bool hasNestedSingleFile = false;
    bool hasMultipleFiles = false;
    QString crcHash;
    QString md5Hash;
    QString sha1Hash;
    QString raHash;
    QString pathCoverSmall;
    QString pathCoverLarge;
    QString urlCover;
    QString updatedAt;
    QVector<RommFile> files;
};

struct RommFirmware {
    int id = 0;
    int platformId = 0;
    QString fileName;
    qint64 fileSizeBytes = 0;
    QString md5Hash;
    QString sha1Hash;
    bool isVerified = false;
};

struct RommSaveItem {
    int id = 0;
    int romId = 0;
    int userId = 0;
    QString fileName;
    QString filePath;
    qint64 fileSizeBytes = 0;
    QString emulator;
    QString slot;
    QString contentHash;
    QString updatedAt;
    QString downloadPath;
};

struct RommStateItem {
    int id = 0;
    int romId = 0;
    int userId = 0;
    QString fileName;
    qint64 fileSizeBytes = 0;
    QString emulator;
    QString core;
    QString updatedAt;
    QString downloadPath;
};

struct RommSyncOperation {
    QString action;           // upload | download | conflict | no_op | delete
    int romId = 0;
    int saveId = 0;
    QString fileName;
    QString slot;
    QString emulator;
    QString reason;
    QString serverUpdatedAt;
    QString serverContentHash;
};

struct RommSyncNegotiateResult {
    bool ok = false;
    QString sessionId;
    QVector<RommSyncOperation> operations;
    int totalUpload = 0;
    int totalDownload = 0;
    int totalConflict = 0;
    int totalNoOp = 0;
    int totalDelete = 0;
    QString errorMessage;
};

enum class RommDownloadState {
    Queued = 0,
    Downloading = 1,
    Paused = 2,
    Verifying = 3,
    Completed = 4,
    Failed = 5,
    Cancelled = 6,
};

inline QString rommDownloadStateLabel(RommDownloadState st) {
    switch (st) {
    case RommDownloadState::Queued:      return QStringLiteral("Queued");
    case RommDownloadState::Downloading: return QStringLiteral("Downloading");
    case RommDownloadState::Paused:      return QStringLiteral("Paused");
    case RommDownloadState::Verifying:   return QStringLiteral("Verifying");
    case RommDownloadState::Completed:   return QStringLiteral("Completed");
    case RommDownloadState::Failed:      return QStringLiteral("Failed");
    case RommDownloadState::Cancelled:   return QStringLiteral("Cancelled");
    }
    return QStringLiteral("Unknown");
}

struct RommDownloadJob {
    QString jobId;
    int romId = 0;
    QString systemId;
    QString title;
    bool multiFile = false;
    bool preserveSubdirs = false;
    bool skipAndroidApks = true;
    RommDownloadScope scope = RommDownloadScope::All;
    QString romPathPrefix;
    QString gameRootDir;
    qint64 completedFilesBytes = 0;
    int completedFileCount = 0;
    QString singleFileName;
    QString singleExpectedHash;
    QVector<RommFile> files;
    int currentFileIndex = 0;
    int totalFileCount = 1;
    qint64 bytesReceived = 0;
    qint64 bytesTotal = 0;
    qint64 currentFileBytesReceived = 0;
    qint64 currentFileBytesTotal = 0;
    double speedBps = 0.0;
    QString partPath;
    QString destDir;
    QString destEntryPath;
    QStringList installedPaths;
    RommDownloadState state = RommDownloadState::Queued;
    QString errorMessage;
    int retryCount = 0;
    qint64 createdEpochMs = 0;
    qint64 updatedEpochMs = 0;

    int progressPercent() const {
        if (bytesTotal <= 0)
            return (state == RommDownloadState::Completed) ? 100 : 0;
        const int pct = static_cast<int>((bytesReceived * 100LL) / bytesTotal);
        return (pct < 0) ? 0 : (pct > 100 ? 100 : pct);
    }
};

struct RommInstalledRecord {
    int romId = 0;
    QString systemId;
    QString title;
    QString entryPath;
    QStringList installedPaths;
    qint64 totalBytes = 0;
    QString installedAtIso;
};

struct RommPendingSyncOp {
    QString opId;
    QString kind;        // save_upload | state_upload | save_downloaded_ack
    int romId = 0;
    QString systemId;
    QString localFilePath;
    QString screenshotPath;
    QString emulator;
    QString slot = QStringLiteral("default");
    QString contentHash;
    QString sessionId;
    int saveId = 0;
    qint64 createdEpochMs = 0;
    int attempts = 0;
    QString lastError;
};

// ---------------------------------------------------------------------------
// Exact RomM Slug -> DuoRetroid System Mapping + SM6125 Playability Metadata
// ---------------------------------------------------------------------------

inline bool isPlayableOnSm6125(const QString &duoSystemId) {
    const QString s = duoSystemId.trimmed().toLower();
    if (s == QLatin1String("wiiu") || s == QLatin1String("switch") || s == QLatin1String("ps3"))
        return false;
    return !s.isEmpty();
}

inline QString mapRommSlugToDuoSystem(const QString &slug,
                                      const QString &fsSlug = {},
                                      bool *outPlayableOnSm6125 = nullptr) {
    auto resolveOne = [](const QString &raw) -> QString {
        const QString s = raw.trimmed().toLower();
        if (s.isEmpty())
            return {};
        // Exact 14 target RomM server slugs
        if (s == QLatin1String("gb")) return QStringLiteral("gb");
        if (s == QLatin1String("gbc")) return QStringLiteral("gbc");
        if (s == QLatin1String("gba")) return QStringLiteral("gba");
        if (s == QLatin1String("snes") || s == QLatin1String("sfam") || s == QLatin1String("super-nintendo"))
            return QStringLiteral("snes");
        if (s == QLatin1String("nds") || s == QLatin1String("dsi") || s == QLatin1String("nintendo-ds"))
            return QStringLiteral("nds");
        if (s == QLatin1String("n3ds") || s == QLatin1String("3ds") || s == QLatin1String("nintendo-3ds"))
            return QStringLiteral("3ds");
        if (s == QLatin1String("gamecube") || s == QLatin1String("ngc") || s == QLatin1String("gc"))
            return QStringLiteral("gc");
        if (s == QLatin1String("wii")) return QStringLiteral("wii");
        if (s == QLatin1String("wiiu") || s == QLatin1String("wii-u")) return QStringLiteral("wiiu");
        if (s == QLatin1String("switch") || s == QLatin1String("nsw") || s == QLatin1String("nintendo-switch"))
            return QStringLiteral("switch");
        if (s == QLatin1String("ps") || s == QLatin1String("psx") || s == QLatin1String("ps1") || s == QLatin1String("playstation"))
            return QStringLiteral("psx");
        if (s == QLatin1String("ps2") || s == QLatin1String("playstation-2")) return QStringLiteral("ps2");
        if (s == QLatin1String("ps3") || s == QLatin1String("playstation-3")) return QStringLiteral("ps3");
        if (s == QLatin1String("psp")) return QStringLiteral("psp");
        // Additional DuoRetroid systems
        if (s == QLatin1String("nes") || s == QLatin1String("famicom") || s == QLatin1String("fds"))
            return QStringLiteral("nes");
        if (s == QLatin1String("n64") || s == QLatin1String("nintendo-64"))
            return QStringLiteral("n64");
        if (s == QLatin1String("genesis") || s == QLatin1String("smd") || s == QLatin1String("megadrive") ||
            s == QLatin1String("segacd") || s == QLatin1String("sega-cd") || s == QLatin1String("mega-drive"))
            return QStringLiteral("megadrive");
        if (s == QLatin1String("sega32") || s == QLatin1String("sega32x") || s == QLatin1String("32x"))
            return QStringLiteral("sega32x");
        if (s == QLatin1String("sms") || s == QLatin1String("master-system"))
            return QStringLiteral("sms");
        if (s == QLatin1String("gamegear") || s == QLatin1String("gg") || s == QLatin1String("game-gear"))
            return QStringLiteral("gg");
        if (s == QLatin1String("saturn") || s == QLatin1String("sega-saturn"))
            return QStringLiteral("saturn");
        if (s == QLatin1String("dc") || s == QLatin1String("dreamcast"))
            return QStringLiteral("dc");
        if (s == QLatin1String("psvita") || s == QLatin1String("vita") || s == QLatin1String("ps-vita"))
            return QStringLiteral("vita");
        if (s == QLatin1String("arcade") || s == QLatin1String("fbneo") || s == QLatin1String("mame"))
            return QStringLiteral("arcade");
        if (s == QLatin1String("win") || s == QLatin1String("windows") || s == QLatin1String("pc") ||
            s == QLatin1String("ports") || s == QLatin1String("recompiled"))
            return QStringLiteral("ports");
        return {};
    };

    QString mapped = resolveOne(slug);
    if (mapped.isEmpty())
        mapped = resolveOne(fsSlug);
    if (mapped.isEmpty())
        mapped = slug.trimmed().toLower().isEmpty() ? fsSlug.trimmed().toLower() : slug.trimmed().toLower();
    if (outPlayableOnSm6125)
        *outPlayableOnSm6125 = isPlayableOnSm6125(mapped);
    return mapped;
}

// ---------------------------------------------------------------------------
// Multi-Hash Helpers (32-hex MD5, 40-hex SHA-1, 64-hex SHA-256)
// ---------------------------------------------------------------------------

inline QString computeFileHashHex(const QString &filePath, QCryptographicHash::Algorithm alg) {
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash h(alg);
    if (!h.addData(&f))
        return {};
    return QString::fromLatin1(h.result().toHex()).toLower();
}

inline QString computeFileSha256Hex(const QString &filePath) {
    return computeFileHashHex(filePath, QCryptographicHash::Sha256);
}

inline QString computeFileSha1Hex(const QString &filePath) {
    return computeFileHashHex(filePath, QCryptographicHash::Sha1);
}

inline QString computeFileMd5Hex(const QString &filePath) {
    return computeFileHashHex(filePath, QCryptographicHash::Md5);
}

inline bool verifyFileContentHash(const QString &filePath, const QString &expectedHex, QString *actualHexOut = nullptr) {
    const QString exp = expectedHex.trimmed().toLower();
    if (exp.isEmpty())
        return true;
    QCryptographicHash::Algorithm alg = QCryptographicHash::Sha256;
    if (exp.size() == 32)
        alg = QCryptographicHash::Md5;
    else if (exp.size() == 40)
        alg = QCryptographicHash::Sha1;
    else if (exp.size() == 64)
        alg = QCryptographicHash::Sha256;
    else
        return true; // Unknown/non-standard hash format: do not false-fail

    const QString actual = computeFileHashHex(filePath, alg);
    if (actualHexOut)
        *actualHexOut = actual;
    return !actual.isEmpty() && actual == exp;
}

inline QString computeMatchingHashForAlgorithmHint(const QString &filePath, const QString &referenceHashHex) {
    const int len = referenceHashHex.trimmed().size();
    if (len == 32)
        return computeFileMd5Hex(filePath);
    if (len == 40)
        return computeFileSha1Hex(filePath);
    return computeFileSha256Hex(filePath);
}

} // namespace duoretroid
