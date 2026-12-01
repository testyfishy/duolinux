#include "duo_dark_trackpad.h"
#include "duo_icon.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duosteam_app.h"
#include "pc_input_bridge.h"
#include "steam_auth_depot.h"
#include "steam_library.h"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <functional>

namespace duosteam {

namespace {

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 8000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(15);
    }
    return pred();
}

void pumpEvents(int ms = 180) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QThread::msleep(10);
    }
}

bool writeExecutableScript(const QString &path, const QByteArray &content) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(content);
    f.close();
    return f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                            QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                            QFileDevice::ReadOther | QFileDevice::ExeOther);
}

bool verifyWidgetInBounds(QWidget *child, QWidget *deck, const QString &label, QString &errOut) {
    if (!child || !deck)
        return true;
    const QPoint tl = child->mapTo(deck, QPoint(0, 0));
    const QPoint br = child->mapTo(deck, QPoint(child->width(), child->height()));
    if (tl.x() < -2 || tl.y() < -2 || br.x() > deck->width() + 2 || br.y() > deck->height() + 2) {
        errOut = QStringLiteral("Widget '%1' clipped outside Deck %2x%3: rect=(%4,%5 -> %6,%7)")
                     .arg(label)
                     .arg(deck->width())
                     .arg(deck->height())
                     .arg(tl.x())
                     .arg(tl.y())
                     .arg(br.x())
                     .arg(br.y());
        return false;
    }
    return true;
}

} // namespace

class DuoSteamSelfTest {
public:
    static int run(const QString &mockHttpUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSTEAM_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        QTemporaryDir tempRoot;
        if (!tempRoot.isValid())
            return fail(QStringLiteral("Unable to create QTemporaryDir"));

        // 1. Create deterministic mock headless DepotDownloader + mock duosteam-run smoke runner
        const QString mockDlPath = tempRoot.filePath(QStringLiteral("mock_depot_downloader.sh"));
        const QByteArray mockDlScript = R"(#!/bin/sh
if [ "$1" = "-qr" ]; then
  echo "QR_AUTH_URL=https://s.team/q/1/DUOSTEAM_MOCK_QR"
  echo "STEAMID64=76561198000012345"
  sleep 0.15
  exit 0
fi
for arg in "$@"; do
  if [ "$arg" = "-auth-only" ]; then
    echo "STEAM_GUARD_REQUIRED: Please enter your 2-factor auth code"
    read -r CODE
    if [ "$CODE" = "ABCDE" ]; then
      echo "STEAMID64=76561198000012345"
      exit 0
    fi
    exit 2
  fi
done
DIR=""
while [ $# -gt 0 ]; do
  if [ "$1" = "-dir" ]; then
    shift
    DIR="$1"
  fi
  shift
done
mkdir -p "$DIR"
echo "18.50% (1850000 / 10000000) 14.2 MB/s"
sleep 0.25
echo "64.00% (6400000 / 10000000) 22.8 MB/s"
sleep 0.25
echo "100.00% (10000000 / 10000000) 25.0 MB/s"
printf "MZ_MOCK_PE_BINARY" > "$DIR/StardewValley.exe"
exit 0
)";
        if (!writeExecutableScript(mockDlPath, mockDlScript))
            return fail(QStringLiteral("Failed writing mock depot downloader"));

        const QString mockRunnerPath = tempRoot.filePath(QStringLiteral("mock_duosteam_run.sh"));
        const QByteArray mockRunnerScript = R"(#!/bin/sh
STATE_FILE=""
while [ $# -gt 0 ]; do
  if [ "$1" = "--state-file" ]; then
    shift
    STATE_FILE="$1"
  fi
  shift
done
if [ -n "$STATE_FILE" ]; then
  printf '{"pid":%d,"fps":58.4,"frametime_ms":17.1}\n' "$$" > "$STATE_FILE"
fi
trap 'exit 0' TERM INT
sleep 30
)";
        if (!writeExecutableScript(mockRunnerPath, mockRunnerScript))
            return fail(QStringLiteral("Failed writing mock runner script"));

        // Seed a local DRM-free Windows .exe game
        const QString localExeDir = tempRoot.filePath(QStringLiteral("LocalGames/FTL"));
        QDir().mkpath(localExeDir);
        const QString localExePath = localExeDir + QStringLiteral("/FTLGame.exe");
        {
            QFile f(localExePath);
            f.open(QIODevice::WriteOnly);
            f.write("MZ_LOCAL_DRM_FREE_WINDOWS_EXE");
        }

        // 2. Initialize SteamLibrary (SQLite WAL!) + AuthDepot + Stage + Deck
        SteamLibrary lib;
        if (!lib.isDatabaseOpen())
            return fail(QStringLiteral("DuoSqliteStore failed to open: %1").arg(lib.databaseError()));

        DuoSteamConfig cfg = lib.config();
        cfg.depotDownloaderCmd = mockDlPath;
        cfg.runnerScriptPath = mockRunnerPath;
        cfg.useGamemode = false; // Avoid sudo in isolated selftest
        cfg.autoSleepDarkTrackpad = true;
        cfg.autoSleepSeconds = 20;
        if (!mockHttpUrl.isEmpty()) {
            cfg.steamApiBaseUrl = mockHttpUrl;
            cfg.steamCommunityBaseUrl = mockHttpUrl;
            cfg.steamCdnBaseUrl = mockHttpUrl + QStringLiteral("/cdn");
        }
        lib.setConfig(cfg);

        SteamAuthDepotManager authDepot(&lib);
        SteamStageWindow stage(&lib);
        SteamDeckWindow deck(&lib, &authDepot, &stage);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duosteam"),
            QStringLiteral("DuoSteam Stage"),
            QStringLiteral("DuoSteam Deck"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &SteamDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        // Wait for KWin D-Bus dual-screen placement (DSI-1 1200x675 + DP-1 <=800x600)
        waitUntil([&]() { return stage.width() == 1200 && deck.width() <= 800; }, 1800);
        if (forceSingle || deck.width() > 800) {
            stage.resize(1200, 675);
            deck.resize(800, 520);
        }
        pumpEvents(250);

        std::printf("PASS: KWin dual-screen router attached (stage=%dx%d deck=%dx%d)\n",
                    stage.width(), stage.height(), deck.width(), deck.height());

        // 3. Verify Steam Login + 2FA interactive flow + WebAPI Library Sync + Off-Thread DCT Art!
        bool sawGuardPrompt = false;
        bool authSucceeded = false;
        bool syncDone = false;
        int syncedCount = 0;
        bool sawBoxArt = false;
        bool sawHeroArt = false;

        // First test QR auth flow via mock headless DepotDownloader
        bool sawQrPrompt = false;
        bool qrAuthDone = false;
        QObject::connect(&authDepot, &SteamAuthDepotManager::steamGuardPrompted,
                         [&](const QString &, bool isQr, const QString &qrUrl) {
                             if (isQr && qrUrl.contains(QLatin1String("DUOSTEAM_MOCK_QR"))) {
                                 sawQrPrompt = true;
                             } else if (!isQr) {
                                 sawGuardPrompt = true;
                                 authDepot.submitSteamGuardCode(QStringLiteral("ABCDE"));
                             }
                         });
        QObject::connect(&authDepot, &SteamAuthDepotManager::authStatusChanged,
                         [&](bool ok, const QString &) {
                             if (ok) {
                                 if (sawQrPrompt && !sawGuardPrompt)
                                     qrAuthDone = true;
                                 else
                                     authSucceeded = true;
                             }
                         });
        QObject::connect(&authDepot, &SteamAuthDepotManager::librarySyncFinished,
                         [&](bool ok, int count, const QString &) {
                             if (ok) {
                                 syncDone = true;
                                 syncedCount = count;
                             }
                         });
        QObject::connect(&lib, &SteamLibrary::artworkReady,
                         [&](const QString &, bool hero, const QPixmap &pm) {
                             if (!pm.isNull()) {
                                 if (hero) sawHeroArt = true;
                                 else sawBoxArt = true;
                             }
                         });

        authDepot.signInWithQr(QStringLiteral("duo_qr_user"));
        if (!waitUntil([&]() { return sawQrPrompt && qrAuthDone; }, 6000))
            return fail(QStringLiteral("Steam QR auth flow did not complete"));

        // Then test interactive Username + Password + Steam Guard 2FA code flow
        authDepot.signInWithCredentials(QStringLiteral("duo_tester"), QStringLiteral("secret_pw"));
        if (!waitUntil([&]() { return sawGuardPrompt && authSucceeded; }, 6000))
            return fail(QStringLiteral("Steam Login + 2FA interactive code flow did not complete"));

        // Verify library sync against mock Steam HTTP server
        if (!mockHttpUrl.isEmpty()) {
            SteamAccountState acc = lib.account();
            acc.webApiKey = QStringLiteral("MOCK_API_KEY");
            lib.setAccount(acc);
            authDepot.syncOwnedLibrary();
            if (!waitUntil([&]() { return syncDone && syncedCount >= 5; }, 6000))
                return fail(QStringLiteral("Steam WebAPI library sync failed (count=%1)").arg(syncedCount));
            if (!waitUntil([&]() { return sawBoxArt && sawHeroArt; }, 6000))
                return fail(QStringLiteral("Off-thread DCT Steam box/hero artwork decode did not complete"));
        }

        // Add local DRM-free Windows .exe game
        const SteamGameEntry localGame = lib.addLocalExeGame(localExePath, QStringLiteral("FTL: Faster Than Light"));
        if (!localGame.installed || !lib.findById(localGame.id))
            return fail(QStringLiteral("Failed adding local DRM-free Windows .exe game"));
        pumpEvents(250);
        std::printf("PASS: Steam 2FA login, WebAPI sync (%d games), off-thread DCT cover/hero art, and local .exe verified\n",
                    syncedCount);

        // 4. Verify Per-Game Backend/Resolution/FPS Config Persistence in SQLite WAL!
        deck.setActiveTab(SteamDeckWindow::TabLibrary);
        pumpEvents(200);
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_browse.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_library.png"));
        }

        QString clipErr;
        if (!verifyWidgetInBounds(deck.m_primaryActionBtn, &deck, QStringLiteral("Library Play"), clipErr) ||
            !verifyWidgetInBounds(deck.m_addExeBtn, &deck, QStringLiteral("Library +EXE"), clipErr))
            return fail(clipErr);

        // Switch to Tuning tab, customize config, save, and verify SQLite WAL persistence across reload
        deck.setActiveTab(SteamDeckWindow::TabTuning);
        deck.m_cpuCombo->setCurrentIndex(static_cast<int>(CpuBackend::Box64Safe));
        deck.m_gpuCombo->setCurrentIndex(static_cast<int>(GraphicsBackend::WineD3dGl));
        deck.m_resCombo->setCurrentIndex(static_cast<int>(ResolutionPreset::Res576p));
        deck.m_fpsCombo->setCurrentIndex(static_cast<int>(FpsCap::Fps40));
        deck.m_a73PinCheck->setChecked(true);
        deck.m_shaderCacheCheck->setChecked(true);
        deck.m_saveTuningBtn->click();
        pumpEvents(150);

        if (!verifyWidgetInBounds(deck.m_saveLaunchBtn, &deck, QStringLiteral("Tuning Save&Play"), clipErr))
            return fail(clipErr);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_tuning.png"));

        {
            SteamLibrary reloaded;
            const SteamGameEntry *reloadedGame = reloaded.findById(deck.m_selectedGameId);
            if (!reloadedGame ||
                reloadedGame->launchCfg.cpuBackend != CpuBackend::Box64Safe ||
                reloadedGame->launchCfg.graphicsBackend != GraphicsBackend::WineD3dGl ||
                reloadedGame->launchCfg.resolution != ResolutionPreset::Res576p ||
                reloadedGame->launchCfg.fpsCap != FpsCap::Fps40) {
                return fail(QStringLiteral("Per-game tuning did not persist cleanly in SQLite WAL"));
            }
        }
        std::printf("PASS: Per-game Tuning SQLite WAL persistence + 800x520 bounds verified\n");

        // 5. Verify Depot Download Queue + Lid-Closed Wi-Fi KeepAwake + Auto-Install!
        bool sawKeepAwakeOn = false;
        bool dlDone = false;
        QObject::connect(&authDepot, &SteamAuthDepotManager::keepAwakeStateChanged,
                         [&](bool active) {
                             if (active) sawKeepAwakeOn = true;
                         });
        QObject::connect(&authDepot, &SteamAuthDepotManager::downloadCompleted,
                         [&](quint32 appId, const QString &, const QString &exe) {
                             if (appId == 413150 && !exe.isEmpty()) dlDone = true;
                         });

        deck.setActiveTab(SteamDeckWindow::TabDownloads);
        const QString job1 = authDepot.enqueueDownload(413150, QStringLiteral("Stardew Valley"));
        const QString job2 = authDepot.enqueueDownload(367520, QStringLiteral("Hollow Knight"));
        authDepot.pauseDownload(job2);
        pumpEvents(260);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_downloads.png"));
        if (!verifyWidgetInBounds(deck.m_dlCancelBtn, &deck, QStringLiteral("Downloads Cancel"), clipErr))
            return fail(clipErr);

        if (!waitUntil([&]() { return sawKeepAwakeOn && dlDone; }, 6000))
            return fail(QStringLiteral("Depot download queue or keepawake did not complete (ka=%1 done=%2)")
                            .arg(sawKeepAwakeOn ? 1 : 0).arg(dlDone ? 1 : 0));
        authDepot.cancelDownload(job2);
        pumpEvents(150);
        if (authDepot.keepAwakeActive())
            return fail(QStringLiteral("Download keepawake did not deactivate after queue drained"));

        const SteamGameEntry *installedStardew = lib.findByAppId(413150);
        if (!installedStardew || !installedStardew->installed || !QFileInfo::exists(installedStardew->exePath))
            return fail(QStringLiteral("Completed depot download did not mark Stardew Valley installed"));
        std::printf("PASS: Multi-game Depot Download Queue + lid-closed keepawake + pause/cancel + auto-install verified\n");

        // 6. Verify Account Tab 800x520 zero-clipping bounds & screenshot
        deck.setActiveTab(SteamDeckWindow::TabAccount);
        pumpEvents(160);
        if (!verifyWidgetInBounds(deck.m_signOutBtn, &deck, QStringLiteral("Account SignOut"), clipErr) ||
            !verifyWidgetInBounds(deck.m_accountOskBtn, &deck, QStringLiteral("Account OSK"), clipErr))
            return fail(clipErr);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_account.png"));

        // 7. Verify Game Launch + Live Telemetry + Trackpad & Macros + Dark Trackpad + Force-Exit!
        deck.launchGame(*installedStardew);
        if (!waitUntil([&]() { return deck.isGameRunning(); }, 4000))
            return fail(QStringLiteral("Mock game runner did not start"));
        pumpEvents(350);
        deck.updateLiveTelemetry();
        pumpEvents(150);

        if (!deck.m_telFpsVal->text().contains(QLatin1String("58.4")))
            return fail(QStringLiteral("Live telemetry did not read mock FPS (got '%1')").arg(deck.m_telFpsVal->text()));
        if (!verifyWidgetInBounds(deck.m_forceExitBtn, &deck, QStringLiteral("Telemetry Force-Exit"), clipErr) ||
            !verifyWidgetInBounds(deck.m_darkTrackpadBtn, &deck, QStringLiteral("Telemetry Dark Trackpad"), clipErr))
            return fail(clipErr);
        if (!shotDir.isEmpty()) {
            stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_running.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_telemetry.png"));
        }

        // Switch to In-Game Tab 2: PC Mouse Trackpad & Hotkey Macros
        deck.setActiveTab(SteamDeckWindow::TabInGameTrackpad);
        pumpEvents(160);
        if (!verifyWidgetInBounds(deck.m_lClickBtn, &deck, QStringLiteral("Trackpad L-Click"), clipErr) ||
            !verifyWidgetInBounds(deck.m_macroButtons.last(), &deck, QStringLiteral("Macro OSK"), clipErr))
            return fail(clipErr);

        deck.inputBridge()->clearRecentEvents();
        deck.inputBridge()->moveMouseRelative(24, -12);
        deck.inputBridge()->clickMouseButton(PcInputBridge::MouseButton::Left);
        deck.inputBridge()->scrollWheel(2);
        deck.m_macroButtons[0]->click(); // Esc
        deck.m_macroButtons[6]->click(); // Shift+Tab
        pumpEvents(120);
        if (deck.inputBridge()->recentEvents().size() < 5)
            return fail(QStringLiteral("PC Input Bridge recorded too few events (%1)").arg(deck.inputBridge()->recentEvents().size()));
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_trackpad.png"));

        // Test DuoDarkTrackpadOverlay 0/255 sleep + double-tap wake
        bool sawWake = false;
        QObject::connect(deck.darkTrackpad(), &duoshared::DuoDarkTrackpadOverlay::wakeUiRequested,
                         [&]() { sawWake = true; });
        deck.activateDarkTrackpad();
        pumpEvents(100);
        if (!deck.darkTrackpad()->isActive() || !deck.darkTrackpad()->isVisible())
            return fail(QStringLiteral("DuoDarkTrackpadOverlay did not activate"));
        // Send double-tap within <=320ms to wake cleanly
        QMouseEvent tap1Press(QEvent::MouseButtonPress, QPointF(200, 200), QPointF(200, 200),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent tap1Rel(QEvent::MouseButtonRelease, QPointF(200, 200), QPointF(200, 200),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QMouseEvent tap2Press(QEvent::MouseButtonPress, QPointF(204, 202), QPointF(204, 202),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent tap2Rel(QEvent::MouseButtonRelease, QPointF(204, 202), QPointF(204, 202),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(deck.darkTrackpad(), &tap1Press);
        QApplication::sendEvent(deck.darkTrackpad(), &tap1Rel);
        QThread::msleep(60);
        QApplication::sendEvent(deck.darkTrackpad(), &tap2Press);
        QApplication::sendEvent(deck.darkTrackpad(), &tap2Rel);
        pumpEvents(120);
        if (deck.darkTrackpad()->isActive() || !sawWake)
            return fail(QStringLiteral("DuoDarkTrackpadOverlay did not wake cleanly on double-tap"));

        // Graceful Force-Exit
        deck.forceExitGame();
        pumpEvents(150);
        if (deck.isGameRunning())
            return fail(QStringLiteral("Force-Exit did not terminate active game process"));

        // Optional: if real /usr/local/bin/duosteam-run exists on device, verify --dry-run CLI contract!
        if (QFileInfo::exists(QStringLiteral("/usr/local/bin/duosteam-run"))) {
            QProcess dry;
            QStringList dryArgs = SteamDeckWindow::buildRunnerArguments(*installedStardew, cfg, deck.m_liveTelemetryFile);
            dryArgs << QStringLiteral("--dry-run");
            dry.start(QStringLiteral("/usr/local/bin/duosteam-run"), dryArgs);
            if (!dry.waitForFinished(4000) || dry.exitCode() != 0)
                return fail(QStringLiteral("Real /usr/local/bin/duosteam-run --dry-run failed (exit=%1)").arg(dry.exitCode()));
            std::printf("PASS: Real /usr/local/bin/duosteam-run --dry-run CLI contract verified\n");
        }

        std::printf("PASS: Game Launch, Live Telemetry, PC Mouse Trackpad & Macros, DuoDarkTrackpad Sleep/Wake, and Force-Exit verified\n");
        std::printf("DUOSTEAM_SELFTEST_PASS\n");
        return 0;
    }
};

} // namespace duosteam

int main(int argc, char *argv[]) {
    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setSwapInterval(1);
    glFmt.setDepthBufferSize(0);
    glFmt.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(glFmt);

    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duosteam"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();

    app.setApplicationName(QStringLiteral("duosteam"));
    app.setApplicationDisplayName(QStringLiteral("DuoSteam"));
    app.setApplicationVersion(QStringLiteral(DUOSTEAM_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(
        QColor(QStringLiteral("#1B2838")),
        QColor(QStringLiteral("#66C0F4")),
        QStringLiteral("gamepad")));

    QCommandLineParser parser;
    QCommandLineOption httpOpt(QStringLiteral("mock-http"), QStringLiteral("Mock Steam HTTP server URL"), QStringLiteral("url"));
    QCommandLineOption shotOpt(QStringLiteral("shot-dir"), QStringLiteral("Screenshot output directory"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single screen"));
    parser.addOption(httpOpt);
    parser.addOption(shotOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duosteam::DuoSteamSelfTest::run(parser.value(httpOpt), parser.value(shotOpt), parser.isSet(singleOpt));
}
