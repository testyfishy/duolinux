#pragma once

#include "models.h"
#include "screen_router.h"
#include "theme.h"

#include <QElapsedTimer>
#include <QHash>
#include <QPair>
#include <QSet>
#include <QSlider>
#include <QVector>
#include <QWidget>

class QLabel;
class QLineEdit;
class QComboBox;
class QListWidget;
class QListWidgetItem;
class QProgressBar;
class QPropertyAnimation;
class QPushButton;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace duoshared {
class DuoOskWatcher;
} // namespace duoshared

namespace duofin {

class JellyfinClient;
class MpvWidget;
class StageWindow;

struct BrowseLevel {
    QString title;
    QString parentId;
    QString includeTypes;
};

class TouchSlider : public QSlider {
    Q_OBJECT
public:
    explicit TouchSlider(Qt::Orientation orientation, QWidget *parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int valueFromPos(const QPointF &pos) const;
};

class AlphabetScrollOverlay : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal overlayOpacity READ overlayOpacity WRITE setOverlayOpacity)
    friend class DuoFinSelfTest;
public:
    explicit AlphabetScrollOverlay(QWidget *parent = nullptr);
    void showLetter(const QString &letter, const QString &posText, double scrollRatio, bool keepVisible = false);
    void scheduleHide();
    void hideImmediate();
    qreal overlayOpacity() const { return m_opacity; }
    void setOverlayOpacity(qreal opacity);
    QString currentLetter() const { return m_letter; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_letter;
    QString m_posText;
    qreal m_opacity = 0.0;
    QTimer *m_hideTimer = nullptr;
    QPropertyAnimation *m_fadeAnim = nullptr;
};

class CinemaDimOverlay : public QWidget {
    Q_OBJECT
    friend class DuoFinSelfTest;
public:
    explicit CinemaDimOverlay(QWidget *parent = nullptr);

    void updateStatus(double posSec, double durSec);
    void setHoldToUnlock(bool enabled);
    void setMediaDetails(const QString &primaryLine,
                         const QString &secondaryLine,
                         const QString &tertiaryLine,
                         bool showDetails);

Q_SIGNALS:
    void wakeRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QLabel *m_clockLabel = nullptr;
    QLabel *m_mediaPrimaryLabel = nullptr;
    QLabel *m_mediaSecondaryLabel = nullptr;
    QLabel *m_mediaTertiaryLabel = nullptr;
    QLabel *m_progressText = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QLabel *m_hintLabel = nullptr;
    QProgressBar *m_unlockBar = nullptr;
    QTimer *m_clockTimer = nullptr;
    QTimer *m_holdTimer = nullptr;
    QElapsedTimer m_holdElapsed;
    bool m_holdToUnlock = true;
    bool m_holding = false;
    bool m_showDetails = true;

    void cancelHold();
};

class DeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoFinSelfTest;
public:
    explicit DeckWindow(JellyfinClient *client, StageWindow *stage, QWidget *parent = nullptr);
    ~DeckWindow() override;

    void autoConnectSavedSession();
    void startLocalTestPlayback(const QString &pathOrUrl);

public Q_SLOTS:
    void onScreensChanged(const duofin::ScreenAssignment &assignment);
    void shutdownPlayback();

Q_SIGNALS:
    void windowClosing();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onProbeServer();
    void onServerProbed(bool ok, const duofin::ServerInfo &info, const QString &normalizedUrl, const QString &error);
    void onStartQuickConnect();
    void onQuickConnectStarted(bool ok, const duofin::QuickConnectState &state, const QString &error);
    void onQuickConnectPollTick();
    void onQuickConnectPolled(bool ok, const duofin::QuickConnectState &state, const QString &error);
    void onPasswordLogin();
    void onAuthenticated(bool ok,
                         const QString &userId,
                         const QString &userName,
                         const QString &token,
                         const QString &error);

    void onViewsLoaded(bool ok, const QVector<duofin::LibraryView> &views, const QString &error);
    void onResumeLoaded(bool ok, const QVector<duofin::MediaItem> &items, const QString &error);
    void onNextUpLoaded(bool ok, const QVector<duofin::MediaItem> &items, const QString &error);
    void onLatestLoaded(bool ok, const QVector<duofin::MediaItem> &items, const QString &error);
    void onItemsLoaded(const QString &contextKey,
                       bool ok,
                       const QVector<duofin::MediaItem> &items,
                       int totalCount,
                       const QString &error);
    void onItemDetailsLoaded(const QString &contextKey,
                             bool ok,
                             const duofin::MediaItem &item,
                             const QString &error);
    void onPlaybackReady(bool ok, const duofin::PlaybackSession &session, const QString &error);
    void onPlaybackStoppedReported(const QString &itemId);
    void onMediaSegmentsLoaded(const QString &itemId, const QVector<duofin::MediaSegment> &segments);
    void onLyricsLoaded(const QString &itemId, const QVector<duofin::LyricLine> &lines);
    void onInstantMixLoaded(const QString &itemId,
                            bool ok,
                            const QVector<duofin::MediaItem> &items,
                            const QString &error);
    void onSimilarItemsLoaded(const QString &itemId,
                              bool ok,
                              const QVector<duofin::MediaItem> &items,
                              const QString &error);
    void onItemUserDataUpdated(const QString &itemId,
                               bool ok,
                               bool played,
                               bool isFavorite,
                               bool hasPlayed,
                               bool hasFavorite,
                               const QString &error);
    void onImageReady(const QString &cacheKey, const QPixmap &pixmap);

    void onMpvPositionChanged(double seconds);
    void onMpvDurationChanged(double seconds);
    void onMpvPauseChanged(bool paused);
    void onMpvBufferingChanged(bool buffering, int percent);
    void onMpvVolumeChanged(int volume);
    void onMpvSpeedChanged(double speed);
    void onMpvTracksChanged(const QVector<duofin::StreamTrack> &audio,
                            const QVector<duofin::StreamTrack> &subs,
                            int activeAid,
                            int activeSid);
    void onMpvChaptersChanged(const QVector<duofin::ChapterInfo> &chapters);
    void onMpvMediaStatsChanged(const QString &codec, const QString &hwdec, int w, int h);
    void onMpvDelaysChanged(double subDelay, double audioDelay, double subScale);
    void onMpvPlaybackEnded();
    void onMpvPlaybackError(const QString &message);

private:
    JellyfinClient *m_client = nullptr;
    StageWindow *m_stage = nullptr;
    AppConfig m_cfg;

    QVBoxLayout *m_rootLay = nullptr;
    QStackedWidget *m_rootStack = nullptr;
    QWidget *m_oskPlaceholder = nullptr;
    bool m_deckDockedOnStage = false;
    CinemaDimOverlay *m_dimOverlay = nullptr;

    // Page 0: Login / Connect (2-Step Flow)
    QStackedWidget *m_loginStepStack = nullptr;
    QWidget *m_loginStep0Header = nullptr;
    QWidget *m_step0TopSpacer = nullptr;
    QWidget *m_step0BottomSpacer = nullptr;
    QLabel *m_step0TitleLabel = nullptr;
    QPushButton *m_step0OskBtn = nullptr;
    QWidget *m_loginStep1Header = nullptr;
    QLabel *m_connectedServerPill = nullptr;
    QPushButton *m_changeServerBtn = nullptr;
    QWidget *m_qcCard = nullptr;
    QWidget *m_pwCard = nullptr;
    QWidget *m_pwSpacer = nullptr;
    QWidget *m_step1BottomSpacer = nullptr;
    QPushButton *m_step1OskBtn = nullptr;
    QLineEdit *m_serverEdit = nullptr;
    QLabel *m_serverStatusLabel = nullptr;
    QLabel *m_qcCodeLabel = nullptr;
    QLabel *m_qcStatusLabel = nullptr;
    QPushButton *m_qcBtn = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QLabel *m_loginErrorLabel = nullptr;
    QTimer *m_qcPollTimer = nullptr;
    QString m_qcSecret;
    bool m_qcAuthenticating = false;
    QString m_validatedServerUrl;
    ServerInfo m_validatedServerInfo;
    QPushButton *m_loginThemeBtn = nullptr;
    QPushButton *m_loginStep1ThemeBtn = nullptr;

    // Page 1: Browse Deck
    QWidget *m_browseNavWidget = nullptr;
    QStackedWidget *m_browseStack = nullptr;
    QPushButton *m_navHomeBtn = nullptr;
    QPushButton *m_navLibBtn = nullptr;
    QPushButton *m_navSettingsBtn = nullptr;
    QLabel *m_userPillLabel = nullptr;

    // Prominent "Go back to Active Player" banner shown in Browse whenever media is playing
    QWidget *m_activePlayerBanner = nullptr;
    QPushButton *m_returnToPlayerBtn = nullptr;
    QPushButton *m_bannerPauseBtn = nullptr;
    QPushButton *m_bannerStopBtn = nullptr;

    // Consolidated sticky mini-bar shown while scrolled down
    QWidget *m_stickyBar = nullptr;
    QPushButton *m_stickyTopBtn = nullptr;
    QPushButton *m_stickyBackBtn = nullptr;
    QLabel *m_stickyTitleLabel = nullptr;
    QPushButton *m_stickySortBtn = nullptr;
    QPushButton *m_stickySearchBtn = nullptr;
    QPushButton *m_stickyViewBtn = nullptr;
    bool m_headersCollapsed = false;
    bool m_updatingCollapse = false;
    QTimer *m_headerCollapseTimer = nullptr;
    QElapsedTimer m_collapseCooldown;

    // Home section selector + list
    QWidget *m_homeHeaderWidget = nullptr;
    QPushButton *m_homeResumeBtn = nullptr;
    QPushButton *m_homeNextBtn = nullptr;
    QPushButton *m_homeLatestBtn = nullptr;
    QPushButton *m_homeViewModeBtn = nullptr;
    QListWidget *m_homeList = nullptr;
    int m_homeSection = 0; // 0=Resume, 1=NextUp, 2=Latest
    QVector<MediaItem> m_resumeItems;
    QVector<MediaItem> m_nextUpItems;
    QVector<MediaItem> m_latestItems;

    // Libraries (with Music sub-tabs + per-library inline search)
    QWidget *m_libHeaderWidget = nullptr;
    QWidget *m_libBarWidget = nullptr;
    QVector<QPushButton *> m_libViewButtons;
    QWidget *m_musicSubBar = nullptr;
    QPropertyAnimation *m_musicSubAnim = nullptr;
    bool m_musicSubExpanded = false;
    QPushButton *m_musicLibraryBtn = nullptr;
    QPushButton *m_musicAlbumsBtn = nullptr;
    QPushButton *m_musicPlaylistsBtn = nullptr;
    int m_musicSubSection = 0; // 0=Library, 1=Albums, 2=Playlists
    QPushButton *m_libBackBtn = nullptr;
    QLabel *m_libBreadcrumbLabel = nullptr;
    QPushButton *m_libFilterBtn = nullptr;
    QPushButton *m_libSortBtn = nullptr;
    QPushButton *m_libSearchToggleBtn = nullptr;
    QPushButton *m_libViewModeBtn = nullptr;
    QProgressBar *m_libLoadingBar = nullptr;
    bool m_libLoading = false;
    bool m_libLoadingMore = false;
    int m_libTotalCount = 0;
    int m_libNextStartIndex = 0;
    quint64 m_libraryRequestGen = 0;
    quint64 m_pendingSimilarGen = 0;
    QSet<QString> m_libItemIds;
    bool m_libUnwatchedOnly = false;
    int m_libFilterMode = 0; // 0=All, 1=Unwatched, 2=Favorites
    int m_libSortMode = 0; // 0=A-Z, 1=Newest, 2=Year
    bool m_capabilitiesReported = false;
    QWidget *m_libSearchBar = nullptr;
    QLineEdit *m_libSearchEdit = nullptr;
    QPushButton *m_libSearchOskBtn = nullptr;
    QPushButton *m_libSearchClearBtn = nullptr;
    QListWidget *m_libList = nullptr;
    AlphabetScrollOverlay *m_alphaOverlay = nullptr;
    QVector<LibraryView> m_views;
    QVector<LibraryView> m_visibleViews;
    LibraryView m_playlistsView;
    LibraryView m_activeLibrary;
    QVector<BrowseLevel> m_browsePath;
    QVector<MediaItem> m_libItems;
    QString m_activeLibSearchTerm;

    // Action bar shared across Home/Libraries
    QWidget *m_actionBar = nullptr;
    QLabel *m_selectedSummaryLabel = nullptr;
    QPushButton *m_favItemBtn = nullptr;
    QPushButton *m_playedItemBtn = nullptr;
    QPushButton *m_similarItemBtn = nullptr;
    QPushButton *m_openItemBtn = nullptr;
    QPushButton *m_playItemBtn = nullptr;
    MediaItem m_selectedItem;
    bool m_hasSelectedItem = false;
    QString m_pendingSimilarTitle;
    QString m_pendingMixTitle;

    // Settings (2-column category sidebar + detail stack)
    QListWidget *m_settingsCatList = nullptr;
    QStackedWidget *m_settingsCatStack = nullptr;
    QComboBox *m_settingsThemeCombo = nullptr;
    QComboBox *m_settingsViewModeCombo = nullptr;
    QComboBox *m_settingsHapticsCombo = nullptr;
    QComboBox *m_settingsHwdecCombo = nullptr;
    QComboBox *m_settingsBitrateCombo = nullptr;
    QComboBox *m_settingsAutoNextCombo = nullptr;
    QComboBox *m_settingsBgLidCombo = nullptr;
    QComboBox *m_settingsDimBacklightCombo = nullptr;
    QComboBox *m_settingsDimUnlockCombo = nullptr;
    QComboBox *m_settingsDimDetailsCombo = nullptr;
    QComboBox *m_settingsStopReturnCombo = nullptr;
    QComboBox *m_settingsPrefAudioCombo = nullptr;
    QComboBox *m_settingsSecAudioCombo = nullptr;
    QComboBox *m_settingsPrefSubCombo = nullptr;
    QComboBox *m_settingsSubModeCombo = nullptr;
    QComboBox *m_settingsSubScaleCombo = nullptr;
    QSlider *m_settingsVolSlider = nullptr;
    QLabel *m_settingsVolLabel = nullptr;
    QLabel *m_settingsScreenLabel = nullptr;
    QLineEdit *m_settingsTestFileEdit = nullptr;
    QPushButton *m_settingsTestOskBtn = nullptr;
    QLabel *m_settingsAccountLabel = nullptr;

    // Page 2: Playback Deck
    QPushButton *m_backToLibraryBtn = nullptr;
    QLabel *m_playTitleLabel = nullptr;
    QLabel *m_playStatsLabel = nullptr;
    QString m_lastStatsText;
    QLabel *m_playDeviceStatusLabel = nullptr;
    QLabel *m_elapsedLabel = nullptr;
    QLabel *m_durationLabel = nullptr;
    QSlider *m_seekSlider = nullptr;
    QPushButton *m_playPauseBtn = nullptr;
    QPushButton *m_playStopBtn = nullptr;
    QPushButton *m_playSkipSegBtn = nullptr;
    QPushButton *m_prevEpBtn = nullptr;
    QPushButton *m_nextEpBtn = nullptr;

    QComboBox *m_audioCombo = nullptr;
    QComboBox *m_subCombo = nullptr;
    QLabel *m_subDelayLabel = nullptr;
    QLabel *m_audioDelayLabel = nullptr;
    QLabel *m_subScaleLabel = nullptr;
    QSlider *m_volSlider = nullptr;
    QLabel *m_volValueLabel = nullptr;
    QPushButton *m_muteBtn = nullptr;
    QVector<QPair<double, QPushButton *>> m_speedBtns;
    QVector<QPair<QString, QPushButton *>> m_aspectBtns;
    QPushButton *m_playSoftDarkBtn = nullptr;
    QPushButton *m_playMidnightBtn = nullptr;
    QComboBox *m_liveHwdecCombo = nullptr;
    QComboBox *m_liveQualityCombo = nullptr;
    QListWidget *m_chaptersList = nullptr;
    QListWidget *m_queueList = nullptr;

    PlaybackSession m_activeSession;
    QVector<MediaItem> m_episodeQueue;
    QHash<QString, qint64> m_localResumeTicks;
    bool m_pendingHomeRefreshAfterStop = false;
    QVector<MediaSegment> m_activeSegments;
    int m_activeSegmentIndex = -1;
    QTimer *m_nextUpTimer = nullptr;
    int m_nextUpCountdownSec = 0;
    MediaItem m_nextUpTargetItem;
    MediaItem m_viewedMusicCollection;
    QVector<MediaItem> m_viewedMusicTracks;
    QVector<MediaItem> m_musicQueue;
    int m_musicQueueIndex = -1;
    bool m_isMusicPlayback = false;
    bool m_pendingAutoPlayMusic = false;
    bool m_pendingMusicShuffle = false;
    bool m_hasActiveSession = false;
    bool m_userChangedAudio = false;
    bool m_userChangedSub = false;
    bool m_autoAudioApplied = false;
    bool m_autoSubApplied = false;
    bool m_autoRetriedTranscodeAudio = false;
    bool m_closing = false;
    bool m_bottomBacklightDimmed = false;
    int m_savedBottomBacklight = 255;
    int m_prePlayBrowseTab = 0;
    int m_prePlayHomeRow = -1;
    int m_prePlayHomeScroll = 0;
    int m_prePlayLibRow = -1;
    int m_prePlayLibScroll = 0;
    bool m_syncingControls = false;
    bool m_muted = false;
    int m_preMuteVol = 100;
    double m_curSubDelay = 0.0;
    double m_curAudioDelay = 0.0;
    double m_curSubScale = 1.0;

    QTimer *m_progressReportTimer = nullptr;
    QTimer *m_deviceStatusTimer = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    QLineEdit *m_activeInput = nullptr;

    // Poster cache tracking for list widgets: imageCacheKey -> (list, row)
    struct ThumbTarget {
        QListWidget *list = nullptr;
        int row = -1;
    };
    QHash<QString, QVector<ThumbTarget>> m_thumbTargets;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createBrowsePage();
    QWidget *createPlaybackPage();

    void applyTheme();
    void setThemeMode(ThemeMode mode, bool persist = true);
    void setLibraryViewMode(const QString &modeKey, bool persist = true);
    void cycleLibraryViewMode();
    void applyViewModeToList(QListWidget *list);
    void selectLibraryView(const LibraryView &v);
    void setMusicSubBarExpanded(bool expanded, bool animate = true);
    void switchMusicSubSection(int idx, bool persist = true);
    void updateLibraryAlphabetBadge();
    static QString sortLetterForTitle(const QString &title);
    void openMusicCollectionOnStage(const MediaItem &collection, bool autoPlay = false, bool shuffle = false);
    void playMusicTrackFromQueue(const QVector<MediaItem> &queue, int index);
    void playMusicOffset(int delta);
    void stopMusicPlayback();
    void fetchNextLibraryPage();
    void appendItemList(QListWidget *list, const QVector<MediaItem> &items, int startRow);
    void syncItemUserDataLocally(const QString &itemId, bool played, bool isFavorite, bool hasPlayed, bool hasFavorite);
    void promptBackgroundMusicPlay();
    void activateBackgroundMusicPlay();
    void syncAudioKeepAwakeFlag();
    void activateCinemaDim();
    void deactivateCinemaDim();
    void updateCinemaDimDetails();
    void updateActivePlayerBanner();
    void restoreBottomBacklight();
    static QString audioKeepAwakePidPath();
    void runLibrarySearch();
    void clearLibrarySearch(bool refetch = true);
    void fetchCurrentLibraryLevel();
    void setLibraryLoading(bool loading, const QString &label = {});
    void updateLibraryFilterButtons();
    void cycleLibrarySortMode();
    static QString sortModeButtonText(int sortMode);
    static QString includeTypesForLibraryView(const LibraryView &v);
    static QVector<MediaItem> deduplicateItems(const QVector<MediaItem> &items, QSet<QString> *seenIds = nullptr);
    void recordLocalPlaybackPosition(const QString &itemId, double posSec, double durSec);
    void applyLocalResumeOverlay(QVector<MediaItem> &items) const;
    void refreshItemRowLabel(QListWidget *list, const QVector<MediaItem> &items, const QString &itemId);
    void reportCurrentProgressNow();
    void rebuildFallbackSegmentsFromChapters(const QVector<ChapterInfo> &chapters);
    void updateActiveSkipSegment(double seconds);
    void skipActiveSegment();
    void startNextUpCountdown(const MediaItem &nextEp);
    void cancelNextUpCountdown();
    void setHeadersCollapsed(bool collapsed);
    void wireScrollHeaderCollapse(QListWidget *list, int tabIndex);
    void evaluateBrowseHeaderCollapse(QListWidget *list);
    void updateStickyBar();
    static bool isMusicView(const LibraryView &v);
    static bool isPlaylistsView(const LibraryView &v);
    void updateActionBar(const MediaItem &item);
    void populateItemList(QListWidget *list, const QVector<MediaItem> &items);
    void switchHomeSection(int idx);
    void switchBrowseTab(int idx);
    void openBrowseItem(const MediaItem &item);
    void playBrowseItem(const MediaItem &item, int overrideBitrateMbps = -1, double overridePosSec = -1.0, int audioStreamIndex = -1);
    void playEpisodeOffset(int delta);
    void updateEpisodeQueueButtons();
    void updateDeviceTelemetry();
    void syncOskUiState();
    void stopQuickConnect();
    struct TrackSelectionDecision {
        int audioId = -1;
        int subtitleId = -1;
        bool audioMatchedPrimary = false;
    };
    static bool trackMatchesLanguage(const StreamTrack &track, const QString &iso639_2);
    static TrackSelectionDecision choosePreferredTracks(const QVector<StreamTrack> &audioTracks,
                                                        const QVector<StreamTrack> &subtitleTracks,
                                                        int currentAid,
                                                        const AppConfig &cfg,
                                                        bool useServerIndex = false);
    void applyPreferredTracks(const QVector<StreamTrack> &mpvAudio,
                              const QVector<StreamTrack> &mpvSubs,
                              int activeAid,
                              int activeSid);
    void saveConfig();
    bool handlePlaybackKey(QKeyEvent *event);
    QString buildStatsText(const QString &codec, const QString &hwdec, int w, int h) const;
};

} // namespace duofin
