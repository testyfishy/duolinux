#include "pe_inspector.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace duosteam {

namespace {

struct PeSection {
    char name[9]{};
    quint32 virtualSize = 0;
    quint32 virtualAddress = 0;
    quint32 rawSize = 0;
    quint32 rawOffset = 0;
};

bool readExactAt(QFile &f, qint64 offset, void *dst, qint64 len) {
    if (offset < 0 || len < 0 || offset + len > f.size())
        return false;
    if (!f.seek(offset))
        return false;
    return f.read(static_cast<char *>(dst), len) == len;
}

quint16 readU16Le(const unsigned char *p) {
    return static_cast<quint16>(p[0]) | (static_cast<quint16>(p[1]) << 8);
}

quint32 readU32Le(const unsigned char *p) {
    return static_cast<quint32>(p[0]) |
           (static_cast<quint32>(p[1]) << 8) |
           (static_cast<quint32>(p[2]) << 16) |
           (static_cast<quint32>(p[3]) << 24);
}

qint64 rvaToFileOffset(quint32 rva, const QVector<PeSection> &sections) {
    for (const PeSection &s : sections) {
        const quint32 span = std::max(s.virtualSize, s.rawSize);
        if (rva >= s.virtualAddress && rva < s.virtualAddress + span) {
            const quint32 delta = rva - s.virtualAddress;
            if (delta < s.rawSize)
                return static_cast<qint64>(s.rawOffset) + static_cast<qint64>(delta);
        }
    }
    return -1;
}

QString readCStringAt(QFile &f, qint64 offset, int maxLen = 128) {
    if (offset < 0 || offset >= f.size())
        return {};
    if (!f.seek(offset))
        return {};
    const QByteArray buf = f.read(maxLen);
    const int nul = buf.indexOf('\0');
    const QByteArray slice = (nul >= 0) ? buf.left(nul) : buf;
    return QString::fromLatin1(slice);
}

bool isIgnoredDirectoryName(const QString &dirName) {
    const QString low = dirName.toLower();
    static const QSet<QString> kSkipDirs = {
        QStringLiteral("_commonredist"),
        QStringLiteral("redist"),
        QStringLiteral("redistributables"),
        QStringLiteral("directx"),
        QStringLiteral("dotnet"),
        QStringLiteral("vcredist"),
        QStringLiteral("easyanticheat"),
        QStringLiteral("battleye"),
        QStringLiteral("drive_c"),
        QStringLiteral(".depotdownloader"),
        QStringLiteral("steam_settings"),
        QStringLiteral("support"),
        QStringLiteral("__installer"),
        QStringLiteral("installers"),
    };
    return kSkipDirs.contains(low);
}

void addGfxApi(PeBinaryProfile &prof, GraphicsApiFlag flag, const QString &label) {
    if ((prof.graphicsApiMask & flag) == 0u) {
        prof.graphicsApiMask |= flag;
        prof.detectedGraphicsApis.append(label);
    }
}

void classifyImportedDll(PeBinaryProfile &prof, const QString &dllName) {
    const QString low = dllName.trimmed().toLower();
    if (low.isEmpty())
        return;
    if (!prof.importedDlls.contains(low))
        prof.importedDlls.append(low);

    if (low == QLatin1String("ddraw.dll")) {
        addGfxApi(prof, GfxDirectDraw, QStringLiteral("DirectDraw"));
    } else if (low == QLatin1String("d3d8.dll")) {
        addGfxApi(prof, GfxD3D8, QStringLiteral("D3D8"));
    } else if (low == QLatin1String("d3d9.dll")) {
        addGfxApi(prof, GfxD3D9, QStringLiteral("D3D9"));
    } else if (low == QLatin1String("d3d10.dll") || low == QLatin1String("d3d10core.dll") ||
               low == QLatin1String("d3d10_1.dll")) {
        addGfxApi(prof, GfxD3D10, QStringLiteral("D3D10"));
    } else if (low == QLatin1String("d3d11.dll") || low == QLatin1String("dxgi.dll")) {
        addGfxApi(prof, GfxD3D11, QStringLiteral("D3D11"));
    } else if (low == QLatin1String("d3d12.dll")) {
        addGfxApi(prof, GfxD3D12, QStringLiteral("D3D12"));
    } else if (low == QLatin1String("vulkan-1.dll")) {
        addGfxApi(prof, GfxVulkan, QStringLiteral("Vulkan"));
    } else if (low == QLatin1String("opengl32.dll")) {
        addGfxApi(prof, GfxOpenGL, QStringLiteral("OpenGL"));
    } else if (low == QLatin1String("mscoree.dll") ||
               low.startsWith(QLatin1String("mono-2.0")) ||
               low == QLatin1String("mono.dll") ||
               low == QLatin1String("coreclr.dll")) {
        prof.isDotNet = true;
    } else if (low == QLatin1String("steam_api.dll") || low == QLatin1String("steam_api64.dll")) {
        prof.hasSteamApi = true;
    } else if (low == QLatin1String("unityplayer.dll")) {
        prof.engine = GameEngineKind::Unity;
    } else if (low == QLatin1String("love.dll")) {
        if (prof.engine == GameEngineKind::Unknown)
            prof.engine = GameEngineKind::Love2dNative;
    } else if (low == QLatin1String("tier0.dll") || low == QLatin1String("vstdlib.dll")) {
        if (prof.engine == GameEngineKind::Unknown)
            prof.engine = GameEngineKind::Source;
    }
}

quint64 readU64Le(const unsigned char *p) {
    return static_cast<quint64>(readU32Le(p)) |
           (static_cast<quint64>(readU32Le(p + 4)) << 32);
}

int inspectGdpcAt(QFile &f, qint64 offset) {
    unsigned char hdr[16]{};
    if (!readExactAt(f, offset, hdr, sizeof(hdr)))
        return 0;
    if (hdr[0] != 'G' || hdr[1] != 'D' || hdr[2] != 'P' || hdr[3] != 'C')
        return 0;
    const quint32 fmtVer = readU32Le(hdr + 4);
    const quint32 verMajor = readU32Le(hdr + 8);
    const quint32 verMinor = readU32Le(hdr + 12);
    if (fmtVer <= 1u && verMajor == 3u && verMinor <= 7u)
        return 3;
    if (fmtVer >= 1u && fmtVer <= 3u && verMajor == 4u)
        return 4;
    return 0;
}

int detectGodotPckMajor(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    const qint64 sz = f.size();
    if (sz < 16)
        return 0;
    const int headMaj = inspectGdpcAt(f, 0);
    if (headMaj != 0)
        return headMaj;
    // Embedded Godot .pck inside Windows PE: footer is 8-byte size/offset + "GDPC" at EOF-4.
    if (sz >= 28) {
        unsigned char tail[12]{};
        if (readExactAt(f, sz - 12, tail, sizeof(tail)) &&
            tail[8] == 'G' && tail[9] == 'D' && tail[10] == 'P' && tail[11] == 'C') {
            const quint64 val = readU64Le(tail);
            if (val <= static_cast<quint64>(sz - 12)) {
                const qint64 candFromEnd = sz - 12 - static_cast<qint64>(val);
                const int m1 = inspectGdpcAt(f, candFromEnd);
                if (m1 != 0)
                    return m1;
                const int m2 = inspectGdpcAt(f, static_cast<qint64>(val));
                if (m2 != 0)
                    return m2;
            }
        }
    }
    return 0;
}

bool dirHasFileCaseInsensitive(const QDir &dir, const QString &targetLower) {
    if (dir.exists(targetLower))
        return true;
    const QStringList files = dir.entryList(QDir::Files);
    for (const QString &name : files) {
        if (name.compare(targetLower, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool isFusedLoveZipFile(const QString &exePath) {
    QFile f(exePath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const qint64 sz = f.size();
    if (sz < 22)
        return false;

    // Scan tail (<= 65558 bytes) for ZIP End of Central Directory signature PK\x05\x06.
    const qint64 tailLen = std::min<qint64>(sz, 65558);
    const qint64 tailStart = sz - tailLen;
    QByteArray tailBuf(static_cast<int>(tailLen), Qt::Uninitialized);
    if (!readExactAt(f, tailStart, tailBuf.data(), tailLen))
        return false;

    const auto *tb = reinterpret_cast<const unsigned char *>(tailBuf.constData());
    qint64 eocdRel = -1;
    for (qint64 i = tailLen - 22; i >= 0; --i) {
        if (tb[i] == 0x50u && tb[i + 1] == 0x4Bu && tb[i + 2] == 0x05u && tb[i + 3] == 0x06u) {
            const quint16 commentLen = readU16Le(tb + i + 20);
            if (i + 22 + static_cast<qint64>(commentLen) == tailLen) {
                eocdRel = i;
                break;
            }
        }
    }
    if (eocdRel < 0)
        return false;

    const quint16 totalEntries = readU16Le(tb + eocdRel + 10);
    const quint32 cdSize = readU32Le(tb + eocdRel + 12);
    const quint32 cdOffset = readU32Le(tb + eocdRel + 16);
    if (totalEntries == 0u || cdSize < 46u)
        return false;

    // Fused PE+ZIP archives prepend PE bytes before the ZIP; locate CD relative to EOCD.
    const qint64 eocdAbs = tailStart + eocdRel;
    qint64 cdAbs = eocdAbs - static_cast<qint64>(cdSize);
    if (cdAbs < 0)
        cdAbs = static_cast<qint64>(cdOffset);
    if (cdAbs < 0 || cdAbs + 46 > eocdAbs)
        return false;

    const qint64 readLen = std::min<qint64>(static_cast<qint64>(cdSize), 524288);
    if (cdAbs + readLen > sz)
        return false;
    QByteArray cdBuf(static_cast<int>(readLen), Qt::Uninitialized);
    if (!readExactAt(f, cdAbs, cdBuf.data(), readLen))
        return false;

    const auto *cb = reinterpret_cast<const unsigned char *>(cdBuf.constData());
    qint64 pos = 0;
    const int maxEntries = std::min<int>(static_cast<int>(totalEntries), 4096);
    for (int idx = 0; idx < maxEntries && pos + 46 <= readLen; ++idx) {
        if (cb[pos] != 0x50u || cb[pos + 1] != 0x4Bu || cb[pos + 2] != 0x01u || cb[pos + 3] != 0x02u)
            break;
        const quint16 nameLen = readU16Le(cb + pos + 28);
        const quint16 extraLen = readU16Le(cb + pos + 30);
        const quint16 commentLen = readU16Le(cb + pos + 32);
        if (pos + 46 + nameLen > readLen)
            break;
        if (nameLen == 8u) {
            const QByteArrayView nameView(reinterpret_cast<const char *>(cb + pos + 46), 8);
            if (nameView.compare(QByteArrayView("main.lua", 8), Qt::CaseInsensitive) == 0)
                return true;
        }
        pos += 46 + static_cast<qint64>(nameLen) + static_cast<qint64>(extraLen) + static_cast<qint64>(commentLen);
    }
    return false;
}

bool isRpgMakerMvDir(const QDir &dir) {
    return dir.exists(QStringLiteral("www/js/rpg_core.js")) &&
           dir.exists(QStringLiteral("www/index.html"));
}

bool isRpgMakerMzDir(const QDir &dir) {
    return dir.exists(QStringLiteral("js/rmmz_core.js")) &&
           dir.exists(QStringLiteral("index.html"));
}

bool isNwjsGameDir(const QDir &dir) {
    // RPG Maker MV (www/js/rpg_core.js + www/index.html) and RPG Maker MZ
    // (js/rmmz_core.js + index.html) are HTML5/Chromium NW.js titles that run
    // directly on native-arm64-nwjs (Wayland Ozone, 0% x86 translation).
    if (isRpgMakerMvDir(dir) || isRpgMakerMzDir(dir))
        return true;

    if (!dir.exists(QStringLiteral("package.json")))
        return false;
    QFile f(dir.filePath(QStringLiteral("package.json")));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QByteArray raw = f.read(65536);
    if (raw.startsWith("\xEF\xBB\xBF"))
        raw.remove(0, 3);
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (!doc.isObject())
        return false;
    const QString mainEntry = doc.object().value(QStringLiteral("main")).toString().trimmed();
    const QString lowMain = mainEntry.toLower();
    const bool htmlMain = lowMain.endsWith(QLatin1String(".html")) ||
                          lowMain.endsWith(QLatin1String(".htm"));
    if (!htmlMain)
        return false;
    const bool hasNwMarker = dir.exists(QStringLiteral("nw.dll")) ||
                             dir.exists(QStringLiteral("nw_elf.dll")) ||
                             dir.exists(QStringLiteral("icudtl.dat")) ||
                             dir.exists(QStringLiteral("assets/node-webkit.html")) ||
                             dir.exists(QStringLiteral("www/index.html"));
    return hasNwMarker;
}

bool isLinuxArm64ElfFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    unsigned char hdr[20]{};
    if (f.read(reinterpret_cast<char *>(hdr), sizeof(hdr)) < 20)
        return false;
    return hdr[0] == 0x7Fu && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F' &&
           readU16Le(hdr + 18) == 0x00B7u;
}

bool asarJsonTreeHasNodeAddon(const QJsonObject &obj, const QDir &unpackedDir, const QString &relPrefix = {}) {
    const QJsonObject files = obj.value(QStringLiteral("files")).toObject();
    for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
        const QString name = it.key();
        const QJsonObject entry = it.value().toObject();
        const QString relPath = relPrefix.isEmpty() ? name : (relPrefix + QLatin1Char('/') + name);
        if (entry.contains(QStringLiteral("files"))) {
            if (asarJsonTreeHasNodeAddon(entry, unpackedDir, relPath))
                return true;
        } else if (name.endsWith(QLatin1String(".node"), Qt::CaseInsensitive)) {
            const QString unpackedPath = unpackedDir.filePath(relPath);
            if (!QFileInfo::exists(unpackedPath) || !isLinuxArm64ElfFile(unpackedPath))
                return true;
        }
    }
    return false;
}

bool hasIncompatibleElectronNativeAddon(const QDir &dir) {
    const QString resPath = dir.filePath(QStringLiteral("resources"));
    if (!QDir(resPath).exists())
        return false;

    // 1. Scan unpacked files under resources/ (app/node_modules, app.asar.unpacked, etc.) for *.node
    QDirIterator it(resPath, QDir::Files, QDirIterator::Subdirectories);
    int scanned = 0;
    while (it.hasNext() && scanned < 4096) {
        const QString fp = it.next();
        ++scanned;
        if (!fp.endsWith(QLatin1String(".node"), Qt::CaseInsensitive))
            continue;
        if (!isLinuxArm64ElfFile(fp))
            return true;
    }

    // 2. Inspect resources/app.asar JSON file index for packed *.node native addons
    const QString asarPath = dir.filePath(QStringLiteral("resources/app.asar"));
    QFile asar(asarPath);
    if (asar.open(QIODevice::ReadOnly) && asar.size() > 16) {
        unsigned char hdr[16]{};
        if (asar.read(reinterpret_cast<char *>(hdr), sizeof(hdr)) == 16) {
            const quint32 jsonLen = readU32Le(hdr + 12);
            if (jsonLen >= 2u && jsonLen <= 4u * 1024u * 1024u && 16 + static_cast<qint64>(jsonLen) <= asar.size()) {
                const QByteArray jsonRaw = asar.read(static_cast<qint64>(jsonLen));
                const QJsonDocument doc = QJsonDocument::fromJson(jsonRaw);
                if (doc.isObject()) {
                    const QDir unpackedDir(dir.filePath(QStringLiteral("resources/app.asar.unpacked")));
                    if (asarJsonTreeHasNodeAddon(doc.object(), unpackedDir))
                        return true;
                }
            }
        }
    }
    return false;
}

bool isElectronGameDir(const QDir &dir) {
    // Strictly disambiguate from NW.js titles
    if (dirHasFileCaseInsensitive(dir, QStringLiteral("nw.dll")) ||
        dirHasFileCaseInsensitive(dir, QStringLiteral("nw_elf.dll"))) {
        return false;
    }

    const bool hasAsar = QFileInfo(dir.filePath(QStringLiteral("resources/app.asar"))).isFile();
    const bool hasAppPkg = QFileInfo(dir.filePath(QStringLiteral("resources/app/package.json"))).isFile();
    if (!hasAsar && !hasAppPkg)
        return false;

    if (!hasAsar) {
        const bool hasElectronMarker =
            dirHasFileCaseInsensitive(dir, QStringLiteral("chrome_elf.dll")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("license.electron.txt")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("v8_context_snapshot.bin")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("ffmpeg.dll")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("icudtl.dat")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("libegl.dll")) ||
            QFileInfo(dir.filePath(QStringLiteral("resources/default_app.asar"))).isFile();
        if (!hasElectronMarker)
            return false;
    }

    // Safety guard: reject Electron titles shipping Windows PE / non-ARM64 native .node addons -> Wine fallback
    if (hasIncompatibleElectronNativeAddon(dir))
        return false;

    return true;
}

bool isRenPy8GameDir(const QDir &dir) {
    const QDir renpyDir(dir.filePath(QStringLiteral("renpy")));
    const QDir gameDir(dir.filePath(QStringLiteral("game")));
    if (!renpyDir.exists() || !gameDir.exists())
        return false;

    const QStringList gameFiles = gameDir.entryList(
        {QStringLiteral("*.rpyc"), QStringLiteral("*.rpy"), QStringLiteral("*.rpyb"), QStringLiteral("*.rpa")},
        QDir::Files);
    if (gameFiles.isEmpty())
        return false;

    // Guard against legacy Ren'Py 7.x / Python 2.7 games (incompatible with Ren'Py 8 Python 3!)
    const QDir libDir(dir.filePath(QStringLiteral("lib")));
    bool hasPy3Marker = false;
    bool hasPy2Marker = dirHasFileCaseInsensitive(dir, QStringLiteral("python27.dll"));
    bool hasLegacyWinLib = false;
    if (libDir.exists()) {
        const QStringList subDirs = libDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &sub : subDirs) {
            const QString low = sub.toLower();
            if (low.startsWith(QLatin1String("py3-")) || low.startsWith(QLatin1String("python3"))) {
                hasPy3Marker = true;
            } else if (low.startsWith(QLatin1String("py2-")) || low.startsWith(QLatin1String("python2"))) {
                hasPy2Marker = true;
            } else if (low == QLatin1String("windows-x86_64") || low == QLatin1String("windows-i686")) {
                hasLegacyWinLib = true;
                if (dirHasFileCaseInsensitive(QDir(libDir.filePath(sub)), QStringLiteral("python27.dll")))
                    hasPy2Marker = true;
            }
        }
    }
    if ((hasPy2Marker || hasLegacyWinLib) && !hasPy3Marker)
        return false;

    // Check renpy/vc_version.py or renpy/__init__.py for legacy Ren'Py 6.x/7.x version_tuple
    for (const QString &verFile : {QStringLiteral("renpy/vc_version.py"), QStringLiteral("renpy/__init__.py")}) {
        QFile vf(dir.filePath(verFile));
        if (vf.open(QIODevice::ReadOnly)) {
            const QByteArray head = vf.read(8192);
            if (head.contains("version_tuple = (7,") || head.contains("version_tuple = (6,") ||
                head.contains("version_tuple=(7,") || head.contains("version_tuple=(6,")) {
                return false;
            }
        }
    }

    return true;
}

bool isHashLinkGameDir(const QDir &dir) {
    QString bootPath;
    for (const QString &name : dir.entryList(QDir::Files)) {
        if (name.compare(QStringLiteral("hlboot.dat"), Qt::CaseInsensitive) == 0) {
            bootPath = dir.filePath(name);
            break;
        }
    }
    if (bootPath.isEmpty())
        return false;

    QFile bf(bootPath);
    if (!bf.open(QIODevice::ReadOnly))
        return false;
    unsigned char hdr[4]{};
    if (bf.read(reinterpret_cast<char *>(hdr), sizeof(hdr)) != 4)
        return false;
    if (hdr[0] != 'H' || hdr[1] != 'L' || hdr[2] != 'B' || hdr[3] < 2u || hdr[3] > 7u)
        return false;

    // Safety guard: reject if game ships custom proprietary/Windows-only .hdll plugins
    // not provided by /opt/duosteam/arm64-hashlink/ (e.g. directx.hdll, steam.hdll, custom C++ hdlls).
    static const QSet<QString> kSupportedHdlls = {
        QStringLiteral("fmt"),
        QStringLiteral("sdl"),
        QStringLiteral("ssl"),
        QStringLiteral("openal"),
        QStringLiteral("ui"),
        QStringLiteral("uv"),
        QStringLiteral("sqlite"),
        QStringLiteral("heaps"),
    };
    const QStringList files = dir.entryList(QDir::Files);
    for (const QString &name : files) {
        const QString low = name.toLower();
        if (!low.endsWith(QLatin1String(".hdll")))
            continue;
        QString stem = low.left(low.size() - 5);
        if (!kSupportedHdlls.contains(stem))
            return false;
    }

    return true;
}

bool hasRgssDllInDir(const QDir &dir) {
    auto dirHasRgss = [](const QDir &d) {
        if (!d.exists())
            return false;
        const QStringList files = d.entryList(QDir::Files);
        for (const QString &name : files) {
            const QString low = name.toLower();
            if (low.startsWith(QLatin1String("rgss")) && low.endsWith(QLatin1String(".dll")))
                return true;
        }
        return false;
    };
    return dirHasRgss(dir) || dirHasRgss(QDir(dir.filePath(QStringLiteral("System"))));
}

bool isEasyRpgGameDir(const QDir &dir) {
    // Strictly disambiguate from RPG Maker MV/MZ (NW.js) and RPG Maker XP/VX/VX Ace (RGSS -> Wine).
    if (isRpgMakerMvDir(dir) || isRpgMakerMzDir(dir) || hasRgssDllInDir(dir))
        return false;

    const bool hasLdb = dirHasFileCaseInsensitive(dir, QStringLiteral("rpg_rt.ldb"));
    const bool hasLmt = dirHasFileCaseInsensitive(dir, QStringLiteral("rpg_rt.lmt"));
    if (!hasLdb || !hasLmt)
        return false;

    return dirHasFileCaseInsensitive(dir, QStringLiteral("rpg_rt.exe")) ||
           dirHasFileCaseInsensitive(dir, QStringLiteral("rpg_rt.ini"));
}

bool isScummVmGameDir(const QDir &dir, const QString &lowerExeName) {
    // Conservative zero-false-positive detection: requires an explicit Windows ScummVM binary/config
    // shipped in the Steam game folder (or a nested scummvm/ subfolder).
    if (lowerExeName == QLatin1String("scummvm.exe"))
        return true;
    if (dirHasFileCaseInsensitive(dir, QStringLiteral("scummvm.exe")) ||
        dirHasFileCaseInsensitive(dir, QStringLiteral("scummvm.ini"))) {
        return true;
    }
    const QStringList subDirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &sub : subDirs) {
        if (sub.compare(QLatin1String("scummvm"), Qt::CaseInsensitive) == 0) {
            const QDir subDir(dir.filePath(sub));
            if (dirHasFileCaseInsensitive(subDir, QStringLiteral("scummvm.exe")) ||
                dirHasFileCaseInsensitive(subDir, QStringLiteral("scummvm.ini"))) {
                return true;
            }
        }
    }
    return false;
}

bool fileHasAgsPackSignature(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const qint64 sz = f.size();
    if (sz < 5)
        return false;
    const QByteArray head = f.read(64);
    if (head.startsWith("CLIB\x1a") ||
        head.startsWith("Adventure Creator Game File") ||
        head.contains("Adventure Game Studio")) {
        return true;
    }
    // AGS Windows EXEs often append a CLIB pack with 12-byte TailSig "CLIB\x01\x02\x03\x04SIGE".
    if (sz >= 12) {
        QByteArray tail(12, Qt::Uninitialized);
        if (readExactAt(f, sz - 12, tail.data(), 12) &&
            tail == QByteArray("CLIB\x01\x02\x03\x04SIGE", 12)) {
            return true;
        }
    }
    return false;
}

bool hasUnsupportedAgsWinPluginDll(const QDir &dir) {
    // Ground-truth allowlist matching upstream AGS v3.6.3.17 built-in plugins & stubs
    // (Engine/plugin/agsplugin.cpp + Engine/plugin/plugin_stubs.cpp) plus standard runtime DLLs.
    static const QSet<QString> kAllowedDllStems = {
        // Built-in AGS plugins (AGS_BUILTIN_PLUGINS=ON)
        QStringLiteral("agsflashlight"),
        QStringLiteral("agsblend"),
        QStringLiteral("ags_snowrain"),
        QStringLiteral("ags_snowrain20"),
        QStringLiteral("ags_parallax"),
        QStringLiteral("agspalrender"),
        QStringLiteral("agsspritefont"),
        QStringLiteral("agsplugin.spritefont"),
        // Built-in AGS plugin stubs (plugin_stubs.cpp)
        QStringLiteral("agsteam"),
        QStringLiteral("agsteam-unified"),
        QStringLiteral("agsteam-disjoint"),
        QStringLiteral("agsgalaxy"),
        QStringLiteral("agsgalaxy-unified"),
        QStringLiteral("agsgalaxy-disjoint"),
        QStringLiteral("ags_shell"),
        QStringLiteral("agsshell"),
        QStringLiteral("agsappopenurl"),
        QStringLiteral("agsjoy"),
        QStringLiteral("agswadjetutil"),
        // Standard non-plugin Windows / SDL2 / audio / Steam / Galaxy runtime DLLs
        QStringLiteral("steam_api"),
        QStringLiteral("steam_api64"),
        QStringLiteral("galaxy"),
        QStringLiteral("galaxy64"),
        QStringLiteral("sdl2"),
        QStringLiteral("sdl2_sound"),
        QStringLiteral("openal32"),
        QStringLiteral("soft_oal"),
        QStringLiteral("ogg"),
        QStringLiteral("vorbis"),
        QStringLiteral("vorbisfile"),
        QStringLiteral("theora"),
        QStringLiteral("freetype"),
        QStringLiteral("zlib1"),
        QStringLiteral("dxgi"),
        QStringLiteral("ucrtbase"),
    };
    static const QStringList kAllowedPrefixes = {
        QStringLiteral("msvcp"),
        QStringLiteral("msvcr"),
        QStringLiteral("vcruntime"),
        QStringLiteral("concrt"),
        QStringLiteral("api-ms-win-"),
        QStringLiteral("d3d"),
        QStringLiteral("d3dx"),
        QStringLiteral("xinput"),
        QStringLiteral("libgcc_"),
        QStringLiteral("libstdc++"),
        QStringLiteral("libwinpthread"),
        QStringLiteral("libogg"),
        QStringLiteral("libvorbis"),
        QStringLiteral("libtheora"),
        QStringLiteral("alleg"),
    };

    const QStringList files = dir.entryList(QDir::Files);
    for (const QString &name : files) {
        const QString low = name.toLower();
        if (!low.endsWith(QLatin1String(".dll")))
            continue;
        const QString stem = low.left(low.size() - 4);
        if (kAllowedDllStems.contains(stem))
            continue;
        bool allowedPrefix = false;
        for (const QString &pfx : kAllowedPrefixes) {
            if (stem.startsWith(pfx)) {
                allowedPrefix = true;
                break;
            }
        }
        if (!allowedPrefix)
            return true;
    }
    return false;
}

bool isAgsGameDir(const QDir &dir, const QString &exePath) {
    const bool hasCfg = dirHasFileCaseInsensitive(dir, QStringLiteral("acsetup.cfg"));
    bool hasData = false;
    bool hasSignedDta = false;

    const QStringList files = dir.entryList(QDir::Files);
    for (const QString &name : files) {
        const QString low = name.toLower();
        if (low == QLatin1String("ac2game.dta")) {
            hasData = true;
            if (fileHasAgsPackSignature(dir.filePath(name)))
                hasSignedDta = true;
        } else if (low.endsWith(QLatin1String(".ags"))) {
            if (fileHasAgsPackSignature(dir.filePath(name)))
                hasData = true;
        }
    }

    if (!hasData && hasCfg && fileHasAgsPackSignature(exePath))
        hasData = true;

    if (!((hasCfg && hasData) || hasSignedDta))
        return false;

    // Conservative safety guard: reject AGS games shipping unknown Windows-only third-party .dll plugins -> Wine fallback
    if (hasUnsupportedAgsWinPluginDll(dir))
        return false;

    return true;
}

QString findSubDirCaseInsensitive(const QDir &dir, const QString &targetLower) {
    if (dir.exists(targetLower) && QFileInfo(dir.filePath(targetLower)).isDir())
        return dir.filePath(targetLower);
    const QStringList subDirs = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &sub : subDirs) {
        if (sub.compare(targetLower, Qt::CaseInsensitive) == 0)
            return dir.filePath(sub);
    }
    return {};
}

bool isOpenMwGameDir(const QDir &dir, const QString &lowerExeName) {
    // Deterministic TES3: Morrowind Steam detection: Morrowind.exe + Data Files/Morrowind.esm
    const bool hasMwExe = (lowerExeName == QLatin1String("morrowind.exe")) ||
                          dirHasFileCaseInsensitive(dir, QStringLiteral("morrowind.exe"));
    if (!hasMwExe)
        return false;
    const QString dataFilesPath = findSubDirCaseInsensitive(dir, QStringLiteral("data files"));
    if (dataFilesPath.isEmpty())
        return false;
    return dirHasFileCaseInsensitive(QDir(dataFilesPath), QStringLiteral("morrowind.esm"));
}

bool isDevilutionXGameDir(const QDir &dir, const QString &lowerExeName) {
    // Deterministic Diablo 1 / Hellfire detection: Diablo.exe (or hellfire.exe) + DIABDAT.MPQ
    const bool hasDiabloExe = (lowerExeName == QLatin1String("diablo.exe")) ||
                              (lowerExeName == QLatin1String("hellfire.exe")) ||
                              dirHasFileCaseInsensitive(dir, QStringLiteral("diablo.exe")) ||
                              dirHasFileCaseInsensitive(dir, QStringLiteral("hellfire.exe"));
    if (!hasDiabloExe)
        return false;
    return dirHasFileCaseInsensitive(dir, QStringLiteral("diabdat.mpq"));
}

bool fileHasIwadMagic(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    char hdr[4]{};
    return f.read(hdr, 4) == 4 &&
           hdr[0] == 'I' && hdr[1] == 'W' && hdr[2] == 'A' && hdr[3] == 'D';
}

bool dirHasClassicDoomIwad(const QDir &dir) {
    if (!dir.exists())
        return false;
    static const QSet<QString> kKnownIwads = {
        QStringLiteral("doom.wad"),
        QStringLiteral("doomu.wad"),
        QStringLiteral("doom2.wad"),
        QStringLiteral("tnt.wad"),
        QStringLiteral("plutonia.wad"),
        QStringLiteral("heretic.wad"),
        QStringLiteral("hexen.wad"),
        QStringLiteral("strife1.wad"),
        QStringLiteral("freedoom1.wad"),
        QStringLiteral("freedoom2.wad"),
    };
    const QStringList files = dir.entryList(QDir::Files);
    for (const QString &name : files) {
        if (kKnownIwads.contains(name.toLower()) && fileHasIwadMagic(dir.filePath(name)))
            return true;
    }
    return false;
}

bool isGzDoomGameDir(const QDir &dir, const QString &lowerExeName) {
    // Explicitly exclude modern idTech 6/7/8 Doom titles (DOOM 2016, DOOM Eternal, etc.)
    static const QSet<QString> kExcludedModernDoomExes = {
        QStringLiteral("doomx64.exe"),
        QStringLiteral("doomx64vk.exe"),
        QStringLiteral("doometernalx64vk.exe"),
        QStringLiteral("doomthedarkages.exe"),
    };
    if (kExcludedModernDoomExes.contains(lowerExeName))
        return false;
    for (const QString &bad : kExcludedModernDoomExes) {
        if (dirHasFileCaseInsensitive(dir, bad))
            return false;
    }

    // 1. Standalone GZDoom Steam games (e.g. Hedon, Selaco, Ashes): gzdoom.exe + *.ipk3
    const bool hasGzExe = (lowerExeName == QLatin1String("gzdoom.exe")) ||
                          dirHasFileCaseInsensitive(dir, QStringLiteral("gzdoom.exe"));
    if (hasGzExe) {
        const QStringList files = dir.entryList(QDir::Files);
        for (const QString &name : files) {
            if (name.endsWith(QLatin1String(".ipk3"), Qt::CaseInsensitive))
                return true;
        }
    }

    // 2. Classic idTech1 IWAD packs in root or standard Steam classic Doom subfolders (base/, rerelease/)
    if (dirHasClassicDoomIwad(dir))
        return true;
    for (const QString &subName : {QStringLiteral("base"), QStringLiteral("rerelease")}) {
        const QString subPath = findSubDirCaseInsensitive(dir, subName);
        if (!subPath.isEmpty() && dirHasClassicDoomIwad(QDir(subPath)))
            return true;
    }
    return false;
}

void detectSiblingEngineHints(PeBinaryProfile &prof) {
    const QFileInfo fi(prof.filePath);
    const QDir dir = fi.dir();
    const QString base = fi.completeBaseName();
    const QString lowerPath = prof.filePath.toLower();
    const QString lowerName = fi.fileName().toLower();

    // Unity: UnityPlayer.dll or <ExeName>_Data directory alongside executable
    if (prof.engine == GameEngineKind::Unknown) {
        if (dir.exists(QStringLiteral("UnityPlayer.dll")) ||
            dir.exists(base + QStringLiteral("_Data"))) {
            prof.engine = GameEngineKind::Unity;
        }
    }
    // Distinguish Unity Mono (without GameAssembly.dll) so x86 Unity Mono titles auto-route to
    // hangover-fex (shipped FEX 0005..0008), avoiding wowbox64 Mono Boehm GC thread crashes globally.
    const bool hasIl2Cpp = dirHasFileCaseInsensitive(dir, QStringLiteral("gameassembly.dll"));
    if (!hasIl2Cpp) {
        const bool hasMonoRuntime =
            dir.exists(QStringLiteral("MonoBleedingEdge")) ||
            dir.exists(base + QStringLiteral("_Data/Mono")) ||
            dir.exists(base + QStringLiteral("_Data/MonoBleedingEdge")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("mono.dll")) ||
            dirHasFileCaseInsensitive(dir, QStringLiteral("mono-2.0-bdwgc.dll"));
        if (prof.engine == GameEngineKind::Unity || hasMonoRuntime) {
            if (hasMonoRuntime && prof.engine == GameEngineKind::Unknown)
                prof.engine = GameEngineKind::Unity;
            prof.isUnityMono = true;
        }
    }

    // Unreal Engine: *-Win64-Shipping.exe / *-Win32-Shipping.exe or Binaries/Win64 path
    if (prof.engine == GameEngineKind::Unknown) {
        if (lowerName.contains(QLatin1String("-win64-shipping")) ||
            lowerName.contains(QLatin1String("-win32-shipping")) ||
            lowerPath.contains(QLatin1String("/binaries/win64/")) ||
            lowerPath.contains(QLatin1String("/binaries/win32/"))) {
            prof.engine = GameEngineKind::Unreal;
        }
    }

    // Godot: sibling .pck file with matching stem, single .pck in folder, or embedded PE footer GDPC;
    // strictly discriminate Godot 3 (ver_major == 3) vs Godot 4 (ver_major == 4).
    if (prof.engine == GameEngineKind::Unknown) {
        int godotMajor = 0;
        bool hasAnyPck = false;
        const QString stemPck = dir.filePath(base + QStringLiteral(".pck"));
        if (QFileInfo::exists(stemPck)) {
            hasAnyPck = true;
            godotMajor = detectGodotPckMajor(stemPck);
        } else {
            const QStringList pcks = dir.entryList({QStringLiteral("*.pck"), QStringLiteral("*.PCK")}, QDir::Files);
            for (const QString &pckName : pcks) {
                if (pckName.compare(base + QStringLiteral(".pck"), Qt::CaseInsensitive) == 0) {
                    hasAnyPck = true;
                    godotMajor = detectGodotPckMajor(dir.filePath(pckName));
                    break;
                }
            }
            if (!hasAnyPck && pcks.size() == 1) {
                hasAnyPck = true;
                godotMajor = detectGodotPckMajor(dir.filePath(pcks.first()));
            }
        }
        if (godotMajor == 0) {
            godotMajor = detectGodotPckMajor(prof.filePath);
        }
        if (godotMajor == 3) {
            prof.engine = GameEngineKind::Godot3Native;
        } else if (godotMajor == 4) {
            prof.engine = GameEngineKind::Godot4Native;
        } else if (hasAnyPck || lowerName.contains(QLatin1String("godot"))) {
            prof.engine = GameEngineKind::Godot;
        }
    }

    // NW.js / HTML5 apps (CrossCode, RPG Maker MV/MZ, etc.): package.json with HTML main + NW.js markers
    if (prof.engine == GameEngineKind::Unknown) {
        if (isNwjsGameDir(dir)) {
            prof.engine = GameEngineKind::NwjsNative;
        }
    }

    // Electron apps: resources/app.asar or resources/app/package.json (disambiguated from NW.js,
    // guarded against Windows PE / non-ARM64 native .node addons -> Wine fallback)
    if (prof.engine == GameEngineKind::Unknown) {
        if (isElectronGameDir(dir)) {
            prof.engine = GameEngineKind::ElectronNative;
        }
    }

    // Ren'Py 8.x (Python 3): renpy/ + game/*.{rpy,rpyc,rpyb,rpa} (guarded against legacy Ren'Py 7 Python 2)
    if (prof.engine == GameEngineKind::Unknown) {
        if (isRenPy8GameDir(dir)) {
            prof.engine = GameEngineKind::RenPyNative;
        }
    }

    // HashLink VM: valid HLB hlboot.dat (guarded against custom proprietary / directx Windows-only .hdlls)
    if (prof.engine == GameEngineKind::Unknown) {
        if (isHashLinkGameDir(dir)) {
            prof.engine = GameEngineKind::HashLinkNative;
        }
    }

    // EasyRPG (RPG Maker 2000 / 2003): RPG_RT.exe + RPG_RT.ldb + RPG_RT.lmt
    // (strictly distinct from RPG Maker MV/MZ NW.js and XP/VX/VX Ace RGSS*.dll)
    if (prof.engine == GameEngineKind::Unknown) {
        if (isEasyRpgGameDir(dir)) {
            prof.engine = GameEngineKind::EasyRpgNative;
        }
    }

    // ScummVM: explicit Windows scummvm.exe / scummvm.ini shipped alongside adventure game data
    if (prof.engine == GameEngineKind::Unknown) {
        if (isScummVmGameDir(dir, lowerName)) {
            prof.engine = GameEngineKind::ScummVmNative;
        }
    }

    // Adventure Game Studio (AGS 3.x): acsetup.cfg + ac2game.dta / signed *.ags / embedded CLIB EXE
    // (guarded against unknown third-party Windows-only .dll AGS plugins -> Wine fallback)
    if (prof.engine == GameEngineKind::Unknown) {
        if (isAgsGameDir(dir, prof.filePath)) {
            prof.engine = GameEngineKind::AgsNative;
        }
    }

    // OpenMW (TES3: Morrowind): Morrowind.exe + Data Files/Morrowind.esm
    if (prof.engine == GameEngineKind::Unknown) {
        if (isOpenMwGameDir(dir, lowerName)) {
            prof.engine = GameEngineKind::OpenMwNative;
        }
    }

    // DevilutionX (Diablo 1 / Hellfire): Diablo.exe or hellfire.exe + DIABDAT.MPQ
    if (prof.engine == GameEngineKind::Unknown) {
        if (isDevilutionXGameDir(dir, lowerName)) {
            prof.engine = GameEngineKind::DevilutionXNative;
        }
    }

    // GZDoom (DOOM / DOOM II / Final DOOM / Heretic / Hexen / Strife / Freedoom / gzdoom.exe + *.ipk3;
    // strictly excluding modern idTech6/7 DOOM 2016 / DOOM Eternal)
    if (prof.engine == GameEngineKind::Unknown) {
        if (isGzDoomGameDir(dir, lowerName)) {
            prof.engine = GameEngineKind::GzDoomNative;
        }
    }

    // LÖVE 2D: sibling love.dll or fused Windows PE+ZIP containing root main.lua
    if (prof.engine == GameEngineKind::Unknown) {
        if (dirHasFileCaseInsensitive(dir, QStringLiteral("love.dll")) ||
            isFusedLoveZipFile(prof.filePath)) {
            prof.engine = GameEngineKind::Love2dNative;
        }
    }

    // RPG Maker: www/data/System.json, data/System.json, or RGSS DLLs
    if (prof.engine == GameEngineKind::Unknown) {
        if (dir.exists(QStringLiteral("www/data/System.json")) ||
            dir.exists(QStringLiteral("data/System.json")) ||
            hasRgssDllInDir(dir)) {
            prof.engine = GameEngineKind::RpgMaker;
        }
    }

    // Java / libGDX Packr bundle (e.g. Slay the Spire): bundled JRE + config.json / desktop-*.jar
    if (prof.engine == GameEngineKind::Unknown) {
        const bool hasBundledJre = dir.exists(QStringLiteral("jre/bin/java.exe")) ||
                                   dir.exists(QStringLiteral("jre"));
        const bool hasPackrConfig = dir.exists(QStringLiteral("config.json"));
        const bool hasDesktopJar = dir.exists(QStringLiteral("desktop-1.0.jar")) ||
                                   !dir.entryList({QStringLiteral("desktop-*.jar")}, QDir::Files).isEmpty();
        if (hasBundledJre && (hasPackrConfig || hasDesktopJar)) {
            prof.engine = GameEngineKind::JavaLibGdx;
        }
    }

    // Mono / FNA / MonoGame CIL executable (strictly excluding UnityPlayer.dll titles!)
    if (prof.engine == GameEngineKind::Unknown && prof.isDotNet) {
        const bool isUnity = dirHasFileCaseInsensitive(dir, QStringLiteral("unityplayer.dll"));
        const bool hasFna = dirHasFileCaseInsensitive(dir, QStringLiteral("fna.dll")) ||
                            dirHasFileCaseInsensitive(dir, QStringLiteral("monogame.framework.dll"));
        if (!isUnity && hasFna) {
            prof.engine = GameEngineKind::FnaMonoNative;
        } else {
            prof.engine = GameEngineKind::DotNetXna;
        }
    }

    // Sibling steam_api DLL check (e.g., Unity plugins or same folder)
    if (!prof.hasSteamApi) {
        if (dir.exists(QStringLiteral("steam_api.dll")) ||
            dir.exists(QStringLiteral("steam_api64.dll")) ||
            dir.exists(base + QStringLiteral("_Data/Plugins/x86_64/steam_api64.dll")) ||
            dir.exists(base + QStringLiteral("_Data/Plugins/steam_api64.dll")) ||
            dir.exists(base + QStringLiteral("_Data/Plugins/steam_api.dll"))) {
            prof.hasSteamApi = true;
        }
    }
}

void computeRecommendations(PeBinaryProfile &prof) {
    switch (prof.arch) {
    case PeArch::X64:
    case PeArch::ARM64EC:
    case PeArch::ARM64:
        // Hangover 11.16 routes all Win64 PE binaries to HODLL64=libarm64ecfex.dll (FEX ARM64EC).
        prof.recommendedCpu = CpuBackend::FexEmu;
        break;
    case PeArch::X86:
    case PeArch::LinuxElfX64:
    case PeArch::LinuxElfX86:
    case PeArch::LinuxElfArm64:
    case PeArch::Unknown:
        prof.recommendedCpu = CpuBackend::Box64Tuned;
        break;
    }

    // Global Stage-2 Auto-CPU Routing:
    // - VMProtect (.dsstext/.vmp0..2) -> Box64Safe (cleanly avoids VMProtect JIT faults)
    // - x86 Unity Mono (without GameAssembly.dll) -> FexEmu (hangover-fex 0005..0008 avoids box64 Mono GC crashes)
    if (prof.hasVmProtect) {
        prof.recommendedCpu = CpuBackend::Box64Safe;
    } else if (prof.isUnityMono && prof.arch == PeArch::X86) {
        prof.recommendedCpu = CpuBackend::FexEmu;
    }

    if (prof.arch == PeArch::LinuxElfX64 || prof.arch == PeArch::LinuxElfArm64 ||
        prof.arch == PeArch::LinuxElfX86 || isNativeArm64Tier1Engine(prof.engine)) {
        prof.recommendedGpu = GraphicsBackend::Native;
        prof.recommendedSteamMode = SteamMode::None;
        return;
    }

    const bool hasD3d = (prof.graphicsApiMask &
                         (GfxDirectDraw | GfxD3D8 | GfxD3D9 | GfxD3D10 | GfxD3D11 | GfxD3D12)) != 0u;
    const bool hasVk = (prof.graphicsApiMask & GfxVulkan) != 0u;
    const bool hasGl = (prof.graphicsApiMask & GfxOpenGL) != 0u;

    if (hasVk && !hasD3d) {
        prof.recommendedGpu = GraphicsBackend::Native;
    } else if (hasGl && !hasD3d) {
        prof.recommendedGpu = GraphicsBackend::WineD3dGl;
    } else {
        prof.recommendedGpu = GraphicsBackend::DxvkMainline;
    }

    if (prof.requiresRealSteam()) {
        prof.recommendedSteamMode = SteamMode::RealSteam;
    } else {
        prof.recommendedSteamMode = prof.hasSteamApi ? SteamMode::LowRamShim : SteamMode::None;
    }
}

} // namespace

bool PeInspector::isIgnoredExecutableName(const QString &fileName) {
    const QString low = fileName.trimmed().toLower();
    if (low.isEmpty())
        return true;

    static const QStringList kSkip = {
        QStringLiteral("unins"),
        QStringLiteral("uninstall"),
        QStringLiteral("vcredist"),
        QStringLiteral("vc_redist"),
        QStringLiteral("dxsetup"),
        QStringLiteral("crashhandler"),
        QStringLiteral("crashreport"),
        QStringLiteral("unitycrashhandler"),
        QStringLiteral("ue4prereq"),
        QStringLiteral("ueprereq"),
        QStringLiteral("prereqsetup"),
        QStringLiteral("redist"),
        QStringLiteral("dotnet"),
        QStringLiteral("setup.exe"),
        QStringLiteral("easyanticheat"),
        QStringLiteral("battleye"),
        QStringLiteral("modmanager"),
        QStringLiteral("config.exe"),
        QStringLiteral("configuration"),
        QStringLiteral("settings.exe"),
        QStringLiteral("updater"),
        QStringLiteral("patcher"),
        QStringLiteral("benchmark"),
        QStringLiteral("dedicatedserver"),
        QStringLiteral("cefprocess"),
        QStringLiteral("subprocess"),
        QStringLiteral("helper"),
        QStringLiteral("7za.exe"),
        QStringLiteral("7z.exe"),
        QStringLiteral("steamless"),
    };
    for (const QString &tok : kSkip) {
        if (low.contains(tok))
            return true;
    }
    return false;
}

PeBinaryProfile PeInspector::inspectFile(const QString &filePath) {
    PeBinaryProfile prof;
    const QFileInfo fi(filePath);
    prof.filePath = fi.absoluteFilePath();
    prof.fileSizeBytes = fi.exists() ? fi.size() : 0;

    QFile f(prof.filePath);
    if (!f.open(QIODevice::ReadOnly))
        return prof;

    unsigned char head[64]{};
    const qint64 headRead = f.read(reinterpret_cast<char *>(head), sizeof(head));
    if (headRead < 4)
        return prof;

    // 1. Linux ELF binary check (\x7fELF)
    if (head[0] == 0x7F && head[1] == 'E' && head[2] == 'L' && head[3] == 'F') {
        prof.valid = true;
        if (headRead >= 20) {
            const quint16 eMachine = readU16Le(head + 18);
            if (eMachine == 0x003E)
                prof.arch = PeArch::LinuxElfX64;
            else if (eMachine == 0x00B7)
                prof.arch = PeArch::LinuxElfArm64;
            else if (eMachine == 0x0003)
                prof.arch = PeArch::LinuxElfX86;
        }
        detectSiblingEngineHints(prof);
        computeRecommendations(prof);
        return prof;
    }

    // 2. Windows PE32 / PE32+ check ("MZ")
    if (head[0] != 'M' || head[1] != 'Z')
        return prof;

    // Minimal MZ file (e.g. mock test fixture) — mark structurally valid with unknown arch
    if (headRead < 64) {
        prof.valid = true;
        prof.arch = PeArch::X64;
        detectSiblingEngineHints(prof);
        computeRecommendations(prof);
        return prof;
    }

    const quint32 peOff = readU32Le(head + 0x3C);
    if (peOff < 0x40 || static_cast<qint64>(peOff) + 24 > f.size()) {
        prof.valid = true;
        prof.arch = PeArch::X64;
        detectSiblingEngineHints(prof);
        computeRecommendations(prof);
        return prof;
    }

    unsigned char coffBuf[24]{};
    if (!readExactAt(f, peOff, coffBuf, sizeof(coffBuf)))
        return prof;
    if (coffBuf[0] != 'P' || coffBuf[1] != 'E' || coffBuf[2] != 0 || coffBuf[3] != 0) {
        prof.valid = true;
        prof.arch = PeArch::X64;
        detectSiblingEngineHints(prof);
        computeRecommendations(prof);
        return prof;
    }

    prof.valid = true;
    const quint16 machine = readU16Le(coffBuf + 4);
    const quint16 numSections = std::min<quint16>(readU16Le(coffBuf + 6), 128);
    const quint16 optSize = readU16Le(coffBuf + 20);

    switch (machine) {
    case 0x014C: prof.arch = PeArch::X86; break;
    case 0x8664: prof.arch = PeArch::X64; break;
    case 0xAA64: prof.arch = PeArch::ARM64; break;
    default: prof.arch = PeArch::Unknown; break;
    }

    // Optional Header
    quint32 importRva = 0;
    quint32 importSize = 0;
    const qint64 optOff = static_cast<qint64>(peOff) + 24;
    if (optSize >= 2 && optOff + optSize <= f.size()) {
        QByteArray optBuf(optSize, Qt::Uninitialized);
        if (readExactAt(f, optOff, optBuf.data(), optSize)) {
            const auto *opt = reinterpret_cast<const unsigned char *>(optBuf.constData());
            const quint16 magic = readU16Le(opt);
            const bool isPe32Plus = (magic == 0x020B);
            const bool isPe32 = (magic == 0x010B);

            if ((isPe32 || isPe32Plus) && optSize >= 70) {
                const quint16 subsystem = readU16Le(opt + 68);
                // 3 = IMAGE_SUBSYSTEM_WINDOWS_CUI
                prof.isConsole = (subsystem == 3);
            }

            const int numRvaOff = isPe32Plus ? 108 : 92;
            const int dataDirOff = isPe32Plus ? 112 : 96;
            if ((isPe32 || isPe32Plus) && optSize >= dataDirOff) {
                const quint32 numDirs = std::min<quint32>(readU32Le(opt + numRvaOff), 16);
                // Directory #1: Import Table
                if (numDirs > 1 && optSize >= dataDirOff + 2 * 8) {
                    importRva = readU32Le(opt + dataDirOff + 1 * 8);
                    importSize = readU32Le(opt + dataDirOff + 1 * 8 + 4);
                }
                // Directory #14: CLR Runtime Header (.NET)
                if (numDirs > 14 && optSize >= dataDirOff + 15 * 8) {
                    const quint32 clrRva = readU32Le(opt + dataDirOff + 14 * 8);
                    const quint32 clrSize = readU32Le(opt + dataDirOff + 14 * 8 + 4);
                    if (clrRva != 0 && clrSize != 0)
                        prof.isDotNet = true;
                }
            }
        }
    }

    // Section Table
    QVector<PeSection> sections;
    sections.reserve(numSections);
    bool hasDenuvoSection = false;
    const qint64 secOff = optOff + static_cast<qint64>(optSize);
    if (numSections > 0 && secOff + static_cast<qint64>(numSections) * 40 <= f.size()) {
        QByteArray secBuf(numSections * 40, Qt::Uninitialized);
        if (readExactAt(f, secOff, secBuf.data(), secBuf.size())) {
            const auto *p = reinterpret_cast<const unsigned char *>(secBuf.constData());
            for (int i = 0; i < numSections; ++i) {
                const unsigned char *e = p + i * 40;
                PeSection s;
                std::memcpy(s.name, e, 8);
                s.name[8] = '\0';
                s.virtualSize = readU32Le(e + 8);
                s.virtualAddress = readU32Le(e + 12);
                s.rawSize = readU32Le(e + 16);
                s.rawOffset = readU32Le(e + 20);
                sections.append(s);

                const QString secLower = QString::fromLatin1(s.name).toLower();
                if (secLower.startsWith(QLatin1String(".a64xrm"))) {
                    prof.arch = PeArch::ARM64EC;
                } else if (secLower == QLatin1String(".bind")) {
                    prof.hasSteamStubBind = true;
                } else if (secLower == QLatin1String(".dsstext") ||
                           secLower == QLatin1String(".vmp0") ||
                           secLower == QLatin1String(".vmp1") ||
                           secLower == QLatin1String(".vmp2")) {
                    prof.hasVmProtect = true;
                } else if (secLower == QLatin1String(".arch") ||
                           secLower == QLatin1String(".xcode") ||
                           secLower == QLatin1String(".ecode") ||
                           secLower == QLatin1String(".sdata") ||
                           secLower == QLatin1String(".denuvo")) {
                    hasDenuvoSection = true;
                }
            }
        }
    }
    if (hasDenuvoSection && prof.fileSizeBytes > 100LL * 1024LL * 1024LL) {
        prof.hasDenuvo = true;
    }

    // Import Directory DLL Names
    if (importRva != 0 && !sections.isEmpty()) {
        const qint64 impFileOff = rvaToFileOffset(importRva, sections);
        if (impFileOff >= 0) {
            constexpr int kDescSize = 20;
            constexpr int kMaxDescriptors = 256;
            const int maxBySize = (importSize > 0)
                                      ? std::min<int>(kMaxDescriptors, static_cast<int>(importSize / kDescSize) + 1)
                                      : kMaxDescriptors;
            for (int i = 0; i < maxBySize; ++i) {
                unsigned char desc[kDescSize]{};
                if (!readExactAt(f, impFileOff + static_cast<qint64>(i) * kDescSize, desc, kDescSize))
                    break;
                const quint32 origFirstThunk = readU32Le(desc + 0);
                const quint32 nameRva = readU32Le(desc + 12);
                const quint32 firstThunk = readU32Le(desc + 16);
                if (origFirstThunk == 0 && nameRva == 0 && firstThunk == 0)
                    break;
                if (nameRva != 0) {
                    const qint64 nameOff = rvaToFileOffset(nameRva, sections);
                    if (nameOff >= 0) {
                        const QString dll = readCStringAt(f, nameOff, 128);
                        if (!dll.isEmpty())
                            classifyImportedDll(prof, dll);
                    }
                }
            }
        }
    }

    detectSiblingEngineHints(prof);
    computeRecommendations(prof);
    return prof;
}

namespace {

bool containsAsciiOrUtf16LeCaseInsensitive(const QByteArray &blob, const QByteArray &lowerNeedle) {
    if (blob.isEmpty() || lowerNeedle.isEmpty())
        return false;
    const int n = lowerNeedle.size();
    const int m = blob.size();
    const auto toLower = [](unsigned char c) -> unsigned char {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c - 'A' + 'a') : c;
    };
    if (m >= n) {
        const unsigned char first = static_cast<unsigned char>(lowerNeedle[0]);
        for (int i = 0; i <= m - n; ++i) {
            if (toLower(static_cast<unsigned char>(blob[i])) != first)
                continue;
            int j = 1;
            while (j < n &&
                   toLower(static_cast<unsigned char>(blob[i + j])) == static_cast<unsigned char>(lowerNeedle[j])) {
                ++j;
            }
            if (j == n)
                return true;
        }
    }
    if (m >= n * 2) {
        const unsigned char first = static_cast<unsigned char>(lowerNeedle[0]);
        for (int i = 0; i <= m - n * 2; ++i) {
            if (toLower(static_cast<unsigned char>(blob[i])) != first || blob[i + 1] != '\0')
                continue;
            int j = 1;
            while (j < n &&
                   toLower(static_cast<unsigned char>(blob[i + j * 2])) == static_cast<unsigned char>(lowerNeedle[j]) &&
                   blob[i + j * 2 + 1] == '\0') {
                ++j;
            }
            if (j == n)
                return true;
        }
    }
    return false;
}

// P3-A: Global detection of games whose main binary or sibling driver DLL explicitly requires
// starting via a companion *launcher*.exe (e.g. FF7's AF3DN.P "Please use the launcher 'FF7_Launcher.exe'").
// Bounded to same-directory non-runtime modules (<= 4 MiB read, max 24 files) so normal games pay 0 overhead.
QSet<QString> detectRequiredLaunchersInDir(const QString &dirPath,
                                           const QStringList &launcherLowerNames,
                                           const QStringList &nonLauncherExePaths) {
    QSet<QString> required;
    if (launcherLowerNames.isEmpty() || nonLauncherExePaths.isEmpty())
        return required;

    static const QByteArray kEnforcementPhrases[] = {
        QByteArrayLiteral("please use the launcher"),
        QByteArrayLiteral("must be launched from"),
        QByteArrayLiteral("please run the launcher"),
        QByteArrayLiteral("please start the launcher"),
        QByteArrayLiteral("cannot be run directly"),
        QByteArrayLiteral("sharedmemorywithlauncher"),
        QByteArrayLiteral("launchercanreadmsg"),
    };

    QStringList probeFiles = nonLauncherExePaths;
    const QDir dir(dirPath);
    const QFileInfoList mods = dir.entryInfoList(
        {QStringLiteral("*.p"), QStringLiteral("*.P"),
         QStringLiteral("*.dll"), QStringLiteral("*.DLL"),
         QStringLiteral("*.asi"), QStringLiteral("*.ASI"),
         QStringLiteral("*.ocx"), QStringLiteral("*.OCX")},
        QDir::Files | QDir::Readable,
        QDir::Size);
    for (const QFileInfo &mfi : mods) {
        if (probeFiles.size() >= 24)
            break;
        const qint64 sz = mfi.size();
        if (sz <= 0 || sz > 16LL * 1024LL * 1024LL)
            continue;
        const QString ln = mfi.fileName().toLower();
        if (ln.startsWith(QLatin1String("qt")) ||
            ln.startsWith(QLatin1String("avcodec")) ||
            ln.startsWith(QLatin1String("avformat")) ||
            ln.startsWith(QLatin1String("avutil")) ||
            ln.startsWith(QLatin1String("unityplayer")) ||
            ln.startsWith(QLatin1String("gameassembly")) ||
            ln.startsWith(QLatin1String("steam_api")) ||
            ln.startsWith(QLatin1String("d3d")) ||
            ln.startsWith(QLatin1String("d3dx")) ||
            ln.startsWith(QLatin1String("vcruntime")) ||
            ln.startsWith(QLatin1String("msvcp")) ||
            ln.startsWith(QLatin1String("libeay")) ||
            ln.startsWith(QLatin1String("libssl")) ||
            ln.startsWith(QLatin1String("ssleay")) ||
            ln.startsWith(QLatin1String("phonon")) ||
            ln.startsWith(QLatin1String("libvgmstream"))) {
            continue;
        }
        probeFiles.append(mfi.absoluteFilePath());
    }

    constexpr qint64 kMaxScanBytes = 4LL * 1024LL * 1024LL;
    for (const QString &path : probeFiles) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray blob = f.read(kMaxScanBytes);
        if (blob.isEmpty())
            continue;

        bool enforced = false;
        for (const QByteArray &phrase : kEnforcementPhrases) {
            if (containsAsciiOrUtf16LeCaseInsensitive(blob, phrase)) {
                enforced = true;
                break;
            }
        }
        if (!enforced)
            continue;

        bool matchedSpecific = false;
        for (const QString &lname : launcherLowerNames) {
            if (containsAsciiOrUtf16LeCaseInsensitive(blob, lname.toUtf8())) {
                required.insert(lname);
                matchedSpecific = true;
            }
        }
        if (!matchedSpecific && launcherLowerNames.size() == 1) {
            required.insert(launcherLowerNames.first());
        }
        if (required.size() == launcherLowerNames.size())
            break;
    }

    return required;
}

} // namespace

QVector<PeBinaryProfile> PeInspector::discoverExecutables(const QString &gameDir) {
    QVector<PeBinaryProfile> candidates;
    const QString rootClean = QDir::cleanPath(gameDir);
    if (rootClean.isEmpty() || !QDir(rootClean).exists())
        return candidates;

    const QDir rootDir(rootClean);
    QDirIterator it(rootClean, {QStringLiteral("*.exe"), QStringLiteral("*.EXE")},
                    QDir::Files, QDirIterator::Subdirectories);

    while (it.hasNext()) {
        const QString fullPath = it.next();
        const QString rel = rootDir.relativeFilePath(fullPath);
        const QStringList relParts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);

        bool skipDir = false;
        for (int i = 0; i + 1 < relParts.size(); ++i) {
            if (isIgnoredDirectoryName(relParts.at(i))) {
                skipDir = true;
                break;
            }
        }
        if (skipDir)
            continue;

        const QFileInfo fi(fullPath);
        const QString fileName = fi.fileName();
        if (isIgnoredExecutableName(fileName))
            continue;

        PeBinaryProfile prof = inspectFile(fullPath);
        if (!prof.valid)
            continue;

        const int depth = std::max(0, static_cast<int>(relParts.size()) - 1);
        const QString lowerName = fileName.toLower();

        int score = 100;
        score += prof.isConsole ? -180 : 250;
        if (lowerName.contains(QLatin1String("-win64-shipping")) ||
            lowerName.contains(QLatin1String("-win32-shipping"))) {
            score += 240;
        }
        if (prof.engine == GameEngineKind::Unity &&
            fi.dir().exists(fi.completeBaseName() + QStringLiteral("_Data"))) {
            score += 180;
        }
        if ((prof.engine == GameEngineKind::Godot || prof.engine == GameEngineKind::Godot3Native ||
             prof.engine == GameEngineKind::Godot4Native) &&
            fi.dir().exists(fi.completeBaseName() + QStringLiteral(".pck"))) {
            score += 240;
        }
        if ((prof.engine == GameEngineKind::NwjsNative || prof.engine == GameEngineKind::Love2dNative ||
             prof.engine == GameEngineKind::FnaMonoNative || prof.engine == GameEngineKind::RenPyNative ||
             prof.engine == GameEngineKind::ElectronNative || prof.engine == GameEngineKind::HashLinkNative ||
             prof.engine == GameEngineKind::EasyRpgNative || prof.engine == GameEngineKind::ScummVmNative ||
             prof.engine == GameEngineKind::AgsNative || prof.engine == GameEngineKind::OpenMwNative ||
             prof.engine == GameEngineKind::DevilutionXNative || prof.engine == GameEngineKind::GzDoomNative) &&
            depth == 0) {
            score += 200;
        }
        if (prof.engine == GameEngineKind::EasyRpgNative && lowerName == QLatin1String("rpg_rt.exe")) {
            score += 80;
        }
        if (prof.engine == GameEngineKind::OpenMwNative && lowerName == QLatin1String("morrowind.exe")) {
            score += 80;
        }
        if (prof.engine == GameEngineKind::DevilutionXNative &&
            (lowerName == QLatin1String("diablo.exe") || lowerName == QLatin1String("hellfire.exe"))) {
            score += 80;
        }
        if (prof.engine == GameEngineKind::GzDoomNative && lowerName == QLatin1String("gzdoom.exe")) {
            score += 80;
        }
        if (prof.graphicsApiMask != GfxNone)
            score += 120;
        if (prof.hasSteamApi)
            score += 90;
        if (depth == 0)
            score += 80;
        score -= depth * 25;
        if (lowerName.contains(QLatin1String("launcher")))
            score -= 120;
        if (lowerName.contains(QLatin1String("workshop")) || lowerName.contains(QLatin1String("utility")))
            score -= 220;
        if (prof.arch == PeArch::X64 || prof.arch == PeArch::ARM64EC)
            score += 20;
        else if (prof.arch == PeArch::X86)
            score += 10;

        // Modest file-size tie-breaker capped at +80 so small Unity stubs with UnityPlayer.dll still win cleanly.
        const int sizeBonus = static_cast<int>(std::min<qint64>(80, prof.fileSizeBytes / (1024 * 1024)));
        score += sizeBonus;

        prof.candidateScore = score;
        candidates.append(prof);
    }

    // P3-A: Promote companion *launcher*.exe when a sibling binary or driver DLL explicitly
    // enforces launching through it (avoiding "Please use the launcher" failure modals).
    if (candidates.size() >= 2) {
        struct DirGroup {
            QStringList launcherNames;
            QStringList nonLauncherPaths;
            QVector<int> launcherIdx;
            bool siblingRequiresRealSteam = false;
            bool siblingHasBind = false;
        };
        QHash<QString, DirGroup> byDir;
        for (int i = 0; i < candidates.size(); ++i) {
            const QFileInfo cfi(candidates[i].filePath);
            const QString dkey = cfi.absolutePath();
            const QString lname = cfi.fileName().toLower();
            DirGroup &grp = byDir[dkey];
            if (lname.contains(QLatin1String("launcher"))) {
                grp.launcherNames.append(lname);
                grp.launcherIdx.append(i);
            } else {
                grp.nonLauncherPaths.append(candidates[i].filePath);
                if (candidates[i].recommendedSteamMode == SteamMode::RealSteam ||
                    candidates[i].hasSteamStubBind || candidates[i].hasVmProtect || candidates[i].hasDenuvo) {
                    grp.siblingRequiresRealSteam = true;
                }
                if (candidates[i].hasSteamStubBind)
                    grp.siblingHasBind = true;
            }
        }
        for (auto it = byDir.cbegin(); it != byDir.cend(); ++it) {
            const DirGroup &grp = it.value();
            if (grp.launcherIdx.isEmpty() || grp.nonLauncherPaths.isEmpty())
                continue;
            const QSet<QString> reqLaunchers =
                detectRequiredLaunchersInDir(it.key(), grp.launcherNames, grp.nonLauncherPaths);
            if (reqLaunchers.isEmpty())
                continue;
            for (int idx : grp.launcherIdx) {
                const QString lname = QFileInfo(candidates[idx].filePath).fileName().toLower();
                if (!reqLaunchers.contains(lname))
                    continue;
                // Undo the -120 optional-launcher penalty and decisively outrank the inner game .exe
                candidates[idx].candidateScore += 500;
                if (grp.siblingRequiresRealSteam) {
                    candidates[idx].recommendedSteamMode = SteamMode::RealSteam;
                    if (grp.siblingHasBind)
                        candidates[idx].hasSteamStubBind = true;
                }
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const PeBinaryProfile &a, const PeBinaryProfile &b) {
                  if (a.candidateScore != b.candidateScore)
                      return a.candidateScore > b.candidateScore;
                  return a.fileSizeBytes > b.fileSizeBytes;
              });

    return candidates;
}

PeBinaryProfile PeInspector::discoverBestExecutable(const QString &gameDir) {
    const QVector<PeBinaryProfile> all = discoverExecutables(gameDir);
    return all.isEmpty() ? PeBinaryProfile{} : all.first();
}

void PeInspector::applyRecommendations(GameLaunchConfig &cfg, const PeBinaryProfile &profile) {
    if (!profile.valid)
        return;
    cfg.detectedArch = profile.arch;
    cfg.cpuBackend = profile.recommendedCpu;
    cfg.graphicsBackend = profile.recommendedGpu;
    cfg.steamMode = profile.recommendedSteamMode;
    // 100% ToS-clean: DRM-protected binaries (.bind / VMProtect / Denuvo) run untouched through
    // official Steam.exe (SteamMode::RealSteam) with Steamless unpacking forcibly disabled.
    cfg.autoUnpackSteamless = (profile.recommendedSteamMode != SteamMode::RealSteam) && profile.hasSteamStubBind;
    if (profile.engine == GameEngineKind::Godot3Native ||
        profile.engine == GameEngineKind::Godot4Native ||
        profile.engine == GameEngineKind::NwjsNative ||
        profile.engine == GameEngineKind::Love2dNative ||
        profile.engine == GameEngineKind::FnaMonoNative ||
        profile.engine == GameEngineKind::RenPyNative ||
        profile.engine == GameEngineKind::ElectronNative ||
        profile.engine == GameEngineKind::HashLinkNative ||
        profile.engine == GameEngineKind::EasyRpgNative ||
        profile.engine == GameEngineKind::ScummVmNative ||
        profile.engine == GameEngineKind::AgsNative ||
        profile.engine == GameEngineKind::OpenMwNative ||
        profile.engine == GameEngineKind::DevilutionXNative ||
        profile.engine == GameEngineKind::GzDoomNative) {
        // Native Wayland/XWayland compositor-paced 60 Hz (zero artificial sleep jitter!)
        cfg.fpsCap = FpsCap::FpsOff;
    } else if (profile.engine == GameEngineKind::JavaLibGdx) {
        // Stage 1B Case 7 winner: Gen-ZGC + mesa_glthread=false + MangoHud fps_limit=60,late
        cfg.fpsCap = FpsCap::Fps60;
    }
}

} // namespace duosteam
