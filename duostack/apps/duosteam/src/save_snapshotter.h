#pragma once

#include "steam_models.h"

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace duosteam {

// Content-addressed atomic zstd-1 save snapshotter (P9B).
// Decouples precious prefix save trees (GSE Saves, My Games, AppData/Roaming, LocalLow,
// Saved Games) from disposable Wine prefixes under DuoPaths::gamesSavesDir()/duosteam/<gameId>/.
class SaveSnapshotter {
public:
    // Directory holding snapshots + JSON sidecars for a game.
    static QString snapshotsDirForGame(const QString &gameId);

    // Discovers existing non-empty save subdirectories relative to prefixDir.
    static QStringList discoverRelativeSaveRoots(const QString &prefixDir, quint32 appId = 0);

    // Deterministic SHA-256 content hash over all discovered save files (for dedup).
    static QString computeSaveTreeHash(const QString &prefixDir,
                                       const QStringList &relativeRoots,
                                       qint64 *outRawBytes = nullptr,
                                       int *outFileCount = nullptr);

    // Creates an atomic `zstd -1` tar snapshot if save files exist and changed since the last snapshot.
    // If unchanged or empty, sets *dedupSkipped = true and returns existing latest meta (or empty).
    static SaveSnapshotMeta createSnapshot(const QString &gameId,
                                           quint32 appId,
                                           const QString &prefixDir,
                                           const QString &reason = QStringLiteral("manual"),
                                           int maxKeep = 5,
                                           QString *errorOut = nullptr,
                                           bool *dedupSkipped = nullptr);

    // Non-blocking worker-thread snapshot creation; callback invoked on caller's thread if receiver alive.
    static void createSnapshotAsync(const QString &gameId,
                                    quint32 appId,
                                    const QString &prefixDir,
                                    const QString &reason,
                                    int maxKeep,
                                    std::function<void(const SaveSnapshotMeta &, bool dedupSkipped, const QString &error)> done);

    // Multi-runtime cloud safety backup (Wine + JVM + Godot 3 + NW.js):
    // Archives exact copies of all existing local files + `_duosteam_cloud_manifest.json`
    // into an atomic `.tar.zst` (`zstd -1`) snapshot under snapshotsDirForGame(gameId).
    static SaveSnapshotMeta createCloudBackupSnapshot(
        const QString &gameId,
        quint32 appId,
        const QVector<QPair<QString, QString>> &logicalAndLocalPaths,
        const QString &reason = QStringLiteral("pre-cloud-download"),
        int maxKeep = 5,
        QString *errorOut = nullptr,
        bool *dedupSkipped = nullptr);

    // Lists all snapshots for a game, sorted newest-first.
    static QVector<SaveSnapshotMeta> listSnapshots(const QString &gameId);

    // Atomically restores a snapshot archive: if it contains `_duosteam_cloud_manifest.json`,
    // restores each file atomically to its recorded absolute path; otherwise restores into prefixDir.
    static bool restoreSnapshot(const SaveSnapshotMeta &meta,
                                const QString &prefixDir,
                                QString *errorOut = nullptr);

    // Prunes oldest snapshots beyond keepLatest. Returns number removed.
    static int pruneSnapshots(const QString &gameId, int keepLatest);
};

} // namespace duosteam
