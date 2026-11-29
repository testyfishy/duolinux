#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

namespace duofin {

QString ConfigStore::configPath() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.config");
    return base + QStringLiteral("/duofin/config.json");
}

QString ConfigStore::cacheDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.cache");
    return base + QStringLiteral("/duofin/images");
}

AppConfig ConfigStore::load() {
    AppConfig cfg;
    QFile f(configPath());
    if (f.open(QIODevice::ReadOnly)) {
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject()) {
            const auto obj = doc.object();
            cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString().trimmed();
            cfg.accessToken = obj.value(QStringLiteral("accessToken")).toString().trimmed();
            cfg.userId = obj.value(QStringLiteral("userId")).toString().trimmed();
            cfg.userName = obj.value(QStringLiteral("userName")).toString().trimmed();
            cfg.deviceId = obj.value(QStringLiteral("deviceId")).toString().trimmed();
            const QString hw = obj.value(QStringLiteral("hwdecMode")).toString().trimmed();
            if (hw == QLatin1String("auto-safe") || hw == QLatin1String("v4l2m2m-copy") ||
                hw == QLatin1String("no")) {
                cfg.hwdecMode = hw;
            }
            const QString tm = obj.value(QStringLiteral("themeMode")).toString().trimmed();
            if (tm == QLatin1String("amoled") || tm == QLatin1String("midnight"))
                cfg.themeMode = tm;
            const QString vm = obj.value(QStringLiteral("libraryViewMode")).toString().trimmed();
            if (vm == QLatin1String("cards") || vm == QLatin1String("compact") || vm == QLatin1String("list"))
                cfg.libraryViewMode = vm;
            cfg.maxBitrateMbps = std::clamp(obj.value(QStringLiteral("maxBitrateMbps")).toInt(0), 0, 200);
            cfg.subtitleScale = std::clamp(obj.value(QStringLiteral("subtitleScale")).toDouble(1.0), 0.4, 3.0);
            cfg.defaultVolume = std::clamp(obj.value(QStringLiteral("defaultVolume")).toInt(100), 0, 100);
            cfg.mirrorTopOnKeyboard = obj.value(QStringLiteral("mirrorTopOnKeyboard")).toBool(true);
        }
    }

    if (cfg.deviceId.isEmpty()) {
        cfg.deviceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        save(cfg);
    }
    return cfg;
}

bool ConfigStore::save(const AppConfig &cfg) {
    const QString path = configPath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("accessToken"), cfg.accessToken);
    obj.insert(QStringLiteral("userId"), cfg.userId);
    obj.insert(QStringLiteral("userName"), cfg.userName);
    obj.insert(QStringLiteral("deviceId"), cfg.deviceId);
    obj.insert(QStringLiteral("hwdecMode"), cfg.hwdecMode);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("libraryViewMode"), cfg.libraryViewMode);
    obj.insert(QStringLiteral("maxBitrateMbps"), cfg.maxBitrateMbps);
    obj.insert(QStringLiteral("subtitleScale"), cfg.subtitleScale);
    obj.insert(QStringLiteral("defaultVolume"), cfg.defaultVolume);
    obj.insert(QStringLiteral("mirrorTopOnKeyboard"), cfg.mirrorTopOnKeyboard);

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    out.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!out.commit())
        return false;

    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

} // namespace duofin
