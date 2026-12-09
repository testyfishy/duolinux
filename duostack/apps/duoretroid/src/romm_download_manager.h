#pragma once

#include "duo_sqlite_store.h"
#include "romm_client.h"
#include "romm_models.h"

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVector>

class QNetworkReply;
class QProcess;
class QTimer;

namespace duoshared {
class DuoScreenInhibitor;
} // namespace duoshared

namespace duoretroid {

class RommDownloadManager : public QObject {
    Q_OBJECT
public:
    explicit RommDownloadManager(RommClient *client,
                                 duoshared::DuoSqliteStore *store,
                                 QObject *parent = nullptr);
    ~RommDownloadManager() override;

    static QString downloadsCacheDir();

    void setLocalPlatformDirOverrides(const QHash<QString, QString> &overrides);
    void setBaseRomsDir(const QString &romsDir);
    void loadPersistedState();

    // Enqueue single-file or multi-file RomM ROM download (fetches /api/roms/{id} first if multi-file files[] missing)
    QString enqueueDownload(const RommRomItem &rom,
                            RommDownloadScope scope = RommDownloadScope::All,
                            bool skipAndroidApks = true);
    void pauseJob(const QString &jobId);
    void resumeJob(const QString &jobId);
    void cancelJob(const QString &jobId);
    void retryJob(const QString &jobId);

    // Local downloaded index + eviction (reclaims ROM disk space while preserving cloud catalog & saves)
    bool isRomInstalledLocally(int romId) const;
    RommInstalledRecord installedRecord(int romId) const;
    QVector<RommInstalledRecord> allInstalledRecords() const;
    bool evictRom(int romId, QString *errOut = nullptr);

    QVector<RommDownloadJob> jobs() const { return m_jobs; }
    const RommDownloadJob *findJobById(const QString &jobId) const;
    const RommDownloadJob *findActiveOrQueuedJobForRom(int romId) const;
    int activeOrQueuedCount() const;

    // Helpers exposed for selftest verification
    static bool checkFreeSpacePreflight(const QString &dirPath, qint64 requiredBytes, qint64 marginBytes, qint64 *availBytesOut = nullptr);
    static QString sanitizeSubfolderName(const QString &raw);
    static bool needsArchiveExtraction(const QString &systemId, const QString &fileName);
    static QString computeCommonRomPathPrefix(const RommRomItem &rom);
    static QString normalizeRelativePortFilePath(const RommFile &file,
                                                 const QString &romPathPrefix,
                                                 bool *isRuntimeOut = nullptr);
    static QVector<RommFile> filterFilesForScope(const QVector<RommFile> &allFiles,
                                                 const QString &romPathPrefix,
                                                 RommDownloadScope scope,
                                                 bool skipAndroidApks = true);
    static QString targetPathForPreservedFile(const RommDownloadJob &job, const RommFile &file);

Q_SIGNALS:
    void jobsChanged();
    void jobProgress(const QString &jobId, int romId, int percent, double speedBps);
    void jobCompleted(const QString &jobId, int romId, const QString &destEntryPath);
    void jobFailed(const QString &jobId, int romId, const QString &errorMessage);
    void romEvicted(int romId);

private:
    RommClient *m_client = nullptr;
    duoshared::DuoSqliteStore *m_store = nullptr;
    duoshared::DuoScreenInhibitor *m_inhibitor = nullptr;
    QString m_baseRomsDir;
    QHash<QString, QString> m_platformDirOverrides;

    QVector<RommDownloadJob> m_jobs;
    QHash<int, RommInstalledRecord> m_installed;
    QHash<QString, QSet<int>> m_completedFileIds;

    QString m_activeJobId;
    QPointer<QNetworkReply> m_activeReply;
    QPointer<QProcess> m_extractProc;
    QString m_extractStagingDir;
    QFile m_activePartFile;
    qint64 m_activeFileResumeOffset = 0;
    qint64 m_activeJobPriorFilesBytes = 0;
    bool m_activeHeaderChecked = false;
    bool m_activeAbortedByUser = false;
    QElapsedTimer m_speedTimer;
    qint64 m_speedBytesWindow = 0;
    QTimer *m_retryTimer = nullptr;

    RommDownloadJob *mutableJobById(const QString &jobId);
    QString resolveDestDirForSystem(const QString &systemId) const;
    QString partPathForJobFile(const QString &jobId, int fileIndex) const;
    void persistJob(const RommDownloadJob &job);
    void removePersistedJob(const QString &jobId);
    void persistJobCompletedIds(const QString &jobId);
    void removePersistedJobCompletedIds(const QString &jobId);
    void persistInstalledRecord(const RommInstalledRecord &rec);
    void removePersistedInstalledRecord(int romId);
    bool commitPreservedCurrentFile(RommDownloadJob &job, const QString &partPath, QString *errOut);
    void advanceAfterFileCompleted(RommDownloadJob &job);

    void pumpQueue();
    void startJob(RommDownloadJob &job);
    void startCurrentFileTransfer(RommDownloadJob &job);
    void handleReplyMetaData();
    void handleReplyReadyRead();
    void handleReplyFinished();
    void finalizeCompletedJob(RommDownloadJob &job);
    void startArchiveExtraction(RommDownloadJob &job, const QString &archivePartPath);
    void finishArchiveExtraction(const QString &jobId, const QString &archivePartPath, const QString &stagingDir, int exitCode);
    void completeInstalledJob(RommDownloadJob &job, const QStringList &installedPaths, const QString &entryPath, qint64 totalInstalledBytes);
    void finishActiveTransferCleanup();
    void updateKeepAwake();
    bool atomicMoveFile(const QString &srcPath, const QString &dstPath, QString *errOut) const;
    static QString maybeCreateMultiDiscM3u(const QString &systemId,
                                           const QString &gameFolderDir,
                                           const QString &folderTitle,
                                           const QStringList &installedFiles);
};

} // namespace duoretroid
