#pragma once

#include "calibre_models.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "epub_reader.h"

#include <QHash>
#include <QPixmap>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QFrame;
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

class ReadStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoReadSelfTest;
public:
    explicit ReadStageWindow(CalibreClient *client, QWidget *parent = nullptr);

    void applyAppTheme(duoshared::ThemeMode mode);
    void showBookIdle(const CalibreBook &book);
    void openDocument(const CalibreBook &book, const EpubDocument &doc, int chapterIdx, double scrollRatio);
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
    void showChapterScrub(int chapterIdx);
    void hideChapterScrub();

    void setReaderAppearance(ReaderTheme theme, int fontSizePx, int lineHeightPct);

    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;

public Q_SLOTS:
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void readingPositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio);

private:
    CalibreClient *m_client = nullptr;
    QStackedWidget *m_stack = nullptr;
    int m_preMirrorPage = 0;

    // Page 0: Showcase / Idle
    QLabel *m_idleCoverLabel = nullptr;
    QLabel *m_idleTitleLabel = nullptr;
    QLabel *m_idleAuthorLabel = nullptr;
    QLabel *m_idleMetaLabel = nullptr;
    QString m_expectedCoverKey;

    // Page 1: Ebook Reader Stage
    QTextBrowser *m_textBrowser = nullptr;
    QLabel *m_hudPill = nullptr;
    QTimer *m_scrollEmitTimer = nullptr;
    duoshared::DuoStageGestureFilter *m_brightnessGesture = nullptr;
    duoshared::DuoScrubOverlay *m_scrubOverlay = nullptr;

    // Page 2: Interactive Top-Screen OSK Dock Host
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;

    CalibreBook m_book;
    EpubDocument m_doc;
    int m_chapterIdx = 0;
    double m_pendingScrollRatio = 0.0;
    ReaderTheme m_readerTheme = ReaderTheme::Amoled;
    int m_fontSizePx = 22;
    int m_lineHeightPct = 155;

    void buildUi();
    void renderCurrentChapter();
    void applyPendingScroll();
    void updateHudPill();
};

class ReadDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoReadSelfTest;
public:
    explicit ReadDeckWindow(CalibreClient *client, ReadStageWindow *stage, QWidget *parent = nullptr);

    void handleStickSample(float lx, float ly, float rx, float ry);
    void openLocalEpubPath(const QString &path, const QString &title = {}, bool standalone = true);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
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

private:
    enum MainTab {
        TabReader = 0,
        TabLibrary = 1,
        TabSettings = 2,
    };

    CalibreClient *m_client = nullptr;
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

    // Library Tab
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

    // Settings Tab
    QComboBox *m_stickCombo = nullptr;
    duoshared::TouchSlider *m_scrollSpeedSlider = nullptr;
    QLabel *m_scrollSpeedLabel = nullptr;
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
    float m_lx = 0.0f;
    float m_ly = 0.0f;
    float m_rx = 0.0f;
    float m_ry = 0.0f;
    QTimer *m_stickTimer = nullptr;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createMainPage();
    QWidget *createReaderTab();
    QWidget *createLibraryTab();
    QWidget *createSettingsTab();

    void applyTheme(duoshared::ThemeMode mode);
    void switchTab(int tabIdx);
    void populateBooksList(const QVector<CalibreBook> &books);
    void refreshBookmarksList();
    void openBookInReader(const CalibreBook &book);
    void updateReaderDeckLabels();
    void updateOpenSelectedButtonLabel();
    void syncLocalBookEntry(const CalibreBook &book);
    void setLoading(bool loading);
    void updateSettingsLabels();
    void updateDimDetails();
    void navigateOpds(const QString &pathOrUrl, bool pushHistory);
    void syncOskUiState();
    void onStickTick();
    void onGamepadButton(int button);
};

} // namespace duoread
