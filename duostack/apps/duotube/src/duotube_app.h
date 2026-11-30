#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "tube_models.h"

#include <QElapsedTimer>
#include <QSet>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QVBoxLayout;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
class DuoMpvAudio;
class DuoNextUpCard;
class DuoOskDeckPlaceholder;
class DuoOskDockHost;
class DuoOskWatcher;
class DuoScreenInhibitor;
class DuoScrubOverlay;
class DuoStageGestureFilter;
class DuoToastPill;
} // namespace duoshared

namespace duotube {

class TubeClient;
class TubeVideoWidget;

class TubeStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoTubeSelfTest;
public:
    enum StageTab {
        TabHome = 0,
        TabSubs = 1,
        TabPlaylists = 2,
        TabSearch = 3,
        TabQueue = 4,
    };

    explicit TubeStageWindow(TubeClient *client, QWidget *parent = nullptr);

    TubeVideoWidget *videoWidget() const { return m_videoWidget; }

    void applyTheme(duoshared::ThemeMode mode);
    void switchTab(int tabIdx);
    void showVideoStage();
    void showLibraryStage();
    bool isShowingVideo() const;

    void moveCursor(int delta);
    void toggleSplitPaneFocus();
    void activateCursor();

    void setTracksForSource(const QString &sourceTag, const QVector<TubeTrack> &tracks);
    void setPlaylists(const QVector<TubePlaylist> &playlists);
    void setSubscriptions(const QVector<TubeChannel> &subs);
    void setQueue(const QVector<TubeTrack> &queue, int currentIdx);
    void setStatusMessage(const QString &msg);
    void setLoading(bool loading, const QString &msg = {});
    void showScrubPreview(double targetSec, double curSec, double durSec);
    void hideScrubPreview();
    void showToast(const QString &text, int durationMs = 2600);
    void showNextUpCountdown(const QString &title, int secondsRemaining, int totalSeconds = 5);
    void hideNextUpCountdown();
    void setHeaderUserText(const QString &text);

    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;
    duoshared::DuoStageGestureFilter *videoGestureFilter() const { return m_videoGestures; }

public Q_SLOTS:
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void trackPlayRequested(const duotube::TubeTrack &track, const QVector<duotube::TubeTrack> &contextList, int index);
    void queueIndexRequested(int index);
    void queueRemoveRequested(int index);
    void queueClearRequested();
    void saveQueueAsPlaylistRequested(const QString &name);
    void importPlaylistRequested(const QString &playlistIdOrUrl);
    void deletePlaylistRequested(const QString &playlistId);
    void playlistRequested(const QString &playlistId);
    void channelVideosRequested(const QString &channelId);
    void unsubscribeRequested(const QString &channelId);
    void gestureVolumeRequested(int percent);
    void nextUpPlayNowRequested();
    void nextUpCancelRequested();
    void themeToggleRequested();
    void quitRequested();
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    TubeClient *m_client = nullptr;
    QStackedWidget *m_rootStack = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    QStackedWidget *m_tabStack = nullptr;
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;
    TubeVideoWidget *m_videoWidget = nullptr;
    duoshared::DuoStageGestureFilter *m_videoGestures = nullptr;
    duoshared::DuoStageGestureFilter *m_browserGestures = nullptr;
    duoshared::DuoScrubOverlay *m_scrubOverlay = nullptr;
    duoshared::DuoToastPill *m_toastPill = nullptr;
    duoshared::DuoNextUpCard *m_nextUpCard = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    int m_preMirrorIdx = 0;
    int m_lastLoadedSubRow = -1;
    int m_lastLoadedPlRow = -1;

    // Lists
    QListWidget *m_homeList = nullptr;
    QListWidget *m_subsList = nullptr;
    QPushButton *m_unsubTabBtn = nullptr;
    QListWidget *m_subVideosList = nullptr;
    QListWidget *m_playlistsList = nullptr;
    QLineEdit *m_playlistInput = nullptr;
    QListWidget *m_playlistTracksList = nullptr;
    QListWidget *m_searchList = nullptr;
    QListWidget *m_queueList = nullptr;
    QLabel *m_bannerLabel = nullptr;

    QVector<TubeTrack> m_homeTracks;
    QVector<TubeChannel> m_subs;
    QVector<TubeTrack> m_subTracks;
    QVector<TubePlaylist> m_playlists;
    QVector<TubeTrack> m_playlistTracks;
    QVector<TubeTrack> m_searchTracks;
    QVector<TubeTrack> m_queue;
    int m_currentQueueIdx = -1;
    bool m_focusLeftSplitPane = false;
    QListWidgetItem *m_lastClickedItem = nullptr;
    QElapsedTimer m_lastClickClock;

    void buildUi();
    void populateTrackList(QListWidget *lw, const QVector<TubeTrack> &tracks);
    bool shouldDedupActivation(QListWidgetItem *item, bool fromClick);
};

class TubeDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoTubeSelfTest;
public:
    explicit TubeDeckWindow(TubeClient *client, TubeStageWindow *stage, QWidget *parent = nullptr);

    void playQueue(const QVector<TubeTrack> &queue, int startIndex);
    void playTrack(const TubeTrack &track, double startSeconds = 0.0, bool startPaused = false);
    void stopPlayback();

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private Q_SLOTS:
    void onProbeClicked();
    void onServerProbed(bool ok, const QString &resolvedUrl, const QString &detectedFlavor, const QString &message);
    void onUpstreamStatusReady(const duotube::TubeUpstreamStatus &status);
    void onUpstreamUpdateFinished(bool ok, const QString &message, const QString &newVersion);
    void onEnterYtDlpClicked();
    void onCompleteStep1Clicked();
    void onTracksLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeTrack> &tracks, const QString &error);
    void onPlaylistsLoaded(bool ok, const QVector<duotube::TubePlaylist> &playlists, const QString &error);
    void onPlaybackResolved(const duotube::ResolvedPlayback &playback, bool ok, const QString &error);
    void onSponsorSegmentsLoaded(const QString &videoId, const QVector<duotube::TubeSponsorSegment> &segments);
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    TubeClient *m_client = nullptr;
    TubeStageWindow *m_stage = nullptr;
    TubeConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr;
    QStackedWidget *m_setupStepStack = nullptr;
    QVBoxLayout *m_outerLayout = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;
    duoshared::DuoMpvAudio *m_audio = nullptr;
    TubeVideoWidget *m_video = nullptr;
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    duoshared::DuoScreenInhibitor *m_screenInhibitor = nullptr;
    QTimer *m_volSaveTimer = nullptr;
    QLineEdit *m_activeInput = nullptr;
    bool m_lastDualScreen = true;

    bool m_playingVideo = false;
    bool m_mediaLoaded = false;
    bool m_pendingStartPaused = false;
    double m_pendingStartSeconds = 0.0;
    double m_playbackSpeed = 1.0;

    // Setup step 0 & step 1
    QLineEdit *m_serverEdit = nullptr;
    QPushButton *m_probeBtn = nullptr;
    QPushButton *m_ytdlpDirectBtn = nullptr;
    QPushButton *m_updateUpstreamBtn = nullptr;
    QPushButton *m_step0OskBtn = nullptr;
    QLabel *m_upstreamStatusLabel = nullptr;
    QLabel *m_setupStatusLabel = nullptr;

    QLabel *m_step1BackendLabel = nullptr;
    QLineEdit *m_profileEdit = nullptr;
    QLineEdit *m_regionEdit = nullptr;
    QPushButton *m_step1OskBtn = nullptr;
    QCheckBox *m_setupMusicOnlyCheck = nullptr;
    QCheckBox *m_setupSponsorBlockCheck = nullptr;
    QCheckBox *m_setupAutoFailoverCheck = nullptr;
    QCheckBox *m_mirrorOskCheck = nullptr;
    QComboBox *m_setupQualityCombo = nullptr;
    QPushButton *m_finishSetupBtn = nullptr;

    // Player Page
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchBtn = nullptr;
    QPushButton *m_playerOskBtn = nullptr;
    QPushButton *m_setupOpenBtn = nullptr;
    QPushButton *m_themeBtn = nullptr;

    QPushButton *m_musicOnlyBtn = nullptr;
    QPushButton *m_stageToggleBtn = nullptr;
    QComboBox *m_qualityCombo = nullptr;
    QPushButton *m_sponsorBlockBtn = nullptr;
    QPushButton *m_speedBtn = nullptr;

    QLabel *m_artLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_artistLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QProgressBar *m_loadingBar = nullptr;
    QPushButton *m_subscribeBtn = nullptr;
    QComboBox *m_chapterCombo = nullptr;

    duoshared::TouchSlider *m_seekSlider = nullptr;
    QLabel *m_posLabel = nullptr;
    QLabel *m_durLabel = nullptr;
    bool m_userScrubbing = false;

    QPushButton *m_shuffleBtn = nullptr;
    QPushButton *m_prevBtn = nullptr;
    QPushButton *m_playPauseBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;
    QPushButton *m_nextBtn = nullptr;
    QPushButton *m_repeatBtn = nullptr;

    duoshared::TouchSlider *m_volSlider = nullptr;
    QLabel *m_volLabel = nullptr;
    QPushButton *m_bgPlayBtn = nullptr;
    QPushButton *m_dimBtn = nullptr;

    QVector<TubeTrack> m_queue;
    int m_queueIdx = -1;
    QString m_expectedArtKey;
    QVector<TubeChannel> m_subs;
    QVector<TubePlaylist> m_playlists;
    QVector<TubeChapter> m_chapters;
    QVector<TubeSponsorSegment> m_sponsorSegs;
    QSet<int> m_skippedSegs;
    QTimer *m_dimClockTimer = nullptr;
    QTimer *m_nextUpTimer = nullptr;
    int m_nextUpCountdownSec = 0;
    int m_nextUpTargetIdx = -1;

    void setPlayPauseButtonState(bool paused);
    void startNextUpCountdown(int targetIdx);
    void cancelNextUpCountdown();

    void buildUi();
    QWidget *createSetupPage();
    QWidget *createPlayerPage();
    void applyTheme(duoshared::ThemeMode mode);
    void loadInitialLibrary();
    void updateNowPlayingCard();
    void updateSubscribeButton();
    void updateModeUiState();
    void stepQueue(int delta);
    void syncOskUiState();
    void onGamepadButton(int button);

    double activePosition() const;
    double activeDuration() const;
    bool activeIsPaused() const;
    void seekActive(double seconds);
    void toggleActivePause();
    void setActiveVolume(int val);
    void setActiveSpeed(double speed);
    void onPlaybackPositionTick(bool fromVideo, double sec);
    void onPlaybackDurationTick(bool fromVideo, double dur);
    void onPlaybackPauseTick(bool fromVideo, bool paused);
    void onPlaybackEndTick(bool fromVideo);
    void onToggleMusicOnly(bool enabled);
    void onToggleSubscribe();
    void updateDimDetails();
    void syncPowerFlags();
};

} // namespace duotube
