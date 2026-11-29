#pragma once

#include <QString>
#include <QVector>

namespace duotube {

enum class TubeBackendMode {
    Piped,
    YtDlp,
};

inline TubeBackendMode parseBackendMode(const QString &value) {
    if (value.trimmed().compare(QLatin1String("ytdlp"), Qt::CaseInsensitive) == 0)
        return TubeBackendMode::YtDlp;
    return TubeBackendMode::Piped;
}

inline QString backendModeKey(TubeBackendMode mode) {
    return (mode == TubeBackendMode::YtDlp) ? QStringLiteral("ytdlp") : QStringLiteral("piped");
}

struct TubeChapter {
    QString title;
    double startSeconds = 0.0;
};

struct TubeSponsorSegment {
    double startSec = 0.0;
    double endSec = 0.0;
    QString category;
};

struct TubeChannel {
    QString id;
    QString name;
    QString url;
    QString avatarUrl;
};

struct TubeTrack {
    QString id;          // Video ID or Piped /watch?v=... id
    QString title;
    QString artist;      // Uploader / Channel name
    QString channelId;   // Channel identifier for local subscriptions
    QString channelUrl;
    QString album;
    QString artworkUrl;
    QString streamUrl;   // Direct audio stream URL when pre-supplied
    QString videoUrl;    // Direct video URL when pre-supplied
    QString audioUrl;    // Separate DASH audio URL if paired with video-only stream
    QStringList httpHeaders;
    double durationSeconds = 0.0;
    qint64 views = -1;
    bool isShort = false;
    QVector<TubeChapter> chapters;

    QString displayTitle() const {
        return title.trimmed().isEmpty() ? id : title.trimmed();
    }
};

struct ResolvedPlayback {
    TubeTrack track;
    QString primaryUrl;
    QString separateAudioUrl;
    QStringList httpHeaders;
    bool isVideo = false;
    QVector<TubeChapter> chapters;
    QVector<TubeTrack> related;
};

struct TubePlaylist {
    QString id;
    QString name;
    QString thumbnailUrl;
    int trackCount = 0;
    QVector<TubeTrack> tracks;
};

struct TubeConfig {
    QString serverUrl;
    QString backendMode = QStringLiteral("piped"); // piped | ytdlp
    QString apiFlavor = QStringLiteral("piped");   // piped | invidious (auto-detected)
    QString profileLabel = QStringLiteral("YouTube + Music");
    QString region = QStringLiteral("US");
    QString themeMode = QStringLiteral("amoled");
    QString hwdecMode = QStringLiteral("no");
    QString sponsorBlockServer = QStringLiteral("https://sponsor.ajay.app");
    int volume = 90;
    int maxVideoHeight = 720; // 360 | 480 | 720 | 1080
    bool musicOnlyMode = false; // false = Video + Music, true = Music Only audio player
    bool sponsorBlockEnabled = true;
    bool mirrorOskToTop = true;
    bool shuffle = false;
    bool repeatOne = false;

    bool hasSession() const {
        if (parseBackendMode(backendMode) == TubeBackendMode::YtDlp)
            return true;
        return !serverUrl.trimmed().isEmpty();
    }
};

} // namespace duotube
