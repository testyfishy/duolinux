#include "romm_download_manager.h"
#include "duo_paths.h"
#include "duo_power.h"
#include "port_manager.h"
#include "retroid_models.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <sys/statvfs.h>

namespace duoretroid {

namespace {

constexpr qint64 kDefaultFreeSpaceMarginBytes = 256LL * 1024LL * 1024LL; // 256 MiB safety margin
constexpr int kMaxTransientRetries = 3;

QString safeRelativeFileName(const QString &raw) {
    QString cleaned = QFileInfo(raw).fileName().trimmed();
    cleaned.replace(QLatin1Char('/'), QLatin1Char('_'));
    cleaned.replace(QLatin1Char('\\'), QLatin1Char('_'));
    if (cleaned.isEmpty() || cleaned == QLatin1String(".") || cleaned == QLatin1String(".."))
        return QStringLiteral("rom_file.bin");
    return cleaned;
}

QJsonObject serializeFile(const RommFile &f) {
    QJsonObject o;
    o.insert(QStringLiteral("id"), f.id);
    o.insert(QStringLiteral("romId"), f.romId);
    o.insert(QStringLiteral("fileName"), f.fileName);
    o.insert(QStringLiteral("filePath"), f.filePath);
    o.insert(QStringLiteral("fileSizeBytes"), static_cast<double>(f.fileSizeBytes));
    o.insert(QStringLiteral("category"), f.category);
    o.insert(QStringLiteral("crcHash"), f.crcHash);
    o.insert(QStringLiteral("md5Hash"), f.md5Hash);
    o.insert(QStringLiteral("sha1Hash"), f.sha1Hash);
    return o;
}

RommFile deserializeFile(const QJsonObject &o) {
    RommFile f;
    f.id = o.value(QStringLiteral("id")).toInt();
    f.romId = o.value(QStringLiteral("romId")).toInt();
    f.fileName = o.value(QStringLiteral("fileName")).toString();
    f.filePath = o.value(QStringLiteral("filePath")).toString();
    f.fileSizeBytes = static_cast<qint64>(o.value(QStringLiteral("fileSizeBytes")).toDouble());
    const QJsonValue catVal = o.value(QStringLiteral("category"));
    f.category = catVal.isString() ? catVal.toString() : QString{};
    f.crcHash = o.value(QStringLiteral("crcHash")).toString();
    f.md5Hash = o.value(QStringLiteral("md5Hash")).toString();
    f.sha1Hash = o.value(QStringLiteral("sha1Hash")).toString();
    return f;
}

QString serializeJob(const RommDownloadJob &j) {
    QJsonObject o;
    o.insert(QStringLiteral("jobId"), j.jobId);
    o.insert(QStringLiteral("romId"), j.romId);
    o.insert(QStringLiteral("systemId"), j.systemId);
    o.insert(QStringLiteral("title"), j.title);
    o.insert(QStringLiteral("multiFile"), j.multiFile);
    o.insert(QStringLiteral("preserveSubdirs"), j.preserveSubdirs);
    o.insert(QStringLiteral("skipAndroidApks"), j.skipAndroidApks);
    o.insert(QStringLiteral("scope"), static_cast<int>(j.scope));
    o.insert(QStringLiteral("romPathPrefix"), j.romPathPrefix);
    o.insert(QStringLiteral("gameRootDir"), j.gameRootDir);
    o.insert(QStringLiteral("completedFilesBytes"), static_cast<double>(j.completedFilesBytes));
    o.insert(QStringLiteral("completedFileCount"), j.completedFileCount);
    o.insert(QStringLiteral("singleFileName"), j.singleFileName);
    o.insert(QStringLiteral("singleExpectedHash"), j.singleExpectedHash);
    QJsonArray farr;
    for (const RommFile &f : j.files)
        farr.append(serializeFile(f));
    o.insert(QStringLiteral("files"), farr);
    o.insert(QStringLiteral("currentFileIndex"), j.currentFileIndex);
    o.insert(QStringLiteral("totalFileCount"), j.totalFileCount);
    o.insert(QStringLiteral("bytesReceived"), static_cast<double>(j.bytesReceived));
    o.insert(QStringLiteral("bytesTotal"), static_cast<double>(j.bytesTotal));
    o.insert(QStringLiteral("partPath"), j.partPath);
    o.insert(QStringLiteral("destDir"), j.destDir);
    o.insert(QStringLiteral("destEntryPath"), j.destEntryPath);
    QJsonArray ipaths;
    for (const QString &p : j.installedPaths)
        ipaths.append(p);
    o.insert(QStringLiteral("installedPaths"), ipaths);
    o.insert(QStringLiteral("state"), static_cast<int>(j.state));
    o.insert(QStringLiteral("errorMessage"), j.errorMessage);
    o.insert(QStringLiteral("retryCount"), j.retryCount);
    o.insert(QStringLiteral("createdEpochMs"), static_cast<double>(j.createdEpochMs));
    o.insert(QStringLiteral("updatedEpochMs"), static_cast<double>(j.updatedEpochMs));
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

RommDownloadJob deserializeJob(const QString &jsonStr) {
    const QJsonObject o = QJsonDocument::fromJson(jsonStr.toUtf8()).object();
    RommDownloadJob j;
    j.jobId = o.value(QStringLiteral("jobId")).toString();
    j.romId = o.value(QStringLiteral("romId")).toInt();
    j.systemId = o.value(QStringLiteral("systemId")).toString();
    j.title = o.value(QStringLiteral("title")).toString();
    j.multiFile = o.value(QStringLiteral("multiFile")).toBool();
    j.preserveSubdirs = o.value(QStringLiteral("preserveSubdirs")).toBool(false);
    j.skipAndroidApks = o.value(QStringLiteral("skipAndroidApks")).toBool(true);
    j.scope = static_cast<RommDownloadScope>(o.value(QStringLiteral("scope")).toInt(static_cast<int>(RommDownloadScope::All)));
    j.romPathPrefix = o.value(QStringLiteral("romPathPrefix")).toString();
    j.gameRootDir = o.value(QStringLiteral("gameRootDir")).toString();
    j.completedFilesBytes = static_cast<qint64>(o.value(QStringLiteral("completedFilesBytes")).toDouble());
    j.completedFileCount = o.value(QStringLiteral("completedFileCount")).toInt();
    j.singleFileName = o.value(QStringLiteral("singleFileName")).toString();
    j.singleExpectedHash = o.value(QStringLiteral("singleExpectedHash")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("files")).toArray()) {
        if (v.isObject())
            j.files.append(deserializeFile(v.toObject()));
    }
    j.currentFileIndex = o.value(QStringLiteral("currentFileIndex")).toInt();
    j.totalFileCount = std::max(1, o.value(QStringLiteral("totalFileCount")).toInt(1));
    j.bytesReceived = static_cast<qint64>(o.value(QStringLiteral("bytesReceived")).toDouble());
    j.bytesTotal = static_cast<qint64>(o.value(QStringLiteral("bytesTotal")).toDouble());
    j.partPath = o.value(QStringLiteral("partPath")).toString();
    j.destDir = o.value(QStringLiteral("destDir")).toString();
    j.destEntryPath = o.value(QStringLiteral("destEntryPath")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("installedPaths")).toArray())
        j.installedPaths.append(v.toString());
    j.state = static_cast<RommDownloadState>(o.value(QStringLiteral("state")).toInt(static_cast<int>(RommDownloadState::Paused)));
    j.errorMessage = o.value(QStringLiteral("errorMessage")).toString();
    j.retryCount = o.value(QStringLiteral("retryCount")).toInt();
    j.createdEpochMs = static_cast<qint64>(o.value(QStringLiteral("createdEpochMs")).toDouble());
    j.updatedEpochMs = static_cast<qint64>(o.value(QStringLiteral("updatedEpochMs")).toDouble());
    return j;
}

QString serializeInstalled(const RommInstalledRecord &rec) {
    QJsonObject o;
    o.insert(QStringLiteral("romId"), rec.romId);
    o.insert(QStringLiteral("systemId"), rec.systemId);
    o.insert(QStringLiteral("title"), rec.title);
    o.insert(QStringLiteral("entryPath"), rec.entryPath);
    QJsonArray arr;
    for (const QString &p : rec.installedPaths)
        arr.append(p);
    o.insert(QStringLiteral("installedPaths"), arr);
    o.insert(QStringLiteral("totalBytes"), static_cast<double>(rec.totalBytes));
    o.insert(QStringLiteral("installedAtIso"), rec.installedAtIso);
    return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
}

RommInstalledRecord deserializeInstalled(const QString &jsonStr) {
    const QJsonObject o = QJsonDocument::fromJson(jsonStr.toUtf8()).object();
    RommInstalledRecord rec;
    rec.romId = o.value(QStringLiteral("romId")).toInt();
    rec.systemId = o.value(QStringLiteral("systemId")).toString();
    rec.title = o.value(QStringLiteral("title")).toString();
    rec.entryPath = o.value(QStringLiteral("entryPath")).toString();
    for (const QJsonValue &v : o.value(QStringLiteral("installedPaths")).toArray())
        rec.installedPaths.append(v.toString());
    rec.totalBytes = static_cast<qint64>(o.value(QStringLiteral("totalBytes")).toDouble());
    rec.installedAtIso = o.value(QStringLiteral("installedAtIso")).toString();
    return rec;
}

} // namespace

RommDownloadManager::RommDownloadManager(RommClient *client,
                                         duoshared::DuoSqliteStore *store,
                                         QObject *parent)
    : QObject(parent),
      m_client(client),
      m_store(store),
      m_inhibitor(new duoshared::DuoScreenInhibitor(QStringLiteral("DuoRetroid"), this)),
      m_baseRomsDir(duoshared::DuoPaths::gamesRomsDir()),
      m_retryTimer(new QTimer(this)) {
    m_retryTimer->setSingleShot(true);
    connect(m_retryTimer, &QTimer::timeout, this, &RommDownloadManager::pumpQueue);
}

RommDownloadManager::~RommDownloadManager() {
    if (m_activeReply) {
        m_activeAbortedByUser = true;
        m_activeReply->abort();
    }
    if (m_extractProc) {
        m_activeAbortedByUser = true;
        m_extractProc->kill();
        m_extractProc->waitForFinished(1000);
    }
    if (!m_extractStagingDir.isEmpty()) {
        QDir(m_extractStagingDir).removeRecursively();
        m_extractStagingDir.clear();
    }
    if (m_activePartFile.isOpen()) {
        m_activePartFile.flush();
        m_activePartFile.close();
    }
    duoshared::syncDownloadKeepAwakePid(false);
    if (m_inhibitor)
        m_inhibitor->setInhibited(false);
}

QString RommDownloadManager::downloadsCacheDir() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoretroid")) + QStringLiteral("/downloads");
    QDir().mkpath(d);
    return d;
}

QString RommDownloadManager::sanitizeSubfolderName(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw.trimmed()) {
        if (c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    out = out.simplified();
    return out.isEmpty() ? QStringLiteral("rom_game") : out;
}

bool RommDownloadManager::needsArchiveExtraction(const QString &systemId, const QString &fileName) {
    const QString ext = QFileInfo(fileName).suffix().toLower();
    if (ext != QLatin1String("zip") && ext != QLatin1String("7z"))
        return false;
    const QString sysId = systemId.trimmed().toLower();
    for (const SystemSpec &sys : defaultSystemSpecs()) {
        if (sys.id == sysId) {
            for (const QString &supported : sys.extensions) {
                if (supported.compare(ext, Qt::CaseInsensitive) == 0)
                    return false; // System natively consumes .zip/.7z (e.g., NES/SNES/GBA/NDS/Arcade/Vita)
            }
            return true; // Disc/standalone system (PS2/GC/Wii/PSP/3DS/PSX/DC) requires extracted image
        }
    }
    return false;
}

QString RommDownloadManager::computeCommonRomPathPrefix(const RommRomItem &rom) {
    QString pref;
    if (!rom.fsPath.trimmed().isEmpty() && !rom.fsName.trimmed().isEmpty()) {
        pref = rom.fsPath.trimmed();
        pref.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (pref.endsWith(QLatin1Char('/')))
            pref.chop(1);
        QString fn = rom.fsName.trimmed();
        fn.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (fn.startsWith(QLatin1Char('/')))
            fn.remove(0, 1);
        while (fn.endsWith(QLatin1Char('/')))
            fn.chop(1);
        if (!pref.isEmpty() && !fn.isEmpty())
            return pref + QLatin1Char('/') + fn;
    }

    // Fallback: longest common directory prefix across rom.files[].filePath
    QStringList commonParts;
    bool initialized = false;
    for (const RommFile &rf : rom.files) {
        QString p = rf.filePath.trimmed();
        p.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (p.startsWith(QLatin1Char('/')))
            p.remove(0, 1);
        while (p.endsWith(QLatin1Char('/')))
            p.chop(1);
        if (p.isEmpty())
            continue;
        const QStringList segs = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (!initialized) {
            commonParts = segs;
            initialized = true;
        } else {
            int k = 0;
            while (k < commonParts.size() && k < segs.size() && commonParts.at(k) == segs.at(k))
                ++k;
            commonParts.resize(k);
        }
    }
    return commonParts.join(QLatin1Char('/'));
}

QString RommDownloadManager::normalizeRelativePortFilePath(const RommFile &file,
                                                           const QString &romPathPrefix,
                                                           bool *isRuntimeOut) {
    if (isRuntimeOut)
        *isRuntimeOut = false;

    QString dir = file.filePath.trimmed();
    dir.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (dir.startsWith(QLatin1Char('/')))
        dir.remove(0, 1);
    while (dir.endsWith(QLatin1Char('/')))
        dir.chop(1);

    QString pref = romPathPrefix.trimmed();
    pref.replace(QLatin1Char('\\'), QLatin1Char('/'));
    while (pref.startsWith(QLatin1Char('/')))
        pref.remove(0, 1);
    while (pref.endsWith(QLatin1Char('/')))
        pref.chop(1);

    QString fn = file.fileName.trimmed();
    fn.replace(QLatin1Char('\\'), QLatin1Char('/'));
    if (fn.isEmpty() || fn.contains(QLatin1Char('/')) || fn == QLatin1String(".") || fn == QLatin1String(".."))
        return {};

    // Handle RomM API payloads where file_path already includes the trailing file_name
    if (dir == fn) {
        dir.clear();
    } else if (dir.endsWith(QLatin1Char('/') + fn)) {
        dir.chop(fn.size() + 1);
    }

    QString relDir;
    if (!pref.isEmpty()) {
        if (dir == pref) {
            relDir.clear();
        } else if (dir.startsWith(pref + QLatin1Char('/'))) {
            relDir = dir.mid(pref.size() + 1);
        } else {
            relDir = dir;
        }
    } else {
        relDir = dir;
    }

    // Combine relDir + fileName, validate every segment strictly (no path traversal!)
    QString combined = relDir.isEmpty() ? fn : (relDir + QLatin1Char('/') + fn);
    if (combined.startsWith(QLatin1Char('/')) || (combined.size() >= 2 && combined.at(1) == QLatin1Char(':')))
        return {};
    const QStringList segs = combined.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (segs.isEmpty())
        return {};
    for (const QString &seg : segs) {
        if (seg == QLatin1String("..") || seg == QLatin1String("."))
            return {};
        if (seg.contains(QLatin1Char(':')))
            return {};
    }

    const QString clean = segs.join(QLatin1Char('/'));
    const bool isRt = (segs.first().compare(QStringLiteral("runtime"), Qt::CaseInsensitive) == 0);
    if (isRuntimeOut)
        *isRuntimeOut = isRt;
    return clean;
}

QVector<RommFile> RommDownloadManager::filterFilesForScope(const QVector<RommFile> &allFiles,
                                                           const QString &romPathPrefix,
                                                           RommDownloadScope scope,
                                                           bool skipAndroidApks) {
    QVector<RommFile> out;
    out.reserve(allFiles.size());
    for (const RommFile &rf : allFiles) {
        bool isRt = false;
        const QString rel = normalizeRelativePortFilePath(rf, romPathPrefix, &isRt);
        if (rel.isEmpty())
            continue;
        if (skipAndroidApks && isRt && rf.fileName.endsWith(QLatin1String(".apk"), Qt::CaseInsensitive))
            continue;
        if (scope == RommDownloadScope::GameDataOnly && isRt)
            continue;
        if (scope == RommDownloadScope::RuntimeOnly && !isRt)
            continue;
        out.append(rf);
    }
    return out;
}

QString RommDownloadManager::targetPathForPreservedFile(const RommDownloadJob &job, const RommFile &file) {
    bool isRt = false;
    const QString rel = normalizeRelativePortFilePath(file, job.romPathPrefix, &isRt);
    if (rel.isEmpty() || job.gameRootDir.isEmpty())
        return {};
    if (job.systemId == QLatin1String("ports")) {
        if (isRt)
            return job.gameRootDir + QLatin1Char('/') + rel;
        return job.gameRootDir + QStringLiteral("/gamedata/") + rel;
    }
    return job.gameRootDir + QLatin1Char('/') + rel;
}

bool RommDownloadManager::checkFreeSpacePreflight(const QString &dirPath,
                                                  qint64 requiredBytes,
                                                  qint64 marginBytes,
                                                  qint64 *availBytesOut) {
    QDir().mkpath(dirPath);
    struct statvfs st{};
    if (::statvfs(QFile::encodeName(dirPath).constData(), &st) != 0)
        return true; // If statvfs unsupported, do not block
    const qint64 avail = static_cast<qint64>(st.f_bavail) * static_cast<qint64>(st.f_frsize);
    if (availBytesOut)
        *availBytesOut = avail;
    return avail >= (std::max<qint64>(0, requiredBytes) + std::max<qint64>(0, marginBytes));
}

void RommDownloadManager::setLocalPlatformDirOverrides(const QHash<QString, QString> &overrides) {
    m_platformDirOverrides = overrides;
}

void RommDownloadManager::setBaseRomsDir(const QString &romsDir) {
    if (!romsDir.trimmed().isEmpty())
        m_baseRomsDir = romsDir.trimmed();
}

void RommDownloadManager::loadPersistedState() {
    m_jobs.clear();
    m_installed.clear();
    m_completedFileIds.clear();
    if (!m_store || !m_store->isOpen())
        return;

    const auto doneMap = m_store->listValuesByPrefix(QStringLiteral("dl_job_done:"));
    for (auto it = doneMap.cbegin(); it != doneMap.cend(); ++it) {
        const QString jid = it.key().mid(QStringLiteral("dl_job_done:").size());
        QSet<int> ids;
        for (const QJsonValue &v : QJsonDocument::fromJson(it.value().toUtf8()).array()) {
            const int id = v.toInt();
            if (id > 0)
                ids.insert(id);
        }
        if (!jid.isEmpty() && !ids.isEmpty())
            m_completedFileIds.insert(jid, ids);
    }

    const auto jobMap = m_store->listValuesByPrefix(QStringLiteral("dl_job:"));
    for (auto it = jobMap.cbegin(); it != jobMap.cend(); ++it) {
        RommDownloadJob j = deserializeJob(it.value());
        if (j.jobId.isEmpty() || j.romId <= 0)
            continue;
        // Recover interrupted transfers safely into Paused so user can resume from .part bytes
        if (j.state == RommDownloadState::Downloading || j.state == RommDownloadState::Verifying) {
            j.state = RommDownloadState::Paused;
            j.speedBps = 0.0;
            persistJob(j);
        }
        m_jobs.append(j);
    }
    std::sort(m_jobs.begin(), m_jobs.end(), [](const RommDownloadJob &a, const RommDownloadJob &b) {
        return a.createdEpochMs < b.createdEpochMs;
    });

    const auto instMap = m_store->listValuesByPrefix(QStringLiteral("dl_installed:"));
    for (auto it = instMap.cbegin(); it != instMap.cend(); ++it) {
        RommInstalledRecord rec = deserializeInstalled(it.value());
        if (rec.romId > 0 && !rec.entryPath.isEmpty() && QFileInfo::exists(rec.entryPath)) {
            m_installed.insert(rec.romId, rec);
        } else if (rec.romId > 0) {
            m_store->removeValue(it.key());
        }
    }
    Q_EMIT jobsChanged();
}

QString RommDownloadManager::resolveDestDirForSystem(const QString &systemId) const {
    const QString ov = m_platformDirOverrides.value(systemId).trimmed();
    if (!ov.isEmpty()) {
        QDir().mkpath(ov);
        return ov;
    }
    const QString d = m_baseRomsDir + QLatin1Char('/') + (systemId.isEmpty() ? QStringLiteral("other") : systemId);
    QDir().mkpath(d);
    return d;
}

QString RommDownloadManager::partPathForJobFile(const QString &jobId, int fileIndex) const {
    return QStringLiteral("%1/%2_f%3.part").arg(downloadsCacheDir(), jobId).arg(fileIndex);
}

void RommDownloadManager::persistJob(const RommDownloadJob &job) {
    if (m_store && m_store->isOpen() && !job.jobId.isEmpty())
        m_store->setValue(QStringLiteral("dl_job:") + job.jobId, serializeJob(job));
}

void RommDownloadManager::removePersistedJob(const QString &jobId) {
    if (m_store && m_store->isOpen() && !jobId.isEmpty())
        m_store->removeValue(QStringLiteral("dl_job:") + jobId);
    removePersistedJobCompletedIds(jobId);
}

void RommDownloadManager::persistJobCompletedIds(const QString &jobId) {
    if (!m_store || !m_store->isOpen() || jobId.isEmpty())
        return;
    const QSet<int> ids = m_completedFileIds.value(jobId);
    QJsonArray arr;
    for (int id : ids)
        arr.append(id);
    m_store->setValue(QStringLiteral("dl_job_done:") + jobId,
                      QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact)));
}

void RommDownloadManager::removePersistedJobCompletedIds(const QString &jobId) {
    m_completedFileIds.remove(jobId);
    if (m_store && m_store->isOpen() && !jobId.isEmpty())
        m_store->removeValue(QStringLiteral("dl_job_done:") + jobId);
}

void RommDownloadManager::persistInstalledRecord(const RommInstalledRecord &rec) {
    if (m_store && m_store->isOpen() && rec.romId > 0)
        m_store->setValue(QStringLiteral("dl_installed:%1").arg(rec.romId), serializeInstalled(rec));
}

void RommDownloadManager::removePersistedInstalledRecord(int romId) {
    if (m_store && m_store->isOpen() && romId > 0)
        m_store->removeValue(QStringLiteral("dl_installed:%1").arg(romId));
}

RommDownloadJob *RommDownloadManager::mutableJobById(const QString &jobId) {
    for (RommDownloadJob &j : m_jobs) {
        if (j.jobId == jobId)
            return &j;
    }
    return nullptr;
}

const RommDownloadJob *RommDownloadManager::findJobById(const QString &jobId) const {
    for (const RommDownloadJob &j : m_jobs) {
        if (j.jobId == jobId)
            return &j;
    }
    return nullptr;
}

const RommDownloadJob *RommDownloadManager::findActiveOrQueuedJobForRom(int romId) const {
    for (const RommDownloadJob &j : m_jobs) {
        if (j.romId == romId &&
            (j.state == RommDownloadState::Queued ||
             j.state == RommDownloadState::Downloading ||
             j.state == RommDownloadState::Paused ||
             j.state == RommDownloadState::Verifying)) {
            return &j;
        }
    }
    return nullptr;
}

int RommDownloadManager::activeOrQueuedCount() const {
    int n = 0;
    for (const RommDownloadJob &j : m_jobs) {
        if (j.state == RommDownloadState::Queued ||
            j.state == RommDownloadState::Downloading ||
            j.state == RommDownloadState::Verifying) {
            ++n;
        }
    }
    return n;
}

QString RommDownloadManager::enqueueDownload(const RommRomItem &rom,
                                             RommDownloadScope scope,
                                             bool skipAndroidApks) {
    if (rom.id <= 0)
        return {};
    if (const RommDownloadJob *existing = findActiveOrQueuedJobForRom(rom.id)) {
        if (existing->state == RommDownloadState::Paused)
            resumeJob(existing->jobId);
        return existing->jobId;
    }

    RommDownloadJob job;
    job.jobId = QStringLiteral("rom_%1_%2").arg(rom.id).arg(QDateTime::currentMSecsSinceEpoch());
    job.romId = rom.id;
    job.systemId = rom.duoSystemId.isEmpty() ? mapRommSlugToDuoSystem(rom.platformSlug, rom.platformFsSlug) : rom.duoSystemId;
    job.title = rom.name.isEmpty() ? rom.fsName : rom.name;
    job.multiFile = rom.hasMultipleFiles || rom.files.size() > 1 || job.systemId == QLatin1String("ports");
    job.scope = scope;
    job.skipAndroidApks = skipAndroidApks;
    job.preserveSubdirs = (job.systemId == QLatin1String("ports"));
    job.romPathPrefix = computeCommonRomPathPrefix(rom);
    job.singleFileName = rom.fsName.isEmpty() ? (job.title + QStringLiteral(".rom")) : rom.fsName;
    job.singleExpectedHash = !rom.sha1Hash.isEmpty() ? rom.sha1Hash : rom.md5Hash;
    job.bytesTotal = rom.fsSizeBytes;
    job.destDir = resolveDestDirForSystem(job.systemId);
    job.gameRootDir = job.destDir + QLatin1Char('/') +
                      sanitizeSubfolderName(rom.fsName.isEmpty() ? job.title : rom.fsName);
    job.partPath = partPathForJobFile(job.jobId, 0);
    job.state = RommDownloadState::Queued;
    job.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
    job.updatedEpochMs = job.createdEpochMs;

    if (job.multiFile && !rom.files.isEmpty()) {
        if (!job.preserveSubdirs) {
            for (const RommFile &f : rom.files) {
                const QString rel = normalizeRelativePortFilePath(f, job.romPathPrefix);
                if (rel.contains(QLatin1Char('/'))) {
                    job.preserveSubdirs = true;
                    break;
                }
            }
        }
        if (job.preserveSubdirs) {
            job.files = filterFilesForScope(rom.files, job.romPathPrefix, job.scope, job.skipAndroidApks);
        } else {
            for (const RommFile &f : rom.files) {
                if (f.category.isEmpty() || f.category == QLatin1String("game"))
                    job.files.append(f);
            }
            if (job.files.isEmpty())
                job.files = rom.files;
        }
        job.totalFileCount = std::max(1, static_cast<int>(job.files.size()));
        qint64 sumBytes = 0;
        for (const RommFile &f : job.files)
            sumBytes += std::max<qint64>(0, f.fileSizeBytes);
        if (sumBytes > 0)
            job.bytesTotal = sumBytes;
    } else {
        job.totalFileCount = 1;
    }

    m_jobs.append(job);
    persistJob(job);
    Q_EMIT jobsChanged();
    pumpQueue();
    return job.jobId;
}

void RommDownloadManager::pauseJob(const QString &jobId) {
    RommDownloadJob *job = mutableJobById(jobId);
    if (!job)
        return;
    if (job->state != RommDownloadState::Downloading && job->state != RommDownloadState::Queued)
        return;

    job->state = RommDownloadState::Paused;
    job->speedBps = 0.0;
    job->updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
    persistJob(*job);

    if (m_activeJobId == jobId) {
        m_activeAbortedByUser = true;
        if (m_activeReply)
            m_activeReply->abort();
        if (m_extractProc) {
            m_extractProc->kill();
            m_extractProc->deleteLater();
            m_extractProc = nullptr;
        }
        if (!m_extractStagingDir.isEmpty()) {
            QDir(m_extractStagingDir).removeRecursively();
            m_extractStagingDir.clear();
        }
        finishActiveTransferCleanup();
    }
    Q_EMIT jobsChanged();
    pumpQueue();
}

void RommDownloadManager::resumeJob(const QString &jobId) {
    RommDownloadJob *job = mutableJobById(jobId);
    if (!job)
        return;
    if (job->state == RommDownloadState::Paused || job->state == RommDownloadState::Failed) {
        job->state = RommDownloadState::Queued;
        job->retryCount = 0;
        job->errorMessage.clear();
        job->updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
        persistJob(*job);
        Q_EMIT jobsChanged();
        pumpQueue();
    }
}

void RommDownloadManager::retryJob(const QString &jobId) {
    resumeJob(jobId);
}

void RommDownloadManager::cancelJob(const QString &jobId) {
    RommDownloadJob *job = mutableJobById(jobId);
    if (!job)
        return;
    if (m_activeJobId == jobId) {
        m_activeAbortedByUser = true;
        if (m_activeReply)
            m_activeReply->abort();
        if (m_extractProc) {
            m_extractProc->kill();
            m_extractProc->deleteLater();
            m_extractProc = nullptr;
        }
        if (!m_extractStagingDir.isEmpty()) {
            QDir(m_extractStagingDir).removeRecursively();
            m_extractStagingDir.clear();
        }
        finishActiveTransferCleanup();
    }
    const int nFiles = std::max(1, job->totalFileCount);
    for (int i = 0; i < nFiles; ++i)
        QFile::remove(partPathForJobFile(job->jobId, i));
    removePersistedJob(job->jobId);
    m_jobs.erase(std::remove_if(m_jobs.begin(), m_jobs.end(),
                                [&](const RommDownloadJob &j) { return j.jobId == jobId; }),
                 m_jobs.end());
    Q_EMIT jobsChanged();
    pumpQueue();
}

bool RommDownloadManager::isRomInstalledLocally(int romId) const {
    auto it = m_installed.constFind(romId);
    if (it == m_installed.cend())
        return false;
    return !it->entryPath.isEmpty() && QFileInfo::exists(it->entryPath);
}

RommInstalledRecord RommDownloadManager::installedRecord(int romId) const {
    return m_installed.value(romId);
}

QVector<RommInstalledRecord> RommDownloadManager::allInstalledRecords() const {
    QVector<RommInstalledRecord> out;
    out.reserve(m_installed.size());
    for (auto it = m_installed.cbegin(); it != m_installed.cend(); ++it)
        out.append(it.value());
    return out;
}

bool RommDownloadManager::evictRom(int romId, QString *errOut) {
    if (!m_installed.contains(romId)) {
        if (errOut) *errOut = QStringLiteral("ROM is not tracked in local RomM download index");
        return false;
    }
    const RommInstalledRecord rec = m_installed.value(romId);
    const QString sysDir = QDir(resolveDestDirForSystem(rec.systemId)).canonicalPath();
    QSet<QString> touchedDirs;
    for (const QString &path : rec.installedPaths) {
        if (path.isEmpty())
            continue;
        // Preserve user career saves under AppData/ on port eviction!
        if (rec.systemId == QLatin1String("ports") &&
            path.contains(QStringLiteral("/AppData/"), Qt::CaseInsensitive)) {
            continue;
        }
        touchedDirs.insert(QFileInfo(path).absolutePath());
        if (QFileInfo::exists(path))
            QFile::remove(path);
    }
    if (!rec.entryPath.isEmpty() && QFileInfo::exists(rec.entryPath)) {
        touchedDirs.insert(QFileInfo(rec.entryPath).absolutePath());
        QFile::remove(rec.entryPath);
    }
    if (rec.systemId == QLatin1String("ports")) {
        // Also remove extracted runtime binaries directory while preserving AppData/ saves!
        RomEntry probe;
        probe.systemId = rec.systemId;
        probe.filePath = rec.entryPath;
        probe.title = rec.title;
        const QString portRoot = PortManager::resolvePortRootDir(probe);
        const QString rtExtracted = PortManager::resolvePortRuntimeExtractedDir(portRoot);
        const QString rtCanon = QDir(rtExtracted).canonicalPath();
        if (!rtCanon.isEmpty() && !sysDir.isEmpty() && rtCanon.startsWith(sysDir + QLatin1Char('/'))) {
            QDir(rtCanon).removeRecursively();
            touchedDirs.insert(QFileInfo(rtCanon).absolutePath());
            touchedDirs.insert(portRoot);
        }
    }
    // Remove empty per-game subfolders bottom-up (never remove top-level system folder or non-empty AppData/)
    QStringList dirsToPrune = touchedDirs.values();
    std::sort(dirsToPrune.begin(), dirsToPrune.end(), [](const QString &a, const QString &b) {
        return a.size() > b.size();
    });
    for (const QString &d : dirsToPrune) {
        QString cur = QDir(d).canonicalPath();
        while (!cur.isEmpty() && cur != sysDir && cur.startsWith(sysDir + QLatin1Char('/'))) {
            if (!QDir().rmdir(cur))
                break; // Stops as soon as directory is non-empty (e.g., preserves AppData/ saves)
            cur = QFileInfo(cur).absolutePath();
        }
    }

    m_installed.remove(romId);
    removePersistedInstalledRecord(romId);
    Q_EMIT romEvicted(romId);
    Q_EMIT jobsChanged();
    return true;
}

void RommDownloadManager::updateKeepAwake() {
    const bool busy = !m_activeJobId.isEmpty() || activeOrQueuedCount() > 0;
    duoshared::syncDownloadKeepAwakePid(busy);
    if (m_inhibitor)
        m_inhibitor->setInhibited(busy, QStringLiteral("DuoRetroid RomM download active"));
}

void RommDownloadManager::pumpQueue() {
    if (!m_activeJobId.isEmpty() || !m_client) {
        updateKeepAwake();
        return;
    }
    for (RommDownloadJob &j : m_jobs) {
        if (j.state == RommDownloadState::Queued) {
            startJob(j);
            break;
        }
    }
    updateKeepAwake();
}

void RommDownloadManager::startJob(RommDownloadJob &job) {
    m_activeJobId = job.jobId;
    job.state = RommDownloadState::Downloading;
    job.errorMessage.clear();
    job.updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
    persistJob(job);
    Q_EMIT jobsChanged();
    updateKeepAwake();

    // Free-space preflight check on cache downloads dir AND destination ROM dir
    // Compressed disc/standalone archives (.zip/.7z for PS2/GC/Wii/PSP/3DS/PSX/DC) need archive + extracted space
    const bool willExtract = !job.multiFile && needsArchiveExtraction(job.systemId, job.singleFileName);
    const qint64 requiredBytes = willExtract ? (job.bytesTotal + (job.bytesTotal * 12 / 10)) : job.bytesTotal;
    const qint64 margin = (job.bytesTotal >= 10LL * 1024LL * 1024LL) ? kDefaultFreeSpaceMarginBytes : (16LL * 1024LL * 1024LL);
    qint64 cacheAvail = 0, destAvail = 0;
    if (!checkFreeSpacePreflight(downloadsCacheDir(), requiredBytes, margin, &cacheAvail) ||
        !checkFreeSpacePreflight(job.destDir, requiredBytes, margin, &destAvail)) {
        job.state = RommDownloadState::Failed;
        job.errorMessage = QStringLiteral("Insufficient free storage space");
        persistJob(job);
        const QString jid = job.jobId;
        const int rid = job.romId;
        finishActiveTransferCleanup();
        Q_EMIT jobFailed(jid, rid, job.errorMessage);
        Q_EMIT jobsChanged();
        pumpQueue();
        return;
    }

    // If multi-file ROM and files[] not resolved yet, fetch GET /api/roms/{id} first!
    if (job.multiFile && job.files.isEmpty()) {
        const QString jid = job.jobId;
        m_client->fetchRomDetail(job.romId, [this, jid](bool ok, const RommRomItem &detail, const QString &err) {
            RommDownloadJob *cur = mutableJobById(jid);
            if (!cur || m_activeJobId != jid || cur->state != RommDownloadState::Downloading)
                return;
            if (!ok) {
                cur->state = RommDownloadState::Failed;
                cur->errorMessage = QStringLiteral("Failed to resolve multi-file list: %1").arg(err);
                persistJob(*cur);
                const int rid = cur->romId;
                finishActiveTransferCleanup();
                Q_EMIT jobFailed(jid, rid, cur->errorMessage);
                Q_EMIT jobsChanged();
                pumpQueue();
                return;
            }
            cur->romPathPrefix = computeCommonRomPathPrefix(detail);
            if (!detail.fsName.trimmed().isEmpty()) {
                cur->gameRootDir = cur->destDir + QLatin1Char('/') + sanitizeSubfolderName(detail.fsName);
            }
            if (!cur->preserveSubdirs) {
                for (const RommFile &f : detail.files) {
                    const QString rel = normalizeRelativePortFilePath(f, cur->romPathPrefix);
                    if (rel.contains(QLatin1Char('/'))) {
                        cur->preserveSubdirs = true;
                        break;
                    }
                }
            }
            if (cur->preserveSubdirs) {
                cur->files = filterFilesForScope(detail.files, cur->romPathPrefix, cur->scope, cur->skipAndroidApks);
            } else {
                for (const RommFile &f : detail.files) {
                    if (f.category.isEmpty() || f.category == QLatin1String("game"))
                        cur->files.append(f);
                }
                if (cur->files.isEmpty())
                    cur->files = detail.files;
            }
            if (cur->files.isEmpty()) {
                // Fallback to single file if server returned empty files[]
                cur->multiFile = false;
                cur->preserveSubdirs = false;
                cur->totalFileCount = 1;
            } else {
                cur->totalFileCount = cur->files.size();
                qint64 totalSz = 0;
                for (const RommFile &f : cur->files)
                    totalSz += std::max<qint64>(0, f.fileSizeBytes);
                if (totalSz > 0)
                    cur->bytesTotal = totalSz;
            }
            persistJob(*cur);
            startCurrentFileTransfer(*cur);
        });
        return;
    }

    startCurrentFileTransfer(job);
}

bool RommDownloadManager::commitPreservedCurrentFile(RommDownloadJob &job,
                                                     const QString &partPath,
                                                     QString *errOut) {
    if (!job.preserveSubdirs || job.currentFileIndex < 0 || job.currentFileIndex >= job.files.size())
        return true;
    const RommFile &rf = job.files.at(job.currentFileIndex);
    const QString dst = targetPathForPreservedFile(job, rf);
    if (dst.isEmpty()) {
        if (errOut) *errOut = QStringLiteral("Rejected unsafe relative path for %1").arg(rf.fileName);
        return false;
    }

    const QString expected = !rf.sha1Hash.isEmpty() ? rf.sha1Hash : rf.md5Hash;
    if (!expected.isEmpty() && !verifyFileContentHash(partPath, expected)) {
        QFile::remove(partPath);
        if (errOut) *errOut = QStringLiteral("Checksum mismatch on %1").arg(rf.fileName);
        return false;
    }

    if (!atomicMoveFile(partPath, dst, errOut))
        return false;

    const qint64 committedSz = QFileInfo(dst).size();
    QSet<int> &doneIds = m_completedFileIds[job.jobId];
    if (rf.id > 0 && !doneIds.contains(rf.id)) {
        doneIds.insert(rf.id);
        job.completedFileCount += 1;
        job.completedFilesBytes += committedSz;
    } else if (rf.id <= 0) {
        job.completedFileCount += 1;
        job.completedFilesBytes += committedSz;
    }
    if (!job.installedPaths.contains(dst))
        job.installedPaths.append(dst);
    job.bytesReceived = job.completedFilesBytes;
    persistJobCompletedIds(job.jobId);
    return true;
}

void RommDownloadManager::advanceAfterFileCompleted(RommDownloadJob &job) {
    job.retryCount = 0;
    job.errorMessage.clear();
    job.currentFileIndex += 1;
    job.updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
    persistJob(job);
    Q_EMIT jobProgress(job.jobId, job.romId, job.progressPercent(), job.speedBps);

    if (!job.multiFile || job.currentFileIndex >= job.files.size()) {
        finalizeCompletedJob(job);
        return;
    }
    const QString jid = job.jobId;
    QTimer::singleShot(0, this, [this, jid]() {
        RommDownloadJob *cur = mutableJobById(jid);
        if (cur && m_activeJobId == jid && cur->state == RommDownloadState::Downloading)
            startCurrentFileTransfer(*cur);
    });
}

void RommDownloadManager::startCurrentFileTransfer(RommDownloadJob &job) {
    // For directory-preserving multi-file downloads (e.g., 1,255-file NFSU2 port):
    // Skip already-checkpointed files in O(1) and materialize 0-byte files atomically without HTTP Range requests!
    if (job.multiFile && job.preserveSubdirs) {
        const QSet<int> &doneIds = m_completedFileIds[job.jobId];
        bool progressedAny = false;
        while (job.currentFileIndex < job.files.size()) {
            const RommFile &rf = job.files.at(job.currentFileIndex);
            const QString dst = targetPathForPreservedFile(job, rf);
            if (dst.isEmpty()) {
                job.state = RommDownloadState::Failed;
                job.errorMessage = QStringLiteral("Rejected unsafe file path: %1").arg(rf.filePath);
                persistJob(job);
                const QString jid = job.jobId;
                const int rid = job.romId;
                finishActiveTransferCleanup();
                Q_EMIT jobFailed(jid, rid, job.errorMessage);
                Q_EMIT jobsChanged();
                pumpQueue();
                return;
            }

            const QFileInfo dfi(dst);
            if (rf.id > 0 && doneIds.contains(rf.id) && dfi.exists() &&
                (rf.fileSizeBytes <= 0 || dfi.size() == rf.fileSizeBytes)) {
                if (!job.installedPaths.contains(dst))
                    job.installedPaths.append(dst);
                job.currentFileIndex += 1;
                progressedAny = true;
                continue;
            }

            if (rf.fileSizeBytes == 0) {
                QDir().mkpath(dfi.absolutePath());
                QSaveFile zf(dst);
                if (!zf.open(QIODevice::WriteOnly) || !zf.commit()) {
                    job.state = RommDownloadState::Failed;
                    job.errorMessage = QStringLiteral("Failed creating zero-byte file: %1").arg(rf.fileName);
                    persistJob(job);
                    const QString jid = job.jobId;
                    const int rid = job.romId;
                    finishActiveTransferCleanup();
                    Q_EMIT jobFailed(jid, rid, job.errorMessage);
                    Q_EMIT jobsChanged();
                    pumpQueue();
                    return;
                }
                if (rf.id > 0)
                    m_completedFileIds[job.jobId].insert(rf.id);
                job.completedFileCount += 1;
                if (!job.installedPaths.contains(dst))
                    job.installedPaths.append(dst);
                job.currentFileIndex += 1;
                progressedAny = true;
                continue;
            }

            break;
        }
        if (progressedAny) {
            job.bytesReceived = job.completedFilesBytes;
            job.updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
            persistJobCompletedIds(job.jobId);
            persistJob(job);
            Q_EMIT jobProgress(job.jobId, job.romId, job.progressPercent(), job.speedBps);
        }
    }

    if (job.multiFile && job.currentFileIndex >= job.files.size()) {
        finalizeCompletedJob(job);
        return;
    }

    // Sum bytes of already completed prior files for accurate total progress (O(1) for preserved tree jobs!)
    if (job.preserveSubdirs) {
        m_activeJobPriorFilesBytes = job.completedFilesBytes;
    } else {
        m_activeJobPriorFilesBytes = 0;
        for (int i = 0; i < job.currentFileIndex; ++i) {
            const QFileInfo pfi(partPathForJobFile(job.jobId, i));
            if (pfi.exists())
                m_activeJobPriorFilesBytes += pfi.size();
        }
    }

    QUrl url;
    qint64 expectedFileSize = 0;
    if (job.multiFile) {
        const RommFile &rf = job.files.at(job.currentFileIndex);
        url = m_client->buildMultiFileDownloadUrl(rf.id, rf.fileName);
        expectedFileSize = rf.fileSizeBytes;
    } else {
        url = m_client->buildSingleFileDownloadUrl(job.romId, job.singleFileName);
        expectedFileSize = job.bytesTotal;
    }

    const QString partPath = partPathForJobFile(job.jobId, job.currentFileIndex);
    job.partPath = partPath;
    QDir().mkpath(downloadsCacheDir());

    const qint64 existingSize = QFileInfo::exists(partPath) ? QFileInfo(partPath).size() : 0;
    if (expectedFileSize > 0 && existingSize == expectedFileSize) {
        // This file was already fully downloaded into .part before pause/restart -> commit & advance immediately!
        job.currentFileBytesReceived = existingSize;
        job.currentFileBytesTotal = expectedFileSize;
        job.bytesReceived = m_activeJobPriorFilesBytes + existingSize;
        if (job.preserveSubdirs) {
            QString cerr;
            if (!commitPreservedCurrentFile(job, partPath, &cerr)) {
                job.state = RommDownloadState::Failed;
                job.errorMessage = cerr;
                persistJob(job);
                const QString jid = job.jobId;
                const int rid = job.romId;
                finishActiveTransferCleanup();
                Q_EMIT jobFailed(jid, rid, cerr);
                Q_EMIT jobsChanged();
                pumpQueue();
                return;
            }
        }
        advanceAfterFileCompleted(job);
        return;
    }

    m_activePartFile.close();
    m_activePartFile.setFileName(partPath);
    if (!m_activePartFile.open(QIODevice::WriteOnly | QIODevice::Append)) {
        job.state = RommDownloadState::Failed;
        job.errorMessage = QStringLiteral("Cannot open partial download file");
        persistJob(job);
        const QString jid = job.jobId;
        const int rid = job.romId;
        finishActiveTransferCleanup();
        Q_EMIT jobFailed(jid, rid, job.errorMessage);
        Q_EMIT jobsChanged();
        pumpQueue();
        return;
    }

    m_activeFileResumeOffset = existingSize;
    m_activeHeaderChecked = false;
    m_activeAbortedByUser = false;
    m_speedBytesWindow = 0;
    m_speedTimer.restart();
    job.currentFileBytesReceived = existingSize;
    job.currentFileBytesTotal = expectedFileSize;
    job.bytesReceived = m_activeJobPriorFilesBytes + existingSize;

    QNetworkRequest req = m_client->makeAuthorizedRequest(url, 30000);
    req.setRawHeader("Accept", "*/*");
    if (existingSize > 0) {
        req.setRawHeader("Range", QByteArray("bytes=") + QByteArray::number(existingSize) + QByteArray("-"));
    }

    QNetworkReply *reply = m_client->networkManager()->get(req);
    m_activeReply = reply;
    m_client->attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::metaDataChanged, this, &RommDownloadManager::handleReplyMetaData);
    connect(reply, &QNetworkReply::readyRead, this, &RommDownloadManager::handleReplyReadyRead);
    connect(reply, &QNetworkReply::finished, this, &RommDownloadManager::handleReplyFinished);
}

void RommDownloadManager::handleReplyMetaData() {
    if (!m_activeReply || m_activeHeaderChecked)
        return;
    m_activeHeaderChecked = true;
    const int code = m_activeReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    RommDownloadJob *job = mutableJobById(m_activeJobId);
    if (!job)
        return;

    // If we asked for HTTP 206 Range resume, but server returned 200 OK (no Range support), restart cleanly at byte 0
    if (m_activeFileResumeOffset > 0 && code == 200) {
        m_activePartFile.resize(0);
        m_activePartFile.seek(0);
        m_activeFileResumeOffset = 0;
        job->currentFileBytesReceived = 0;
        job->bytesReceived = m_activeJobPriorFilesBytes;
    }

    const qint64 contentLen = m_activeReply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    if (contentLen > 0) {
        const qint64 fileTotal = (code == 206) ? (m_activeFileResumeOffset + contentLen) : contentLen;
        job->currentFileBytesTotal = fileTotal;
        if (!job->multiFile && job->bytesTotal <= 0)
            job->bytesTotal = fileTotal;
    }
}

void RommDownloadManager::handleReplyReadyRead() {
    if (!m_activeReply || !m_activePartFile.isOpen())
        return;
    if (!m_activeHeaderChecked)
        handleReplyMetaData();

    const int code = m_activeReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code >= 400) {
        // Drain error body without writing to .part!
        (void)m_activeReply->readAll();
        return;
    }

    // Zero-RAM-buffering chunked write loop (64 KiB buffer)
    char buf[65536];
    qint64 totalWritten = 0;
    while (m_activeReply->bytesAvailable() > 0) {
        const qint64 n = m_activeReply->read(buf, sizeof(buf));
        if (n <= 0)
            break;
        if (m_activePartFile.write(buf, n) != n) {
            RommDownloadJob *job = mutableJobById(m_activeJobId);
            if (job) {
                job->state = RommDownloadState::Failed;
                job->errorMessage = QStringLiteral("Disk write error");
                persistJob(*job);
            }
            m_activeAbortedByUser = true;
            m_activeReply->abort();
            return;
        }
        totalWritten += n;
    }

    if (totalWritten > 0) {
        m_speedBytesWindow += totalWritten;
        if (RommDownloadJob *job = mutableJobById(m_activeJobId)) {
            job->currentFileBytesReceived += totalWritten;
            job->bytesReceived = m_activeJobPriorFilesBytes + job->currentFileBytesReceived;
            const qint64 elapsedMs = m_speedTimer.elapsed();
            if (elapsedMs >= 300) {
                job->speedBps = (static_cast<double>(m_speedBytesWindow) * 1000.0) / static_cast<double>(elapsedMs);
                m_speedBytesWindow = 0;
                m_speedTimer.restart();
                Q_EMIT jobProgress(job->jobId, job->romId, job->progressPercent(), job->speedBps);
            }
        }
    }
}

void RommDownloadManager::handleReplyFinished() {
    if (!m_activeReply)
        return;
    QNetworkReply *reply = m_activeReply;
    m_activeReply = nullptr;

    // Drain any final chunk
    if (m_activePartFile.isOpen()) {
        const int codePre = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (codePre >= 200 && codePre < 300) {
            char buf[65536];
            while (reply->bytesAvailable() > 0) {
                const qint64 n = reply->read(buf, sizeof(buf));
                if (n <= 0) break;
                m_activePartFile.write(buf, n);
                if (RommDownloadJob *job = mutableJobById(m_activeJobId)) {
                    job->currentFileBytesReceived += n;
                    job->bytesReceived = m_activeJobPriorFilesBytes + job->currentFileBytesReceived;
                }
            }
        }
        m_activePartFile.flush();
        m_activePartFile.close();
    }

    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const auto err = reply->error();
    const QString errStr = reply->errorString();
    reply->deleteLater();

    RommDownloadJob *job = mutableJobById(m_activeJobId);
    if (!job || m_activeAbortedByUser) {
        finishActiveTransferCleanup();
        pumpQueue();
        return;
    }

    // Handle HTTP 416 Range Not Satisfiable gracefully
    if (code == 416) {
        const qint64 partSz = QFileInfo(job->partPath).size();
        if (job->currentFileBytesTotal > 0 && partSz >= job->currentFileBytesTotal) {
            if (job->preserveSubdirs) {
                QString cerr;
                if (!commitPreservedCurrentFile(*job, job->partPath, &cerr)) {
                    job->state = RommDownloadState::Failed;
                    job->errorMessage = cerr;
                    persistJob(*job);
                    const QString jid = job->jobId;
                    const int rid = job->romId;
                    finishActiveTransferCleanup();
                    Q_EMIT jobFailed(jid, rid, cerr);
                    Q_EMIT jobsChanged();
                    pumpQueue();
                    return;
                }
            }
            advanceAfterFileCompleted(*job);
            return;
        }
        // Corrupt/oversized part -> reset and retry once
        QFile::remove(job->partPath);
        if (job->retryCount < kMaxTransientRetries) {
            job->retryCount += 1;
            persistJob(*job);
            startCurrentFileTransfer(*job);
            return;
        }
    }

    const bool httpOk = (err == QNetworkReply::NoError && code >= 200 && code < 300);
    const bool sizeShort = (job->currentFileBytesTotal > 0 &&
                            QFileInfo(job->partPath).size() < job->currentFileBytesTotal);

    if (!httpOk || sizeShort) {
        // Mid-transfer disconnect or truncated stream -> preserve .part bytes & auto-resume with HTTP 206!
        job->speedBps = 0.0;
        job->updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
        if (job->retryCount < kMaxTransientRetries && (code == 0 || code >= 500 || sizeShort)) {
            job->retryCount += 1;
            job->errorMessage = sizeShort ? QStringLiteral("Stream interrupted — resuming...") : errStr;
            persistJob(*job);
            Q_EMIT jobsChanged();
            const QString jid = job->jobId;
            QTimer::singleShot(350 * job->retryCount, this, [this, jid]() {
                RommDownloadJob *cur = mutableJobById(jid);
                if (cur && m_activeJobId == jid && cur->state == RommDownloadState::Downloading)
                    startCurrentFileTransfer(*cur);
            });
            return;
        }
        job->state = RommDownloadState::Paused;
        job->errorMessage = (code >= 400) ? QStringLiteral("HTTP %1").arg(code)
                                          : (sizeShort ? QStringLiteral("Interrupted (tap Resume)") : errStr);
        persistJob(*job);
        const QString jid = job->jobId;
        const int rid = job->romId;
        const QString em = job->errorMessage;
        finishActiveTransferCleanup();
        Q_EMIT jobFailed(jid, rid, em);
        Q_EMIT jobsChanged();
        pumpQueue();
        return;
    }

    // Current file finished! Commit preserved file immediately (O(1) SQLite checkpoint) and advance
    if (job->preserveSubdirs) {
        QString cerr;
        if (!commitPreservedCurrentFile(*job, job->partPath, &cerr)) {
            job->state = RommDownloadState::Failed;
            job->errorMessage = cerr;
            persistJob(*job);
            const QString jid = job->jobId;
            const int rid = job->romId;
            finishActiveTransferCleanup();
            Q_EMIT jobFailed(jid, rid, cerr);
            Q_EMIT jobsChanged();
            pumpQueue();
            return;
        }
    }
    advanceAfterFileCompleted(*job);
}

bool RommDownloadManager::atomicMoveFile(const QString &srcPath, const QString &dstPath, QString *errOut) const {
    QDir().mkpath(QFileInfo(dstPath).absolutePath());
    if (QFileInfo::exists(dstPath))
        QFile::remove(dstPath);

    const QByteArray srcEnc = QFile::encodeName(srcPath);
    const QByteArray dstEnc = QFile::encodeName(dstPath);
    if (::rename(srcEnc.constData(), dstEnc.constData()) == 0)
        return true;

    // Cross-device fallback (e.g., cache on internal flash -> destination on MicroSD)
    if (errno == EXDEV) {
        QFile in(srcPath);
        if (!in.open(QIODevice::ReadOnly)) {
            if (errOut) *errOut = QStringLiteral("Cannot open partial file for cross-device move");
            return false;
        }
        QSaveFile out(dstPath);
        if (!out.open(QIODevice::WriteOnly)) {
            if (errOut) *errOut = QStringLiteral("Cannot open destination file for write");
            return false;
        }
        char buf[65536];
        while (!in.atEnd()) {
            const qint64 n = in.read(buf, sizeof(buf));
            if (n < 0 || (n > 0 && out.write(buf, n) != n)) {
                out.cancelWriting();
                if (errOut) *errOut = QStringLiteral("Cross-device copy write failed");
                return false;
            }
        }
        in.close();
        if (!out.commit()) {
            if (errOut) *errOut = QStringLiteral("Atomic commit failed");
            return false;
        }
        QFile::remove(srcPath);
        return true;
    }

    if (errOut) *errOut = QStringLiteral("rename() failed (errno %1)").arg(errno);
    return false;
}

QString RommDownloadManager::maybeCreateMultiDiscM3u(const QString &systemId,
                                                     const QString &gameFolderDir,
                                                     const QString &folderTitle,
                                                     const QStringList &installedFiles) {
    const QString sys = systemId.trimmed().toLower();
    const bool discSystem = (sys == QLatin1String("psx") || sys == QLatin1String("ps2") ||
                             sys == QLatin1String("gc") || sys == QLatin1String("saturn") ||
                             sys == QLatin1String("dc") || sys == QLatin1String("megadrive") ||
                             sys == QLatin1String("wii"));
    if (!discSystem)
        return {};

    // If an .m3u already came with the game, reuse it
    for (const QString &p : installedFiles) {
        if (p.endsWith(QLatin1String(".m3u"), Qt::CaseInsensitive))
            return p;
    }

    QStringList discs;
    for (const QString &p : installedFiles) {
        const QString ext = QFileInfo(p).suffix().toLower();
        if (ext == QLatin1String("chd") || ext == QLatin1String("cue") ||
            ext == QLatin1String("iso") || ext == QLatin1String("rvz") || ext == QLatin1String("gcz")) {
            discs.append(QFileInfo(p).fileName());
        }
    }
    if (discs.size() < 2)
        return {};

    std::sort(discs.begin(), discs.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    const QString m3uPath = gameFolderDir + QLatin1Char('/') + sanitizeSubfolderName(folderTitle) + QStringLiteral(".m3u");
    QSaveFile sf(m3uPath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Text))
        return {};
    for (const QString &d : discs)
        sf.write((d + QLatin1Char('\n')).toUtf8());
    if (!sf.commit())
        return {};
    return m3uPath;
}

void RommDownloadManager::finalizeCompletedJob(RommDownloadJob &job) {
    job.state = RommDownloadState::Verifying;
    job.speedBps = 0.0;
    persistJob(job);
    Q_EMIT jobsChanged();

    // Directory-preserving multi-file jobs (e.g., 1,255-file NFSU2 port): every file was already atomically committed!
    if (job.multiFile && job.preserveSubdirs) {
        QStringList installedPaths = job.installedPaths;
        qint64 totalInstalledBytes = 0;
        QString entryPath;
        QString runtimeZipPath;

        for (const RommFile &rf : job.files) {
            const QString dst = targetPathForPreservedFile(job, rf);
            if (!dst.isEmpty() && QFileInfo::exists(dst)) {
                if (!installedPaths.contains(dst))
                    installedPaths.append(dst);
                totalInstalledBytes += QFileInfo(dst).size();
                if (dst.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive) &&
                    dst.contains(QStringLiteral("/runtime/"), Qt::CaseInsensitive)) {
                    runtimeZipPath = dst;
                }
                if (QFileInfo(dst).fileName().compare(QStringLiteral("SPEED2.EXE"), Qt::CaseInsensitive) == 0) {
                    entryPath = dst;
                }
            }
        }

        // Automatically extract Linux ARM64 runtime archive when downloaded!
        if (job.systemId == QLatin1String("ports") && !runtimeZipPath.isEmpty()) {
            QString stageErr;
            if (!PortManager::stageRuntimeArchive(job.gameRootDir, runtimeZipPath, &stageErr)) {
                job.state = RommDownloadState::Failed;
                job.errorMessage = QStringLiteral("Runtime extraction failed: %1").arg(stageErr);
                persistJob(job);
                const QString jid = job.jobId;
                const int rid = job.romId;
                finishActiveTransferCleanup();
                Q_EMIT jobFailed(jid, rid, job.errorMessage);
                Q_EMIT jobsChanged();
                pumpQueue();
                return;
            }
        }

        // Merge with any previously installed scope for the same romId (e.g., GameDataOnly followed by RuntimeOnly)
        if (m_installed.contains(job.romId)) {
            const RommInstalledRecord prev = m_installed.value(job.romId);
            for (const QString &p : prev.installedPaths) {
                if (QFileInfo::exists(p) && !installedPaths.contains(p)) {
                    installedPaths.append(p);
                    totalInstalledBytes += QFileInfo(p).size();
                }
            }
            if (entryPath.isEmpty() && !prev.entryPath.isEmpty() && QFileInfo::exists(prev.entryPath))
                entryPath = prev.entryPath;
        }

        if (entryPath.isEmpty()) {
            for (const QString &p : installedPaths) {
                if (QFileInfo(p).suffix().compare(QStringLiteral("exe"), Qt::CaseInsensitive) == 0) {
                    entryPath = p;
                    break;
                }
            }
        }
        if (entryPath.isEmpty() && !installedPaths.isEmpty())
            entryPath = installedPaths.first();

        removePersistedJobCompletedIds(job.jobId);
        completeInstalledJob(job, installedPaths, entryPath, totalInstalledBytes);
        return;
    }

    // 1. Streaming hash verification (if RomM provided sha1/md5)
    if (job.multiFile) {
        for (int i = 0; i < job.files.size(); ++i) {
            const RommFile &rf = job.files.at(i);
            const QString part = partPathForJobFile(job.jobId, i);
            const QString expected = !rf.sha1Hash.isEmpty() ? rf.sha1Hash : rf.md5Hash;
            if (!expected.isEmpty() && !verifyFileContentHash(part, expected)) {
                QFile::remove(part);
                job.state = RommDownloadState::Failed;
                job.errorMessage = QStringLiteral("Checksum mismatch on %1").arg(rf.fileName);
                persistJob(job);
                const QString jid = job.jobId;
                const int rid = job.romId;
                finishActiveTransferCleanup();
                Q_EMIT jobFailed(jid, rid, job.errorMessage);
                Q_EMIT jobsChanged();
                pumpQueue();
                return;
            }
        }
    } else if (!job.singleExpectedHash.isEmpty()) {
        const QString part = partPathForJobFile(job.jobId, 0);
        if (!verifyFileContentHash(part, job.singleExpectedHash)) {
            QFile::remove(part);
            job.state = RommDownloadState::Failed;
            job.errorMessage = QStringLiteral("Checksum mismatch on %1").arg(job.singleFileName);
            persistJob(job);
            const QString jid = job.jobId;
            const int rid = job.romId;
            finishActiveTransferCleanup();
            Q_EMIT jobFailed(jid, rid, job.errorMessage);
            Q_EMIT jobsChanged();
            pumpQueue();
            return;
        }
    }

    // 2. Atomic rename() into local platform ROM folder (so Syncthing NEVER sees .part files!)
    QStringList installedPaths;
    QString entryPath;
    qint64 totalInstalledBytes = 0;
    QString moveErr;

    if (job.multiFile && !job.files.isEmpty()) {
        const QString folderName = sanitizeSubfolderName(job.title);
        const QString gameDir = job.destDir + QLatin1Char('/') + folderName;
        QDir().mkpath(gameDir);

        for (int i = 0; i < job.files.size(); ++i) {
            const QString part = partPathForJobFile(job.jobId, i);
            const QString dst = gameDir + QLatin1Char('/') + safeRelativeFileName(job.files.at(i).fileName);
            if (!atomicMoveFile(part, dst, &moveErr)) {
                job.state = RommDownloadState::Failed;
                job.errorMessage = QStringLiteral("Install move failed: %1").arg(moveErr);
                persistJob(job);
                const QString jid = job.jobId;
                const int rid = job.romId;
                finishActiveTransferCleanup();
                Q_EMIT jobFailed(jid, rid, job.errorMessage);
                Q_EMIT jobsChanged();
                pumpQueue();
                return;
            }
            installedPaths.append(dst);
            totalInstalledBytes += QFileInfo(dst).size();
        }
        const QString m3u = maybeCreateMultiDiscM3u(job.systemId, gameDir, job.title, installedPaths);
        if (!m3u.isEmpty()) {
            installedPaths.append(m3u);
            entryPath = m3u;
        } else if (!installedPaths.isEmpty()) {
            // Prefer .cue / .chd / .iso over raw .bin as entry path
            entryPath = installedPaths.first();
            for (const QString &p : installedPaths) {
                const QString ext = QFileInfo(p).suffix().toLower();
                if (ext == QLatin1String("m3u") || ext == QLatin1String("cue") || ext == QLatin1String("chd")) {
                    entryPath = p;
                    break;
                }
            }
        }
    } else {
        const QString part = partPathForJobFile(job.jobId, 0);
        if (needsArchiveExtraction(job.systemId, job.singleFileName)) {
            startArchiveExtraction(job, part);
            return;
        }
        const QString dst = job.destDir + QLatin1Char('/') + safeRelativeFileName(job.singleFileName);
        if (!atomicMoveFile(part, dst, &moveErr)) {
            job.state = RommDownloadState::Failed;
            job.errorMessage = QStringLiteral("Install move failed: %1").arg(moveErr);
            persistJob(job);
            const QString jid = job.jobId;
            const int rid = job.romId;
            finishActiveTransferCleanup();
            Q_EMIT jobFailed(jid, rid, job.errorMessage);
            Q_EMIT jobsChanged();
            pumpQueue();
            return;
        }
        installedPaths.append(dst);
        entryPath = dst;
        totalInstalledBytes = QFileInfo(dst).size();
    }

    completeInstalledJob(job, installedPaths, entryPath, totalInstalledBytes);
}

void RommDownloadManager::startArchiveExtraction(RommDownloadJob &job, const QString &archivePartPath) {
    const QString ext = QFileInfo(job.singleFileName).suffix().toLower();
    QString bin;
    QStringList args;
    const QString stagingDir = downloadsCacheDir() + QStringLiteral("/extract_") + job.jobId;
    QDir(stagingDir).removeRecursively();
    QDir().mkpath(stagingDir);

    if (ext == QLatin1String("zip")) {
        bin = QStandardPaths::findExecutable(QStringLiteral("unzip"));
        if (!bin.isEmpty()) {
            args = {QStringLiteral("-o"), QStringLiteral("-q"), archivePartPath, QStringLiteral("-d"), stagingDir};
        } else {
            bin = QStandardPaths::findExecutable(QStringLiteral("7z"));
            if (!bin.isEmpty())
                args = {QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-o") + stagingDir, archivePartPath};
        }
    } else if (ext == QLatin1String("7z")) {
        bin = QStandardPaths::findExecutable(QStringLiteral("7z"));
        if (bin.isEmpty())
            bin = QStandardPaths::findExecutable(QStringLiteral("7zz"));
        if (!bin.isEmpty())
            args = {QStringLiteral("x"), QStringLiteral("-y"), QStringLiteral("-o") + stagingDir, archivePartPath};
    }

    if (bin.isEmpty()) {
        QDir(stagingDir).removeRecursively();
        job.state = RommDownloadState::Failed;
        job.errorMessage = QStringLiteral("Missing archive extractor for .%1 (install unzip / 7zip)").arg(ext);
        persistJob(job);
        const QString jid = job.jobId;
        const int rid = job.romId;
        finishActiveTransferCleanup();
        Q_EMIT jobFailed(jid, rid, job.errorMessage);
        Q_EMIT jobsChanged();
        pumpQueue();
        return;
    }

    m_extractStagingDir = stagingDir;
    auto *proc = new QProcess(this);
    m_extractProc = proc;
    const QString jid = job.jobId;
    connect(proc, &QProcess::finished, this,
            [this, proc, jid, archivePartPath, stagingDir](int exitCode, QProcess::ExitStatus exitStatus) {
                if (m_extractProc == proc)
                    m_extractProc = nullptr;
                proc->deleteLater();
                finishArchiveExtraction(jid, archivePartPath, stagingDir,
                                        (exitStatus == QProcess::NormalExit) ? exitCode : -1);
            });
    connect(proc, &QProcess::errorOccurred, this,
            [this, proc, jid, archivePartPath, stagingDir](QProcess::ProcessError) {
                if (m_extractProc == proc)
                    m_extractProc = nullptr;
                proc->deleteLater();
                finishArchiveExtraction(jid, archivePartPath, stagingDir, -1);
            });
    proc->start(bin, args);
}

void RommDownloadManager::finishArchiveExtraction(const QString &jobId,
                                                  const QString &archivePartPath,
                                                  const QString &stagingDir,
                                                  int exitCode) {
    if (m_extractStagingDir == stagingDir)
        m_extractStagingDir.clear();

    RommDownloadJob *job = mutableJobById(jobId);
    if (!job || m_activeJobId != jobId || m_activeAbortedByUser) {
        QDir(stagingDir).removeRecursively();
        finishActiveTransferCleanup();
        pumpQueue();
        return;
    }

    auto failExtract = [&](const QString &msg) {
        QDir(stagingDir).removeRecursively();
        job->state = RommDownloadState::Failed;
        job->errorMessage = msg;
        persistJob(*job);
        const int rid = job->romId;
        finishActiveTransferCleanup();
        Q_EMIT jobFailed(jobId, rid, msg);
        Q_EMIT jobsChanged();
        pumpQueue();
    };

    if (exitCode != 0) {
        failExtract(QStringLiteral("Archive extraction failed (exit %1)").arg(exitCode));
        return;
    }

    QSet<QString> allowedExts;
    for (const SystemSpec &sys : defaultSystemSpecs()) {
        if (sys.id == job->systemId) {
            for (const QString &e : sys.extensions)
                allowedExts.insert(e.toLower());
            break;
        }
    }

    const QString stagingCanon = QDir(stagingDir).canonicalPath();
    QStringList extractedFiles;
    QDirIterator it(stagingDir, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo fi = it.fileInfo();
        const QString canon = fi.canonicalFilePath();
        if (canon.isEmpty() || !canon.startsWith(stagingCanon + QLatin1Char('/')))
            continue;
        if (canon.contains(QStringLiteral("/__MACOSX/")) || fi.fileName().startsWith(QLatin1String("._")))
            continue;
        const QString ext = fi.suffix().toLower();
        if (allowedExts.isEmpty() || allowedExts.contains(ext) ||
            ext == QLatin1String("cue") || ext == QLatin1String("bin") || ext == QLatin1String("m3u")) {
            extractedFiles.append(canon);
        }
    }

    if (extractedFiles.isEmpty()) {
        failExtract(QStringLiteral("Archive contained no playable %1 ROM files").arg(job->systemId.toUpper()));
        return;
    }

    std::sort(extractedFiles.begin(), extractedFiles.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    QStringList installedPaths;
    QString entryPath;
    qint64 totalInstalledBytes = 0;
    QString moveErr;

    if (extractedFiles.size() == 1) {
        const QString src = extractedFiles.first();
        const QString dst = job->destDir + QLatin1Char('/') + safeRelativeFileName(QFileInfo(src).fileName());
        if (!atomicMoveFile(src, dst, &moveErr)) {
            failExtract(QStringLiteral("Install move failed: %1").arg(moveErr));
            return;
        }
        installedPaths.append(dst);
        entryPath = dst;
        totalInstalledBytes = QFileInfo(dst).size();
    } else {
        const QString gameDir = job->destDir + QLatin1Char('/') + sanitizeSubfolderName(job->title);
        QDir().mkpath(gameDir);
        for (const QString &src : extractedFiles) {
            const QString dst = gameDir + QLatin1Char('/') + safeRelativeFileName(QFileInfo(src).fileName());
            if (!atomicMoveFile(src, dst, &moveErr)) {
                failExtract(QStringLiteral("Install move failed: %1").arg(moveErr));
                return;
            }
            installedPaths.append(dst);
            totalInstalledBytes += QFileInfo(dst).size();
        }
        const QString m3u = maybeCreateMultiDiscM3u(job->systemId, gameDir, job->title, installedPaths);
        if (!m3u.isEmpty()) {
            installedPaths.append(m3u);
            entryPath = m3u;
        } else {
            entryPath = installedPaths.first();
            for (const QString &p : installedPaths) {
                const QString ext = QFileInfo(p).suffix().toLower();
                if (ext == QLatin1String("m3u") || ext == QLatin1String("cue") || ext == QLatin1String("chd") ||
                    ext == QLatin1String("iso") || ext == QLatin1String("rvz") || ext == QLatin1String("wbfs")) {
                    entryPath = p;
                    break;
                }
            }
        }
    }

    QFile::remove(archivePartPath);
    QDir(stagingDir).removeRecursively();
    completeInstalledJob(*job, installedPaths, entryPath, totalInstalledBytes);
}

void RommDownloadManager::completeInstalledJob(RommDownloadJob &job,
                                               const QStringList &installedPaths,
                                               const QString &entryPath,
                                               qint64 totalInstalledBytes) {
    job.installedPaths = installedPaths;
    job.destEntryPath = entryPath;
    job.bytesReceived = std::max(job.bytesTotal, totalInstalledBytes);
    job.bytesTotal = job.bytesReceived;
    job.state = RommDownloadState::Completed;
    job.errorMessage.clear();
    job.updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
    persistJob(job);

    RommInstalledRecord rec;
    rec.romId = job.romId;
    rec.systemId = job.systemId;
    rec.title = job.title;
    rec.entryPath = entryPath;
    rec.installedPaths = installedPaths;
    rec.totalBytes = totalInstalledBytes;
    rec.installedAtIso = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    m_installed.insert(rec.romId, rec);
    persistInstalledRecord(rec);

    const QString jid = job.jobId;
    const int rid = job.romId;
    finishActiveTransferCleanup();
    Q_EMIT jobProgress(jid, rid, 100, 0.0);
    Q_EMIT jobCompleted(jid, rid, entryPath);
    Q_EMIT jobsChanged();
    pumpQueue();
}

void RommDownloadManager::finishActiveTransferCleanup() {
    if (m_activePartFile.isOpen()) {
        m_activePartFile.flush();
        m_activePartFile.close();
    }
    m_activeJobId.clear();
    m_activeFileResumeOffset = 0;
    m_activeJobPriorFilesBytes = 0;
    m_activeHeaderChecked = false;
    m_activeAbortedByUser = false;
    updateKeepAwake();
}

} // namespace duoretroid
