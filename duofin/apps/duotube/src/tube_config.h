#pragma once

#include "tube_models.h"

#include <QString>
#include <QVector>

namespace duotube {

class TubeConfigStore {
public:
    static QString configDir();
    static QString configPath();
    static QString coverCacheDir();
    static QString statePath();

    static TubeConfig loadConfig();
    static bool saveConfig(const TubeConfig &cfg);

    static QVector<TubeTrack> loadSavedQueue();
    static bool saveQueue(const QVector<TubeTrack> &queue, int currentIndex);
    static int loadSavedQueueIndex();
};

} // namespace duotube
