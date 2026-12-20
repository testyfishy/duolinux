#pragma once

#include "steam_models.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace duosteam {

enum class CloudRuntimeKind {
    WinePe = 0,
    NativeArm64Jvm = 1,
    NativeArm64Godot3 = 2,
    NativeArm64Nwjs = 3,
    ThreeDMarkIpc = 4,
    LinuxNative = 5,
    LinuxX86_64 = 6,
    NativeArm64Godot4 = 7,
    NativeArm64Love2d = 8,
    NativeArm64FnaMono = 9,
    NativeArm64RenPy = 10,
    NativeArm64Electron = 11,
    NativeArm64HashLink = 12,
    NativeArm64EasyRpg = 13,
    NativeArm64ScummVm = 14,
    NativeArm64Ags = 15,
    NativeArm64OpenMw = 16,
    NativeArm64DevilutionX = 17,
    NativeArm64GzDoom = 18,
};

QString cloudRuntimeKindKey(CloudRuntimeKind kind);
CloudRuntimeKind detectRuntimeKindForGame(const SteamGameEntry &game);

struct CloudUfsSaveFileRule {
    QString root;
    QString path;
    QString pattern = QStringLiteral("*");
    bool recursive = false;
    QStringList platforms;
};

struct CloudUfsPathTransform {
    QString find;
    QString replace;
};

struct CloudUfsRootOverride {
    QString root;
    QString os;
    QString osCompare = QStringLiteral("=");
    QString useInstead;
    QString addPath;
    QVector<CloudUfsPathTransform> pathTransforms;
};

struct CloudUfsConfig {
    qint64 quotaBytes = 0;
    int maxNumFiles = 0;
    QVector<CloudUfsSaveFileRule> saveFiles;
    QVector<CloudUfsRootOverride> rootOverrides;

    bool isEmpty() const {
        return saveFiles.isEmpty() && quotaBytes <= 0 && maxNumFiles <= 0;
    }
};

struct CloudPathContext {
    SteamGameEntry game;
    CloudRuntimeKind runtime = CloudRuntimeKind::WinePe;
    QString steamId64;
    QString accountName;
    QString prefixDir;
    QString wineUser;
    QString homeDir;
    QString xdgDataHome;
    QString xdgConfigHome;
    QString gameKey;

    QString effectiveOs() const;
    QString nwjsUserDataDefaultDir() const;

    static CloudPathContext fromGame(const SteamGameEntry &game,
                                     const QString &steamId64,
                                     const QString &accountName = {},
                                     const QString &prefixesRoot = {});
};

struct CloudLocalFile {
    QString cloudPath; // Canonical Steam Cloud key ("%RootName%sub/file" or bare Root 0 relative path)
    QString localPath; // Resolved absolute local path
    QString sha1Hex;   // Lowercase 40-char hex SHA-1
    qint64 sizeBytes = 0;
    qint64 mtimeSecs = 0;
    quint32 platformsToSync = 0xFFFFFFFFu;
};

class SteamCloudPaths {
public:
    // Parses Valve PICS / api.steamcmd.net "ufs" JSON object into structured rules & overrides.
    static CloudUfsConfig parseUfsConfig(const QJsonObject &ufsObj);

    // Expands {64BitSteamID}, %64BitSteamID%, {Steam3AccountID}, %Steam3AccountID%.
    static QString expandPlaceholders(const QString &input, const QString &steamId64);

    // Canonicalizes a Valve UFS root name (e.g. "gameinstall" -> "GameInstall", "winmydocuments" -> "WinMyDocuments").
    // Returns empty string for Root 0 ("SteamRemoteStorage", "Default", or empty).
    static QString canonicalizeRootName(const QString &rootName);

    // Canonicalizes a Steam Cloud path's slashes, "%RootName%" PascalCase prefix, and redundant "./" segments.
    static QString canonicalizeCloudPath(const QString &fullCloudName);

    // Case-insensitive lookup key matching Valve Steam Cloud's case-insensitive cloud namespace.
    static QString cloudLookupKey(const QString &fullCloudName);

    // Joins pathPrefix + fileName into canonical Steam Cloud key (forward slashes, canonical %RootName%).
    static QString buildFullCloudName(const QString &pathPrefix, const QString &fileName);

    // Returns true iff relPath contains no traversal (".."), NUL, drive letters, or leading slash.
    static bool isSafeRelativePath(const QString &relPath);

    // Returns true iff a file/dir name or relative path should be skipped for save hygiene.
    static bool isHygieneExcluded(const QString &relPathOrName);

    // Case-insensitive glob matcher supporting '*' and '?' wildcards.
    static bool matchesGlobPattern(const QString &fileName, const QString &pattern);

    // Resolves the local base directory for a single UFS savefile rule (applying rootoverrides + NW.js redirect).
    static QString resolveRuleLocalDir(const CloudPathContext &ctx,
                                       const CloudUfsConfig &ufs,
                                       const CloudUfsSaveFileRule &rule);

    // Resolves Root 0 (ISteamRemoteStorage) local directory for the game's runtime.
    static QString resolveRoot0LocalDir(const CloudPathContext &ctx);

    // Reverse-maps an incoming Steam Cloud filename (fullCloudName or pathPrefix + fileName)
    // to an exact local absolute path. Returns empty string if unsupported root or unsafe traversal.
    static QString mapCloudFileToLocalPath(const CloudPathContext &ctx,
                                           const CloudUfsConfig &ufs,
                                           const QString &fullCloudName,
                                           QString *errorOut = nullptr);

    // Scans all applicable UFS savefile rules + Root 0 local directory and computes SHA-1/size/mtime.
    static QVector<CloudLocalFile> scanLocalSaveFiles(const CloudPathContext &ctx,
                                                      const CloudUfsConfig &ufs);

    // Computes lowercase 40-char hex SHA-1 of a local file (empty on read error).
    static QString computeFileSha1Hex(const QString &filePath, qint64 *outSize = nullptr);

    // Computes stable sanitized game key matching duosteam-run (max 48 chars [A-Za-z0-9_-]).
    static QString sanitizeGameKey(const QString &raw);
};

} // namespace duosteam
