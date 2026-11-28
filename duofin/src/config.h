#pragma once

#include "models.h"

namespace duofin {

class ConfigStore {
public:
    static QString configPath();
    static QString cacheDir();
    static AppConfig load();
    static bool save(const AppConfig &cfg);
};

} // namespace duofin
