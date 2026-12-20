#include "tube_config.h"
#include "duo_paths.h"
#include "duo_theme.h"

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

QStringList readStringList(const QJsonObject &obj, const QString &key) {
    QStringList out;
    for (const QJsonValue &v : obj.value(key).toArray()) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty() && !out.contains(s, Qt::CaseInsensitive))
            out.append(s);
    }
    return out;
}

QJsonArray toJsonArray(const QStringList &list) {
    QJsonArray arr;
    for (const QString &s : list) {
        if (!s.trimmed().isEmpty())
            arr.append(s.trimmed());
    }
    return arr;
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

    const int savedVersion = obj.value(QStringLiteral("configVersion")).toInt(1);
    cfg.configVersion = TubeConfig::kCurrentConfigVersion;

    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    if (obj.contains(QStringLiteral("fallbackServers")))
        cfg.fallbackServers = readStringList(obj, QStringLiteral("fallbackServers"));

    const QString rawBackend = obj.value(QStringLiteral("backendMode")).toString(cfg.backendMode);
    cfg.backendMode = backendModeKey(parseBackendMode(rawBackend));
    // Migrate v1 empty-server piped defaults seamlessly to Built-In
    if (savedVersion < 2 && cfg.backendMode == QLatin1String("piped") &&
        cfg.serverUrl.trimmed().isEmpty() && cfg.fallbackServers.isEmpty()) {
        cfg.backendMode = QStringLiteral("builtin");
    }

    const QString flav = obj.value(QStringLiteral("apiFlavor")).toString(cfg.apiFlavor).trimmed().toLower();
    if (flav == QLatin1String("invidious") || flav == QLatin1String("companion"))
        cfg.apiFlavor = flav;
    else
        cfg.apiFlavor = QStringLiteral("piped");

    cfg.profileLabel = obj.value(QStringLiteral("profileLabel")).toString(cfg.profileLabel);
    cfg.region = obj.value(QStringLiteral("region")).toString(cfg.region);

    // Zero AMOLED Black: migrate any legacy "amoled" cleanly to "midnight"
    const QString rawTheme = obj.value(QStringLiteral("themeMode")).toString(cfg.themeMode);
    cfg.themeMode = duoshared::themeModeKey(duoshared::parseThemeMode(rawTheme));

    const QString rawHw = obj.value(QStringLiteral("hwdecMode")).toString(cfg.hwdecMode).trimmed();
    cfg.hwdecMode = normalizeHwdecMode(rawHw);
    // Migrate v1 configs that had hardcoded hwdecMode="no" onto v2's smart Auto Venus HW guard
    if (savedVersion < 2 && cfg.hwdecMode == QLatin1String("no"))
        cfg.hwdecMode = QStringLiteral("auto");

    const QString sb = obj.value(QStringLiteral("sponsorBlockServer")).toString().trimmed();
    if (!sb.isEmpty())
        cfg.sponsorBlockServer = sb;
    if (obj.contains(QStringLiteral("poTokenServer")))
        cfg.poTokenServer = obj.value(QStringLiteral("poTokenServer")).toString().trimmed();
    if (obj.contains(QStringLiteral("playerClients"))) {
        const QStringList clients = readStringList(obj, QStringLiteral("playerClients"));
        if (!clients.isEmpty())
            cfg.playerClients = clients;
    }
    if (obj.contains(QStringLiteral("rssFeedBaseUrl"))) {
        const QString rss = obj.value(QStringLiteral("rssFeedBaseUrl")).toString().trimmed();
        if (!rss.isEmpty())
            cfg.rssFeedBaseUrl = rss;
    }
    if (obj.contains(QStringLiteral("innertubeBaseUrl"))) {
        const QString it = obj.value(QStringLiteral("innertubeBaseUrl")).toString().trimmed();
        if (!it.isEmpty())
            cfg.innertubeBaseUrl = it;
    }
    cfg.cookiesFile = obj.value(QStringLiteral("cookiesFile")).toString().trimmed();
    cfg.upstreamUpdateUrl = obj.value(QStringLiteral("upstreamUpdateUrl")).toString().trimmed();

    // Home feed personalization
    cfg.homeConfigured = obj.value(QStringLiteral("homeConfigured")).toBool(cfg.homeConfigured);
    if (obj.contains(QStringLiteral("homeTopics"))) {
        cfg.homeTopics = readStringList(obj, QStringLiteral("homeTopics"));
    }
    if (obj.contains(QStringLiteral("homeCustomKeywords"))) {
        cfg.homeCustomKeywords = readStringList(obj, QStringLiteral("homeCustomKeywords"));
    }
    cfg.homeIncludeSubscriptions = obj.value(QStringLiteral("homeIncludeSubscriptions")).toBool(cfg.homeIncludeSubscriptions);
    cfg.homePrioritizeFavorites = obj.value(QStringLiteral("homePrioritizeFavorites")).toBool(cfg.homePrioritizeFavorites);
    cfg.homeHideShorts = obj.value(QStringLiteral("homeHideShorts")).toBool(cfg.homeHideShorts);

    // Multi-view persistence
    cfg.libraryViewMode = normalizeViewMode(obj.value(QStringLiteral("libraryViewMode")).toString(cfg.libraryViewMode));
    cfg.showMetadataBadges = obj.value(QStringLiteral("showMetadataBadges")).toBool(cfg.showMetadataBadges);
    cfg.showCodecBadge = obj.value(QStringLiteral("showCodecBadge")).toBool(cfg.showCodecBadge);

    // Playback & ergonomics
    cfg.volume = std::clamp(obj.value(QStringLiteral("volume")).toInt(cfg.volume), 0, 125);
    cfg.maxVideoHeight = clampMaxHeight(obj.value(QStringLiteral("maxVideoHeight")).toInt(cfg.maxVideoHeight));
    if (savedVersion < 2 && cfg.maxVideoHeight == 720)
        cfg.maxVideoHeight = 1080; // v2 smart 1080p Auto (1080p30 / 720p60 H.264)
    cfg.allow1080p60 = obj.value(QStringLiteral("allow1080p60")).toBool(cfg.allow1080p60);
    cfg.useHardwareSink = obj.value(QStringLiteral("useHardwareSink")).toBool(cfg.useHardwareSink);
    if (savedVersion < 3)
        cfg.useHardwareSink = false; // v3: migrate to embedded libmpv2 + duo-venus-env Venus HW decode (eliminates Burst-Fill/Sleep loops & unlocks top-screen HUD)
    cfg.freezeDeckWhenIdle = obj.value(QStringLiteral("freezeDeckWhenIdle")).toBool(cfg.freezeDeckWhenIdle);
    cfg.musicOnlyMode = obj.value(QStringLiteral("musicOnlyMode")).toBool(cfg.musicOnlyMode);
    cfg.sponsorBlockEnabled = obj.value(QStringLiteral("sponsorBlockEnabled")).toBool(cfg.sponsorBlockEnabled);
    cfg.sponsorBlockSkipExtras = obj.value(QStringLiteral("sponsorBlockSkipExtras")).toBool(cfg.sponsorBlockSkipExtras);
    cfg.autoPlayNext = obj.value(QStringLiteral("autoPlayNext")).toBool(cfg.autoPlayNext);
    cfg.bgLidClosedPlay = obj.value(QStringLiteral("bgLidClosedPlay")).toBool(cfg.bgLidClosedPlay);
    cfg.useRssChannelFastPath = obj.value(QStringLiteral("useRssChannelFastPath")).toBool(cfg.useRssChannelFastPath);
    cfg.mirrorOskToTop = obj.value(QStringLiteral("mirrorOskToTop")).toBool(true);
    cfg.swipeGesturesEnabled = obj.value(QStringLiteral("swipeGesturesEnabled")).toBool(true);
    cfg.dimHoldToUnlock = obj.value(QStringLiteral("dimHoldToUnlock")).toBool(true);
    cfg.dimBottomBacklight = obj.value(QStringLiteral("dimBottomBacklight")).toBool(true);
    cfg.shuffle = obj.value(QStringLiteral("shuffle")).toBool(false);
    cfg.repeatOne = obj.value(QStringLiteral("repeatOne")).toBool(false);
    return cfg;
}

bool TubeConfigStore::saveConfig(const TubeConfig &cfg) {
    QJsonObject obj;
    obj.insert(QStringLiteral("configVersion"), TubeConfig::kCurrentConfigVersion);
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("fallbackServers"), toJsonArray(cfg.fallbackServers));
    obj.insert(QStringLiteral("backendMode"), backendModeKey(parseBackendMode(cfg.backendMode)));
    obj.insert(QStringLiteral("apiFlavor"), cfg.apiFlavor);
    obj.insert(QStringLiteral("profileLabel"), cfg.profileLabel);
    obj.insert(QStringLiteral("region"), cfg.region);
    obj.insert(QStringLiteral("themeMode"), duoshared::themeModeKey(duoshared::parseThemeMode(cfg.themeMode)));
    obj.insert(QStringLiteral("hwdecMode"), normalizeHwdecMode(cfg.hwdecMode));
    obj.insert(QStringLiteral("sponsorBlockServer"), cfg.sponsorBlockServer);
    obj.insert(QStringLiteral("poTokenServer"), cfg.poTokenServer);
    obj.insert(QStringLiteral("playerClients"), toJsonArray(cfg.playerClients));
    obj.insert(QStringLiteral("rssFeedBaseUrl"), cfg.rssFeedBaseUrl);
    obj.insert(QStringLiteral("innertubeBaseUrl"), cfg.innertubeBaseUrl);
    if (!cfg.cookiesFile.isEmpty())
        obj.insert(QStringLiteral("cookiesFile"), cfg.cookiesFile);
    if (!cfg.upstreamUpdateUrl.isEmpty())
        obj.insert(QStringLiteral("upstreamUpdateUrl"), cfg.upstreamUpdateUrl);

    obj.insert(QStringLiteral("homeConfigured"), cfg.homeConfigured);
    obj.insert(QStringLiteral("homeTopics"), toJsonArray(cfg.homeTopics));
    obj.insert(QStringLiteral("homeCustomKeywords"), toJsonArray(cfg.homeCustomKeywords));
    obj.insert(QStringLiteral("homeIncludeSubscriptions"), cfg.homeIncludeSubscriptions);
    obj.insert(QStringLiteral("homePrioritizeFavorites"), cfg.homePrioritizeFavorites);
    obj.insert(QStringLiteral("homeHideShorts"), cfg.homeHideShorts);

    obj.insert(QStringLiteral("libraryViewMode"), normalizeViewMode(cfg.libraryViewMode));
    obj.insert(QStringLiteral("showMetadataBadges"), cfg.showMetadataBadges);
    obj.insert(QStringLiteral("showCodecBadge"), cfg.showCodecBadge);

    obj.insert(QStringLiteral("volume"), std::clamp(cfg.volume, 0, 125));
    obj.insert(QStringLiteral("maxVideoHeight"), clampMaxHeight(cfg.maxVideoHeight));
    obj.insert(QStringLiteral("allow1080p60"), cfg.allow1080p60);
    obj.insert(QStringLiteral("useHardwareSink"), cfg.useHardwareSink);
    obj.insert(QStringLiteral("freezeDeckWhenIdle"), cfg.freezeDeckWhenIdle);
    obj.insert(QStringLiteral("musicOnlyMode"), cfg.musicOnlyMode);
    obj.insert(QStringLiteral("sponsorBlockEnabled"), cfg.sponsorBlockEnabled);
    obj.insert(QStringLiteral("sponsorBlockSkipExtras"), cfg.sponsorBlockSkipExtras);
    obj.insert(QStringLiteral("autoPlayNext"), cfg.autoPlayNext);
    obj.insert(QStringLiteral("bgLidClosedPlay"), cfg.bgLidClosedPlay);
    obj.insert(QStringLiteral("useRssChannelFastPath"), cfg.useRssChannelFastPath);
    obj.insert(QStringLiteral("mirrorOskToTop"), cfg.mirrorOskToTop);
    obj.insert(QStringLiteral("swipeGesturesEnabled"), cfg.swipeGesturesEnabled);
    obj.insert(QStringLiteral("dimHoldToUnlock"), cfg.dimHoldToUnlock);
    obj.insert(QStringLiteral("dimBottomBacklight"), cfg.dimBottomBacklight);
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
        t.views = o.value(QStringLiteral("views")).toInteger(-1);
        t.publishedEpochSec = o.value(QStringLiteral("publishedEpochSec")).toInteger(0);
        t.publishedText = o.value(QStringLiteral("publishedText")).toString();
        t.isShort = o.value(QStringLiteral("isShort")).toBool(false);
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
        if (t.views >= 0)
            o.insert(QStringLiteral("views"), t.views);
        if (t.publishedEpochSec > 0)
            o.insert(QStringLiteral("publishedEpochSec"), t.publishedEpochSec);
        if (!t.publishedText.isEmpty())
            o.insert(QStringLiteral("publishedText"), t.publishedText);
        if (t.isShort)
            o.insert(QStringLiteral("isShort"), true);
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
        ch.handle = o.value(QStringLiteral("handle")).toString().trimmed();
        ch.url = o.value(QStringLiteral("url")).toString().trimmed();
        ch.avatarUrl = o.value(QStringLiteral("avatarUrl")).toString().trimmed();
        ch.subscriberText = o.value(QStringLiteral("subscriberText")).toString().trimmed();
        ch.favorite = o.value(QStringLiteral("favorite")).toBool(false);
        if (o.contains(QStringLiteral("addedAtEpochMs")))
            ch.addedAtEpochMs = o.value(QStringLiteral("addedAtEpochMs")).toInteger(0);
        else if (o.contains(QStringLiteral("addedAt")))
            ch.addedAtEpochMs = o.value(QStringLiteral("addedAt")).toInteger(0) * 1000LL;
        if (!ch.id.isEmpty() && !ch.name.isEmpty())
            out.append(ch);
    }
    sortSubscriptions(out);
    return out;
}

bool TubeConfigStore::saveSubscriptions(const QVector<TubeChannel> &subs) {
    QVector<TubeChannel> sorted = subs;
    sortSubscriptions(sorted);
    QJsonArray arr;
    for (const auto &ch : sorted) {
        if (ch.id.isEmpty() || ch.name.isEmpty())
            continue;
        QJsonObject o;
        o.insert(QStringLiteral("id"), ch.id);
        o.insert(QStringLiteral("name"), ch.name);
        if (!ch.handle.isEmpty())
            o.insert(QStringLiteral("handle"), ch.handle);
        o.insert(QStringLiteral("url"), ch.url);
        o.insert(QStringLiteral("avatarUrl"), ch.avatarUrl);
        if (!ch.subscriberText.isEmpty())
            o.insert(QStringLiteral("subscriberText"), ch.subscriberText);
        o.insert(QStringLiteral("favorite"), ch.favorite);
        if (ch.addedAtEpochMs > 0)
            o.insert(QStringLiteral("addedAtEpochMs"), ch.addedAtEpochMs);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("subscriptions"), arr);
    return writeJson(subscriptionsPath(), root, false);
}

bool TubeConfigStore::isChannelSubscribed(const QVector<TubeChannel> &subs, const QString &channelId) {
    const QString cid = channelId.trimmed();
    if (cid.isEmpty())
        return false;
    for (const auto &ch : subs) {
        if (ch.id.compare(cid, Qt::CaseInsensitive) == 0)
            return true;
    }
    return false;
}

bool TubeConfigStore::isChannelFavorited(const QVector<TubeChannel> &subs, const QString &channelId) {
    const QString cid = channelId.trimmed();
    if (cid.isEmpty())
        return false;
    for (const auto &ch : subs) {
        if (ch.id.compare(cid, Qt::CaseInsensitive) == 0)
            return ch.favorite;
    }
    return false;
}

bool TubeConfigStore::toggleChannelFavorite(QVector<TubeChannel> &subs, const QString &channelId) {
    const QString cid = channelId.trimmed();
    if (cid.isEmpty())
        return false;
    for (auto &ch : subs) {
        if (ch.id.compare(cid, Qt::CaseInsensitive) == 0) {
            ch.favorite = !ch.favorite;
            sortSubscriptions(subs);
            return ch.favorite;
        }
    }
    return false;
}

void TubeConfigStore::sortSubscriptions(QVector<TubeChannel> &subs) {
    std::stable_sort(subs.begin(), subs.end(), [](const TubeChannel &a, const TubeChannel &b) {
        if (a.favorite != b.favorite)
            return a.favorite > b.favorite;
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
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
            t.views = o.value(QStringLiteral("views")).toInteger(-1);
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
            if (t.views >= 0)
                to.insert(QStringLiteral("views"), t.views);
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
