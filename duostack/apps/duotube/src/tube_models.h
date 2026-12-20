#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace duotube {

enum class TubeBackendMode {
    Builtin, // Primary: Native InnerTube JSON + Atom/RSS + lazy yt-dlp fallback
    Piped,   // Custom Piped / Invidious / Companion server
    Auto,    // Hybrid: Built-In + Custom server failover
    YtDlp = Builtin, // Backwards-compatible alias
};

inline TubeBackendMode parseBackendMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("piped") || v == QLatin1String("custom") || v == QLatin1String("server"))
        return TubeBackendMode::Piped;
    if (v == QLatin1String("auto") || v == QLatin1String("hybrid"))
        return TubeBackendMode::Auto;
    return TubeBackendMode::Builtin;
}

inline QString backendModeKey(TubeBackendMode mode) {
    if (mode == TubeBackendMode::Piped)
        return QStringLiteral("piped");
    if (mode == TubeBackendMode::Auto)
        return QStringLiteral("auto");
    return QStringLiteral("builtin");
}

inline QString normalizeViewMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("two_col") || v == QLatin1String("2col") || v == QLatin1String("two-col"))
        return QStringLiteral("two_col");
    if (v == QLatin1String("compact") || v == QLatin1String("list"))
        return QStringLiteral("compact");
    return QStringLiteral("cards");
}

inline QString normalizeHwdecMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("no") || v == QLatin1String("sw") || v == QLatin1String("software"))
        return QStringLiteral("no");
    if (v == QLatin1String("v4l2m2m-copy") || v == QLatin1String("venus") || v == QLatin1String("hw"))
        return QStringLiteral("v4l2m2m-copy");
    return QStringLiteral("auto");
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
    QString id;              // Canonical UC... ID (required for instant Atom/RSS)
    QString name;            // Display name
    QString handle;          // Optional @handle
    QString url;             // /channel/UC...
    QString avatarUrl;       // Channel avatar thumbnail
    QString subscriberText;  // e.g. "500K subscribers" (channel search metadata)
    bool favorite = false;   // ★ Pinned to top & prioritized in Home/Subs
    qint64 addedAtEpochMs = 0;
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
    qint64 publishedEpochSec = 0;
    QString publishedText;
    int videoWidth = 0;
    int videoHeight = 0;
    double videoFps = 0.0;
    QString videoCodec;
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
    int videoWidth = 0;
    int videoHeight = 0;
    double videoFps = 0.0;
    QString videoCodec;
    QString audioCodec;
    int audioSampleRate = 0;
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
    static constexpr int kCurrentConfigVersion = 3;

    int configVersion = kCurrentConfigVersion;
    QString serverUrl;
    QStringList fallbackServers;                      // PipePipe-style federated failover instances
    QString backendMode = QStringLiteral("builtin");  // builtin | auto | piped
    QString apiFlavor = QStringLiteral("piped");      // piped | invidious | companion (auto-detected)
    QString profileLabel = QStringLiteral("YouTube + Music");
    QString region = QStringLiteral("US");
    QString themeMode = QStringLiteral("midnight");   // midnight | soft_dark (ZERO AMOLED black!)
    QString hwdecMode = QStringLiteral("auto");       // auto | v4l2m2m-copy | no
    QString sponsorBlockServer = QStringLiteral("https://sponsor.ajay.app");
    QString poTokenServer = QStringLiteral("http://127.0.0.1:4416");
    QStringList playerClients = {
        QStringLiteral("default"),
        QStringLiteral("tv,mweb"),
        QStringLiteral("android_vr"),
        QStringLiteral("web_safari"),
    };
    QString rssFeedBaseUrl = QStringLiteral("https://www.youtube.com");
    QString innertubeBaseUrl = QStringLiteral("https://www.youtube.com");
    QString cookiesFile;
    QString upstreamUpdateUrl;

    // Home feed personalization
    bool homeConfigured = false;
    QStringList homeTopics = {
        QStringLiteral("Trending"),
        QStringLiteral("Gaming"),
        QStringLiteral("Tech"),
        QStringLiteral("Music"),
    };
    QStringList homeCustomKeywords;
    bool homeIncludeSubscriptions = true;
    bool homePrioritizeFavorites = true;
    bool homeHideShorts = true;

    // Multi-view persistence
    QString libraryViewMode = QStringLiteral("cards"); // cards | two_col | compact
    bool showMetadataBadges = true;
    bool showCodecBadge = true;

    // Playback & ergonomics
    int volume = 100;
    int maxVideoHeight = 1080; // 360 | 480 | 720 | 1080 (1080 prefers 1080p30 / 720p60 VP9/H.264 unless allow1080p60)
    bool allow1080p60 = false;
    bool useHardwareSink = false;   // Default false: embedded libmpv2 + duo-venus-env Venus HW decode (instant pause/seek, native top-screen HUD/gestures, zero Burst-Fill/Sleep stalls)
    bool freezeDeckWhenIdle = true; // Rec #3: Touch-gated DP-1 zero-commit freeze after 3 s idle
    bool musicOnlyMode = false;
    bool sponsorBlockEnabled = true;
    bool sponsorBlockSkipExtras = true;
    bool autoPlayNext = true;
    bool bgLidClosedPlay = true;
    bool useRssChannelFastPath = true;
    bool mirrorOskToTop = true;
    bool swipeGesturesEnabled = true;
    bool dimHoldToUnlock = true;
    bool dimBottomBacklight = true;
    bool shuffle = false;
    bool repeatOne = false;

    bool hasSession() const {
        const auto m = parseBackendMode(backendMode);
        if (m == TubeBackendMode::Builtin || m == TubeBackendMode::Auto)
            return true;
        return !serverUrl.trimmed().isEmpty() || !fallbackServers.isEmpty();
    }
};

} // namespace duotube
