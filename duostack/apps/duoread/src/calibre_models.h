#pragma once

#include <QCryptographicHash>
#include <QFileInfo>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace duoread {

enum class ReaderTheme {
    AntiGhost,
    Amoled,
    Midnight,
    Sepia,
    Paper,
};

enum class ScrollStick {
    Right,
    Left,
    Off,
};

enum class DpadScrollMode {
    Smooth,
    PageStep,
    Off,
};

enum class ReadingViewMode {
    Scroll,
    Page,
};

enum class PageDpadMode {
    LeftRightOnly,           // Left/Right = Prev/Next Page, Up/Down = Disabled (Default for Page-by-Page!)
    LeftRightUpDownChapters, // Left/Right = Prev/Next Page, Up/Down = Prev/Next Chapter
    UpDownOnly,              // Up/Down = Prev/Next Page, Left/Right = Disabled
    UpDownLeftRightChapters, // Up/Down = Prev/Next Page, Left/Right = Prev/Next Chapter
    Off,                     // D-Pad disabled in Page-by-Page mode
};

enum class DownloadConcurrencyMode {
    Safe,  // 1 novel, 1 chapter worker (gentlest)
    Smart, // Up to 2 novels (diff sources) or 2 staggered chapter workers w/ auto-throttle to 1x on 429/503
    Fast,  // Up to 3 parallel workers w/ auto-throttle to 1x on 429/503
};

enum class LibraryType {
    CalibreOpds,
    LnReader,
    LocalEpubs,
};

inline ReaderTheme parseReaderTheme(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("antighost") || v == QLatin1String("dark"))
        return ReaderTheme::AntiGhost;
    if (v == QLatin1String("midnight"))
        return ReaderTheme::Midnight;
    if (v == QLatin1String("sepia"))
        return ReaderTheme::Sepia;
    if (v == QLatin1String("paper"))
        return ReaderTheme::Paper;
    if (v == QLatin1String("amoled"))
        return ReaderTheme::Amoled;
    return ReaderTheme::AntiGhost;
}

inline QString readerThemeKey(ReaderTheme theme) {
    switch (theme) {
    case ReaderTheme::AntiGhost: return QStringLiteral("antighost");
    case ReaderTheme::Amoled: return QStringLiteral("amoled");
    case ReaderTheme::Midnight: return QStringLiteral("midnight");
    case ReaderTheme::Sepia: return QStringLiteral("sepia");
    case ReaderTheme::Paper: return QStringLiteral("paper");
    }
    return QStringLiteral("antighost");
}

inline QString readerThemeLabel(ReaderTheme theme) {
    switch (theme) {
    case ReaderTheme::AntiGhost: return QStringLiteral("OLED Anti-Ghost");
    case ReaderTheme::Amoled: return QStringLiteral("AMOLED Black");
    case ReaderTheme::Midnight: return QStringLiteral("Midnight Slate");
    case ReaderTheme::Sepia: return QStringLiteral("Warm Sepia");
    case ReaderTheme::Paper: return QStringLiteral("Crisp Paper");
    }
    return QStringLiteral("OLED Anti-Ghost");
}

inline ScrollStick parseScrollStick(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("left"))
        return ScrollStick::Left;
    if (v == QLatin1String("off") || v == QLatin1String("none"))
        return ScrollStick::Off;
    return ScrollStick::Right;
}

inline QString scrollStickKey(ScrollStick stick) {
    switch (stick) {
    case ScrollStick::Left: return QStringLiteral("left");
    case ScrollStick::Off: return QStringLiteral("off");
    case ScrollStick::Right: return QStringLiteral("right");
    }
    return QStringLiteral("right");
}

inline DpadScrollMode parseDpadScrollMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("page") || v == QLatin1String("pagestep"))
        return DpadScrollMode::PageStep;
    if (v == QLatin1String("off") || v == QLatin1String("none"))
        return DpadScrollMode::Off;
    return DpadScrollMode::Smooth;
}

inline QString dpadScrollModeKey(DpadScrollMode mode) {
    switch (mode) {
    case DpadScrollMode::Smooth: return QStringLiteral("smooth");
    case DpadScrollMode::PageStep: return QStringLiteral("page");
    case DpadScrollMode::Off: return QStringLiteral("off");
    }
    return QStringLiteral("smooth");
}

inline ReadingViewMode parseReadingViewMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("page") || v == QLatin1String("paginated"))
        return ReadingViewMode::Page;
    return ReadingViewMode::Scroll;
}

inline QString readingViewModeKey(ReadingViewMode mode) {
    return (mode == ReadingViewMode::Page) ? QStringLiteral("page") : QStringLiteral("scroll");
}

inline PageDpadMode parsePageDpadMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("lr_ud_ch"))
        return PageDpadMode::LeftRightUpDownChapters;
    if (v == QLatin1String("ud_only"))
        return PageDpadMode::UpDownOnly;
    if (v == QLatin1String("ud_lr_ch"))
        return PageDpadMode::UpDownLeftRightChapters;
    if (v == QLatin1String("off") || v == QLatin1String("none"))
        return PageDpadMode::Off;
    return PageDpadMode::LeftRightOnly;
}

inline QString pageDpadModeKey(PageDpadMode mode) {
    switch (mode) {
    case PageDpadMode::LeftRightOnly: return QStringLiteral("lr_only");
    case PageDpadMode::LeftRightUpDownChapters: return QStringLiteral("lr_ud_ch");
    case PageDpadMode::UpDownOnly: return QStringLiteral("ud_only");
    case PageDpadMode::UpDownLeftRightChapters: return QStringLiteral("ud_lr_ch");
    case PageDpadMode::Off: return QStringLiteral("off");
    }
    return QStringLiteral("lr_only");
}

inline DownloadConcurrencyMode parseDownloadConcurrency(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("safe") || v == QLatin1String("1"))
        return DownloadConcurrencyMode::Safe;
    if (v == QLatin1String("fast") || v == QLatin1String("3"))
        return DownloadConcurrencyMode::Fast;
    return DownloadConcurrencyMode::Smart;
}

inline QString downloadConcurrencyKey(DownloadConcurrencyMode mode) {
    switch (mode) {
    case DownloadConcurrencyMode::Safe: return QStringLiteral("safe");
    case DownloadConcurrencyMode::Fast: return QStringLiteral("fast");
    case DownloadConcurrencyMode::Smart: return QStringLiteral("smart");
    }
    return QStringLiteral("smart");
}

inline LibraryType parseLibraryType(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("lnreader") || v == QLatin1String("ln"))
        return LibraryType::LnReader;
    if (v == QLatin1String("local") || v == QLatin1String("local_epubs"))
        return LibraryType::LocalEpubs;
    return LibraryType::CalibreOpds;
}

inline QString libraryTypeKey(LibraryType type) {
    switch (type) {
    case LibraryType::CalibreOpds: return QStringLiteral("calibre");
    case LibraryType::LnReader: return QStringLiteral("lnreader");
    case LibraryType::LocalEpubs: return QStringLiteral("local");
    }
    return QStringLiteral("calibre");
}

inline QString libraryTypeLabel(LibraryType type) {
    switch (type) {
    case LibraryType::CalibreOpds: return QStringLiteral("Calibre-Web OPDS");
    case LibraryType::LnReader: return QStringLiteral("LNReader Plugins");
    case LibraryType::LocalEpubs: return QStringLiteral("Local EPUBs");
    }
    return QStringLiteral("Calibre-Web OPDS");
}

inline QString normalizeNovelPath(const QString &raw) {
    QString p = raw.trimmed();
    while (p.startsWith(QLatin1Char('/')))
        p.remove(0, 1);
    while (p.endsWith(QLatin1Char('/')))
        p.chop(1);
    return p;
}

inline QString normalizedNovelIdentityKey(const QString &pluginId, const QString &path) {
    const QString pid = pluginId.trimmed().toLower();
    const QString normPath = normalizeNovelPath(path);
    if (pid.isEmpty() || normPath.isEmpty())
        return {};
    return pid + QLatin1Char('|') + normPath;
}

struct NovelHealthRecord {
    bool broken = false;
    QString reason;
    qint64 checkedAtEpochMs = 0;

    QString statusString() const {
        return broken ? QStringLiteral("broken") : QStringLiteral("ok");
    }
};

struct ReaderStyleOptions {
    ReaderTheme theme = ReaderTheme::Amoled;
    int fontSizePx = 22;
    int lineHeightPct = 155;
    QString fontFamily = QStringLiteral("serif"); // serif | sans | mono
    int marginPx = 56;                            // 24 | 56 | 96
    QString textAlign = QStringLiteral("left");   // left | justify
    int paragraphSpacing = 65;                    // 40..110 (hundredths of em)
};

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

    // Optional LNReader source bindings (when a web novel is opened on the unified Reader Stage)
    bool isLnNovel = false;
    QString libraryId;
    QString pluginId;
    QString pluginName;
    QString novelPath;

    QString uniqueKey() const {
        if (isLnNovel && !pluginId.isEmpty() && !novelPath.isEmpty()) {
            const QByteArray digest = QCryptographicHash::hash(
                                          (pluginId + QLatin1Char('|') + novelPath).toUtf8(),
                                          QCryptographicHash::Sha1)
                                          .toHex()
                                          .left(16);
            return QStringLiteral("ln_") + pluginId + QLatin1Char('_') + QString::fromLatin1(digest);
        }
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

// ---------------------------------------------------------------------------
// LNReader v3 Plugin & Novel Models
// ---------------------------------------------------------------------------

struct LnPluginMeta {
    QString id;
    QString name;
    QString site;
    QString lang;
    QString version;
    QString url;     // Direct or resolved URL to compiled JS plugin
    QString iconUrl;
    QString customJs;
    QString customCss;
    QString repoUrl;
    QString localPath;
    bool installed = false;
    bool hasUpdate = false;
};

struct LnChapterItem {
    QString name;
    QString path;
    QString releaseTime;
    double chapterNumber = 0.0;
    QString page;
    bool downloaded = false;
    bool read = false;
};

struct LnNovel {
    QString libraryId;
    QString pluginId;
    QString pluginName;
    QString path;
    QString name;
    QString cover;
    QString summary;
    QString author;
    QString artist;
    QString status;
    QString genres;
    QVector<LnChapterItem> chapters;
    int totalPages = 0;
    bool inLibrary = false;
    bool favorite = false;
    int lastChapter = 0;
    double lastScrollRatio = 0.0;
    qint64 lastReadEpochMs = 0;
    qint64 downloadedAtEpochMs = 0;
    QString exportedEpubPath;
    QString uploadedCalibreLibraryId;
    QString uploadedCalibreBookId;
    qint64 uploadedAtEpochMs = 0;
    QStringList tags;
    QHash<QString, qint64> tagTimestamps; // tag -> epoch ms when applied

    bool hasTag(const QString &tag) const {
        for (const QString &t : tags) {
            if (t.compare(tag, Qt::CaseInsensitive) == 0)
                return true;
        }
        return false;
    }

    QString uniqueKey() const {
        const QByteArray digest = QCryptographicHash::hash(
                                      (pluginId + QLatin1Char('|') + path).toUtf8(),
                                      QCryptographicHash::Sha1)
                                      .toHex()
                                      .left(16);
        return QStringLiteral("ln_") + pluginId + QLatin1Char('_') + QString::fromLatin1(digest);
    }

    QString displayTitle() const {
        return name.trimmed().isEmpty() ? QStringLiteral("Untitled Novel") : name.trimmed();
    }

    int unreadCount() const {
        int n = 0;
        for (const auto &ch : chapters) {
            if (!ch.read)
                ++n;
        }
        return n;
    }

    int downloadedCount() const {
        int n = 0;
        for (const auto &ch : chapters) {
            if (ch.downloaded)
                ++n;
        }
        return n;
    }

    bool isCompletedStatus() const {
        const QString s = status.trimmed().toLower();
        return s.contains(QLatin1String("complet")) ||
               s.contains(QLatin1String("finish")) ||
               s == QLatin1String("ended");
    }

    bool isFullyDownloaded() const {
        return !chapters.isEmpty() && downloadedCount() == chapters.size();
    }

    CalibreBook toReaderBook() const {
        CalibreBook b;
        b.isLnNovel = true;
        b.libraryId = libraryId;
        b.pluginId = pluginId;
        b.pluginName = pluginName;
        b.novelPath = path;
        b.id = uniqueKey();
        b.title = displayTitle();
        b.author = author.isEmpty() ? pluginName : author;
        b.summary = summary;
        b.coverUrl = cover;
        b.lastChapter = lastChapter;
        b.lastScrollRatio = lastScrollRatio;
        b.isRead = !chapters.isEmpty() && unreadCount() == 0;
        return b;
    }
};

struct DownloadJob {
    QString novelKey;
    QString libraryId;
    QString pluginId;
    QString novelPath; // used if chapters need to be fetched before downloading!
    QString title;
    QVector<LnChapterItem> chapters;
    QVector<LnChapterItem> failedChapters;
    int doneCount = 0;
    int totalCount = 0;
    int failedCount = 0;
    int retriesUsed = 0;
    int activeWorkers = 0;
    bool throttled = false;
    bool fetchingDetails = false;
    QString status;   // "Fetching", "Queued", "Downloading", "Paused", "Completed", "Partial", "Cancelled", "Failed"
    QString lastNote; // live retry / pause / reconnect / throttle reason
    qint64 startedAtMs = 0;
    qint64 updatedAtMs = 0;
};

// ---------------------------------------------------------------------------
// Multi-Library Profile Configuration
// ---------------------------------------------------------------------------

struct LibraryProfile {
    QString id;
    QString name;
    LibraryType type = LibraryType::CalibreOpds;

    // Calibre-Web OPDS config
    QString serverUrl;
    QString username;
    QString password;
    bool allowSelfSignedSsl = false;

    // LNReader plugin library config (zero plugins bundled; user supplies repo URLs)
    QStringList repoUrls;
    QString preferredLang;

    // Local EPUB library config
    QString localDir;

    bool isConfigured() const {
        if (type == LibraryType::CalibreOpds)
            return !serverUrl.trimmed().isEmpty();
        return true; // LNReader and LocalEpubs libraries are valid immediately
    }
};

struct CalibreConfig {
    // Legacy top-level Calibre fields kept in sync with the active/first Calibre library
    QString serverUrl;
    QString username;
    QString password;
    QString themeMode = QStringLiteral("amoled");
    QString readerTheme = QStringLiteral("antighost"); // antighost | amoled | midnight | sepia | paper
    QString scrollStick = QStringLiteral("right");     // right | left | off
    QString dpadScrollMode = QStringLiteral("smooth"); // smooth | page | off
    QString readingViewMode = QStringLiteral("scroll"); // scroll | page
    QString pageDpadMode = QStringLiteral("lr_only");  // lr_only | lr_ud_ch | ud_only | ud_lr_ch | off
    QString downloadConcurrency = QStringLiteral("smart"); // safe | smart | fast
    bool continuousScroll = true;                      // pre-buffer prev/next chapters seamlessly
    int scrollSpeed = 5;                               // 1..10 (joystick & D-pad scroll amount)
    int stickAcceleration = 50;                        // 0..100% (0=linear, 100=high acceleration curve)
    int trackpadAccel = 65;                            // 0..100% (trackpad velocity & kinetic fling boost)
    int autoScrollSpeed = 3;                           // 1..10 (teleprompter continuous reading crawl)
    int fontSizePx = 22;                               // 16..36
    int lineHeightPct = 155;                           // 125..200
    QString readerFontFamily = QStringLiteral("serif"); // serif | sans | mono
    int readerMarginPx = 56;                           // 24 (narrow) | 56 (medium) | 96 (wide)
    QString readerTextAlign = QStringLiteral("left");  // left | justify
    int readerParagraphSpacing = 65;                   // 40..110 (hundredths of em)
    bool allowSelfSignedSsl = false;
    bool mirrorOskToTop = true;
    bool autoSyncReadState = true;
    bool autoExportCompletedEpub = true;
    bool autoUploadCompletedEpub = false;
    QString uploadCalibreLibraryId;
    QString lastBookKey;
    QString libraryViewMode = QStringLiteral("list"); // cards | list | compact
    bool trackpadOnLeft = false;                      // false = Right side (default), true = Left side
    bool autoDimDeck = false;                         // false = OFF by default (dim only when user taps 🌙 Dim)
    QStringList customTags = defaultCustomTags();

    static QStringList defaultCustomTags() {
        return {
            QStringLiteral("Favorite"),
            QStringLiteral("Plan to Read"),
            QStringLiteral("Reading"),
            QStringLiteral("Completed"),
            QStringLiteral("Previously Read"),
            QStringLiteral("Dropped"),
        };
    }

    QVector<LibraryProfile> libraries;
    QString activeLibraryId;

    bool hasSession() const {
        if (!serverUrl.trimmed().isEmpty())
            return true;
        for (const auto &lib : libraries) {
            if (lib.type == LibraryType::CalibreOpds && !lib.serverUrl.trimmed().isEmpty())
                return true;
        }
        return false;
    }

    bool hasAnyLibrary() const {
        return !libraries.isEmpty() || !serverUrl.trimmed().isEmpty();
    }

    const LibraryProfile *findLibrary(const QString &libId) const {
        for (const auto &lib : libraries) {
            if (lib.id == libId)
                return &lib;
        }
        return nullptr;
    }

    LibraryProfile *findLibraryMut(const QString &libId) {
        for (auto &lib : libraries) {
            if (lib.id == libId)
                return &lib;
        }
        return nullptr;
    }

    const LibraryProfile *activeLibrary() const {
        if (const auto *p = findLibrary(activeLibraryId))
            return p;
        return libraries.isEmpty() ? nullptr : &libraries.first();
    }
};

} // namespace duoread
