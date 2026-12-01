#pragma once

#include "duo_dark_trackpad.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "pc_input_bridge.h"
#include "steam_auth_depot.h"
#include "steam_library.h"
#include "steam_models.h"

#include <QElapsedTimer>
#include <QPixmap>
#include <QPointer>
#include <QProcess>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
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

class SteamStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoSteamSelfTest;
public:
    explicit SteamStageWindow(SteamLibrary *lib, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void showBrowseShowcase(const SteamGameEntry *game, int totalGames, int installedGames,
                            const SteamAccountState &acc, const QString &downloadSummary);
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
    QPixmap makeBlurredHeroBackdrop(const QPixmap &src) const;

    SteamLibrary *m_lib = nullptr;
    duoshared::ThemeMode m_themeMode = duoshared::ThemeMode::Amoled;
    QStackedWidget *m_rootStack = nullptr;

    // Page 0: Browse Hero Showcase
    QWidget *m_browsePage = nullptr;
    QLabel *m_compatBadge = nullptr;
    QLabel *m_installBadge = nullptr;
    QLabel *m_accountBadge = nullptr;
    QLabel *m_coverLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_metaLabel = nullptr;
    QLabel *m_backendSpecLabel = nullptr;
    QLabel *m_notesLabel = nullptr;
    QLabel *m_footerHintLabel = nullptr;

    // Page 1: Active Game Launching / Running Status Backdrop
    QWidget *m_runningPage = nullptr;
    QLabel *m_runTitleLabel = nullptr;
    QLabel *m_runBackendLabel = nullptr;
    QLabel *m_runTelemetryLabel = nullptr;
    QLabel *m_runHintLabel = nullptr;

    // Page 2: Interactive OSK Dock Host
    duoshared::DuoOskDockHost *m_oskDock = nullptr;
    duoshared::DuoToastPill *m_toast = nullptr;

    QString m_currentGameId;
    QPixmap m_blurredHero;
};

class SteamDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoSteamSelfTest;
public:
    enum DeckTab {
        TabLibrary = 0,
        TabTuning = 1,
        TabDownloads = 2,
        TabAccount = 3,
        TabInGameTelemetry = 4,
        TabInGameTrackpad = 5,
    };

    explicit SteamDeckWindow(SteamLibrary *lib,
                             SteamAuthDepotManager *authDepot,
                             SteamStageWindow *stage,
                             QWidget *parent = nullptr);
    ~SteamDeckWindow() override;

    // Builds the exact CLI invocation for /usr/local/bin/duosteam-run
    static QStringList buildRunnerArguments(const SteamGameEntry &game,
                                            const DuoSteamConfig &cfg,
                                            const QString &telemetryFilePath);

    void launchGame(const SteamGameEntry &game);
    void forceExitGame();
    bool isGameRunning() const;
    void setActiveTab(DeckTab tab);

    // Exposes live bridge & dark trackpad for selftest verification
    PcInputBridge *inputBridge() const { return m_inputBridge; }
    duoshared::DuoDarkTrackpadOverlay *darkTrackpad() const { return m_darkTrackpad; }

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
    void buildUi();
    QWidget *createLibraryPane();
    QWidget *createTuningPane();
    QWidget *createDownloadsPane();
    QWidget *createAccountPane();
    QWidget *createInGameTelemetryPane();
    QWidget *createInGameTrackpadPane();

    void applyThemeAll();
    void updateHeaderMode();
    void refreshLibraryList();
    void refreshTuningFields();
    void refreshDownloadsList();
    void refreshAccountUi();
    void onSelectedGameChanged();
    void saveCurrentTuningFromUi(bool launchAfter);
    void updateLiveTelemetry();
    RuntimeTelemetry sampleSystemTelemetry() const;
    void applyDynamicFpsCap(FpsCap cap);
    void readTopScreenBrightness();
    void writeTopScreenBrightness(int percent);
    void readSystemVolume();
    void writeSystemVolume(int percent);
    void resetInGameIdleTimer();
    void activateDarkTrackpad();
    void onOskVisibilityChanged(bool open);
    void updateHeaderClock();
    void toggleGamemodeHelper(bool on);

    SteamLibrary *m_lib = nullptr;
    SteamAuthDepotManager *m_authDepot = nullptr;
    SteamStageWindow *m_stage = nullptr;
    PcInputBridge *m_inputBridge = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoScreenInhibitor *m_inhibitor = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    duoshared::DuoDarkTrackpadOverlay *m_darkTrackpad = nullptr;

    // Root deck stack: 0 = Live Deck Content, 1 = OSK Placeholder while Deck docked on DSI-1
    QStackedWidget *m_outerStack = nullptr;
    QVBoxLayout *m_deckContainerLayout = nullptr;
    QWidget *m_deckContainer = nullptr;
    QWidget *m_deckRoot = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;

    duoshared::DuoHeaderBar *m_header = nullptr;
    QStackedWidget *m_tabStack = nullptr;

    // Tab 0: Library
    QPushButton *m_filterAllBtn = nullptr;
    QPushButton *m_filterInstalledBtn = nullptr;
    QPushButton *m_filterFavsBtn = nullptr;
    QPushButton *m_filterLocalBtn = nullptr;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_addExeBtn = nullptr;
    QListWidget *m_gameList = nullptr;
    QPushButton *m_primaryActionBtn = nullptr;
    QPushButton *m_tuneJumpBtn = nullptr;
    QPushButton *m_favBtn = nullptr;
    QLabel *m_libraryStatusLabel = nullptr;
    QString m_activeFilter = QStringLiteral("all");
    QVector<SteamGameEntry> m_visibleGames;
    QString m_selectedGameId;

    // Tab 1: Per-Game Tuning
    QLabel *m_tuningHeaderLabel = nullptr;
    QComboBox *m_cpuCombo = nullptr;
    QComboBox *m_gpuCombo = nullptr;
    QComboBox *m_resCombo = nullptr;
    QComboBox *m_fpsCombo = nullptr;
    QComboBox *m_steamModeCombo = nullptr;
    QLineEdit *m_launchArgsEdit = nullptr;
    QCheckBox *m_a73PinCheck = nullptr;
    QCheckBox *m_shaderCacheCheck = nullptr;
    QLabel *m_prefixInfoLabel = nullptr;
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

    // Tab 3: Steam Account & Settings
    QLabel *m_authStatePill = nullptr;
    QLineEdit *m_userEdit = nullptr;
    QLineEdit *m_passEdit = nullptr;
    QLineEdit *m_steamIdEdit = nullptr;
    QLineEdit *m_apiKeyEdit = nullptr;
    QLineEdit *m_guardCodeEdit = nullptr;
    QPushButton *m_signInBtn = nullptr;
    QPushButton *m_qrAuthBtn = nullptr;
    QPushButton *m_submitGuardBtn = nullptr;
    QPushButton *m_syncLibBtn = nullptr;
    QPushButton *m_signOutBtn = nullptr;
    QLabel *m_authPromptLabel = nullptr;
    QCheckBox *m_autoSleepCheck = nullptr;
    QCheckBox *m_hapticsCheck = nullptr;
    QCheckBox *m_gamemodeCheck = nullptr;
    QPushButton *m_scanFolderBtn = nullptr;
    QPushButton *m_accountOskBtn = nullptr;

    // Tab 4: In-Game Telemetry & Tuning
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
    QPushButton *m_darkTrackpadBtn = nullptr;
    QPushButton *m_jumpTrackpadBtn = nullptr;
    QPushButton *m_forceExitBtn = nullptr;

    // Tab 5: In-Game Trackpad & Hotkey Macros
    PcTrackpadWidget *m_trackpadWidget = nullptr;
    QPushButton *m_lClickBtn = nullptr;
    QPushButton *m_rClickBtn = nullptr;
    QLabel *m_uinputStatusLabel = nullptr;
    QVector<QPushButton *> m_macroButtons;
    QLabel *m_macroFeedbackLabel = nullptr;
    QPushButton *m_trackpadDarkBtn = nullptr;

    // Active game process & timers
    QPointer<QProcess> m_gameProc;
    SteamGameEntry m_runningGame;
    QString m_liveTelemetryFile;
    QElapsedTimer m_sessionTimer;
    QTimer *m_telemetryTimer = nullptr;
    QTimer *m_clockTimer = nullptr;
    QTimer *m_idleDarkTimer = nullptr;
    bool m_dualScreen = true;
};

} // namespace duosteam
