#pragma once

#include "abs_models.h"

namespace duobooks {

class AbsConfigStore {
public:
    static QString configPath();
    static QString cacheDir();
    static QString offlineBaseDir();
    static QString bookOfflineDir(const QString &itemId);

    static AbsConfig load();
    static bool save(const AbsConfig &cfg);

    static bool saveOfflineBook(const AbsBookItem &book);
    static QVector<AbsBookItem> loadOfflineBooks();
    static bool isOfflineBookComplete(const QString &itemId);
    static bool removeOfflineBook(const QString &itemId);
};

} // namespace duobooks
