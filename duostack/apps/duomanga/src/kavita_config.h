#pragma once

#include "kavita_models.h"

#include <QString>
#include <QVector>

namespace duomanga {

class KavitaConfigStore {
public:
    static QString configPath();
    static QString coverCacheDir();
    static QString offlineRootDir();
    static QString offlineDbPath();
    static QString chapterOfflineDir(const QString &offlineKey);
    static QString chapterCbzPath(const QString &offlineKey);
    static QString offlinePagePath(const QString &offlineDir, int pageIdx);

    // Mangayomi JS plugin per-library storage paths
    static QString jsPluginsRootDir();
    static QString jsLibraryDir(const QString &libraryId);
    static QString jsPluginFile(const QString &libraryId, const QString &extId);
    static QString jsPluginPrefsFile(const QString &libraryId, const QString &extId);
    static QString jsInstalledPluginsFile(const QString &libraryId);
    static QString jsSavedMangaFile(const QString &libraryId);

    static KavitaConfig load();
    static bool save(const KavitaConfig &cfg);

    static QVector<KavitaChapter> loadOfflineChapters();
    static bool saveOfflineChapter(const KavitaChapter &chapter);
    static bool removeOfflineChapter(const QString &offlineKey);
    static QPair<int, qint64> offlineStorageForSeries(const QString &seriesTitle);
    static int removeOfflineChaptersForSeries(const QString &seriesTitle);

    // Mangayomi JS plugin persistence
    static QVector<MangaExtensionMeta> loadInstalledJsPlugins(const QString &libraryId);
    static bool saveInstalledJsPlugins(const QString &libraryId, const QVector<MangaExtensionMeta> &plugins);
    static QVector<KavitaSeries> loadSavedJsManga(const QString &libraryId);
    static bool saveJsManga(const QString &libraryId, const KavitaSeries &series);
    static bool removeJsManga(const QString &libraryId, const QString &extKey);
};

} // namespace duomanga
