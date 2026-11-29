#include "tube_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <algorithm>

namespace duotube {

namespace {

QJsonObject readJson(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeJson(const QString &path, const QJsonObject &obj, bool secret = false) {
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    if (secret)
        f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented)) >= 0;
}

} // namespace

QString TubeConfigStore::configDir() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/duotube");
}

QString TubeConfigStore::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString TubeConfigStore::statePath() {
    return configDir() + QStringLiteral("/queue_state.json");
}

QString TubeConfigStore::coverCacheDir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/duotube/covers");
    QDir().mkpath(d);
    return d;
}

TubeConfig TubeConfigStore::loadConfig() {
    TubeConfig cfg;
    const QJsonObject obj = readJson(configPath());
    if (obj.isEmpty())
        return cfg;
    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    cfg.backendMode = obj.value(QStringLiteral("backendMode")).toString(cfg.backendMode);
    cfg.profileLabel = obj.value(QStringLiteral("profileLabel")).toString(cfg.profileLabel);
    cfg.region = obj.value(QStringLiteral("region")).toString(cfg.region);
    cfg.themeMode = obj.value(QStringLiteral("themeMode")).toString(cfg.themeMode);
    cfg.volume = std::clamp(obj.value(QStringLiteral("volume")).toInt(cfg.volume), 0, 100);
    cfg.mirrorOskToTop = obj.value(QStringLiteral("mirrorOskToTop")).toBool(true);
    cfg.shuffle = obj.value(QStringLiteral("shuffle")).toBool(false);
    cfg.repeatOne = obj.value(QStringLiteral("repeatOne")).toBool(false);
    return cfg;
}

bool TubeConfigStore::saveConfig(const TubeConfig &cfg) {
    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("backendMode"), cfg.backendMode);
    obj.insert(QStringLiteral("profileLabel"), cfg.profileLabel);
    obj.insert(QStringLiteral("region"), cfg.region);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("volume"), cfg.volume);
    obj.insert(QStringLiteral("mirrorOskToTop"), cfg.mirrorOskToTop);
    obj.insert(QStringLiteral("shuffle"), cfg.shuffle);
    obj.insert(QStringLiteral("repeatOne"), cfg.repeatOne);
    return writeJson(configPath(), obj, true);
}

QVector<TubeTrack> TubeConfigStore::loadSavedQueue() {
    QVector<TubeTrack> out;
    const QJsonObject root = readJson(statePath());
    const QJsonArray arr = root.value(QStringLiteral("queue")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        TubeTrack t;
        t.id = o.value(QStringLiteral("id")).toString();
        t.title = o.value(QStringLiteral("title")).toString();
        t.artist = o.value(QStringLiteral("artist")).toString();
        t.album = o.value(QStringLiteral("album")).toString();
        t.artworkUrl = o.value(QStringLiteral("artworkUrl")).toString();
        t.durationSeconds = o.value(QStringLiteral("durationSeconds")).toDouble(0.0);
        if (!t.id.isEmpty())
            out.append(t);
    }
    return out;
}

int TubeConfigStore::loadSavedQueueIndex() {
    return std::max(0, readJson(statePath()).value(QStringLiteral("currentIndex")).toInt(0));
}

bool TubeConfigStore::saveQueue(const QVector<TubeTrack> &queue, int currentIndex) {
    QJsonArray arr;
    for (const auto &t : queue) {
        QJsonObject o;
        o.insert(QStringLiteral("id"), t.id);
        o.insert(QStringLiteral("title"), t.title);
        o.insert(QStringLiteral("artist"), t.artist);
        o.insert(QStringLiteral("album"), t.album);
        o.insert(QStringLiteral("artworkUrl"), t.artworkUrl);
        o.insert(QStringLiteral("durationSeconds"), t.durationSeconds);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("currentIndex"), std::max(0, currentIndex));
    root.insert(QStringLiteral("queue"), arr);
    return writeJson(statePath(), root);
}

} // namespace duotube
