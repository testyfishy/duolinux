#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "kavita_models.h"
#include "smooth_manga_canvas.h"

#include <QCheckBox>
#include <QElapsedTimer>
#include <QHash>
#include <QMap>
#include <QPair>
#include <QPixmap>
#include <QSet>
#include <QVector>
#include <QWidget>

class QAbstractScrollArea;
class QCloseEvent;
class QComboBox;
class QFrame;
class QGridLayout;
class QHBoxLayout;
class QKeyEvent;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPaintEvent;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QVBoxLayout;
class QWheelEvent;

namespace duoshared {
class DuoAlphabetOverlay;
class DuoDarkTrackpadOverlay;
using DuoDarkTrackpad = DuoDarkTrackpadOverlay;
class DuoGamepad;
class DuoHeaderBar;
class DuoInlineTrackpadWidget;
class DuoOskDeckPlaceholder;
class DuoOskDockHost;
class DuoOskWatcher;
class DuoScrubOverlay;
class DuoStageGestureFilter;
} // namespace duoshared

namespace duomanga {

class KavitaClient;
class SuwayomiClient;
class MangayomiEngine;
class MangaLoupeWidget;

// Custom vector toggle checkbox matching DuoSteam's unmistakable ON/OFF legibility:
// ON = DuoManga violet fill (#7E22CE / #A855F7) + bold white checkmark (✓)
// OFF = Subtle dark box (#1E293B / #475569) + bold crimson X (✕)
class DuoToggleCheckBox : public QCheckBox {
    Q_OBJECT
public:
    explicit DuoToggleCheckBox(const QString &text, QWidget *parent = nullptr);

    void setLightMode(bool light);
    bool isLightMode() const { return m_lightMode; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    QRect indicatorRect() const;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override;

private:
    bool m_lightMode = false;
};

struct MangaStageListEntry {
    QString title;
    QString subtitle;
    QString coverKey;
    QString coverUrl;
    QMap<QString, QString> coverHeaders;
    bool broken = false;
    QString brokenReason;
    int offlineCount = 0;
    int totalChapters = 0;
    bool inLibrary = false;
};

enum class MangaStageScrollIndexMode {
    Off = 0,
    Alpha = 1,
    FuzzyChapter = 2,
};

enum class MangaBrowserViewMode {
    List = 0,
    Compact = 1,
    Cards = 2,
};

class MangaStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoMangaSelfTest;
public:
    explicit MangaStageWindow(KavitaClient *client, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void showSeriesIdle(const KavitaSeries &series, const QMap<QString, QString> &coverHeaders = {});

    // Page 3: Full-Height Dual-Screen Visual Browser Stage (DSI-1 1200x675)
    void showLibraryBrowser(const QString &kicker,
                            const QString &title,
                            const QVector<MangaStageListEntry> &entries,
                            int selectedRow,
                            MangaStageScrollIndexMode scrollIndexMode = MangaStageScrollIndexMode::Alpha,
                            bool showCovers = true);
    void appendLibraryBrowserEntries(const QString &title,
                                     const QVector<MangaStageListEntry> &entries);
    void setBrowserTitle(const QString &title);
    void setBrowserViewMode(const QString &mode);
    QString browserViewMode() const;
    void showActiveReaderIfOpen();
    void setBrowserSelectedRow(int row);
    void updateBrowserItemText(int row, const QString &text);
    void updateBrowserItemBroken(int row, bool broken, const QString &reason);
    void updateBrowserItemOffline(int row, int offlineCount, int totalChapters);
    void updateBrowserItemInLibrary(int row, bool inLibrary);

    void openChapter(const KavitaChapter &chapter, int startPage = -1);
    void closeChapter();

    void setViewMode(MangaViewMode mode);
    void setReadingDirection(ReadingDirection dir);
    void setZoomPercent(int zoomPercent);
    void setContinuousChapters(bool enabled);
    void setCanvasTheme(const QString &canvasTheme);
    void setAutoCropMargins(bool enabled);
    void setAntiMoireFilter(bool enabled);
    void setWarmthPreset(MangaWarmthPreset preset);
    void setCrispInkBoost(bool enabled);
    void setSmartSpreadSplit(bool enabled);
    void setGrayscaleFastPath(bool enabled);
    void showBrightnessFeedback(int percent);
    SmoothMangaCanvas *mangaCanvas() const { return m_mangaCanvas; }
    void focusNormalizedPoint(const QPointF &normPt, int panelIdx = -1);
    QImage currentPageImage() const;
    QVector<QRectF> currentPagePanels() const;
    int currentPanelIndex() const;
    int currentPagePanelCount() const;

    // Unified 60 fps IPS LCD GPU smooth scroll, trackpad fling & teleprompter controls
    void setScrollConfig(int speed, int accel);
    void setTrackpadAccel(int accel);
    void setDpadScrollDirection(int dirY);
    void setStickScrollAxes(double axisX, double axisY);
    void setAutoScrollEnabled(bool enabled);
    bool isAutoScrollEnabled() const;
    void setAutoScrollSpeed(int speed);
    void forwardWheelEvent(QWheelEvent *event);
    void stopScrollMotion();
    MangaScrollPerfStats scrollPerfStats() const;
    void resetScrollPerfStats();

    void goToPage(int pageIndex, bool syncRemote = true, bool startAtLastPanel = false);
    void stepPage(int logicalDelta);      // +1 = next reading page/panel, -1 = previous
    void stepHorizontal(int visualDelta); // +1 = visual right, -1 = visual left (handles RTL/LTR)
    void scrollVertical(int deltaPixels);
    void scrollVerticalF(double deltaPixels);
    void applyScrollFling(double velPxPerSec);
    void scrollHorizontal(int deltaPixels);
    bool canPanVertically() const;
    bool canPanHorizontally() const;
    bool panOrStepHorizontal(int visualDelta, int pixels = 120);
    bool panOrStepVertical(int dir, int pixels = 120);
    void applyChapterInfo(int chapterId, int pages, int format);
    void flushReadingProgress();
    void showPageScrub(int pageIndex, int totalPages, const QString &subtitle = {});
    void hidePageScrub();
    void showTransientBanner(const QString &text, int durationMs = 1800);
    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;

    int currentPage() const { return m_currentPage; }
    int totalPages() const { return m_chapter.pages; }
    bool hasActiveChapter() const { return m_hasChapter; }
    MangaViewMode viewMode() const { return m_viewMode; }
    ReadingDirection readingDirection() const { return m_direction; }
    int zoomPercent() const { return m_zoomPercent; }
    bool continuousChapters() const { return m_continuousChapters; }

public Q_SLOTS:
    void onPageReady(const QString &chapterKey, int pageIndex, const QPixmap &pixmap, bool ok, const QString &error);
    void onPageDecodedReady(const QString &chapterKey, int pageIndex, const duomanga::DecodedMangaPage &decoded, bool ok, const QString &error);
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void chapterStateChanged(const duomanga::KavitaChapter &chapter, int currentPage, bool active);
    void pageContentUpdated(int pageIndex);
    void panelStateChanged(int pageIndex, int panelIndex, int panelCount);
    void chapterStepRequested(int delta);
    void autoChapterFlowRequested(int delta);
    void prefetchChapterRequested(int delta);
    void topBrightnessChanged(int percent);
    void autoScrollChanged(bool running);
    void closeRequested();
    void browserRowSelected(int row);
    void browserRowActivated(int row);
    void browserRowContextMenuRequested(int row, const QPoint &globalPos);
    void browserNearBottom();
    void browserViewModeChanged(const QString &mode);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    KavitaClient *m_client = nullptr;
    QStackedWidget *m_stack = nullptr;
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;
    duoshared::DuoStageGestureFilter *m_brightnessGesture = nullptr;
    duoshared::DuoScrubOverlay *m_scrubOverlay = nullptr;
    int m_preDockIdx = 0;

    // Page 0: Idle showcase
    QLabel *m_idleCoverLabel = nullptr;
    QLabel *m_idleTitleLabel = nullptr;
    QLabel *m_idleMetaLabel = nullptr;
    QString m_expectedIdleCoverKey;

    // Page 1: Full-Bleed Pure-Art 60fps GPU Manga Canvas Stage
    SmoothMangaCanvas *m_mangaCanvas = nullptr;
    QHash<int, QImage> m_loadedPages;
    QLabel *m_bannerPill = nullptr;
    QTimer *m_bannerTimer = nullptr;
    QTimer *m_pageNotifyTimer = nullptr;
    bool m_pageNotifyDirty = false;

    // Page 3: Full-Height Dual-Screen Visual Browser Stage
    QLabel *m_browserKickerLabel = nullptr;
    QLabel *m_browserTitleLabel = nullptr;
    QWidget *m_browserViewToggleWrap = nullptr;
    QPushButton *m_viewCardsBtn = nullptr;
    QPushButton *m_viewListBtn = nullptr;
    QPushButton *m_viewCompactBtn = nullptr;
    QListWidget *m_browserList = nullptr;
    duoshared::DuoAlphabetOverlay *m_browserOverlay = nullptr;
    QVector<MangaStageListEntry> m_browserEntries;
    QHash<QString, QVector<int>> m_browserCoverRows;
    QHash<QString, QPixmap> m_stageCoverCache;
    MangaStageScrollIndexMode m_browserScrollIndexMode = MangaStageScrollIndexMode::Alpha;
    MangaBrowserViewMode m_browserViewMode = MangaBrowserViewMode::Cards;
    bool m_browserShowCovers = true;
    bool m_suppressBrowserRowSignal = false;
    QTimer *m_browserLongPressTimer = nullptr;
    QPoint m_browserPressPos;
    QPoint m_browserPressGlobalPos;
    int m_browserPressRow = -1;
    bool m_browserLongPressTriggered = false;
    qint64 m_lastContextMenuMs = 0;

    KavitaChapter m_chapter;
    bool m_hasChapter = false;
    int m_currentPage = 0;
    MangaViewMode m_viewMode = MangaViewMode::ContinuousScroll;
    ReadingDirection m_direction = ReadingDirection::Rtl;
    int m_zoomPercent = 100;
    QString m_canvasTheme = QStringLiteral("softdark");
    bool m_continuousChapters = true;
    bool m_ignoreScrollUpdate = false;
    QTimer *m_progressSyncTimer = nullptr;
    bool m_progressDirty = false;

    // Continuous multi-chapter edge auto-flow & pre-buffer guards
    bool m_prefetchedNext = false;
    bool m_prefetchedPrev = false;
    QElapsedTimer m_edgeFlowCooldown;

    void buildUi();
    QSize activeBrowserCoverSize() const;
    void applyBrowserViewModeUi();
    QListWidgetItem *createBrowserListItem(const MangaStageListEntry &e);
    void rebuildBrowserItemsFromEntries(int selectedRow);
    void rebuildCanvas();
    void requestWindowAround(int centerPage);
    void onCanvasScrolled();
    void onCanvasOverscrollEdge(int deltaDir);
    void scheduleProgressSync();
    void flushProgressSync();
    void checkPrefetchThresholds();
};

class MangaDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoMangaSelfTest;
public:
    explicit MangaDeckWindow(KavitaClient *client, MangaStageWindow *stageWin, QWidget *parent = nullptr);
    ~MangaDeckWindow() override;

    void autoConnectSavedSession();
    void ensureDefaultLibraryAndEnter();
    void applyTheme(duoshared::ThemeMode mode);
    void refreshOfflineList();
    void setScreenSummary(const QString &summary);

    // Programmatic library & tag helpers (also used by selftest)
    QString addLibraryProfile(const MangaLibraryProfile &profile, bool activate = true);
    bool removeLibraryProfile(const QString &libraryId);
    void activateLibraryProfile(const QString &libId);
    bool addCustomTag(const QString &tagName);
    bool removeCustomTag(const QString &tagName);
    void toggleSeriesTag(KavitaSeries &series, const QString &tagName);
    void toggleSeriesFavorite(KavitaSeries &series);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assign);
    void onStageChapterStateChanged(const duomanga::KavitaChapter &chapter, int currentPage, bool active);
    void onStageChapterStepRequested(int delta);
    void onStageAutoChapterFlowRequested(int delta);
    void onStagePrefetchChapterRequested(int delta);

Q_SIGNALS:
    void quitRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onPingServer();
    void onServerPinged(bool ok, const QString &normalizedUrl, const QString &message);
    void onLogin();
    void onAuthenticated(bool ok, const QString &username, const QString &token, const QString &apiKey, const QString &error);
    void onLibrariesLoaded(bool ok, const QVector<duomanga::KavitaLibrary> &libs, const QString &error);
    void onOnDeckLoaded(bool ok, const QVector<duomanga::KavitaSeries> &series, const QString &error);
    void onLibrarySeriesLoaded(int libraryId, bool ok, const QVector<duomanga::KavitaSeries> &series, const QString &error);
    void onSearchResultsLoaded(bool ok, const QVector<duomanga::KavitaSeries> &series, const QString &error);
    void onSeriesVolumesLoaded(int seriesId, bool ok, const QVector<duomanga::KavitaVolume> &volumes, const QString &error);
    void onOpdsCatalogLoaded(const QString &feedTitle, bool ok, const QVector<duomanga::KavitaSeries> &entries, const QString &error);
    void onChapterInfoLoaded(int chapterId, bool ok, int pages, int seriesFormat, const QString &error);
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);
    void onOfflineDownloadProgress(const QString &chapterKey, int donePages, int totalPages);
    void onOfflineDownloadFinished(const QString &chapterKey, bool ok, const QString &error);

    // Suwayomi slots
    void onSuwayomiServerPinged(bool ok, const QString &normalizedUrl, const QString &message);
    void onSuwayomiReposLoaded(bool ok, const QStringList &repos, const QString &error);
    void onSuwayomiReposSaved(bool ok, const QStringList &repos, const QString &error);
    void onSuwayomiExtensionsLoaded(bool ok, const QVector<duomanga::MangaExtensionMeta> &extensions, const QString &error);
    void onSuwayomiExtensionUpdated(bool ok, const duomanga::MangaExtensionMeta &ext, const QString &error);
    void onSuwayomiSourcesLoaded(bool ok, const QVector<duomanga::MangaSourceMeta> &sources, const QString &error);
    void onSuwayomiSourceMangaLoaded(const QString &sourceId, const QString &mode, int page, bool ok,
                                     const QVector<duomanga::KavitaSeries> &mangas, bool hasNextPage, const QString &error);
    void onSuwayomiLibraryLoaded(bool ok, const QVector<duomanga::KavitaSeries> &mangas, const QString &error);
    void onSuwayomiMangaDetailLoaded(int mangaId, bool ok, const duomanga::KavitaSeries &series,
                                     const QVector<duomanga::KavitaChapter> &chapters, const QString &error);
    void onSuwayomiMangaDetailProbed(const QString &probeKey, int mangaId, bool readable, int chapterCount, const QString &reason);
    void onSuwayomiLibraryToggled(int mangaId, bool ok, bool inLibrary, const QString &error);
    void onSuwayomiChapterPagesLoaded(int chapterId, const QString &requestTag, bool ok,
                                      const QStringList &pageUrls, const QString &error);

    // Mangayomi JS slots
    void onJsRepoLoaded(const QString &libraryId, const QString &repoUrl, bool ok,
                        const QVector<duomanga::MangaExtensionMeta> &extensions, const QString &error);
    void onJsExtensionInstalled(const QString &libraryId, bool ok,
                                const duomanga::MangaExtensionMeta &ext, const QString &error);
    void onJsExtensionUninstalled(const QString &libraryId, const QString &extId);
    void onJsMangaListLoaded(const QString &libraryId, const QString &extId, const QString &mode, int page, bool ok,
                             const QVector<duomanga::KavitaSeries> &mangas, bool hasNextPage, const QString &error);
    void onJsGlobalBrowseChunk(const QString &libraryId, const QString &extId, const QString &extName,
                               int page, bool showLatest, const QVector<duomanga::KavitaSeries> &mangas);
    void onJsGlobalBrowseFinished(const QString &libraryId, int page, bool showLatest,
                                  int totalMangas, int okSources, int failedSources);
    void onJsGlobalSearchChunk(const QString &libraryId, const QString &extId, const QString &extName,
                               const QVector<duomanga::KavitaSeries> &mangas);
    void onJsGlobalSearchFinished(const QString &libraryId, int totalMatches);
    void onJsMangaDetailLoaded(const QString &libraryId, const QString &extId, bool ok,
                               const duomanga::KavitaSeries &series, const QVector<duomanga::KavitaChapter> &chapters,
                               const QString &error);
    void onJsChapterPagesLoaded(const QString &libraryId, const QString &extId, const QString &chapterUrl,
                                const QString &requestTag, bool ok, const QStringList &pageUrls,
                                const QMap<QString, QString> &headers, const QString &error);
    void onJsMangaHealthProbed(const QString &mangaKey, const QString &sourceId, const QString &url,
                               bool broken, const QString &reason);
    void onJsMangaHealthProbeProgress(int doneCount, int totalCount, int brokenCount);
    void onJsMangaHealthProbeFinished(int checkedCount, int brokenCount, bool cancelled);

private:
    enum MainTab {
        TabReader = 0,
        TabLibrary = 1,
        TabDiscover = 2,
        TabSettings = 3,
    };

    enum LibrarySubView {
        LibSubSeries = 0,
        LibSubChapters = 1,
        LibSubDownloads = 2,
    };

    enum ReaderViewPage {
        ReaderViewHome = 0,
        ReaderViewLoupe = 1,
        ReaderViewTools = 2,
    };

    enum ReaderToolTab {
        ReaderToolDisplay = 0,
        ReaderToolScroll = 1,
        ReaderToolLoupe = 2,
        ReaderToolChapters = 3,
    };

    enum SettingsCategory {
        SettingsSources = 0,
        SettingsLibraries = 1,
        SettingsTags = 2,
        SettingsReading = 3,
        SettingsControls = 4,
        SettingsBackup = 5,
        SettingsAbout = 6,
    };

    KavitaClient *m_client = nullptr;
    SuwayomiClient *m_suwayomi = nullptr;
    MangayomiEngine *m_mangayomi = nullptr;
    MangaStageWindow *m_stageWin = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    KavitaConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr;
    QVBoxLayout *m_rootLayout = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;
    duoshared::DuoDarkTrackpad *m_darkTrackpad = nullptr;
    QTimer *m_readerIdleTimer = nullptr;
    QTimer *m_configSaveTimer = nullptr;
    QTimer *m_sessionTickTimer = nullptr;
    QElapsedTimer m_readingSessionTimer;
    int m_sessionPagesTurned = 0;
    int m_lastSessionPage = -1;
    bool m_deckAsleep = false;
    bool m_lastDualScreen = true;
    bool m_testingLibraryServer = false;

    // Optional Kavita direct login page (index 0; app boots straight to index 1 MainPage!)
    QPushButton *m_authRestBtn = nullptr;
    QPushButton *m_authOpdsBtn = nullptr;
    QLineEdit *m_serverEdit = nullptr;
    QPushButton *m_serverOskBtn = nullptr;
    QLabel *m_serverStatusLabel = nullptr;
    QWidget *m_restCredWidget = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QPushButton *m_signInBtn = nullptr;
    QPushButton *m_loginThemeBtn = nullptr;
    QLabel *m_loginErrorLabel = nullptr;

    // Main Page (4-Tab Header: Reader | Library | Discover | Settings)
    duoshared::DuoHeaderBar *m_headerBar = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    QStackedWidget *m_tabStack = nullptr;

    // =========================================================================
    // Tab 0: Redesigned 2-Column Reader Deck (Metrics + Large Thumb Trackpad)
    // =========================================================================
    QStackedWidget *m_readerViewStack = nullptr;
    QStackedWidget *m_readerToolsStack = nullptr;
    QLabel *m_readerTitleLabel = nullptr;
    QLabel *m_readerSubtitleLabel = nullptr;
    QPushButton *m_retryChapterBtn = nullptr;
    QPushButton *m_migrateReaderBtn = nullptr;
    QPushButton *m_readerLoupeQuickBtn = nullptr;
    QPushButton *m_readerToolsBtn = nullptr;
    QPushButton *m_dimBtn = nullptr;
    QPushButton *m_closeChapterBtn = nullptr;

    QHBoxLayout *m_readDeckBodyLayout = nullptr;
    QFrame *m_metricsCard = nullptr;
    QFrame *m_trackpadCard = nullptr;
    QLabel *m_metricsPosLabel = nullptr;
    QProgressBar *m_metricsProgressBar = nullptr;
    QLabel *m_metricsMetaLabel = nullptr;
    QLabel *m_metricsSessionLabel = nullptr;
    QPushButton *m_prevChapterBtn = nullptr;
    QPushButton *m_nextChapterBtn = nullptr;
    QPushButton *m_homeLoupeBtn = nullptr;
    QPushButton *m_homeAutoScrollBtn = nullptr;
    QPushButton *m_trackpadSwapBtn = nullptr;
    duoshared::DuoInlineTrackpadWidget *m_inlineTrackpad = nullptr;

    // Reader View 1: Full-Deck 1-Tap Live 2.5x Panel Loupe
    QPushButton *m_loupeBackBtn = nullptr;
    QPushButton *m_loupePanelFlowBtn = nullptr;
    QPushButton *m_loupeZoomToggleBtn = nullptr;
    MangaLoupeWidget *m_loupeWidget = nullptr;

    // Reader View 2: Consolidated 4-Tab Tools Drawer (Display | Layout & Scroll | Loupe | Chapters)
    QPushButton *m_readerToolsBackBtn = nullptr;
    QPushButton *m_readerSubDisplayBtn = nullptr;
    QPushButton *m_readerSubScrollBtn = nullptr;
    QPushButton *m_readerSubLoupeBtn = nullptr;
    QPushButton *m_readerSubChaptersBtn = nullptr;

    // Tool 0: Display & Filters
    duoshared::TouchSlider *m_topBrightnessSlider = nullptr;
    QLabel *m_topBrightnessLabel = nullptr;
    QPushButton *m_canvasSoftDarkBtn = nullptr;
    QPushButton *m_canvasMidnightBtn = nullptr;
    QPushButton *m_canvasPaperBtn = nullptr;
    QPushButton *m_autoCropBtn = nullptr;
    QPushButton *m_antiMoireBtn = nullptr;
    QPushButton *m_warmthBtn = nullptr;
    QPushButton *m_crispInkBtn = nullptr;
    QPushButton *m_spreadSplitBtn = nullptr;
    QPushButton *m_grayscaleToolBtn = nullptr;

    // Tool 1: Layout & Scroll
    QPushButton *m_viewContBtn = nullptr;
    QPushButton *m_viewWidthBtn = nullptr;
    QPushButton *m_viewHeightBtn = nullptr;
    QPushButton *m_viewPanelBtn = nullptr;
    QPushButton *m_dirRtlBtn = nullptr;
    QPushButton *m_dirLtrBtn = nullptr;
    QPushButton *m_zoomDecBtn = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QPushButton *m_zoomIncBtn = nullptr;
    QPushButton *m_autoScrollToggleBtn = nullptr;
    duoshared::TouchSlider *m_autoScrollSpeedSlider = nullptr;
    QLabel *m_autoScrollSpeedLabel = nullptr;
    duoshared::TouchSlider *m_readerSpeedSlider = nullptr;
    QLabel *m_readerSpeedLabel = nullptr;
    duoshared::TouchSlider *m_readerAccelSlider = nullptr;
    QLabel *m_readerAccelLabel = nullptr;
    QPushButton *m_trackpadAccelDecBtn = nullptr;
    duoshared::TouchSlider *m_readerTrackpadAccelSlider = nullptr;
    QPushButton *m_trackpadAccelIncBtn = nullptr;
    QLabel *m_readerTrackpadAccelLabel = nullptr;

    // Tool 3: Chapters & Actions
    QPushButton *m_toolPageBack5Btn = nullptr;
    QLabel *m_toolPagePosLabel = nullptr;
    QPushButton *m_toolPageFwd5Btn = nullptr;
    QPushButton *m_toolDownloadChBtn = nullptr;
    QPushButton *m_toolMigrateBtn = nullptr;
    QPushButton *m_toolFavBtn = nullptr;
    QListWidget *m_readerChaptersList = nullptr;

    // =========================================================================
    // Tab 1: Unified Library Tab (Zero 3-Level Nesting!)
    // =========================================================================
    QWidget *m_librarySwitcherWrap = nullptr;
    QHBoxLayout *m_librarySwitcherLay = nullptr;
    QStackedWidget *m_librarySubStack = nullptr;

    // Sub 0: My Library Control Deck
    QLineEdit *m_libSearchEdit = nullptr;
    QPushButton *m_libSearchGoBtn = nullptr;
    QPushButton *m_libSearchClearBtn = nullptr;
    QComboBox *m_kavitaShelfCombo = nullptr;
    QPushButton *m_opdsBackBtn = nullptr;
    QPushButton *m_libFilterAllBtn = nullptr;
    QPushButton *m_libFilterFavBtn = nullptr;
    QPushButton *m_libFilterUnreadBtn = nullptr;
    QPushButton *m_libFilterOfflineBtn = nullptr;
    QPushButton *m_libFilterHistoryBtn = nullptr;
    QComboBox *m_libTagFilterCombo = nullptr;
    QPushButton *m_libSortBtn = nullptr;
    QFrame *m_libShowcaseCard = nullptr;
    QLabel *m_libShowcaseCover = nullptr;
    QLabel *m_libShowcaseOfflinePill = nullptr;
    QLabel *m_libShowcaseTitle = nullptr;
    QLabel *m_libShowcaseMeta = nullptr;
    QLabel *m_libShowcaseSummary = nullptr;
    QProgressBar *m_libShowcaseDlBar = nullptr;
    QPushButton *m_libShowcaseDlAllBtn = nullptr;
    QPushButton *m_libShowcaseQueueBtn = nullptr;
    QPushButton *m_libShowcaseMigrateBtn = nullptr;
    QPushButton *m_libShowcaseTagsBtn = nullptr;
    QListWidget *m_libraryLocalList = nullptr; // hidden in dual-screen mode
    QPushButton *m_libRefreshBtn = nullptr;
    QPushButton *m_libRemoveBtn = nullptr;
    QPushButton *m_libOpenChaptersBtn = nullptr;
    QPushButton *m_libContinueBtn = nullptr;

    // Sub 1: Series Detail & Chapters Action Deck
    QPushButton *m_detailBackBtn = nullptr;
    QLabel *m_detailTitleLabel = nullptr;
    QPushButton *m_detailTagsBtn = nullptr;
    QPushButton *m_detailMigrateBtn = nullptr;
    QPushButton *m_detailToggleLibBtn = nullptr;
    QFrame *m_detailCard = nullptr;
    QLabel *m_detailCoverLabel = nullptr;
    QLabel *m_detailMetaLabel = nullptr;
    QLabel *m_detailSummaryLabel = nullptr;
    QProgressBar *m_detailDlBar = nullptr;
    QPushButton *m_chFilterAllBtn = nullptr;
    QPushButton *m_chFilterUnreadBtn = nullptr;
    QPushButton *m_chFilterOfflineBtn = nullptr;
    QPushButton *m_chSortBtn = nullptr;
    QLineEdit *m_chSearchEdit = nullptr;
    QPushButton *m_chJumpUnreadBtn = nullptr;
    QListWidget *m_chaptersLocalList = nullptr; // hidden in dual-screen mode
    QPushButton *m_detailDlAllBtn = nullptr;
    QPushButton *m_detailQueueBtn = nullptr;
    QPushButton *m_detailDelCacheBtn = nullptr;
    QPushButton *m_detailReadBtn = nullptr;

    // Sub 2: Active Downloads Queue & Offline Archive
    QPushButton *m_dlBackBtn = nullptr;
    QPushButton *m_dlRetryBtn = nullptr;
    QPushButton *m_dlClearDoneBtn = nullptr;
    QPushButton *m_dlModeSafeBtn = nullptr;
    QPushButton *m_dlModeSmartBtn = nullptr;
    QPushButton *m_dlModeFastBtn = nullptr;
    QLabel *m_dlActiveTitleLabel = nullptr;
    QLabel *m_dlActiveMetaLabel = nullptr;
    QProgressBar *m_dlActiveBar = nullptr;
    QPushButton *m_dlPauseBtn = nullptr;
    QPushButton *m_dlCancelAllBtn = nullptr;
    QLabel *m_offlineStatusLabel = nullptr;
    QListWidget *m_dlQueueList = nullptr;
    QListWidget *m_offlineList = nullptr;

    // =========================================================================
    // Tab 2: Dedicated Discover Tab
    // =========================================================================
    QLineEdit *m_discoverSearchEdit = nullptr;
    QPushButton *m_discoverSearchBtn = nullptr;
    QPushButton *m_discoverClearBtn = nullptr;
    QPushButton *m_discoverPopularBtn = nullptr;
    QPushButton *m_discoverLatestBtn = nullptr;
    QPushButton *m_discoverCheckReadableBtn = nullptr;
    QLabel *m_discoverPageLabel = nullptr;
    QPushButton *m_discoverMoreBtn = nullptr;
    QPushButton *m_discoverSourcesBtn = nullptr;
    QStackedWidget *m_discoverSourcesStack = nullptr; // 0=Sources Grid, 1=Empty State CTA
    QScrollArea *m_discoverSourcesScroll = nullptr;
    QWidget *m_discoverSourcesWrap = nullptr;
    QGridLayout *m_discoverSourcesGrid = nullptr;
    QVector<QPushButton *> m_discoverSourceButtons;
    QPushButton *m_discoverEmptyCtaBtn = nullptr;
    QListWidget *m_discoverLocalList = nullptr; // hidden in dual-screen mode
    QFrame *m_discoverPreviewCard = nullptr;
    QLabel *m_discoverPreviewCover = nullptr;
    QLabel *m_discoverPreviewTitle = nullptr;
    QLabel *m_discoverPreviewLibPill = nullptr;
    QLabel *m_discoverPreviewMeta = nullptr;
    QLabel *m_discoverStatusLabel = nullptr;
    QPushButton *m_discoverOpenBtn = nullptr;

    // =========================================================================
    // Tab 3: 2-Column Grouped Settings Hub (7 Categories)
    // =========================================================================
    QListWidget *m_settingsNavList = nullptr;
    QStackedWidget *m_settingsPagesStack = nullptr;

    // Settings 0: Sources & Repos
    QLineEdit *m_srcFilterEdit = nullptr;
    QComboBox *m_srcLangCombo = nullptr;
    QPushButton *m_srcSortBtn = nullptr;
    QPushButton *m_srcToggleReposBtn = nullptr;
    QFrame *m_srcReposCard = nullptr;
    QLineEdit *m_srcRepoUrlEdit = nullptr;
    QPushButton *m_srcAddRepoBtn = nullptr;
    QComboBox *m_srcRepoCombo = nullptr;
    QPushButton *m_srcSyncRepoBtn = nullptr;
    QPushButton *m_srcRemoveRepoBtn = nullptr;
    QFrame *m_srcDetailCard = nullptr;
    QLabel *m_srcDetailTitle = nullptr;
    QLabel *m_srcDetailMeta = nullptr;
    QPushButton *m_srcInstallBtn = nullptr;
    QPushButton *m_srcBrowseBtn = nullptr;
    QPushButton *m_srcUninstallBtn = nullptr;
    QListWidget *m_srcCatalogLocalList = nullptr; // hidden in dual-screen mode
    QLabel *m_srcStatusLabel = nullptr;

    // Settings 1: Libraries
    QListWidget *m_libMgrList = nullptr;
    QPushButton *m_setActiveLibBtn = nullptr;
    QPushButton *m_newLibModeBtn = nullptr;
    QPushButton *m_deleteLibBtn = nullptr;
    QLabel *m_libMgrStatusLabel = nullptr;
    QLabel *m_libFormHeadingLabel = nullptr;
    QLineEdit *m_newLibNameEdit = nullptr;
    QComboBox *m_newLibTypeCombo = nullptr;
    QLineEdit *m_newLibUrlEdit = nullptr;
    QLineEdit *m_newLibUserEdit = nullptr;
    QLineEdit *m_newLibPassEdit = nullptr;
    QPushButton *m_testLibServerBtn = nullptr;
    QPushButton *m_libSaveBtn = nullptr;
    QPushButton *m_libCreateBtn = nullptr;
    QString m_editingLibId;

    // Settings 2: Tags
    QLineEdit *m_newTagEdit = nullptr;
    QPushButton *m_addTagBtn = nullptr;
    QListWidget *m_tagsManagerList = nullptr;
    QPushButton *m_deleteTagBtn = nullptr;
    QPushButton *m_resetTagsBtn = nullptr;
    QLabel *m_tagsStatusLabel = nullptr;

    // Settings 3: Reading
    QComboBox *m_settingsViewCombo = nullptr;
    QComboBox *m_settingsDirCombo = nullptr;
    QComboBox *m_settingsThemeCombo = nullptr;
    QComboBox *m_settingsCanvasThemeCombo = nullptr;
    QComboBox *m_settingsWarmthCombo = nullptr;
    QComboBox *m_settingsDlModeCombo = nullptr;
    DuoToggleCheckBox *m_autoCropChk = nullptr;
    DuoToggleCheckBox *m_antiMoireChk = nullptr;
    DuoToggleCheckBox *m_crispInkChk = nullptr;
    DuoToggleCheckBox *m_spreadSplitChk = nullptr;
    DuoToggleCheckBox *m_grayscaleChk = nullptr;
    DuoToggleCheckBox *m_continuousChaptersChk = nullptr;
    DuoToggleCheckBox *m_autoDimDeckChk = nullptr;
    QLabel *m_settingsSavedLabel = nullptr;

    // Settings 4: Controls
    QComboBox *m_settingsTrackpadSideCombo = nullptr;
    QComboBox *m_settingsStickCombo = nullptr;
    QComboBox *m_settingsDpadCombo = nullptr;
    QComboBox *m_settingsPageDpadCombo = nullptr;
    duoshared::TouchSlider *m_settingsSpeedSlider = nullptr;
    QLabel *m_settingsSpeedLabel = nullptr;
    duoshared::TouchSlider *m_settingsAccelSlider = nullptr;
    QLabel *m_settingsAccelLabel = nullptr;
    QPushButton *m_settingsTpAccelDecBtn = nullptr;
    duoshared::TouchSlider *m_settingsTpAccelSlider = nullptr;
    QPushButton *m_settingsTpAccelIncBtn = nullptr;
    QLabel *m_settingsTpAccelLabel = nullptr;
    DuoToggleCheckBox *m_mirrorTopChk = nullptr;

    // Settings 5: Backup & Sync
    DuoToggleCheckBox *m_allowSslChk = nullptr;
    QPushButton *m_exportBackupBtn = nullptr;
    QPushButton *m_importBackupBtn = nullptr;
    QPushButton *m_clearCacheBtn = nullptr;
    QPushButton *m_signOutBtn = nullptr;
    QLabel *m_backupStatusLabel = nullptr;
    QLabel *m_settingsAcctLabel = nullptr;

    // Settings 6: About
    QLabel *m_aboutScreenLabel = nullptr;
    QString m_screenSummary;

    // =========================================================================
    // Unified Data State
    // =========================================================================
    QHash<QString, MangaHealthRecord> m_mangaHealthMap;
    QHash<QString, SeriesUserMeta> m_seriesMetaMap;
    QHash<QString, QPixmap> m_coverCache;

    // Active Library Series State
    QVector<KavitaLibrary> m_kavitaShelves;
    QString m_kavitaShelfMode = QStringLiteral("on_deck"); // on_deck | all | lib:<id> | search
    QStringList m_opdsHistory;
    QString m_currentOpdsUrl;
    QString m_pendingOpdsUrl;
    QVector<KavitaSeries> m_allLibrarySeries;
    QVector<KavitaSeries> m_filteredLibrarySeries;
    int m_libFilterMode = 0; // 0=All, 1=Unread, 2=Offline, 3=History, 4=Favs
    QString m_libTagFilter;
    bool m_libSortRecent = false;
    int m_selectedLibraryRow = -1;

    // Active Detail & Chapters State
    KavitaSeries m_detailSeries;
    bool m_hasDetailSeries = false;
    int m_detailReturnTab = TabLibrary;
    QVector<KavitaChapter> m_detailChapters;
    QVector<int> m_filteredChapterIndices;
    int m_chFilterMode = 0; // 0=All, 1=Unread, 2=Offline
    bool m_chSortNewest = false;
    int m_selectedDetailChapterIdx = -1; // index into m_detailChapters

    // Active Reader Chapter List (decoupled from browsing!)
    KavitaSeries m_readingSeries;
    QVector<KavitaChapter> m_readingChapters;
    int m_readingChapterRow = -1;
    bool m_readingExternal = false;
    int m_pendingExternalOpenRow = -1;
    int m_pendingExternalStartPage = -1;
    QString m_pendingExternalAction; // "open" | "download" | "download_all" | "prefetch"
    QVector<int> m_pendingExtDownloadRows;

    // Offline Archive
    QVector<KavitaChapter> m_offlineChapters;

    // Extension / Discover State (Mangayomi JS + Suwayomi)
    QString m_activeExtLibId;
    MangaLibraryType m_activeExtType = MangaLibraryType::MangayomiJs;
    QStringList m_suwayomiRepos;
    QVector<MangaExtensionMeta> m_extCatalog;
    QVector<MangaExtensionMeta> m_filteredExtCatalog;
    bool m_srcSortAlpha = true;
    QVector<MangaSourceMeta> m_extSources;
    QString m_discoverSourceId; // empty = All Sources
    bool m_discoverLatest = false;
    QString m_discoverQuery;
    int m_discoverPage = 1;
    bool m_discoverHasNext = false;
    bool m_discoverLoadingMore = false;
    int m_discoverPendingFanout = 0;
    QVector<KavitaSeries> m_discoverMangas;
    QSet<QString> m_discoverSeenKeys;
    int m_selectedDiscoverRow = -1;

    // Readability Probe State (persistent manga_health.json)
    bool m_discoverProbing = false;
    bool m_probeSingleMode = false;
    QVector<KavitaSeries> m_suwayomiProbeQueue;
    int m_suwayomiProbeDone = 0;
    int m_suwayomiProbeTotal = 0;
    int m_suwayomiProbeBroken = 0;

    // 1-Tap Cross-Source Migration State
    bool m_migrateSearching = false;
    bool m_migrateAwaitingDetail = false;
    bool m_migrateSuppressDialog = false;
    bool m_migrateReturnToReader = false;
    int m_migratePendingSuwayomi = 0;
    KavitaSeries m_migrateSourceSeries;
    double m_migrateTargetChapterNum = -1.0;
    int m_migrateTargetPageRead = 0;
    QVector<KavitaSeries> m_migrateCandidates;
    KavitaSeries m_migrateChosenTarget;

    // Stage Browser Ownership tracking
    enum class StageBrowserContext {
        None,
        Library,
        Chapters,
        Downloads,
        Discover,
        Sources,
    };
    StageBrowserContext m_stageContext = StageBrowserContext::None;

    // Unified Gamepad & Key Scroll Input State
    QTimer *m_telemetryTimer = nullptr;
    QElapsedTimer m_horizRepeatClock;
    int m_dpadHeldY = 0;
    int m_keyScrollY = 0;
    bool m_syncingUi = false;

    // UI Builders
    void buildUi();
    QWidget *createLoginPage();
    QWidget *createMainPage();
    QWidget *createReaderTab();
    QWidget *createLibraryTab();
    QWidget *createDiscoverTab();
    QWidget *createSettingsTab();
    QWidget *createSourcesSettingsPage(QWidget *parent);
    QWidget *createLibrariesSettingsPage(QWidget *parent);
    QWidget *createTagsSettingsPage(QWidget *parent);
    QWidget *createReadingSettingsPage(QWidget *parent);
    QWidget *createControlsSettingsPage(QWidget *parent);
    QWidget *createBackupSettingsPage(QWidget *parent);
    QWidget *createAboutSettingsPage(QWidget *parent);

    // Navigation & Dual-Screen Stage Sync
    void switchTab(int tabIdx);
    void switchLibrarySubView(int subIdx);
    void openSettingsCategory(int catIdx);
    void openReaderSubsection(int viewPage);
    void openReaderTools(int toolTab);
    void updateReaderTabVisibility();
    void updateDualScreenListVisibility();
    void syncStageBrowser();
    void onStageBrowserRowSelected(int row);
    void onStageBrowserRowActivated(int row);
    void onStageBrowserContextMenu(int row, const QPoint &globalPos);

    // Library Management & Helpers
    QString currentExtensionLibraryId() const;
    MangaLibraryType currentExtensionLibraryType() const;
    QString activeLibraryIdSafe() const;
    void rebuildLibrarySwitcherBar();
    void refreshLibraryManagerList();
    void populateLibraryEditForm(const QString &libId);
    void enterNewLibraryMode();
    void upsertKavitaLibraryProfile();
    void updateActiveLibraryHeaderLabel();
    void loadActiveLibraryContents();
    void fetchKavitaHome();
    void navigateOpds(const QString &url, bool pushHistory);
    void refreshLocalCbzLibrary();
    void refreshJsSavedLibrary();
    void refreshJsInstalledSources();
    void applySeriesMetaToList(QVector<KavitaSeries> &list) const;
    void persistSeriesUserMeta(const KavitaSeries &s);
    void applyLibraryFilterAndSort();
    void updateLibraryShowcaseCard(int row);

    // Detail & Chapters
    void openSeriesDetail(const KavitaSeries &series, int returnTab);
    void applyChaptersFilterAndSort();
    void updateDetailCardUi();
    void openDetailChapterAt(int detailChIdx, int startPage = -1);
    void openReadingChapterAt(int readingRow, int startPage = -1);
    void requestExternalChapterPages(const KavitaChapter &ch, int readingRow, const QString &action, int startPage);
    void queueDownloadAllForDetail();
    void queueDownloadChapter(const KavitaChapter &ch);
    void refreshDownloadQueueUi();
    void showSeriesContextMenu(const KavitaSeries &series, bool isDiscover, const QPoint &globalPos);
    void showChapterContextMenu(int detailChIdx, const QPoint &globalPos);
    bool confirmRemoveWithOfflineCheck(const QString &seriesTitle, bool &deleteOfflineOut);
    void addOrRemoveLibrarySeries(KavitaSeries series, bool targetInLibrary);

    // Discover & Readability Health
    bool isSeriesInLibrary(const KavitaSeries &series) const;
    void rebuildDiscoverSourceButtons();
    void selectDiscoverSource(const QString &sourceId, bool reloadFeed);
    void loadDiscoverFeed(int page, bool append = false);
    void maybeLoadMoreDiscover();
    void updateDiscoverPreviewCard(int row);
    void syncDiscoverLibraryBadges();
    void startDiscoverReadabilityCheck(const QVector<KavitaSeries> &targets, bool forceRecheck);
    void stopDiscoverReadabilityCheck();
    void pumpSuwayomiReadabilityProbe();
    void applyHealthResultToUi(const QString &canonicalKey, const QString &legacyKey, bool broken, const QString &reason);

    // Sources & Repos
    void refreshSourcesRepoCombo();
    void triggerSourcesAddRepo();
    void applySourcesCatalogFilter();
    void updateSelectedSourceCard(int filteredRow);
    void activateSourceCatalogRow(int filteredRow);

    // Tags
    void refreshTagsUi();

    // Reader Controls, Trackpad, Loupe & Migration
    void applyTrackpadHandedness();
    void setTrackpadAccelValue(int val, bool persist);
    void syncReaderControlState();
    void updateReaderMetricsUi();
    void refreshReaderChaptersList();
    void syncLoupeWidget();
    void setDeckSleep(bool asleep);
    void resetReaderIdleTimer();
    void syncSmoothScrollInputsToStage();
    void triggerCrossSourceMigration(const KavitaSeries &sourceSeries, bool fromReader = false);
    void presentMigrationCandidatesDialog();
    void applyMigrationToTarget(const KavitaSeries &target);
    void finalizeMigrationWithChapters(const KavitaSeries &series, QVector<KavitaChapter> chapters);

    // Theme, Config, Telemetry & Misc
    void setLoading(bool loading);
    void setThemeMode(duoshared::ThemeMode mode, bool persist = true);
    void scheduleConfigSave(bool immediateAsync = false);
    void saveConfigImmediate();
    void updateTelemetry();
    void handleAuthErrorInline(const QString &err);
    void syncOskMirror();
    void showTagPickerDialog(KavitaSeries &series);
    QMap<QString, QString> coverHeadersForSeries(const KavitaSeries &s) const;
};

} // namespace duomanga
