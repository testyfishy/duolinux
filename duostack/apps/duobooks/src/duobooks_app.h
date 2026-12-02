#pragma once

#include "abs_models.h"
#include "duo_screen_router.h"
#include "duo_theme.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPair>
#include <QVector>
#include <QWidget>

class QComboBox;
class QFrame;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace duoshared {
class DuoGamepad;
class DuoMpvAudio;
class DuoOskDeckPlaceholder;
class DuoOskDockHost;
class DuoOskWatcher;
class DuoStageGestureFilter;
} // namespace duoshared

namespace duobooks {

class AbsClient;

class LibraryWindow : public QWidget {
    Q_OBJECT
    friend class DuoBooksSelfTest;
public:
    explicit LibraryWindow(AbsClient *client, QWidget *parent = nullptr);

    void autoConnectSavedSession();
    void applyTheme(duoshared::ThemeMode mode);
    void refreshDownloadsList();
    void setPlaybackActive(bool active) { m_playerActive = active; }
    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;
    duoshared::DuoStageGestureFilter *gestureFilter() const { return m_gestures; }

public Q_SLOTS:
    void onBookProgressUpdated(const QString &itemId, double currentTimeSec, bool isFinished = false);

Q_SIGNALS:
    void playRequested(const duobooks::AbsBookItem &book, double overrideStartSec);
    void selectedBookChanged(const duobooks::AbsBookItem &book, bool hasSelection);
    void offlineDownloadRequested(const duobooks::AbsBookItem &book);
    void configChanged(const duobooks::AbsConfig &cfg);
    void themeChangeRequested(duoshared::ThemeMode mode);
    void gestureVolumeRequested(int percent);
    void quitRequested();

protected:
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onPingServer();
    void onServerPinged(bool ok, const QString &normalizedUrl, const QString &message);
    void onLogin();
    void onAuthenticated(bool ok, const QString &userId, const QString &username, const QString &token, const QString &error);
    void onLibrariesLoaded(bool ok, const QVector<duobooks::AbsLibrary> &libs, const QString &error);
    void onInProgressLoaded(bool ok, const QVector<duobooks::AbsBookItem> &items, const QString &error);
    void onLibraryItemsLoaded(const QString &libraryId, bool ok, const QVector<duobooks::AbsBookItem> &items, const QString &error);
    void onSearchResultsLoaded(bool ok, const QVector<duobooks::AbsBookItem> &items, const QString &error);
    void onBookDetailsLoaded(bool ok, const duobooks::AbsBookItem &book, const QString &error);
    void onCoverReady(const QString &cacheKey, const QPixmap &pixmap);
    void onOfflineDownloadProgress(const QString &itemId, int completedTracks, int totalTracks);
    void onOfflineDownloadFinished(const QString &itemId, bool ok, const QString &error);

private:
    AbsClient *m_client = nullptr;
    AbsConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr;

    // Login page
    QLineEdit *m_serverEdit = nullptr;
    QLabel *m_serverStatusLabel = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QLabel *m_loginErrorLabel = nullptr;
    QPushButton *m_loginThemeBtn = nullptr;

    // Main page
    QPushButton *m_navContinueBtn = nullptr;
    QPushButton *m_navLibBtn = nullptr;
    QPushButton *m_navDownloadsBtn = nullptr;
    QPushButton *m_navSearchBtn = nullptr;
    QPushButton *m_navSettingsBtn = nullptr;
    QLabel *m_userPill = nullptr;

    QStackedWidget *m_leftStack = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    QListWidget *m_continueList = nullptr;
    QWidget *m_libBarWidget = nullptr;
    QVector<QPushButton *> m_libButtons;
    QPushButton *m_filterAllBtn = nullptr;
    QPushButton *m_filterUnfinishedBtn = nullptr;
    QPushButton *m_filterOfflineBtn = nullptr;
    int m_libFilterMode = 0; // 0=All, 1=Unfinished, 2=Offline
    QListWidget *m_libList = nullptr;
    QListWidget *m_offlineList = nullptr;
    QLabel *m_offlineStatusLabel = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QListWidget *m_searchList = nullptr;

    // Settings subpage
    QComboBox *m_settingsThemeCombo = nullptr;
    QComboBox *m_settingsSpeedCombo = nullptr;
    QComboBox *m_settingsSkipBackCombo = nullptr;
    QComboBox *m_settingsSkipFwdCombo = nullptr;
    QSlider *m_settingsVolSlider = nullptr;
    QLabel *m_settingsVolLabel = nullptr;
    QLabel *m_settingsScreenLabel = nullptr;
    QLabel *m_settingsAcctLabel = nullptr;
    QPushButton *m_aboutBtn = nullptr;
    QString m_screenSummary;
    QPushButton *m_serverOskBtn = nullptr;
    QPushButton *m_searchOskBtn = nullptr;
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;
    duoshared::DuoStageGestureFilter *m_gestures = nullptr;
    duoshared::DuoGamepad *m_libGamepad = nullptr;
    int m_preMirrorStackIdx = 0;
    bool m_playerActive = false;

    // Right Detail Pane
    QFrame *m_detailPane = nullptr;
    QLabel *m_detailCoverLabel = nullptr;
    QLabel *m_detailTitleLabel = nullptr;
    QLabel *m_detailAuthorLabel = nullptr;
    QLabel *m_detailMetaLabel = nullptr;
    QProgressBar *m_detailProgBar = nullptr;
    QLabel *m_detailProgLabel = nullptr;
    QLabel *m_detailDescLabel = nullptr;
    QPushButton *m_listenBtn = nullptr;
    QPushButton *m_restartBtn = nullptr;
    QPushButton *m_offlineBtn = nullptr;
    QListWidget *m_detailChaptersList = nullptr;

    QVector<AbsLibrary> m_libraries;
    QString m_activeLibraryId;
    QVector<AbsBookItem> m_continueItems;
    QVector<AbsBookItem> m_allLibItems;
    QVector<AbsBookItem> m_libItems;
    QVector<AbsBookItem> m_offlineItems;
    QVector<AbsBookItem> m_searchItems;
    AbsBookItem m_selectedBook;
    bool m_hasSelectedBook = false;
    QString m_expectedDetailCoverKey;
    QString m_downloadingItemId;
    bool m_syncingUi = false;

    struct CoverTarget {
        QListWidget *list = nullptr;
        int row = -1;
    };
    QHash<QString, QVector<CoverTarget>> m_coverTargets;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createLibraryPage();
    void switchLeftTab(int idx);
    void applyLibraryFilter();
    void setLoading(bool loading);
    void populateBookList(QListWidget *list, const QVector<AbsBookItem> &items);
    void showBookDetail(const AbsBookItem &book, bool fetchExpanded = true);
    void updateOfflineButtonState();
    void fetchOnlineHome();
    void saveConfig();
    void showAboutDialog();

public:
    void setScreenSummary(const QString &summary);
};

class PlayerWindow : public QWidget {
    Q_OBJECT
    friend class DuoBooksSelfTest;
public:
    explicit PlayerWindow(AbsClient *client, LibraryWindow *libraryWin, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void startBookPlayback(const AbsBookItem &book, double overrideStartSec = -1.0);
    void startLocalAudioTest(const QString &pathOrUrl);
    void shutdownPlayback();

public Q_SLOTS:
    void onSelectedBookChanged(const duobooks::AbsBookItem &book, bool hasSelection);
    void onConfigChanged(const duobooks::AbsConfig &cfg);
    void onScreensChanged(const duoshared::ScreenAssignment &assign);

Q_SIGNALS:
    void bookProgressUpdated(const QString &itemId, double currentTimeSec, bool isFinished);
    void windowClosing();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onPlaySessionStarted(bool ok, const duobooks::AbsPlaybackSession &session, const QString &error);
    void onBookmarkCreated(bool ok, const duobooks::AbsBookmark &bm, const QString &error);
    void onBookmarkDeleted(bool ok, const QString &itemId, double timeSec, const QString &error);

    void onAudioPositionChanged(double trackLocalSec);
    void onAudioDurationChanged(double trackDurSec);
    void onAudioPauseChanged(bool paused);
    void onAudioBufferingChanged(bool buffering, int percent);
    void onAudioVolumeChanged(int volume);
    void onAudioSpeedChanged(double speed);
    void onAudioTrackEnded();
    void onAudioError(const QString &message);

private:
    AbsClient *m_client = nullptr;
    LibraryWindow *m_libraryWin = nullptr;
    duoshared::DuoMpvAudio *m_audio = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    AbsConfig m_cfg;

    QStackedWidget *m_stack = nullptr;
    QVBoxLayout *m_rootLayout = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;

    // Page 0: Companion Idle View
    QPushButton *m_idleThemeBtn = nullptr;
    QLabel *m_idleStatusPill = nullptr;
    QLabel *m_idleTitleLabel = nullptr;
    QLabel *m_idleAuthorLabel = nullptr;
    QLabel *m_idleMetaLabel = nullptr;
    QProgressBar *m_idleProgBar = nullptr;
    QLabel *m_idleProgLabel = nullptr;
    QPushButton *m_idleListenBtn = nullptr;
    QPushButton *m_idleRestartBtn = nullptr;
    QPushButton *m_idleOfflineBtn = nullptr;
    AbsBookItem m_previewBook;
    bool m_hasPreviewBook = false;

    // Page 1: Active Player View
    QLabel *m_playTitleLabel = nullptr;
    QLabel *m_playChapterLabel = nullptr;
    QString m_lastChapterText;
    QLabel *m_deviceStatusLabel = nullptr;
    QLabel *m_elapsedLabel = nullptr;
    QLabel *m_durationLabel = nullptr;
    QSlider *m_seekSlider = nullptr;
    QPushButton *m_prevChBtn = nullptr;
    QPushButton *m_backSkipBtn = nullptr;
    QPushButton *m_playPauseBtn = nullptr;
    QPushButton *m_fwdSkipBtn = nullptr;
    QPushButton *m_nextChBtn = nullptr;
    QPushButton *m_bmOskBtn = nullptr;

    QListWidget *m_chaptersList = nullptr;
    QLineEdit *m_bmNoteEdit = nullptr;
    QPushButton *m_addBmBtn = nullptr;
    QListWidget *m_bookmarksList = nullptr;
    QPushButton *m_delBmBtn = nullptr;
    QVector<QPair<double, QPushButton *>> m_speedBtns;
    QSlider *m_volSlider = nullptr;
    QLabel *m_volValueLabel = nullptr;
    QPushButton *m_muteBtn = nullptr;
    QLabel *m_sleepStatusLabel = nullptr;
    QVector<QPair<int, QPushButton *>> m_sleepBtns; // -1=EndCh, 0=Off, >0=minutes
    QPushButton *m_playSoftDarkBtn = nullptr;
    QPushButton *m_playMidnightBtn = nullptr;

    AbsPlaybackSession m_session;
    bool m_hasActiveSession = false;
    bool m_sessionEnded = false;
    int m_currentTrackIdx = -1;
    bool m_switchingTrack = false;
    double m_pendingTrackLocalPos = 0.0;
    double m_currentGlobalPos = 0.0;
    quint64 m_playReqGen = 0;
    bool m_syncingControls = false;
    bool m_muted = false;
    int m_preMuteVol = 100;

    // Sleep timer state
    int m_sleepModeMinutes = 0; // 0=Off, -1=EndOfChapter, >0=countdown minutes
    int m_sleepRemainingSec = 0;
    int m_sleepAnchorChapter = -1;

    // Progress sync timing
    QTimer *m_syncTimer = nullptr;
    QTimer *m_switchTimeoutTimer = nullptr;
    QTimer *m_sleepTimer = nullptr;
    QTimer *m_deviceTimer = nullptr;
    QElapsedTimer m_listenedClock;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;

    void buildUi();
    QWidget *createIdlePage();
    QWidget *createPlayerPage();

    void beginSessionPlayback(const AbsPlaybackSession &session, double startTimeSec);
    void playTrackAt(int trackIdx, double localStartSec);
    void seekToGlobalTime(double globalSec);
    void stepChapter(int delta);
    void populateChaptersAndBookmarks();
    void refreshBookmarkList();
    void updateActiveChapterUi();
    void updateTelemetry();
    void flushProgressSync(bool closeRemote, bool isFinished = false);
    void setSleepTimerMode(int modeMinutes);
    void setPlayPauseButtonState(bool playing, bool replay = false);
    void setThemeMode(duoshared::ThemeMode mode, bool persist = true);
    void syncOskMirror();
    void updateDimDetails();
    void syncAudioPowerFlag();
    bool handlePlayerKey(QKeyEvent *event);
};

} // namespace duobooks
