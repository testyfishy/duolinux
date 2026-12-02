#pragma once

#include <QString>
#include <QVector>

namespace duospot {

struct SpotTrack {
    QString id;
    QString uri;
    QString title;
    QString artist;
    QString album;
    QString artworkUrl;
    QString previewUrl; // 30s preview or direct local audio URL for DuoMpvAudio
    double durationSeconds = 0.0;

    QString displayTitle() const {
        return title.trimmed().isEmpty() ? id : title.trimmed();
    }
};

struct SpotPlaylist {
    QString id;
    QString uri;
    QString name;
    QString owner;
    QString artworkUrl;
    int totalTracks = 0;
};

struct SpotDevice {
    QString id;
    QString name;
    QString type;
    bool isActive = false;
    int volumePercent = 80;
};

struct SpotPlayerState {
    bool hasActivePlayback = false;
    bool isPlaying = false;
    double progressSeconds = 0.0;
    double durationSeconds = 0.0;
    int volumePercent = -1;
    bool shuffleState = false;
    QString repeatState = QStringLiteral("off");
    QString deviceId;
    QString deviceName;
    SpotTrack track;
};

struct SpotConfig {
    QString apiBaseUrl = QStringLiteral("https://api.spotify.com/v1");
    QString accountsBaseUrl;
    QString clientId;
    QString oauthRedirectUri = QStringLiteral("http://127.0.0.1:8888/callback");
    QString accessToken;
    QString refreshToken;
    qint64 tokenExpiresAtEpoch = 0;
    QString userDisplayName;
    QString preferredDeviceId;
    QString themeMode = QStringLiteral("midnight");
    int volume = 85;
    bool mirrorOskToTop = true;
    bool shuffle = false;
    bool repeatTrack = false;
    bool useConnectControl = true;

    bool hasSession() const {
        return !apiBaseUrl.trimmed().isEmpty() &&
               (!accessToken.trimmed().isEmpty() || !refreshToken.trimmed().isEmpty());
    }
};

} // namespace duospot
