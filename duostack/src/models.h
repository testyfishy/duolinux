#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace duofin {

struct AppConfig {
    QString serverUrl;
    QString accessToken;
    QString userId;
    QString userName;
    QString deviceId;
    QString hwdecMode = QStringLiteral("auto-safe");
    QString themeMode = QStringLiteral("midnight");
    QString libraryViewMode = QStringLiteral("compact"); // cards | compact | list
    QString musicSubTab = QStringLiteral("library"); // library | albums | playlists
    bool backgroundMusicLidClosed = true;
    bool cinemaDimHardwareBacklight = true;
    bool cinemaDimHoldToUnlock = true;
    bool cinemaDimShowDetails = true;
    bool stopReturnsToLastSpot = true;
    QString preferredAudioLang = QStringLiteral("eng");    // ISO 639-2 ("eng", "jpn", "" = server default)
    QString secondaryAudioLang = QStringLiteral("jpn");    // Fallback audio when primary unavailable
    QString preferredSubtitleLang = QStringLiteral("eng"); // Preferred subtitle language ("eng", "jpn", ...)
    QString subtitleMode = QStringLiteral("smart");        // smart | always | off | default
    bool hapticsEnabled = true;                            // EV_FF LRA detent ticks on fast-scroll & 2s unlock
    QString autoPlayNextMode = QStringLiteral("countdown"); // countdown | immediate | off
    int maxBitrateMbps = 10; // 10 = 1080p Full HD cap (0 = Direct Play Original)
    double subtitleScale = 1.0;
    int defaultVolume = 100;

    bool hasSession() const {
        return !serverUrl.trimmed().isEmpty() && !accessToken.trimmed().isEmpty() &&
               !userId.trimmed().isEmpty();
    }
};

struct ServerInfo {
    QString serverName;
    QString version;
    QString id;
};

struct QuickConnectState {
    QString code;
    QString secret;
    bool authenticated = false;
};

struct LibraryView {
    QString id;
    QString name;
    QString collectionType;
};

struct StreamTrack {
    int id = -1;
    int index = -1;
    QString type; // Audio | Subtitle
    QString title;
    QString language;
    QString codec;
    bool isDefault = false;
    bool isForced = false;
    bool isSelected = false;
    bool isExternal = false;
    QString deliveryUrl;
};

struct ChapterInfo {
    QString name;
    double startSeconds = 0.0;
};

struct MediaSegment {
    QString type; // Intro | Outro | Recap | Commercial
    double startSeconds = 0.0;
    double endSeconds = 0.0;
};

struct LyricLine {
    QString text;
    double startSeconds = -1.0; // < 0 means unsynced lyric line
};

struct TrickplayInfo {
    int width = 0;
    int height = 0;
    int tileWidth = 0;
    int tileHeight = 0;
    int thumbnailCount = 0;
    int intervalMs = 0;
    QString mediaSourceId;

    bool isValid() const {
        return width > 0 && height > 0 && tileWidth > 0 && tileHeight > 0 &&
               thumbnailCount > 0 && intervalMs > 0;
    }
};

struct MediaItem {
    QString id;
    QString name;
    QString type; // Movie, Series, Season, Episode, BoxSet, Folder, etc.
    QString seriesId;
    QString seriesName;
    QString seasonId;
    int seasonNumber = 0;
    int episodeNumber = 0;
    int productionYear = 0;
    int childCount = 0;
    qint64 runtimeTicks = 0;
    qint64 playbackPositionTicks = 0;
    bool played = false;
    bool isFavorite = false;
    bool isFolder = false;
    QString officialRating;
    double communityRating = 0.0;
    QString tagline;
    QString overview;
    QStringList genres;
    QStringList topPeople;
    QString mediaSummary;
    QString primaryImageTag;
    QString backdropImageTag;
    QString seriesPrimaryImageTag;
    QString parentBackdropItemId;
    QString albumId;
    QString albumName;
    QString albumArtist;
    QString albumPrimaryImageTag;
    QVector<ChapterInfo> chapters;
    TrickplayInfo trickplay;

    double runtimeSeconds() const {
        return static_cast<double>(runtimeTicks) / 10000000.0;
    }

    double resumeSeconds() const {
        return static_cast<double>(playbackPositionTicks) / 10000000.0;
    }

    bool isSquareArtworkType() const {
        return type == QLatin1String("MusicAlbum") || type == QLatin1String("MusicArtist") ||
               type == QLatin1String("Audio") || type == QLatin1String("Playlist");
    }

    bool canBrowseChildren() const {
        return isFolder || type == QLatin1String("Series") || type == QLatin1String("Season") ||
               type == QLatin1String("BoxSet") || type == QLatin1String("CollectionFolder") ||
               type == QLatin1String("Folder") || type == QLatin1String("MusicArtist") ||
               type == QLatin1String("MusicAlbum") || type == QLatin1String("Playlist");
    }

    QString displayTitle() const {
        if (type == QLatin1String("Episode") && episodeNumber > 0) {
            const QString se = QStringLiteral("S%1E%2")
                                   .arg(seasonNumber, 2, 10, QLatin1Char('0'))
                                   .arg(episodeNumber, 2, 10, QLatin1Char('0'));
            return seriesName.isEmpty() ? QStringLiteral("%1 · %2").arg(se, name)
                                        : QStringLiteral("%1 — %2 · %3").arg(seriesName, se, name);
        }
        if (productionYear > 0 && type == QLatin1String("Movie"))
            return QStringLiteral("%1 (%2)").arg(name).arg(productionYear);
        return name;
    }

    QString posterTargetId() const {
        // For Episodes, Jellyfin's item Primary is a 16:9 episode still frame that crops poorly
        // in portrait poster slots and can spoil scenes; prefer the Series cover poster instead.
        if (type == QLatin1String("Episode") && !seriesId.isEmpty())
            return seriesId;
        if (type == QLatin1String("Audio") && primaryImageTag.isEmpty() && !albumId.isEmpty())
            return albumId;
        if (!primaryImageTag.isEmpty())
            return id;
        if (!seriesId.isEmpty() && !seriesPrimaryImageTag.isEmpty())
            return seriesId;
        if (!albumId.isEmpty())
            return albumId;
        return id;
    }

    QString backdropTargetId() const {
        if (!backdropImageTag.isEmpty())
            return id;
        if (!parentBackdropItemId.isEmpty())
            return parentBackdropItemId;
        if (!seriesId.isEmpty())
            return seriesId;
        return id;
    }
};

struct PlaybackSession {
    MediaItem item;
    QString streamUrl;
    QString authHeader;
    QString playSessionId;
    QString mediaSourceId;
    bool isDirectPlay = true;
    bool isLocalTest = false;
    double startPositionSec = 0.0;
    int maxBitrateMbps = 0;
    int audioStreamIndex = -1;
    QVector<StreamTrack> audioTracks;
    QVector<StreamTrack> subtitleTracks;
    QVector<ChapterInfo> chapters;
    TrickplayInfo trickplay;
};

inline QString formatDuration(double seconds) {
    if (seconds < 0.0)
        seconds = 0.0;
    const qint64 total = static_cast<qint64>(seconds + 0.5);
    const qint64 h = total / 3600;
    const qint64 m = (total % 3600) / 60;
    const qint64 s = total % 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2")
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

} // namespace duofin
