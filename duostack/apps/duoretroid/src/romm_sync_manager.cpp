#include "romm_sync_manager.h"
#include "duo_paths.h"
#include "port_manager.h"
#include "retroid_library.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>

#include <algorithm>
#include <memory>

namespace duoretroid {

namespace {

QString serializePendingOp(const RommPendingSyncOp &op) {
    QJsonObject o;
    o.insert(QStringLiteral("opId"), op.opId);
    o.insert(QStringLiteral("kind"), op.kind);
    o.insert(QStringLiteral("romId"), op.romId);
    o.insert(QStringLiteral("systemId"), op.systemId);
    o.insert(QStringLiteral("localFilePath"), op.localFilePath);
    o.insert(QStringLiteral("screenshotPath"), op.screenshotPath);
    o.insert(QStringLiteral("emulator"), op.emulator);
    o.insert(QStringLiteral("slot"), op.slot);
    o.insert(QStringLiteral("contentHash"), op.contentHash);
    o.insert(QStringLiteral("sessionId"), op.sessionId);
    o.insert(QStringLiteral("saveId"), op.saveId);
    o.insert(QStringLiteral("createdEpochMs"), static_cast<double>(op.createdEpochMs));
    o.insert(QStringLiteral("attempts"), op.attempts);
    o.insert(QStringLiteral("lastError"), op.lastError);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

RommPendingSyncOp deserializePendingOp(const QString &jsonStr) {
    const QJsonObject o = QJsonDocument::fromJson(jsonStr.toUtf8()).object();
    RommPendingSyncOp op;
    op.opId = o.value(QStringLiteral("opId")).toString();
    op.kind = o.value(QStringLiteral("kind")).toString();
    op.romId = o.value(QStringLiteral("romId")).toInt();
    op.systemId = o.value(QStringLiteral("systemId")).toString();
    op.localFilePath = o.value(QStringLiteral("localFilePath")).toString();
    op.screenshotPath = o.value(QStringLiteral("screenshotPath")).toString();
    op.emulator = o.value(QStringLiteral("emulator")).toString();
    op.slot = o.value(QStringLiteral("slot")).toString(QStringLiteral("default"));
    op.contentHash = o.value(QStringLiteral("contentHash")).toString();
    op.sessionId = o.value(QStringLiteral("sessionId")).toString();
    op.saveId = o.value(QStringLiteral("saveId")).toInt();
    op.createdEpochMs = static_cast<qint64>(o.value(QStringLiteral("createdEpochMs")).toDouble());
    op.attempts = o.value(QStringLiteral("attempts")).toInt();
    op.lastError = o.value(QStringLiteral("lastError")).toString();
    return op;
}

qint64 parseIsoEpochMs(const QString &iso) {
    if (iso.trimmed().isEmpty())
        return 0;
    const QDateTime dt = QDateTime::fromString(iso.trimmed(), Qt::ISODate);
    return dt.isValid() ? dt.toMSecsSinceEpoch() : 0;
}

bool atomicCopyFile(const QString &srcPath, const QString &dstPath) {
    QFile in(srcPath);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    QDir().mkpath(QFileInfo(dstPath).absolutePath());
    QSaveFile out(dstPath);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = in.readAll();
    if (out.write(bytes) != bytes.size()) {
        out.cancelWriting();
        return false;
    }
    return out.commit();
}

} // namespace

RommSyncManager::RommSyncManager(RommClient *client,
                                 duoshared::DuoSqliteStore *store,
                                 QObject *parent)
    : QObject(parent),
      m_client(client),
      m_store(store),
      m_periodicTimer(new QTimer(this)),
      m_reconnectTimer(new QTimer(this)) {
    connect(m_periodicTimer, &QTimer::timeout, this, &RommSyncManager::runPeriodicSaveCheck);
    m_reconnectTimer->setInterval(30000);
    connect(m_reconnectTimer, &QTimer::timeout, this, &RommSyncManager::checkReconnectNow);

    if (m_client) {
        connect(m_client, &RommClient::onlineStateChanged, this, [this](bool online, const QString &) {
            setOffline(!online);
            if (online && !m_pendingOps.isEmpty())
                flushPendingQueue();
        });
    }
}

QString RommSyncManager::saveBackupsDir() {
    const QString d = duoshared::DuoPaths::xdgDataHome() + QStringLiteral("/duostack/duoretroid/save_backups");
    QDir().mkpath(d);
    return d;
}

QString RommSyncManager::backupLocalFile(const QString &localFilePath, const QString &systemId) {
    const QFileInfo fi(localFilePath);
    if (!fi.exists() || fi.size() <= 0)
        return {};
    const QString dir = saveBackupsDir() + QLatin1Char('/') + (systemId.isEmpty() ? QStringLiteral("common") : systemId);
    QDir().mkpath(dir);
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
    const QString dst = QStringLiteral("%1/%2.%3.bak").arg(dir, fi.fileName(), stamp);
    return atomicCopyFile(localFilePath, dst) ? dst : QString{};
}

QString RommSyncManager::locateLocalSaveFile(const RomEntry &rom) {
    if (rom.systemId == QLatin1String("ports")) {
        QString zipPath;
        PortManager::packPortSaveBundle(rom, &zipPath);
        return zipPath.isEmpty() ? PortManager::portSaveZipPath(rom) : zipPath;
    }
    const QString canonical = RetroidLibrary::saveRamPathForRom(rom);
    const QString sysDir = RetroidLibrary::savesDir() + QLatin1Char('/') + rom.systemId;
    const QString rawStem = QFileInfo(rom.fileName).completeBaseName();
    const QString canonStem = QFileInfo(canonical).completeBaseName();

    QStringList candidates;
    candidates.append(canonical);
    if (!rawStem.isEmpty()) {
        candidates.append(sysDir + QLatin1Char('/') + rawStem + QStringLiteral(".srm"));
        candidates.append(sysDir + QLatin1Char('/') + rawStem + QStringLiteral(".sav"));
    }
    if (!canonStem.isEmpty())
        candidates.append(sysDir + QLatin1Char('/') + canonStem + QStringLiteral(".sav"));

    // Also scan legacy RetroArch <CoreName>/ subdirectories so existing saves are NEVER missed!
    if (QDir(sysDir).exists()) {
        const QFileInfoList subdirs = QDir(sysDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QFileInfo &sd : subdirs) {
            const QString sp = sd.absoluteFilePath();
            if (!rawStem.isEmpty()) {
                candidates.append(sp + QLatin1Char('/') + rawStem + QStringLiteral(".srm"));
                candidates.append(sp + QLatin1Char('/') + rawStem + QStringLiteral(".sav"));
            }
            if (!canonStem.isEmpty()) {
                candidates.append(sp + QLatin1Char('/') + canonStem + QStringLiteral(".srm"));
                candidates.append(sp + QLatin1Char('/') + canonStem + QStringLiteral(".sav"));
            }
        }
    }

    QString bestPath;
    qint64 bestMtime = -1;
    for (const QString &cand : candidates) {
        const QFileInfo fi(cand);
        if (fi.exists() && fi.size() > 0) {
            const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
            if (mt > bestMtime) {
                bestMtime = mt;
                bestPath = fi.absoluteFilePath();
            }
        }
    }
    return bestPath.isEmpty() ? canonical : bestPath;
}

QVector<SaveSlotInfo> RommSyncManager::locateLocalStateSlots(const RomEntry &rom) {
    QVector<SaveSlotInfo> slots = RetroidLibrary::saveSlotsForRom(rom);
    const QString sysDir = RetroidLibrary::statesDir() + QLatin1Char('/') + rom.systemId;
    const QString rawStem = QFileInfo(rom.fileName).completeBaseName();
    if (rawStem.isEmpty() || !QDir(sysDir).exists())
        return slots;

    // Also discover RetroArch-named savestates (<rawStem>.state for slot 0, <rawStem>.state1..5 for slots 1..5),
    // including legacy RetroArch <CoreName>/ subdirectories if sort_savestates_enable was set!
    QStringList searchDirs = {sysDir};
    for (const QFileInfo &sd : QDir(sysDir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
        searchDirs.append(sd.absoluteFilePath());

    for (int i = 0; i < slots.size(); ++i) {
        const QString suffix = (i == 0) ? QStringLiteral(".state") : QStringLiteral(".state%1").arg(i);
        qint64 bestMtime = slots[i].exists ? slots[i].modifiedEpochMs : -1;
        for (const QString &dir : searchDirs) {
            const QString cand = dir + QLatin1Char('/') + rawStem + suffix;
            const QFileInfo fi(cand);
            if (fi.exists() && fi.size() > 0) {
                const qint64 mt = fi.lastModified().toMSecsSinceEpoch();
                if (mt > bestMtime) {
                    bestMtime = mt;
                    slots[i].exists = true;
                    slots[i].statePath = fi.absoluteFilePath();
                    slots[i].modifiedEpochMs = mt;
                    const QString pngCand = cand + QStringLiteral(".png");
                    if (QFileInfo::exists(pngCand))
                        slots[i].thumbPath = pngCand;
                }
            }
        }
    }
    return slots;
}

void RommSyncManager::setConfig(const RommConfig &cfg) {
    m_cfg = cfg;
    updateReconnectTimer();
}

void RommSyncManager::loadPersistedQueue() {
    m_pendingOps.clear();
    if (m_store && m_store->isOpen()) {
        const auto vals = m_store->listValuesByPrefix(QStringLiteral("sync_queue:"));
        for (auto it = vals.cbegin(); it != vals.cend(); ++it) {
            RommPendingSyncOp op = deserializePendingOp(it.value());
            if (!op.opId.isEmpty() && op.romId > 0)
                m_pendingOps.append(op);
        }
        std::sort(m_pendingOps.begin(), m_pendingOps.end(), [](const RommPendingSyncOp &a, const RommPendingSyncOp &b) {
            return a.createdEpochMs < b.createdEpochMs;
        });
    }
    Q_EMIT pendingQueueChanged(m_pendingOps.size());
    Q_EMIT offlineModeChanged(m_offline, m_pendingOps.size());
    updateReconnectTimer();
}

void RommSyncManager::setOffline(bool offline) {
    if (m_offline != offline) {
        m_offline = offline;
        Q_EMIT offlineModeChanged(m_offline, m_pendingOps.size());
        updateReconnectTimer();
    }
}

void RommSyncManager::updateReconnectTimer() {
    const bool needPoll = m_cfg.enabled && m_client && m_client->isConfigured() &&
                          (m_offline || !m_pendingOps.isEmpty());
    if (needPoll && !m_reconnectTimer->isActive())
        m_reconnectTimer->start();
    else if (!needPoll && m_reconnectTimer->isActive())
        m_reconnectTimer->stop();
}

void RommSyncManager::persistPendingOp(const RommPendingSyncOp &op) {
    if (m_store && m_store->isOpen() && !op.opId.isEmpty())
        m_store->setValue(QStringLiteral("sync_queue:") + op.opId, serializePendingOp(op));
}

void RommSyncManager::enqueuePendingOp(const RommPendingSyncOp &op) {
    // Deduplicate identical (kind, romId, localFilePath, slot) so queue stays lean
    for (RommPendingSyncOp &existing : m_pendingOps) {
        if (existing.kind == op.kind && existing.romId == op.romId &&
            existing.localFilePath == op.localFilePath && existing.slot == op.slot) {
            existing.contentHash = op.contentHash;
            existing.screenshotPath = op.screenshotPath;
            existing.lastError = op.lastError;
            existing.attempts += 1;
            persistPendingOp(existing);
            Q_EMIT pendingQueueChanged(m_pendingOps.size());
            Q_EMIT offlineModeChanged(m_offline, m_pendingOps.size());
            updateReconnectTimer();
            return;
        }
    }
    m_pendingOps.append(op);
    persistPendingOp(op);
    Q_EMIT pendingQueueChanged(m_pendingOps.size());
    Q_EMIT offlineModeChanged(m_offline, m_pendingOps.size());
    updateReconnectTimer();
}

void RommSyncManager::removePendingOp(const QString &opId) {
    if (m_store && m_store->isOpen())
        m_store->removeValue(QStringLiteral("sync_queue:") + opId);
    m_pendingOps.erase(std::remove_if(m_pendingOps.begin(), m_pendingOps.end(),
                                      [&](const RommPendingSyncOp &o) { return o.opId == opId; }),
                       m_pendingOps.end());
    Q_EMIT pendingQueueChanged(m_pendingOps.size());
    Q_EMIT offlineModeChanged(m_offline, m_pendingOps.size());
    updateReconnectTimer();
}

QString RommSyncManager::computePreferredHash(const QString &filePath) const {
    if (!m_detectedServerHashHint.isEmpty())
        return computeMatchingHashForAlgorithmHint(filePath, m_detectedServerHashHint);
    // Live RomM 5.4.1 SaveSchema.content_hash uses lowercase 32-hex MD5
    return computeFileMd5Hex(filePath);
}

void RommSyncManager::ensureDeviceRegistered(std::function<void(bool, const QString &)> cb) {
    if (!m_cfg.deviceId.trimmed().isEmpty()) {
        if (cb) cb(true, m_cfg.deviceId.trimmed());
        return;
    }
    if (!m_client || !m_client->isConfigured()) {
        if (cb) cb(false, {});
        return;
    }
    m_client->registerDevice(QStringLiteral("Retroid Pocket Duo Lite"),
                             [this, cb](bool ok, const QString &devId, const QString &) {
                                 if (ok && !devId.isEmpty()) {
                                     m_cfg.deviceId = devId;
                                     Q_EMIT deviceIdAssigned(devId);
                                 }
                                 if (cb) cb(ok, devId);
                             });
}

// ---------------------------------------------------------------------------
// Pre-Launch Save & State Pull (Never Blocks Gameplay!)
// ---------------------------------------------------------------------------

void RommSyncManager::pullBeforeLaunch(const RomEntry &rom,
                                       const QString &emulatorName,
                                       std::function<void(bool, const QString &)> onReady) {
    if (!m_client || !m_client->isConfigured() || rom.rommId <= 0 ||
        parseRommSaveSyncMode(m_cfg.saveSyncMode) == RommSaveSyncMode::Off) {
        if (onReady) onReady(false, {});
        return;
    }

    const QString localSavePath = locateLocalSaveFile(rom);
    const QString canonicalSavePath = RetroidLibrary::saveRamPathForRom(rom);

    m_client->listSaves(rom.rommId, QStringLiteral("default"),
        [this, rom, emulatorName, localSavePath, canonicalSavePath, onReady]
        (bool ok, const QVector<RommSaveItem> &saves, const QString &err) {
            if (!ok) {
                setOffline(true);
                if (onReady) onReady(false, QStringLiteral("Offline (%1) — launching local save").arg(err));
                return;
            }
            setOffline(false);

            auto pullStatesThenFinish = [this, rom, emulatorName, onReady](bool pulledSave, const QString &saveMsg) {
                m_client->listStates(rom.rommId, [this, rom, emulatorName, onReady, pulledSave, saveMsg]
                                     (bool stOk, const QVector<RommStateItem> &states, const QString &) {
                    if (!stOk || states.isEmpty()) {
                        if (onReady) onReady(pulledSave, saveMsg);
                        return;
                    }
                    // Pick newest compatible state (slot 0 if missing locally)
                    const auto slots = RetroidLibrary::saveSlotsForRom(rom);
                    const RommStateItem *bestState = nullptr;
                    qint64 bestTs = -1;
                    for (const RommStateItem &st : states) {
                        if (!st.core.isEmpty() && !emulatorName.isEmpty() &&
                            !st.core.contains(emulatorName, Qt::CaseInsensitive) &&
                            !emulatorName.contains(st.core, Qt::CaseInsensitive)) {
                            continue;
                        }
                        const qint64 ts = parseIsoEpochMs(st.updatedAt);
                        if (ts >= bestTs) {
                            bestTs = ts;
                            bestState = &st;
                        }
                    }
                    if (!bestState || slots.isEmpty()) {
                        if (onReady) onReady(pulledSave, saveMsg);
                        return;
                    }
                    // Match slot index from filename (.slotN.state) or default to slot 0
                    int targetSlot = 0;
                    for (int i = 0; i < slots.size(); ++i) {
                        if (bestState->fileName.contains(QStringLiteral("slot%1").arg(i), Qt::CaseInsensitive)) {
                            targetSlot = i;
                            break;
                        }
                    }
                    const QString targetPath = slots.at(targetSlot).statePath;
                    const QFileInfo lfi(targetPath);
                    const bool localNewer = lfi.exists() && lfi.size() > 0 &&
                                            bestTs > 0 && lfi.lastModified().toMSecsSinceEpoch() >= bestTs;
                    if (localNewer) {
                        if (onReady) onReady(pulledSave, saveMsg);
                        return;
                    }
                    if (lfi.exists())
                        backupLocalFile(targetPath, rom.systemId);
                    m_client->downloadState(bestState->id, targetPath,
                                            [onReady, pulledSave, saveMsg](bool dlOk, const QString &, const QString &) {
                                                if (onReady) {
                                                    const QString msg = dlOk
                                                        ? (pulledSave ? QStringLiteral("Pulled latest RomM save + state")
                                                                      : QStringLiteral("Pulled latest RomM state"))
                                                        : saveMsg;
                                                    onReady(pulledSave || dlOk, msg);
                                                }
                                            }, 5000);
                }, 4000);
            };

            if (saves.isEmpty()) {
                pullStatesThenFinish(false, {});
                return;
            }

            // Pick newest save
            const RommSaveItem *newest = &saves.first();
            qint64 newestTs = parseIsoEpochMs(newest->updatedAt);
            for (const RommSaveItem &s : saves) {
                if (!s.contentHash.isEmpty())
                    m_detectedServerHashHint = s.contentHash;
                const qint64 ts = parseIsoEpochMs(s.updatedAt);
                if (ts > newestTs) {
                    newestTs = ts;
                    newest = &s;
                }
            }
            if (!newest->contentHash.isEmpty())
                m_detectedServerHashHint = newest->contentHash;

            const QFileInfo lfi(localSavePath);
            const bool hasLocal = lfi.exists() && lfi.size() > 0;
            if (hasLocal) {
                if (!newest->contentHash.isEmpty() && verifyFileContentHash(localSavePath, newest->contentHash)) {
                    // Local save already matches server hash
                    pullStatesThenFinish(false, QStringLiteral("Save up to date"));
                    return;
                }
                if (newestTs > 0 && lfi.lastModified().toMSecsSinceEpoch() > newestTs) {
                    // Local save is strictly newer than server -> keep local!
                    pullStatesThenFinish(false, QStringLiteral("Keeping newer local save"));
                    return;
                }
            }

            const QString tmpDest = canonicalSavePath + QStringLiteral(".rommpull");
            const int saveId = newest->id;
            const QString expectedHash = newest->contentHash;
            m_client->downloadSave(saveId, m_cfg.deviceId, {}, tmpDest,
                [this, rom, localSavePath, canonicalSavePath, tmpDest, saveId, expectedHash, pullStatesThenFinish]
                (bool dlOk, const QString &, const QString &dlErr) {
                    if (!dlOk) {
                        QFile::remove(tmpDest);
                        pullStatesThenFinish(false, QStringLiteral("Save pull skipped (%1)").arg(dlErr));
                        return;
                    }
                    if (!expectedHash.isEmpty() && !verifyFileContentHash(tmpDest, expectedHash)) {
                        QFile::remove(tmpDest);
                        pullStatesThenFinish(false, QStringLiteral("Pulled save checksum mismatch — kept local"));
                        return;
                    }
                    // Atomic local backup BEFORE overwriting!
                    if (QFileInfo::exists(localSavePath))
                        backupLocalFile(localSavePath, rom.systemId);
                    if (canonicalSavePath != localSavePath && QFileInfo::exists(canonicalSavePath))
                        backupLocalFile(canonicalSavePath, rom.systemId);

                    if (!atomicCopyFile(tmpDest, canonicalSavePath)) {
                        QFile::remove(tmpDest);
                        pullStatesThenFinish(false, QStringLiteral("Failed committing pulled save"));
                        return;
                    }
                    QFile::remove(tmpDest);
                    if (rom.systemId == QLatin1String("ports")) {
                        PortManager::unpackPortSaveBundle(canonicalSavePath, rom);
                    }
                    m_lastPushedSaveHash = computePreferredHash(canonicalSavePath);
                    if (!m_cfg.deviceId.isEmpty()) {
                        m_client->confirmSaveDownloaded(saveId, m_cfg.deviceId, expectedHash);
                    } else {
                        ensureDeviceRegistered([this, saveId, expectedHash](bool devOk, const QString &devId) {
                            if (devOk && !devId.isEmpty())
                                m_client->confirmSaveDownloaded(saveId, devId, expectedHash);
                        });
                    }
                    Q_EMIT syncStatusMessage(QStringLiteral("☁ Pulled latest save for %1").arg(rom.title));
                    pullStatesThenFinish(true, QStringLiteral("Pulled latest RomM save"));
                }, 6000);
        }, 4500);
}

// ---------------------------------------------------------------------------
// Periodic Background Save Sync During Long Play Sessions
// ---------------------------------------------------------------------------

void RommSyncManager::startPeriodicSessionSync(const RomEntry &rom, const QString &emulatorName) {
    stopPeriodicSessionSync();
    m_activeSessionRom = rom;
    m_activeSessionEmulator = emulatorName;
    m_sessionStartEpochMs = QDateTime::currentMSecsSinceEpoch();
    m_lastPushedStateHashes.clear();

    const QString savePath = locateLocalSaveFile(rom);
    m_lastPushedSaveHash = QFileInfo::exists(savePath) ? computePreferredHash(savePath) : QString{};
    for (const SaveSlotInfo &sl : locateLocalStateSlots(rom)) {
        if (sl.exists)
            m_lastPushedStateHashes.insert(sl.slot, computeFileSha256Hex(sl.statePath));
    }

    if (m_cfg.enabled && rom.rommId > 0 &&
        parseRommSaveSyncMode(m_cfg.saveSyncMode) == RommSaveSyncMode::Auto &&
        m_cfg.periodicSyncMinutes > 0) {
        m_periodicTimer->setInterval(std::max(1, m_cfg.periodicSyncMinutes) * 60 * 1000);
        m_periodicTimer->start();
    }
}

void RommSyncManager::stopPeriodicSessionSync() {
    m_periodicTimer->stop();
}

void RommSyncManager::runPeriodicSaveCheck() {
    if (!m_client || !m_client->isConfigured() || m_activeSessionRom.rommId <= 0)
        return;
    const QString savePath = locateLocalSaveFile(m_activeSessionRom);
    if (!QFileInfo::exists(savePath) || QFileInfo(savePath).size() <= 0)
        return;
    const QString hash = computePreferredHash(savePath);
    if (hash.isEmpty() || hash == m_lastPushedSaveHash)
        return;

    const RomEntry rom = m_activeSessionRom;
    const QString emu = m_activeSessionEmulator;
    m_client->uploadSave(rom.rommId, savePath, emu, QStringLiteral("default"),
                         m_cfg.deviceId, hash, {}, {}, true,
                         [this, rom, savePath, emu, hash](bool ok, const RommSaveItem &saved, const QString &err) {
                             if (ok) {
                                 if (!saved.contentHash.isEmpty())
                                     m_detectedServerHashHint = saved.contentHash;
                                 m_lastPushedSaveHash = hash;
                                 setOffline(false);
                                 Q_EMIT syncStatusMessage(QStringLiteral("☁ Auto-saved %1 to RomM").arg(rom.title));
                             } else {
                                 setOffline(true);
                                 RommPendingSyncOp op;
                                 op.opId = QStringLiteral("save_%1_%2").arg(rom.rommId).arg(QDateTime::currentMSecsSinceEpoch());
                                 op.kind = QStringLiteral("save_upload");
                                 op.romId = rom.rommId;
                                 op.systemId = rom.systemId;
                                 op.localFilePath = savePath;
                                 op.emulator = emu;
                                 op.slot = QStringLiteral("default");
                                 op.contentHash = hash;
                                 op.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
                                 op.lastError = err;
                                 enqueuePendingOp(op);
                             }
                         });
}

// ---------------------------------------------------------------------------
// Post-Exit Save + State Push (Self-Healing Offline Queue on Failure!)
// ---------------------------------------------------------------------------

void RommSyncManager::pushAfterSession(const RomEntry &rom,
                                       const QString &emulatorName,
                                       const QString &sessionStartIso,
                                       qint64 sessionDurationMs,
                                       std::function<void(bool, const QString &)> cb) {
    Q_UNUSED(sessionStartIso);
    Q_UNUSED(sessionDurationMs);
    stopPeriodicSessionSync();

    if (!m_client || !m_client->isConfigured() || rom.rommId <= 0) {
        if (cb) cb(false, {});
        return;
    }

    struct PushWork {
        bool hasSave = false;
        QString savePath;
        QString saveHash;
        QString saveThumb;
        QVector<SaveSlotInfo> changedStates;
    };
    auto work = std::make_shared<PushWork>();

    const QString savePath = locateLocalSaveFile(rom);
    if (QFileInfo::exists(savePath) && QFileInfo(savePath).size() > 0) {
        const QString h = computePreferredHash(savePath);
        if (!h.isEmpty() && (h != m_lastPushedSaveHash || m_lastPushedSaveHash.isEmpty())) {
            work->hasSave = true;
            work->savePath = savePath;
            work->saveHash = h;
        }
    }

    for (const SaveSlotInfo &sl : locateLocalStateSlots(rom)) {
        if (!sl.exists)
            continue;
        if (work->saveThumb.isEmpty() && QFileInfo::exists(sl.thumbPath))
            work->saveThumb = sl.thumbPath;
        const QString sh = computeFileSha256Hex(sl.statePath);
        const bool changed = (!m_lastPushedStateHashes.contains(sl.slot) || m_lastPushedStateHashes.value(sl.slot) != sh);
        if (changed && (m_sessionStartEpochMs == 0 || sl.modifiedEpochMs >= m_sessionStartEpochMs - 2000)) {
            work->changedStates.append(sl);
        }
    }

    if (!work->hasSave && work->changedStates.isEmpty()) {
        m_client->updateRomUserProps(rom.rommId, true);
        if (cb) cb(true, QStringLiteral("No save changes to push"));
        return;
    }

    auto executeUploads = [this, rom, emulatorName, work, cb](const QString &devId) {
        auto stateCounter = std::make_shared<int>(0);
        auto failCount = std::make_shared<int>(0);
        const int totalTasks = (work->hasSave ? 1 : 0) + work->changedStates.size();
        auto finishTask = [this, rom, stateCounter, failCount, totalTasks, cb](bool ok) {
            if (!ok)
                *failCount += 1;
            *stateCounter += 1;
            if (*stateCounter >= totalTasks) {
                if (*failCount == 0) {
                    m_client->updateRomUserProps(rom.rommId, true);
                    setOffline(false);
                    const QString msg = QStringLiteral("☁ Synced saves to RomM (%1)").arg(rom.title);
                    Q_EMIT syncStatusMessage(msg);
                    if (cb) cb(true, msg);
                } else {
                    setOffline(true);
                    const QString msg = QStringLiteral("Offline — queued %1 save upload(s)").arg(m_pendingOps.size());
                    Q_EMIT syncStatusMessage(msg);
                    if (cb) cb(false, msg);
                }
            }
        };

        if (work->hasSave) {
            m_client->uploadSave(rom.rommId, work->savePath, emulatorName, QStringLiteral("default"),
                                 devId, work->saveHash, {}, work->saveThumb, true,
                                 [this, rom, work, emulatorName, finishTask]
                                 (bool ok, const RommSaveItem &saved, const QString &err) {
                                     if (ok) {
                                         if (!saved.contentHash.isEmpty())
                                             m_detectedServerHashHint = saved.contentHash;
                                         m_lastPushedSaveHash = work->saveHash;
                                     } else {
                                         RommPendingSyncOp op;
                                         op.opId = QStringLiteral("save_%1_%2").arg(rom.rommId).arg(QDateTime::currentMSecsSinceEpoch());
                                         op.kind = QStringLiteral("save_upload");
                                         op.romId = rom.rommId;
                                         op.systemId = rom.systemId;
                                         op.localFilePath = work->savePath;
                                         op.screenshotPath = work->saveThumb;
                                         op.emulator = emulatorName;
                                         op.slot = QStringLiteral("default");
                                         op.contentHash = work->saveHash;
                                         op.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
                                         op.lastError = err;
                                         enqueuePendingOp(op);
                                     }
                                     finishTask(ok);
                                 });
        }

        for (const SaveSlotInfo &sl : work->changedStates) {
            m_client->uploadState(rom.rommId, sl.statePath, emulatorName, sl.thumbPath,
                                  [this, rom, sl, emulatorName, finishTask]
                                  (bool ok, const RommStateItem &, const QString &err) {
                                      if (ok) {
                                          m_lastPushedStateHashes.insert(sl.slot, computeFileSha256Hex(sl.statePath));
                                      } else {
                                          RommPendingSyncOp op;
                                          op.opId = QStringLiteral("state_%1_s%2_%3")
                                                        .arg(rom.rommId).arg(sl.slot).arg(QDateTime::currentMSecsSinceEpoch());
                                          op.kind = QStringLiteral("state_upload");
                                          op.romId = rom.rommId;
                                          op.systemId = rom.systemId;
                                          op.localFilePath = sl.statePath;
                                          op.screenshotPath = sl.thumbPath;
                                          op.emulator = emulatorName;
                                          op.slot = QStringLiteral("slot%1").arg(sl.slot);
                                          op.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
                                          op.lastError = err;
                                          enqueuePendingOp(op);
                                      }
                                      finishTask(ok);
                                  });
        }
    };

    if (!m_cfg.deviceId.trimmed().isEmpty() || m_offline) {
        executeUploads(m_cfg.deviceId.trimmed());
    } else {
        ensureDeviceRegistered([executeUploads](bool, const QString &devId) {
            executeUploads(devId);
        });
    }
}

// ---------------------------------------------------------------------------
// Full 3-Way Save Negotiation (/api/devices -> /api/sync/negotiate -> complete)
// ---------------------------------------------------------------------------

void RommSyncManager::syncSavesNegotiated(const QVector<RomEntry> &roms,
                                          std::function<void(bool, int, int, const QString &)> cb) {
    if (!m_client || !m_client->isConfigured()) {
        if (cb) cb(false, 0, 0, QStringLiteral("RomM not configured"));
        return;
    }

    QVector<RomEntry> linked;
    QHash<int, RomEntry> byRommId;
    for (const RomEntry &r : roms) {
        if (r.rommId > 0 && r.installedLocally) {
            linked.append(r);
            byRommId.insert(r.rommId, r);
        }
    }
    if (linked.isEmpty()) {
        if (cb) cb(true, 0, 0, QStringLiteral("No RomM-linked local games to sync"));
        return;
    }

    ensureDeviceRegistered([this, linked, byRommId, cb](bool, const QString &devId) {
        QVector<int> romIds;
        QJsonArray clientSaves;
        QStringList emuFilter = {QStringLiteral("libretro"), QStringLiteral("retroarch")};
        for (const RomEntry &r : linked) {
            romIds.append(r.rommId);
            QString emu = m_emulatorResolver ? m_emulatorResolver(r).trimmed() : QString{};
            if (emu.isEmpty())
                emu = QStringLiteral("libretro");
            if (!emuFilter.contains(emu))
                emuFilter.append(emu);
            const QString sp = locateLocalSaveFile(r);
            const QFileInfo fi(sp);
            if (fi.exists() && fi.size() > 0) {
                QJsonObject cs;
                cs.insert(QStringLiteral("rom_id"), r.rommId);
                cs.insert(QStringLiteral("file_name"), fi.fileName());
                cs.insert(QStringLiteral("slot"), QStringLiteral("default")); // CRITICAL: non-null slot!
                cs.insert(QStringLiteral("emulator"), emu);
                cs.insert(QStringLiteral("content_hash"), computePreferredHash(sp));
                cs.insert(QStringLiteral("updated_at"), fi.lastModified().toUTC().toString(Qt::ISODate));
                cs.insert(QStringLiteral("file_size_bytes"), static_cast<double>(fi.size()));
                clientSaves.append(cs);
            }
        }

        m_client->negotiateSaveSync(devId, romIds, clientSaves, emuFilter,
            [this, byRommId, devId, cb](const RommSyncNegotiateResult &neg) {
                if (!neg.ok) {
                    setOffline(true);
                    if (cb) cb(false, 0, 0, QStringLiteral("Negotiate failed: %1").arg(neg.errorMessage));
                    return;
                }
                setOffline(false);

                struct ExecState {
                    int index = 0;
                    int uploaded = 0;
                    int downloaded = 0;
                    int failed = 0;
                };
                auto st = std::make_shared<ExecState>();
                auto ops = std::make_shared<QVector<RommSyncOperation>>(neg.operations);
                const QString sessionId = neg.sessionId;

                auto step = std::make_shared<std::function<void()>>();
                *step = [this, byRommId, devId, sessionId, ops, st, step, cb]() {
                    if (st->index >= ops->size()) {
                        m_client->completeSyncSession(sessionId, st->uploaded + st->downloaded, st->failed, {});
                        const QString summary = QStringLiteral("Synced: %1 up, %2 down%3")
                                                    .arg(st->uploaded)
                                                    .arg(st->downloaded)
                                                    .arg(st->failed > 0 ? QStringLiteral(", %1 queued").arg(st->failed) : QString{});
                        Q_EMIT syncStatusMessage(QStringLiteral("☁ ") + summary);
                        if (cb) cb(st->failed == 0, st->uploaded, st->downloaded, summary);
                        return;
                    }

                    const RommSyncOperation op = ops->at(st->index++);
                    if (!byRommId.contains(op.romId)) {
                        (*step)();
                        return;
                    }
                    const RomEntry rom = byRommId.value(op.romId);
                    const QString localPath = locateLocalSaveFile(rom);
                    const QString canonicalPath = RetroidLibrary::saveRamPathForRom(rom);
                    if (!op.serverContentHash.isEmpty())
                        m_detectedServerHashHint = op.serverContentHash;

                    QString action = op.action.toLower();
                    if (action == QLatin1String("conflict")) {
                        SyncConflictChoice choice = SyncConflictChoice::Skip;
                        if (m_conflictResolver) {
                            const QFileInfo lfi(localPath);
                            choice = m_conflictResolver(op, localPath, lfi.size(),
                                                        lfi.exists() ? lfi.lastModified().toUTC().toString(Qt::ISODate) : QString{});
                        }
                        if (choice == SyncConflictChoice::UseServer)
                            action = QStringLiteral("download");
                        else if (choice == SyncConflictChoice::KeepLocal)
                            action = QStringLiteral("upload");
                        else {
                            (*step)();
                            return;
                        }
                    }

                    if (action == QLatin1String("upload")) {
                        if (!QFileInfo::exists(localPath)) {
                            (*step)();
                            return;
                        }
                        const QString hash = computePreferredHash(localPath);
                        const QString slot = op.slot.isEmpty() ? QStringLiteral("default") : op.slot;
                        const QString emu = op.emulator.isEmpty() ? QStringLiteral("libretro") : op.emulator;
                        m_client->uploadSave(op.romId, localPath, emu, slot, devId, hash, sessionId, {}, true,
                            [this, rom, op, localPath, emu, slot, hash, st, step](bool ok, const RommSaveItem &, const QString &err) {
                                if (ok) {
                                    st->uploaded += 1;
                                } else {
                                    st->failed += 1;
                                    RommPendingSyncOp pop;
                                    pop.opId = QStringLiteral("save_%1_%2").arg(op.romId).arg(QDateTime::currentMSecsSinceEpoch());
                                    pop.kind = QStringLiteral("save_upload");
                                    pop.romId = op.romId;
                                    pop.systemId = rom.systemId;
                                    pop.localFilePath = localPath;
                                    pop.emulator = emu;
                                    pop.slot = slot;
                                    pop.contentHash = hash;
                                    pop.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
                                    pop.lastError = err;
                                    enqueuePendingOp(pop);
                                }
                                (*step)();
                            });
                    } else if (action == QLatin1String("download") && op.saveId > 0) {
                        const QString tmp = canonicalPath + QStringLiteral(".rommsync");
                        m_client->downloadSave(op.saveId, devId, sessionId, tmp,
                            [this, rom, op, devId, localPath, canonicalPath, tmp, st, step](bool ok, const QString &, const QString &) {
                                if (ok && (op.serverContentHash.isEmpty() || verifyFileContentHash(tmp, op.serverContentHash))) {
                                    if (QFileInfo::exists(localPath))
                                        backupLocalFile(localPath, rom.systemId);
                                    if (atomicCopyFile(tmp, canonicalPath)) {
                                        if (rom.systemId == QLatin1String("ports"))
                                            PortManager::unpackPortSaveBundle(canonicalPath, rom);
                                        st->downloaded += 1;
                                        m_client->confirmSaveDownloaded(op.saveId, devId, op.serverContentHash);
                                    } else {
                                        st->failed += 1;
                                    }
                                } else {
                                    st->failed += 1;
                                }
                                QFile::remove(tmp);
                                (*step)();
                            });
                    } else {
                        (*step)();
                    }
                };
                (*step)();
            });
    });
}

// ---------------------------------------------------------------------------
// Offline Self-Healing Queue Auto-Flush
// ---------------------------------------------------------------------------

void RommSyncManager::checkReconnectNow() {
    if (!m_client || !m_client->isConfigured())
        return;
    m_client->checkHeartbeat([this](const RommHeartbeatInfo &hb) {
        setOffline(!hb.ok);
        if (hb.ok && !m_pendingOps.isEmpty())
            flushPendingQueue();
    }, 5000);
}

void RommSyncManager::flushPendingQueue(std::function<void(int, int)> cb) {
    if (m_flushing || !m_client || !m_client->isConfigured() || m_pendingOps.isEmpty()) {
        if (cb) cb(0, m_pendingOps.size());
        return;
    }
    m_flushing = true;

    auto flushedCount = std::make_shared<int>(0);
    auto pumpNext = std::make_shared<std::function<void()>>();
    *pumpNext = [this, flushedCount, pumpNext, cb]() {
        if (m_pendingOps.isEmpty()) {
            m_flushing = false;
            setOffline(false);
            if (*flushedCount > 0)
                Q_EMIT syncStatusMessage(QStringLiteral("☁ Flushed %1 queued RomM upload(s)").arg(*flushedCount));
            if (cb) cb(*flushedCount, 0);
            return;
        }

        const RommPendingSyncOp op = m_pendingOps.first();
        if (!QFileInfo::exists(op.localFilePath)) {
            removePendingOp(op.opId);
            (*pumpNext)();
            return;
        }

        if (op.kind == QLatin1String("state_upload")) {
            m_client->uploadState(op.romId, op.localFilePath, op.emulator, op.screenshotPath,
                [this, op, flushedCount, pumpNext, cb](bool ok, const RommStateItem &, const QString &) {
                    if (ok) {
                        *flushedCount += 1;
                        removePendingOp(op.opId);
                        (*pumpNext)();
                    } else {
                        m_flushing = false;
                        setOffline(true);
                        if (cb) cb(*flushedCount, m_pendingOps.size());
                    }
                });
        } else {
            const QString hash = computePreferredHash(op.localFilePath);
            m_client->uploadSave(op.romId, op.localFilePath, op.emulator,
                                 op.slot.isEmpty() ? QStringLiteral("default") : op.slot,
                                 m_cfg.deviceId, hash, {}, op.screenshotPath, true,
                [this, op, flushedCount, pumpNext, cb](bool ok, const RommSaveItem &, const QString &) {
                    if (ok) {
                        *flushedCount += 1;
                        removePendingOp(op.opId);
                        (*pumpNext)();
                    } else {
                        m_flushing = false;
                        setOffline(true);
                        if (cb) cb(*flushedCount, m_pendingOps.size());
                    }
                });
        }
    };
    (*pumpNext)();
}

} // namespace duoretroid
