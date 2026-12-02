#include "spot_config.h"
#include "duo_paths.h"
#include "duo_theme.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace duospot {

QString SpotConfigStore::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duospot"));
}

QString SpotConfigStore::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString SpotConfigStore::coverCacheDir() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duospot")) + QStringLiteral("/covers");
    QDir().mkpath(d);
    return d;
}

SpotConfig SpotConfigStore::loadConfig() {
    SpotConfig cfg;
    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return cfg;
    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    if (obj.isEmpty())
        return cfg;
    cfg.apiBaseUrl = obj.value(QStringLiteral("apiBaseUrl")).toString(cfg.apiBaseUrl);
    cfg.accountsBaseUrl = obj.value(QStringLiteral("accountsBaseUrl")).toString();
    cfg.clientId = obj.value(QStringLiteral("clientId")).toString();
    cfg.oauthRedirectUri = obj.value(QStringLiteral("oauthRedirectUri")).toString(cfg.oauthRedirectUri);
    cfg.accessToken = obj.value(QStringLiteral("accessToken")).toString();
    cfg.refreshToken = obj.value(QStringLiteral("refreshToken")).toString();
    cfg.tokenExpiresAtEpoch = obj.value(QStringLiteral("tokenExpiresAtEpoch")).toInteger(0);
    cfg.userDisplayName = obj.value(QStringLiteral("userDisplayName")).toString();
    cfg.preferredDeviceId = obj.value(QStringLiteral("preferredDeviceId")).toString();
    cfg.themeMode = duoshared::themeModeKey(duoshared::parseThemeMode(
        obj.value(QStringLiteral("themeMode")).toString(cfg.themeMode)));
    cfg.volume = std::clamp(obj.value(QStringLiteral("volume")).toInt(cfg.volume), 0, 100);
    cfg.mirrorOskToTop = obj.value(QStringLiteral("mirrorOskToTop")).toBool(true);
    cfg.shuffle = obj.value(QStringLiteral("shuffle")).toBool(false);
    cfg.repeatTrack = obj.value(QStringLiteral("repeatTrack")).toBool(false);
    cfg.useConnectControl = obj.value(QStringLiteral("useConnectControl")).toBool(true);
    return cfg;
}

bool SpotConfigStore::saveConfig(const SpotConfig &cfg) {
    const QString dir = QFileInfo(configPath()).absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    QJsonObject obj;
    obj.insert(QStringLiteral("apiBaseUrl"), cfg.apiBaseUrl);
    obj.insert(QStringLiteral("accountsBaseUrl"), cfg.accountsBaseUrl);
    obj.insert(QStringLiteral("clientId"), cfg.clientId);
    obj.insert(QStringLiteral("oauthRedirectUri"), cfg.oauthRedirectUri);
    obj.insert(QStringLiteral("accessToken"), cfg.accessToken);
    obj.insert(QStringLiteral("refreshToken"), cfg.refreshToken);
    obj.insert(QStringLiteral("tokenExpiresAtEpoch"), static_cast<qint64>(cfg.tokenExpiresAtEpoch));
    obj.insert(QStringLiteral("userDisplayName"), cfg.userDisplayName);
    obj.insert(QStringLiteral("preferredDeviceId"), cfg.preferredDeviceId);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("volume"), cfg.volume);
    obj.insert(QStringLiteral("mirrorOskToTop"), cfg.mirrorOskToTop);
    obj.insert(QStringLiteral("shuffle"), cfg.shuffle);
    obj.insert(QStringLiteral("repeatTrack"), cfg.repeatTrack);
    obj.insert(QStringLiteral("useConnectControl"), cfg.useConnectControl);

    QSaveFile f(configPath());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented)) < 0)
        return false;
    return f.commit();
}

} // namespace duospot
