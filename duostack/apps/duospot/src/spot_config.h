#pragma once

#include "spot_models.h"

#include <QString>

namespace duospot {

class SpotConfigStore {
public:
    static QString configDir();
    static QString configPath();
    static QString coverCacheDir();

    static SpotConfig loadConfig();
    static bool saveConfig(const SpotConfig &cfg);
};

} // namespace duospot
