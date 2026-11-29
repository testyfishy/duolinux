#pragma once

#include <QHash>
#include <QString>
#include <QVector>

namespace duomanga {

enum class MangaViewMode {
    ContinuousScroll,
    FitWidth,
    FitHeight,
};

enum class ReadingDirection {
    Rtl,
    Ltr,
};

inline MangaViewMode parseMangaViewMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("fit_width") || v == QLatin1String("fitwidth"))
        return MangaViewMode::FitWidth;
    if (v == QLatin1String("fit_height") || v == QLatin1String("fitheight"))
        return MangaViewMode::FitHeight;
    return MangaViewMode::ContinuousScroll;
}

inline QString mangaViewModeKey(MangaViewMode mode) {
    switch (mode) {
    case MangaViewMode::ContinuousScroll: return QStringLiteral("continuous");
    case MangaViewMode::FitWidth: return QStringLiteral("fit_width");
    case MangaViewMode::FitHeight: return QStringLiteral("fit_height");
    }
    return QStringLiteral("continuous");
}

inline QString mangaViewModeLabel(MangaViewMode mode) {
    switch (mode) {
    case MangaViewMode::ContinuousScroll: return QStringLiteral("Continuous");
    case MangaViewMode::FitWidth: return QStringLiteral("Fit Width");
    case MangaViewMode::FitHeight: return QStringLiteral("Fit Height");
    }
    return QStringLiteral("Continuous");
}

inline ReadingDirection parseReadingDirection(const QString &value) {
    if (value.trimmed().compare(QLatin1String("ltr"), Qt::CaseInsensitive) == 0)
        return ReadingDirection::Ltr;
    return ReadingDirection::Rtl;
}

inline QString readingDirectionKey(ReadingDirection dir) {
    return (dir == ReadingDirection::Ltr) ? QStringLiteral("ltr") : QStringLiteral("rtl");
}

struct KavitaConfig {
    QString serverUrl;
    QString authMode = QStringLiteral("rest"); // rest | opds
    QString opdsUrl;
    QString username;
    QString token;
    QString apiKey;
    QString themeMode = QStringLiteral("amoled");
    QString viewMode = QStringLiteral("continuous");
    QString readingDirection = QStringLiteral("rtl");
    int scrollSpeed = 3;   // 1..5
    int zoomPercent = 100; // 100..175

    bool mirrorTopOnKeyboard = true;

    bool hasSession() const {
        if (authMode == QLatin1String("opds"))
            return !opdsUrl.trimmed().isEmpty();
        return !serverUrl.trimmed().isEmpty() && !token.trimmed().isEmpty() &&
               !apiKey.trimmed().isEmpty();
    }
};

struct KavitaLibrary {
    int id = 0;
    QString name;
    int type = 0;
};

struct KavitaChapter {
    int id = 0;
    int volumeId = 0;
    int seriesId = 0;
    int libraryId = 0;
    QString seriesTitle;
    QString volumeName;
    QString number;
    QString title;
    int pages = 0;
    int pagesRead = 0;
    int format = 0;
    bool isSpecial = false;
    QString coverUrl;
    QString opdsStreamTemplate;
    QString offlineKey;
    bool isDownloadedOffline = false;
    QString offlineDir;

    QString uniqueKey() const {
        if (!offlineKey.isEmpty())
            return offlineKey;
        if (id > 0)
            return QStringLiteral("rest_%1").arg(id);
        return QStringLiteral("opds_%1").arg(QString::number(qHash(opdsStreamTemplate + title), 16));
    }

    QString displayTitle() const {
        QString base;
        if (!number.isEmpty() && !number.startsWith(QLatin1String("-100000")) &&
            !(number == QLatin1String("0") && !volumeName.isEmpty() && volumeName != QLatin1String("0"))) {
            base = QStringLiteral("Ch. %1").arg(number);
        } else if (!volumeName.isEmpty()) {
            base = volumeName;
        }
        if (!title.isEmpty() && title != number && title != base) {
            if (base.isEmpty())
                base = title;
            else
                base += QStringLiteral(" — ") + title;
        }
        if (base.isEmpty())
            base = QStringLiteral("Chapter %1").arg(id > 0 ? id : 1);
        return base;
    }
};

struct KavitaVolume {
    int id = 0;
    int number = 0;
    QString name;
    QVector<KavitaChapter> chapters;
};

struct KavitaSeries {
    int id = 0;
    int libraryId = 0;
    QString name;
    QString localizedName;
    QString libraryName;
    QString summary;
    int format = 0;
    int pages = 0;
    int pagesRead = 0;
    QString coverUrl;
    QString opdsHref;
    bool isOpdsSubsection = false;
    QVector<KavitaChapter> inlineChapters;

    QString displayTitle() const {
        return name.isEmpty() ? localizedName : name;
    }
};

} // namespace duomanga
