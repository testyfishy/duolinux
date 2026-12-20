#include "steam_cloud_paths.h"
#include "duo_paths.h"
#include "pe_inspector.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cstring>

namespace duosteam {

namespace {

constexpr quint64 kSteamId64Base = 76561197960265728ULL;

QString normalizeSlashes(QString s) {
    s.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (s.contains(QLatin1String("//")))
        s.replace(QLatin1String("//"), QLatin1String("/"));
    return s;
}

QString trimRelPath(QString s) {
    s = normalizeSlashes(s.trimmed());
    while (s.startsWith(QLatin1String("./")))
        s.remove(0, 2);
    if (s == QLatin1String("."))
        s.clear();
    while (s.startsWith(QLatin1Char('/')))
        s.remove(0, 1);
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

QString joinRelPath(const QString &a, const QString &b) {
    const QString ca = trimRelPath(a);
    const QString cb = trimRelPath(b);
    if (ca.isEmpty())
        return cb;
    if (cb.isEmpty())
        return ca;
    return ca + QLatin1Char('/') + cb;
}

QStringList sortedNumericFirstKeys(const QJsonObject &obj) {
    QStringList keys = obj.keys();
    std::sort(keys.begin(), keys.end(), [](const QString &a, const QString &b) {
        bool aOk = false;
        bool bOk = false;
        const int ai = a.toInt(&aOk);
        const int bi = b.toInt(&bOk);
        if (aOk && bOk)
            return ai < bi;
        if (aOk != bOk)
            return aOk;
        return a < b;
    });
    return keys;
}

int detectGodotPckMajorCloud(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const QByteArray hdr = f.read(16);
    if (hdr.size() < 16 || std::memcmp(hdr.constData(), "GDPC", 4) != 0)
        return 0;
    auto u32 = [&](int off) -> quint32 {
        const auto *p = reinterpret_cast<const unsigned char *>(hdr.constData() + off);
        return static_cast<quint32>(p[0]) |
               (static_cast<quint32>(p[1]) << 8) |
               (static_cast<quint32>(p[2]) << 16) |
               (static_cast<quint32>(p[3]) << 24);
    };
    const quint32 fmtVer = u32(4);
    const quint32 verMaj = u32(8);
    const quint32 verMin = u32(12);
    if ((fmtVer == 0u || fmtVer == 1u) && verMaj == 3u && verMin <= 7u)
        return 3;
    if ((fmtVer >= 1u && fmtVer <= 3u) && verMaj == 4u)
        return 4;
    return 0;
}

bool dirHasFileCiCloud(const QDir &dir, const QString &targetLower) {
    if (dir.exists(targetLower))
        return true;
    for (const QString &name : dir.entryList(QDir::Files)) {
        if (name.compare(targetLower, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool hasNwjsMarkerInDir(const QString &dirPath) {
    if (dirPath.isEmpty())
        return false;
    const QDir d(dirPath);
    if ((d.exists(QStringLiteral("www/js/rpg_core.js")) && d.exists(QStringLiteral("www/index.html"))) ||
        (d.exists(QStringLiteral("js/rmmz_core.js")) && d.exists(QStringLiteral("index.html")))) {
        return true;
    }
    if (!d.exists(QStringLiteral("package.json")))
        return false;
    QFile pkgFile(d.filePath(QStringLiteral("package.json")));
    if (!pkgFile.open(QIODevice::ReadOnly))
        return false;
    QByteArray raw = pkgFile.read(65536);
    if (raw.startsWith("\xEF\xBB\xBF"))
        raw.remove(0, 3);
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return false;
    const QString mainEntry = doc.object().value(QStringLiteral("main")).toString().trimmed().toLower();
    if (!mainEntry.endsWith(QLatin1String(".html")) && !mainEntry.endsWith(QLatin1String(".htm")))
        return false;
    return d.exists(QStringLiteral("nw.dll")) ||
           d.exists(QStringLiteral("nw_elf.dll")) ||
           d.exists(QStringLiteral("icudtl.dat")) ||
           d.exists(QStringLiteral("assets/node-webkit.html")) ||
           d.exists(QStringLiteral("www/index.html"));
}

bool hasJvmLibGdxMarkerInDir(const QString &dirPath) {
    if (dirPath.isEmpty())
        return false;
    const QDir d(dirPath);
    if (d.exists(QStringLiteral("config.json"))) {
        QFile f(d.filePath(QStringLiteral("config.json")));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(f.read(65536));
            if (doc.isObject()) {
                const QJsonObject o = doc.object();
                if (!o.value(QStringLiteral("mainClass")).toString().trimmed().isEmpty() &&
                    !o.value(QStringLiteral("classPath")).toArray().isEmpty()) {
                    return true;
                }
            }
        }
    }
    if (d.exists(QStringLiteral("jre/bin/java.exe"))) {
        const QStringList jars = d.entryList({QStringLiteral("*.jar")}, QDir::Files);
        if (!jars.isEmpty())
            return true;
    }
    return false;
}

bool detectElfRuntime(const QString &exePath, CloudRuntimeKind &outKind) {
    if (exePath.isEmpty())
        return false;
    QFile f(exePath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray hdr = f.read(20);
    if (hdr.size() >= 2 && hdr.at(0) == '#' && hdr.at(1) == '!') {
        outKind = CloudRuntimeKind::LinuxNative;
        return true;
    }
    if (hdr.size() >= 20 &&
        static_cast<unsigned char>(hdr.at(0)) == 0x7Fu &&
        hdr.at(1) == 'E' && hdr.at(2) == 'L' && hdr.at(3) == 'F') {
        const quint16 eMach = static_cast<quint16>(
            static_cast<unsigned char>(hdr.at(18)) |
            (static_cast<unsigned char>(hdr.at(19)) << 8));
        if (eMach == 0x003Eu || eMach == 0x0003u)
            outKind = CloudRuntimeKind::LinuxX86_64;
        else
            outKind = CloudRuntimeKind::LinuxNative;
        return true;
    }
    return false;
}

QString detectWineUser(const QString &prefixDir) {
    const QString envUser = qEnvironmentVariable("USER", QStringLiteral("duo")).trimmed();
    const QString preferred = envUser.isEmpty() ? QStringLiteral("duo") : envUser;
    if (prefixDir.isEmpty())
        return preferred;

    const QDir usersDir(QDir(prefixDir).filePath(QStringLiteral("drive_c/users")));
    if (!usersDir.exists())
        return preferred;

    if (usersDir.exists(preferred))
        return preferred;
    if (usersDir.exists(QStringLiteral("duo")))
        return QStringLiteral("duo");

    const QFileInfoList dirs = usersDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &fi : dirs) {
        const QString name = fi.fileName();
        if (name.compare(QLatin1String("Public"), Qt::CaseInsensitive) != 0 &&
            name.compare(QLatin1String("Default"), Qt::CaseInsensitive) != 0) {
            return name;
        }
    }
    return preferred;
}

bool osMatchesOverride(const CloudUfsRootOverride &ov, const QString &effectiveOs) {
    const QString target = ov.os.trimmed().toLower();
    if (target.isEmpty())
        return false;
    const QString eff = effectiveOs.trimmed().toLower();
    const bool eq = (target == eff) ||
                    (eff == QLatin1String("linux") && (target == QLatin1String("steamos") || target == QLatin1String("linux")));
    const QString cmp = ov.osCompare.trimmed();
    if (cmp == QLatin1String("!=") || cmp == QLatin1String("<>"))
        return !eq;
    return eq;
}

bool isMacRoot(const QString &rootLower) {
    return rootLower == QLatin1String("machome") ||
           rootLower == QLatin1String("macappsupport") ||
           rootLower == QLatin1String("macdocuments") ||
           rootLower == QLatin1String("maccaches") ||
           rootLower == QLatin1String("maclibrary");
}

bool isRootSupportedOnRuntime(const QString &rootLower, CloudRuntimeKind runtime) {
    if (isMacRoot(rootLower))
        return false;
    const bool isWine = (runtime == CloudRuntimeKind::WinePe || runtime == CloudRuntimeKind::ThreeDMarkIpc);
    if (isWine && (rootLower == QLatin1String("linuxhome") ||
                   rootLower == QLatin1String("linuxxdgdatahome") ||
                   rootLower == QLatin1String("linuxxdgconfighome"))) {
        return false;
    }
    return true;
}

QString resolveRootBaseDir(const CloudPathContext &ctx, const QString &rootName) {
    const QString low = rootName.trimmed().toLower();
    if (!isRootSupportedOnRuntime(low, ctx.runtime))
        return {};

    const bool isWine = (ctx.runtime == CloudRuntimeKind::WinePe || ctx.runtime == CloudRuntimeKind::ThreeDMarkIpc);
    const QString userDir = ctx.prefixDir.isEmpty()
                                ? QString()
                                : (ctx.prefixDir + QStringLiteral("/drive_c/users/") + ctx.wineUser);

    if (low.isEmpty() || low == QLatin1String("steamremotestorage") || low == QLatin1String("default"))
        return SteamCloudPaths::resolveRoot0LocalDir(ctx);

    if (low == QLatin1String("gameinstall") || low == QLatin1String("appinstalldirectory"))
        return QDir::cleanPath(ctx.game.installDir);

    if (low == QLatin1String("winmydocuments")) {
        if (isWine && !userDir.isEmpty()) {
            const QString docs = userDir + QStringLiteral("/Documents");
            const QString myDocs = userDir + QStringLiteral("/My Documents");
            if (!QDir(docs).exists() && QDir(myDocs).exists())
                return QDir::cleanPath(myDocs);
            return QDir::cleanPath(docs);
        }
        return QDir::cleanPath(ctx.homeDir + QStringLiteral("/Documents"));
    }

    if (low == QLatin1String("winappdatalocal")) {
        if (isWine && !userDir.isEmpty())
            return QDir::cleanPath(userDir + QStringLiteral("/AppData/Local"));
        return QDir::cleanPath(ctx.xdgDataHome);
    }

    if (low == QLatin1String("winappdataroaming")) {
        if (isWine && !userDir.isEmpty())
            return QDir::cleanPath(userDir + QStringLiteral("/AppData/Roaming"));
        return QDir::cleanPath(ctx.xdgConfigHome);
    }

    if (low == QLatin1String("winappdatallocallow") || low == QLatin1String("winappdatalocallow")) {
        if (isWine && !userDir.isEmpty())
            return QDir::cleanPath(userDir + QStringLiteral("/AppData/LocalLow"));
        return QDir::cleanPath(ctx.xdgDataHome);
    }

    if (low == QLatin1String("winsavedgames")) {
        if (isWine && !userDir.isEmpty())
            return QDir::cleanPath(userDir + QStringLiteral("/Saved Games"));
        return QDir::cleanPath(ctx.homeDir + QStringLiteral("/Saved Games"));
    }

    if (low == QLatin1String("steamuserbasefixed") || low == QLatin1String("steamuserdata")) {
        if (isWine && !userDir.isEmpty()) {
            return QDir::cleanPath(userDir + QStringLiteral("/AppData/Roaming/GSE Saves/%1").arg(ctx.game.appId));
        }
        return QDir::cleanPath(ctx.xdgDataHome + QStringLiteral("/duosteam/cloud-remote/%1").arg(ctx.game.appId));
    }

    if (low == QLatin1String("steamclouddocuments")) {
        if (isWine && !userDir.isEmpty())
            return QDir::cleanPath(userDir + QStringLiteral("/Documents/SteamCloud"));
        const QString acct = ctx.accountName.trimmed().isEmpty() ? ctx.steamId64 : ctx.accountName.trimmed();
        return QDir::cleanPath(ctx.homeDir + QStringLiteral("/.SteamCloud/%1/%2").arg(acct, ctx.gameKey));
    }

    if (low == QLatin1String("linuxhome"))
        return QDir::cleanPath(ctx.homeDir);

    if (low == QLatin1String("linuxxdgdatahome"))
        return QDir::cleanPath(ctx.xdgDataHome);

    if (low == QLatin1String("linuxxdgconfighome"))
        return QDir::cleanPath(ctx.xdgConfigHome);

    return {};
}

struct EffectiveRootPath {
    QString baseDir;
    QString relPath;
};

EffectiveRootPath resolveEffectiveLocalTarget(const CloudPathContext &ctx,
                                              const CloudUfsConfig &ufs,
                                              const QString &baseRoot,
                                              const QString &baseRelPath) {
    QString effRoot = baseRoot.trimmed();
    QString effRel = trimRelPath(SteamCloudPaths::expandPlaceholders(baseRelPath, ctx.steamId64));
    const QString effOs = ctx.effectiveOs();

    for (const CloudUfsRootOverride &ov : ufs.rootOverrides) {
        if (ov.root.compare(baseRoot, Qt::CaseInsensitive) != 0)
            continue;
        if (!osMatchesOverride(ov, effOs))
            continue;

        if (!ov.useInstead.trimmed().isEmpty())
            effRoot = ov.useInstead.trimmed();

        for (const CloudUfsPathTransform &tr : ov.pathTransforms) {
            const QString findStr = normalizeSlashes(SteamCloudPaths::expandPlaceholders(tr.find, ctx.steamId64));
            const QString repStr = normalizeSlashes(SteamCloudPaths::expandPlaceholders(tr.replace, ctx.steamId64));
            if (!findStr.isEmpty())
                effRel.replace(findStr, repStr, Qt::CaseInsensitive);
        }

        const QString expandedAdd = trimRelPath(SteamCloudPaths::expandPlaceholders(ov.addPath, ctx.steamId64));
        if (!expandedAdd.isEmpty())
            effRel = joinRelPath(expandedAdd, effRel);
        break;
    }

    effRel = trimRelPath(effRel);

    // CRITICAL NW.js REDIRECT (Stage 1 §4.1 CrossCode catch):
    // duosteam-run launches NW.js with --user-data-dir=~/.local/share/duosteam/nwjs-data/<gameKey>,
    // so LinuxHome/.config/<pkgName>/Default/... or LinuxXdgConfigHome/<pkgName>/Default/...
    // must redirect to <nwjsUserDataDefaultDir>/...
    if (ctx.runtime == CloudRuntimeKind::NativeArm64Nwjs) {
        const QString rootLow = effRoot.toLower();
        const QStringList segs = effRel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (rootLow == QLatin1String("linuxhome") &&
            segs.size() >= 3 &&
            segs.at(0).compare(QLatin1String(".config"), Qt::CaseInsensitive) == 0 &&
            segs.at(2).compare(QLatin1String("Default"), Qt::CaseInsensitive) == 0) {
            EffectiveRootPath out;
            out.baseDir = ctx.nwjsUserDataDefaultDir();
            out.relPath = segs.mid(3).join(QLatin1Char('/'));
            return out;
        }
        if (rootLow == QLatin1String("linuxxdgconfighome") &&
            segs.size() >= 2 &&
            segs.at(1).compare(QLatin1String("Default"), Qt::CaseInsensitive) == 0) {
            EffectiveRootPath out;
            out.baseDir = ctx.nwjsUserDataDefaultDir();
            out.relPath = segs.mid(2).join(QLatin1Char('/'));
            return out;
        }
    }

    EffectiveRootPath out;
    out.baseDir = resolveRootBaseDir(ctx, effRoot);
    out.relPath = effRel;
    return out;
}

bool ruleAppliesToContext(const CloudPathContext &ctx,
                          const CloudUfsConfig &ufs,
                          const CloudUfsSaveFileRule &rule) {
    const QString effOs = ctx.effectiveOs().toLower();

    // Check if there's an explicit rootoverride targeting our effective OS for this rule's root.
    bool hasMatchingOverride = false;
    for (const CloudUfsRootOverride &ov : ufs.rootOverrides) {
        if (ov.root.compare(rule.root, Qt::CaseInsensitive) == 0 && osMatchesOverride(ov, ctx.effectiveOs())) {
            hasMatchingOverride = true;
            break;
        }
    }

    if (rule.platforms.isEmpty())
        return true;

    for (const QString &p : rule.platforms) {
        const QString low = p.trimmed().toLower();
        if (low.isEmpty() || low == QLatin1String("all"))
            return true;
        if (effOs == QLatin1String("windows") && low == QLatin1String("windows"))
            return true;
        if (effOs == QLatin1String("linux") && (low == QLatin1String("linux") || low == QLatin1String("steamos")))
            return true;
    }

    // Many cross-platform Steam games (e.g. Brotato/CrossCode) tag savefiles as Windows
    // while mapping Linux via ufs.rootoverrides.
    if (hasMatchingOverride)
        return true;

    return false;
}

quint32 platformsMaskForRule(const CloudUfsSaveFileRule &rule) {
    if (rule.platforms.isEmpty())
        return 0xFFFFFFFFu;
    quint32 mask = 0u;
    for (const QString &p : rule.platforms) {
        const QString low = p.trimmed().toLower();
        if (low == QLatin1String("all"))
            return 0xFFFFFFFFu;
        if (low == QLatin1String("windows"))
            mask |= 1u;
        else if (low == QLatin1String("macos") || low == QLatin1String("osx"))
            mask |= 2u;
        else if (low == QLatin1String("linux") || low == QLatin1String("steamos"))
            mask |= 8u;
    }
    return mask == 0u ? 0xFFFFFFFFu : mask;
}

bool isPathStrictlyInsideDir(const QString &candidatePath, const QString &rootDir) {
    const QString cleanRoot = QDir::cleanPath(rootDir);
    const QString cleanCand = QDir::cleanPath(candidatePath);
    if (cleanRoot.isEmpty() || cleanCand.isEmpty())
        return false;
    const QString rootPrefix = cleanRoot.endsWith(QLatin1Char('/')) ? cleanRoot : (cleanRoot + QLatin1Char('/'));
    if (!cleanCand.startsWith(rootPrefix))
        return false;

    // Guard against symlinks escaping the save root if target or parent exists on disk.
    const QFileInfo rootFi(cleanRoot);
    const QFileInfo candFi(cleanCand);
    if (rootFi.exists()) {
        const QString canonRoot = rootFi.canonicalFilePath();
        const QString canonRootPrefix = canonRoot.endsWith(QLatin1Char('/')) ? canonRoot : (canonRoot + QLatin1Char('/'));
        if (candFi.exists() || candFi.isSymLink()) {
            const QString canonCand = candFi.canonicalFilePath();
            if (canonCand.isEmpty() || !canonCand.startsWith(canonRootPrefix))
                return false;
        }
    }
    return true;
}

} // namespace

QString cloudRuntimeKindKey(CloudRuntimeKind kind) {
    switch (kind) {
    case CloudRuntimeKind::WinePe: return QStringLiteral("wine-pe");
    case CloudRuntimeKind::NativeArm64Jvm: return QStringLiteral("native-arm64-jvm");
    case CloudRuntimeKind::NativeArm64Godot3: return QStringLiteral("native-arm64-godot3");
    case CloudRuntimeKind::NativeArm64Godot4: return QStringLiteral("native-arm64-godot4");
    case CloudRuntimeKind::NativeArm64Nwjs: return QStringLiteral("native-arm64-nwjs");
    case CloudRuntimeKind::NativeArm64Love2d: return QStringLiteral("native-arm64-love2d");
    case CloudRuntimeKind::NativeArm64FnaMono: return QStringLiteral("native-arm64-fna-mono");
    case CloudRuntimeKind::NativeArm64RenPy: return QStringLiteral("native-arm64-renpy");
    case CloudRuntimeKind::NativeArm64Electron: return QStringLiteral("native-arm64-electron");
    case CloudRuntimeKind::NativeArm64HashLink: return QStringLiteral("native-arm64-hashlink");
    case CloudRuntimeKind::NativeArm64EasyRpg: return QStringLiteral("native-arm64-easyrpg");
    case CloudRuntimeKind::NativeArm64ScummVm: return QStringLiteral("native-arm64-scummvm");
    case CloudRuntimeKind::NativeArm64Ags: return QStringLiteral("native-arm64-ags");
    case CloudRuntimeKind::NativeArm64OpenMw: return QStringLiteral("native-arm64-openmw");
    case CloudRuntimeKind::NativeArm64DevilutionX: return QStringLiteral("native-arm64-devilutionx");
    case CloudRuntimeKind::NativeArm64GzDoom: return QStringLiteral("native-arm64-gzdoom");
    case CloudRuntimeKind::ThreeDMarkIpc: return QStringLiteral("3dmark-ipc");
    case CloudRuntimeKind::LinuxNative: return QStringLiteral("linux-native");
    case CloudRuntimeKind::LinuxX86_64: return QStringLiteral("linux-x86_64");
    }
    return QStringLiteral("wine-pe");
}

CloudRuntimeKind detectRuntimeKindForGame(const SteamGameEntry &game) {
    // 1. 3DMark Choros IPC check
    const QString exeBase = QFileInfo(game.exePath).fileName().toLower();
    if (game.appId == 223850u || exeBase == QLatin1String("3dmark.exe"))
        return CloudRuntimeKind::ThreeDMarkIpc;

    // 2. Populated PeBinaryProfile engine/arch hints
    switch (game.binaryProfile.engine) {
    case GameEngineKind::Godot3Native:
        return CloudRuntimeKind::NativeArm64Godot3;
    case GameEngineKind::Godot4Native:
        return CloudRuntimeKind::NativeArm64Godot4;
    case GameEngineKind::JavaLibGdx:
        return CloudRuntimeKind::NativeArm64Jvm;
    case GameEngineKind::NwjsNative:
        return CloudRuntimeKind::NativeArm64Nwjs;
    case GameEngineKind::Love2dNative:
        return CloudRuntimeKind::NativeArm64Love2d;
    case GameEngineKind::FnaMonoNative:
        return CloudRuntimeKind::NativeArm64FnaMono;
    case GameEngineKind::RenPyNative:
        return CloudRuntimeKind::NativeArm64RenPy;
    case GameEngineKind::ElectronNative:
        return CloudRuntimeKind::NativeArm64Electron;
    case GameEngineKind::HashLinkNative:
        return CloudRuntimeKind::NativeArm64HashLink;
    case GameEngineKind::EasyRpgNative:
        return CloudRuntimeKind::NativeArm64EasyRpg;
    case GameEngineKind::ScummVmNative:
        return CloudRuntimeKind::NativeArm64ScummVm;
    case GameEngineKind::AgsNative:
        return CloudRuntimeKind::NativeArm64Ags;
    case GameEngineKind::OpenMwNative:
        return CloudRuntimeKind::NativeArm64OpenMw;
    case GameEngineKind::DevilutionXNative:
        return CloudRuntimeKind::NativeArm64DevilutionX;
    case GameEngineKind::GzDoomNative:
        return CloudRuntimeKind::NativeArm64GzDoom;
    default:
        break;
    }

    if (game.binaryProfile.arch == PeArch::LinuxElfArm64)
        return CloudRuntimeKind::LinuxNative;
    if (game.binaryProfile.arch == PeArch::LinuxElfX64 || game.binaryProfile.arch == PeArch::LinuxElfX86)
        return CloudRuntimeKind::LinuxX86_64;

    // 3. Filesystem heuristics matching duosteam-run (for unscanned entries or tests)
    QStringList dirsToCheck;
    if (!game.exePath.isEmpty()) {
        const QString ed = QFileInfo(game.exePath).absolutePath();
        if (!ed.isEmpty())
            dirsToCheck.append(ed);
    }
    if (!game.installDir.isEmpty() && !dirsToCheck.contains(game.installDir))
        dirsToCheck.append(game.installDir);

    // Strict Godot 3 vs Godot 4 .pck detection
    for (const QString &d : dirsToCheck) {
        const QDir dir(d);
        if (!dir.exists())
            continue;
        if (!game.exePath.isEmpty()) {
            const QString stemPck = QFileInfo(game.exePath).completeBaseName() + QStringLiteral(".pck");
            const QFileInfoList pcks = dir.entryInfoList({QStringLiteral("*.pck")}, QDir::Files);
            for (const QFileInfo &fi : pcks) {
                if (fi.fileName().compare(stemPck, Qt::CaseInsensitive) == 0) {
                    const int maj = detectGodotPckMajorCloud(fi.absoluteFilePath());
                    if (maj == 3) return CloudRuntimeKind::NativeArm64Godot3;
                    if (maj == 4) return CloudRuntimeKind::NativeArm64Godot4;
                }
            }
        }
        const QFileInfoList allPcks = dir.entryInfoList({QStringLiteral("*.pck")}, QDir::Files);
        if (allPcks.size() == 1) {
            const int maj = detectGodotPckMajorCloud(allPcks.first().absoluteFilePath());
            if (maj == 3) return CloudRuntimeKind::NativeArm64Godot3;
            if (maj == 4) return CloudRuntimeKind::NativeArm64Godot4;
        }
    }

    // Native ARM64 JVM / libGDX detection
    if (game.exePath.toLower().endsWith(QLatin1String(".jar")))
        return CloudRuntimeKind::NativeArm64Jvm;
    for (const QString &d : dirsToCheck) {
        if (hasJvmLibGdxMarkerInDir(d))
            return CloudRuntimeKind::NativeArm64Jvm;
    }

    // Native ARM64 NW.js / HTML5 detection
    for (const QString &d : dirsToCheck) {
        if (hasNwjsMarkerInDir(d))
            return CloudRuntimeKind::NativeArm64Nwjs;
    }

    // Native ARM64 LÖVE 2D sibling love.dll detection
    for (const QString &d : dirsToCheck) {
        const QDir dir(d);
        if (dir.exists() && dirHasFileCiCloud(dir, QStringLiteral("love.dll")))
            return CloudRuntimeKind::NativeArm64Love2d;
    }

    // Full PE inspection fallback for embedded Godot4 GDPC, fused LÖVE 2D ZIP, and CLR+FNA/MonoGame
    if (!game.exePath.isEmpty() && QFileInfo::exists(game.exePath)) {
        const PeBinaryProfile inspected = PeInspector::inspectFile(game.exePath);
        if (inspected.valid) {
            switch (inspected.engine) {
            case GameEngineKind::Godot3Native:
                return CloudRuntimeKind::NativeArm64Godot3;
            case GameEngineKind::Godot4Native:
                return CloudRuntimeKind::NativeArm64Godot4;
            case GameEngineKind::Love2dNative:
                return CloudRuntimeKind::NativeArm64Love2d;
            case GameEngineKind::FnaMonoNative:
                return CloudRuntimeKind::NativeArm64FnaMono;
            case GameEngineKind::RenPyNative:
                return CloudRuntimeKind::NativeArm64RenPy;
            case GameEngineKind::ElectronNative:
                return CloudRuntimeKind::NativeArm64Electron;
            case GameEngineKind::HashLinkNative:
                return CloudRuntimeKind::NativeArm64HashLink;
            case GameEngineKind::EasyRpgNative:
                return CloudRuntimeKind::NativeArm64EasyRpg;
            case GameEngineKind::ScummVmNative:
                return CloudRuntimeKind::NativeArm64ScummVm;
            case GameEngineKind::AgsNative:
                return CloudRuntimeKind::NativeArm64Ags;
            case GameEngineKind::OpenMwNative:
                return CloudRuntimeKind::NativeArm64OpenMw;
            case GameEngineKind::DevilutionXNative:
                return CloudRuntimeKind::NativeArm64DevilutionX;
            case GameEngineKind::GzDoomNative:
                return CloudRuntimeKind::NativeArm64GzDoom;
            default:
                break;
            }
        }
    }

    // Direct Linux ELF executable check
    CloudRuntimeKind elfKind = CloudRuntimeKind::WinePe;
    if (detectElfRuntime(game.exePath, elfKind))
        return elfKind;

    return CloudRuntimeKind::WinePe;
}

QString CloudPathContext::effectiveOs() const {
    if (runtime == CloudRuntimeKind::WinePe || runtime == CloudRuntimeKind::ThreeDMarkIpc)
        return QStringLiteral("Windows");
    return QStringLiteral("Linux");
}

QString CloudPathContext::nwjsUserDataDefaultDir() const {
    const QString dataBase = xdgDataHome.isEmpty()
                                 ? (homeDir + QStringLiteral("/.local/share"))
                                 : xdgDataHome;
    return QDir::cleanPath(dataBase + QStringLiteral("/duosteam/nwjs-data/%1/Default").arg(gameKey));
}

CloudPathContext CloudPathContext::fromGame(const SteamGameEntry &game,
                                            const QString &steamId64,
                                            const QString &accountName,
                                            const QString &prefixesRoot) {
    CloudPathContext ctx;
    ctx.game = game;
    ctx.runtime = detectRuntimeKindForGame(game);
    ctx.steamId64 = steamId64.trimmed();
    ctx.accountName = accountName.trimmed();
    ctx.homeDir = QDir::cleanPath(QDir::homePath());
    ctx.xdgDataHome = QDir::cleanPath(duoshared::DuoPaths::xdgDataHome());
    ctx.xdgConfigHome = QDir::cleanPath(duoshared::DuoPaths::xdgConfigHome());

    if (!game.id.trimmed().isEmpty())
        ctx.gameKey = SteamCloudPaths::sanitizeGameKey(game.id);
    else if (game.appId > 0)
        ctx.gameKey = QStringLiteral("steam_%1").arg(game.appId);
    else
        ctx.gameKey = QStringLiteral("default");

    if (!game.launchCfg.prefixDir.trimmed().isEmpty()) {
        ctx.prefixDir = QDir::cleanPath(game.launchCfg.prefixDir.trimmed());
    } else {
        const QString basePfx = prefixesRoot.trimmed().isEmpty()
                                    ? (ctx.xdgDataHome + QStringLiteral("/duosteam/prefixes"))
                                    : prefixesRoot.trimmed();
        ctx.prefixDir = QDir::cleanPath(basePfx + QLatin1Char('/') + ctx.gameKey);
    }

    // Match duosteam-run's RealSteam routing: when steamMode == RealSteam, use the shared
    // steam-real-prefix if provisioned and the configured prefix does not contain Steam.exe.
    if (game.launchCfg.steamMode == SteamMode::RealSteam &&
        (ctx.runtime == CloudRuntimeKind::WinePe || ctx.runtime == CloudRuntimeKind::ThreeDMarkIpc)) {
        const auto hasSteamExe = [](const QString &pfx) {
            if (pfx.isEmpty())
                return false;
            return QFileInfo::exists(pfx + QStringLiteral("/drive_c/Program Files (x86)/Steam/steam.exe")) ||
                   QFileInfo::exists(pfx + QStringLiteral("/drive_c/Program Files (x86)/Steam/Steam.exe"));
        };
        if (!hasSteamExe(ctx.prefixDir)) {
            const QString envReal = qEnvironmentVariable("DUOSTEAM_REAL_PREFIX").trimmed();
            const QString realPfx = QDir::cleanPath(
                envReal.isEmpty() ? (ctx.homeDir + QStringLiteral("/.local/share/duosteam/steam-real-prefix")) : envReal);
            if (hasSteamExe(realPfx))
                ctx.prefixDir = realPfx;
        }
    }

    ctx.wineUser = detectWineUser(ctx.prefixDir);
    return ctx;
}

QString SteamCloudPaths::sanitizeGameKey(const QString &raw) {
    QString out;
    out.reserve(std::min<int>(static_cast<int>(raw.size()), 48));
    for (const QChar c : raw) {
        if (out.size() >= 48)
            break;
        if ((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) ||
            (c >= QLatin1Char('a') && c <= QLatin1Char('z')) ||
            (c >= QLatin1Char('0') && c <= QLatin1Char('9')) ||
            c == QLatin1Char('_') || c == QLatin1Char('-')) {
            out.append(c);
        } else {
            out.append(QLatin1Char('_'));
        }
    }
    return out.isEmpty() ? QStringLiteral("default") : out;
}

CloudUfsConfig SteamCloudPaths::parseUfsConfig(const QJsonObject &ufsObj) {
    CloudUfsConfig cfg;
    if (ufsObj.isEmpty())
        return cfg;

    auto findInsensitive = [](const QJsonObject &o, const QString &k) -> QJsonValue {
        if (o.contains(k))
            return o.value(k);
        for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
            if (it.key().compare(k, Qt::CaseInsensitive) == 0)
                return it.value();
        }
        return {};
    };

    auto toInt64 = [](const QJsonValue &v) -> qint64 {
        if (v.isString())
            return v.toString().trimmed().toLongLong();
        return v.toVariant().toLongLong();
    };

    cfg.quotaBytes = toInt64(findInsensitive(ufsObj, QStringLiteral("quota")));
    cfg.maxNumFiles = static_cast<int>(toInt64(findInsensitive(ufsObj, QStringLiteral("maxnumfiles"))));

    const QJsonObject saveFilesObj = findInsensitive(ufsObj, QStringLiteral("savefiles")).toObject();
    for (const QString &key : sortedNumericFirstKeys(saveFilesObj)) {
        const QJsonObject entry = saveFilesObj.value(key).toObject();
        if (entry.isEmpty())
            continue;
        CloudUfsSaveFileRule rule;
        rule.root = findInsensitive(entry, QStringLiteral("root")).toString().trimmed();
        rule.path = findInsensitive(entry, QStringLiteral("path")).toString().trimmed();
        rule.pattern = findInsensitive(entry, QStringLiteral("pattern")).toString().trimmed();
        if (rule.pattern.isEmpty())
            rule.pattern = QStringLiteral("*");
        const QJsonValue recVal = findInsensitive(entry, QStringLiteral("recursive"));
        if (recVal.isBool()) {
            rule.recursive = recVal.toBool();
        } else {
            const QString recStr = recVal.toVariant().toString().trimmed().toLower();
            rule.recursive = (recStr == QLatin1String("1") || recStr == QLatin1String("true"));
        }

        const QJsonValue platVal = findInsensitive(entry, QStringLiteral("platforms"));
        if (platVal.isObject()) {
            const QJsonObject platObj = platVal.toObject();
            for (const QString &pk : sortedNumericFirstKeys(platObj)) {
                const QString pv = platObj.value(pk).toString().trimmed();
                if (!pv.isEmpty())
                    rule.platforms.append(pv);
            }
        } else if (platVal.isArray()) {
            for (const QJsonValue &pv : platVal.toArray()) {
                const QString ps = pv.toString().trimmed();
                if (!ps.isEmpty())
                    rule.platforms.append(ps);
            }
        } else if (platVal.isString()) {
            const QString ps = platVal.toString().trimmed();
            if (!ps.isEmpty())
                rule.platforms.append(ps);
        }

        if (!rule.root.isEmpty())
            cfg.saveFiles.append(std::move(rule));
    }

    const QJsonObject overridesObj = findInsensitive(ufsObj, QStringLiteral("rootoverrides")).toObject();
    for (const QString &key : sortedNumericFirstKeys(overridesObj)) {
        const QJsonObject entry = overridesObj.value(key).toObject();
        if (entry.isEmpty())
            continue;
        CloudUfsRootOverride ov;
        ov.root = findInsensitive(entry, QStringLiteral("root")).toString().trimmed();
        ov.os = findInsensitive(entry, QStringLiteral("os")).toString().trimmed();
        ov.osCompare = findInsensitive(entry, QStringLiteral("oscompare")).toString().trimmed();
        if (ov.osCompare.isEmpty())
            ov.osCompare = QStringLiteral("=");
        ov.useInstead = findInsensitive(entry, QStringLiteral("useinstead")).toString().trimmed();
        ov.addPath = findInsensitive(entry, QStringLiteral("addpath")).toString().trimmed();

        const QJsonObject xformsObj = findInsensitive(entry, QStringLiteral("pathtransforms")).toObject();
        for (const QString &tk : sortedNumericFirstKeys(xformsObj)) {
            const QJsonObject tEntry = xformsObj.value(tk).toObject();
            if (tEntry.isEmpty())
                continue;
            CloudUfsPathTransform tr;
            tr.find = findInsensitive(tEntry, QStringLiteral("find")).toString();
            tr.replace = findInsensitive(tEntry, QStringLiteral("replace")).toString();
            if (!tr.find.isEmpty())
                ov.pathTransforms.append(std::move(tr));
        }

        if (!ov.root.isEmpty())
            cfg.rootOverrides.append(std::move(ov));
    }

    return cfg;
}

QString SteamCloudPaths::expandPlaceholders(const QString &input, const QString &steamId64) {
    if (input.isEmpty())
        return input;

    const QString id64 = steamId64.trimmed();
    QString accountId3;
    bool ok = false;
    const quint64 num64 = id64.toULongLong(&ok);
    if (ok && num64 >= kSteamId64Base)
        accountId3 = QString::number(num64 - kSteamId64Base);

    QString out = input;
    if (!id64.isEmpty()) {
        out.replace(QStringLiteral("{64BitSteamID}"), id64, Qt::CaseInsensitive);
        out.replace(QStringLiteral("%64BitSteamID%"), id64, Qt::CaseInsensitive);
    }
    if (!accountId3.isEmpty()) {
        out.replace(QStringLiteral("{Steam3AccountID}"), accountId3, Qt::CaseInsensitive);
        out.replace(QStringLiteral("%Steam3AccountID%"), accountId3, Qt::CaseInsensitive);
    }
    return out;
}

QString SteamCloudPaths::canonicalizeRootName(const QString &rootName) {
    const QString trimmed = rootName.trimmed();
    const QString low = trimmed.toLower();
    if (low.isEmpty() || low == QLatin1String("steamremotestorage") || low == QLatin1String("default"))
        return {};
    if (low == QLatin1String("gameinstall"))
        return QStringLiteral("GameInstall");
    if (low == QLatin1String("appinstalldirectory"))
        return QStringLiteral("AppInstallDirectory");
    if (low == QLatin1String("winmydocuments"))
        return QStringLiteral("WinMyDocuments");
    if (low == QLatin1String("winappdatalocal"))
        return QStringLiteral("WinAppDataLocal");
    if (low == QLatin1String("winappdataroaming"))
        return QStringLiteral("WinAppDataRoaming");
    if (low == QLatin1String("winappdatalocallow") || low == QLatin1String("winappdatallocallow"))
        return QStringLiteral("WinAppDataLocalLow");
    if (low == QLatin1String("winsavedgames"))
        return QStringLiteral("WinSavedGames");
    if (low == QLatin1String("steamuserbasefixed"))
        return QStringLiteral("SteamUserBaseFixed");
    if (low == QLatin1String("steamuserdata"))
        return QStringLiteral("SteamUserData");
    if (low == QLatin1String("steamclouddocuments"))
        return QStringLiteral("SteamCloudDocuments");
    if (low == QLatin1String("linuxhome"))
        return QStringLiteral("LinuxHome");
    if (low == QLatin1String("linuxxdgdatahome"))
        return QStringLiteral("LinuxXdgDataHome");
    if (low == QLatin1String("linuxxdgconfighome"))
        return QStringLiteral("LinuxXdgConfigHome");
    if (low == QLatin1String("machome"))
        return QStringLiteral("MacHome");
    if (low == QLatin1String("macappsupport"))
        return QStringLiteral("MacAppSupport");
    if (low == QLatin1String("macdocuments"))
        return QStringLiteral("MacDocuments");
    if (low == QLatin1String("maccaches"))
        return QStringLiteral("MacCaches");
    if (low == QLatin1String("maclibrary"))
        return QStringLiteral("MacLibrary");
    return trimmed;
}

QString SteamCloudPaths::canonicalizeCloudPath(const QString &fullCloudName) {
    QString norm = normalizeSlashes(fullCloudName.trimmed());
    if (norm.isEmpty())
        return {};
    if (norm.startsWith(QLatin1Char('%'))) {
        const int secondPct = norm.indexOf(QLatin1Char('%'), 1);
        if (secondPct > 1) {
            const QString canonRoot = canonicalizeRootName(norm.mid(1, secondPct - 1));
            QString rel = norm.mid(secondPct + 1);
            while (rel.startsWith(QLatin1Char('/')))
                rel.remove(0, 1);
            while (rel.startsWith(QLatin1String("./")))
                rel.remove(0, 2);
            if (rel == QLatin1String("."))
                rel.clear();
            if (canonRoot.isEmpty())
                return rel;
            return QLatin1Char('%') + canonRoot + QLatin1Char('%') + rel;
        }
    }
    while (norm.startsWith(QLatin1String("./")))
        norm.remove(0, 2);
    if (norm == QLatin1String("."))
        norm.clear();
    return norm;
}

QString SteamCloudPaths::cloudLookupKey(const QString &fullCloudName) {
    return canonicalizeCloudPath(fullCloudName).toLower();
}

QString SteamCloudPaths::buildFullCloudName(const QString &pathPrefix, const QString &fileName) {
    QString prefix = normalizeSlashes(pathPrefix.trimmed());
    QString name = normalizeSlashes(fileName.trimmed());
    while (name.startsWith(QLatin1Char('/')))
        name.remove(0, 1);

    if (prefix.isEmpty())
        return canonicalizeCloudPath(name);
    if (name.isEmpty())
        return canonicalizeCloudPath(prefix);

    if (!prefix.endsWith(QLatin1Char('/')) && !prefix.endsWith(QLatin1Char('%')))
        prefix.append(QLatin1Char('/'));
    return canonicalizeCloudPath(prefix + name);
}

bool SteamCloudPaths::isSafeRelativePath(const QString &relPath) {
    if (relPath.isEmpty())
        return false;
    if (relPath.contains(QChar(0)))
        return false;

    const QString norm = normalizeSlashes(relPath);
    if (norm.startsWith(QLatin1Char('/')))
        return false;
    if (norm.size() >= 2 && norm.at(1) == QLatin1Char(':'))
        return false;

    const QStringList parts = norm.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    for (const QString &seg : parts) {
        if (seg.isEmpty() || seg == QLatin1String(".") || seg == QLatin1String(".."))
            return false;
    }
    return true;
}

bool SteamCloudPaths::isHygieneExcluded(const QString &relPathOrName) {
    const QString norm = normalizeSlashes(relPathOrName);
    const QStringList parts = norm.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return true;

    for (const QString &part : parts) {
        const QString low = part.toLower();
        if (low == QLatin1String("crash reports") ||
            low == QLatin1String("crashpad") ||
            low == QLatin1String("duosteam_steam_stats.json") ||
            low == QLatin1String("remotecache.vdf") ||
            low == QLatin1String(".ds_store") ||
            low == QLatin1String("thumbs.db") ||
            low.startsWith(QLatin1String("singleton"))) {
            return true;
        }
    }

    const QString leafLow = parts.last().toLower();
    if (leafLow.endsWith(QLatin1String(".tmp")) ||
        leafLow.endsWith(QLatin1String(".duocloud.tmp")) ||
        leafLow.endsWith(QLatin1String(".log"))) {
        return true;
    }

    return false;
}

bool SteamCloudPaths::matchesGlobPattern(const QString &fileName, const QString &pattern) {
    const QString pat = pattern.trimmed();
    if (pat.isEmpty() || pat == QLatin1String("*") || pat == QLatin1String("*.*")) {
        if (pat == QLatin1String("*.*"))
            return fileName.contains(QLatin1Char('.'));
        return true;
    }
    const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(pat),
                                QRegularExpression::CaseInsensitiveOption);
    return re.match(fileName).hasMatch();
}

QString SteamCloudPaths::resolveRoot0LocalDir(const CloudPathContext &ctx) {
    const bool isWine = (ctx.runtime == CloudRuntimeKind::WinePe || ctx.runtime == CloudRuntimeKind::ThreeDMarkIpc);
    if (isWine) {
        if (ctx.prefixDir.isEmpty())
            return {};
        return QDir::cleanPath(ctx.prefixDir +
                               QStringLiteral("/drive_c/users/%1/AppData/Roaming/GSE Saves/%2/remote")
                                   .arg(ctx.wineUser)
                                   .arg(ctx.game.appId));
    }
    const QString dataBase = ctx.xdgDataHome.isEmpty()
                                 ? (ctx.homeDir + QStringLiteral("/.local/share"))
                                 : ctx.xdgDataHome;
    if (ctx.runtime == CloudRuntimeKind::NativeArm64Nwjs) {
        return QDir::cleanPath(dataBase + QStringLiteral("/duosteam/greenworks/%1/cloud").arg(ctx.game.appId));
    }
    return QDir::cleanPath(dataBase + QStringLiteral("/duosteam/cloud-remote/%1/remote").arg(ctx.game.appId));
}

QString SteamCloudPaths::resolveRuleLocalDir(const CloudPathContext &ctx,
                                             const CloudUfsConfig &ufs,
                                             const CloudUfsSaveFileRule &rule) {
    if (!ruleAppliesToContext(ctx, ufs, rule))
        return {};
    const EffectiveRootPath eff = resolveEffectiveLocalTarget(ctx, ufs, rule.root, rule.path);
    if (eff.baseDir.isEmpty())
        return {};
    if (eff.relPath.isEmpty())
        return QDir::cleanPath(eff.baseDir);
    if (!isSafeRelativePath(eff.relPath))
        return {};
    return QDir::cleanPath(eff.baseDir + QLatin1Char('/') + eff.relPath);
}

QString SteamCloudPaths::mapCloudFileToLocalPath(const CloudPathContext &ctx,
                                                 const CloudUfsConfig &ufs,
                                                 const QString &fullCloudName,
                                                 QString *errorOut) {
    if (errorOut)
        errorOut->clear();

    const QString norm = normalizeSlashes(fullCloudName.trimmed());
    if (norm.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Empty cloud filename");
        return {};
    }

    QString baseRoot;
    QString cloudRel;
    if (norm.startsWith(QLatin1Char('%'))) {
        const int secondPct = norm.indexOf(QLatin1Char('%'), 1);
        if (secondPct <= 1) {
            if (errorOut)
                *errorOut = QStringLiteral("Malformed root prefix in cloud path: %1").arg(norm);
            return {};
        }
        baseRoot = canonicalizeRootName(norm.mid(1, secondPct - 1));
        cloudRel = norm.mid(secondPct + 1);
        while (cloudRel.startsWith(QLatin1Char('/')))
            cloudRel.remove(0, 1);
        while (cloudRel.startsWith(QLatin1String("./")))
            cloudRel.remove(0, 2);
    } else {
        baseRoot.clear(); // Root 0 (ISteamRemoteStorage)
        cloudRel = norm;
        while (cloudRel.startsWith(QLatin1String("./")))
            cloudRel.remove(0, 2);
    }

    const QString expandedRel = expandPlaceholders(cloudRel, ctx.steamId64);
    if (!isSafeRelativePath(expandedRel)) {
        if (errorOut)
            *errorOut = QStringLiteral("Unsafe relative cloud path rejected: %1").arg(fullCloudName);
        return {};
    }

    if (baseRoot.isEmpty()) {
        const QString root0Dir = resolveRoot0LocalDir(ctx);
        if (root0Dir.isEmpty()) {
            if (errorOut)
                *errorOut = QStringLiteral("Root 0 directory unavailable");
            return {};
        }
        const QString fullLocal = QDir::cleanPath(root0Dir + QLatin1Char('/') + expandedRel);
        if (!isPathStrictlyInsideDir(fullLocal, root0Dir)) {
            if (errorOut)
                *errorOut = QStringLiteral("Root 0 path escaped save directory");
            return {};
        }
        return fullLocal;
    }

    const EffectiveRootPath eff = resolveEffectiveLocalTarget(ctx, ufs, baseRoot, expandedRel);
    if (eff.baseDir.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Unsupported cloud root '%1' on %2").arg(baseRoot, ctx.effectiveOs());
        return {};
    }
    if (!isSafeRelativePath(eff.relPath)) {
        if (errorOut)
            *errorOut = QStringLiteral("Resolved relative path is unsafe: %1").arg(eff.relPath);
        return {};
    }

    const QString fullLocal = QDir::cleanPath(eff.baseDir + QLatin1Char('/') + eff.relPath);
    if (!isPathStrictlyInsideDir(fullLocal, eff.baseDir)) {
        if (errorOut)
            *errorOut = QStringLiteral("Resolved path escaped root directory: %1").arg(fullLocal);
        return {};
    }
    return fullLocal;
}

QString SteamCloudPaths::computeFileSha1Hex(const QString &filePath, qint64 *outSize) {
    if (outSize)
        *outSize = 0;
    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hasher(QCryptographicHash::Sha1);
    QByteArray buf(65536, Qt::Uninitialized);
    qint64 total = 0;
    while (!f.atEnd()) {
        const qint64 n = f.read(buf.data(), buf.size());
        if (n <= 0)
            break;
        hasher.addData(QByteArrayView(buf.constData(), n));
        total += n;
    }
    if (outSize)
        *outSize = total;
    return QString::fromLatin1(hasher.result().toHex());
}

QVector<CloudLocalFile> SteamCloudPaths::scanLocalSaveFiles(const CloudPathContext &ctx,
                                                            const CloudUfsConfig &ufs) {
    QVector<CloudLocalFile> results;
    QSet<QString> seenCloudKeys;
    QSet<QString> seenLocalPaths;

    auto scanDirectory = [&](const QString &localDir,
                             const QString &canonicalPrefix,
                             const QString &pattern,
                             bool recursive,
                             quint32 platformsMask) {
        if (localDir.isEmpty() || !QDir(localDir).exists())
            return;
        const QDir baseQDir(localDir);
        const QDirIterator::IteratorFlags flags =
            recursive ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags;
        QDirIterator it(localDir, QDir::Files | QDir::NoDotAndDotDot, flags);
        while (it.hasNext()) {
            const QString absFile = QDir::cleanPath(it.next());
            const QFileInfo fi(absFile);
            if (fi.isSymLink()) {
                // Reject symlinks escaping the save directory.
                if (!isPathStrictlyInsideDir(absFile, localDir))
                    continue;
            }
            const QString relFromRuleDir = normalizeSlashes(baseQDir.relativeFilePath(absFile));
            if (!isSafeRelativePath(relFromRuleDir))
                continue;
            if (isHygieneExcluded(relFromRuleDir))
                continue;
            if (!matchesGlobPattern(fi.fileName(), pattern))
                continue;

            const QString cloudPath = buildFullCloudName(canonicalPrefix, relFromRuleDir);
            const QString lookupKey = cloudLookupKey(cloudPath);
            if (cloudPath.isEmpty() || lookupKey.isEmpty() ||
                seenCloudKeys.contains(lookupKey) || seenLocalPaths.contains(absFile)) {
                continue;
            }

            qint64 fileSize = 0;
            const QString sha1 = computeFileSha1Hex(absFile, &fileSize);
            if (sha1.isEmpty())
                continue;

            seenCloudKeys.insert(lookupKey);
            seenLocalPaths.insert(absFile);
            CloudLocalFile clf;
            clf.cloudPath = cloudPath;
            clf.localPath = absFile;
            clf.sha1Hex = sha1;
            clf.sizeBytes = fileSize;
            clf.mtimeSecs = fi.lastModified().toSecsSinceEpoch();
            clf.platformsToSync = platformsMask;
            results.append(std::move(clf));
        }
    };

    // 1. Scan all applicable Auto-Cloud (ufs.savefiles) rules
    for (const CloudUfsSaveFileRule &rule : ufs.saveFiles) {
        if (!ruleAppliesToContext(ctx, ufs, rule))
            continue;
        const QString localRuleDir = resolveRuleLocalDir(ctx, ufs, rule);
        if (localRuleDir.isEmpty())
            continue;

        // Canonical Steam Cloud prefix ALWAYS uses Valve's canonical PascalCase root + expanded rule.path!
        // (PICS ufs.savefiles often writes lowercase "gameinstall", while Valve CM returns "%GameInstall%".)
        const QString canonRoot = canonicalizeRootName(rule.root);
        const QString expandedBaseRel = trimRelPath(expandPlaceholders(rule.path, ctx.steamId64));
        QString canonicalPrefix;
        if (!canonRoot.isEmpty())
            canonicalPrefix = QLatin1Char('%') + canonRoot + QLatin1Char('%');
        if (!expandedBaseRel.isEmpty())
            canonicalPrefix += expandedBaseRel + QLatin1Char('/');

        scanDirectory(localRuleDir, canonicalPrefix, rule.pattern, rule.recursive, platformsMaskForRule(rule));
    }

    // 2. Scan Root 0 (ISteamRemoteStorage) local directory if present
    const QString root0Dir = resolveRoot0LocalDir(ctx);
    if (!root0Dir.isEmpty() && QDir(root0Dir).exists()) {
        scanDirectory(root0Dir, QString(), QStringLiteral("*"), true, 0xFFFFFFFFu);
    }

    std::sort(results.begin(), results.end(), [](const CloudLocalFile &a, const CloudLocalFile &b) {
        return a.cloudPath < b.cloudPath;
    });
    return results;
}

} // namespace duosteam
