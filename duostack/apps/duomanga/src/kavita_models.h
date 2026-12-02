#pragma once

#include <QCryptographicHash>
#include <QHash>
#include <QImage>
#include <QMap>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

namespace duomanga {

enum class MangaViewMode {
    ContinuousScroll,
    FitWidth,
    FitHeight,
    PanelFlow,
};

struct DecodedMangaPage {
    QImage image;                           // Off-thread decoded Format_Grayscale8 (GL_R8) or Format_RGBA8888
    QRectF cropNorm{0.0, 0.0, 1.0, 1.0};    // Zero-alloc off-thread margin auto-crop rect
    bool isGrayscale = false;
    int origWidth = 0;
    int origHeight = 0;
    double decodeMs = 0.0;

    bool isValid() const { return !image.isNull() && image.width() > 0 && image.height() > 0; }
};

enum class ReadingDirection {
    Rtl,
    Ltr,
};

enum class ScrollStickMode {
    Right,
    Left,
    Both,
    Off,
};

enum class DpadScrollMode {
    Smooth,
    PageStep,
    Off,
};

enum class PageDpadMode {
    LrOnly,     // Default in single-page modes: Left/Right turns pages (respecting RTL/LTR), Up/Down disabled (unless zoomed)
    LrUdPan,    // Left/Right turns pages, Up/Down pans or steps
    Off,
};

enum class DownloadConcurrencyMode {
    Safe1x,     // 1 page worker at a time (strictly sequential)
    Smart2x,    // Default: 2 staggered workers + instant auto-throttle to 1x on HTTP 429/503/Cloudflare
    Fast3x,     // 3 staggered workers + instant auto-throttle to 1x on HTTP 429/503/Cloudflare
};

enum class MangaWarmthPreset {
    Neutral6500K,
    Warm4500K,
    Amber3200K,
};

enum class MangaLibraryType {
    Kavita,
    Suwayomi,    // Tachiyomi / Mihon .apk extension server (GraphQL /api/graphql)
    MangayomiJs, // On-device embedded QuickJS-NG JS manga extension repo (zero server)
    LocalCbz,    // Local folder scanned for .cbz / .zip & chapter folders
};

inline MangaViewMode parseMangaViewMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("fit_width") || v == QLatin1String("fitwidth"))
        return MangaViewMode::FitWidth;
    if (v == QLatin1String("fit_height") || v == QLatin1String("fitheight"))
        return MangaViewMode::FitHeight;
    if (v == QLatin1String("panel_flow") || v == QLatin1String("panelflow") || v == QLatin1String("panel"))
        return MangaViewMode::PanelFlow;
    return MangaViewMode::ContinuousScroll;
}

inline QString mangaViewModeKey(MangaViewMode mode) {
    switch (mode) {
    case MangaViewMode::ContinuousScroll: return QStringLiteral("continuous");
    case MangaViewMode::FitWidth: return QStringLiteral("fit_width");
    case MangaViewMode::FitHeight: return QStringLiteral("fit_height");
    case MangaViewMode::PanelFlow: return QStringLiteral("panel_flow");
    }
    return QStringLiteral("continuous");
}

inline QString mangaViewModeLabel(MangaViewMode mode) {
    switch (mode) {
    case MangaViewMode::ContinuousScroll: return QStringLiteral("Continuous");
    case MangaViewMode::FitWidth: return QStringLiteral("Fit Width");
    case MangaViewMode::FitHeight: return QStringLiteral("Fit Height");
    case MangaViewMode::PanelFlow: return QStringLiteral("Panel Flow");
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

inline ScrollStickMode parseScrollStickMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("left"))
        return ScrollStickMode::Left;
    if (v == QLatin1String("both"))
        return ScrollStickMode::Both;
    if (v == QLatin1String("off") || v == QLatin1String("none"))
        return ScrollStickMode::Off;
    return ScrollStickMode::Right;
}

inline QString scrollStickModeKey(ScrollStickMode mode) {
    switch (mode) {
    case ScrollStickMode::Left: return QStringLiteral("left");
    case ScrollStickMode::Both: return QStringLiteral("both");
    case ScrollStickMode::Off: return QStringLiteral("off");
    case ScrollStickMode::Right: return QStringLiteral("right");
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

inline PageDpadMode parsePageDpadMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("lr_ud_pan") || v == QLatin1String("pan"))
        return PageDpadMode::LrUdPan;
    if (v == QLatin1String("off") || v == QLatin1String("none"))
        return PageDpadMode::Off;
    return PageDpadMode::LrOnly;
}

inline QString pageDpadModeKey(PageDpadMode mode) {
    switch (mode) {
    case PageDpadMode::LrUdPan: return QStringLiteral("lr_ud_pan");
    case PageDpadMode::Off: return QStringLiteral("off");
    default: return QStringLiteral("lr_only");
    }
}

inline DownloadConcurrencyMode parseDownloadConcurrencyMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("safe") || v == QLatin1String("1x"))
        return DownloadConcurrencyMode::Safe1x;
    if (v == QLatin1String("fast") || v == QLatin1String("3x"))
        return DownloadConcurrencyMode::Fast3x;
    return DownloadConcurrencyMode::Smart2x;
}

inline QString downloadConcurrencyModeKey(DownloadConcurrencyMode mode) {
    switch (mode) {
    case DownloadConcurrencyMode::Safe1x: return QStringLiteral("safe");
    case DownloadConcurrencyMode::Fast3x: return QStringLiteral("fast");
    default: return QStringLiteral("smart");
    }
}

inline MangaWarmthPreset parseMangaWarmthPreset(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("warm") || v == QLatin1String("4500k"))
        return MangaWarmthPreset::Warm4500K;
    if (v == QLatin1String("amber") || v == QLatin1String("night") || v == QLatin1String("3200k"))
        return MangaWarmthPreset::Amber3200K;
    return MangaWarmthPreset::Neutral6500K;
}

inline QString mangaWarmthPresetKey(MangaWarmthPreset p) {
    switch (p) {
    case MangaWarmthPreset::Warm4500K: return QStringLiteral("warm");
    case MangaWarmthPreset::Amber3200K: return QStringLiteral("night");
    default: return QStringLiteral("neutral");
    }
}

inline QString mangaWarmthPresetLabel(MangaWarmthPreset p) {
    switch (p) {
    case MangaWarmthPreset::Warm4500K: return QStringLiteral("Warm");
    case MangaWarmthPreset::Amber3200K: return QStringLiteral("Night");
    default: return QStringLiteral("Off");
    }
}

inline MangaLibraryType parseMangaLibraryType(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("suwayomi") || v == QLatin1String("tachiyomi") || v == QLatin1String("mihon"))
        return MangaLibraryType::Suwayomi;
    if (v == QLatin1String("mangayomi") || v == QLatin1String("mangayomi_js") || v == QLatin1String("js"))
        return MangaLibraryType::MangayomiJs;
    if (v == QLatin1String("local_cbz") || v == QLatin1String("local") || v == QLatin1String("cbz"))
        return MangaLibraryType::LocalCbz;
    return MangaLibraryType::Kavita;
}

inline QString mangaLibraryTypeKey(MangaLibraryType type) {
    switch (type) {
    case MangaLibraryType::Suwayomi: return QStringLiteral("suwayomi");
    case MangaLibraryType::MangayomiJs: return QStringLiteral("mangayomi_js");
    case MangaLibraryType::LocalCbz: return QStringLiteral("local_cbz");
    case MangaLibraryType::Kavita: return QStringLiteral("kavita");
    }
    return QStringLiteral("kavita");
}

inline QString mangaLibraryTypeLabel(MangaLibraryType type) {
    switch (type) {
    case MangaLibraryType::Suwayomi: return QStringLiteral("Suwayomi Server");
    case MangaLibraryType::MangayomiJs: return QStringLiteral("Manga Extensions");
    case MangaLibraryType::LocalCbz: return QStringLiteral("Local CBZ Folder");
    case MangaLibraryType::Kavita: return QStringLiteral("Kavita Server");
    }
    return QStringLiteral("Kavita Server");
}

// ---------------------------------------------------------------------------
// Canonical Readability Identity & Health Models (manga_health.json)
// ---------------------------------------------------------------------------

inline QString normalizeMangaPath(const QString &raw) {
    QString p = raw.trimmed();
    while (p.startsWith(QLatin1Char('/')))
        p.remove(0, 1);
    while (p.endsWith(QLatin1Char('/')))
        p.chop(1);
    return p;
}

inline QString normalizedMangaIdentityKey(const QString &sourceId, const QString &pathOrUrl) {
    const QString sid = sourceId.trimmed().toLower();
    const QString normPath = normalizeMangaPath(pathOrUrl);
    if (sid.isEmpty() || normPath.isEmpty())
        return {};
    return sid + QLatin1Char('|') + normPath;
}

struct MangaHealthRecord {
    bool broken = false;
    QString reason;
    qint64 checkedAtEpochMs = 0;

    QString statusString() const {
        return broken ? QStringLiteral("broken") : QStringLiteral("ok");
    }
};

struct SeriesUserMeta {
    bool favorite = false;
    QStringList tags;
    QHash<QString, qint64> tagTimestamps; // tag -> epoch ms when applied
    qint64 lastReadEpochMs = 0;
    int lastChapterIndex = 0;
    int lastPageRead = 0;
    int totalChapters = 0;
};

// ---------------------------------------------------------------------------
// Multi-Library Profile & Extension Models (Kavita + Suwayomi + Mangayomi JS + Local CBZ)
// ---------------------------------------------------------------------------

struct MangaLibraryProfile {
    QString id;
    QString name;
    MangaLibraryType type = MangaLibraryType::Kavita;

    // Kavita / Suwayomi server fields
    QString serverUrl;
    QString authMode = QStringLiteral("rest"); // Kavita: rest | opds
    QString opdsUrl;
    QString username;
    QString password; // Optional Basic Auth for Suwayomi
    QString token;
    QString apiKey;
    bool allowSelfSignedSsl = false;

    // Mangayomi JS / Suwayomi extension repo URLs & persisted language filter
    QStringList repoUrls;
    QString preferredLang;

    // Local CBZ / ZIP folder library path (defaults to ~/DuoLibrary/Manga when empty)
    QString localDir;

    bool isConfigured() const {
        if (type == MangaLibraryType::Kavita) {
            if (authMode == QLatin1String("opds"))
                return !opdsUrl.trimmed().isEmpty();
            return !serverUrl.trimmed().isEmpty();
        }
        if (type == MangaLibraryType::Suwayomi)
            return !serverUrl.trimmed().isEmpty();
        return true; // MangayomiJs and LocalCbz are valid immediately
    }
};

struct MangaExtensionMeta {
    QString id;          // pkgName (Suwayomi) or extension id (Mangayomi JS)
    QString name;
    QString lang;
    QString version;
    QString iconUrl;
    QString sourceUrl;   // Direct JS URL for Mangayomi JS
    QString baseUrl;     // Site baseUrl for Mangayomi JS
    QString repoUrl;
    QString localPath;
    bool installed = false;
    bool hasUpdate = false;
    bool isNsfw = false;
    bool isSuwayomi = false;
};

struct MangaSourceMeta {
    QString id;
    QString name;
    QString lang;
    QString iconUrl;
    bool supportsLatest = true;
    bool isSuwayomi = false;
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
    QString offlineCbzPath; // Standard single-file .cbz archive path (transparent fallback to loose PNGs)

    // External Tachiyomi/Suwayomi, Mangayomi JS, or Local CBZ chapter bindings
    QString externalBackend; // "" (Kavita) | "suwayomi" | "mangayomi_js" | "local_cbz"
    QString externalLibraryId;
    QString externalSourceId;
    QString externalChapterUrl;
    int suwayomiChapterId = 0;
    QStringList externalPageUrls;
    QMap<QString, QString> pageHeaders;

    bool isExternal() const { return !externalBackend.isEmpty(); }

    QString uniqueKey() const {
        if (!offlineKey.isEmpty())
            return offlineKey;
        if (externalBackend == QLatin1String("suwayomi") && suwayomiChapterId > 0)
            return QStringLiteral("suw_%1").arg(suwayomiChapterId);
        if (externalBackend == QLatin1String("mangayomi_js") && !externalChapterUrl.isEmpty()) {
            const QByteArray dig = QCryptographicHash::hash(
                                       (externalSourceId + QLatin1Char('|') + externalChapterUrl).toUtf8(),
                                       QCryptographicHash::Sha1)
                                       .toHex()
                                       .left(16);
            return QStringLiteral("mjs_%1").arg(QString::fromLatin1(dig));
        }
        if (externalBackend == QLatin1String("local_cbz") && !offlineCbzPath.isEmpty()) {
            const QByteArray dig = QCryptographicHash::hash(offlineCbzPath.toUtf8(), QCryptographicHash::Sha1)
                                       .toHex()
                                       .left(16);
            return QStringLiteral("cbz_%1").arg(QString::fromLatin1(dig));
        }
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

    // Optional external manga metadata (Suwayomi / Mangayomi JS / Local CBZ)
    QString externalBackend; // "" | "suwayomi" | "mangayomi_js" | "local_cbz"
    QString externalLibraryId;
    QString externalSourceId;
    QString externalSourceName;
    QString externalUrl;
    QString author;
    QString status;
    QString genres;
    int suwayomiMangaId = 0;
    bool inLibrary = false;
    int unreadCount = 0;

    // DuoManga v4 unified user metadata (favorites, custom tags, history, local CBZ)
    bool favorite = false;
    QStringList tags;
    QHash<QString, qint64> tagTimestamps; // tag -> epoch ms when applied
    qint64 lastReadEpochMs = 0;
    int lastChapterIndex = 0;
    int lastPageRead = 0;
    int totalChapters = 0;
    QString localCbzPath;

    bool hasTag(const QString &tag) const {
        for (const QString &t : tags) {
            if (t.compare(tag, Qt::CaseInsensitive) == 0)
                return true;
        }
        return false;
    }

    QString externalUniqueKey() const {
        if (externalBackend == QLatin1String("suwayomi") && suwayomiMangaId > 0)
            return QStringLiteral("suw_m_%1").arg(suwayomiMangaId);
        if (externalBackend == QLatin1String("local_cbz") && !localCbzPath.isEmpty()) {
            const QByteArray dig = QCryptographicHash::hash(localCbzPath.toUtf8(), QCryptographicHash::Sha1)
                                       .toHex()
                                       .left(16);
            return QStringLiteral("cbz_m_%1").arg(QString::fromLatin1(dig));
        }
        const QByteArray dig = QCryptographicHash::hash(
                                   (externalSourceId + QLatin1Char('|') + externalUrl).toUtf8(),
                                   QCryptographicHash::Sha1)
                                   .toHex()
                                   .left(16);
        return QStringLiteral("mjs_m_%1").arg(QString::fromLatin1(dig));
    }

    // Canonical identity key used across series_meta.json for Kavita, Suwayomi, Mangayomi JS, and LocalCbz
    QString seriesMetaKey() const {
        if (externalBackend == QLatin1String("suwayomi") ||
            externalBackend == QLatin1String("mangayomi_js") ||
            externalBackend == QLatin1String("local_cbz")) {
            return externalUniqueKey();
        }
        if (id > 0)
            return QStringLiteral("kav_%1_%2").arg(libraryId).arg(id);
        if (!opdsHref.isEmpty()) {
            const QByteArray dig = QCryptographicHash::hash(opdsHref.toUtf8(), QCryptographicHash::Sha1)
                                       .toHex()
                                       .left(16);
            return QStringLiteral("opds_m_%1").arg(QString::fromLatin1(dig));
        }
        const QByteArray dig = QCryptographicHash::hash(displayTitle().toLower().toUtf8(), QCryptographicHash::Sha1)
                                   .toHex()
                                   .left(16);
        return QStringLiteral("title_%1").arg(QString::fromLatin1(dig));
    }

    // Canonical readability key for manga_health.json: sourceId|normalizedPath
    QString readabilityIdentityKey() const {
        if (externalBackend == QLatin1String("suwayomi")) {
            const QString src = QStringLiteral("suwayomi:") +
                                (externalSourceId.trimmed().isEmpty() ? QStringLiteral("0") : externalSourceId.trimmed());
            if (suwayomiMangaId > 0)
                return normalizedMangaIdentityKey(src, QString::number(suwayomiMangaId));
            if (!externalUrl.isEmpty())
                return normalizedMangaIdentityKey(src, externalUrl);
            return {};
        }
        if (!externalSourceId.trimmed().isEmpty() && !externalUrl.trimmed().isEmpty())
            return normalizedMangaIdentityKey(externalSourceId, externalUrl);
        return {};
    }

    QString displayTitle() const {
        return name.isEmpty() ? localizedName : name;
    }
};

struct MangaDownloadJob {
    QString chapterKey;
    QString seriesTitle;
    QString chapterTitle;
    KavitaChapter chapter;
    QString status = QStringLiteral("Queued"); // Queued | Downloading | Paused | Done | Failed | Cancelled
    int donePages = 0;
    int totalPages = 0;
    int activeWorkers = 0;
    bool throttled = false;
    QString error;
};

struct KavitaConfig {
    QString serverUrl;
    QString authMode = QStringLiteral("rest"); // rest | opds
    QString opdsUrl;
    QString username;
    QString token;
    QString apiKey;
    QString themeMode = QStringLiteral("midnight");
    QString canvasTheme = QStringLiteral("softdark");  // softdark (low-ghost IPS LCD) | midnight | paper
    QString viewMode = QStringLiteral("continuous");
    QString readingDirection = QStringLiteral("rtl");
    QString scrollStick = QStringLiteral("right");     // right | left | both | off
    QString dpadScrollMode = QStringLiteral("smooth"); // smooth | page | off
    QString pageDpadMode = QStringLiteral("lr_only");  // lr_only | lr_ud_pan | off
    QString downloadConcurrency = QStringLiteral("smart"); // safe | smart | fast
    QString warmthPreset = QStringLiteral("neutral");  // neutral | warm | night
    bool autoCropMargins = true;                       // GPU zero-copy white/black margin auto-crop
    bool antiMoireFilter = true;                       // Adreno 610 mipmap + 4-tap rotated-grid halftone anti-moiré
    bool crispInkBoost = false;                        // GPU contrast boost for faded scans
    bool smartSpreadSplit = true;                      // Auto-split wide 2-page spreads in single-page modes
    bool grayscaleFastPath = true;                     // Single-channel GL_R8 texture fast path for B&W manga
    bool autoDimDeck = false;                          // OFF by default! Never inherits legacy autoSleepBottomDeck: true
    bool autoSleepBottomDeck = false;                  // Deprecated v3 compat alias (kept only for transitional compilation)
    bool continuousChapters = true;                    // auto-flow across chapter boundaries with pre-buffering
    int scrollSpeed = 5;                               // 1..10
    int autoScrollSpeed = 3;                           // 1..10 (exact 60 Hz physical-pixel cadence)
    int stickAcceleration = 50;                        // 0..100%
    int trackpadAccel = 65;                            // 0..100% (thumb trackpad velocity & kinetic fling boost)
    bool trackpadOnLeft = false;                       // false = Right side (default), true = Left side
    int zoomPercent = 100;                             // 100..175
    bool mirrorTopOnKeyboard = true;
    bool allowSelfSignedSsl = false;
    QString libraryViewMode = QStringLiteral("cards"); // cards | list | compact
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

    QVector<MangaLibraryProfile> libraries;
    QString activeLibraryId;

    bool hasSession() const {
        if (authMode == QLatin1String("opds"))
            return !opdsUrl.trimmed().isEmpty();
        return !serverUrl.trimmed().isEmpty() && !token.trimmed().isEmpty() &&
               !apiKey.trimmed().isEmpty();
    }

    bool hasAnyLibrary() const {
        return !libraries.isEmpty() || hasSession();
    }

    const MangaLibraryProfile *findLibrary(const QString &libId) const {
        for (const auto &lib : libraries) {
            if (lib.id == libId)
                return &lib;
        }
        return nullptr;
    }

    MangaLibraryProfile *findLibraryMut(const QString &libId) {
        for (auto &lib : libraries) {
            if (lib.id == libId)
                return &lib;
        }
        return nullptr;
    }

    const MangaLibraryProfile *activeLibrary() const {
        if (const auto *p = findLibrary(activeLibraryId))
            return p;
        return libraries.isEmpty() ? nullptr : &libraries.first();
    }
};

} // namespace duomanga
