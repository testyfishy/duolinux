#pragma once

#include "duo_dark_trackpad.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "pc_input_bridge.h"
#include "pe_inspector.h"
#include "save_snapshotter.h"
#include "steam_auth_depot.h"
#include "steam_cloud_manager.h"
#include "steam_library.h"
#include "steam_models.h"

#include <QAbstractListModel>
#include <QByteArray>
#include <QCheckBox>
#include <QDialog>
#include <QElapsedTimer>
#include <QHash>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QStyledItemDelegate>
#include <QVector>
#include <QWidget>

#include <deque>
#include <memory>

class QComboBox;
class QDialog;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListView;
class QListWidget;
class QPaintEvent;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
class DuoToastPill;
class TouchSlider;
} // namespace duoshared

namespace duosteam {

class DuoSteamSelfTest;

// ---------------------------------------------------------------------------
// Custom Vector Toggle CheckBox (P2A):
//   Checked (ON)   -> Vibrant blue rounded box (#2563EB/#3B82F6) + bold white checkmark (✓)
//   Unchecked (OFF)-> Bordered dark/light box + bold red X (✕, #EF4444)
//   44 px minimum touch height, HiDPI-crisp QPainterPath rendering, zero QSS indicator bugs.
// ---------------------------------------------------------------------------
class DuoToggleCheckBox : public QCheckBox {
    Q_OBJECT
public:
    explicit DuoToggleCheckBox(const QString &text, QWidget *parent = nullptr);

    void setLightMode(bool light);
    bool isLightMode() const { return m_lightMode; }
    QRect indicatorRect() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    bool hitButton(const QPoint &pos) const override;

private:
    bool m_lightMode = false;
};

// ---------------------------------------------------------------------------
// Crisp Native Vector QR Matrix Widget (P1A):
//   Renders QrAuthChallenge via integer module scaling + 4-module white quiet zone.
// ---------------------------------------------------------------------------
class QrMatrixWidget : public QWidget {
    Q_OBJECT
public:
    explicit QrMatrixWidget(QWidget *parent = nullptr);

    void setChallenge(const QrAuthChallenge &challenge);
    void clearChallenge(const QString &placeholderText = {});
    bool hasMatrix() const { return m_challenge.hasMatrix(); }
    const QrAuthChallenge &challenge() const { return m_challenge; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QrAuthChallenge m_challenge;
    QString m_placeholderText;
};

// ---------------------------------------------------------------------------
// Horizontal Live Frame-Time Graph Widget (DP-1 Telemetry Deck):
//   Anti-aliased custom QPainter rolling ring buffer (200 samples) plotting
//   real MangoHud frame times in ms with 16.7ms (60fps) & 33.3ms (30fps)
//   guides, translucent gradient fill, color-coded spikes, and Avg/p99 stats.
// ---------------------------------------------------------------------------
class FrameTimeGraphWidget : public QWidget {
    Q_OBJECT
public:
    explicit FrameTimeGraphWidget(QWidget *parent = nullptr);

    static constexpr int kMaxSamples = 200;

    void pushSample(double frameTimeMs);
    void pushSamples(const QVector<double> &samplesMs);
    void clearSamples();

    int sampleCount() const { return static_cast<int>(m_samples.size()); }
    double avgFrameTimeMs() const;
    double p99FrameTimeMs() const;
    double latestFrameTimeMs() const;
    double avgFps() const;
    double scaleMaxMs() const;

    void setThemeMode(duoshared::ThemeMode mode);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::deque<double> m_samples;
    duoshared::ThemeMode m_themeMode = duoshared::ThemeMode::Midnight;
};

// ---------------------------------------------------------------------------
// Virtual Library Model & Delegate (P3A + P3B):
//   Backed by indexed SQLite queryGames(), zero GUI-thread scaling or blur.
// ---------------------------------------------------------------------------
class SteamGameListModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role {
        GameIdRole = Qt::UserRole + 1,
        AppIdRole,
        InstalledRole,
        FavoriteRole,
        CompatStatusRole,
        PlaytimeRole,
        SummaryRole,
    };

    explicit SteamGameListModel(SteamLibrary *lib, QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    void setGames(QVector<SteamGameEntry> games);
    void clear();
    const SteamGameEntry *gameAt(int row) const;
    int rowForGameId(const QString &gameId) const;
    void notifyArtworkReady(const QString &gameId);

private:
    SteamLibrary *m_lib = nullptr;
    QVector<SteamGameEntry> m_games;
    QHash<QString, int> m_idToRow;
};

class SteamGameItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit SteamGameItemDelegate(SteamLibrary *lib, QObject *parent = nullptr);

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    SteamLibrary *m_lib = nullptr;
};

// ---------------------------------------------------------------------------
// Touch-Friendly Steam Cloud Conflict Resolution Dialog (DP-1 800x520)
// ---------------------------------------------------------------------------
class CloudConflictDialog : public QDialog {
    Q_OBJECT
    friend class DuoSteamSelfTest;
public:
    explicit CloudConflictDialog(const CloudConflictSummary &summary,
                                 duoshared::ThemeMode themeMode,
                                 QWidget *parent = nullptr);

    SteamCloudManager::ConflictResolution resolution() const { return m_resolution; }

private:
    SteamCloudManager::ConflictResolution m_resolution = SteamCloudManager::ConflictResolution::Cancel;
    QLabel *m_headerLabel = nullptr;
    QLabel *m_localCardBody = nullptr;
    QLabel *m_cloudCardBody = nullptr;
    QPushButton *m_useCloudBtn = nullptr;
    QPushButton *m_keepLocalBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;
};

// ---------------------------------------------------------------------------
// SteamStageWindow (DSI-1 Top Screen 1200x675):
//   Page 0: Hard Login Gate / Live Large QR Stage Card (ZERO internal content when signed out!)
//   Page 1: Browse Hero Showcase (pre-baked 96x54 blurred hero + 250x375 cover, PE auto-profile)
//   Page 2: Active Game Running Telemetry Overlay
//   Page 3: OSK Dock Host (AppId::DuoSteam, restores previous page on undock!)
// ---------------------------------------------------------------------------
class SteamStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoSteamSelfTest;
public:
    explicit SteamStageWindow(SteamLibrary *lib, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);

    // Hard Login Gate & QR presentation (DSI-1)
    void showLoginGate(bool qrActive, const QString &statusText = {}, int remainingSec = -1);
    void setQrChallenge(const QrAuthChallenge &challenge, const QString &statusText, int remainingSec);
    bool isShowingLoginGate() const;

    // Unlocked Browse & Running states
    void showBrowseShowcase(const SteamGameEntry *game, int totalGames, int installedGames,
                            const SteamAccountState &acc, const QString &downloadSummary,
                            const CloudGameState *cloudState = nullptr);
    void updateCloudSyncBadge(quint32 appId, const CloudGameState &state);
    void showRunningOverlay(const SteamGameEntry &game, const RuntimeTelemetry &tel, qint64 elapsedSec);
    void setArtworkPixmap(const QString &gameId, bool hero, const QPixmap &pm);
    void showToast(const QString &text, int durationMs = 2400);

    // OSK docking on DSI-1 while duo-kbd is open on DP-1
    void dockDeckForOsk(QWidget *deckContent);
    void undockDeckFromOsk(QLayout *originalLayout, QWidget *originalParent);
    bool isOskDocked() const;

Q_SIGNALS:
    void windowClosing();
    void hideKeyboardRequested();

protected:
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void buildUi();
    QPixmap renderCoverPlaceholder(const SteamGameEntry *game, const QSize &sz) const;

    SteamLibrary *m_lib = nullptr;
    duoshared::ThemeMode m_themeMode = duoshared::ThemeMode::Midnight;
    QStackedWidget *m_rootStack = nullptr;
    QPointer<QWidget> m_preOskPage;

    // Page 0: Hard QR Login Gate Stage Card
    QWidget *m_gatePage = nullptr;
    QStackedWidget *m_gateStageStack = nullptr;
    QLabel *m_gateStatusLabel = nullptr;
    QrMatrixWidget *m_stageQrWidget = nullptr;
    QLabel *m_stageQrCountdownLabel = nullptr;
    QLabel *m_stageQrStatusLabel = nullptr;

    // Page 1: Browse Hero Showcase (Clean Console-Grade Layout — Zero Stack Jargon!)
    QWidget *m_browsePage = nullptr;
    QLabel *m_accountBadge = nullptr;
    QLabel *m_coverLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_compatBadge = nullptr;
    QLabel *m_testedCueLabel = nullptr;
    QWidget *m_summaryTilesRow = nullptr;
    QLabel *m_installBadge = nullptr;    // Tile 1 primary: Status & Storage
    QLabel *m_storageSubLabel = nullptr; // Tile 1 secondary: Playtime / Download Ready
    QLabel *m_perfPresetLabel = nullptr; // Tile 2 primary: Performance Preset & FPS
    QLabel *m_perfDisplayLabel = nullptr;// Tile 2 secondary: Resolution & Display Mode
    QLabel *m_cloudSyncBadge = nullptr;  // Tile 3 primary: Cloud Saves Status
    QLabel *m_cloudSubLabel = nullptr;   // Tile 3 secondary: Last Sync / Local Detail
    QLabel *m_notesLabel = nullptr;      // Optional 1-2 line plain-English player note

    // Page 2: Active Game Running Status Backdrop
    QWidget *m_runningPage = nullptr;
    QLabel *m_runTitleLabel = nullptr;
    QLabel *m_runBackendLabel = nullptr;
    QLabel *m_runTelemetryLabel = nullptr;

    // Page 3: Interactive OSK Dock Host (AppId::DuoSteam)
    duoshared::DuoOskDockHost *m_oskDock = nullptr;
    duoshared::DuoToastPill *m_toast = nullptr;

    QString m_currentGameId;
    quint32 m_currentAppId = 0;
    bool m_currentGameInstalled = false;
    bool m_currentSessionOnline = false;
    QPixmap m_heroBackdrop;
};

// ---------------------------------------------------------------------------
// SteamDeckWindow (DP-1 Bottom Screen — strictly inside 800x520 zero-clipping!)
// ---------------------------------------------------------------------------
class SteamDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoSteamSelfTest;
public:
    enum DeckTab {
        TabLibrary = 0,
        TabTuning = 1,
        TabDownloads = 2,
        TabSettings = 3,
        TabAccount = 3, // Back-compat alias
        TabInGameTelemetry = 4,
        TabInGameControls = 5,
        TabInGameTrackpad = 6,
    };

    explicit SteamDeckWindow(SteamLibrary *lib,
                             SteamAuthDepotManager *authDepot,
                             SteamStageWindow *stage,
                             QWidget *parent = nullptr);
    ~SteamDeckWindow() override;

    // Builds the exact CLI invocation for /usr/local/bin/duosteam-run v2.0.0
    static QStringList buildRunnerArguments(const SteamGameEntry &game,
                                            const DuoSteamConfig &cfg,
                                            const QString &telemetryFilePath,
                                            const SteamAccountState &acc = {});

    void launchGame(const SteamGameEntry &game);
    void requestLaunchGame(const SteamGameEntry &game);
    void forceExitGame();
    bool isGameRunning() const;
    bool isLockedBehindLoginGate() const;
    bool isOfflineBypassActive() const;
    void setActiveTab(DeckTab tab);

    // Exposes live bridge, cloud manager, dark trackpad & diagnostic log buffer for selftests
    PcInputBridge *inputBridge() const { return m_inputBridge; }
    SteamCloudManager *cloudManager() const { return m_cloudMgr; }
    duoshared::DuoDarkTrackpadOverlay *darkTrackpad() const { return m_darkTrackpad; }
    QString recentLaunchLogs() const;

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);

Q_SIGNALS:
    void quitRequested();
    void windowClosing();
    void gameLaunchStateChanged(bool running, const QString &gameId);

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildRootShell();
    QWidget *createLoginGatePane();
    void ensureMainShellBuilt();
    void ensureTabBuilt(DeckTab tab);
    QWidget *createLibraryPane();
    QWidget *createTuningPane();
    QWidget *createDownloadsPane();
    QWidget *createSettingsPane();
    QWidget *createInGameTelemetryPane();
    QWidget *createInGameControlsPane();
    QWidget *createInGameTrackpadPane();

    // Auth Gate lifecycle
    void syncAuthGateState(bool triggerPostLoginSync = false);
    void updateLoginGateOfflineButton();
    void enterOfflineInstalledMode();
    void returnToLoginGateForSignIn();
    void startQrSignInFlow();
    void cancelQrSignInFlow();
    void updateQrCountdown();
    void handleSignOutCleanup();

    // Theme & Config
    void applyThemeAll();
    void syncConfigBehaviorOnly();
    void updateHeaderMode();

    // Library & Viewport Art
    void refreshLibraryList();
    void requestVisibleRowArtwork();
    void onSelectedGameChanged();
    void updateTelemetryTimerGating();

    // Tuning, PE Auto-Profile, Save Snapshots & Steam Cloud Sync
    void refreshTuningFields();
    void saveCurrentTuningFromUi(bool launchAfter);
    void refreshSnapshotStatusForSelected();
    void refreshCloudStatusForSelected();
    void triggerSaveSnapshotAsync(const SteamGameEntry &game, const QString &reason, bool showToastOnDone);
    void startGameProcess(const SteamGameEntry &game);
    void triggerPostExitCloudSync(const SteamGameEntry &exitedGame);
    void showCloudSyncBanner(const QString &message, int current, int total);
    void hideCloudSyncBanner();
    void refreshCloudSyncActionGating();
    std::unique_ptr<CloudConflictDialog> createCloudConflictDialog(const CloudConflictSummary &summary);
    void presentCloudConflictDialog(quint32 appId, const CloudConflictSummary &summary);
    void showLogsDialog();
    std::unique_ptr<QDialog> createAboutDialog();
    void showAboutDialog();

    // Downloads & Settings
    void refreshDownloadsList();
    void refreshSettingsUi();
    void updateFeasibilityProgressUi(int screened, int total, int unlikelyCount);
    void applyTelemetryVisibility();
    void saveHardwareTestFromUi();

    // Per-Game Live Controller Profile & Button Remapping
    void refreshControlsPane();
    void applyControlsQuickPreset(GamepadFaceLayout preset, bool applyLiveNow);
    void syncControlsGridFromDraft();
    void readControlsDraftFromGrid();
    void applyControlsLive(bool showToast = true);
    void saveControlsForCurrentGame();
    void resetControlsForCurrentGame();
    void openSaveControllerPresetDialog();
    void refreshSavedControllerPresetsCombo();
    QString resolveEffectiveGlobalGamepadLayout() const;
    QString writeCustomGamepadProfileYaml(const QString &gameKey,
                                          const QString &profileTitle,
                                          const QMap<QString, QString> &effectiveMap,
                                          QString *errOut = nullptr) const;
    QString resolveConcreteGamepadProfilePath(const SteamGameEntry &game,
                                              const GameLaunchConfig &cfg,
                                              QString *errOut = nullptr) const;
    bool applyInputPlumberProfileLive(const QString &yamlPath, QString *errOut = nullptr);

    // Telemetry, Hardware Controls & OSK
    void updateLiveTelemetry();
    RuntimeTelemetry sampleSystemTelemetry();
    void resetMangoHudReader();
    void applyDynamicFpsCap(FpsCap cap);
    void readTopScreenBrightness();
    void writeTopScreenBrightness(int percent);
    void readSystemVolumeAsync();
    void writeSystemVolume(int percent);
    void resetInGameIdleTimer();
    void activateDarkTrackpad();
    void onOskVisibilityChanged(bool open);
    void updateHeaderClock();
    void toggleGamemodeHelper(bool on, const QString &layoutOverride = {});
    void releaseHeldInputsSafely();
    void appendLogRing(const QByteArray &chunk);
    void persistLastLogFile(const QString &gameId) const;
    void prewarmPrefixIfEnabled(const SteamGameEntry &game);
    void triggerRealSteamWarmPoolIfNeeded();

    SteamLibrary *m_lib = nullptr;
    SteamAuthDepotManager *m_authDepot = nullptr;
    SteamCloudManager *m_cloudMgr = nullptr;
    SteamStageWindow *m_stage = nullptr;
    PcInputBridge *m_inputBridge = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoScreenInhibitor *m_inhibitor = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    duoshared::DuoDarkTrackpadOverlay *m_darkTrackpad = nullptr;

    // Root deck stack: 0 = Live Deck Container, 1 = OSK Placeholder while Deck docked on DSI-1
    QStackedWidget *m_outerStack = nullptr;
    QVBoxLayout *m_deckContainerLayout = nullptr;
    QWidget *m_deckContainer = nullptr;
    QWidget *m_deckRoot = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;

    // Hard Login Gate Stack inside m_deckRoot:
    //   Page 0: m_loginGatePage (100% QR-only gate, ZERO tabs/header)
    //   Page 1: m_mainShellPage (DuoHeaderBar + lazy tab stack)
    QStackedWidget *m_authStack = nullptr;
    QWidget *m_loginGatePage = nullptr;
    QStackedWidget *m_gateSubStack = nullptr;
    QLabel *m_gateStatusLabel = nullptr;
    QPushButton *m_showQrBtn = nullptr;
    QPushButton *m_playOfflineBtn = nullptr;
    QPushButton *m_gateQuitBtn = nullptr;
    QrMatrixWidget *m_deckQrWidget = nullptr;
    QLabel *m_deckQrStatusLabel = nullptr;
    QLabel *m_deckQrCountdownLabel = nullptr;
    QPushButton *m_refreshQrBtn = nullptr;
    QPushButton *m_cancelQrBtn = nullptr;
    QTimer *m_qrCountdownTimer = nullptr;
    qint64 m_qrExpiresAtEpochMs = 0;
    bool m_offlineBypassActive = false;

    // Main Unlocked Shell (lazily built!)
    QWidget *m_mainShellPage = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    QStackedWidget *m_tabStack = nullptr;
    bool m_mainShellBuilt = false;
    bool m_tabBuilt[7] = {false, false, false, false, false, false, false};
    QWidget *m_tabPlaceholders[7] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    bool m_initialScanTriggered = false;
    bool m_realSteamWarmTriggered = false;

    // Tab 0: Virtual Library
    QPushButton *m_filterAllBtn = nullptr;
    QPushButton *m_filterInstalledBtn = nullptr;
    QPushButton *m_filterFavsBtn = nullptr;
    QPushButton *m_filterLocalBtn = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QTimer *m_searchDebounceTimer = nullptr;
    QTimer *m_artViewportTimer = nullptr;
    QPushButton *m_addExeBtn = nullptr;
    QListView *m_gameView = nullptr;
    SteamGameListModel *m_gameModel = nullptr;
    SteamGameItemDelegate *m_gameDelegate = nullptr;
    QPushButton *m_primaryActionBtn = nullptr;
    QPushButton *m_tuneJumpBtn = nullptr;
    QPushButton *m_favBtn = nullptr;
    QLabel *m_libraryStatusLabel = nullptr;
    QFrame *m_cloudBannerFrame = nullptr;
    QLabel *m_cloudBannerLabel = nullptr;
    QProgressBar *m_cloudBannerProgress = nullptr;
    QFrame *m_offlineBannerFrame = nullptr;
    QPushButton *m_offlineSignInBtn = nullptr;
    QString m_activeFilter = QStringLiteral("all");
    QString m_selectedGameId;
    QString m_lastListQueryKey;
    bool m_lastHideUnlikely = false;

    // Tab 1: Per-Game Tuning & Detail
    QLabel *m_tuningHeaderLabel = nullptr;
    QLabel *m_tuningPePill = nullptr;
    QPushButton *m_verifyGameBtn = nullptr;
    QPushButton *m_viewLogsBtn = nullptr;
    QComboBox *m_cpuCombo = nullptr;
    QLabel *m_cpuLockedLabel = nullptr;
    QComboBox *m_gpuCombo = nullptr;
    QComboBox *m_resCombo = nullptr;
    QComboBox *m_windowModeCombo = nullptr;
    QComboBox *m_fpsCombo = nullptr;
    QComboBox *m_steamModeCombo = nullptr;
    QComboBox *m_exeCombo = nullptr;
    QComboBox *m_faceLayoutCombo = nullptr;
    QLineEdit *m_launchArgsEdit = nullptr;
    QLineEdit *m_envVarsEdit = nullptr;
    DuoToggleCheckBox *m_a73PinCheck = nullptr;
    DuoToggleCheckBox *m_shaderCacheCheck = nullptr;
    DuoToggleCheckBox *m_mangohudCheck = nullptr;
    DuoToggleCheckBox *m_steamlessCheck = nullptr;
    DuoToggleCheckBox *m_drsCheck = nullptr;
    QComboBox *m_testStatusCombo = nullptr;
    QLabel *m_testMetricsLabel = nullptr;
    QLineEdit *m_testNotesEdit = nullptr;
    QPushButton *m_saveTestBtn = nullptr;
    QLabel *m_snapshotStatusLabel = nullptr;
    QLabel *m_cloudStatusLabel = nullptr;
    QPushButton *m_cloudSyncBtn = nullptr;
    QPushButton *m_snapshotNowBtn = nullptr;
    QPushButton *m_restoreSnapBtn = nullptr;
    QPushButton *m_saveTuningBtn = nullptr;
    QPushButton *m_saveLaunchBtn = nullptr;
    QPushButton *m_resetTuningBtn = nullptr;

    // Tab 2: Downloads Queue
    QLabel *m_keepAwakePill = nullptr;
    QLabel *m_downloaderBinPill = nullptr;
    QListWidget *m_downloadList = nullptr;
    QProgressBar *m_activeDlProgress = nullptr;
    QPushButton *m_dlPauseBtn = nullptr;
    QPushButton *m_dlResumeBtn = nullptr;
    QPushButton *m_dlCancelBtn = nullptr;
    QPushButton *m_dlClearBtn = nullptr;

    // Tab 3: Settings & Session (ZERO password / 2FA / WebAPI inputs!)
    QLabel *m_sessionPersonaLabel = nullptr;
    QLabel *m_sessionStatusPill = nullptr;
    QPushButton *m_syncLibBtn = nullptr;
    QPushButton *m_scanFolderBtn = nullptr;
    QPushButton *m_signOutBtn = nullptr;
    QComboBox *m_sdRootCombo = nullptr;
    QLabel *m_storageFreeLabel = nullptr;
    DuoToggleCheckBox *m_useSdCheck = nullptr;
    duoshared::TouchSlider *m_settingsBrightSlider = nullptr;
    QLabel *m_settingsBrightVal = nullptr;
    QPushButton *m_themeToggleBtn = nullptr;
    DuoToggleCheckBox *m_hideUnlikelyCheck = nullptr;
    DuoToggleCheckBox *m_autoScreenSpecsCheck = nullptr;
    QPushButton *m_screenSpecsBtn = nullptr;
    QLabel *m_screenSpecsProgressLabel = nullptr;
    DuoToggleCheckBox *m_autoSleepCheck = nullptr;
    QComboBox *m_autoSleepSecCombo = nullptr;
    QComboBox *m_globalFaceLayoutCombo = nullptr;
    DuoToggleCheckBox *m_hapticsCheck = nullptr;
    DuoToggleCheckBox *m_gamemodeCheck = nullptr;
    DuoToggleCheckBox *m_autoSnapshotCheck = nullptr;
    DuoToggleCheckBox *m_autoSyncCloudCheck = nullptr;
    DuoToggleCheckBox *m_prewarmCheck = nullptr;
    DuoToggleCheckBox *m_telShowGraphCheck = nullptr;
    DuoToggleCheckBox *m_telShowFpsCheck = nullptr;
    DuoToggleCheckBox *m_telShowCpuCheck = nullptr;
    DuoToggleCheckBox *m_telShowGpuCheck = nullptr;
    DuoToggleCheckBox *m_telShowMemCheck = nullptr;
    QPushButton *m_settingsOskBtn = nullptr;
    QPushButton *m_aboutBtn = nullptr;

    // Tab 4: In-Game Telemetry & Tuning
    FrameTimeGraphWidget *m_frameTimeGraph = nullptr;
    QWidget *m_telTilesContainer = nullptr;
    QFrame *m_telFpsCard = nullptr;
    QFrame *m_telCpuCard = nullptr;
    QFrame *m_telGpuCard = nullptr;
    QFrame *m_telRamCard = nullptr;
    QLabel *m_telFpsVal = nullptr;
    QLabel *m_telFpsSub = nullptr;
    QLabel *m_telCpuVal = nullptr;
    QLabel *m_telCpuSub = nullptr;
    QLabel *m_telGpuVal = nullptr;
    QLabel *m_telGpuSub = nullptr;
    QLabel *m_telRamVal = nullptr;
    QProgressBar *m_telRamBar = nullptr;
    QVector<QPushButton *> m_quickFpsBtns;
    duoshared::TouchSlider *m_brightSlider = nullptr;
    QLabel *m_brightValLabel = nullptr;
    duoshared::TouchSlider *m_volSlider = nullptr;
    QLabel *m_volValLabel = nullptr;
    QLabel *m_activeGameBanner = nullptr;
    QPushButton *m_telLogsBtn = nullptr;
    QPushButton *m_darkTrackpadBtn = nullptr;
    QPushButton *m_forceExitBtn = nullptr;

    // Tab 5: In-Game Controls & Per-Game Button Remapper
    QLabel *m_ctrlStatusLabel = nullptr;
    QComboBox *m_ctrlSavedProfileCombo = nullptr;
    QPushButton *m_ctrlSavePresetBtn = nullptr;
    QPushButton *m_ctrlPresetGlobalBtn = nullptr;
    QPushButton *m_ctrlPresetLabelsBtn = nullptr;
    QPushButton *m_ctrlPresetXboxBtn = nullptr;
    QPushButton *m_ctrlPresetSwapABBtn = nullptr;
    QHash<QString, QComboBox *> m_ctrlButtonCombos;
    QHash<QString, QLabel *> m_ctrlButtonLabels;
    QPushButton *m_ctrlApplyLiveBtn = nullptr;
    QPushButton *m_ctrlSaveGameBtn = nullptr;
    QPushButton *m_ctrlResetBtn = nullptr;
    GamepadFaceLayout m_ctrlDraftLayout = GamepadFaceLayout::GlobalDefault;
    QMap<QString, QString> m_ctrlDraftCustomMap;
    QString m_ctrlDraftProfileName;
    bool m_ctrlSyncingUi = false;

    // Tab 6: In-Game Trackpad & Hotkey Macros
    PcTrackpadWidget *m_trackpadWidget = nullptr;
    QPushButton *m_lClickBtn = nullptr;
    QPushButton *m_mClickBtn = nullptr;
    QPushButton *m_rClickBtn = nullptr;
    QStackedWidget *m_macroPages = nullptr;
    QPushButton *m_macroPageToggleBtn = nullptr;
    QVector<QPushButton *> m_macroButtons;
    QLabel *m_macroFeedbackLabel = nullptr;
    QPushButton *m_trackpadDarkBtn = nullptr;

    // Active game process, PGID, 64 KB diagnostic ring buffer & timers
    QPointer<QProcess> m_gameProc;
    QPointer<QProcess> m_volQueryProc;
    qint64 m_runningGamePid = 0;
    bool m_gamemodeActiveByUs = false;
    bool m_forceExitRequested = false;
    SteamGameEntry m_runningGame;
    QString m_runningPrefixDir;
    QByteArray m_logRingBuffer;
    QString m_liveTelemetryFile;
    QString m_mangohudCsvPath;
    qint64 m_mangohudReadOffset = 0;
    int m_mangohudFpsCol = 0;
    int m_mangohudFtCol = 1;
    bool m_mangohudHeaderParsed = false;
    QVector<double> m_sessionFrameTimesMs;
    struct LastSessionMetrics {
        double avgFps = 0.0;
        double avgFrameMs = 0.0;
        double p99FrameMs = 0.0;
        QString profile;
        qint64 epochMs = 0;
    };
    QHash<QString, LastSessionMetrics> m_lastSessionMetrics;
    QElapsedTimer m_sessionTimer;
    QTimer *m_telemetryTimer = nullptr;
    QTimer *m_clockTimer = nullptr;
    QTimer *m_idleDarkTimer = nullptr;
    double m_darkScrollAccum = 0.0;
    int m_cachedBrightnessPct = 75;
    int m_cachedVolumePct = 70;
    bool m_dualScreen = true;
    bool m_destroying = false;
    bool m_pendingLaunchActive = false;
    SteamGameEntry m_pendingLaunchGame;
    SteamCloudManager::SyncMode m_activeCloudSyncMode = SteamCloudManager::SyncMode::Manual;
    QPointer<CloudConflictDialog> m_activeConflictDialog;
};

} // namespace duosteam
