#pragma once

#include <QString>
#include <QVector>

namespace duotube {

enum class TubeBackendMode {
    Piped,
    YtDlp,
    Auto,
};

inline TubeBackendMode parseBackendMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("ytdlp"))
        return TubeBackendMode::YtDlp;
    if (v == QLatin1String("auto") || v == QLatin1String("hybrid"))
        return TubeBackendMode::Auto;
    return TubeBackendMode::Piped;
}

inline QString backendModeKey(TubeBackendMode mode) {
    if (mode == TubeBackendMode::YtDlp)
        return QStringLiteral("ytdlp");
    if (mode == TubeBackendMode::Auto)
        return QStringLiteral("auto");
    return QStringLiteral("piped");
}

struct TubeUpstreamStatus {
    bool available = false;
    QString ytdlpVersion;
    QString sourceKind;     // upstream | upstream-dir | system | cli
    QString jsRuntime;      // deno | quickjs | node | ""
    QString jsRuntimePath;
    bool poTokenReachable = false;
    QString workerPath;
    QString error;

    QString summaryLine() const {
        if (!available)
            return error.isEmpty() ? QStringLiteral("Local yt-dlp unavailable") : error;
        QStringList parts;
        parts.append(QStringLiteral("yt-dlp %1 (%2)").arg(
            ytdlpVersion.isEmpty() ? QStringLiteral("ready") : ytdlpVersion,
            sourceKind.isEmpty() ? QStringLiteral("system") : sourceKind));
        if (!jsRuntime.isEmpty())
            parts.append(QStringLiteral("EJS:%1").arg(jsRuntime));
        if (poTokenReachable)
            parts.append(QStringLiteral("POT:ready"));
        return parts.join(QStringLiteral(" · "));
    }
};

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
    QString providerTag;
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
    QStringList fallbackServers;                    // PipePipe-style federated failover instances
    QString backendMode = QStringLiteral("piped");  // piped | ytdlp | auto
    QString apiFlavor = QStringLiteral("piped");    // piped | invidious | companion (auto-detected)
    QString profileLabel = QStringLiteral("YouTube + Music");
    QString region = QStringLiteral("US");
    QString themeMode = QStringLiteral("amoled");
    QString hwdecMode = QStringLiteral("no");
    QString sponsorBlockServer = QStringLiteral("https://sponsor.ajay.app");
    QString poTokenServer = QStringLiteral("http://127.0.0.1:4416"); // Optional bgutil-ytdlp-pot-provider
    QStringList playerClients = {
        QStringLiteral("default"),
        QStringLiteral("tv,mweb"),
        QStringLiteral("android_vr"),
        QStringLiteral("web_safari"),
    }; // SmartTube-style InnerTube fallback ladder
    QString rssFeedBaseUrl = QStringLiteral("https://www.youtube.com");
    QString cookiesFile;
    QString upstreamUpdateUrl;
    int volume = 90;
    int maxVideoHeight = 720; // 360 | 480 | 720 | 1080
    bool musicOnlyMode = false; // false = Video + Music, true = Music Only audio player
    bool sponsorBlockEnabled = true;
    bool useRssChannelFastPath = true;
    bool mirrorOskToTop = true;
    bool shuffle = false;
    bool repeatOne = false;

    bool hasSession() const {
        const auto m = parseBackendMode(backendMode);
        if (m == TubeBackendMode::YtDlp || m == TubeBackendMode::Auto)
            return true;
        return !serverUrl.trimmed().isEmpty() || !fallbackServers.isEmpty();
    }
};

} // namespace duotube
