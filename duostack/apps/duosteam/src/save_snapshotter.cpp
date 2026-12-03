#include "save_snapshotter.h"
#include "duo_paths.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>

#include <algorithm>

#if defined(__linux__)
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace duosteam {

namespace {

QString sanitizeSnapshotKey(const QString &id) {
    QString out;
    out.reserve(id.size());
    for (const QChar c : id) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("default") : out;
}

bool dirHasAnyFile(const QString &path) {
    QDirIterator it(path, QDir::Files, QDirIterator::Subdirectories);
    return it.hasNext();
}

bool isWineNoiseSubdir(const QString &name) {
    const QString low = name.toLower();
    static const QSet<QString> kNoise = {
        QStringLiteral("microsoft"),
        QStringLiteral("wine"),
        QStringLiteral("identities"),
        QStringLiteral("temp"),
        QStringLiteral("cache"),
        QStringLiteral("internet explorer"),
        QStringLiteral("windows"),
    };
    return kNoise.contains(low);
}

QString resolveTarCommand() {
    const QString bin = QStandardPaths::findExecutable(QStringLiteral("tar"));
    return bin.isEmpty() ? QStringLiteral("/usr/bin/tar") : bin;
}

QString resolveZstdCommand() {
    const QString bin = QStandardPaths::findExecutable(QStringLiteral("zstd"));
    return bin.isEmpty() ? QStringLiteral("/usr/bin/zstd") : bin;
}

constexpr const char *kCloudManifestFileName = "_duosteam_cloud_manifest.json";

void setFileMtimeSecs(const QString &path, qint64 mtimeSecs) {
#if defined(__linux__)
    if (mtimeSecs <= 0)
        return;
    struct timespec ts[2];
    ts[0].tv_sec = static_cast<time_t>(mtimeSecs);
    ts[0].tv_nsec = 0;
    ts[1].tv_sec = static_cast<time_t>(mtimeSecs);
    ts[1].tv_nsec = 0;
    const QByteArray native = QFile::encodeName(path);
    ::utimensat(AT_FDCWD, native.constData(), ts, 0);
#else
    Q_UNUSED(path);
    Q_UNUSED(mtimeSecs);
#endif
}

bool archiveContainsCloudManifest(const QString &tarBin, const QString &zstdBin, const QString &archivePath) {
    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(tarBin, {
        QStringLiteral("--use-compress-program=%1 -d -q").arg(zstdBin),
        QStringLiteral("-tf"),
        archivePath,
    });
    if (!proc.waitForFinished(30000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return false;
    const QList<QByteArray> lines = proc.readAllStandardOutput().split('\n');
    for (const QByteArray &rawLine : lines) {
        QString line = QString::fromUtf8(rawLine).trimmed();
        while (line.startsWith(QLatin1String("./")))
            line.remove(0, 2);
        if (line == QLatin1String(kCloudManifestFileName))
            return true;
    }
    return false;
}

} // namespace

QString SaveSnapshotter::snapshotsDirForGame(const QString &gameId) {
    return duoshared::DuoPaths::gamesSavesDir() + QStringLiteral("/duosteam/") + sanitizeSnapshotKey(gameId);
}

QStringList SaveSnapshotter::discoverRelativeSaveRoots(const QString &prefixDir, quint32 appId) {
    QStringList relRoots;
    if (prefixDir.trimmed().isEmpty())
        return relRoots;

    const QDir prefix(prefixDir);
    const QDir usersDir(prefix.filePath(QStringLiteral("drive_c/users")));
    if (!usersDir.exists())
        return relRoots;

    QSet<QString> seen;
    auto addIfNonEmpty = [&](const QString &relPath) {
        const QString clean = QDir::cleanPath(relPath);
        if (seen.contains(clean))
            return;
        const QString full = prefix.filePath(clean);
        if (QFileInfo::exists(full) && dirHasAnyFile(full)) {
            seen.insert(clean);
            relRoots.append(clean);
        }
    };

    const QFileInfoList users = usersDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &u : users) {
        const QString userRel = QStringLiteral("drive_c/users/") + u.fileName();

        // 1. Goldberg gbe_fork emulated Steam Cloud saves (highest priority)
        if (appId > 0) {
            const QString appGse = userRel + QStringLiteral("/AppData/Roaming/GSE Saves/%1").arg(appId);
            if (QDir(prefix.filePath(appGse)).exists())
                addIfNonEmpty(appGse);
            else
                addIfNonEmpty(userRel + QStringLiteral("/AppData/Roaming/GSE Saves"));
        } else {
            addIfNonEmpty(userRel + QStringLiteral("/AppData/Roaming/GSE Saves"));
        }

        // 2. Documents/My Games & Saved Games
        addIfNonEmpty(userRel + QStringLiteral("/Documents/My Games"));
        addIfNonEmpty(userRel + QStringLiteral("/Saved Games"));

        // 3. AppData/LocalLow (Unity & many indie games)
        addIfNonEmpty(userRel + QStringLiteral("/AppData/LocalLow"));

        // 4. AppData/Roaming non-system game folders (e.g. StardewValley, Terraria, Celeste, etc.)
        const QDir roaming(prefix.filePath(userRel + QStringLiteral("/AppData/Roaming")));
        if (roaming.exists()) {
            const QFileInfoList subdirs = roaming.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QFileInfo &sd : subdirs) {
                if (sd.fileName().compare(QLatin1String("GSE Saves"), Qt::CaseInsensitive) == 0)
                    continue;
                if (isWineNoiseSubdir(sd.fileName()))
                    continue;
                addIfNonEmpty(userRel + QStringLiteral("/AppData/Roaming/") + sd.fileName());
            }
        }
    }

    relRoots.sort();
    return relRoots;
}

QString SaveSnapshotter::computeSaveTreeHash(const QString &prefixDir,
                                             const QStringList &relativeRoots,
                                             qint64 *outRawBytes,
                                             int *outFileCount) {
    if (outRawBytes)
        *outRawBytes = 0;
    if (outFileCount)
        *outFileCount = 0;
    if (relativeRoots.isEmpty())
        return {};

    const QDir prefix(prefixDir);
    QStringList allRelFiles;
    for (const QString &root : relativeRoots) {
        const QString absRoot = prefix.filePath(root);
        QDirIterator it(absRoot, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString absFile = it.next();
            allRelFiles.append(prefix.relativeFilePath(absFile));
        }
    }
    allRelFiles.sort();

    if (allRelFiles.isEmpty())
        return {};

    QCryptographicHash hasher(QCryptographicHash::Sha256);
    qint64 totalBytes = 0;
    QByteArray buf(65536, Qt::Uninitialized);

    for (const QString &relFile : allRelFiles) {
        const QString absFile = prefix.filePath(relFile);
        QFile f(absFile);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        hasher.addData(relFile.toUtf8());
        hasher.addData(QByteArrayView("\0", 1));
        const QByteArray szHdr = QByteArray::number(f.size());
        hasher.addData(szHdr);
        hasher.addData(QByteArrayView("\0", 1));
        while (!f.atEnd()) {
            const qint64 n = f.read(buf.data(), buf.size());
            if (n <= 0)
                break;
            hasher.addData(QByteArrayView(buf.constData(), n));
            totalBytes += n;
        }
    }

    if (outRawBytes)
        *outRawBytes = totalBytes;
    if (outFileCount)
        *outFileCount = static_cast<int>(allRelFiles.size());
    return QString::fromLatin1(hasher.result().toHex());
}

SaveSnapshotMeta SaveSnapshotter::createSnapshot(const QString &gameId,
                                                 quint32 appId,
                                                 const QString &prefixDir,
                                                 const QString &reason,
                                                 int maxKeep,
                                                 QString *errorOut,
                                                 bool *dedupSkipped) {
    if (dedupSkipped)
        *dedupSkipped = false;
    if (errorOut)
        errorOut->clear();

    if (gameId.trimmed().isEmpty() || prefixDir.trimmed().isEmpty() || !QDir(prefixDir).exists()) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid gameId or prefix directory");
        return {};
    }

    const QStringList relRoots = discoverRelativeSaveRoots(prefixDir, appId);
    if (relRoots.isEmpty()) {
        if (dedupSkipped)
            *dedupSkipped = true;
        return {};
    }

    qint64 rawBytes = 0;
    int fileCount = 0;
    const QString sha = computeSaveTreeHash(prefixDir, relRoots, &rawBytes, &fileCount);
    if (sha.isEmpty() || fileCount == 0) {
        if (dedupSkipped)
            *dedupSkipped = true;
        return {};
    }

    // Content-addressed deduplication: skip creating duplicate archive if newest snapshot matches SHA-256.
    const QVector<SaveSnapshotMeta> existing = listSnapshots(gameId);
    if (!existing.isEmpty() && existing.first().sha256 == sha && QFileInfo::exists(existing.first().archivePath)) {
        if (dedupSkipped)
            *dedupSkipped = true;
        return existing.first();
    }

    const QString outDir = snapshotsDirForGame(gameId);
    if (!QDir().mkpath(outDir)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create snapshot directory: %1").arg(outDir);
        return {};
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const QString snapId = QStringLiteral("%1_%2").arg(nowMs).arg(sha.left(10));
    const QString finalArchive = outDir + QLatin1Char('/') + snapId + QStringLiteral(".tar.zst");
    const QString tmpArchive = finalArchive + QStringLiteral(".tmp");
    const QString metaPath = outDir + QLatin1Char('/') + snapId + QStringLiteral(".json");

    const QString tarBin = resolveTarCommand();
    const QString zstdBin = resolveZstdCommand();
    if (!QFileInfo::exists(tarBin) || !QFileInfo::exists(zstdBin)) {
        if (errorOut)
            *errorOut = QStringLiteral("tar or zstd not available on system");
        return {};
    }

    // Single-threaded zstd -1 is empirically fastest on SM6125 (291 ms vs 392 ms for zstd -T4 -3, 6.49x ratio).
    QStringList args;
    args << QStringLiteral("--use-compress-program=%1 -1 -q").arg(zstdBin)
         << QStringLiteral("-C") << prefixDir
         << QStringLiteral("-cf") << tmpArchive
         << QStringLiteral("--");
    args.append(relRoots);

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(tarBin, args);
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        QFile::remove(tmpArchive);
        if (errorOut) {
            *errorOut = QStringLiteral("Snapshot archive failed (code %1): %2")
                            .arg(proc.exitCode(), 0, 10)
                            .arg(QString::fromUtf8(proc.readAllStandardOutput()).trimmed());
        }
        return {};
    }

    QFile::remove(finalArchive);
    if (!QFile::rename(tmpArchive, finalArchive)) {
        QFile::remove(tmpArchive);
        if (errorOut)
            *errorOut = QStringLiteral("Failed to commit snapshot archive");
        return {};
    }

    SaveSnapshotMeta meta;
    meta.snapshotId = snapId;
    meta.gameId = gameId;
    meta.appId = appId;
    meta.archivePath = finalArchive;
    meta.createdEpochMs = nowMs;
    meta.sizeBytes = QFileInfo(finalArchive).size();
    meta.rawBytes = rawBytes;
    meta.sha256 = sha;
    meta.reason = reason.trimmed().isEmpty() ? QStringLiteral("manual") : reason.trimmed();

    QSaveFile sf(metaPath);
    if (sf.open(QIODevice::WriteOnly)) {
        sf.write(QJsonDocument(meta.toJson()).toJson(QJsonDocument::Compact));
        sf.commit();
    }

    if (maxKeep > 0)
        pruneSnapshots(gameId, maxKeep);

    return meta;
}

void SaveSnapshotter::createSnapshotAsync(
    const QString &gameId,
    quint32 appId,
    const QString &prefixDir,
    const QString &reason,
    int maxKeep,
    std::function<void(const SaveSnapshotMeta &, bool dedupSkipped, const QString &error)> done) {
    QThreadPool::globalInstance()->start([gameId, appId, prefixDir, reason, maxKeep, done = std::move(done)]() {
        QString err;
        bool skipped = false;
        const SaveSnapshotMeta meta = createSnapshot(gameId, appId, prefixDir, reason, maxKeep, &err, &skipped);
        if (done)
            done(meta, skipped, err);
    });
}

SaveSnapshotMeta SaveSnapshotter::createCloudBackupSnapshot(
    const QString &gameId,
    quint32 appId,
    const QVector<QPair<QString, QString>> &logicalAndLocalPaths,
    const QString &reason,
    int maxKeep,
    QString *errorOut,
    bool *dedupSkipped) {
    if (dedupSkipped)
        *dedupSkipped = false;
    if (errorOut)
        errorOut->clear();

    if (gameId.trimmed().isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid gameId for cloud backup snapshot");
        return {};
    }

    struct StagedEntry {
        QString logicalPath;
        QString localPath;
        qint64 sizeBytes = 0;
        qint64 mtimeSecs = 0;
    };

    QVector<StagedEntry> validFiles;
    QSet<QString> seenLocal;
    for (const auto &pair : logicalAndLocalPaths) {
        const QString absPath = QDir::cleanPath(pair.second.trimmed());
        if (absPath.isEmpty() || seenLocal.contains(absPath))
            continue;
        const QFileInfo fi(absPath);
        if (!fi.exists() || !fi.isFile())
            continue;
        seenLocal.insert(absPath);
        StagedEntry e;
        e.logicalPath = pair.first.trimmed();
        e.localPath = absPath;
        e.sizeBytes = fi.size();
        e.mtimeSecs = fi.lastModified().toSecsSinceEpoch();
        validFiles.append(std::move(e));
    }

    if (validFiles.isEmpty()) {
        if (dedupSkipped)
            *dedupSkipped = true;
        return {};
    }

    std::sort(validFiles.begin(), validFiles.end(), [](const StagedEntry &a, const StagedEntry &b) {
        if (a.logicalPath != b.logicalPath)
            return a.logicalPath < b.logicalPath;
        return a.localPath < b.localPath;
    });

    // Compute content-addressed SHA-256 across all staged files.
    QCryptographicHash hasher(QCryptographicHash::Sha256);
    hasher.addData(QByteArrayView("duosteam-cloud-backup-v1\0", 25));
    qint64 rawBytes = 0;
    QByteArray copyBuf(65536, Qt::Uninitialized);
    for (const StagedEntry &e : validFiles) {
        QFile f(e.localPath);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to read save file for backup: %1").arg(e.localPath);
            return {};
        }
        hasher.addData(e.logicalPath.toUtf8());
        hasher.addData(QByteArrayView("\0", 1));
        hasher.addData(e.localPath.toUtf8());
        hasher.addData(QByteArrayView("\0", 1));
        hasher.addData(QByteArray::number(f.size()));
        hasher.addData(QByteArrayView("\0", 1));
        while (!f.atEnd()) {
            const qint64 n = f.read(copyBuf.data(), copyBuf.size());
            if (n <= 0)
                break;
            hasher.addData(QByteArrayView(copyBuf.constData(), n));
            rawBytes += n;
        }
    }
    const QString sha = QString::fromLatin1(hasher.result().toHex());

    // Content-addressed dedup if newest snapshot already captures identical bytes.
    const QVector<SaveSnapshotMeta> existing = listSnapshots(gameId);
    if (!existing.isEmpty() && existing.first().sha256 == sha && QFileInfo::exists(existing.first().archivePath)) {
        if (dedupSkipped)
            *dedupSkipped = true;
        return existing.first();
    }

    const QString tarBin = resolveTarCommand();
    const QString zstdBin = resolveZstdCommand();
    if (!QFileInfo::exists(tarBin) || !QFileInfo::exists(zstdBin)) {
        if (errorOut)
            *errorOut = QStringLiteral("tar or zstd not available on system");
        return {};
    }

    const QString outDir = snapshotsDirForGame(gameId);
    if (!QDir().mkpath(outDir)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create snapshot directory: %1").arg(outDir);
        return {};
    }

    QTemporaryDir stageTmp;
    if (!stageTmp.isValid()) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create temporary staging directory");
        return {};
    }

    const QString stageRoot = stageTmp.path();
    if (!QDir().mkpath(stageRoot + QStringLiteral("/files"))) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to create staging files subdirectory");
        return {};
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    QJsonArray entriesArr;
    for (int i = 0; i < validFiles.size(); ++i) {
        const StagedEntry &e = validFiles.at(i);
        const QString archiveRel = QStringLiteral("files/%1.bin").arg(i, 6, 10, QLatin1Char('0'));
        const QString stagedPath = stageRoot + QLatin1Char('/') + archiveRel;
        if (!QFile::copy(e.localPath, stagedPath)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to stage save file for backup: %1").arg(e.localPath);
            return {};
        }
        QJsonObject eo;
        eo.insert(QStringLiteral("archiveRel"), archiveRel);
        eo.insert(QStringLiteral("logicalPath"), e.logicalPath);
        eo.insert(QStringLiteral("localPath"), e.localPath);
        eo.insert(QStringLiteral("sizeBytes"), e.sizeBytes);
        eo.insert(QStringLiteral("mtimeSecs"), e.mtimeSecs);
        entriesArr.append(eo);
    }

    QJsonObject manifestObj;
    manifestObj.insert(QStringLiteral("format"), QStringLiteral("duosteam-cloud-backup-v1"));
    manifestObj.insert(QStringLiteral("gameId"), gameId);
    manifestObj.insert(QStringLiteral("appId"), static_cast<qint64>(appId));
    manifestObj.insert(QStringLiteral("createdEpochMs"), nowMs);
    manifestObj.insert(QStringLiteral("reason"), reason.trimmed().isEmpty() ? QStringLiteral("pre-cloud-download") : reason.trimmed());
    manifestObj.insert(QStringLiteral("entries"), entriesArr);

    {
        QFile mf(stageRoot + QLatin1Char('/') + QLatin1String(kCloudManifestFileName));
        if (!mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to write cloud backup manifest");
            return {};
        }
        mf.write(QJsonDocument(manifestObj).toJson(QJsonDocument::Compact));
        mf.close();
    }

    const QString snapId = QStringLiteral("%1_%2").arg(nowMs).arg(sha.left(10));
    const QString finalArchive = outDir + QLatin1Char('/') + snapId + QStringLiteral(".tar.zst");
    const QString tmpArchive = finalArchive + QStringLiteral(".tmp");
    const QString metaPath = outDir + QLatin1Char('/') + snapId + QStringLiteral(".json");

    QStringList args;
    args << QStringLiteral("--use-compress-program=%1 -1 -q").arg(zstdBin)
         << QStringLiteral("-C") << stageRoot
         << QStringLiteral("-cf") << tmpArchive
         << QStringLiteral("--")
         << QLatin1String(kCloudManifestFileName)
         << QStringLiteral("files");

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(tarBin, args);
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        QFile::remove(tmpArchive);
        if (errorOut) {
            *errorOut = QStringLiteral("Cloud backup archive failed (code %1): %2")
                            .arg(proc.exitCode(), 0, 10)
                            .arg(QString::fromUtf8(proc.readAllStandardOutput()).trimmed());
        }
        return {};
    }

    QFile::remove(finalArchive);
    if (!QFile::rename(tmpArchive, finalArchive)) {
        QFile::remove(tmpArchive);
        if (errorOut)
            *errorOut = QStringLiteral("Failed to commit cloud backup archive");
        return {};
    }

    SaveSnapshotMeta meta;
    meta.snapshotId = snapId;
    meta.gameId = gameId;
    meta.appId = appId;
    meta.archivePath = finalArchive;
    meta.createdEpochMs = nowMs;
    meta.sizeBytes = QFileInfo(finalArchive).size();
    meta.rawBytes = rawBytes;
    meta.sha256 = sha;
    meta.reason = reason.trimmed().isEmpty() ? QStringLiteral("pre-cloud-download") : reason.trimmed();

    QSaveFile sf(metaPath);
    if (sf.open(QIODevice::WriteOnly)) {
        sf.write(QJsonDocument(meta.toJson()).toJson(QJsonDocument::Compact));
        sf.commit();
    }

    if (maxKeep > 0)
        pruneSnapshots(gameId, maxKeep);

    return meta;
}

QVector<SaveSnapshotMeta> SaveSnapshotter::listSnapshots(const QString &gameId) {
    QVector<SaveSnapshotMeta> list;
    const QDir dir(snapshotsDirForGame(gameId));
    if (!dir.exists())
        return list;

    const QFileInfoList metaFiles = dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files);
    list.reserve(metaFiles.size());
    for (const QFileInfo &fi : metaFiles) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject())
            continue;
        SaveSnapshotMeta m = SaveSnapshotMeta::fromJson(doc.object());
        if (m.archivePath.isEmpty())
            m.archivePath = dir.filePath(m.snapshotId + QStringLiteral(".tar.zst"));
        if (!QFileInfo::exists(m.archivePath))
            continue;
        list.append(m);
    }

    std::sort(list.begin(), list.end(), [](const SaveSnapshotMeta &a, const SaveSnapshotMeta &b) {
        return a.createdEpochMs > b.createdEpochMs;
    });
    return list;
}

bool SaveSnapshotter::restoreSnapshot(const SaveSnapshotMeta &meta,
                                      const QString &prefixDir,
                                      QString *errorOut) {
    if (errorOut)
        errorOut->clear();
    if (meta.archivePath.isEmpty() || !QFileInfo::exists(meta.archivePath)) {
        if (errorOut)
            *errorOut = QStringLiteral("Snapshot archive not found");
        return false;
    }

    const QString tarBin = resolveTarCommand();
    const QString zstdBin = resolveZstdCommand();
    if (!QFileInfo::exists(tarBin) || !QFileInfo::exists(zstdBin)) {
        if (errorOut)
            *errorOut = QStringLiteral("tar or zstd not available on system");
        return false;
    }

    // Multi-runtime cloud manifest backup: extract to temp dir and restore each file atomically
    // back to its recorded original absolute path (works for Wine, JVM, Godot 3, and NW.js!).
    if (archiveContainsCloudManifest(tarBin, zstdBin, meta.archivePath)) {
        QTemporaryDir extractTmp;
        if (!extractTmp.isValid()) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to create temporary restore directory");
            return false;
        }

        QProcess proc;
        proc.setProcessChannelMode(QProcess::MergedChannels);
        proc.start(tarBin, {
            QStringLiteral("--use-compress-program=%1 -d -q").arg(zstdBin),
            QStringLiteral("-C"), extractTmp.path(),
            QStringLiteral("-xf"), meta.archivePath,
        });
        if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
            if (errorOut) {
                *errorOut = QStringLiteral("Cloud backup extract failed (code %1): %2")
                                .arg(proc.exitCode(), 0, 10)
                                .arg(QString::fromUtf8(proc.readAllStandardOutput()).trimmed());
            }
            return false;
        }

        QFile mf(extractTmp.path() + QLatin1Char('/') + QLatin1String(kCloudManifestFileName));
        if (!mf.open(QIODevice::ReadOnly)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to open cloud backup manifest");
            return false;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(mf.readAll());
        mf.close();
        if (!doc.isObject()) {
            if (errorOut)
                *errorOut = QStringLiteral("Invalid cloud backup manifest JSON");
            return false;
        }

        const QJsonArray entries = doc.object().value(QStringLiteral("entries")).toArray();
        const QString extractRootClean = QDir::cleanPath(extractTmp.path()) + QLatin1Char('/');
        for (const QJsonValue &v : entries) {
            const QJsonObject eo = v.toObject();
            const QString archiveRel = eo.value(QStringLiteral("archiveRel")).toString().trimmed();
            const QString localPath = QDir::cleanPath(eo.value(QStringLiteral("localPath")).toString().trimmed());
            const qint64 mtimeSecs = eo.value(QStringLiteral("mtimeSecs")).toVariant().toLongLong();

            if (archiveRel.isEmpty() || archiveRel.contains(QLatin1String("..")) ||
                localPath.isEmpty() || !QDir::isAbsolutePath(localPath)) {
                if (errorOut)
                    *errorOut = QStringLiteral("Unsafe manifest entry in cloud backup");
                return false;
            }

            const QString srcFile = QDir::cleanPath(extractTmp.path() + QLatin1Char('/') + archiveRel);
            if (!srcFile.startsWith(extractRootClean) || !QFileInfo::exists(srcFile)) {
                if (errorOut)
                    *errorOut = QStringLiteral("Missing archived file: %1").arg(archiveRel);
                return false;
            }

            const QString parentDir = QFileInfo(localPath).absolutePath();
            if (!QDir().mkpath(parentDir)) {
                if (errorOut)
                    *errorOut = QStringLiteral("Failed to create restore directory: %1").arg(parentDir);
                return false;
            }

            QFile src(srcFile);
            if (!src.open(QIODevice::ReadOnly)) {
                if (errorOut)
                    *errorOut = QStringLiteral("Failed to read staged restore file: %1").arg(archiveRel);
                return false;
            }

            QSaveFile dst(localPath);
            if (!dst.open(QIODevice::WriteOnly)) {
                if (errorOut)
                    *errorOut = QStringLiteral("Failed to open destination for restore: %1").arg(localPath);
                return false;
            }
            QByteArray buf(65536, Qt::Uninitialized);
            while (!src.atEnd()) {
                const qint64 n = src.read(buf.data(), buf.size());
                if (n <= 0)
                    break;
                if (dst.write(buf.constData(), n) != n) {
                    dst.cancelWriting();
                    if (errorOut)
                        *errorOut = QStringLiteral("Failed while writing restored save: %1").arg(localPath);
                    return false;
                }
            }
            if (!dst.commit()) {
                if (errorOut)
                    *errorOut = QStringLiteral("Failed to commit restored save: %1").arg(localPath);
                return false;
            }
            setFileMtimeSecs(localPath, mtimeSecs);
        }
        return true;
    }

    // Legacy Wine prefix-relative archive restore (100% unchanged behavior).
    if (prefixDir.trimmed().isEmpty() || !QDir().mkpath(prefixDir)) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid target prefix directory");
        return false;
    }

    QStringList args;
    args << QStringLiteral("--use-compress-program=%1 -d -q").arg(zstdBin)
         << QStringLiteral("-C") << prefixDir
         << QStringLiteral("-xf") << meta.archivePath;

    QProcess proc;
    proc.setProcessChannelMode(QProcess::MergedChannels);
    proc.start(tarBin, args);
    if (!proc.waitForFinished(60000) || proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (errorOut) {
            *errorOut = QStringLiteral("Restore failed (code %1): %2")
                            .arg(proc.exitCode(), 0, 10)
                            .arg(QString::fromUtf8(proc.readAllStandardOutput()).trimmed());
        }
        return false;
    }
    return true;
}

int SaveSnapshotter::pruneSnapshots(const QString &gameId, int keepLatest) {
    if (keepLatest < 1)
        keepLatest = 1;
    const QVector<SaveSnapshotMeta> all = listSnapshots(gameId);
    if (all.size() <= keepLatest)
        return 0;

    int removed = 0;
    const QDir dir(snapshotsDirForGame(gameId));
    for (int i = keepLatest; i < all.size(); ++i) {
        QFile::remove(all.at(i).archivePath);
        QFile::remove(dir.filePath(all.at(i).snapshotId + QStringLiteral(".json")));
        ++removed;
    }
    return removed;
}

} // namespace duosteam
