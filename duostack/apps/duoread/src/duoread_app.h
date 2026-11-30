#pragma once

#include "calibre_models.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "epub_reader.h"

#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QTextCursor>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QKeyEvent;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QResizeEvent;
class QStackedWidget;
class QTextBrowser;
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

namespace duoread {

class CalibreClient;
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
                            bool enableAlphaIndex = true,
                            bool showCovers = true);
    void setBrowserSelectedRow(int row);
    void updateBrowserItemText(int row, const QString &text);

    void openDocument(const CalibreBook &book, const EpubDocument &doc, int chapterIdx, double scrollRatio);
    void openLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio);
    void provideChapterHtml(const QString &bookKey, int chapterIdx, const QString &html, bool isPrefetch);
    void closeDocument();

    void goToChapter(int chapterIdx, double scrollRatio = 0.0);
    void stepChapter(int delta);
    void scrollVertical(int deltaPixels);
    double currentScrollRatio() const;
    int currentChapterIndex() const { return m_chapterIdx; }
    int chapterCount() const { return m_doc.chapters.size(); }
    bool hasOpenDocument() const { return m_doc.valid && !m_doc.chapters.isEmpty(); }
    QString currentChapterTitle() const;
    QString chapterTitleAt(int chapterIdx) const;
    QVector<int> loadedChapterIndices() const;
    void showChapterScrub(int chapterIdx);
    void hideChapterScrub();

    void setReaderAppearance(ReaderTheme theme, int fontSizePx, int lineHeightPct);
    void setContinuousScrollEnabled(bool enabled);
    bool isContinuousScrollEnabled() const { return m_continuousScroll; }

    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;

public Q_SLOTS:
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void readingPositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio);
    void chapterContentRequested(const QString &bookKey, int chapterIdx, bool isPrefetch);
    void browserRowSelected(int row);
    void browserRowActivated(int row);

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

    // Page 1: Continuous / Single-Chapter Ebook & Light Novel Reader Canvas
    QTextBrowser *m_textBrowser = nullptr;
    QLabel *m_hudPill = nullptr;
    QTimer *m_scrollEmitTimer = nullptr;
    duoshared::DuoStageGestureFilter *m_brightnessGesture = nullptr;
    duoshared::DuoScrubOverlay *m_scrubOverlay = nullptr;

    // Page 2: Interactive Top-Screen OSK Dock Host
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;

    // Page 3: Full-Height Dual-Screen Library & Sources Gallery (DSI-1 1200x675)
    QLabel *m_browserKickerLabel = nullptr;
    QLabel *m_browserTitleLabel = nullptr;
    QLabel *m_browserHintLabel = nullptr;
    QListWidget *m_browserList = nullptr;
    QVector<QString> m_browserCoverKeys;
    bool m_browserAlphaEnabled = true;
    bool m_suppressBrowserRowSignal = false;

    CalibreBook m_book;
    EpubDocument m_doc;
    int m_chapterIdx = 0;
    double m_pendingScrollRatio = 0.0;
    ReaderTheme m_readerTheme = ReaderTheme::Amoled;
    int m_fontSizePx = 22;
    int m_lineHeightPct = 155;
    bool m_continuousScroll = true;
    bool m_suppressScrollTracking = false;

    // Continuous multi-chapter sliding window state
    QVector<LoadedChapterSpan> m_loadedSpans;
    QSet<int> m_requestedChapters;

    void buildUi();
    void renderCurrentChapter();
    void applyPendingScroll();
    void updateHudPill();

    // Continuous scroll engine helpers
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
public:
    explicit ReadDeckWindow(CalibreClient *client, ReadStageWindow *stage, QWidget *parent = nullptr);

    void handleStickSample(float lx, float ly, float rx, float ry);
    void handleDpadState(int dx, int dy);
    void openLocalEpubPath(const QString &path, const QString &title = {}, bool standalone = true);

    // Programmatic library helpers (also used by selftest)
    QString addLibraryProfile(const LibraryProfile &profile, bool activate = true);
    bool removeLibraryProfile(const QString &libraryId);
    void selectLibraryProfile(const QString &libraryId);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();

protected:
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
    void onStagePositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio);
    void onStageChapterContentRequested(const QString &bookKey, int chapterIdx, bool isPrefetch);

    // LNReader Engine Slots
    void onLnRepositoryLoaded(const QString &libraryId, const QString &repoUrl, bool ok,
                              const QVector<duoread::LnPluginMeta> &plugins, const QString &error);
    void onLnPluginInstalled(const QString &libraryId, bool ok, const duoread::LnPluginMeta &plugin, const QString &error);
    void onLnPluginUninstalled(const QString &libraryId, const QString &pluginId);
    void onLnNovelsListed(const QString &libraryId, const QString &pluginId, const QString &mode, int pageNo,
                          bool ok, const QVector<duoread::LnNovel> &novels, const QString &error);
    void onLnGlobalSearchChunk(const QString &libraryId, const QString &pluginId, const QString &pluginName,
                               const QVector<duoread::LnNovel> &novels);
    void onLnGlobalSearchFinished(const QString &libraryId, int totalMatches);
    void onLnNovelDetailsLoaded(const QString &libraryId, const QString &pluginId, bool ok,
                                const duoread::LnNovel &novel, const QString &error);
    void onLnChapterContentLoaded(const QString &novelKey, int chapterIndex, const QString &chapterPath,
                                  const QString &requestTag, bool ok, const QString &html, const QString &error);
    void onLnChapterPrefetched(const QString &novelKey, int chapterIndex, const QString &chapterPath,
                               bool ok, const QString &html);

private:
    enum MainTab {
        TabReader = 0,
        TabLibrary = 1,
        TabSettings = 2,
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

    // Reader Tab
    QLabel *m_readerBookTitle = nullptr;
    QLabel *m_readerChapterMeta = nullptr;
    QPushButton *m_prevChapterBigBtn = nullptr;
    QPushButton *m_nextChapterBigBtn = nullptr;
    duoshared::TouchSlider *m_chapterSlider = nullptr;
    QPushButton *m_addBookmarkBtn = nullptr;
    QPushButton *m_removeBookmarkBtn = nullptr;
    QPushButton *m_markReadBtn = nullptr;
    QPushButton *m_offlineBtn = nullptr;
    QPushButton *m_fontDecBtn = nullptr;
    QPushButton *m_fontIncBtn = nullptr;
    QPushButton *m_dimBtn = nullptr;
    QListWidget *m_bookmarksList = nullptr;

    // Multi-Library Switcher & Stacked Modes (0=Calibre OPDS, 1=LNReader, 2=Local EPUBs, 3=Library Manager)
    QWidget *m_libraryBarWrap = nullptr;
    QHBoxLayout *m_libraryBarLay = nullptr;
    QVector<QPushButton *> m_libraryTabButtons;
    QPushButton *m_manageLibrariesBtn = nullptr;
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
    QLabel *m_bookSummaryLabel = nullptr;
    QPushButton *m_openSelectedBtn = nullptr;
    QPushButton *m_downloadSelectedBtn = nullptr;

    // Library Mode 1: LNReader Plugin Library (Sub-tabs: 0=My Novels, 1=Browse Sources, 2=Global Search, 3=Plugins & Repos, 4=Novel Detail)
    QPushButton *m_lnMyNovelsBtn = nullptr;
    QPushButton *m_lnBrowseBtn = nullptr;
    QPushButton *m_lnGlobalSearchBtn = nullptr;
    QPushButton *m_lnPluginsBtn = nullptr;
    QStackedWidget *m_lnSubStack = nullptr;

    // LN Sub 0: My Novels
    QListWidget *m_lnSavedList = nullptr;
    QLabel *m_lnSavedStatusLabel = nullptr;
    QPushButton *m_lnRefreshAllBtn = nullptr;
    QPushButton *m_lnOpenSavedBtn = nullptr;
    QPushButton *m_lnRemoveSavedBtn = nullptr;

    // LN Sub 1: Browse Sources
    QComboBox *m_lnPluginSelector = nullptr;
    QPushButton *m_lnPopularBtn = nullptr;
    QPushButton *m_lnLatestBtn = nullptr;
    QLineEdit *m_lnSourceSearchEdit = nullptr;
    QPushButton *m_lnSourceSearchBtn = nullptr;
    QListWidget *m_lnBrowseList = nullptr;
    QLabel *m_lnBrowseStatusLabel = nullptr;
    QPushButton *m_lnBrowsePrevBtn = nullptr;
    QPushButton *m_lnBrowseNextBtn = nullptr;
    QPushButton *m_lnBrowseOpenBtn = nullptr;

    // LN Sub 2: Global Search
    QLineEdit *m_lnGlobalEdit = nullptr;
    QPushButton *m_lnGlobalGoBtn = nullptr;
    QListWidget *m_lnGlobalList = nullptr;
    QLabel *m_lnGlobalStatusLabel = nullptr;
    QPushButton *m_lnGlobalOpenBtn = nullptr;

    // LN Sub 3: Plugins & Repositories (zero plugins bundled)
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

    // LN Sub 4: Novel Detail & Chapters
    QPushButton *m_lnDetailBackBtn = nullptr;
    QLabel *m_lnDetailTitleLabel = nullptr;
    QLabel *m_lnDetailMetaLabel = nullptr;
    QPushButton *m_lnToggleLibraryBtn = nullptr;
    QPushButton *m_lnDownloadChaptersBtn = nullptr;
    QPushButton *m_lnRefreshNovelBtn = nullptr;
    QListWidget *m_lnChaptersList = nullptr;
    QPushButton *m_lnReadChapterBtn = nullptr;

    // Library Mode 2: Local EPUBs
    QListWidget *m_localEpubsList = nullptr;
    QPushButton *m_localRefreshBtn = nullptr;
    QPushButton *m_localOpenBtn = nullptr;

    // Library Mode 3: Multi-Library Profile Manager
    QListWidget *m_libManagerList = nullptr;
    QLineEdit *m_newLibNameEdit = nullptr;
    QComboBox *m_newLibTypeCombo = nullptr;
    QLineEdit *m_newLibUrlEdit = nullptr;
    QLineEdit *m_newLibUserEdit = nullptr;
    QLineEdit *m_newLibPassEdit = nullptr;
    QPushButton *m_addLibConfirmBtn = nullptr;
    QPushButton *m_deleteLibBtn = nullptr;
    QPushButton *m_libManagerBackBtn = nullptr;
    QLabel *m_libManagerStatusLabel = nullptr;

    // Settings Tab
    QComboBox *m_stickCombo = nullptr;
    QComboBox *m_dpadModeCombo = nullptr;
    QCheckBox *m_continuousScrollCheck = nullptr;
    duoshared::TouchSlider *m_scrollSpeedSlider = nullptr;
    QLabel *m_scrollSpeedLabel = nullptr;
    duoshared::TouchSlider *m_stickAccelSlider = nullptr;
    QLabel *m_stickAccelLabel = nullptr;
    duoshared::TouchSlider *m_fontSizeSlider = nullptr;
    QLabel *m_fontSizeLabel = nullptr;
    duoshared::TouchSlider *m_lineHeightSlider = nullptr;
    QLabel *m_lineHeightLabel = nullptr;
    QComboBox *m_readerThemeCombo = nullptr;
    QComboBox *m_appThemeCombo = nullptr;
    QCheckBox *m_mirrorOskCheck = nullptr;
    QCheckBox *m_autoSyncCheck = nullptr;
    QCheckBox *m_settingsSslCheck = nullptr;
    QLabel *m_settingsStatusLabel = nullptr;

    // State
    QVector<CalibreBook> m_books;
    QVector<ReadBookmark> m_bookmarks;
    CalibreBook m_currentBook;
    CalibreBook m_selectedBook;
    QString m_activeCatalogMode = QStringLiteral("all");
    QString m_currentOpdsPath;
    QStringList m_opdsHistory;
    QString m_nextOpdsUrl;

    // LNReader UI State
    QVector<LnNovel> m_lnSavedNovels;
    QVector<LnNovel> m_lnBrowseNovels;
    QVector<LnNovel> m_lnGlobalNovels;
    QVector<LnPluginMeta> m_lnInstalledPlugins;
    QVector<LnPluginMeta> m_lnRepoPlugins;
    QVector<LnPluginMeta> m_lnFilteredRepoPlugins;
    LnNovel m_lnActiveNovel;
    LnNovel m_lnReadingNovel;
    int m_lnPrevSubPage = 0;
    int m_lnBrowsePage = 1;
    bool m_lnBrowseLatest = false;
    bool m_lnSortAlpha = true;
    QString m_lnBrowseSearchQuery;
    QVector<CalibreBook> m_localEpubBooks;

    // Smooth 60fps Scroll State (Stick + D-Pad + Keys, timer sleeps when idle!)
    float m_lx = 0.0f;
    float m_ly = 0.0f;
    float m_rx = 0.0f;
    float m_ry = 0.0f;
    int m_dpadX = 0;
    int m_dpadY = 0;
    int m_keyScrollY = 0;
    double m_scrollVelocity = 0.0;
    double m_scrollFrac = 0.0;
    QTimer *m_stickTimer = nullptr;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createMainPage();
    QWidget *createReaderTab();
    QWidget *createLibraryTab();
    QWidget *createCalibreLibraryPane(QWidget *parent);
    QWidget *createLnReaderLibraryPane(QWidget *parent);
    QWidget *createLocalEpubsPane(QWidget *parent);
    QWidget *createLibraryManagerPane(QWidget *parent);
    QWidget *createSettingsTab();

    void applyTheme(duoshared::ThemeMode mode);
    void switchTab(int tabIdx);
    void rebuildLibrarySwitcherBar();
    void refreshLibraryManagerList();
    void activateCurrentLibraryView();
    void refreshLocalEpubsList();

    // LNReader UI helpers
    QString currentLnLibraryId() const;
    void switchLnSubPage(int idx);
    void refreshLnSavedNovels();
    void refreshLnInstalledPluginsUi();
    void refreshLnRepoCombo();
    void rebuildLnLangCombo();
    void applyLnPluginFilter();
    void updateSelectedLnPluginCard(int row);
    void activateLnPluginRow(int row);
    void loadLnBrowsePage(int pageNo);
    void openLnNovelDetail(const LnNovel &novel);
    void populateLnNovelDetailUi();
    void startReadingLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio);

    // Dual-screen DSI-1 Library Browser sync
    void syncStageLibraryBrowser();
    void onStageBrowserRowSelected(int row);
    void onStageBrowserRowActivated(int row);
    void updateDualScreenListVisibility();

    void populateBooksList(const QVector<CalibreBook> &books);
    void navigateOpds(const QString &pathOrUrl, bool pushHistory);
    void openBookInReader(const CalibreBook &book);
    void refreshBookmarksList();
    void updateReaderDeckLabels();
    void updateSettingsLabels();
    void updateDimDetails();
    void updateOpenSelectedButtonLabel();
    void syncLocalBookEntry(const CalibreBook &book);
    void setLoading(bool loading);
    void syncOskUiState();
    void ensureScrollLoopRunning();
    void onStickTick();
    void onGamepadButton(int button);
};

} // namespace duoread
