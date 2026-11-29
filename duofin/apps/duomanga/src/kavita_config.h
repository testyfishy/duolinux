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
    static QString chapterOfflineDir(const QString &offlineKey);
    static QString offlinePagePath(const QString &offlineDir, int pageIdx);

    static KavitaConfig load();
    static bool save(const KavitaConfig &cfg);

    static QVector<KavitaChapter> loadOfflineChapters();
    static bool saveOfflineChapter(const KavitaChapter &chapter);
    static bool removeOfflineChapter(const QString &offlineKey);
};

} // namespace duomanga
