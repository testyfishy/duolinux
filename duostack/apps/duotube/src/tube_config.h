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
    static QString subscriptionsPath();
    static QString playlistsPath();

    static TubeConfig loadConfig();
    static bool saveConfig(const TubeConfig &cfg);

    static QVector<TubeTrack> loadSavedQueue();
    static bool saveQueue(const QVector<TubeTrack> &queue, int currentIndex);
    static int loadSavedQueueIndex();

    static QVector<TubeChannel> loadSubscriptions();
    static bool saveSubscriptions(const QVector<TubeChannel> &subs);

    static bool isChannelSubscribed(const QVector<TubeChannel> &subs, const QString &channelId);
    static bool isChannelFavorited(const QVector<TubeChannel> &subs, const QString &channelId);
    static bool toggleChannelFavorite(QVector<TubeChannel> &subs, const QString &channelId);
    static void sortSubscriptions(QVector<TubeChannel> &subs);

    static QVector<TubePlaylist> loadPlaylists();
    static bool savePlaylists(const QVector<TubePlaylist> &playlists);
};

} // namespace duotube
