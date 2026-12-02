#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace duobooks {

struct AbsConfig {
    QString serverUrl;
    QString token;
    QString userId;
    QString username;
    QString deviceId;
    QString themeMode = QStringLiteral("midnight");
    double defaultSpeed = 1.0;
    int defaultVolume = 100;
    int skipBackSec = 15;
    int skipFwdSec = 30;
    bool mirrorTopOnKeyboard = true;

    bool hasSession() const {
        return !serverUrl.trimmed().isEmpty() && !token.trimmed().isEmpty();
    }
};

struct AbsLibrary {
    QString id;
    QString name;
    QString mediaType; // book, podcast
};

struct AbsChapter {
    int id = 0;
    QString title;
    double startSec = 0.0;
    double endSec = 0.0;
};

struct AbsAudioTrack {
    int index = 0;
    QString title;
    QString ino;
    QString contentUrl;
    QString localPath;
    QString mimeType;
    double durationSec = 0.0;
    double startOffsetSec = 0.0;
};

struct AbsBookmark {
    QString libraryItemId;
    QString title;
    double timeSec = 0.0;
    QString rawTimeStr;
    qint64 createdAtMs = 0;
};

struct AbsPodcastEpisode {
    QString id;
    QString title;
    double durationSec = 0.0;
    AbsAudioTrack track;
};

struct AbsBookItem {
    QString id;
    QString libraryId;
    QString title;
    QString author;
    QString narrator;
    QString seriesName;
    QString description;
    double durationSec = 0.0;
    double currentTimeSec = 0.0;
    double progressFraction = 0.0;
    bool isFinished = false;
    QString coverPath;
    int numAudioFiles = 0;
    bool isPodcast = false;
    QString activeEpisodeId;
    QVector<AbsPodcastEpisode> episodes;
    QVector<AbsChapter> chapters;
    QVector<AbsAudioTrack> tracks;
    QVector<AbsBookmark> bookmarks;
    bool isDownloadedOffline = false;
    QString offlineDir;

    int chapterIndexForTime(double sec) const {
        for (int i = chapters.size() - 1; i >= 0; --i) {
            if (sec + 0.25 >= chapters[i].startSec)
                return i;
        }
        return chapters.isEmpty() ? -1 : 0;
    }

    int trackIndexForTime(double sec) const {
        for (int i = tracks.size() - 1; i >= 0; --i) {
            if (sec + 0.05 >= tracks[i].startOffsetSec)
                return i;
        }
        return tracks.isEmpty() ? -1 : 0;
    }
};

struct AbsPlaybackSession {
    QString sessionId;
    QString itemId;
    QString episodeId;
    AbsBookItem book;
    double startTimeSec = 0.0;
    bool isOffline = false;
    bool isLocalTest = false;
};

} // namespace duobooks
