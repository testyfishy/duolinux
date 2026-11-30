#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "kavita_models.h"

#include <QElapsedTimer>
#include <QHash>
#include <QMap>
#include <QPair>
#include <QPixmap>
#include <QVector>
#include <QWidget>

class QButtonGroup;
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSlider;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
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

class MangaStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoMangaSelfTest;
public:
    explicit MangaStageWindow(KavitaClient *client, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void showSeriesIdle(const KavitaSeries &series, const QMap<QString, QString> &coverHeaders = {});
    void openChapter(const KavitaChapter &chapter, int startPage = -1);
    void closeChapter();

    void setViewMode(MangaViewMode mode);
    void setReadingDirection(ReadingDirection dir);
    void setZoomPercent(int zoomPercent);
    void setContinuousChapters(bool enabled);

    void goToPage(int pageIndex, bool syncRemote = true);
    void stepPage(int logicalDelta);      // +1 = next reading page, -1 = previous
    void stepHorizontal(int visualDelta); // +1 = visual right, -1 = visual left (handles RTL/LTR)
    void scrollVertical(int deltaPixels);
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
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void chapterStateChanged(const duomanga::KavitaChapter &chapter, int currentPage, bool active);
    void chapterStepRequested(int delta);
    void autoChapterFlowRequested(int delta);
    void prefetchChapterRequested(int delta);
    void closeRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    KavitaClient *m_client = nullptr;
    QStackedWidget *m_stack = nullptr;
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;
    duoshared::DuoStageGestureFilter *m_brightnessGesture = nullptr;
    duoshared::DuoScrubOverlay *m_scrubOverlay = nullptr;
    int m_preDockIdx = 0;

    // Idle showcase
    QLabel *m_idleCoverLabel = nullptr;
    QLabel *m_idleTitleLabel = nullptr;
    QLabel *m_idleMetaLabel = nullptr;
    QString m_expectedIdleCoverKey;

    // Reader stage
    QScrollArea *m_scrollArea = nullptr;
    QWidget *m_canvasHost = nullptr;
    QVBoxLayout *m_canvasLayout = nullptr;
    QVector<QLabel *> m_pageLabels;
    QHash<int, QPixmap> m_loadedPages;
    QLabel *m_hudPill = nullptr;
    QLabel *m_bannerPill = nullptr;
    QTimer *m_bannerTimer = nullptr;

    KavitaChapter m_chapter;
    bool m_hasChapter = false;
    int m_currentPage = 0;
    MangaViewMode m_viewMode = MangaViewMode::ContinuousScroll;
    ReadingDirection m_direction = ReadingDirection::Rtl;
    int m_zoomPercent = 100;
    bool m_continuousChapters = true;
    bool m_ignoreScrollUpdate = false;
    QTimer *m_progressSyncTimer = nullptr;
    bool m_progressDirty = false;

    // Continuous multi-chapter edge auto-flow & pre-buffer guards
    bool m_prefetchedNext = false;
    bool m_prefetchedPrev = false;
    int m_edgeOverscrollPx = 0;
    QElapsedTimer m_edgeFlowCooldown;

    void buildUi();
    void rebuildCanvas();
    void renderLoadedPageSlot(int pageIndex);
    void requestWindowAround(int centerPage);
    void updateHud();
    void onScrollValueChanged();
    void scrollContinuousToPage(int pageIndex);
    void scheduleProgressSync();
    void flushProgressSync();
    void checkPrefetchThresholds();
};

class MangaDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoMangaSelfTest;
public:
    explicit MangaDeckWindow(KavitaClient *client, MangaStageWindow *stageWin, QWidget *parent = nullptr);

    void autoConnectSavedSession();
    void applyTheme(duoshared::ThemeMode mode);
    void refreshOfflineList();
    void setScreenSummary(const QString &summary);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assign);
    void onStageChapterStateChanged(const duomanga::KavitaChapter &chapter, int currentPage, bool active);
    void onStageChapterStepRequested(int delta);
    void onStageAutoChapterFlowRequested(int delta);
    void onStagePrefetchChapterRequested(int delta);

Q_SIGNALS:
    void quitRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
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
    void onGamepadTick();

    // Suwayomi / Tachiyomi slots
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
    void onJsGlobalSearchChunk(const QString &libraryId, const QString &extId, const QString &extName,
                               const QVector<duomanga::KavitaSeries> &mangas);
    void onJsGlobalSearchFinished(const QString &libraryId, int totalMatches);
    void onJsMangaDetailLoaded(const QString &libraryId, const QString &extId, bool ok,
                               const duomanga::KavitaSeries &series, const QVector<duomanga::KavitaChapter> &chapters,
                               const QString &error);
    void onJsChapterPagesLoaded(const QString &libraryId, const QString &extId, const QString &chapterUrl,
                                const QString &requestTag, bool ok, const QStringList &pageUrls,
                                const QMap<QString, QString> &headers, const QString &error);

private:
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
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;

    // Login page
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

    // Main authenticated page
    duoshared::DuoHeaderBar *m_headerBar = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    QStackedWidget *m_modeStack = nullptr;

    // Multi-Library Switcher & Backend Stack (0=Kavita, 1=Suwayomi/Mangayomi JS, 2=Library Manager)
    QWidget *m_librarySwitcherBar = nullptr;
    QHBoxLayout *m_librarySwitcherLay = nullptr;
    QStackedWidget *m_libBackendStack = nullptr;

    // Backend 0: Kavita Library browser (existing widgets preserved)
    QPushButton *m_subOnDeckBtn = nullptr;
    QPushButton *m_subLibBtn = nullptr;
    QPushButton *m_subDownloadsBtn = nullptr;
    QPushButton *m_subSearchBtn = nullptr;
    QPushButton *m_opdsBackBtn = nullptr;
    QLabel *m_opdsTitleLabel = nullptr;
    QStackedWidget *m_libListStack = nullptr;
    QListWidget *m_onDeckList = nullptr;
    QWidget *m_libFilterBar = nullptr;
    QVector<QPushButton *> m_libFilterBtns;
    QPushButton *m_filterAllBtn = nullptr;
    QPushButton *m_filterUnreadBtn = nullptr;
    bool m_libUnreadOnly = false;
    QListWidget *m_libSeriesList = nullptr;
    QListWidget *m_offlineList = nullptr;
    QLabel *m_offlineStatusLabel = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchOskBtn = nullptr;
    QListWidget *m_searchList = nullptr;

    // Kavita right pane: Selected series chapters
    QLabel *m_seriesCoverLabel = nullptr;
    QLabel *m_seriesTitleLabel = nullptr;
    QLabel *m_seriesMetaLabel = nullptr;
    QPushButton *m_readSelectedBtn = nullptr;
    QPushButton *m_downloadSelectedBtn = nullptr;
    QListWidget *m_chaptersList = nullptr;
    QString m_expectedSeriesCoverKey;

    // Backend 1: External Manga Browser (Suwayomi / Tachiyomi & Mangayomi JS)
    QPushButton *m_extSubLibraryBtn = nullptr;
    QPushButton *m_extSubBrowseBtn = nullptr;
    QPushButton *m_extSubGlobalBtn = nullptr;
    QPushButton *m_extSubExtBtn = nullptr;
    QStackedWidget *m_extLeftStack = nullptr;
    QListWidget *m_extLibraryList = nullptr;
    QComboBox *m_extSourceCombo = nullptr;
    QPushButton *m_extPopularBtn = nullptr;
    QPushButton *m_extLatestBtn = nullptr;
    QLineEdit *m_extSourceSearchEdit = nullptr;
    QListWidget *m_extBrowseList = nullptr;
    QLineEdit *m_extGlobalSearchEdit = nullptr;
    QListWidget *m_extGlobalList = nullptr;
    QLineEdit *m_extRepoEdit = nullptr;
    QLabel *m_extRepoStatusLabel = nullptr;
    QListWidget *m_extCatalogList = nullptr;
    QLabel *m_extCoverLabel = nullptr;
    QLabel *m_extTitleLabel = nullptr;
    QLabel *m_extMetaLabel = nullptr;
    QPushButton *m_extReadBtn = nullptr;
    QPushButton *m_extSaveLibBtn = nullptr;
    QPushButton *m_extDownloadBtn = nullptr;
    QListWidget *m_extChaptersList = nullptr;
    QString m_expectedExtCoverKey;

    // Backend 2: Library Manager
    QListWidget *m_libMgrList = nullptr;
    QLineEdit *m_newLibNameEdit = nullptr;
    QComboBox *m_newLibTypeCombo = nullptr;
    QLineEdit *m_newLibUrlEdit = nullptr;
    QLineEdit *m_newLibUserEdit = nullptr;
    QLineEdit *m_newLibPassEdit = nullptr;
    QLabel *m_libMgrStatusLabel = nullptr;

    // Mode 1: Reader Deck
    QLabel *m_readerTitleLabel = nullptr;
    QLabel *m_readerSubtitleLabel = nullptr;
    QLabel *m_deviceStatusLabel = nullptr;
    QLabel *m_pageLeftLabel = nullptr;
    QLabel *m_pageRightLabel = nullptr;
    QSlider *m_pageSlider = nullptr;
    QPushButton *m_prevChBtn = nullptr;
    QPushButton *m_prevPageBtn = nullptr;
    QPushButton *m_nextPageBtn = nullptr;
    QPushButton *m_nextChBtn = nullptr;
    QPushButton *m_viewContBtn = nullptr;
    QPushButton *m_viewWidthBtn = nullptr;
    QPushButton *m_viewHeightBtn = nullptr;
    QPushButton *m_dirRtlBtn = nullptr;
    QPushButton *m_dirLtrBtn = nullptr;
    QSlider *m_readerSpeedSlider = nullptr;
    QLabel *m_readerSpeedLabel = nullptr;
    QSlider *m_readerAccelSlider = nullptr;
    QLabel *m_readerAccelLabel = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QPushButton *m_readerAmoledBtn = nullptr;
    QPushButton *m_readerMidnightBtn = nullptr;

    // Mode 2: Settings
    QComboBox *m_settingsThemeCombo = nullptr;
    QComboBox *m_settingsViewCombo = nullptr;
    QComboBox *m_settingsDirCombo = nullptr;
    QComboBox *m_settingsStickCombo = nullptr;
    QComboBox *m_settingsDpadCombo = nullptr;
    QSlider *m_settingsSpeedSlider = nullptr;
    QLabel *m_settingsSpeedLabel = nullptr;
    QSlider *m_settingsAccelSlider = nullptr;
    QLabel *m_settingsAccelLabel = nullptr;
    QCheckBox *m_continuousChaptersChk = nullptr;
    QCheckBox *m_mirrorTopChk = nullptr;
    QLabel *m_settingsScreenLabel = nullptr;
    QLabel *m_settingsAcctLabel = nullptr;

    // Kavita data state
    QVector<KavitaLibrary> m_libraries;
    int m_activeLibraryId = 0;
    QVector<KavitaSeries> m_onDeckSeries;
    QVector<KavitaSeries> m_allLibSeries;
    QVector<KavitaSeries> m_libSeries;
    QVector<KavitaSeries> m_searchSeries;
    QVector<KavitaChapter> m_offlineChapters;
    QVector<KavitaChapter> m_seriesChapters;
    QStringList m_opdsHistory;
    QString m_currentOpdsUrl;
    QString m_pendingOpdsUrl;
    KavitaSeries m_selectedSeries;
    bool m_hasSelectedSeries = false;
    int m_selectedChapterRow = -1;
    QString m_downloadingChapterKey;

    // External (Suwayomi / Mangayomi JS) data state
    QString m_activeExtLibId;
    MangaLibraryType m_activeExtType = MangaLibraryType::Suwayomi;
    QStringList m_suwayomiRepos;
    QVector<MangaExtensionMeta> m_extCatalog;
    QVector<MangaSourceMeta> m_extSources;
    QVector<KavitaSeries> m_extLibraryMangas;
    QVector<KavitaSeries> m_extBrowseMangas;
    QVector<KavitaSeries> m_extGlobalMangas;
    KavitaSeries m_selectedExtSeries;
    bool m_hasSelectedExtSeries = false;
    QVector<KavitaChapter> m_extChapters;
    int m_selectedExtChapterRow = -1;
    bool m_readingExternal = false;
    int m_pendingExternalOpenRow = -1;
    int m_pendingExternalStartPage = -1;
    QString m_pendingExternalAction; // "open" | "download" | "prefetch"
    int m_pendingExternalPrefetchRow = -1;
    bool m_showingLibraryManager = false;

    struct CoverTarget {
        QListWidget *list = nullptr;
        int row = -1;
    };
    QHash<QString, QVector<CoverTarget>> m_coverTargets;

    // Smooth 60fps Joystick + D-Pad scrolling engine (sleeps at 0% CPU when idle)
    QTimer *m_gamepadTimer = nullptr;
    QTimer *m_telemetryTimer = nullptr;
    QElapsedTimer m_horizRepeatClock;
    int m_dpadHeldY = 0;
    float m_scrollVelY = 0.0f;
    float m_scrollVelX = 0.0f;
    float m_scrollAccumY = 0.0f;
    float m_scrollAccumX = 0.0f;
    bool m_syncingUi = false;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createMainPage();
    QWidget *createLibraryPane();
    QWidget *createKavitaBackendWidget();
    QWidget *createExternalBackendWidget();
    QWidget *createLibraryManagerWidget();
    QWidget *createReaderPane();
    QWidget *createSettingsPane();

    void rebuildLibrarySwitcherBar();
    void rebuildLibraryManagerList();
    void activateLibraryProfile(const QString &libId);
    void openLibraryManager(MangaLibraryType preselectType = MangaLibraryType::Suwayomi);
    void createNewLibraryProfile();
    void upsertKavitaLibraryProfile();

    void switchModeTab(int idx);
    void switchLibSubTab(int idx);
    void switchExtSubTab(int idx);
    void setLoading(bool loading);
    void applyLibSeriesFilter();
    void updateReadButtonLabel();
    void fetchOnlineHome();
    void populateSeriesList(QListWidget *list, const QVector<KavitaSeries> &series,
                            const QMap<QString, QString> &coverHeaders = {});
    void selectSeries(const KavitaSeries &series);
    void selectExternalSeries(const KavitaSeries &series);
    void openChapterAtRow(int row, int startPage = -1);
    void openExternalChapterAtRow(int row, int startPage = -1);
    void requestExternalChapterPages(int row, const QString &action, int startPage);
    void setThemeMode(duoshared::ThemeMode mode, bool persist = true);
    void syncReaderControlState();
    void updateTelemetry();
    void updateDimDetails();
    void saveConfig();
    void handleAuthErrorRedirect(const QString &err);
    void syncOskMirror();
    void navigateOpds(const QString &url, bool pushHistory);
    void updateOpdsUiChrome();
    void rebuildChaptersListWidget();
    void updateChapterRowDisplay(int row);
    void rebuildExtCatalogList();
    void rebuildExtChaptersList();
    void refreshJsInstalledSources();
    void refreshJsSavedLibrary();
    void triggerExtBrowse(const QString &mode);
    void triggerExtAddRepo();
    void ensureScrollTimerRunning();
};

} // namespace duomanga
