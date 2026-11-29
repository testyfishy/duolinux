#pragma once

#include <QCryptographicHash>
#include <QFileInfo>
#include <QString>
#include <QVector>

namespace duoread {

enum class ReaderTheme {
    Amoled,
    Midnight,
    Sepia,
    Paper,
};

enum class ScrollStick {
    Right,
    Left,
};

inline ReaderTheme parseReaderTheme(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("midnight"))
        return ReaderTheme::Midnight;
    if (v == QLatin1String("sepia"))
        return ReaderTheme::Sepia;
    if (v == QLatin1String("paper"))
        return ReaderTheme::Paper;
    return ReaderTheme::Amoled;
}

inline QString readerThemeKey(ReaderTheme theme) {
    switch (theme) {
    case ReaderTheme::Amoled: return QStringLiteral("amoled");
    case ReaderTheme::Midnight: return QStringLiteral("midnight");
    case ReaderTheme::Sepia: return QStringLiteral("sepia");
    case ReaderTheme::Paper: return QStringLiteral("paper");
    }
    return QStringLiteral("amoled");
}

inline QString readerThemeLabel(ReaderTheme theme) {
    switch (theme) {
    case ReaderTheme::Amoled: return QStringLiteral("AMOLED Black");
    case ReaderTheme::Midnight: return QStringLiteral("Midnight Slate");
    case ReaderTheme::Sepia: return QStringLiteral("Warm Sepia");
    case ReaderTheme::Paper: return QStringLiteral("Crisp Paper");
    }
    return QStringLiteral("AMOLED Black");
}

inline ScrollStick parseScrollStick(const QString &value) {
    if (value.trimmed().compare(QLatin1String("left"), Qt::CaseInsensitive) == 0)
        return ScrollStick::Left;
    return ScrollStick::Right;
}

inline QString scrollStickKey(ScrollStick stick) {
    return (stick == ScrollStick::Left) ? QStringLiteral("left") : QStringLiteral("right");
}

struct ReadBookmark {
    QString id;
    QString bookKey;
    int chapterIndex = 0;
    QString chapterTitle;
    double scrollRatio = 0.0;
    QString note;
    qint64 createdEpochMs = 0;
};

struct CalibreBook {
    QString id;        // Numeric Calibre ID or OPDS urn/entry id
    QString calibreId; // Parsed numeric ID for /ajax/toggleread/<id> when available
    QString title;
    QString author;
    QString summary;
    QString coverUrl;
    QString downloadUrl; // Preferred EPUB download URL
    QString updatedAt;
    bool isRead = false;
    bool isDownloadedOffline = false;
    QString offlineEpubPath;
    bool isSubsection = false;
    QString subsectionUrl;
    int lastChapter = 0;
    double lastScrollRatio = 0.0;

    QString uniqueKey() const {
        if (!calibreId.isEmpty())
            return QStringLiteral("cal_") + calibreId;
        if (!id.isEmpty())
            return QStringLiteral("id_") + id;
        if (!offlineEpubPath.isEmpty()) {
            const QFileInfo fi(offlineEpubPath);
            QString canon = fi.canonicalFilePath();
            if (canon.isEmpty())
                canon = fi.absoluteFilePath();
            const QByteArray digest = QCryptographicHash::hash(canon.toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
            return QStringLiteral("local_") + QString::fromLatin1(digest);
        }
        return title.trimmed().isEmpty() ? QStringLiteral("untitled") : title.trimmed();
    }

    QString displayTitle() const {
        return title.trimmed().isEmpty() ? QStringLiteral("Untitled Book") : title.trimmed();
    }
};

struct CalibreConfig {
    QString serverUrl;
    QString username;
    QString password;
    QString themeMode = QStringLiteral("amoled");
    QString readerTheme = QStringLiteral("amoled");
    QString scrollStick = QStringLiteral("right"); // right | left (other disabled)
    int scrollSpeed = 3;                           // 1..5
    int fontSizePx = 22;                           // 16..34
    int lineHeightPct = 155;                       // 125..200
    bool allowSelfSignedSsl = false;
    bool mirrorOskToTop = true;
    bool autoSyncReadState = true;
    QString lastBookKey;

    bool hasSession() const {
        return !serverUrl.trimmed().isEmpty();
    }
};

} // namespace duoread
