#pragma once

#include "calibre_models.h"
#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "entity_memory.h"
#include "epub_reader.h"
#include "smooth_reader_canvas.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QTextCursor>
#include <QVector>
#include <QWidget>

#include <memory>

class QCheckBox;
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
class DuoInlineTrackpadWidget;
class DuoGamepad;
class DuoHeaderBar;
class DuoOskDeckPlaceholder;
class DuoOskDockHost;
class DuoOskWatcher;
class DuoScrubOverlay;
class DuoStageGestureFilter;
} // namespace duoshared

namespace duoread {

class CalibreClient;
class FtsSearchWorker;
class LnReaderEngine;

struct LoadedChapterSpan {
    int chapterIdx = 0;
    QTextCursor startAnchor;
    QTextCursor endAnchor;
};

struct StageListEntry {
    QString title;
    QString subtitle;
    QString coverKey;
    QString coverUrl;
    bool broken = false;
    QString brokenReason;
    int offlineCount = 0;
    int totalChapters = 0;
    bool inLibrary = false;
};

enum class StageScrollIndexMode {
    Off = 0,
    Alpha = 1,
    FuzzyChapter = 2,
};

enum class BrowserViewMode {
    List = 0,
    Compact = 1,
    Cards = 2,
};

class ReadStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoReadSelfTest;
public:
    explicit ReadStageWindow(CalibreClient *client, QWidget *parent = nullptr);

    void applyAppTheme(duoshared::ThemeMode mode);
    void showBookIdle(const CalibreBook &book);
    void showLnNovelIdle(const LnNovel &novel);
    void showLibraryBrowser(const QString &kicker,
                            const QString &title,
                            const QVector<StageListEntry> &entries,
                            int selectedRow,
                            StageScrollIndexMode scrollIndexMode = StageScrollIndexMode::Alpha,
                            bool showCovers = true,
                            bool checkArchivedCovers = true);
    void appendLibraryBrowserEntries(const QString &title,
                                     const QVector<StageListEntry> &entries,
                                     bool checkArchivedCovers = false);
    void setBrowserTitle(const QString &title);
    void setBrowserViewMode(const QString &mode);
    QString browserViewMode() const;
    void showActiveReaderIfOpen();
    void setBrowserSelectedRow(int row);
    void updateBrowserItemText(int row, const QString &text);
    void updateBrowserItemBroken(int row, bool broken, const QString &reason);
    void updateBrowserItemOffline(int row, int offlineCount, int totalChapters);
    void updateBrowserItemInLibrary(int row, bool inLibrary);

    void openDocument(const CalibreBook &book, const EpubDocument &doc, int chapterIdx, double scrollRatio);
    void openLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio);
    void provideChapterHtml(const QString &bookKey, int chapterIdx, const QString &html, bool isPrefetch);
    void showChapterError(const QString &bookKey, int chapterIdx, const QString &errorMessage);
    void retryCurrentChapter();
    void closeDocument();

    void goToChapter(int chapterIdx, double scrollRatio = 0.0);
    void stepChapter(int delta);
    void stepPage(int delta);
    void scrollVertical(int deltaPixels);
    void scrollVerticalF(double deltaPixels);
    void applyScrollFling(double velPxPerSec);
    double currentScrollRatio() const;
    int currentChapterIndex() const { return m_chapterIdx; }
    int chapterCount() const { return m_doc.chapters.size(); }
    int currentPageIndex() const;
    int pageCount() const;
    bool hasOpenDocument() const { return m_doc.valid && !m_doc.chapters.isEmpty(); }
    QString currentChapterTitle() const;
    QString chapterTitleAt(int chapterIdx) const;
    QString currentChapterHtml() const;
    QString chapterHtmlAt(int chapterIdx) const;
    QVector<QPair<int, QString>> allAvailableChaptersHtml() const;
    QVector<int> loadedChapterIndices() const;
    void showChapterScrub(int chapterIdx);
    void hideChapterScrub();

    void setReaderAppearance(ReaderTheme theme, int fontSizePx, int lineHeightPct);
    void setReaderStyle(const ReaderStyleOptions &style);
    void prepareReaderSettings(const ReaderStyleOptions &style, bool continuousScroll, bool paginatedMode);
    void setContinuousScrollEnabled(bool enabled);
    bool isContinuousScrollEnabled() const { return m_continuousScroll; }
    void setPaginatedMode(bool enabled);
    bool isPaginatedMode() const { return m_paginatedMode; }
    void showBrightnessFeedback(int percent);

    // Unified 60 fps GPU smooth scroll & teleprompter controls
    void setScrollConfig(int speed, int accel);
    void setDpadScrollDirection(int dirY);
    void setStickScrollAxisY(double axisY);
    void setAutoScrollEnabled(bool enabled);
    bool isAutoScrollEnabled() const;
    void setAutoScrollSpeed(int speed);
    void forwardWheelEvent(QWheelEvent *event);
    void stopScrollMotion();
    ScrollPerfStats scrollPerfStats() const;
    void resetScrollPerfStats();

    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;

public Q_SLOTS:
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void readingPositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio);
    void scrollProgressUpdated(int chapterIdx, double scrollRatio);
    void autoScrollChanged(bool running);
    void chapterContentRequested(const QString &bookKey, int chapterIdx, bool isPrefetch);
    void browserRowSelected(int row);
    void browserRowActivated(int row);
    void browserRowContextMenuRequested(int row, const QPoint &globalPos);
    void browserNearBottom();
    void browserViewModeChanged(const QString &mode);
    void topBrightnessChanged(int percent);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    CalibreClient *m_client = nullptr;
    QStackedWidget *m_stack = nullptr;
    int m_preMirrorPage = 0;

    // Page 0: Showcase / Idle
    QLabel *m_idleKickerLabel = nullptr;
    QLabel *m_idleCoverLabel = nullptr;
    QLabel *m_idleTitleLabel = nullptr;
    QLabel *m_idleAuthorLabel = nullptr;
    QLabel *m_idleMetaLabel = nullptr;
    QLabel *m_idleSummaryLabel = nullptr;
    QString m_expectedCoverKey;

    // Page 1: Full-Bleed Pure-Text 60fps GPU Reader Canvas (zero HUD chrome on top screen!)
    SmoothReaderCanvas *m_readerCanvas = nullptr;
    QTimer *m_scrollEmitTimer = nullptr;
    QTimer *m_saveProgressTimer = nullptr;
    QTimer *m_continuousBufferTimer = nullptr;
    duoshared::DuoStageGestureFilter *m_brightnessGesture = nullptr;
    duoshared::DuoScrubOverlay *m_scrubOverlay = nullptr;

    // Page 2: Interactive Top-Screen OSK Dock Host
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;

    // Page 3: Full-Height Dual-Screen Library, Discover, Chapters & Sources Stage (DSI-1 1200x675)
    QLabel *m_browserKickerLabel = nullptr;
    QLabel *m_browserTitleLabel = nullptr;
    QLabel *m_browserHintLabel = nullptr;
    QWidget *m_browserViewToggleWrap = nullptr;
    QPushButton *m_viewCardsBtn = nullptr;
    QPushButton *m_viewListBtn = nullptr;
    QPushButton *m_viewCompactBtn = nullptr;
    QListWidget *m_browserList = nullptr;
    duoshared::DuoAlphabetOverlay *m_browserOverlay = nullptr;
    QVector<StageListEntry> m_browserEntries;
    QVector<QString> m_browserCoverKeys;
    QHash<QString, QVector<int>> m_browserCoverRows;
    QHash<QString, QPixmap> m_stageCoverCache;
    StageScrollIndexMode m_browserScrollIndexMode = StageScrollIndexMode::Alpha;
    BrowserViewMode m_browserViewMode = BrowserViewMode::List;
    bool m_browserShowCovers = true;
    bool m_suppressBrowserRowSignal = false;
    QTimer *m_browserLongPressTimer = nullptr;
    QPoint m_browserPressPos;
    QPoint m_browserPressGlobalPos;
    int m_browserPressRow = -1;
    bool m_browserLongPressTriggered = false;
    qint64 m_lastContextMenuMs = 0;

    QSize activeBrowserCoverSize() const;
    void applyBrowserViewModeUi();
    void rebuildBrowserItemsFromEntries(int selectedRow, bool checkArchivedCovers);
    QListWidgetItem *createBrowserListItem(const StageListEntry &e, bool checkArchivedCovers);

    CalibreBook m_book;
    EpubDocument m_doc;
    int m_chapterIdx = 0;
    double m_pendingScrollRatio = 0.0;
    ReaderTheme m_readerTheme = ReaderTheme::AntiGhost;
    int m_fontSizePx = 22;
    int m_lineHeightPct = 155;
    QString m_readerFontFamily = QStringLiteral("serif");
    int m_readerMarginPx = 56;
    QString m_readerTextAlign = QStringLiteral("left");
    int m_readerParagraphSpacing = 65;
    bool m_continuousScroll = true;
    bool m_paginatedMode = false;
    bool m_suppressScrollTracking = false;

    ReaderStyleOptions currentReaderStyle() const;

    // Continuous multi-chapter sliding window state
    QVector<LoadedChapterSpan> m_loadedSpans;
    QSet<int> m_requestedChapters;

    void buildUi();
    void renderCurrentChapter();
    void applyPendingScroll();
    bool hydrateChapterFromLocalCache(int chapterIdx);
    void ensureChapterSanitized(int chapterIdx);

    // Continuous scroll engine helpers
    QString buildLoadedWindowHtml() const;
    void onCanvasScrolled();
    void ensureContinuousBuffer();
    bool isChapterLoadedInWindow(int chapterIdx) const;
    bool hasChapterHtml(int chapterIdx) const;
    bool appendChapterToWindow(int chapterIdx);
    bool prependChapterToWindow(int chapterIdx);
    void trimDistantChapters();
    QPair<double, double> chapterVerticalBounds(int chapterIdx) const;
    int chapterAtDocumentY(double docY) const;
};

class ReadDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoReadSelfTest;
    friend class FtsSearchWorker;
public:
    explicit ReadDeckWindow(CalibreClient *client, ReadStageWindow *stage, QWidget *parent = nullptr);
    ~ReadDeckWindow() override;

    void handleStickSample(float lx, float ly, float rx, float ry);
    void handleDpadState(int dx, int dy);
    void openLocalEpubPath(const QString &path, const QString &title = {}, bool standalone = true);

    // Programmatic library & tag helpers (also used by selftest)
    QString addLibraryProfile(const LibraryProfile &profile, bool activate = true);
    bool removeLibraryProfile(const QString &libraryId);
    void selectLibraryProfile(const QString &libraryId);
    bool addCustomTag(const QString &tagName);
    bool removeCustomTag(const QString &tagName);
    void toggleLnNovelTag(const LnNovel &novel, const QString &tagName);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onProbeClicked();
    void onServerProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void onSignInClicked();
    void onAuthenticated(bool ok, const QString &username, const QString &message);
    void onFeedLoaded(const QString &feedTitle, bool ok, const QVector<duoread::CalibreBook> &books, const QString &nextPageUrl, const QString &error);
    void onBookDownloadFinished(const duoread::CalibreBook &book, bool openAfterDownload, bool ok, const QString &error);
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);
    void onReadStatusSynced(const QString &bookKey, bool isRead, bool ok, const QString &message);
    void onEpubUploadFinished(const QString &itemKey,
                              const QString &targetLibraryId,
                              const QString &targetLibraryName,
                              const QString &uploadedBookId,
                              bool ok,
                              const QString &message);
    void onStagePositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio);
    void onStageChapterContentRequested(const QString &bookKey, int chapterIdx, bool isPrefetch);

    // LNReader Engine Slots
    void onLnRepositoryLoaded(const QString &libraryId, const QString &repoUrl, bool ok,
                              const QVector<duoread::LnPluginMeta> &plugins, const QString &error);
    void onLnPluginInstalled(const QString &libraryId, bool ok, const duoread::LnPluginMeta &plugin, const QString &error);
    void onLnPluginUninstalled(const QString &libraryId, const QString &pluginId);
    void onLnNovelsListed(const QString &libraryId, const QString &pluginId, const QString &mode, int pageNo,
                          bool ok, const QVector<duoread::LnNovel> &novels, const QString &error);
    void onLnGlobalBrowseChunk(const QString &libraryId, const QString &pluginId, const QString &pluginName,
                               int pageNo, bool showLatest, const QVector<duoread::LnNovel> &novels);
    void onLnGlobalBrowseFinished(const QString &libraryId, int pageNo, bool showLatest,
                                  int totalNovels, int okSources, int failedSources);
    void onLnGlobalSearchChunk(const QString &libraryId, const QString &pluginId, const QString &pluginName,
                               const QVector<duoread::LnNovel> &novels);
    void onLnGlobalSearchFinished(const QString &libraryId, int totalMatches);
    void onLnNovelDetailsLoaded(const QString &libraryId, const QString &pluginId, bool ok,
                                const duoread::LnNovel &novel, const QString &error);
    void onLnChapterContentLoaded(const QString &novelKey, int chapterIndex, const QString &chapterPath,
                                  const QString &requestTag, bool ok, const QString &html, const QString &error);
    void onLnChapterPrefetched(const QString &novelKey, int chapterIndex, const QString &chapterPath,
                               bool ok, const QString &html);
    void onLnNovelDownloadProgress(const QString &novelKey, int doneCount, int totalCount,
                                   int skippedCached, int failedCount, int retriesUsed,
                                   int activeWorkers, bool throttled, const QString &statusNote);
    void onLnNovelDownloadFinished(const QString &novelKey, int okCount, int totalCount,
                                   int failedCount, bool cancelled, bool paused,
                                   const QString &pauseReason,
                                   const QVector<duoread::LnChapterItem> &failedChapters);
    void onLnNovelHealthProbed(const QString &novelKey, bool broken, const QString &reason);
    void onLnNovelHealthProbeProgress(int doneCount, int totalCount, int brokenCount);
    void onLnNovelHealthProbeFinished(int checkedCount, int brokenCount, bool cancelled);
    void onLnMigrationCandidatesLoaded(const QString &libraryId,
                                       const QString &titleQuery,
                                       const QVector<duoread::LnNovel> &candidates);

private:
    enum MainTab {
        TabReader = 0,
        TabLibrary = 1,
        TabDiscover = 2,
        TabSettings = 3,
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

    CalibreClient *m_client = nullptr;
    LnReaderEngine *m_lnEngine = nullptr;
    ReadStageWindow *m_stage = nullptr;
    CalibreConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr;
    QVBoxLayout *m_outerLayout = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;
    QStackedWidget *m_loginStepStack = nullptr;
    QStackedWidget *m_tabStack = nullptr;
    duoshared::DuoHeaderBar *m_headerBar = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;
    duoshared::DuoDarkTrackpad *m_darkTrackpad = nullptr;
    QTimer *m_readerIdleTimer = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    QTimer *m_telemetryTimer = nullptr;
    QLineEdit *m_activeInput = nullptr;
    bool m_lastDualScreen = true;

    // Login Step 0 (Server ONLY) & Step 1 (Auth)
    QLineEdit *m_serverEdit = nullptr;
    QPushButton *m_probeBtn = nullptr;
    QPushButton *m_step0OskBtn = nullptr;
    QCheckBox *m_selfSignedCheck = nullptr;
    QLabel *m_probeStatusLabel = nullptr;

    QLabel *m_step1ServerLabel = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QPushButton *m_signInBtn = nullptr;
    QPushButton *m_step1OskBtn = nullptr;
    QLabel *m_loginErrorLabel = nullptr;

    // Tab 0: Ergonomic 2-Column Read Deck + Unified Reader Tools View
    // m_readerViewStack pages:
    //   0 = Default 2-Col Read Deck (Full-Height Metrics + Full-Height Visible Thumb Trackpad)
    //   1 = Dedicated Bookmarks Pane
    //   2 = Unified Reader Tools View (← Back + Aa Display | ⚙ Scroll | 🧠 Memory | 🔍 Search)
    enum ReaderViewPage {
        ReaderViewHome = 0,
        ReaderViewBookmarks = 1,
        ReaderViewTools = 2,
    };

    enum ReaderToolTab {
        ReaderToolDisplay = 0,
        ReaderToolScroll = 1,
        ReaderToolMemory = 2,
        ReaderToolSearch = 3,
    };

    QStackedWidget *m_readerViewStack = nullptr;
    QStackedWidget *m_readerToolsStack = nullptr;
    QLabel *m_readerBookTitle = nullptr;
    QLabel *m_readerChapterMeta = nullptr;
    QPushButton *m_readerToolsBtn = nullptr;
    QPushButton *m_readerToolsBackBtn = nullptr;
    QPushButton *m_readerSearchBtn = nullptr;
    QPushButton *m_bookmarksToggleBtn = nullptr;
    QPushButton *m_markReadBtn = nullptr;
    QPushButton *m_retryChapterBtn = nullptr;
    QPushButton *m_migrateChapterBtn = nullptr;
    QPushButton *m_dimBtn = nullptr;
    QPushButton *m_closeBookBtn = nullptr;
    QPushButton *m_readerSubDisplayBtn = nullptr;
    QPushButton *m_readerSubScrollBtn = nullptr;
    QPushButton *m_readerSubMemoryBtn = nullptr;
    QStackedWidget *m_readerSubStack = nullptr; // unused legacy alias (kept null-safe)

    // Default 2-Column Read Deck (Metrics & Quick Nav + Always-Visible Thumb Trackpad)
    QHBoxLayout *m_readDeckBodyLayout = nullptr;
    QFrame *m_metricsCard = nullptr;
    QFrame *m_trackpadCard = nullptr;
    QLabel *m_metricsPosLabel = nullptr;
    QProgressBar *m_metricsProgressBar = nullptr;
    QLabel *m_metricsProgressSubLabel = nullptr;
    QLabel *m_metricsReadTimeLabel = nullptr;
    QLabel *m_metricsSessionLabel = nullptr;
    QPushButton *m_prevChapterBtn = nullptr;
    QPushButton *m_nextChapterBtn = nullptr;
    QPushButton *m_trackpadSwapBtn = nullptr;
    duoshared::DuoInlineTrackpadWidget *m_inlineTrackpad = nullptr;

    QPushButton *m_displayModeScrollBtn = nullptr;
    QPushButton *m_displayModePageBtn = nullptr;

    // Live Reading Session Timer & Cached Chapter Word Count
    QElapsedTimer m_readingSessionTimer;
    QTimer *m_sessionTickTimer = nullptr;
    QString m_cachedWordsKey;
    int m_cachedChapterWords = 0;

    // Reader Sub 2: Deterministic C++ Entity Memory, Quick Notes & Illustration Pinboard on DP-1
    QPushButton *m_memEntitiesTabBtn = nullptr;
    QPushButton *m_memArtTabBtn = nullptr;
    QPushButton *m_memNotesTabBtn = nullptr;
    QPushButton *m_memScanBtn = nullptr;
    QStackedWidget *m_memInnerStack = nullptr; // 0 = Entities, 1 = Art Pinboard, 2 = Pinned Notes
    QLineEdit *m_memFilterEdit = nullptr;
    QPushButton *m_memPinEntityBtn = nullptr;
    QPushButton *m_memJumpEntityBtn = nullptr;
    QListWidget *m_memEntitiesList = nullptr;
    QPushButton *m_artPrevBtn = nullptr;
    QLabel *m_artMetaLabel = nullptr;
    QPushButton *m_artNextBtn = nullptr;
    QScrollArea *m_artScrollArea = nullptr;
    QLabel *m_artImageLabel = nullptr;
    QLineEdit *m_quickNoteEdit = nullptr;
    QPushButton *m_addQuickNoteBtn = nullptr;
    QPushButton *m_delQuickNoteBtn = nullptr;
    QListWidget *m_quickNotesList = nullptr;

    // Reader Sub 0: Aa Display (Top Screen Brightness + Kindle Typography)
    duoshared::TouchSlider *m_topBrightnessSlider = nullptr;
    QLabel *m_topBrightnessLabel = nullptr;
    QPushButton *m_themeAntiGhostBtn = nullptr;
    QPushButton *m_themeAmoledBtn = nullptr;
    QPushButton *m_themeMidnightBtn = nullptr;
    QPushButton *m_themeSepiaBtn = nullptr;
    QPushButton *m_themePaperBtn = nullptr;
    QPushButton *m_fontSerifBtn = nullptr;
    QPushButton *m_fontSansBtn = nullptr;
    QPushButton *m_fontMonoBtn = nullptr;
    QPushButton *m_marginNarrowBtn = nullptr;
    QPushButton *m_marginMedBtn = nullptr;
    QPushButton *m_marginWideBtn = nullptr;
    QPushButton *m_alignToggleBtn = nullptr;
    QPushButton *m_fontDecBtn = nullptr;
    QPushButton *m_fontIncBtn = nullptr;
    duoshared::TouchSlider *m_readerFontSlider = nullptr;
    QLabel *m_readerFontLabel = nullptr;
    QPushButton *m_lineDecBtn = nullptr;
    QPushButton *m_lineIncBtn = nullptr;
    duoshared::TouchSlider *m_readerLineSlider = nullptr;
    QLabel *m_readerLineLabel = nullptr;
    QTimer *m_typographyApplyTimer = nullptr;
    QTimer *m_configSaveTimer = nullptr;
    QTimer *m_lnNovelSaveTimer = nullptr;
    LnNovel m_pendingLnNovelSave;
    bool m_hasPendingLnNovelSave = false;

    // Reader Sub 1: Reading Mode (Continuous Scroll vs Page-by-Page) & Scroll Controls
    QPushButton *m_viewModeScrollBtn = nullptr;
    QPushButton *m_viewModePageBtn = nullptr;
    QWidget *m_scrollControlsGroup = nullptr;
    QWidget *m_pageControlsGroup = nullptr;
    QPushButton *m_readerPrevPageBtn = nullptr;
    QLabel *m_pageCounterLabel = nullptr;
    QPushButton *m_readerNextPageBtn = nullptr;
    QComboBox *m_readerPageDpadCombo = nullptr;
    QLabel *m_readerScrollHintLabel = nullptr;
    QPushButton *m_autoScrollToggleBtn = nullptr;
    duoshared::TouchSlider *m_autoScrollSpeedSlider = nullptr;
    QLabel *m_autoScrollSpeedLabel = nullptr;
    duoshared::TouchSlider *m_readerScrollSpeedSlider = nullptr;
    QLabel *m_readerScrollSpeedLabel = nullptr;
    duoshared::TouchSlider *m_readerAccelSlider = nullptr;
    QLabel *m_readerAccelLabel = nullptr;
    QPushButton *m_trackpadAccelDecBtn = nullptr;
    duoshared::TouchSlider *m_readerTrackpadAccelSlider = nullptr;
    QPushButton *m_trackpadAccelIncBtn = nullptr;
    QLabel *m_readerTrackpadAccelLabel = nullptr;

    // Dedicated Per-Book Bookmarks Pane (m_readerViewStack page 1)
    QPushButton *m_bookmarksBackBtn = nullptr;
    QLabel *m_bookmarksTitleLabel = nullptr;
    QPushButton *m_addBookmarkBtn = nullptr;
    QPushButton *m_removeBookmarkBtn = nullptr;
    QListWidget *m_bookmarksList = nullptr;

    // Dedicated Instant FTS5 "Search Inside Novel" Tool Tab (m_readerToolsStack page 3)
    QLineEdit *m_novelSearchEdit = nullptr;
    QPushButton *m_novelSearchGoBtn = nullptr;
    QLabel *m_novelSearchStatsLabel = nullptr;
    QListWidget *m_novelSearchResultsList = nullptr;
    QVector<int> m_novelSearchChapterIndices;
    QTimer *m_novelSearchDebounceTimer = nullptr;
    QTimer *m_novelSearchBusyTimer = nullptr;
    bool m_novelSearchPendingImmediate = false;
    bool m_ftsSearchPending = false;
    bool m_ftsIndexingInProgress = false;
    QString m_ftsIndexingBookKey;
    QString m_pendingFtsQuery;
    QString m_verifiedEpubFtsKey;
    int m_verifiedEpubFtsCount = 0;
    QString m_verifiedLnFtsKey;
    int m_verifiedLnFtsCount = 0;
    QString m_ftsPathToIdxBookKey;
    int m_ftsPathToIdxCount = 0;
    QHash<QString, int> m_ftsPathToIdxCache;
    std::unique_ptr<FtsSearchWorker> m_ftsWorker;

    // Offline cache action moved cleanly into Settings -> Reading
    QPushButton *m_offlineBtn = nullptr;

    // Tab 1: Library Deck (Compact switcher hidden when <=1 library + Stacked Modes: 0=Calibre, 1=LNReader, 2=Local EPUBs)
    QWidget *m_libraryBarWrap = nullptr;
    QHBoxLayout *m_libraryBarLay = nullptr;
    QVector<QPushButton *> m_libraryTabButtons;
    QStackedWidget *m_libraryModeStack = nullptr;

    // Library Mode 0: Calibre-Web OPDS
    QPushButton *m_catAllBtn = nullptr;
    QPushButton *m_catNewBtn = nullptr;
    QPushButton *m_catOfflineBtn = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchOskBtn = nullptr;
    QPushButton *m_searchBtn = nullptr;
    QPushButton *m_opdsBackBtn = nullptr;
    QPushButton *m_nextPageBtn = nullptr;
    QListWidget *m_booksList = nullptr;
    QFrame *m_calibrePreviewCard = nullptr;
    QLabel *m_calibrePreviewCover = nullptr;
    QLabel *m_calibrePreviewTitle = nullptr;
    QLabel *m_calibrePreviewMeta = nullptr;
    QLabel *m_bookSummaryLabel = nullptr;
    QPushButton *m_openSelectedBtn = nullptr;
    QPushButton *m_downloadSelectedBtn = nullptr;

    // Library Mode 1: LNReader Library (Sub 0 = My Novels Control Deck, Sub 1 = Novel Detail & Chapters Control Deck)
    QStackedWidget *m_lnSubStack = nullptr;

    // LN Sub 0: My Novels Control Deck (no duplicate list in dual-screen!)
    QPushButton *m_lnFilterAllBtn = nullptr;
    QPushButton *m_lnFilterFavBtn = nullptr;
    QPushButton *m_lnFilterUnreadBtn = nullptr;
    QPushButton *m_lnFilterCachedBtn = nullptr;
    QPushButton *m_lnFilterHistoryBtn = nullptr;
    QComboBox *m_lnTagFilterCombo = nullptr;
    QPushButton *m_lnSavedSortBtn = nullptr;
    QFrame *m_lnSavedPreviewCard = nullptr;
    QLabel *m_lnSavedPreviewCover = nullptr;
    QLabel *m_lnSavedPreviewOfflinePill = nullptr;
    QLabel *m_lnSavedPreviewTitle = nullptr;
    QLabel *m_lnSavedPreviewMeta = nullptr;
    QLabel *m_lnSavedPreviewSummary = nullptr;
    QProgressBar *m_lnSavedPreviewDlBar = nullptr;
    QPushButton *m_lnSavedDownloadBtn = nullptr;
    QListWidget *m_lnSavedList = nullptr;
    QLabel *m_lnSavedStatusLabel = nullptr;
    QPushButton *m_lnCancelDownloadBtn = nullptr;
    QPushButton *m_lnDownloadsBtn = nullptr;
    QPushButton *m_lnRefreshAllBtn = nullptr;
    QPushButton *m_lnRemoveSavedBtn = nullptr;
    QPushButton *m_lnOpenChaptersBtn = nullptr;
    QPushButton *m_lnOpenSavedBtn = nullptr;

    // LN Sub 2: Active Downloads Queue & History Manager (inside 800x520!)
    QPushButton *m_dlBackBtn = nullptr;
    QPushButton *m_dlSpeedSafeBtn = nullptr;
    QPushButton *m_dlSpeedSmartBtn = nullptr;
    QPushButton *m_dlSpeedFastBtn = nullptr;
    QLabel *m_dlActiveTitleLabel = nullptr;
    QLabel *m_dlActiveMetaLabel = nullptr;
    QProgressBar *m_dlActiveBar = nullptr;
    QPushButton *m_dlPauseResumeBtn = nullptr;
    QPushButton *m_dlRetryFailedBtn = nullptr;
    QPushButton *m_dlCancelActiveBtn = nullptr;
    QPushButton *m_dlClearDoneBtn = nullptr;
    QListWidget *m_dlQueueList = nullptr;
    QLabel *m_dlSummaryLabel = nullptr;

    // LN Sub 1: Novel Detail & Chapters Control Deck (no duplicate chapter list in dual-screen!)
    QPushButton *m_lnDetailBackBtn = nullptr;
    QLabel *m_lnDetailTitleLabel = nullptr;
    QFrame *m_lnDetailCard = nullptr;
    QLabel *m_lnDetailCoverLabel = nullptr;
    QLabel *m_lnDetailMetaLabel = nullptr;
    QLabel *m_lnDetailSummaryLabel = nullptr;
    QProgressBar *m_lnDetailDlBar = nullptr;
    QPushButton *m_lnChFilterAllBtn = nullptr;
    QPushButton *m_lnChFilterUnreadBtn = nullptr;
    QPushButton *m_lnChFilterCachedBtn = nullptr;
    QPushButton *m_lnChSortBtn = nullptr;
    QPushButton *m_lnJumpUnreadBtn = nullptr;
    QPushButton *m_lnMigrateBtn = nullptr;
    QPushButton *m_lnToggleLibraryBtn = nullptr;
    QPushButton *m_lnDownloadChaptersBtn = nullptr;
    QPushButton *m_lnRefreshNovelBtn = nullptr;
    QListWidget *m_lnChaptersList = nullptr;
    QPushButton *m_lnReadChapterBtn = nullptr;

    // Library Mode 2: Local EPUBs
    QFrame *m_localPreviewCard = nullptr;
    QLabel *m_localPreviewTitle = nullptr;
    QLabel *m_localPreviewMeta = nullptr;
    QListWidget *m_localEpubsList = nullptr;
    QPushButton *m_localRefreshBtn = nullptr;
    QPushButton *m_localOpenBtn = nullptr;

    // Tab 2: Discover (Consolidated Global Browse + Global Search + Visible Source Grid!)
    QLineEdit *m_discoverSearchEdit = nullptr;
    QPushButton *m_discoverSearchBtn = nullptr;
    QPushButton *m_discoverClearBtn = nullptr;
    QPushButton *m_discoverPopularBtn = nullptr;
    QPushButton *m_discoverLatestBtn = nullptr;
    QPushButton *m_discoverCheckReadableBtn = nullptr;
    QPushButton *m_discoverPrevBtn = nullptr;
    QLabel *m_discoverPageLabel = nullptr;
    QPushButton *m_discoverNextBtn = nullptr;
    QPushButton *m_discoverManageSourcesBtn = nullptr;
    QScrollArea *m_discoverSourcesScroll = nullptr;
    QWidget *m_discoverSourcesWrap = nullptr;
    QGridLayout *m_discoverSourcesGrid = nullptr;
    QVector<QPushButton *> m_discoverSourceButtons;
    QFrame *m_discoverPreviewCard = nullptr;
    QLabel *m_discoverPreviewCover = nullptr;
    QLabel *m_discoverPreviewTitle = nullptr;
    QLabel *m_discoverPreviewLibPill = nullptr;
    QLabel *m_discoverPreviewMeta = nullptr;
    QLabel *m_discoverStatusLabel = nullptr;
    QListWidget *m_discoverList = nullptr;
    QPushButton *m_discoverOpenBtn = nullptr;

    // Tab 3: 2-Column Settings Hub (0=Sources & Repos, 1=Libraries, 2=Reading, 3=Controls, 4=Backup & Sync)
    QListWidget *m_settingsNavList = nullptr;
    QStackedWidget *m_settingsPagesStack = nullptr;

    // Settings Page 0: Sources & Repos (moved cleanly out of front deck!)
    QFrame *m_lnReposCard = nullptr;
    QPushButton *m_lnToggleReposBtn = nullptr;
    QLineEdit *m_lnRepoUrlEdit = nullptr;
    QPushButton *m_lnAddRepoBtn = nullptr;
    QComboBox *m_lnRepoCombo = nullptr;
    QPushButton *m_lnRefreshRepoBtn = nullptr;
    QPushButton *m_lnRemoveRepoBtn = nullptr;
    QLineEdit *m_lnPluginFilterEdit = nullptr;
    QComboBox *m_lnLangCombo = nullptr;
    QPushButton *m_lnSortBtn = nullptr;
    QListWidget *m_lnPluginsList = nullptr;
    QFrame *m_lnPluginDetailCard = nullptr;
    QLabel *m_lnPluginDetailTitle = nullptr;
    QLabel *m_lnPluginDetailMeta = nullptr;
    QPushButton *m_lnBrowseThisPluginBtn = nullptr;
    QLabel *m_lnPluginStatusLabel = nullptr;
    QPushButton *m_lnInstallPluginBtn = nullptr;
    QPushButton *m_lnUninstallPluginBtn = nullptr;

    // Settings Page 1: Multi-Library Manager (Edit selected OR create new!)
    QListWidget *m_libManagerList = nullptr;
    QPushButton *m_setActiveLibBtn = nullptr;
    QPushButton *m_newLibModeBtn = nullptr;
    QPushButton *m_deleteLibBtn = nullptr;
    QLabel *m_libManagerStatusLabel = nullptr;
    QLabel *m_libFormHeadingLabel = nullptr;
    QLineEdit *m_newLibNameEdit = nullptr;
    QComboBox *m_newLibTypeCombo = nullptr;
    QLineEdit *m_newLibUrlEdit = nullptr;
    QLineEdit *m_newLibUserEdit = nullptr;
    QLineEdit *m_newLibPassEdit = nullptr;
    QPushButton *m_testLibServerBtn = nullptr;
    QPushButton *m_saveLibChangesBtn = nullptr;
    QPushButton *m_addLibConfirmBtn = nullptr;
    QString m_editingLibraryId;

    // Settings Page 2: Custom Tags Manager
    QLineEdit *m_newTagEdit = nullptr;
    QPushButton *m_addTagBtn = nullptr;
    QListWidget *m_tagsManagerList = nullptr;
    QPushButton *m_deleteTagBtn = nullptr;
    QPushButton *m_resetTagsBtn = nullptr;
    QLabel *m_tagsStatusLabel = nullptr;

    // Settings Pages 2, 3, 4: Reading, Controls, Backup & Sync
    QComboBox *m_readingViewCombo = nullptr;
    QComboBox *m_stickCombo = nullptr;
    QComboBox *m_dpadModeCombo = nullptr;
    QComboBox *m_pageDpadModeCombo = nullptr;
    QCheckBox *m_continuousScrollCheck = nullptr;
    QCheckBox *m_autoDimDeckCheck = nullptr;
    duoshared::TouchSlider *m_scrollSpeedSlider = nullptr;
    QLabel *m_scrollSpeedLabel = nullptr;
    duoshared::TouchSlider *m_stickAccelSlider = nullptr;
    QLabel *m_stickAccelLabel = nullptr;
    QPushButton *m_settingsTrackpadAccelDecBtn = nullptr;
    duoshared::TouchSlider *m_settingsTrackpadAccelSlider = nullptr;
    QPushButton *m_settingsTrackpadAccelIncBtn = nullptr;
    QLabel *m_settingsTrackpadAccelLabel = nullptr;
    duoshared::TouchSlider *m_fontSizeSlider = nullptr;
    QLabel *m_fontSizeLabel = nullptr;
    duoshared::TouchSlider *m_lineHeightSlider = nullptr;
    QLabel *m_lineHeightLabel = nullptr;
    QComboBox *m_readerThemeCombo = nullptr;
    QComboBox *m_appThemeCombo = nullptr;
    QCheckBox *m_mirrorOskCheck = nullptr;
    QCheckBox *m_autoSyncCheck = nullptr;
    QCheckBox *m_autoExportEpubCheck = nullptr;
    QCheckBox *m_autoUploadCalibreCheck = nullptr;
    QComboBox *m_uploadCalibreCombo = nullptr;
    QCheckBox *m_settingsSslCheck = nullptr;
    QLabel *m_settingsStatusLabel = nullptr;
    QLabel *m_backupStatusLabel = nullptr;
    QLabel *m_aboutScreenLabel = nullptr;
    QString m_screenSummary;

    // State
    QVector<CalibreBook> m_books;
    QVector<ReadBookmark> m_bookmarks;
    CalibreBook m_currentBook;
    CalibreBook m_selectedBook;
    QString m_activeCatalogMode = QStringLiteral("all");
    QString m_currentOpdsPath;
    QStringList m_opdsHistory;
    QString m_nextOpdsUrl;
    QHash<QString, QPixmap> m_coverPixmaps;

    // LNReader & Discover UI State
    QVector<LnNovel> m_lnAllSavedNovels;
    QVector<LnNovel> m_lnSavedNovels;      // filtered & sorted view of saved novels
    int m_lnSavedFilterMode = 0;           // 0=All, 1=Unread, 2=Cached, 3=History, 4=Favs
    QString m_lnSavedTagFilter;            // empty = All Tags
    bool m_lnSavedSortRecent = false;      // false=A-Z, true=Recent
    QVector<LnNovel> m_discoverNovels;
    QString m_discoverLoadedLibId;
    QStringList m_discoverRenderedPluginIds;
    QVector<LnPluginMeta> m_lnInstalledPlugins;
    QVector<LnPluginMeta> m_lnRepoPlugins;
    QVector<LnPluginMeta> m_lnFilteredRepoPlugins;
    LnNovel m_lnActiveNovel;
    QVector<int> m_lnVisibleChapterIndices; // maps displayed chapter row -> m_lnActiveNovel.chapters index
    int m_lnChFilterMode = 0;               // 0=All, 1=Unread, 2=Cached
    bool m_lnChSortDesc = false;            // false=Oldest first, true=Newest first
    LnNovel m_lnReadingNovel;
    int m_lnDetailReturnTab = TabLibrary;
    QString m_discoverSourceId;             // empty = All Sources (Global Browse / Global Search)
    int m_discoverPage = 1;
    bool m_discoverLatest = false;
    QString m_discoverQuery;
    bool m_discoverAppendMode = false;
    bool m_discoverLoadingMore = false;
    bool m_discoverHasMore = true;
    QSet<QString> m_discoverSeenKeys;
    bool m_discoverProbing = false;
    QString m_singleProbeNovelKey;
    QString m_singleProbeNovelTitle;
    QHash<QString, QPair<QString, QString>> m_probeKeyToIdentity;
    int m_probeSkippedCount = 0;
    int m_probeSkippedBrokenCount = 0;
    bool m_lnSortAlpha = true;
    QString m_activeBatchDownloadKey;
    QString m_activeBatchDownloadTitle;
    QVector<DownloadJob> m_downloadQueue;
    QVector<DownloadJob> m_downloadHistory;
    int m_dlReturnSubPage = 0;
    QPushButton *m_lnDetailDownloadsBtn = nullptr;
    QVector<CalibreBook> m_localEpubBooks;
    QHash<QString, NovelHealthRecord> m_novelHealth;
    QString m_activatedLibraryId;
    bool m_lnSavedNovelsDirty = false;

    // Entity Memory, Quick Notes & Illustration Pinboard State
    QVector<EntityRecord> m_entities;
    QVector<EntityRecord> m_filteredEntities;
    QVector<ManualQuickNote> m_manualNotes;
    QVector<ChapterIllustration> m_chapterIllustrations;
    int m_currentArtIndex = 0;
    QString m_activeArtRemoteKey;
    QString m_lastEntitiesBookKey;

    // 1-Tap Cross-Source Migration State
    bool m_migrationInProgress = false;
    bool m_migrationAutoPrompt = true;
    bool m_awaitingMigrationDetails = false;
    LnNovel m_migrationSourceNovel;
    LnNovel m_migrationTargetCandidate;
    QVector<LnNovel> m_lastMigrationCandidates;

    // Unified Gamepad & Key Scroll Input State (forwarded to SmoothReaderCanvas 60 Hz vsync engine!)
    float m_lx = 0.0f;
    float m_ly = 0.0f;
    float m_rx = 0.0f;
    float m_ry = 0.0f;
    int m_dpadX = 0;
    int m_dpadY = 0;
    int m_keyScrollY = 0;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createMainPage();
    QWidget *createReaderTab();
    QWidget *createLibraryTab();
    QWidget *createDiscoverTab();
    QWidget *createCalibreLibraryPane(QWidget *parent);
    QWidget *createLnReaderLibraryPane(QWidget *parent);
    QWidget *createLocalEpubsPane(QWidget *parent);
    QWidget *createSettingsTab();
    QWidget *createSourcesSettingsPage(QWidget *parent);
    QWidget *createLibrariesSettingsPage(QWidget *parent);
    QWidget *createTagsSettingsPage(QWidget *parent);
    QWidget *createAboutSettingsPage(QWidget *parent);

    void applyTheme(duoshared::ThemeMode mode);
    void switchTab(int tabIdx);
    void updateReaderTabVisibility();
    void updateLibraryHeaderLabel();
    void openSettingsCategory(int catIdx);
    void refreshTagsUi();
    void ensureDiscoverSourcesLoaded();
    void showDiscoverNovelContextMenu(const LnNovel &novel, const QPoint &globalPos, QWidget *menuParent);
    QString buildDiscoverStageTitle() const;
    void rebuildLibrarySwitcherBar();
    void refreshLibraryManagerList();
    void populateLibraryEditForm(int row);
    void enterNewLibraryMode();
    int expectedLibraryModeIndex() const;
    void activateCurrentLibraryView();
    void refreshLocalEpubsList();

    // Preview card updaters (bottom screen focused workbench!)
    void updateCalibrePreviewCard(int row);
    void updateLnSavedPreviewCard(int row);
    void updateLocalEpubPreviewCard(int row);
    void updateDiscoverPreviewCard(int row);
    void updateLnDetailChapterActionButton();

    // LNReader & Discover UI helpers
    QString currentLnLibraryId() const;
    void switchLnLibrarySubPage(int idx);
    void refreshLnSavedNovels();
    void applyLnSavedFilterAndSort();
    void refreshLnInstalledPluginsUi();
    void rebuildDiscoverSourceChips();
    void selectDiscoverSource(const QString &pluginId, bool reload = true);
    void loadDiscoverFeed(int pageNo, bool append = false);
    void maybeLoadMoreDiscover();
    void startDiscoverReadabilityCheck(const QVector<LnNovel> &targets, bool singleNovel = false);
    void stopDiscoverReadabilityCheck();
    void refreshLnRepoCombo();
    void rebuildLnLangCombo();
    void applyLnPluginFilter();
    void updateSelectedLnPluginCard(int row);
    void activateLnPluginRow(int row);
    void openLnNovelDetail(const LnNovel &novel, int returnTab);
    void populateLnNovelDetailUi();
    void rebuildVisibleChaptersList();
    void startReadingLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio);
    void toggleLnNovelFavorite(const QString &novelKey);
    void markLnNovelAllRead(const QString &novelKey, bool read);
    int findDownloadJobIndex(const QString &novelKey) const;
    bool hasActiveDownloads() const;
    bool isNovelDownloading(const QString &novelKey) const;
    void setDownloadConcurrencyMode(DownloadConcurrencyMode mode);
    void startBatchDownloadNovel(const LnNovel &novel, const QVector<LnChapterItem> &subsetChapters = {});
    void startEligibleDownloadJobs();
    void startNextDownloadJob();
    void togglePauseResumeDownload();
    void retryFailedDownloads();
    void persistDownloadQueue();
    void refreshDownloadsUi();
    void openDownloadsPane();
    QString describeNovelRemovalDownloads(const LnNovel &novel, int *cachedChaptersOut = nullptr, qint64 *cachedBytesOut = nullptr, bool *hasEpubOut = nullptr) const;
    bool removeLnNovelWithOption(const LnNovel &novel, bool deleteOfflineFiles);
    bool confirmAndRemoveLnNovel(const LnNovel &novel, QWidget *dialogParent = nullptr);
    void showLnChapterContextMenu(int visRow, const QPoint &globalPos, QWidget *menuParent);
    bool exportLnNovelToLocalEpub(const LnNovel &novel, QString *outPath = nullptr, QString *errOut = nullptr);
    QVector<LibraryProfile> calibreLibraries() const;
    void refreshUploadCalibreCombo();
    void uploadLnNovelToCalibre(const LnNovel &novel, const QString &targetLibraryId);
    void uploadLocalEpubToCalibre(const CalibreBook &book, const QString &targetLibraryId);
    void deleteCachedChaptersForNovel(const QString &novelKey);
    void exportLocalBackup();
    void importLocalBackup();

    void updateDualScreenListVisibility();
    void syncStageLibraryBrowser();
    void onStageBrowserRowSelected(int row);
    void onStageBrowserRowActivated(int row);
    void onStageBrowserContextMenu(int row, const QPoint &globalPos);
    void showLnNovelContextMenu(const LnNovel &novel, const QPoint &globalPos, QWidget *menuParent);
    void showCalibreBookContextMenu(int row, const QPoint &globalPos, QWidget *menuParent);
    void showLocalEpubContextMenu(int row, const QPoint &globalPos, QWidget *menuParent);

    void populateBooksList(const QVector<CalibreBook> &books);
    void navigateOpds(const QString &pathOrUrl, bool pushHistory);
    void openBookInReader(const CalibreBook &book);
    void refreshBookmarksList();
    void scanEntitiesForCurrentBook(bool force = false);
    void populateEntitiesListUi();
    void refreshManualNotesUi();
    void pinQuickNote(const QString &label, const QString &noteText);
    void refreshChapterIllustrations();
    void renderCurrentIllustration();
    void startSourceMigration(const LnNovel &novel, bool autoPromptDialog = true);
    bool migrateLnNovelToTarget(const LnNovel &sourceNovel, const LnNovel &targetDetails, LnNovel *migratedOut = nullptr);
    void activateDarkTrackpad();
    void deactivateDarkTrackpad(bool restoreBacklight = true);
    void resetReaderIdleTimer();
    void openNovelSearchPane();
    void ensureCurrentBookIndexedForFts();
    void ensureCurrentBookIndexedForFtsAsync();
    void rebuildFtsPathToIdxCache(const QString &bookKey);
    void onFtsIndexCompleted(quint64 gen, const QString &bookKey, int indexedNow);
    void onFtsSearchCompleted(quint64 gen,
                              const QString &bookKey,
                              const QVector<duoshared::FtsSearchHit> &hits,
                              int indexedTotal,
                              double elapsedMs);
    void runNovelFtsSearch(const QString &query);
    const LnNovel *findSavedLnNovel(const LnNovel &novel) const;
    bool isNovelInSavedLibrary(const LnNovel &novel) const;
    void syncDiscoverLibraryBadges();
    void syncDownloadPowerKeepAwake();
    void updateReaderDeckLabels();
    void applyTrackpadHandedness();
    void applyTrackpadAcceleration();
    void setTrackpadAccelValue(int val, bool saveNow);
    void openReaderSubsection(int pageIdx);
    void openReaderTools(int toolTab = -1);
    void startOrResetReadingSession();
    int currentChapterWordCount();
    ReaderStyleOptions buildCurrentReaderStyle() const;
    void applyReaderStyleToStage();
    void scheduleTypographyApply(bool immediate);
    void scheduleConfigSave(bool immediate);
    void scheduleLnNovelSave(const LnNovel &novel, bool immediate = false);
    void flushPendingLnNovelSave();
    void updateTypographyValueLabels();
    void updateScrollSliderValueLabels();
    void syncReaderControlsUi();
    bool isPageModeActive() const;
    void setReadingViewMode(ReadingViewMode mode);
    void handlePageModeDpadPress(int dx, int dy);
    void setNovelHealth(const QString &novelKey, bool broken, const QString &reason);
    void setNovelHealth(const QString &pluginId,
                        const QString &novelPath,
                        const QString &legacyNovelKey,
                        bool broken,
                        const QString &reason);
    void scheduleDiscoverHealthProbes(const QVector<LnNovel> &novels);
    void updateSettingsLabels();
    void updateDimDetails();
    void updateOpenSelectedButtonLabel();
    void syncLocalBookEntry(const CalibreBook &book);
    void setLoading(bool loading);
    void syncOskUiState();
    void syncSmoothScrollInputsToStage();
    void onGamepadButton(int btn);
};

} // namespace duoread
