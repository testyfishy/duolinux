#include "save_snapshotter.h"
#include "duo_paths.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>

#include <algorithm>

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
    if (prefixDir.trimmed().isEmpty() || !QDir().mkpath(prefixDir)) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid target prefix directory");
        return false;
    }

    const QString tarBin = resolveTarCommand();
    const QString zstdBin = resolveZstdCommand();
    if (!QFileInfo::exists(tarBin) || !QFileInfo::exists(zstdBin)) {
        if (errorOut)
            *errorOut = QStringLiteral("tar or zstd not available on system");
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
