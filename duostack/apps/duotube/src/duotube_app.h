#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "tube_models.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QSet>
#include <QVector>
#include <QWidget>

#ifdef __linux__
#include <sched.h>
#endif

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QFrame;
class QHBoxLayout;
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
class TouchSlider;
} // namespace duoshared

namespace duotube {

class TubeClient;
class TubeSinkClient;
class TubeTrackDelegate;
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

    enum ViewMode {
        ViewCards = 0,
        ViewTwoCol = 1,
        ViewCompact = 2,
    };

    explicit TubeStageWindow(TubeClient *client, QWidget *parent = nullptr);

    TubeVideoWidget *videoWidget() const { return m_videoWidget; }

    void applyTheme(duoshared::ThemeMode mode);
    void applyConfig(const TubeConfig &cfg);
    void setViewMode(const QString &modeKey, bool notify = false);
    QString currentViewModeKey() const;

    void switchTab(int tabIdx);
    void showVideoStage();
    void showLibraryStage();
    void enterHardwareSinkMode();
    void exitHardwareSinkMode(bool dualScreen);
    bool isHardwareSinkActive() const { return m_hardwareSinkActive; }
    bool isShowingVideo() const;

    void moveCursor(int delta);
    void toggleSplitPaneFocus();
    void activateCursor();

    void setTracksForSource(const QString &sourceTag, const QVector<TubeTrack> &tracks);
    void setSearchChannels(const QVector<TubeChannel> &channels);
    void setSubSearchChannels(const QString &query, const QVector<TubeChannel> &channels);
    void clearSubChannelSearch();
    void setSearchModeChannels(bool channelsMode);
    bool isSearchModeChannels() const { return m_searchChannelsMode; }
    void setVideoHudPaused(bool paused);

    void setPlaylists(const QVector<TubePlaylist> &playlists);
    void setSubscriptions(const QVector<TubeChannel> &subs);
    void setQueue(const QVector<TubeTrack> &queue, int currentIdx);
    void setRelatedTracks(const QVector<TubeTrack> &related);
    void showRelatedInSearchTab();

    void setStatusMessage(const QString &msg);
    void setLoading(bool loading, const QString &msg = {});
    void showScrubPreview(double targetSec, double curSec, double durSec);
    void hideScrubPreview();
    void showToast(const QString &text, int durationMs = 2600);
    void showNextUpCountdown(const QString &title, int secondsRemaining, int totalSeconds = 5);
    void hideNextUpCountdown();
    void setHeaderUserText(const QString &text);
    void setSwipeGesturesEnabled(bool enabled);

    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;
    duoshared::DuoStageGestureFilter *videoGestureFilter() const { return m_videoGestures; }

public Q_SLOTS:
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void trackPlayRequested(const duotube::TubeTrack &track, const QVector<duotube::TubeTrack> &contextList, int index);
    void trackAppendQueueRequested(const duotube::TubeTrack &track);
    void queueIndexRequested(int index);
    void queueRemoveRequested(int index);
    void queueClearRequested();
    void saveQueueAsPlaylistRequested(const QString &name);
    void importPlaylistRequested(const QString &playlistIdOrUrl);
    void deletePlaylistRequested(const QString &playlistId);
    void playlistRequested(const QString &playlistId);
    void channelVideosRequested(const QString &channelId, bool forceInnerTube);
    void subscriptionsFeedRequested(bool favoritesOnly);
    void addChannelHandleRequested(const QString &handleOrUrl);
    void channelSearchInSubsRequested(const QString &query);
    void channelSubscribeToggleRequested(const duotube::TubeChannel &channel);
    void channelFavoriteToggleRequested(const duotube::TubeChannel &channel);
    void unsubscribeRequested(const QString &channelId);
    void homeTopicSelected(const QString &topic);
    void homeSetupSaved(const QStringList &topics, bool includeSubs);
    void homeSetupDismissed();
    void viewModeChanged(const QString &modeKey);
    void searchModeChanged(bool channelsMode);
    void gestureVolumeRequested(int percent);
    void gestureBrightnessChanged(int percent);
    void videoHudPlayPauseRequested();
    void videoHudSeekRelativeRequested(double deltaSec);
    void videoHudLibraryRequested();
    void nextUpPlayNowRequested();
    void nextUpCancelRequested();
    void themeToggleRequested();
    void quitRequested();
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    TubeClient *m_client = nullptr;
    TubeConfig m_cfg;
    duoshared::ThemeMode m_themeMode = duoshared::ThemeMode::Midnight;
    ViewMode m_viewMode = ViewCards;
    bool m_swipeGesturesEnabled = true;
    bool m_hardwareSinkActive = false;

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

    // View mode toolbar buttons
    QPushButton *m_viewCardsBtn = nullptr;
    QPushButton *m_viewTwoColBtn = nullptr;
    QPushButton *m_viewCompactBtn = nullptr;
    QLabel *m_bannerLabel = nullptr;

    // Home setup banner + single-row topic selector
    QFrame *m_homeSetupCard = nullptr;
    QVector<QCheckBox *> m_setupTopicChecks;
    QCheckBox *m_setupIncludeSubsCheck = nullptr;
    QComboBox *m_topicCombo = nullptr;
    QScrollArea *m_topicChipScroll = nullptr;
    QWidget *m_topicChipHost = nullptr;
    QHBoxLayout *m_topicChipLayout = nullptr;
    QString m_activeHomeTopic = QStringLiteral("All");

    // Quick video preview/action bar at bottom of browser
    QFrame *m_actionPreviewBar = nullptr;
    QLabel *m_previewTitleLbl = nullptr;
    QPushButton *m_previewPlayBtn = nullptr;
    QPushButton *m_previewQueueBtn = nullptr;
    QPushButton *m_previewSubBtn = nullptr;
    QPushButton *m_previewFavBtn = nullptr;
    TubeTrack m_selectedTrack;
    QVector<TubeTrack> m_selectedTrackContext;
    int m_selectedTrackIdx = -1;

    // Lists & delegates
    QListWidget *m_homeList = nullptr;
    TubeTrackDelegate *m_homeDelegate = nullptr;

    // On-screen video HUD overlay (tap video to show top-screen brightness + playback controls)
    QFrame *m_videoHudOverlay = nullptr;
    QPushButton *m_videoHudLibraryBtn = nullptr;
    QPushButton *m_videoHudBackBtn = nullptr;
    QPushButton *m_videoHudPlayBtn = nullptr;
    QPushButton *m_videoHudFwdBtn = nullptr;
    duoshared::TouchSlider *m_videoBrightSlider = nullptr;
    QLabel *m_videoBrightLabel = nullptr;
    QTimer *m_videoHudHideTimer = nullptr;

    QLineEdit *m_addChannelEdit = nullptr;
    QPushButton *m_addChannelBtn = nullptr;
    QListWidget *m_subsList = nullptr;
    QPushButton *m_favSubBtn = nullptr;
    QPushButton *m_unsubTabBtn = nullptr;
    QPushButton *m_loadMoreChannelBtn = nullptr;
    QStackedWidget *m_subsRightStack = nullptr;
    QLabel *m_subSearchHeaderLbl = nullptr;
    QListWidget *m_subChannelSearchList = nullptr;
    QVector<TubeChannel> m_subSearchChannels;
    QString m_subSearchQuery;
    QListWidget *m_subVideosList = nullptr;
    TubeTrackDelegate *m_subVideosDelegate = nullptr;
    QString m_activeSingleChannelId;

    QListWidget *m_playlistsList = nullptr;
    QLineEdit *m_playlistInput = nullptr;
    QListWidget *m_playlistTracksList = nullptr;
    TubeTrackDelegate *m_playlistTracksDelegate = nullptr;

    QPushButton *m_searchVideosModeBtn = nullptr;
    QPushButton *m_searchChannelsModeBtn = nullptr;
    QStackedWidget *m_searchModeStack = nullptr;
    QListWidget *m_searchList = nullptr;
    TubeTrackDelegate *m_searchDelegate = nullptr;
    QListWidget *m_searchChannelsList = nullptr;
    bool m_searchChannelsMode = false;

    QListWidget *m_queueList = nullptr;
    TubeTrackDelegate *m_queueDelegate = nullptr;

    QVector<TubeTrack> m_homeTracks;
    QVector<TubeChannel> m_subs;
    QVector<TubeTrack> m_subTracks;
    QVector<TubePlaylist> m_playlists;
    QVector<TubeTrack> m_playlistTracks;
    QVector<TubeTrack> m_searchTracks;
    QVector<TubeChannel> m_searchChannels;
    QVector<TubeTrack> m_relatedTracks;
    QVector<TubeTrack> m_queue;
    QHash<QString, QPixmap> m_artCache;
    int m_currentQueueIdx = -1;
    bool m_focusLeftSplitPane = false;
    QListWidgetItem *m_lastClickedItem = nullptr;
    QElapsedTimer m_lastClickClock;

    void buildUi();
    void rebuildHomeTopicChips();
    void configureTrackListForViewMode(QListWidget *lw, TubeTrackDelegate *del, bool splitPane);
    void applyViewModeToAllLists();
    void populateTrackList(QListWidget *lw, const QVector<TubeTrack> &tracks, bool showQueueIndex = false);
    void populateChannelListWidget(QListWidget *lw, const QVector<TubeChannel> &channels);
    void populateChannelSearchList();
    void updateSubBarForTab(int tabIdx);
    void toggleVideoHudOverlay();
    void positionVideoHudOverlay();
    void updateSelectedTrackPreview(const TubeTrack &t, const QVector<TubeTrack> &ctx, int idx);
    void refreshActionPreviewButtons();
    void refreshFavoriteStarsOnLists();
    bool shouldDedupActivation(QListWidgetItem *item, bool fromClick);
    QListWidget *activeTrackList() const;
};

class TubeDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoTubeSelfTest;
public:
    explicit TubeDeckWindow(TubeClient *client, TubeStageWindow *stage, QWidget *parent = nullptr);
    ~TubeDeckWindow() override;

    TubeSinkClient *sinkClient() const { return m_sink; }
    bool isUsingHardwareSink() const { return m_usingHardwareSink; }
    bool isDeckFrozen() const { return m_deckFrozen; }
    void setIdleFreezeTimeoutMs(int ms);

    void playQueue(const QVector<TubeTrack> &queue, int startIndex);
    void playTrack(const TubeTrack &track, double startSeconds = 0.0, bool startPaused = false);
    void stopPlayback();
    void openSettingsHub(int categoryIndex = 0);
    void closeSettingsHub();
    bool isSettingsOpen() const;

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();
    void windowClosing();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private Q_SLOTS:
    void onProbeClicked();
    void onServerProbed(bool ok, const QString &resolvedUrl, const QString &detectedFlavor, const QString &message);
    void onUpstreamStatusReady(const duotube::TubeUpstreamStatus &status);
    void onUpstreamUpdateFinished(bool ok, const QString &message, const QString &newVersion);
    void onTracksLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeTrack> &tracks, const QString &error);
    void onChannelsLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeChannel> &channels, const QString &error);
    void onChannelResolved(bool ok, const duotube::TubeChannel &channel, const QString &error);
    void onPlaylistsLoaded(bool ok, const QVector<duotube::TubePlaylist> &playlists, const QString &error);
    void onPlaybackResolved(const duotube::ResolvedPlayback &playback, bool ok, const QString &error);
    void onVideoExtrasLoaded(const QString &videoId,
                             const QVector<duotube::TubeChapter> &chapters,
                             const QVector<duotube::TubeTrack> &related);
    void onSponsorSegmentsLoaded(const QString &videoId, const QVector<duotube::TubeSponsorSegment> &segments);
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    TubeClient *m_client = nullptr;
    TubeStageWindow *m_stage = nullptr;
    TubeConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr; // Page 0 = Mini Player Deck, Page 1 = 2-Col Settings Hub
    QVBoxLayout *m_outerLayout = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;
    duoshared::DuoMpvAudio *m_audio = nullptr;
    TubeVideoWidget *m_video = nullptr;
    TubeSinkClient *m_sink = nullptr;
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    duoshared::DuoScreenInhibitor *m_screenInhibitor = nullptr;
    QTimer *m_volSaveTimer = nullptr;
    QTimer *m_volWriteTimer = nullptr;
    QTimer *m_sysVolSyncTimer = nullptr;
    int m_pendingSysVol = -1;
    bool m_subInlineSearchPending = false;
    QString m_subInlineSearchQuery;
    QTimer *m_deckIdleFreezeTimer = nullptr;
    QTimer *m_sponsorWakeTimer = nullptr;
    QLineEdit *m_activeInput = nullptr;
    bool m_lastDualScreen = true;

    bool m_playingVideo = false;
    bool m_usingHardwareSink = false;
    bool m_sinkVideoVisible = false;
    bool m_mediaLoaded = false;
    bool m_deckFrozen = false;
    int m_idleFreezeTimeoutMs = 3000;
    int m_positionUiUpdateCount = 0;
    bool m_littleAffinityActive = false;
#ifdef __linux__
    cpu_set_t m_savedCpuSet{};
    bool m_hasSavedCpuSet = false;
#endif
    bool m_pendingStartPaused = false;
    double m_pendingStartSeconds = 0.0;
    double m_playbackSpeed = 1.0;
    bool m_lastResolvedWasInnerTube = false;
    bool m_retriedViaYtDlp = false;
    ResolvedPlayback m_lastResolvedPlayback;
    QElapsedTimer m_playStartClock;
    QString m_activeHomeTopic = QStringLiteral("All");

    // Page 0: Decluttered Mini Player Deck
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchModeBtn = nullptr;
    QPushButton *m_searchBtn = nullptr;
    QPushButton *m_playerOskBtn = nullptr;
    QPushButton *m_stageToggleBtn = nullptr;
    QPushButton *m_settingsOpenBtn = nullptr;

    QProgressBar *m_loadingBar = nullptr;
    QLabel *m_artLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_artistLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_subscribeBtn = nullptr;
    QPushButton *m_favoriteBtn = nullptr;
    QPushButton *m_speedBtn = nullptr;
    QComboBox *m_chapterCombo = nullptr;
    QPushButton *m_queueQuickBtn = nullptr;
    QPushButton *m_relatedQuickBtn = nullptr;

    duoshared::TouchSlider *m_seekSlider = nullptr;
    QLabel *m_posLabel = nullptr;
    QLabel *m_durLabel = nullptr;
    bool m_userScrubbing = false;

    QPushButton *m_seekBackBtn = nullptr;
    QPushButton *m_prevBtn = nullptr;
    QPushButton *m_playPauseBtn = nullptr;
    QPushButton *m_nextBtn = nullptr;
    QPushButton *m_seekFwdBtn = nullptr;
    QPushButton *m_stopBtn = nullptr;

    duoshared::TouchSlider *m_volSlider = nullptr;
    QLabel *m_volLabel = nullptr;
    QPushButton *m_dimBtn = nullptr;

    QPushButton *m_shuffleBtn = nullptr;
    QPushButton *m_repeatBtn = nullptr;
    QPushButton *m_bgPlayBtn = nullptr;

    // Page 1: 2-Column Grouped Settings Hub (6 Categories)
    QPushButton *m_settingsBackBtn = nullptr;
    QButtonGroup *m_settingsNavGroup = nullptr;
    QVector<QPushButton *> m_settingsNavBtns;
    QStackedWidget *m_settingsDetailStack = nullptr;

    // Settings Pane 0: Home Feed
    QCheckBox *m_cfgIncludeSubsCheck = nullptr;
    QCheckBox *m_cfgPrioritizeFavCheck = nullptr;
    QCheckBox *m_cfgHideShortsCheck = nullptr;
    QHash<QString, QCheckBox *> m_cfgTopicChecks;
    QLineEdit *m_cfgCustomKeywordsEdit = nullptr;
    QPushButton *m_cfgApplyHomeBtn = nullptr;

    // Settings Pane 1: Playback & Video
    QComboBox *m_cfgQualityCombo = nullptr;
    QComboBox *m_cfgHwdecCombo = nullptr;
    QCheckBox *m_cfgHardwareSinkCheck = nullptr;
    QCheckBox *m_cfgFreezeDeckCheck = nullptr;
    QLabel *m_cfgSinkTelemetryLbl = nullptr;
    QCheckBox *m_cfgAudioOnlyCheck = nullptr;
    QCheckBox *m_cfgSponsorBlockCheck = nullptr;
    QCheckBox *m_cfgSponsorExtrasCheck = nullptr;
    QCheckBox *m_cfgAutoPlayNextCheck = nullptr;
    QCheckBox *m_cfgBgLidPlayCheck = nullptr;
    QLineEdit *m_cfgRegionEdit = nullptr;

    // Settings Pane 2: Sources & Engine
    QComboBox *m_cfgBackendModeCombo = nullptr;
    QLabel *m_cfgEngineStatusLbl = nullptr;
    QPushButton *m_cfgUpdateEngineBtn = nullptr;
    QLineEdit *m_cfgServerUrlEdit = nullptr;
    QPushButton *m_cfgProbeServerBtn = nullptr;
    QLabel *m_cfgServerStatusLbl = nullptr;
    QCheckBox *m_cfgAutoFailoverCheck = nullptr;
    QLineEdit *m_cfgPoTokenEdit = nullptr;
    QLineEdit *m_cfgCookiesEdit = nullptr;

    // Settings Pane 3: Appearance
    QComboBox *m_cfgThemeCombo = nullptr;
    QComboBox *m_cfgViewModeCombo = nullptr;
    QCheckBox *m_cfgShowBadgesCheck = nullptr;
    QCheckBox *m_cfgShowCodecBadgeCheck = nullptr;

    // Settings Pane 4: Controls
    QCheckBox *m_cfgMirrorOskCheck = nullptr;
    QCheckBox *m_cfgSwipeGesturesCheck = nullptr;
    QCheckBox *m_cfgDimHoldWakeCheck = nullptr;
    QCheckBox *m_cfgDimBottomBacklightCheck = nullptr;
    QPushButton *m_cfgClearCacheBtn = nullptr;
    QPushButton *m_cfgResetHomeSetupBtn = nullptr;

    // Runtime state
    QVector<TubeTrack> m_queue;
    int m_queueIdx = -1;
    QString m_expectedArtKey;
    QVector<TubeChannel> m_subs;
    QVector<TubePlaylist> m_playlists;
    QVector<TubeChapter> m_chapters;
    QVector<TubeTrack> m_relatedTracks;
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
    QWidget *createPlayerPage();
    QWidget *createSettingsHubPage();
    void syncSettingsUiFromConfig();
    void applyTheme(duoshared::ThemeMode mode);
    void loadInitialLibrary();
    void refreshHomeFeed();
    void updateNowPlayingCard();
    void updateSubscribeAndFavoriteButtons();
    void updateModeUiState();
    void updateVideoTelemetryLabel();
    void stepQueue(int delta);
    void syncOskUiState();
    void onGamepadButton(int button);
    void toggleSubscribeChannel(const TubeChannel &ch);
    void toggleFavoriteChannel(const TubeChannel &ch);

    double activePosition() const;
    double activeDuration() const;
    bool activeIsPaused() const;
    void seekActive(double seconds);
    void toggleActivePause();
    void setActiveVolume(int val);
    void syncVolumeFromSystem();
    void updateVolumeLabel(int val);
    void setActiveSpeed(double speed);
    void onPlaybackPositionTick(bool fromVideo, double sec);
    void onPlaybackDurationTick(bool fromVideo, double dur);
    void onPlaybackPauseTick(bool fromVideo, bool paused);
    void onPlaybackEndTick(bool fromVideo);
    void onToggleMusicOnly(bool enabled);
    void onToggleSubscribe();
    void onToggleFavorite();
    void updateDimDetails();
    void syncPowerFlags();

    void startHardwareSinkPlayback(const ResolvedPlayback &pb, double startSec, bool startPaused);
    void startMpvVideoPlayback(const ResolvedPlayback &pb, double startSec, bool startPaused);
    void startMpvAudioPlayback(const ResolvedPlayback &pb, double startSec, bool startPaused);
    void fallbackFromHardwareSinkToMpv(const QString &reason);
    void stopHardwareSinkAndRestoreStage();

    void noteUserDeckInteraction();
    void scheduleDeckIdleFreeze();
    void enterDeckFrozenState();
    void exitDeckFrozenState();
    void scheduleNextSponsorWake();
    void checkSponsorSegmentsAt(bool fromVideo, double sec);
    void setLittleCoreAffinity(bool littleOnly);
};

} // namespace duotube
