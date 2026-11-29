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
            const QString mt = obj.value(QStringLiteral("musicSubTab")).toString().trimmed();
            if (mt == QLatin1String("library") || mt == QLatin1String("albums") || mt == QLatin1String("playlists"))
                cfg.musicSubTab = mt;
            cfg.backgroundMusicLidClosed = obj.value(QStringLiteral("backgroundMusicLidClosed")).toBool(true);
            cfg.cinemaDimHardwareBacklight = obj.value(QStringLiteral("cinemaDimHardwareBacklight")).toBool(true);
            cfg.cinemaDimHoldToUnlock = obj.value(QStringLiteral("cinemaDimHoldToUnlock")).toBool(true);
            cfg.cinemaDimShowDetails = obj.value(QStringLiteral("cinemaDimShowDetails")).toBool(true);
            cfg.stopReturnsToLastSpot = obj.value(QStringLiteral("stopReturnsToLastSpot")).toBool(true);
            if (obj.contains(QStringLiteral("preferredAudioLang")))
                cfg.preferredAudioLang = obj.value(QStringLiteral("preferredAudioLang")).toString().trimmed().toLower();
            if (obj.contains(QStringLiteral("secondaryAudioLang")))
                cfg.secondaryAudioLang = obj.value(QStringLiteral("secondaryAudioLang")).toString().trimmed().toLower();
            if (obj.contains(QStringLiteral("preferredSubtitleLang")))
                cfg.preferredSubtitleLang = obj.value(QStringLiteral("preferredSubtitleLang")).toString().trimmed().toLower();
            const QString sm = obj.value(QStringLiteral("subtitleMode")).toString().trimmed().toLower();
            if (sm == QLatin1String("smart") || sm == QLatin1String("always") ||
                sm == QLatin1String("off") || sm == QLatin1String("default")) {
                cfg.subtitleMode = sm;
            }
            cfg.hapticsEnabled = obj.value(QStringLiteral("hapticsEnabled")).toBool(true);
            const QString apn = obj.value(QStringLiteral("autoPlayNextMode")).toString().trimmed().toLower();
            if (apn == QLatin1String("countdown") || apn == QLatin1String("immediate") ||
                apn == QLatin1String("off")) {
                cfg.autoPlayNextMode = apn;
            }
            cfg.maxBitrateMbps = std::clamp(obj.value(QStringLiteral("maxBitrateMbps")).toInt(10), 0, 200);
            cfg.subtitleScale = std::clamp(obj.value(QStringLiteral("subtitleScale")).toDouble(1.0), 0.4, 3.0);
            cfg.defaultVolume = std::clamp(obj.value(QStringLiteral("defaultVolume")).toInt(100), 0, 100);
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
    obj.insert(QStringLiteral("musicSubTab"), cfg.musicSubTab);
    obj.insert(QStringLiteral("backgroundMusicLidClosed"), cfg.backgroundMusicLidClosed);
    obj.insert(QStringLiteral("cinemaDimHardwareBacklight"), cfg.cinemaDimHardwareBacklight);
    obj.insert(QStringLiteral("cinemaDimHoldToUnlock"), cfg.cinemaDimHoldToUnlock);
    obj.insert(QStringLiteral("cinemaDimShowDetails"), cfg.cinemaDimShowDetails);
    obj.insert(QStringLiteral("stopReturnsToLastSpot"), cfg.stopReturnsToLastSpot);
    obj.insert(QStringLiteral("preferredAudioLang"), cfg.preferredAudioLang);
    obj.insert(QStringLiteral("secondaryAudioLang"), cfg.secondaryAudioLang);
    obj.insert(QStringLiteral("preferredSubtitleLang"), cfg.preferredSubtitleLang);
    obj.insert(QStringLiteral("subtitleMode"), cfg.subtitleMode);
    obj.insert(QStringLiteral("hapticsEnabled"), cfg.hapticsEnabled);
    obj.insert(QStringLiteral("autoPlayNextMode"), cfg.autoPlayNextMode);
    obj.insert(QStringLiteral("maxBitrateMbps"), cfg.maxBitrateMbps);
    obj.insert(QStringLiteral("subtitleScale"), cfg.subtitleScale);
    obj.insert(QStringLiteral("defaultVolume"), cfg.defaultVolume);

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
