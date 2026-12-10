#include "port_manager.h"
#include "duo_paths.h"
#include "retroid_library.h"
#include "romm_sync_manager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <sys/stat.h>
#include <zlib.h>

namespace duoretroid {

namespace {

constexpr char kNfsu2V10Sha256[] = "04b83e2d13c91c6ec294b578a08240ebcfff6fa9513df584edaa968e4ab9990c";
constexpr char kNfsu2V12Sha256[] = "f9dd86c054878ce6276beb07c1fd61874f7a1e4bf1f241b084c65b73e24168a7";
constexpr char kNfsu2R36sZipSha256[] = "572f3797f91c8238452c75c765f470bdb97338b8f274b0c5f56a80aaddc3599b";

void appendLe16(QByteArray &buf, uint16_t v) {
    buf.append(static_cast<char>(v & 0xFFu));
    buf.append(static_cast<char>((v >> 8) & 0xFFu));
}

void appendLe32(QByteArray &buf, uint32_t v) {
    buf.append(static_cast<char>(v & 0xFFu));
    buf.append(static_cast<char>((v >> 8) & 0xFFu));
    buf.append(static_cast<char>((v >> 16) & 0xFFu));
    buf.append(static_cast<char>((v >> 24) & 0xFFu));
}

uint16_t readLe16(const uchar *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readLe32(const uchar *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool deflateRaw(const QByteArray &in, QByteArray &out) {
    z_stream zs{};
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return false;
    out.resize(static_cast<qsizetype>(deflateBound(&zs, static_cast<uLong>(in.size()))) + 16);
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    zs.avail_in = static_cast<uInt>(in.size());
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = static_cast<uInt>(out.size());
    const int rc = deflate(&zs, Z_FINISH);
    deflateEnd(&zs);
    if (rc != Z_STREAM_END)
        return false;
    out.resize(static_cast<qsizetype>(zs.total_out));
    return true;
}

bool inflateRaw(const uchar *src, size_t srcLen, size_t expectedOut, QByteArray &out) {
    out.resize(static_cast<qsizetype>(expectedOut));
    z_stream zs{};
    zs.next_in = const_cast<Bytef *>(reinterpret_cast<const Bytef *>(src));
    zs.avail_in = static_cast<uInt>(srcLen);
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = static_cast<uInt>(expectedOut);
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
        return false;
    const int rc = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (rc != Z_STREAM_END)
        return false;
    out.resize(static_cast<qsizetype>(zs.total_out));
    return true;
}

bool isSafeRelativeZipPath(const QString &raw, QString *cleanOut = nullptr) {
    QString p = raw;
    p.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (p.startsWith(QLatin1String("./")))
        p.remove(0, 2);
    if (p.isEmpty() || p.startsWith(QLatin1Char('/')))
        return false;
    if (p.size() >= 2 && p.at(1) == QLatin1Char(':'))
        return false;
    const QStringList parts = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (parts.isEmpty())
        return false;
    for (const QString &seg : parts) {
        if (seg == QLatin1String("..") || seg == QLatin1String("."))
            return false;
    }
    if (cleanOut)
        *cleanOut = parts.join(QLatin1Char('/'));
    return true;
}

bool atomicWriteBytes(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly))
        return false;
    if (!data.isEmpty() && sf.write(data) != data.size()) {
        sf.cancelWriting();
        return false;
    }
    return sf.commit();
}

bool copyFileIfChanged(const QString &src, const QString &dst) {
    QFile in(src);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = in.readAll();
    if (QFileInfo::exists(dst)) {
        QFile ex(dst);
        if (ex.open(QIODevice::ReadOnly) && ex.readAll() == bytes)
            return true;
    }
    return atomicWriteBytes(dst, bytes);
}

QString findCaseInsensitiveFile(const QString &dirPath, const QString &fileName) {
    const QDir d(dirPath);
    if (!d.exists())
        return {};
    const QString direct = d.filePath(fileName);
    if (QFileInfo::exists(direct))
        return QFileInfo(direct).absoluteFilePath();
    for (const QFileInfo &fi : d.entryInfoList(QDir::Files | QDir::Readable)) {
        if (fi.fileName().compare(fileName, Qt::CaseInsensitive) == 0)
            return fi.absoluteFilePath();
    }
    return {};
}

QString stripBackticks(QString s) {
    s = s.trimmed();
    if (s.startsWith(QLatin1Char('`')) && s.endsWith(QLatin1Char('`')) && s.size() >= 2)
        s = s.mid(1, s.size() - 2).trimmed();
    return s;
}

QString prettyActionForGptkValue(const QString &key, const QString &val) {
    const QString k = key.trimmed().toLower();
    const QString v = val.trimmed().toLower();
    if (k == QLatin1String("a")) return QStringLiteral("Handbrake");
    if (k == QLatin1String("b")) return QStringLiteral("Accelerate");
    if (k == QLatin1String("x")) return QStringLiteral("Camera");
    if (k == QLatin1String("y")) return QStringLiteral("Brake / Reverse");
    if (k == QLatin1String("r1")) return QStringLiteral("Nitrous (NOS)");
    if (k == QLatin1String("l1")) return QStringLiteral("Look Behind");
    if (k == QLatin1String("r2")) return QStringLiteral("Shift Up");
    if (k == QLatin1String("l2")) return QStringLiteral("Shift Down");
    if (k == QLatin1String("up")) return QStringLiteral("Enter Shop / Event");
    if (k == QLatin1String("down")) return QStringLiteral("Career / Status");
    if (k == QLatin1String("left")) return QStringLiteral("World Map");
    if (k == QLatin1String("right")) return QStringLiteral("SMS Inbox");
    if (k == QLatin1String("start")) return QStringLiteral("Pause Menu");
    if (k == QLatin1String("back") || k == QLatin1String("select")) return QStringLiteral("Reset Car");
    if (k == QLatin1String("l3")) return QStringLiteral("Hydraulics");
    if (k == QLatin1String("r3")) return QStringLiteral("Select+R3: FPS");
    return v.isEmpty() ? key : val.trimmed();
}

QString prettyButtonForGptkKey(const QString &key) {
    const QString k = key.trimmed().toLower();
    if (k == QLatin1String("a")) return QStringLiteral("B / East");
    if (k == QLatin1String("b")) return QStringLiteral("A / South");
    if (k == QLatin1String("x")) return QStringLiteral("Y / North");
    if (k == QLatin1String("y")) return QStringLiteral("X / West");
    if (k == QLatin1String("r1")) return QStringLiteral("R1 (RB)");
    if (k == QLatin1String("l1")) return QStringLiteral("L1 (LB)");
    if (k == QLatin1String("r2")) return QStringLiteral("R2 (RT)");
    if (k == QLatin1String("l2")) return QStringLiteral("L2 (LT)");
    if (k == QLatin1String("up")) return QStringLiteral("D-Pad Up");
    if (k == QLatin1String("down")) return QStringLiteral("D-Pad Down");
    if (k == QLatin1String("left")) return QStringLiteral("D-Pad Left");
    if (k == QLatin1String("right")) return QStringLiteral("D-Pad Right");
    if (k == QLatin1String("start")) return QStringLiteral("Start");
    if (k == QLatin1String("back") || k == QLatin1String("select")) return QStringLiteral("Select");
    if (k == QLatin1String("l3")) return QStringLiteral("L3");
    if (k == QLatin1String("r3")) return QStringLiteral("R3");
    return key.trimmed().toUpper();
}

bool isStockMemcardLocaleFile(const QString &fileName) {
    return fileName.startsWith(QLatin1String("LOCALE_"), Qt::CaseInsensitive) &&
           fileName.endsWith(QLatin1String(".loc"), Qt::CaseInsensitive);
}

void ensureExecutablesChmod(const QString &dirPath) {
    QDirIterator it(dirPath, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString fn = fi.fileName();
        if (fn.startsWith(QLatin1String("nfsu2.aarch64")) || fn.endsWith(QLatin1String(".sh"))) {
            ::chmod(QFile::encodeName(fi.absoluteFilePath()).constData(), 0755);
        }
    }
}

} // namespace

// ---------------------------------------------------------------------------
// Port Sheet Discovery & Parsing (GAME.md, upstream.lock, TESTS.md)
// ---------------------------------------------------------------------------

PortSpec PortManager::builtinNfsu2Spec() {
    PortSpec s;
    s.slug = QStringLiteral("nfsu2");
    s.title = QStringLiteral("Need for Speed: Underground 2");
    s.rommId = 990;
    s.status = QStringLiteral("Ready for Live QA");
    s.runtimeRepo = QStringLiteral("manuelpllull/nfsu2-recompiled-r36s");
    s.runtimeTag = QStringLiteral("v1.1.0");
    s.runtimePin = QStringLiteral("manuelpllull/nfsu2-recompiled-r36s @ v1.1.0");
    s.androidRefPin = QStringLiteral("codepdbh/nfsu2-recompiled @ v0.14.19");
    s.r36sLatestQuirk = QStringLiteral("GitHub latest tag can point to skeleton pr6 zip with no binaries");
    s.runtimeArchiveRelPath = QStringLiteral("runtime/NFSU2-R36S-v1.1.0.zip");
    s.runtimeArchiveSha256 = QString::fromLatin1(kNfsu2R36sZipSha256);
    s.widescreenDatRelPath = QStringLiteral("nfsu2/widescreen/NFSUnderground2.WidescreenFix.dat");
    s.gptkRelPath = QStringLiteral("nfsu2/nfsu2.gptk");
    s.saveRelPaths = {QStringLiteral("AppData/Local/NFS Underground 2"), QStringLiteral("memcard")};
    s.exeRules = {
        {QString::fromLatin1(kNfsu2V10Sha256), QStringLiteral("v1.0"), QStringLiteral("nfsu2/nfsu2.aarch64.v10"), {}},
        {QString::fromLatin1(kNfsu2V12Sha256), QStringLiteral("v1.2"), QStringLiteral("nfsu2/nfsu2.aarch64.v12"),
         {QStringLiteral("NFSU2_PARALLEL_THREADS=7263c7")}},
    };
    return s;
}

QStringList PortManager::portSheetSearchDirs(const QString &extraDir) {
    QStringList dirs;
    auto addUnique = [&](const QString &p) {
        const QString clean = QDir::cleanPath(p);
        if (!clean.isEmpty() && !dirs.contains(clean))
            dirs.append(clean);
    };
    if (!extraDir.trimmed().isEmpty())
        addUnique(extraDir.trimmed());
    const QString envDir = qEnvironmentVariable("DUORETROID_PORTS_DIR").trimmed();
    if (!envDir.isEmpty())
        addUnique(envDir);
    addUnique(RetroidLibrary::configDir() + QStringLiteral("/ports"));
    addUnique(duoshared::DuoPaths::xdgDataHome() + QStringLiteral("/duostack/duoretroid/ports"));
    addUnique(QStringLiteral("/usr/local/share/duoretroid/ports"));
    addUnique(QDir::currentPath() + QStringLiteral("/ports"));
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appDir.isEmpty()) {
        addUnique(appDir + QStringLiteral("/ports"));
        addUnique(appDir + QStringLiteral("/../share/duoretroid/ports"));
    }
    return dirs;
}

PortSpec PortManager::parsePortSheetDir(const QString &dirPath) {
    PortSpec spec;
    const QDir d(dirPath);
    if (!d.exists())
        return spec;

    spec.slug = d.dirName().trimmed().toLower();
    spec.sheetDir = d.absolutePath();

    QString v10Sha, v10Bin, v12Sha, v12Bin;

    // 1. Parse GAME.md
    QFile gameMd(d.filePath(QStringLiteral("GAME.md")));
    if (gameMd.open(QIODevice::ReadOnly | QIODevice::Text)) {
        static const QRegularExpression bulletKvRe(QStringLiteral("^\\s*-\\s*\\*\\*([^:*]+):\\*\\*\\s*(.+)$"));
        static const QRegularExpression codeKvRe(QStringLiteral("^\\s*-\\s*`([a-zA-Z0-9_]+):\\s*([^`]+)`\\s*$"));
        while (!gameMd.atEnd()) {
            const QString line = QString::fromUtf8(gameMd.readLine()).trimmed();
            const QRegularExpressionMatch bm = bulletKvRe.match(line);
            if (bm.hasMatch()) {
                const QString k = bm.captured(1).trimmed().toLower();
                const QString v = stripBackticks(bm.captured(2));
                if (k == QLatin1String("slug") && !v.isEmpty())
                    spec.slug = v.toLower();
                else if (k == QLatin1String("title"))
                    spec.title = v;
                else if (k == QLatin1String("romm id"))
                    spec.rommId = v.toInt();
                else if (k == QLatin1String("status"))
                    spec.status = v;
                else if (k == QLatin1String("runtime pin"))
                    spec.runtimePin = v;
                else if (k == QLatin1String("reference upstream"))
                    spec.androidRefPin = v;
                else if (k == QLatin1String("gptk config"))
                    spec.gptkRelPath = v;
                else if (k == QLatin1String("save paths")) {
                    spec.saveRelPaths.clear();
                    for (const QString &part : v.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                        const QString cleaned = stripBackticks(part);
                        if (!cleaned.isEmpty())
                            spec.saveRelPaths.append(cleaned);
                    }
                }
                continue;
            }
            const QRegularExpressionMatch cm = codeKvRe.match(line);
            if (cm.hasMatch()) {
                const QString k = cm.captured(1).trimmed().toLower();
                const QString v = cm.captured(2).trimmed();
                if (k == QLatin1String("exe_v10_sha256")) v10Sha = v.toLower();
                else if (k == QLatin1String("exe_v10_bin")) v10Bin = v;
                else if (k == QLatin1String("exe_v12_sha256")) v12Sha = v.toLower();
                else if (k == QLatin1String("exe_v12_bin")) v12Bin = v;
                else if (k == QLatin1String("runtime_archive")) spec.runtimeArchiveRelPath = v;
                else if (k == QLatin1String("runtime_archive_sha256")) spec.runtimeArchiveSha256 = v.toLower();
                else if (k == QLatin1String("widescreen_dat")) spec.widescreenDatRelPath = v;
            }
        }
    }

    // 2. Parse upstream.lock
    QFile lockF(d.filePath(QStringLiteral("upstream.lock")));
    if (lockF.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QString androidRepo, androidTag;
        while (!lockF.atEnd()) {
            const QString line = QString::fromUtf8(lockF.readLine()).trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
                continue;
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq <= 0)
                continue;
            const QString k = line.left(eq).trimmed().toLower();
            const QString v = line.mid(eq + 1).trimmed();
            if (k == QLatin1String("port_slug") && !v.isEmpty())
                spec.slug = v.toLower();
            else if (k == QLatin1String("romm_id") && v.toInt() > 0)
                spec.rommId = v.toInt();
            else if (k == QLatin1String("r36s_repo"))
                spec.runtimeRepo = v;
            else if (k == QLatin1String("r36s_tag"))
                spec.runtimeTag = v;
            else if (k == QLatin1String("r36s_asset") && spec.runtimeArchiveRelPath.isEmpty())
                spec.runtimeArchiveRelPath = QStringLiteral("runtime/") + v;
            else if (k == QLatin1String("r36s_asset_sha256"))
                spec.runtimeArchiveSha256 = v.toLower();
            else if (k == QLatin1String("r36s_latest_tag_quirk"))
                spec.r36sLatestQuirk = v;
            else if (k == QLatin1String("android_repo"))
                androidRepo = v;
            else if (k == QLatin1String("android_tag"))
                androidTag = v;
        }
        if (!spec.runtimeRepo.isEmpty() && !spec.runtimeTag.isEmpty())
            spec.runtimePin = QStringLiteral("%1 @ %2").arg(spec.runtimeRepo, spec.runtimeTag);
        if (!androidRepo.isEmpty() && !androidTag.isEmpty())
            spec.androidRefPin = QStringLiteral("%1 @ %2").arg(androidRepo, androidTag);
    }

    // 3. Parse TESTS.md (last markdown table row)
    QFile testsF(d.filePath(QStringLiteral("TESTS.md")));
    if (testsF.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!testsF.atEnd()) {
            const QString line = QString::fromUtf8(testsF.readLine()).trimmed();
            if (!line.startsWith(QLatin1Char('|')) || line.contains(QLatin1String("---")))
                continue;
            const QStringList cols = line.split(QLatin1Char('|'), Qt::SkipEmptyParts);
            if (cols.size() >= 5) {
                const QString dateCol = cols.at(0).trimmed();
                if (dateCol.compare(QStringLiteral("Date"), Qt::CaseInsensitive) == 0)
                    continue;
                spec.lastTestedDate = stripBackticks(dateCol);
                spec.lastTestedResult = stripBackticks(cols.at(4));
            }
        }
    }

    if (!v10Sha.isEmpty() && !v10Bin.isEmpty())
        spec.exeRules.append({v10Sha, QStringLiteral("v1.0"), v10Bin, {}});
    if (!v12Sha.isEmpty() && !v12Bin.isEmpty())
        spec.exeRules.append({v12Sha, QStringLiteral("v1.2"), v12Bin, {QStringLiteral("NFSU2_PARALLEL_THREADS=7263c7")}});

    if (spec.slug == QLatin1String("nfsu2")) {
        const PortSpec def = builtinNfsu2Spec();
        if (spec.title.isEmpty()) spec.title = def.title;
        if (spec.rommId <= 0) spec.rommId = def.rommId;
        if (spec.exeRules.isEmpty()) spec.exeRules = def.exeRules;
        if (spec.widescreenDatRelPath.isEmpty()) spec.widescreenDatRelPath = def.widescreenDatRelPath;
        if (spec.gptkRelPath.isEmpty()) spec.gptkRelPath = def.gptkRelPath;
        if (spec.saveRelPaths.isEmpty()) spec.saveRelPaths = def.saveRelPaths;
        if (spec.runtimeArchiveRelPath.isEmpty()) spec.runtimeArchiveRelPath = def.runtimeArchiveRelPath;
    }

    return spec;
}

QVector<PortSpec> PortManager::loadPortSpecs(const QString &overrideSearchDir) {
    QVector<PortSpec> out;
    QSet<QString> seenSlugs;
    const QStringList searchDirs = overrideSearchDir.trimmed().isEmpty()
                                       ? portSheetSearchDirs()
                                       : QStringList{overrideSearchDir.trimmed()};
    for (const QString &root : searchDirs) {
        const QDir rd(root);
        if (!rd.exists())
            continue;
        const QFileInfoList subdirs = rd.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
        for (const QFileInfo &sd : subdirs) {
            const QString sp = sd.absoluteFilePath();
            if (!QFileInfo::exists(sp + QStringLiteral("/GAME.md")) &&
                !QFileInfo::exists(sp + QStringLiteral("/upstream.lock"))) {
                continue;
            }
            const PortSpec ps = parsePortSheetDir(sp);
            if (ps.isValid() && !seenSlugs.contains(ps.slug)) {
                seenSlugs.insert(ps.slug);
                out.append(ps);
            }
        }
    }
    if (out.isEmpty() && overrideSearchDir.trimmed().isEmpty())
        out.append(builtinNfsu2Spec());
    return out;
}

QString PortManager::resolvePortSlug(const RomEntry &rom) {
    if (!rom.portSlug.trimmed().isEmpty())
        return rom.portSlug.trimmed().toLower();
    if (rom.rommId == 990)
        return QStringLiteral("nfsu2");
    const QString lowTitle = rom.title.toLower();
    const QString lowPath = rom.filePath.toLower();
    if (lowTitle.contains(QLatin1String("underground 2")) || lowTitle.contains(QLatin1String("nfsu2")) ||
        lowPath.contains(QLatin1String("underground 2")) || lowPath.contains(QLatin1String("nfsu2")) ||
        rom.fileName.compare(QStringLiteral("SPEED2.EXE"), Qt::CaseInsensitive) == 0) {
        return QStringLiteral("nfsu2");
    }
    QString slug;
    for (const QChar c : rom.title.toLower()) {
        if (c.isLetterOrNumber())
            slug.append(c);
        else if (!slug.isEmpty() && slug.back() != QLatin1Char('_'))
            slug.append(QLatin1Char('_'));
    }
    while (slug.endsWith(QLatin1Char('_')))
        slug.chop(1);
    return slug.isEmpty() ? QStringLiteral("port") : slug;
}

PortSpec PortManager::findPortSpecForRom(const RomEntry &rom, const QString &overrideSearchDir) {
    const QVector<PortSpec> specs = loadPortSpecs(overrideSearchDir);
    const QString slug = resolvePortSlug(rom);
    for (const PortSpec &s : specs) {
        if (rom.rommId > 0 && s.rommId == rom.rommId)
            return s;
    }
    for (const PortSpec &s : specs) {
        if (!slug.isEmpty() && s.slug == slug)
            return s;
    }
    if (slug == QLatin1String("nfsu2"))
        return builtinNfsu2Spec();
    return specs.isEmpty() ? PortSpec{} : specs.first();
}

// ---------------------------------------------------------------------------
// Directory Layout Resolution
// ---------------------------------------------------------------------------

QString PortManager::resolvePortRootDir(const RomEntry &rom) {
    if (!rom.filePath.isEmpty()) {
        const QFileInfo fi(rom.filePath);
        if (fi.isDir())
            return fi.absoluteFilePath();
        QDir parentDir = fi.dir();
        if (parentDir.dirName().compare(QStringLiteral("gamedata"), Qt::CaseInsensitive) == 0 ||
            parentDir.dirName().compare(QStringLiteral("runtime"), Qt::CaseInsensitive) == 0) {
            parentDir.cdUp();
        }
        return parentDir.absolutePath();
    }
    const QString folder = (resolvePortSlug(rom) == QLatin1String("nfsu2"))
                               ? QStringLiteral("Need for Speed Underground 2")
                               : rom.title;
    return RetroidLibrary::romsRootDir() + QStringLiteral("/ports/") + folder;
}

QString PortManager::resolvePortGameDataDir(const QString &portRootDir) {
    const QString gd = portRootDir + QStringLiteral("/gamedata");
    if (QDir(gd).exists())
        return gd;
    return portRootDir;
}

QString PortManager::resolvePortRuntimeDir(const QString &portRootDir) {
    return portRootDir + QStringLiteral("/runtime");
}

QString PortManager::resolvePortRuntimeExtractedDir(const QString &portRootDir) {
    return portRootDir + QStringLiteral("/runtime/extracted");
}

// ---------------------------------------------------------------------------
// Deterministic ZIP Writer & Safe ZIP Extractor (zlib-backed)
// ---------------------------------------------------------------------------

bool PortManager::writeDeterministicZip(const QString &zipPath,
                                        const QVector<ZipEntryInput> &entries,
                                        QString *errOut) {
    QVector<ZipEntryInput> sorted = entries;
    for (ZipEntryInput &e : sorted) {
        QString clean;
        if (!isSafeRelativeZipPath(e.relPath, &clean)) {
            if (errOut) *errOut = QStringLiteral("Unsafe ZIP entry path: %1").arg(e.relPath);
            return false;
        }
        e.relPath = clean;
    }
    std::sort(sorted.begin(), sorted.end(), [](const ZipEntryInput &a, const ZipEntryInput &b) {
        return a.relPath < b.relPath;
    });

    struct CentralRec {
        QByteArray nameUtf8;
        uint16_t method = 0;
        uint32_t crc = 0;
        uint32_t compSize = 0;
        uint32_t uncompSize = 0;
        uint32_t localOffset = 0;
    };

    QByteArray out;
    QVector<CentralRec> central;
    central.reserve(sorted.size());

    // Fixed DOS date/time: 1980-01-01 00:00:00 (time=0x0000, date=0x0021) for 100% deterministic hash!
    constexpr uint16_t kFixedDosTime = 0x0000;
    constexpr uint16_t kFixedDosDate = 0x0021;

    for (const ZipEntryInput &e : sorted) {
        const QByteArray nameUtf8 = e.relPath.toUtf8();
        const uint32_t crc = static_cast<uint32_t>(
            ::crc32(0L, reinterpret_cast<const Bytef *>(e.data.constData()), static_cast<uInt>(e.data.size())));

        QByteArray payload = e.data;
        uint16_t method = 0; // Store
        if (e.data.size() >= 32) {
            QByteArray deflated;
            if (deflateRaw(e.data, deflated) && deflated.size() < e.data.size()) {
                payload = std::move(deflated);
                method = 8; // Deflate
            }
        }

        CentralRec rec;
        rec.nameUtf8 = nameUtf8;
        rec.method = method;
        rec.crc = crc;
        rec.compSize = static_cast<uint32_t>(payload.size());
        rec.uncompSize = static_cast<uint32_t>(e.data.size());
        rec.localOffset = static_cast<uint32_t>(out.size());
        central.append(rec);

        // Local File Header
        appendLe32(out, 0x04034B50u);
        appendLe16(out, 20);
        appendLe16(out, 0x0800); // UTF-8 filename flag
        appendLe16(out, method);
        appendLe16(out, kFixedDosTime);
        appendLe16(out, kFixedDosDate);
        appendLe32(out, crc);
        appendLe32(out, rec.compSize);
        appendLe32(out, rec.uncompSize);
        appendLe16(out, static_cast<uint16_t>(nameUtf8.size()));
        appendLe16(out, 0);
        out.append(nameUtf8);
        out.append(payload);
    }

    const uint32_t centralStart = static_cast<uint32_t>(out.size());
    for (const CentralRec &rec : central) {
        appendLe32(out, 0x02014B50u);
        appendLe16(out, (3u << 8) | 20u); // UNIX + v2.0
        appendLe16(out, 20);
        appendLe16(out, 0x0800);
        appendLe16(out, rec.method);
        appendLe16(out, kFixedDosTime);
        appendLe16(out, kFixedDosDate);
        appendLe32(out, rec.crc);
        appendLe32(out, rec.compSize);
        appendLe32(out, rec.uncompSize);
        appendLe16(out, static_cast<uint16_t>(rec.nameUtf8.size()));
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe32(out, 0100644u << 16);
        appendLe32(out, rec.localOffset);
        out.append(rec.nameUtf8);
    }
    const uint32_t centralSize = static_cast<uint32_t>(out.size()) - centralStart;

    // End of Central Directory
    appendLe32(out, 0x06054B50u);
    appendLe16(out, 0);
    appendLe16(out, 0);
    appendLe16(out, static_cast<uint16_t>(central.size()));
    appendLe16(out, static_cast<uint16_t>(central.size()));
    appendLe32(out, centralSize);
    appendLe32(out, centralStart);
    appendLe16(out, 0);

    if (!atomicWriteBytes(zipPath, out)) {
        if (errOut) *errOut = QStringLiteral("Failed writing deterministic ZIP: %1").arg(zipPath);
        return false;
    }
    return true;
}

bool PortManager::extractZipSafe(const QString &zipPath,
                                 const QString &destDir,
                                 QStringList *extractedRelPaths,
                                 QString *errOut) {
    QFile f(zipPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (errOut) *errOut = QStringLiteral("Cannot open ZIP archive: %1").arg(zipPath);
        return false;
    }
    const QByteArray raw = f.readAll();
    const auto *data = reinterpret_cast<const uchar *>(raw.constData());
    const qsizetype len = raw.size();
    if (len < 22) {
        if (errOut) *errOut = QStringLiteral("ZIP archive too small");
        return false;
    }

    // Find End of Central Directory (EOCD)
    qsizetype eocdPos = -1;
    const qsizetype minSearch = std::max<qsizetype>(0, len - 65557);
    for (qsizetype i = len - 22; i >= minSearch; --i) {
        if (readLe32(data + i) == 0x06054B50u) {
            eocdPos = i;
            break;
        }
    }
    if (eocdPos < 0) {
        if (errOut) *errOut = QStringLiteral("Invalid ZIP archive (missing EOCD)");
        return false;
    }

    const uint16_t totalEntries = readLe16(data + eocdPos + 10);
    const uint32_t cdSize = readLe32(data + eocdPos + 12);
    const uint32_t cdOffset = readLe32(data + eocdPos + 16);
    if (static_cast<qsizetype>(cdOffset) + static_cast<qsizetype>(cdSize) > len) {
        if (errOut) *errOut = QStringLiteral("Corrupt ZIP central directory bounds");
        return false;
    }

    QDir().mkpath(destDir);
    const QString destCanon = QDir(destDir).canonicalPath();

    qsizetype pos = static_cast<qsizetype>(cdOffset);
    for (uint16_t idx = 0; idx < totalEntries; ++idx) {
        if (pos + 46 > len || readLe32(data + pos) != 0x02014B50u) {
            if (errOut) *errOut = QStringLiteral("Corrupt ZIP central directory entry");
            return false;
        }
        const uint16_t method = readLe16(data + pos + 10);
        const uint32_t expectedCrc = readLe32(data + pos + 16);
        const uint32_t compSize = readLe32(data + pos + 20);
        const uint32_t uncompSize = readLe32(data + pos + 24);
        const uint16_t nameLen = readLe16(data + pos + 28);
        const uint16_t extraLen = readLe16(data + pos + 30);
        const uint16_t commentLen = readLe16(data + pos + 32);
        const uint32_t localOff = readLe32(data + pos + 42);
        if (pos + 46 + nameLen + extraLen + commentLen > len) {
            if (errOut) *errOut = QStringLiteral("Truncated ZIP central entry");
            return false;
        }
        const QString rawName = QString::fromUtf8(reinterpret_cast<const char *>(data + pos + 46), nameLen);
        pos += 46 + nameLen + extraLen + commentLen;

        if (rawName.endsWith(QLatin1Char('/')))
            continue;
        QString cleanRel;
        if (!isSafeRelativeZipPath(rawName, &cleanRel)) {
            if (errOut) *errOut = QStringLiteral("Rejected unsafe ZIP path: %1").arg(rawName);
            return false;
        }

        if (static_cast<qsizetype>(localOff) + 30 > len || readLe32(data + localOff) != 0x04034B50u) {
            if (errOut) *errOut = QStringLiteral("Invalid ZIP local header for %1").arg(cleanRel);
            return false;
        }
        const uint16_t lNameLen = readLe16(data + localOff + 26);
        const uint16_t lExtraLen = readLe16(data + localOff + 28);
        const qsizetype payloadOff = static_cast<qsizetype>(localOff) + 30 + lNameLen + lExtraLen;
        if (payloadOff + static_cast<qsizetype>(compSize) > len) {
            if (errOut) *errOut = QStringLiteral("Truncated ZIP entry payload for %1").arg(cleanRel);
            return false;
        }

        QByteArray fileBytes;
        if (method == 0) {
            fileBytes = QByteArray(reinterpret_cast<const char *>(data + payloadOff), static_cast<qsizetype>(compSize));
        } else if (method == 8) {
            if (!inflateRaw(data + payloadOff, compSize, uncompSize, fileBytes)) {
                if (errOut) *errOut = QStringLiteral("Inflate failed for %1").arg(cleanRel);
                return false;
            }
        } else {
            if (errOut) *errOut = QStringLiteral("Unsupported ZIP compression method %1").arg(method);
            return false;
        }

        const uint32_t actualCrc = static_cast<uint32_t>(
            ::crc32(0L, reinterpret_cast<const Bytef *>(fileBytes.constData()), static_cast<uInt>(fileBytes.size())));
        if (actualCrc != expectedCrc) {
            if (errOut) *errOut = QStringLiteral("CRC-32 mismatch for %1").arg(cleanRel);
            return false;
        }

        const QString targetPath = destDir + QLatin1Char('/') + cleanRel;
        QDir().mkpath(QFileInfo(targetPath).absolutePath());
        const QString parentCanon = QDir(QFileInfo(targetPath).absolutePath()).canonicalPath();
        if (!destCanon.isEmpty() && !parentCanon.startsWith(destCanon)) {
            if (errOut) *errOut = QStringLiteral("Path escape blocked for %1").arg(cleanRel);
            return false;
        }
        if (!atomicWriteBytes(targetPath, fileBytes)) {
            if (errOut) *errOut = QStringLiteral("Failed writing extracted file: %1").arg(targetPath);
            return false;
        }
        if (extractedRelPaths)
            extractedRelPaths->append(cleanRel);
    }

    return true;
}

// ---------------------------------------------------------------------------
// Runtime Archive Staging
// ---------------------------------------------------------------------------

bool PortManager::stageRuntimeArchive(const QString &portRootDir,
                                      const QString &archivePath,
                                      QString *errOut) {
    QString zipPath = archivePath;
    if (zipPath.isEmpty()) {
        const QDir rtDir(resolvePortRuntimeDir(portRootDir));
        if (rtDir.exists()) {
            const QFileInfoList zips = rtDir.entryInfoList({QStringLiteral("*.zip")}, QDir::Files | QDir::Readable, QDir::Name);
            if (!zips.isEmpty())
                zipPath = zips.first().absoluteFilePath();
        }
    }
    if (zipPath.isEmpty() || !QFileInfo::exists(zipPath)) {
        if (errOut) *errOut = QStringLiteral("Runtime ZIP archive not found in %1/runtime/").arg(portRootDir);
        return false;
    }

    const QFileInfo zfi(zipPath);
    const QString extractedDir = resolvePortRuntimeExtractedDir(portRootDir);
    const QString stampPath = extractedDir + QStringLiteral("/.extract_stamp");
    const QString expectedStamp = QStringLiteral("%1|%2|%3")
                                      .arg(zfi.fileName())
                                      .arg(zfi.size())
                                      .arg(zfi.lastModified().toMSecsSinceEpoch());
    if (QFileInfo::exists(stampPath)) {
        QFile sf(stampPath);
        if (sf.open(QIODevice::ReadOnly | QIODevice::Text) &&
            QString::fromUtf8(sf.readAll()).trimmed() == expectedStamp) {
            ensureExecutablesChmod(extractedDir);
            return true;
        }
    }

    QDir(extractedDir).removeRecursively();
    QDir().mkpath(extractedDir);

    // Use native `unzip` for large archives (>16 MiB) when available; otherwise use built-in zlib safe extractor!
    bool ok = false;
    const QString unzipBin = QStandardPaths::findExecutable(QStringLiteral("unzip"));
    if (zfi.size() > 16LL * 1024LL * 1024LL && !unzipBin.isEmpty()) {
        QProcess proc;
        proc.start(unzipBin, {QStringLiteral("-o"), QStringLiteral("-q"), zipPath, QStringLiteral("-d"), extractedDir});
        ok = proc.waitForFinished(120000) && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
        if (!ok && errOut)
            *errOut = QStringLiteral("unzip failed (exit %1)").arg(proc.exitCode());
    } else {
        ok = extractZipSafe(zipPath, extractedDir, nullptr, errOut);
    }

    if (!ok)
        return false;

    ensureExecutablesChmod(extractedDir);
    atomicWriteBytes(stampPath, expectedStamp.toUtf8() + '\n');
    return true;
}

// ---------------------------------------------------------------------------
// SHA-256 Executable Matching
// ---------------------------------------------------------------------------

PortExeMatchResult PortManager::resolvePortExecutable(const QString &portRootDir, const PortSpec &spec) {
    PortExeMatchResult res;
    const QString gdDir = resolvePortGameDataDir(portRootDir);
    res.exePath = findCaseInsensitiveFile(gdDir, QStringLiteral("SPEED2.EXE"));
    if (res.exePath.isEmpty())
        res.exePath = findCaseInsensitiveFile(portRootDir, QStringLiteral("SPEED2.EXE"));
    if (res.exePath.isEmpty()) {
        res.errorMessage = QStringLiteral("SPEED2.EXE not found under %1 (download Game Data first)").arg(gdDir);
        return res;
    }

    const QFileInfo efi(res.exePath);
    res.exeSizeBytes = efi.size();
    res.exeSha256 = computeFileSha256Hex(res.exePath);
    if (res.exeSha256.isEmpty()) {
        res.errorMessage = QStringLiteral("Failed computing SHA-256 of %1").arg(res.exePath);
        return res;
    }

    QVector<PortBinaryHashRule> rules = spec.exeRules;
    if (rules.isEmpty())
        rules = builtinNfsu2Spec().exeRules;

    const PortBinaryHashRule *matched = nullptr;
    for (const PortBinaryHashRule &r : rules) {
        if (r.sha256.compare(res.exeSha256, Qt::CaseInsensitive) == 0) {
            matched = &r;
            break;
        }
    }
    if (!matched) {
        res.errorMessage = QStringLiteral("Unsupported SPEED2.EXE SHA-256 %1 (%2 B). Expected unpacked v1.0 (%3...) or EU v1.2 (%4...).")
                               .arg(res.exeSha256.left(16))
                               .arg(res.exeSizeBytes)
                               .arg(QString::fromLatin1(kNfsu2V10Sha256).left(12),
                                    QString::fromLatin1(kNfsu2V12Sha256).left(12));
        return res;
    }

    res.edition = matched->edition;
    res.extraEnv = matched->extraEnv;

    // Ensure runtime zip is extracted if present and not yet staged
    const QString extractedDir = resolvePortRuntimeExtractedDir(portRootDir);
    if (!QDir(extractedDir).exists() || !QFileInfo::exists(extractedDir + QLatin1Char('/') + matched->executableRelPath)) {
        QString stageErr;
        stageRuntimeArchive(portRootDir, {}, &stageErr);
    }

    const QStringList binSearchRoots = {
        extractedDir,
        resolvePortRuntimeDir(portRootDir),
        portRootDir,
    };
    const QString baseBinName = QFileInfo(matched->executableRelPath).fileName();
    for (const QString &root : binSearchRoots) {
        const QString c1 = root + QLatin1Char('/') + matched->executableRelPath;
        if (QFileInfo::exists(c1)) {
            res.runtimeBinaryPath = QFileInfo(c1).absoluteFilePath();
            break;
        }
        const QString c2 = root + QLatin1Char('/') + baseBinName;
        if (QFileInfo::exists(c2)) {
            res.runtimeBinaryPath = QFileInfo(c2).absoluteFilePath();
            break;
        }
    }

    if (res.runtimeBinaryPath.isEmpty()) {
        res.errorMessage = QStringLiteral("Runtime binary %1 missing (download Runtime first)").arg(matched->executableRelPath);
        return res;
    }

    ::chmod(QFile::encodeName(res.runtimeBinaryPath).constData(), 0755);

    const QString wsRel = spec.widescreenDatRelPath.isEmpty()
                              ? QStringLiteral("nfsu2/widescreen/NFSUnderground2.WidescreenFix.dat")
                              : spec.widescreenDatRelPath;
    const QString gptkRel = spec.gptkRelPath.isEmpty() ? QStringLiteral("nfsu2/nfsu2.gptk") : spec.gptkRelPath;
    for (const QString &root : binSearchRoots) {
        if (res.widescreenDatPath.isEmpty() && QFileInfo::exists(root + QLatin1Char('/') + wsRel))
            res.widescreenDatPath = QFileInfo(root + QLatin1Char('/') + wsRel).absoluteFilePath();
        if (res.gptkPath.isEmpty() && QFileInfo::exists(root + QLatin1Char('/') + gptkRel))
            res.gptkPath = QFileInfo(root + QLatin1Char('/') + gptkRel).absoluteFilePath();
    }

    res.ok = true;
    return res;
}

// ---------------------------------------------------------------------------
// GPTK & Gamepad Configuration
// ---------------------------------------------------------------------------

QVector<PortGptkBinding> PortManager::defaultNfsu2Controls() {
    return {
        {QStringLiteral("Left Stick"), QStringLiteral("Analog Steer"), QStringLiteral("Driving")},
        {QStringLiteral("A / South"), QStringLiteral("Accelerate"), QStringLiteral("Driving")},
        {QStringLiteral("X / West"), QStringLiteral("Brake / Reverse"), QStringLiteral("Driving")},
        {QStringLiteral("B / East"), QStringLiteral("Handbrake"), QStringLiteral("Driving")},
        {QStringLiteral("R1 (RB)"), QStringLiteral("Nitrous (NOS)"), QStringLiteral("Driving")},
        {QStringLiteral("R2 / L2"), QStringLiteral("Shift Up / Down"), QStringLiteral("Driving")},
        {QStringLiteral("Y / North"), QStringLiteral("Change Camera"), QStringLiteral("Driving")},
        {QStringLiteral("L1 (LB)"), QStringLiteral("Look Behind"), QStringLiteral("Driving")},
        {QStringLiteral("D-Pad Up/Dn"), QStringLiteral("Shop / Career"), QStringLiteral("Menu")},
        {QStringLiteral("D-Pad Lt/Rt"), QStringLiteral("World Map / SMS"), QStringLiteral("Menu")},
        {QStringLiteral("Start / Sel"), QStringLiteral("Pause / Reset Car"), QStringLiteral("System")},
        {QStringLiteral("Sel + R3/St"), QStringLiteral("FPS / Quit Game"), QStringLiteral("System")},
    };
}

QVector<PortGptkBinding> PortManager::parseGptkFile(const QString &gptkPath) {
    QVector<PortGptkBinding> out;
    QFile f(gptkPath);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return defaultNfsu2Controls();

    QSet<QString> seen;
    out.append({QStringLiteral("Left Stick"), QStringLiteral("Analog Steer"), QStringLiteral("Driving")});
    seen.insert(QStringLiteral("left_stick"));

    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        const int hash = line.indexOf(QLatin1Char('#'));
        if (hash >= 0)
            line = line.left(hash).trimmed();
        if (line.isEmpty())
            continue;
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
            continue;
        const QString key = line.left(eq).trimmed().toLower();
        QString val = line.mid(eq + 1).trimmed();
        if (val.startsWith(QLatin1Char('"')) && val.endsWith(QLatin1Char('"')) && val.size() >= 2)
            val = val.mid(1, val.size() - 2);
        if (key.contains(QLatin1String("analog")) || key.contains(QLatin1String("deadzone")) ||
            key.startsWith(QLatin1String("left_analog")) || key.startsWith(QLatin1String("right_analog"))) {
            continue;
        }
        if (seen.contains(key))
            continue;
        seen.insert(key);

        QString cat = QStringLiteral("Driving");
        if (key == QLatin1String("up") || key == QLatin1String("down") ||
            key == QLatin1String("left") || key == QLatin1String("right")) {
            cat = QStringLiteral("Menu");
        } else if (key == QLatin1String("start") || key == QLatin1String("back") ||
                   key == QLatin1String("select") || key == QLatin1String("r3")) {
            cat = QStringLiteral("System");
        }
        out.append({prettyButtonForGptkKey(key), prettyActionForGptkValue(key, val), cat});
    }

    return out.size() >= 4 ? out : defaultNfsu2Controls();
}

bool PortManager::stageGamepadConfigs(const QString &portRootDir,
                                      const PortExeMatchResult &match,
                                      const PortSettings &settings) {
    Q_UNUSED(settings);
    const QString gdDir = resolvePortGameDataDir(portRootDir);
    QDir().mkpath(gdDir);

    // Stage nfsu2.cfg from extracted runtime if user does not already have one in gamedata/
    const QString extractedDir = resolvePortRuntimeExtractedDir(portRootDir);
    const QString srcCfg = extractedDir + QStringLiteral("/nfsu2/nfsu2.cfg");
    const QString dstCfg = gdDir + QStringLiteral("/nfsu2.cfg");
    if (QFileInfo::exists(srcCfg) && !QFileInfo::exists(dstCfg))
        copyFileIfChanged(srcCfg, dstCfg);

    // Copy nfsu2.gptk alongside gamedata for reference if present
    if (!match.gptkPath.isEmpty() && QFileInfo::exists(match.gptkPath)) {
        const QString dstGptk = gdDir + QStringLiteral("/nfsu2.gptk");
        if (!QFileInfo::exists(dstGptk))
            copyFileIfChanged(match.gptkPath, dstGptk);
    }

    // Ensure gamedata/gamecontrollerdb.txt exists (loaded natively by nfsu2.aarch64)
    const QString dbPath = gdDir + QStringLiteral("/gamecontrollerdb.txt");
    if (!QFileInfo::exists(dbPath)) {
        const QByteArray header =
            "# DuoRetroid native SDL2 GameController hints for DuoLinux\n"
            "# InputPlumber exposes Xbox 360 Controller natively via SDL2 built-in DB.\n";
        atomicWriteBytes(dbPath, header);
    }
    return true;
}

// ---------------------------------------------------------------------------
// NFSU2 Registry Preset & Launch Plan Builder
// ---------------------------------------------------------------------------

QString PortManager::buildNfsu2RegistryString(const PortSettings &settings) {
    const QString q = settings.graphicsQuality.trimmed().toLower();
    if (q == QLatin1String("performance")) {
        return QStringLiteral(
            "NotFirstTime=1;g_CarEnvironmentMapEnable=0;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=0;"
            "g_CarHeadlightEnable=1;g_CarLightingEnable=1;g_CarReflectionEnable=0;g_CarLodLevel=0;g_WorldLodLevel=1;"
            "g_TextureFiltering=1;g_RoadReflectionEnable=0;g_RainEnable=0;g_FogEnable=1;g_HorizonFogEnable=1;"
            "g_LightGlowEnable=0;g_AnimatedTextureEnable=1;g_MotionBlurEnable=0;g_LightFlareEnable=0;"
            "g_OverBrightEnable=0;g_DepthOfFieldEnable=0;g_VSynchOn=0;g_ParticleSystemEnable=1;"
            "g_CrowdEnable=0;g_FSAALevel=0;g_TintingEnable=0;g_PerformanceLevel=1");
    }
    if (q == QLatin1String("quality")) {
        return QStringLiteral(
            "NotFirstTime=1;g_CarEnvironmentMapEnable=2;g_CarEnvironmentMapUpdateData=1;g_CarShadowEnable=2;"
            "g_CarHeadlightEnable=1;g_CarLightingEnable=1;g_CarReflectionEnable=1;g_CarLodLevel=1;g_WorldLodLevel=3;"
            "g_TextureFiltering=2;g_RoadReflectionEnable=2;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;"
            "g_LightGlowEnable=1;g_AnimatedTextureEnable=1;g_MotionBlurEnable=0;g_LightFlareEnable=1;"
            "g_OverBrightEnable=1;g_DepthOfFieldEnable=0;g_VSynchOn=0;g_ParticleSystemEnable=1;"
            "g_CrowdEnable=1;g_FSAALevel=0;g_TintingEnable=1;g_PerformanceLevel=4");
    }
    // Balanced (default for Adreno 610 GLES 3.2 @ 100% scale, locked 30 FPS)
    return QStringLiteral(
        "NotFirstTime=1;g_CarEnvironmentMapEnable=1;g_CarEnvironmentMapUpdateData=0;g_CarShadowEnable=1;"
        "g_CarHeadlightEnable=1;g_CarLightingEnable=1;g_CarReflectionEnable=1;g_CarLodLevel=1;g_WorldLodLevel=2;"
        "g_TextureFiltering=1;g_RoadReflectionEnable=1;g_RainEnable=1;g_FogEnable=1;g_HorizonFogEnable=1;"
        "g_LightGlowEnable=1;g_AnimatedTextureEnable=1;g_MotionBlurEnable=0;g_LightFlareEnable=1;"
        "g_OverBrightEnable=0;g_DepthOfFieldEnable=0;g_VSynchOn=0;g_ParticleSystemEnable=1;"
        "g_CrowdEnable=1;g_FSAALevel=0;g_TintingEnable=1;g_PerformanceLevel=3");
}

PortLaunchPlan PortManager::buildPortLaunchPlan(const QString &portRootDir,
                                                const PortSpec &spec,
                                                const PortSettings &settings,
                                                bool gamemodeOwned,
                                                const QString &tasksetBin,
                                                const QString &uclampsetBin,
                                                const QProcessEnvironment &baseEnv) {
    Q_UNUSED(gamemodeOwned);
    PortLaunchPlan plan;
    const PortExeMatchResult match = resolvePortExecutable(portRootDir, spec);
    if (!match.ok) {
        plan.errorMessage = match.errorMessage;
        return plan;
    }

    stageGamepadConfigs(portRootDir, match, settings);

    const QString gdDir = resolvePortGameDataDir(portRootDir);
    plan.workingDir = gdDir;
    plan.logPath = portRootDir + QStringLiteral("/log.txt");

    QProcessEnvironment env = baseEnv;
    // Native DuoLinux Wayland + PipeWire-PulseAudio (NEVER KMSDRM / NFSU2_ROTATE!)
    env.insert(QStringLiteral("SDL_VIDEODRIVER"), QStringLiteral("wayland"));
    env.insert(QStringLiteral("SDL_AUDIODRIVER"), QStringLiteral("pulseaudio"));
    env.insert(QStringLiteral("SDL_VIDEO_WAYLAND_WMCLASS"), QStringLiteral("nfsu2"));
    env.insert(QStringLiteral("SDL_APP_ID"), QStringLiteral("nfsu2"));
    env.remove(QStringLiteral("NFSU2_ROTATE"));
    // Phase C verified NFSU2 port wins: 21.3 ms PipeWire quantum (-4x audio wakeups, 0 xruns)
    // + bounded glibc arenas + unified libduo_sched.so v2 (remaps nfsu2.aarch64's hardcoded
    // 4-core little-cluster sched_setaffinity(1-3) onto BIG Cortex-A73 4-7 -> +60.4% start-grid
    // / 54.2 FPS open Bayview, -57.6% CPU ms/f, 108 MB 2 MiB THP, A53 audio/disk$ offload).
    if (env.value(QStringLiteral("PIPEWIRE_LATENCY")).trimmed().isEmpty())
        env.insert(QStringLiteral("PIPEWIRE_LATENCY"), QStringLiteral("1024/48000"));
    if (env.value(QStringLiteral("MALLOC_ARENA_MAX")).trimmed().isEmpty())
        env.insert(QStringLiteral("MALLOC_ARENA_MAX"), QStringLiteral("2"));
    const QString schedSo = QStringLiteral("/usr/local/lib/libduo_sched.so");
    if (env.value(QStringLiteral("DUO_PORT_SCHED")) != QLatin1String("0") && QFileInfo::exists(schedSo)) {
        const QString curPreload = env.value(QStringLiteral("LD_PRELOAD")).trimmed();
        const QStringList parts = curPreload.split(QLatin1Char(':'), Qt::SkipEmptyParts);
        if (!parts.contains(schedSo))
            env.insert(QStringLiteral("LD_PRELOAD"),
                       curPreload.isEmpty() ? schedSo : (schedSo + QLatin1Char(':') + curPreload));
    }

    // Graphics backend: Native Adreno 610 GLES 3.2 (default), GLES 2.0 compat, or Vulkan fallback
    const QString backend = settings.graphicsBackend.trimmed().toLower();
    const QString shaderCache = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoretroid")) +
                                QStringLiteral("/mesa_shaders/ports");
    QDir().mkpath(shaderCache);
    env.insert(QStringLiteral("MESA_SHADER_CACHE_DIR"), shaderCache);

    if (backend == QLatin1String("gles20")) {
        env.insert(QStringLiteral("MESA_GLES_VERSION_OVERRIDE"), QStringLiteral("2.0"));
        plan.resolvedBackendLabel = QStringLiteral("GLES 2.0");
    } else if (backend == QLatin1String("vulkan")) {
        // Turnip Vulkan 1.4 ICD for future DXVK-Native ports; nfsu2.aarch64 is a GLES binary -> clean GLES 3.2 fallback
        env.remove(QStringLiteral("MESA_GLES_VERSION_OVERRIDE"));
        env.insert(QStringLiteral("VK_ICD_FILENAMES"), QStringLiteral("/usr/share/vulkan/icd.d/10_freedreno_a610.json"));
        env.insert(QStringLiteral("TU_DEBUG"), QStringLiteral("noconform"));
        env.insert(QStringLiteral("MESA_GLTHREAD"), QStringLiteral("true"));
        env.insert(QStringLiteral("mesa_glthread"), QStringLiteral("true"));
        plan.resolvedBackendLabel = QStringLiteral("GLES 3.2");
        plan.statusNote = QStringLiteral("GLES 3.2 active — Vulkan reserved for DXVK-Native ports");
    } else {
        // Default: native OpenGL ES 3.2 on Adreno 610 (explicitly remove any 2.0 override!)
        env.remove(QStringLiteral("MESA_GLES_VERSION_OVERRIDE"));
        env.insert(QStringLiteral("MESA_GLTHREAD"), QStringLiteral("true"));
        env.insert(QStringLiteral("mesa_glthread"), QStringLiteral("true"));
        plan.resolvedBackendLabel = QStringLiteral("GLES 3.2");
    }

    // Resolution Scaler (25%..100%)
    const int scalePct = std::clamp(settings.renderScalePercent, 25, 100);
    env.insert(QStringLiteral("NFSU2_RENDER_SCALE"), QString::number(static_cast<double>(scalePct) / 100.0, 'f', 2));

    // Widescreen & HUD fix:
    // Note: ThirteenAG's bundled WidescreenFix.dat targets EU v1.2 HUD offsets and shifts v1.0 HUD elements
    // vertically off-screen on 16:9 Wayland panels. For v1.0, keep full-bleed 16:9 (NFSU2_ASPECT=auto) with
    // NFSU2_WIDESCREEN=0 so speedometer, minimap, and dialogs remain 100% unclipped!
    if (settings.widescreen) {
        env.insert(QStringLiteral("NFSU2_ASPECT"), QStringLiteral("auto"));
        if (match.edition == QLatin1String("v1.0")) {
            env.insert(QStringLiteral("NFSU2_WIDESCREEN"), QStringLiteral("0"));
            env.remove(QStringLiteral("NFSU2_WIDESCREEN_DAT"));
        } else {
            env.remove(QStringLiteral("NFSU2_WIDESCREEN"));
            if (!match.widescreenDatPath.isEmpty())
                env.insert(QStringLiteral("NFSU2_WIDESCREEN_DAT"), match.widescreenDatPath);
        }
    } else {
        env.insert(QStringLiteral("NFSU2_ASPECT"), QStringLiteral("4:3"));
        env.insert(QStringLiteral("NFSU2_WIDESCREEN"), QStringLiteral("0"));
        env.remove(QStringLiteral("NFSU2_WIDESCREEN_DAT"));
    }

    // Registry quality preset & draw distance
    env.insert(QStringLiteral("NFSU2_REGISTRY"), buildNfsu2RegistryString(settings));
    if (settings.drawDistanceMeters > 0)
        env.insert(QStringLiteral("NFSU2_DRAW_DIST"), QString::number(std::clamp(settings.drawDistanceMeters, 100, 400)));
    else
        env.remove(QStringLiteral("NFSU2_DRAW_DIST"));

    // On-screen FPS overlay
    if (settings.showOnScreenFps)
        env.insert(QStringLiteral("NFSU2_SHOW_FPS"), QStringLiteral("1"));
    else
        env.remove(QStringLiteral("NFSU2_SHOW_FPS"));

    // Optional Nintendo face button layout override
    if (settings.nintendoFaceLayout)
        env.insert(QStringLiteral("NFSU2_FORCE_PAD_MAPPING"), QStringLiteral("nintendo"));
    else
        env.remove(QStringLiteral("NFSU2_FORCE_PAD_MAPPING"));

    // Edition-specific extra env (e.g., v1.2 NFSU2_PARALLEL_THREADS=7263c7)
    for (const QString &kv : match.extraEnv) {
        const int eq = kv.indexOf(QLatin1Char('='));
        if (eq > 0)
            env.insert(kv.left(eq), kv.mid(eq + 1));
    }

    // CLI arguments: --cap30 / --cap60, --lang=<Language>, <gamedataDir>
    const int cap = (settings.fpsCap <= 30) ? 30 : 60;
    const QString lang = settings.language.trimmed().isEmpty() ? QStringLiteral("English") : settings.language.trimmed();
    QStringList innerArgs;
    innerArgs << QStringLiteral("--cap%1").arg(cap)
              << QStringLiteral("--lang=%1").arg(lang)
              << gdDir;

    // Wrap with Cortex-A73 big cluster pinning (taskset -c 4-7) & uclampset -m 640 when available
    QStringList cmd;
    if (!tasksetBin.isEmpty())
        cmd << tasksetBin << QStringLiteral("-c") << QStringLiteral("4-7");
    if (!uclampsetBin.isEmpty())
        cmd << uclampsetBin << QStringLiteral("-m") << QStringLiteral("640");
    cmd << match.runtimeBinaryPath;
    cmd << innerArgs;

    plan.program = cmd.first();
    plan.args = cmd.mid(1);
    plan.env = env;
    plan.ok = true;
    return plan;
}

// ---------------------------------------------------------------------------
// Live [NFSU2 PERF] / [NFSU2 GPU] / [NFSU2 HITCH] Telemetry Parser
// ---------------------------------------------------------------------------

Nfsu2TelemetrySample PortManager::parseNfsu2TelemetryLine(const QString &line) {
    Nfsu2TelemetrySample s;
    const QString t = line.trimmed();
    if (t.isEmpty())
        return s;

    if (t.contains(QLatin1String("[NFSU2 PERF]"))) {
        static const QRegularExpression perfRe(
            QStringLiteral("CPU\\s+([0-9]+(?:\\.[0-9]+)?)\\s+ms/frame,\\s*wall\\s+([0-9]+(?:\\.[0-9]+)?)\\s+ms/frame\\s*\\(([0-9]+(?:\\.[0-9]+)?)\\s*fps\\),\\s*([0-9]+)\\s*draws/frame(?:,\\s*([0-9]+(?:\\.[0-9]+)?)\\s*ms/frame)?"));
        const QRegularExpressionMatch m = perfRe.match(t);
        if (m.hasMatch()) {
            s.valid = true;
            s.hasPerf = true;
            s.cpuMs = m.captured(1).toDouble();
            s.wallMs = m.captured(2).toDouble();
            s.fps = m.captured(3).toDouble();
            s.draws = m.captured(4).toInt();
            if (!m.captured(5).isEmpty())
                s.glMs = m.captured(5).toDouble();
            return s;
        }
        // Fallback looser pattern for wall/fps
        static const QRegularExpression wallRe(
            QStringLiteral("wall\\s+([0-9]+(?:\\.[0-9]+)?)\\s+ms/frame\\s*\\(([0-9]+(?:\\.[0-9]+)?)\\s*fps\\)"));
        const QRegularExpressionMatch wm = wallRe.match(t);
        if (wm.hasMatch()) {
            s.valid = true;
            s.hasPerf = true;
            s.wallMs = wm.captured(1).toDouble();
            s.fps = wm.captured(2).toDouble();
            return s;
        }
    }

    if (t.contains(QLatin1String("[NFSU2 GPU]"))) {
        static const QRegularExpression gpuRe(QStringLiteral("(?:load|busiest engine)\\s+([0-9]+)%"));
        const QRegularExpressionMatch gm = gpuRe.match(t);
        if (gm.hasMatch()) {
            s.valid = true;
            s.hasGpu = true;
            s.gpuLoadPct = std::clamp(gm.captured(1).toInt(), 0, 100);
            return s;
        }
    }

    if (t.contains(QLatin1String("[NFSU2 HITCH]"))) {
        static const QRegularExpression hitchRe(
            QStringLiteral("frame=[0-9]+\\s+([0-9]+(?:\\.[0-9]+)?)\\s*ms.*?,\\s*([0-9]+)\\s*draws"));
        const QRegularExpressionMatch hm = hitchRe.match(t);
        if (hm.hasMatch()) {
            s.valid = true;
            s.hasHitch = true;
            s.wallMs = hm.captured(1).toDouble();
            s.fps = (s.wallMs > 0.1) ? (1000.0 / s.wallMs) : 0.0;
            s.draws = hm.captured(2).toInt();
            return s;
        }
    }

    return s;
}

// ---------------------------------------------------------------------------
// Memcard <-> AppData Bridge & Deterministic Save Bundle Sync
// ---------------------------------------------------------------------------

QString PortManager::portSaveZipPath(const RomEntry &rom) {
    const QString slug = resolvePortSlug(rom);
    const QString dir = RetroidLibrary::savesDir() + QStringLiteral("/ports");
    QDir().mkpath(dir);
    return QStringLiteral("%1/%2_memcard.zip").arg(dir, slug);
}

bool PortManager::syncMemcardBridge(const QString &gameDataDir, bool appDataToMemcard) {
    const QString appDataSaveDir = gameDataDir + QStringLiteral("/AppData/Local/NFS Underground 2");
    const QString memcardMirrorDir = gameDataDir + QStringLiteral("/memcard/profiles");
    QDir().mkpath(appDataSaveDir);
    QDir().mkpath(memcardMirrorDir);

    const QString srcRoot = appDataToMemcard ? appDataSaveDir : memcardMirrorDir;
    const QString dstRoot = appDataToMemcard ? memcardMirrorDir : appDataSaveDir;
    const QDir srcDir(srcRoot);
    if (!srcDir.exists())
        return false;

    bool copiedAny = false;
    QDirIterator it(srcRoot, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString rel = srcDir.relativeFilePath(fi.absoluteFilePath());
        if (rel.isEmpty() || rel.startsWith(QLatin1String("..")))
            continue;
        if (copyFileIfChanged(fi.absoluteFilePath(), dstRoot + QLatin1Char('/') + rel))
            copiedAny = true;
    }
    return copiedAny;
}

bool PortManager::packPortSaveBundle(const RomEntry &rom,
                                     QString *outZipPath,
                                     QString *errOut) {
    const QString portRoot = resolvePortRootDir(rom);
    const QString gdDir = resolvePortGameDataDir(portRoot);
    const QString zipPath = portSaveZipPath(rom);
    if (outZipPath)
        *outZipPath = zipPath;

    const QString appDataSaveDir = gdDir + QStringLiteral("/AppData/Local/NFS Underground 2");
    const QString memcardDir = gdDir + QStringLiteral("/memcard");

    // Keep AppData <-> memcard/profiles bridged cleanly
    if (QDir(appDataSaveDir).exists())
        syncMemcardBridge(gdDir, true);
    else if (QDir(memcardDir + QStringLiteral("/profiles")).exists())
        syncMemcardBridge(gdDir, false);

    QVector<ZipEntryInput> entries;
    QSet<QString> seenPaths;

    auto collectDir = [&](const QString &baseDir, const QString &zipPrefix, bool skipStockLocale) {
        const QDir bd(baseDir);
        if (!bd.exists())
            return;
        QDirIterator it(baseDir, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (skipStockLocale && isStockMemcardLocaleFile(fi.fileName()))
                continue;
            const QString rel = bd.relativeFilePath(fi.absoluteFilePath());
            if (rel.isEmpty() || rel.startsWith(QLatin1String("..")))
                continue;
            // Skip duplicate profiles/ mirror inside memcard/ since AppData/Local/NFS Underground 2/ is canonical
            if (skipStockLocale && (rel == QLatin1String("profiles") || rel.startsWith(QLatin1String("profiles/"))))
                continue;
            const QString zipRel = zipPrefix + QLatin1Char('/') + rel;
            if (seenPaths.contains(zipRel))
                continue;
            QFile f(fi.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly))
                continue;
            seenPaths.insert(zipRel);
            entries.append({zipRel, f.readAll()});
        }
    };

    collectDir(appDataSaveDir, QStringLiteral("AppData/Local/NFS Underground 2"), false);
    collectDir(memcardDir, QStringLiteral("memcard"), true);

    if (entries.isEmpty()) {
        // No user career save exists yet; do not create an empty zip unless one already exists
        if (errOut) *errOut = QStringLiteral("No user save files present");
        return false;
    }

    return writeDeterministicZip(zipPath, entries, errOut);
}

bool PortManager::unpackPortSaveBundle(const QString &zipPath,
                                       const RomEntry &rom,
                                       QString *errOut) {
    if (zipPath.isEmpty() || !QFileInfo::exists(zipPath)) {
        if (errOut) *errOut = QStringLiteral("Save bundle ZIP not found");
        return false;
    }

    const QString portRoot = resolvePortRootDir(rom);
    const QString gdDir = resolvePortGameDataDir(portRoot);
    QDir().mkpath(gdDir);

    // Atomic backup of existing local save bundle BEFORE overwriting!
    QString existingZip;
    if (packPortSaveBundle(rom, &existingZip) && QFileInfo::exists(existingZip))
        RommSyncManager::backupLocalFile(existingZip, QStringLiteral("ports"));

    QStringList extracted;
    if (!extractZipSafe(zipPath, gdDir, &extracted, errOut))
        return false;

    // Keep AppData <-> memcard/profiles synchronized after unpack
    syncMemcardBridge(gdDir, true);
    return true;
}

} // namespace duoretroid
