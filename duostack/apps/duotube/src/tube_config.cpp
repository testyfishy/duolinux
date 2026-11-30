#include "tube_config.h"
#include "duo_paths.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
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
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (f.write(data) != data.size() || !f.commit())
        return false;
    if (secret)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

int clampMaxHeight(int h) {
    if (h <= 360) return 360;
    if (h <= 480) return 480;
    if (h <= 720) return 720;
    return 1080;
}

} // namespace

QString TubeConfigStore::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duotube"));
}

QString TubeConfigStore::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString TubeConfigStore::statePath() {
    return configDir() + QStringLiteral("/queue_state.json");
}

QString TubeConfigStore::subscriptionsPath() {
    return configDir() + QStringLiteral("/subscriptions.json");
}

QString TubeConfigStore::playlistsPath() {
    return configDir() + QStringLiteral("/playlists.json");
}

QString TubeConfigStore::coverCacheDir() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duotube")) + QStringLiteral("/covers");
    QDir().mkpath(d);
    return d;
}

TubeConfig TubeConfigStore::loadConfig() {
    TubeConfig cfg;
    const QJsonObject obj = readJson(configPath());
    if (obj.isEmpty())
        return cfg;
    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    if (obj.contains(QStringLiteral("fallbackServers"))) {
        cfg.fallbackServers.clear();
        for (const QJsonValue &v : obj.value(QStringLiteral("fallbackServers")).toArray()) {
            const QString s = v.toString().trimmed();
            if (!s.isEmpty() && !cfg.fallbackServers.contains(s))
                cfg.fallbackServers.append(s);
        }
    }
    cfg.backendMode = obj.value(QStringLiteral("backendMode")).toString(cfg.backendMode);
    const QString flav = obj.value(QStringLiteral("apiFlavor")).toString(cfg.apiFlavor).trimmed().toLower();
    if (flav == QLatin1String("invidious") || flav == QLatin1String("companion"))
        cfg.apiFlavor = flav;
    else
        cfg.apiFlavor = QStringLiteral("piped");
    cfg.profileLabel = obj.value(QStringLiteral("profileLabel")).toString(cfg.profileLabel);
    cfg.region = obj.value(QStringLiteral("region")).toString(cfg.region);
    cfg.themeMode = obj.value(QStringLiteral("themeMode")).toString(cfg.themeMode);
    const QString hw = obj.value(QStringLiteral("hwdecMode")).toString(cfg.hwdecMode).trimmed();
    if (hw == QLatin1String("auto-safe") || hw == QLatin1String("v4l2m2m-copy") || hw == QLatin1String("no"))
        cfg.hwdecMode = hw;
    const QString sb = obj.value(QStringLiteral("sponsorBlockServer")).toString().trimmed();
    if (!sb.isEmpty())
        cfg.sponsorBlockServer = sb;
    if (obj.contains(QStringLiteral("poTokenServer")))
        cfg.poTokenServer = obj.value(QStringLiteral("poTokenServer")).toString().trimmed();
    if (obj.contains(QStringLiteral("playerClients"))) {
        QStringList clients;
        for (const QJsonValue &v : obj.value(QStringLiteral("playerClients")).toArray()) {
            const QString c = v.toString().trimmed();
            if (!c.isEmpty())
                clients.append(c);
        }
        if (!clients.isEmpty())
            cfg.playerClients = clients;
    }
    if (obj.contains(QStringLiteral("rssFeedBaseUrl"))) {
        const QString rss = obj.value(QStringLiteral("rssFeedBaseUrl")).toString().trimmed();
        if (!rss.isEmpty())
            cfg.rssFeedBaseUrl = rss;
    }
    cfg.cookiesFile = obj.value(QStringLiteral("cookiesFile")).toString().trimmed();
    cfg.upstreamUpdateUrl = obj.value(QStringLiteral("upstreamUpdateUrl")).toString().trimmed();
    cfg.volume = std::clamp(obj.value(QStringLiteral("volume")).toInt(cfg.volume), 0, 100);
    cfg.maxVideoHeight = clampMaxHeight(obj.value(QStringLiteral("maxVideoHeight")).toInt(cfg.maxVideoHeight));
    cfg.musicOnlyMode = obj.value(QStringLiteral("musicOnlyMode")).toBool(cfg.musicOnlyMode);
    cfg.sponsorBlockEnabled = obj.value(QStringLiteral("sponsorBlockEnabled")).toBool(cfg.sponsorBlockEnabled);
    cfg.useRssChannelFastPath = obj.value(QStringLiteral("useRssChannelFastPath")).toBool(cfg.useRssChannelFastPath);
    cfg.mirrorOskToTop = obj.value(QStringLiteral("mirrorOskToTop")).toBool(true);
    cfg.shuffle = obj.value(QStringLiteral("shuffle")).toBool(false);
    cfg.repeatOne = obj.value(QStringLiteral("repeatOne")).toBool(false);
    return cfg;
}

bool TubeConfigStore::saveConfig(const TubeConfig &cfg) {
    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    QJsonArray fbArr;
    for (const QString &s : cfg.fallbackServers) {
        if (!s.trimmed().isEmpty())
            fbArr.append(s.trimmed());
    }
    obj.insert(QStringLiteral("fallbackServers"), fbArr);
    obj.insert(QStringLiteral("backendMode"), cfg.backendMode);
    obj.insert(QStringLiteral("apiFlavor"), cfg.apiFlavor);
    obj.insert(QStringLiteral("profileLabel"), cfg.profileLabel);
    obj.insert(QStringLiteral("region"), cfg.region);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("hwdecMode"), cfg.hwdecMode);
    obj.insert(QStringLiteral("sponsorBlockServer"), cfg.sponsorBlockServer);
    obj.insert(QStringLiteral("poTokenServer"), cfg.poTokenServer);
    QJsonArray clientArr;
    for (const QString &c : cfg.playerClients) {
        if (!c.trimmed().isEmpty())
            clientArr.append(c.trimmed());
    }
    obj.insert(QStringLiteral("playerClients"), clientArr);
    obj.insert(QStringLiteral("rssFeedBaseUrl"), cfg.rssFeedBaseUrl);
    if (!cfg.cookiesFile.isEmpty())
        obj.insert(QStringLiteral("cookiesFile"), cfg.cookiesFile);
    if (!cfg.upstreamUpdateUrl.isEmpty())
        obj.insert(QStringLiteral("upstreamUpdateUrl"), cfg.upstreamUpdateUrl);
    obj.insert(QStringLiteral("volume"), cfg.volume);
    obj.insert(QStringLiteral("maxVideoHeight"), clampMaxHeight(cfg.maxVideoHeight));
    obj.insert(QStringLiteral("musicOnlyMode"), cfg.musicOnlyMode);
    obj.insert(QStringLiteral("sponsorBlockEnabled"), cfg.sponsorBlockEnabled);
    obj.insert(QStringLiteral("useRssChannelFastPath"), cfg.useRssChannelFastPath);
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
        t.channelId = o.value(QStringLiteral("channelId")).toString();
        t.channelUrl = o.value(QStringLiteral("channelUrl")).toString();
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
        o.insert(QStringLiteral("channelId"), t.channelId);
        o.insert(QStringLiteral("channelUrl"), t.channelUrl);
        o.insert(QStringLiteral("album"), t.album);
        o.insert(QStringLiteral("artworkUrl"), t.artworkUrl);
        o.insert(QStringLiteral("durationSeconds"), t.durationSeconds);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("currentIndex"), std::max(0, currentIndex));
    root.insert(QStringLiteral("queue"), arr);
    return writeJson(statePath(), root, false);
}

QVector<TubeChannel> TubeConfigStore::loadSubscriptions() {
    QVector<TubeChannel> out;
    const QJsonObject root = readJson(subscriptionsPath());
    const QJsonArray arr = root.value(QStringLiteral("subscriptions")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        TubeChannel ch;
        ch.id = o.value(QStringLiteral("id")).toString().trimmed();
        ch.name = o.value(QStringLiteral("name")).toString().trimmed();
        ch.url = o.value(QStringLiteral("url")).toString().trimmed();
        ch.avatarUrl = o.value(QStringLiteral("avatarUrl")).toString().trimmed();
        if (!ch.id.isEmpty() && !ch.name.isEmpty())
            out.append(ch);
    }
    return out;
}

bool TubeConfigStore::saveSubscriptions(const QVector<TubeChannel> &subs) {
    QJsonArray arr;
    for (const auto &ch : subs) {
        if (ch.id.isEmpty() || ch.name.isEmpty())
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("id"), ch.id);
        o.insert(QStringLiteral("name"), ch.name);
        o.insert(QStringLiteral("url"), ch.url);
        o.insert(QStringLiteral("avatarUrl"), ch.avatarUrl);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("subscriptions"), arr);
    return writeJson(subscriptionsPath(), root, false);
}

QVector<TubePlaylist> TubeConfigStore::loadPlaylists() {
    QVector<TubePlaylist> out;
    const QJsonObject root = readJson(playlistsPath());
    const QJsonArray arr = root.value(QStringLiteral("playlists")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject po = v.toObject();
        TubePlaylist pl;
        pl.id = po.value(QStringLiteral("id")).toString().trimmed();
        pl.name = po.value(QStringLiteral("name")).toString().trimmed();
        pl.thumbnailUrl = po.value(QStringLiteral("thumbnailUrl")).toString().trimmed();
        for (const QJsonValue &tv : po.value(QStringLiteral("tracks")).toArray()) {
            const QJsonObject o = tv.toObject();
            TubeTrack t;
            t.id = o.value(QStringLiteral("id")).toString();
            t.title = o.value(QStringLiteral("title")).toString();
            t.artist = o.value(QStringLiteral("artist")).toString();
            t.channelId = o.value(QStringLiteral("channelId")).toString();
            t.channelUrl = o.value(QStringLiteral("channelUrl")).toString();
            t.artworkUrl = o.value(QStringLiteral("artworkUrl")).toString();
            t.durationSeconds = o.value(QStringLiteral("durationSeconds")).toDouble(0.0);
            if (!t.id.isEmpty())
                pl.tracks.append(t);
        }
        pl.trackCount = po.value(QStringLiteral("trackCount")).toInt(pl.tracks.size());
        if (pl.tracks.size() > pl.trackCount)
            pl.trackCount = pl.tracks.size();
        if (!pl.id.isEmpty() && !pl.name.isEmpty())
            out.append(pl);
    }
    return out;
}

bool TubeConfigStore::savePlaylists(const QVector<TubePlaylist> &playlists) {
    QJsonArray arr;
    for (const auto &pl : playlists) {
        if (pl.id.isEmpty() || pl.name.isEmpty())
            continue;
        QJsonObject po;
        po.insert(QStringLiteral("id"), pl.id);
        po.insert(QStringLiteral("name"), pl.name);
        po.insert(QStringLiteral("thumbnailUrl"), pl.thumbnailUrl);
        po.insert(QStringLiteral("trackCount"), std::max(pl.trackCount, static_cast<int>(pl.tracks.size())));
        QJsonArray tarr;
        for (const auto &t : pl.tracks) {
            if (t.id.isEmpty())
                continue;
            QJsonObject to;
            to.insert(QStringLiteral("id"), t.id);
            to.insert(QStringLiteral("title"), t.title);
            to.insert(QStringLiteral("artist"), t.artist);
            to.insert(QStringLiteral("channelId"), t.channelId);
            to.insert(QStringLiteral("channelUrl"), t.channelUrl);
            to.insert(QStringLiteral("artworkUrl"), t.artworkUrl);
            to.insert(QStringLiteral("durationSeconds"), t.durationSeconds);
            tarr.append(to);
        }
        po.insert(QStringLiteral("tracks"), tarr);
        arr.append(po);
    }
    QJsonObject root;
    root.insert(QStringLiteral("playlists"), arr);
    return writeJson(playlistsPath(), root, false);
}

} // namespace duotube
