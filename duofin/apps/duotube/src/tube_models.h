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

struct TubeTrack {
    QString id;       // Video ID or Piped /watch?v=... id
    QString title;
    QString artist;
    QString album;
    QString artworkUrl;
    QString streamUrl; // Direct audio stream URL when resolved
    double durationSeconds = 0.0;

    QString displayTitle() const {
        return title.trimmed().isEmpty() ? id : title.trimmed();
    }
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
    QString profileLabel = QStringLiteral("YouTube Music");
    QString region = QStringLiteral("US");
    QString themeMode = QStringLiteral("amoled");
    int volume = 90;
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
