#pragma once

#include "calibre_models.h"

#include <QString>
#include <QVector>

namespace duoread {

class CalibreConfigStore {
public:
    static QString configDir();
    static QString configPath();
    static QString statePath();
    static QString coverCacheDir();
    static QString offlineBooksDir();
    static QString offlineEpubPath(const QString &bookKey);

    static CalibreConfig loadConfig();
    static bool saveConfig(const CalibreConfig &cfg);

    static QVector<CalibreBook> loadOfflineBooks();
    static bool saveOfflineBook(const CalibreBook &book);
    static bool removeOfflineBook(const QString &bookKey);

    static QVector<ReadBookmark> loadBookmarks(const QString &bookKey = {});
    static bool addBookmark(const ReadBookmark &bm);
    static bool removeBookmark(const QString &bookmarkId);

    static void saveReadingProgress(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead);
    static bool loadReadingProgress(const QString &bookKey, int *chapterOut, double *scrollOut, bool *isReadOut);
};

} // namespace duoread
