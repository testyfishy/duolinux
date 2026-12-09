#pragma once

#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "libretro_host.h"
#include "port_manager.h"
#include "retro_gl_canvas.h"
#include "retroid_library.h"
#include "romm_client.h"
#include "romm_download_manager.h"
#include "romm_sync_manager.h"

#include <QElapsedTimer>
#include <QPointer>
#include <QProcess>
#include <QProcessEnvironment>
#include <QVector>
#include <QWidget>

#include <deque>
#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QDialog;
class QFrame;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTimer;
class QUdpSocket;
class QVBoxLayout;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
class DuoOskWatcher;
class DuoScreenInhibitor;
class DuoToastPill;
class TouchSlider;
} // namespace duoshared

namespace duoretroid {

// ---------------------------------------------------------------------------
// Horizontal Live Frame-Time Graph Widget (DP-1 Companion Deck & NDS Perf Drawer):
//   Matches DuoSteam's visual language: 200-sample rolling curve, 16.7ms (60fps)
//   & 33.3ms (30fps) dashed target guides, 0-50ms auto-scaling to 66.7ms,
//   emerald/amber/crimson spike coloring, and live Now / Avg / p99 stats.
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
    duoshared::ThemeMode m_themeMode = duoshared::ThemeMode::SoftDark;
    QElapsedTimer m_repaintClock;
};

struct StandaloneLaunchPlan {
    QString program;
    QStringList args;
    QProcessEnvironment env;
    QString mangohudDir;
};

class RetroidStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoRetroidSelfTest;
public:
    explicit RetroidStageWindow(RetroidLibrary *lib, QWidget *parent = nullptr);

    void applyAppearance(FrontendThemePreset preset, const QString &colorTheme, const QString &accentHex);
    void showBrowseShowcase(const RomEntry *rom,
                            const SystemSpec *sys,
                            const QVector<SaveSlotInfo> &slots,
                            const RommDownloadJob *activeJob = nullptr);
    void showEmptyShowcase(const SystemSpec *sys, int totalRoms);
    void showGameStage(bool dualScreen, bool swapped, ShaderPreset shader);
    void showToast(const QString &text, int durationMs = 2200);

    RetroGlCanvas *gameCanvas() const { return m_gameCanvas; }
    bool isShowingGame() const;

Q_SIGNALS:
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    RetroidLibrary *m_lib = nullptr;
    QStackedWidget *m_rootStack = nullptr;

    // Browse Showcase (Page 0)
    QWidget *m_browsePage = nullptr;
    QFrame *m_heroCard = nullptr;
    QLabel *m_boxArtLabel = nullptr;
    QLabel *m_sysBadgeLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_metaLabel = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QLabel *m_engineSpecLabel = nullptr;
    QProgressBar *m_dlProgressBar = nullptr;
    QFrame *m_slotsStrip = nullptr;
    QVector<QLabel *> m_slotPreviews;
    QLabel *m_themeTagLabel = nullptr;

    // Gameplay Stage (Page 1)
    RetroGlCanvas *m_gameCanvas = nullptr;
    duoshared::DuoToastPill *m_toast = nullptr;

    FrontendThemePreset m_preset = FrontendThemePreset::CocoonDual;
    QString m_colorTheme = QStringLiteral("softdark");
    QString m_accentHex = QStringLiteral("#22D3EE");
    QPixmap m_heroBackdrop;

    void buildUi();
    QPixmap renderSystemPlaceholder(const SystemSpec *sys, const QString &title, const QSize &sz) const;
};

class RetroidDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoRetroidSelfTest;
public:
    enum DeckTab {
        TabLibrary = 0,
        TabCores = 1,
        TabSettings = 2,
        TabPlaying = 3,
    };

    explicit RetroidDeckWindow(RetroidLibrary *lib, RetroidStageWindow *stage, QWidget *parent = nullptr);
    ~RetroidDeckWindow() override;

    void launchRom(const RomEntry &rom, const QString &explicitCoreOverride = {});
    void stopActiveGame();
    void setRunAheadOverride(bool enabled);
    bool loadBenchStateFile(const QString &statePath);
    bool isActiveGameDualScreen() const;
    HostFrameStats liveHostStats() const { return m_host ? m_host->latestStats() : HostFrameStats{}; }
    bool isGamemodeActive() const { return m_gamemodeActive; }

    // Testable standalone CLI argument builder (dolphin-duo, ps2-duo, vita3k-duo, raw fallbacks)
    static QStringList buildStandaloneArgs(const QString &emuBin, const RomEntry &rom);

    // Testable standalone launch wrapper builder (Cortex-A73 taskset/uclamp + Turnip/Freedreno + MangoHud CSV)
    static StandaloneLaunchPlan buildStandaloneLaunchPlan(const QString &emuBin,
                                                          const QStringList &emuArgs,
                                                          const RomEntry &rom,
                                                          const SystemSpec &sys,
                                                          const RetroidConfig &cfg,
                                                          bool gamemodeOwned,
                                                          const QString &mangohudDir,
                                                          const QString &tasksetBin = {},
                                                          const QString &uclampsetBin = {},
                                                          const QString &mangohudBin = {},
                                                          const QProcessEnvironment &baseEnv = QProcessEnvironment::systemEnvironment());

    // Testable RetroArch --appendconfig generator (fixes 1728x3072 DSI-1 portrait-overscan swapchain bug)
    static QString buildRetroArchAppendConfig(const QString &videoDriver,
                                              bool rewindEnabled,
                                              const QString &biosDir,
                                              const QString &coreOptDir,
                                              const QString &saveDir,
                                              const QString &stateDir);

    // Ingests new samples from a MangoHud v0.7.x CSV file or output_folder directory
    QVector<double> ingestMangoHudCsv(const QString &dirOrFilePath, qint64 minEpochSec = 0);

    // Optional hook for isolated selftests to assert exact balanced RAII duo-gamemode-ctl on/off calls
    void setGamemodeHookForTest(std::function<void(bool)> hook) { m_gamemodeHook = std::move(hook); }

    // RomM 5.4.1 integration controllers
    RommClient *rommClient() const { return m_rommClient; }
    RommDownloadManager *rommDownloads() const { return m_rommDownloads; }
    RommSyncManager *rommSync() const { return m_rommSync; }
    void reconfigureRomm();
    void syncRommCatalog(bool forceFull = false, std::function<void(bool, const QString &)> cb = {});
    std::unique_ptr<QDialog> createRommSettingsDialog();
    std::unique_ptr<QDialog> createPortSettingsDialog(const RomEntry &rom);
    PortSettings portSettingsForSlug(const QString &slug) const;
    void savePortSettingsForSlug(const QString &slug, const PortSettings &ps);
    void enterPortCompanionViewForTest(const RomEntry &rom, const PortSpec &spec, const PortSettings &ps);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);

Q_SIGNALS:
    void quitRequested();
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    RetroidLibrary *m_lib = nullptr;
    RetroidStageWindow *m_stage = nullptr;
    LibretroHost *m_host = nullptr;
    RetroidConfig m_cfg;

    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoScreenInhibitor *m_inhibitor = nullptr;
    duoshared::DuoSqliteStore m_rommStore;
    RommClient *m_rommClient = nullptr;
    RommDownloadManager *m_rommDownloads = nullptr;
    RommSyncManager *m_rommSync = nullptr;
    QPointer<QProcess> m_standaloneProc;
    QUdpSocket *m_raUdp = nullptr;
    bool m_retroArchIpcActive = false;
    int m_raCurrentSlot = 0;

    // Root Deck Stack: 0 = Main Tabs (Library/Cores/Settings/Pod), 1 = Full-Bleed DS Bottom Touch
    QStackedWidget *m_rootStack = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    QStackedWidget *m_tabStack = nullptr;

    // Tab 0: Library Browse Deck
    QHBoxLayout *m_sysChipLayout = nullptr;
    QVector<QPushButton *> m_sysChipBtns;
    QString m_activeSystemId = QStringLiteral("all");
    bool m_favsOnly = false;
    LibrarySourceFilter m_sourceFilter = LibrarySourceFilter::All;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_sourceFilterBtn = nullptr;
    QPushButton *m_rommSyncBtn = nullptr;
    QFrame *m_offlineBanner = nullptr;
    QLabel *m_offlineBannerLabel = nullptr;
    QPushButton *m_offlineRetryBtn = nullptr;
    QListWidget *m_gameList = nullptr;
    QVector<RomEntry> m_visibleRoms;
    QLabel *m_libStatusLabel = nullptr;
    QPushButton *m_evictBtn = nullptr;
    QPushButton *m_portCfgBtn = nullptr;
    QPushButton *m_syncRomSaveBtn = nullptr;
    QPushButton *m_favBtn = nullptr;
    QPushButton *m_playBtn = nullptr;

    // Tab 1: Cores & BIOS & Downloads
    QStackedWidget *m_mgmtStack = nullptr;
    QPushButton *m_coresTabBtn = nullptr;
    QPushButton *m_biosTabBtn = nullptr;
    QPushButton *m_downloadsTabBtn = nullptr;
    QListWidget *m_coreList = nullptr;
    QListWidget *m_biosList = nullptr;
    QListWidget *m_downloadsList = nullptr;
    QLabel *m_mgmtStatusLabel = nullptr;
    QLabel *m_dlStatusLabel = nullptr;
    QPushButton *m_downloadCoreBtn = nullptr;
    QPushButton *m_rommBiosBtn = nullptr;
    QPushButton *m_dlPauseResumeBtn = nullptr;
    QPushButton *m_dlCancelBtn = nullptr;
    QPushButton *m_dlEvictBtn = nullptr;

    // Tab 2: Settings
    QComboBox *m_themePresetCombo = nullptr;
    QComboBox *m_colorThemeCombo = nullptr;
    QComboBox *m_shaderCombo = nullptr;
    QComboBox *m_perfModeCombo = nullptr;
    QCheckBox *m_showGraphCheck = nullptr;
    QCheckBox *m_showMetricsCheck = nullptr;
    QCheckBox *m_runAheadCheck = nullptr;
    QCheckBox *m_autoDimCheck = nullptr;
    QCheckBox *m_rewindCheck = nullptr;
    QCheckBox *m_hapticsCheck = nullptr;
    QLineEdit *m_extraRootEdit = nullptr;
    QLineEdit *m_raUserEdit = nullptr;
    QPushButton *m_rommSettingsBtn = nullptr;
    QPushButton *m_aboutBtn = nullptr;
    QLabel *m_settingsStatusLabel = nullptr;

    // Tab 3: In-Game Live Companion Pod (Single-Screen & Standalone)
    QLabel *m_podTitleLabel = nullptr;
    QLabel *m_podTelemetryLabel = nullptr;
    FrameTimeGraphWidget *m_podFrameTimeGraph = nullptr;
    QWidget *m_podMetricsRow = nullptr;
    QLabel *m_metricFpsLbl = nullptr;
    QLabel *m_metricCpuLbl = nullptr;
    QLabel *m_metricGpuLbl = nullptr;
    QLabel *m_metricRamLbl = nullptr;
    QStackedWidget *m_podBodyStack = nullptr;
    QPushButton *m_podSaveModeBtn = nullptr;
    QPushButton *m_podLoadModeBtn = nullptr;
    bool m_podSaveMode = true;
    QVector<QPushButton *> m_slotBtns;
    QPushButton *m_podPauseBtn = nullptr;
    QPushButton *m_podFfBtn = nullptr;
    QPushButton *m_podRewindBtn = nullptr;
    QPushButton *m_podShaderBtn = nullptr;
    // Recompiled Port Companion Sub-View (DP-1 <= 800x520)
    QPushButton *m_portScaleBtn = nullptr;
    QPushButton *m_portCapBtn = nullptr;
    QPushButton *m_portApplyBtn = nullptr;
    QPushButton *m_portSyncSaveBtn = nullptr;
    QPushButton *m_portCardToggleBtn = nullptr;
    QStackedWidget *m_portInfoStack = nullptr;
    QGridLayout *m_portControlsGrid = nullptr;
    QLabel *m_portSaveStatusLbl = nullptr;
    QLabel *m_portCardArtLbl = nullptr;
    QLabel *m_portCardMetaLbl = nullptr;
    QLabel *m_portCardSummaryLbl = nullptr;
    duoshared::TouchSlider *m_podBrightSlider = nullptr;
    duoshared::TouchSlider *m_podVolSlider = nullptr;
    int m_selectedSlot = 0;

    // Mode 1: Full-Bleed Nintendo DS Bottom Screen + Narrow Toolbar + Perf Drawer + Slide-Over Quick Menu
    QWidget *m_dsContainer = nullptr;
    QVBoxLayout *m_dsLayout = nullptr;
    QWidget *m_dsToolbar = nullptr;
    QLabel *m_dsToolbarStatsLbl = nullptr;
    QPushButton *m_dsPerfToggleBtn = nullptr;
    QPushButton *m_dsMenuBtn = nullptr;
    RetroGlCanvas *m_dsBottomCanvas = nullptr;
    RetroGlCanvas *ensureDsBottomCanvas();
    QFrame *m_dsPerfDrawer = nullptr;
    FrameTimeGraphWidget *m_dsFrameTimeGraph = nullptr;
    QLabel *m_dsDrawerMetricsLbl = nullptr;
    QFrame *m_dsQuickOverlay = nullptr;
    bool m_dsSwapped = false;

    // IPS LCD Backlight-Off Auto-Sleep Shield (0/255 backlight, first tap wakes without clicking!)
    QWidget *m_sleepShield = nullptr;
    QTimer *m_inGameIdleTimer = nullptr;
    bool m_deckAsleep = false;
    int m_savedBottomBacklight = 255;

    // RAII duo-gamemode ownership + MangoHud v0.7.x CSV tailer + telemetry timers
    bool m_gamemodeActive = false;
    std::function<void(bool)> m_gamemodeHook;
    QString m_mangohudDir;
    QString m_mangohudCsvPath;
    qint64 m_mangohudReadOffset = 0;
    qint64 m_standaloneLaunchEpochSec = 0;
    int m_mangohudFpsCol = 0;
    int m_mangohudFtCol = 1;
    bool m_mangohudHeaderParsed = false;

    QTimer *m_telemetryTimer = nullptr;
    QTimer *m_headerClockTimer = nullptr;
    QElapsedTimer m_sessionTimer;
    QString m_activeRomId;
    QString m_activeSystemIdPlaying;
    QString m_activeSessionStartIso;
    QString m_activeEmulatorName;
    RomEntry m_activeRomCopy;
    ShaderPreset m_activeShader = ShaderPreset::SharpBilinear;
    double m_lastFps = 0.0;
    double m_lastFrameMs = 0.0;
    bool m_portPlayingActive = false;
    QString m_activePortSlug;
    QString m_activePortBackendLabel;
    int m_portLastDraws = 0;
    int m_portLastGpuLoadPct = -1;
    QByteArray m_portStdoutBuf;
    QFile m_portLogFile;

    void buildUi();
    QWidget *createLibraryPane();
    QWidget *createCoresBiosPane();
    QWidget *createSettingsPane();
    QWidget *createCompanionPodPane();
    QWidget *createDsTouchPane();
    std::unique_ptr<QDialog> createAboutDialog();
    void showAboutDialog();
    void showRommSettingsDialog();
    void showPortSettingsDialog(const RomEntry &rom);
    void populatePortCompanion(const RomEntry &rom, const PortSpec &spec, const PortSettings &ps, const QString &gptkPath = {});
    void launchPortGame(const RomEntry &rom, const SystemSpec &sys);
    void ingestPortTelemetryBytes(const QByteArray &chunk);
    void refreshDownloadsList();
    void updateOfflineBanner();
    void fetchMissingBiosFromRomm();
    void triggerPrimaryActionForSelectedRom();
    void launchRomResolved(const RomEntry &rom, const QString &explicitCoreOverride);

    void applyThemeAll();
    void rebuildSystemChips();
    void refreshGameGrid();
    void refreshCoresAndBios();
    void refreshCompanionSlots();
    void selectSystem(const QString &systemId, bool favsOnly = false);
    void cycleSystem(int delta);
    void onSelectedRomChanged();

    void launchEmbeddedCore(const QString &corePath, const RomEntry &rom, const SystemSpec &sys);
    void launchRetroArchVulkan(const QString &corePath, const RomEntry &rom, const SystemSpec &sys);
    void launchStandaloneEmulator(const QString &emuBin, const RomEntry &rom, const SystemSpec &sys);
    void sendRetroArchCmd(const QByteArray &cmd);
    void selectRetroArchSlot(int slot);

    void setDeckSleep(bool asleep);
    void resetInGameIdleTimer();
    void toggleDsQuickOverlay();
    void toggleDsPerfDrawer();
    void positionDsOverlays();
    void cycleActiveShader();
    void handleHotkey(const QString &action);
    void readTopScreenBrightness();
    void writeTopScreenBrightness(int percent);
    void applyTelemetryVisibility();
    void pushFrameTimeSamples(const QVector<double> &samplesMs);
    void resetMangoHudReader();
    bool acquireGamemodeForSystem(const QString &systemId);
    void releaseGamemode();
    void updateTelemetryStrip();
    void updateHeaderTelemetry();
    void handleKeyInput(int qtKey, bool pressed);
};

} // namespace duoretroid
