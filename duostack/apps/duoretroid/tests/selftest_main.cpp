#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duoretroid_app.h"
#include "retroid_library.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QProcess>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <cstdio>
#include <functional>
#include <sys/stat.h>

namespace duoretroid {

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

void pumpEvents(int ms = 200) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QThread::msleep(10);
    }
}

} // namespace

class DuoRetroidSelfTest {
public:
    static int run(const QString &mockCorePath, const QString &mockHttpUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUORETROID_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        // 1. Seed isolated ROMs + BIOS files inside ~/DuoLibrary/Games
        RetroidLibrary::ensureDefaultFolders();
        const QString gbaRom = RetroidLibrary::romsRootDir() + QStringLiteral("/gba/Chrono Trigger Advance (USA).gba");
        const QString ndsRom = RetroidLibrary::romsRootDir() + QStringLiteral("/nds/Mario Kart DS (USA).nds");
        const QString snesRom = RetroidLibrary::romsRootDir() + QStringLiteral("/snes/Super Metroid (USA).sfc");
        for (const QString &rp : {gbaRom, ndsRom, snesRom}) {
            QFile f(rp);
            if (!f.open(QIODevice::WriteOnly))
                return fail(QStringLiteral("Failed creating test ROM %1").arg(rp));
            f.write("DUORETROID_MOCK_ROM_DATA_1234567890");
            f.close();
        }
        // Seed a test GBA BIOS (mismatching MD5 on purpose -> verifies MD5 detector!)
        {
            QFile bf(RetroidLibrary::biosDir() + QStringLiteral("/gba_bios.bin"));
            bf.open(QIODevice::WriteOnly);
            bf.write("MOCK_BIOS");
        }

        RetroidLibrary lib;
        // Verify fresh default config before selftest overrides: Auto-Sleep strictly OFF, Performance Auto, Telemetry ON
        {
            const RetroidConfig defCfg;
            if (defCfg.autoDimBottomInGame)
                return fail(QStringLiteral("Default RetroidConfig::autoDimBottomInGame must be OFF"));
            if (parsePerformanceMode(defCfg.performanceMode) != PerformanceMode::Auto)
                return fail(QStringLiteral("Default RetroidConfig::performanceMode must be Auto"));
            if (!defCfg.showFrameTimeGraph || !defCfg.showHardwareMetrics)
                return fail(QStringLiteral("Default telemetry graph/metrics toggles must be ON"));
            if (!defCfg.runAhead2D)
                return fail(QStringLiteral("Default RetroidConfig::runAhead2D must be ON"));
        }
        if (!mockHttpUrl.isEmpty()) {
            RetroidConfig cfg = lib.config();
            cfg.thumbnailBaseUrl = mockHttpUrl + QStringLiteral("/thumbs");
            cfg.buildbotBaseUrl = mockHttpUrl + QStringLiteral("/cores");
            cfg.performanceMode = QStringLiteral("auto");
            cfg.useDuoGamemode = true;
            cfg.autoDimBottomInGame = false;
            cfg.autoDimSeconds = 60;
            lib.setConfig(cfg);
        }

        RetroidStageWindow stage(&lib);
        RetroidDeckWindow deck(&lib, &stage);
        deck.m_host->setMuteAudio(true);

        // Track RAII gamemode on/off calls without invoking sudo in isolated selftest
        int gmOnCount = 0;
        int gmOffCount = 0;
        deck.setGamemodeHookForTest([&](bool on) {
            if (on) ++gmOnCount;
            else ++gmOffCount;
        });

        duoshared::DuoScreenRouter router(
            QStringLiteral("duoretroid"),
            QStringLiteral("DuoRetroid Stage"),
            QStringLiteral("DuoRetroid Deck"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &RetroidDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        pumpEvents(350);

        // 2. Verify ROM scan + No-Intro clean titles + CBOR index roundtrip
        if (lib.allRoms().size() < 3)
            return fail(QStringLiteral("Expected >=3 indexed ROMs, got %1").arg(lib.allRoms().size()));
        if (deck.m_header->isHidden() || deck.m_playBtn->isHidden())
            return fail(QStringLiteral("Deck header or Play button missing"));
        // Verify strict 800x520 zero-clipping on Library tab
        const QPoint playBr = deck.m_playBtn->mapTo(&deck, QPoint(deck.m_playBtn->width(), deck.m_playBtn->height()));
        if (playBr.y() > deck.height())
            return fail(QStringLiteral("Library Play button clipped bottom (%1 > %2)").arg(playBr.y()).arg(deck.height()));
        std::printf("PASS: ROM scanner indexed %d ROMs + strict 800x520 Library bounds verified (y=%d/%d)\n",
                    static_cast<int>(lib.allRoms().size()), playBr.y(), deck.height());

        // 3. Verify Zero-Key Box Art Scraper + Buildbot ARM64 Core Downloader against local HTTP mock
        if (!mockHttpUrl.isEmpty()) {
            bool artReady = false;
            QObject::connect(&lib, &RetroidLibrary::boxArtUpdated, [&](const QString &, const QString &p) {
                if (QFileInfo::exists(p)) artReady = true;
            });
            lib.scrapeBoxArtForRom(lib.allRoms().first());
            if (!waitUntil([&]() { return artReady; }, 6000))
                return fail(QStringLiteral("Zero-key thumbnails.libretro.com box-art scrape failed"));

            bool coreDone = false, coreOk = false;
            QObject::connect(&lib, &RetroidLibrary::coreDownloadFinished, [&](const QString &, bool ok, const QString &) {
                coreDone = true;
                coreOk = ok;
            });
            lib.downloadCoreFromBuildbot(QStringLiteral("mock_dl"));
            if (!waitUntil([&]() { return coreDone && coreOk; }, 6000) ||
                !QFileInfo::exists(RetroidLibrary::userCoresDir() + QStringLiteral("/mock_dl_libretro.so"))) {
                return fail(QStringLiteral("Libretro Buildbot .so.zip download/extract failed"));
            }
            std::printf("PASS: Zero-key Box-Art scraper + zlib Buildbot Core Downloader verified\n");
        }

        // 4. Verify BIOS MD5 checker + Cores & BIOS tab bounds + Settings tab bounds
        const auto biosList = lib.verifyBiosFiles();
        bool sawGbaMismatch = false;
        for (const auto &bs : biosList) {
            if (bs.req.fileName == QLatin1String("gba_bios.bin") && bs.found && !bs.md5Match)
                sawGbaMismatch = true;
        }
        if (!sawGbaMismatch)
            return fail(QStringLiteral("BIOS MD5 verifier did not detect gba_bios.bin checksum mismatch"));

        // Capture Cocoon Dual browse screenshots (DSI-1 Showcase + DP-1 Cartridge Grid)
        deck.selectSystem(QStringLiteral("all"), false);
        pumpEvents(250);
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duoretroid_cocoon_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duoretroid_cocoon_deck.png"));
        }

        // Verify iiSU Nostalgia & ES-DE Compact theme switching live
        deck.m_themePresetCombo->setCurrentIndex(1); // iiSU
        pumpEvents(180);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoretroid_iisu_deck.png"));
        deck.m_themePresetCombo->setCurrentIndex(2); // ES-DE
        pumpEvents(180);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoretroid_esde_deck.png"));
        deck.m_themePresetCombo->setCurrentIndex(0); // Back to Cocoon Dual
        pumpEvents(150);

        // Verify Settings & Cores tab bounds + PerformanceMode / Telemetry toggles + About DuoRetroid dialog
        deck.m_header->setActiveTab(RetroidDeckWindow::TabSettings);
        deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabSettings);
        pumpEvents(150);
        if (!deck.m_aboutBtn || !deck.m_aboutBtn->isVisible())
            return fail(QStringLiteral("Settings About DuoRetroid button missing or hidden"));
        if (!deck.m_perfModeCombo || deck.m_perfModeCombo->count() != 3 ||
            !deck.m_showGraphCheck || !deck.m_showMetricsCheck || !deck.m_autoDimCheck || !deck.m_runAheadCheck)
            return fail(QStringLiteral("Settings missing Performance Mode, Run-Ahead, or telemetry toggles"));
        if (!deck.m_runAheadCheck->isChecked())
            return fail(QStringLiteral("Settings Run-Ahead (1 Frame, 2D) must default ON"));
        const QPoint raBr = deck.m_runAheadCheck->mapTo(&deck, QPoint(deck.m_runAheadCheck->width(), deck.m_runAheadCheck->height()));
        const QPoint hapBr = deck.m_hapticsCheck->mapTo(&deck, QPoint(deck.m_hapticsCheck->width(), deck.m_hapticsCheck->height()));
        if (raBr.x() > deck.width() || raBr.y() > deck.height() || hapBr.x() > deck.width() || hapBr.y() > deck.height())
            return fail(QStringLiteral("Settings checkboxes clipped 800x520 (ra=%1,%2 hap=%3,%4 deck=%5x%6)")
                            .arg(raBr.x()).arg(raBr.y()).arg(hapBr.x()).arg(hapBr.y())
                            .arg(deck.width()).arg(deck.height()));
        if (deck.m_autoDimCheck->isChecked())
            return fail(QStringLiteral("Settings Auto-Sleep Screen must default OFF"));
        if (!deck.m_showGraphCheck->isChecked() || !deck.m_showMetricsCheck->isChecked())
            return fail(QStringLiteral("Settings Frame-Time Graph & Hardware Metrics must default ON"));
        const QPoint aboutBr = deck.m_aboutBtn->mapTo(&deck, QPoint(deck.m_aboutBtn->width(), deck.m_aboutBtn->height()));
        if (aboutBr.y() > deck.height() || aboutBr.x() > deck.width())
            return fail(QStringLiteral("Settings About button clipped (%1,%2 > %3x%4)")
                            .arg(aboutBr.x()).arg(aboutBr.y()).arg(deck.width()).arg(deck.height()));
        {
            auto aboutDlg = deck.createAboutDialog();
            if (!aboutDlg || aboutDlg->width() > 800 || aboutDlg->height() > 520)
                return fail(QStringLiteral("About DuoRetroid dialog failed bounds check"));
            bool sawTech = false;
            for (QLabel *l : aboutDlg->findChildren<QLabel *>()) {
                if (l->text().contains(QLatin1String("Technical Details")))
                    sawTech = true;
            }
            bool sawClose = false;
            for (QPushButton *b : aboutDlg->findChildren<QPushButton *>()) {
                if (b->text() == QLatin1String("Close") && b->minimumHeight() >= 44)
                    sawClose = true;
            }
            if (!sawTech || !sawClose)
                return fail(QStringLiteral("About DuoRetroid dialog missing Technical Details or 44px Close button"));
            if (!shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                aboutDlg->show();
                pumpEvents(120);
                aboutDlg->grab().save(shotDir + QStringLiteral("/duoretroid_about.png"));
                aboutDlg->hide();
            }
        }
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoretroid_settings.png"));
        deck.m_header->setActiveTab(RetroidDeckWindow::TabCores);
        deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabCores);
        deck.refreshCoresAndBios();
        pumpEvents(150);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoretroid_cores.png"));
        const QPoint dlBr = deck.m_downloadCoreBtn->mapTo(&deck, QPoint(deck.m_downloadCoreBtn->width(), deck.m_downloadCoreBtn->height()));
        if (dlBr.y() > deck.height())
            return fail(QStringLiteral("Cores Download button clipped bottom (%1 > %2)").arg(dlBr.y()).arg(deck.height()));
        std::printf("PASS: Cocoon Dual / iiSU / ES-DE themes, BIOS MD5 check, and Cores/Settings bounds verified\n");

        // 4B. Verify PerformanceMode matrix, SM6125 core option defaults, Standalone Launch Plan, & MangoHud v0.7.x CSV ingestion
        {
            const QStringList demanding = {QStringLiteral("nds"), QStringLiteral("dsi"), QStringLiteral("3ds"),
                                           QStringLiteral("psp"), QStringLiteral("n64"), QStringLiteral("dc"),
                                           QStringLiteral("psx"), QStringLiteral("gc"), QStringLiteral("wii"),
                                           QStringLiteral("saturn"), QStringLiteral("ps2"), QStringLiteral("vita"),
                                           QStringLiteral("arcade")};
            const QStringList light = {QStringLiteral("gb"), QStringLiteral("gbc"), QStringLiteral("gba"),
                                       QStringLiteral("nes"), QStringLiteral("snes"), QStringLiteral("megadrive"),
                                       QStringLiteral("sms"), QStringLiteral("gg"), QStringLiteral("sega32x")};
            for (const QString &s : demanding) {
                if (!shouldActivateGamemode(PerformanceMode::Auto, s))
                    return fail(QStringLiteral("Auto PerformanceMode should activate gamemode on %1").arg(s));
                if (!shouldActivateGamemode(PerformanceMode::Always, s))
                    return fail(QStringLiteral("Always PerformanceMode should activate gamemode on %1").arg(s));
                if (shouldActivateGamemode(PerformanceMode::Balanced, s))
                    return fail(QStringLiteral("Balanced PerformanceMode must skip gamemode on %1").arg(s));
            }
            for (const QString &s : light) {
                if (shouldActivateGamemode(PerformanceMode::Auto, s))
                    return fail(QStringLiteral("Auto PerformanceMode must skip gamemode on lightweight %1").arg(s));
                if (shouldActivateGamemode(PerformanceMode::EcoLittle, s))
                    return fail(QStringLiteral("EcoLittle PerformanceMode must skip gamemode on %1").arg(s));
                if (!isLightweight2DSystem(s))
                    return fail(QStringLiteral("isLightweight2DSystem must be true for %1").arg(s));
                if (!shouldActivateGamemode(PerformanceMode::Always, s))
                    return fail(QStringLiteral("Always PerformanceMode should activate gamemode on %1").arg(s));
                if (shouldActivateGamemode(PerformanceMode::Balanced, s))
                    return fail(QStringLiteral("Balanced PerformanceMode must skip gamemode on %1").arg(s));
            }

            // Verify all Wave 1 + Wave 2 requested consoles, cores, standalone launchers, and BIOS entries
            const QStringList expectedConsoles = {
                QStringLiteral("nes"), QStringLiteral("snes"), QStringLiteral("gb"), QStringLiteral("gbc"),
                QStringLiteral("gba"), QStringLiteral("nds"), QStringLiteral("3ds"), QStringLiteral("gc"),
                QStringLiteral("wii"), QStringLiteral("psx"), QStringLiteral("ps2"), QStringLiteral("psp"),
                QStringLiteral("vita"), QStringLiteral("megadrive"), QStringLiteral("sega32x"),
                QStringLiteral("sms"), QStringLiteral("gg"), QStringLiteral("saturn"), QStringLiteral("dc")
            };
            for (const QString &cid : expectedConsoles) {
                if (!lib.findSystem(cid))
                    return fail(QStringLiteral("Missing expected system spec: %1").arg(cid));
            }
            const SystemSpec *psxSpec = lib.findSystem(QStringLiteral("psx"));
            const SystemSpec *gcSpec = lib.findSystem(QStringLiteral("gc"));
            const SystemSpec *wiiSpec = lib.findSystem(QStringLiteral("wii"));
            const SystemSpec *ps2Spec = lib.findSystem(QStringLiteral("ps2"));
            const SystemSpec *vitaSpec = lib.findSystem(QStringLiteral("vita"));
            const SystemSpec *satSpec = lib.findSystem(QStringLiteral("saturn"));
            const SystemSpec *mdSpec = lib.findSystem(QStringLiteral("megadrive"));
            if (!psxSpec || psxSpec->preferredCores.first() != QLatin1String("swanstation") || !psxSpec->prefersVulkanHw ||
                !gcSpec || !gcSpec->standaloneBins.contains(QStringLiteral("dolphin-duo")) || !gcSpec->extensions.contains(QStringLiteral("dol")) ||
                !wiiSpec || !wiiSpec->preferStandalone || !wiiSpec->standaloneBins.contains(QStringLiteral("dolphin-duo")) ||
                !ps2Spec || !ps2Spec->preferStandalone || !ps2Spec->standaloneBins.contains(QStringLiteral("ps2-duo")) ||
                !vitaSpec || !vitaSpec->preferStandalone || !vitaSpec->standaloneBins.contains(QStringLiteral("vita3k-duo")) ||
                !satSpec || !satSpec->preferredCores.contains(QStringLiteral("yabasanshiro")) || !satSpec->prefersVulkanHw ||
                !mdSpec || !mdSpec->extensions.contains(QStringLiteral("chd")) || !mdSpec->extensions.contains(QStringLiteral("cue"))) {
                return fail(QStringLiteral("Expanded Wave 1/Wave 2 system spec verification failed"));
            }
            bool hasSaturnBios = false, hasPs2Bios = false;
            for (const auto &br : defaultBiosRequirements()) {
                if (br.systemId == QLatin1String("saturn") && br.fileName == QLatin1String("saturn_bios.bin"))
                    hasSaturnBios = true;
                if (br.systemId == QLatin1String("ps2") && br.fileName == QLatin1String("scph39001.bin"))
                    hasPs2Bios = true;
            }
            if (!hasSaturnBios || !hasPs2Bios)
                return fail(QStringLiteral("Missing saturn_bios.bin or scph39001.bin in defaultBiosRequirements()"));

            // Verify standalone launcher exact CLI arg routing for dolphin-duo, ps2-duo, vita3k-duo, and raw fallbacks
            {
                RomEntry gcR; gcR.systemId = QStringLiteral("gc"); gcR.filePath = QStringLiteral("/roms/gc/game.rvz");
                RomEntry ps2Iso; ps2Iso.systemId = QStringLiteral("ps2"); ps2Iso.filePath = QStringLiteral("/roms/ps2/game.chd");
                RomEntry ps2Elf; ps2Elf.systemId = QStringLiteral("ps2"); ps2Elf.filePath = QStringLiteral("/roms/ps2/cube.elf");
                RomEntry vitaR; vitaR.systemId = QStringLiteral("vita"); vitaR.filePath = QStringLiteral("/roms/vita/demo.vpk");
                if (RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/usr/local/bin/dolphin-duo"), gcR) != QStringList{gcR.filePath} ||
                    RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/usr/games/dolphin-emu"), gcR) != QStringList{QStringLiteral("-e"), gcR.filePath} ||
                    RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/usr/local/bin/ps2-duo"), ps2Iso) != QStringList{ps2Iso.filePath} ||
                    RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/usr/local/bin/vita3k-duo"), vitaR) != QStringList{vitaR.filePath} ||
                    RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/opt/play-emu/Play"), ps2Elf) != QStringList{QStringLiteral("--fullscreen"), QStringLiteral("--elf"), ps2Elf.filePath} ||
                    RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/opt/play-emu/Play"), ps2Iso) != QStringList{QStringLiteral("--fullscreen"), QStringLiteral("--disc"), ps2Iso.filePath}) {
                    return fail(QStringLiteral("buildStandaloneArgs() CLI routing verification failed"));
                }
            }

            // Verify SM6125 core defaults
            auto checkCoreOpt = [&](const QString &sysId, const QString &coreSo, const char *k, const char *expected) -> bool {
                QHash<QByteArray, QByteArray> vars;
                SystemSpec sp;
                sp.id = sysId;
                sp.dualScreen = (sysId == QLatin1String("nds"));
                RomEntry r;
                r.systemId = sysId;
                r.fileName = QStringLiteral("test.") + sysId;
                LibretroHost::applySm6125CoreDefaults(vars, sp, r, coreSo);
                return vars.value(QByteArray(k)) == QByteArray(expected);
            };
            if (!checkCoreOpt(QStringLiteral("nds"), QStringLiteral("melondsds_libretro.so"), "melonds_jit_enable", "enabled") ||
                !checkCoreOpt(QStringLiteral("nds"), QStringLiteral("melondsds_libretro.so"), "melonds_threaded_renderer", "enabled") ||
                !checkCoreOpt(QStringLiteral("psx"), QStringLiteral("pcsx_rearmed_libretro.so"), "pcsx_rearmed_drc", "enabled") ||
                !checkCoreOpt(QStringLiteral("dc"), QStringLiteral("flycast_libretro.so"), "reicast_threaded_rendering", "enabled") ||
                !checkCoreOpt(QStringLiteral("n64"), QStringLiteral("mupen64plus_next_libretro.so"), "mupen64plus-cpucore", "dynamic_recompiler") ||
                !checkCoreOpt(QStringLiteral("psp"), QStringLiteral("ppsspp_libretro.so"), "ppsspp_backend", "vulkan") ||
                !checkCoreOpt(QStringLiteral("gba"), QStringLiteral("mgba_libretro.so"), "mgba_frameskip", "0")) {
                return fail(QStringLiteral("SM6125 libretro core defaults verification failed"));
            }

            // Verify Standalone Launch Builder (taskset -c 4-7, uclampset -m 640, Turnip/Freedreno env, DUORETROID_GAMEMODE_OWNED=1, MangoHud CSV without no_display)
            SystemSpec pspSys;
            pspSys.id = QStringLiteral("psp");
            RomEntry pspRom;
            pspRom.systemId = QStringLiteral("psp");
            pspRom.filePath = QStringLiteral("/tmp/test.iso");
            RetroidConfig pspCfg;
            pspCfg.showFrameTimeGraph = true;
            pspCfg.showHardwareMetrics = true;
            const QString mhDir = QDir::tempPath() + QStringLiteral("/duoretroid_selftest_mh");
            QProcessEnvironment cleanEnv;
            cleanEnv.insert(QStringLiteral("XDG_CACHE_HOME"), QDir::tempPath() + QStringLiteral("/duoretroid_selftest_cache"));
            const StandaloneLaunchPlan plan = RetroidDeckWindow::buildStandaloneLaunchPlan(
                QStringLiteral("/usr/local/bin/PPSSPPSDL"),
                {pspRom.filePath},
                pspRom,
                pspSys,
                pspCfg,
                true,
                mhDir,
                QStringLiteral("/usr/bin/taskset"),
                QStringLiteral("/usr/bin/uclampset"),
                QStringLiteral("/usr/bin/mangohud"),
                cleanEnv);
            if (plan.program != QLatin1String("/usr/bin/taskset") ||
                plan.args.size() < 8 ||
                plan.args.at(0) != QLatin1String("-c") ||
                plan.args.at(1) != QLatin1String("4-7") ||
                plan.args.at(2) != QLatin1String("/usr/bin/uclampset") ||
                plan.args.at(3) != QLatin1String("-m") ||
                plan.args.at(4) != QLatin1String("640") ||
                !plan.args.contains(QStringLiteral("/usr/bin/mangohud")) ||
                !plan.args.contains(QStringLiteral("/usr/local/bin/PPSSPPSDL"))) {
                return fail(QStringLiteral("StandaloneLaunchPlan command wrapper chain invalid: %1 %2")
                                .arg(plan.program, plan.args.join(QLatin1Char(' '))));
            }
            const QString mhCfg = plan.env.value(QStringLiteral("MANGOHUD_CONFIG"));
            if (plan.env.value(QStringLiteral("MESA_VK_ENABLE_SUBMIT_THREAD")) != QLatin1String("false") ||
                plan.env.value(QStringLiteral("MESA_GLTHREAD")) != QLatin1String("true") ||
                plan.env.value(QStringLiteral("mesa_glthread")) != QLatin1String("true") ||
                plan.env.value(QStringLiteral("TU_DEBUG")) != QLatin1String("noconform") ||
                plan.env.value(QStringLiteral("MESA_SHADER_CACHE_MAX_SIZE")) != QLatin1String("2G") ||
                plan.env.value(QStringLiteral("MESA_DISK_CACHE_SINGLE_FILE")) != QLatin1String("1") ||
                plan.env.value(QStringLiteral("MALLOC_ARENA_MAX")) != QLatin1String("2") ||
                plan.env.value(QStringLiteral("DUORETROID_GAMEMODE_OWNED")) != QLatin1String("1") ||
                plan.env.value(QStringLiteral("MANGOHUD_DLSYM")) != QLatin1String("1") ||
                !mhCfg.contains(QLatin1String("alpha=0,background_alpha=0")) ||
                !mhCfg.contains(QLatin1String("autostart_log=2")) ||
                mhCfg.contains(QLatin1String("no_display"))) {
                return fail(QStringLiteral("StandaloneLaunchPlan Mesa/Turnip/MangoHud env verification failed"));
            }

            // Verify Tier 2 standalone arg builders & Azahar big.LITTLE launch plan (no outer taskset 4-7 trap)
            const QStringList pspCli = RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/usr/local/bin/PPSSPPSDL"), pspRom);
            if (pspCli != QStringList({QStringLiteral("--fullscreen"), QStringLiteral("--pause-menu-exit"), pspRom.filePath})) {
                return fail(QStringLiteral("PPSSPPSDL buildStandaloneArgs mismatch: %1").arg(pspCli.join(QLatin1Char(' '))));
            }
            SystemSpec ds3Sys;
            ds3Sys.id = QStringLiteral("3ds");
            ds3Sys.dualScreen = true;
            RomEntry ds3Rom;
            ds3Rom.systemId = QStringLiteral("3ds");
            ds3Rom.filePath = QStringLiteral("/tmp/test.3ds");
            const QStringList azCli = RetroidDeckWindow::buildStandaloneArgs(QStringLiteral("/usr/local/bin/azahar"), ds3Rom);
            if (azCli != QStringList({QStringLiteral("--fullscreen"), ds3Rom.filePath})) {
                return fail(QStringLiteral("azahar buildStandaloneArgs mismatch: %1").arg(azCli.join(QLatin1Char(' '))));
            }
            const StandaloneLaunchPlan azPlan = RetroidDeckWindow::buildStandaloneLaunchPlan(
                QStringLiteral("/usr/local/bin/azahar"), azCli, ds3Rom, ds3Sys, pspCfg, true, mhDir,
                QStringLiteral("/usr/bin/taskset"), QStringLiteral("/usr/bin/uclampset"),
                QStringLiteral("/usr/bin/mangohud"), cleanEnv);
            if (azPlan.program != QLatin1String("/usr/bin/uclampset") ||
                azPlan.args.contains(QStringLiteral("/usr/bin/taskset")) ||
                azPlan.args.contains(QStringLiteral("/usr/bin/mangohud")) ||
                azPlan.env.contains(QStringLiteral("MANGOHUD")) ||
                azPlan.env.value(QStringLiteral("TU_DEBUG")) != QLatin1String("noconform,sysmem") ||
                !azPlan.args.contains(QStringLiteral("/usr/local/bin/azahar"))) {
                return fail(QStringLiteral("Azahar StandaloneLaunchPlan must set TU_DEBUG=noconform,sysmem and skip outer taskset/MangoHud"));
            }

            // Verify Tier 3 Dolphin (GC/Wii) launch plan (TU_DEBUG=noconform,sysmem + inner big.LITTLE pin) & PS2/disc .zip/.7z archive extraction predicate
            SystemSpec gcSys;
            gcSys.id = QStringLiteral("gc");
            RomEntry gcRom;
            gcRom.systemId = QStringLiteral("gc");
            gcRom.filePath = QStringLiteral("/tmp/windwaker.iso");
            const StandaloneLaunchPlan dolPlan = RetroidDeckWindow::buildStandaloneLaunchPlan(
                QStringLiteral("/usr/local/bin/dolphin-duo"), {gcRom.filePath}, gcRom, gcSys, pspCfg, true, mhDir,
                QStringLiteral("/usr/bin/taskset"), QStringLiteral("/usr/bin/uclampset"),
                QStringLiteral("/usr/bin/mangohud"), cleanEnv);
            if (dolPlan.program != QLatin1String("/usr/bin/uclampset") ||
                dolPlan.args.contains(QStringLiteral("/usr/bin/taskset")) ||
                dolPlan.env.value(QStringLiteral("TU_DEBUG")) != QLatin1String("noconform,sysmem") ||
                !dolPlan.args.contains(QStringLiteral("/usr/local/bin/dolphin-duo"))) {
                return fail(QStringLiteral("Dolphin StandaloneLaunchPlan must set TU_DEBUG=noconform,sysmem and skip outer taskset"));
            }
            if (!RommDownloadManager::needsArchiveExtraction(QStringLiteral("ps2"), QStringLiteral("Dragon Quest VIII (USA).zip")) ||
                !RommDownloadManager::needsArchiveExtraction(QStringLiteral("ps2"), QStringLiteral("Game.7z")) ||
                !RommDownloadManager::needsArchiveExtraction(QStringLiteral("gc"), QStringLiteral("Zelda.zip")) ||
                !RommDownloadManager::needsArchiveExtraction(QStringLiteral("wii"), QStringLiteral("FE.7z")) ||
                RommDownloadManager::needsArchiveExtraction(QStringLiteral("ps2"), QStringLiteral("Dirge.iso")) ||
                RommDownloadManager::needsArchiveExtraction(QStringLiteral("gba"), QStringLiteral("GoldenSun.zip"))) {
                return fail(QStringLiteral("RommDownloadManager::needsArchiveExtraction predicate mismatch"));
            }

            // Verify RetroArch --appendconfig DSI-1 1200x675 swapchain fix (prevents 1728x3072 portrait-overscan bug)
            const QString raAppend = RetroidDeckWindow::buildRetroArchAppendConfig(
                QStringLiteral("vulkan"), false,
                QStringLiteral("/tmp/bios"), QStringLiteral("/tmp/cfg"),
                QStringLiteral("/tmp/saves"), QStringLiteral("/tmp/states"));
            if (!raAppend.contains(QLatin1String("video_driver = \"vulkan\"")) ||
                !raAppend.contains(QLatin1String("video_fullscreen = \"true\"")) ||
                !raAppend.contains(QLatin1String("video_windowed_fullscreen = \"true\"")) ||
                !raAppend.contains(QLatin1String("video_fullscreen_x = \"1200\"")) ||
                !raAppend.contains(QLatin1String("video_fullscreen_y = \"675\"")) ||
                !raAppend.contains(QLatin1String("video_max_swapchain_images = \"2\"")) ||
                !raAppend.contains(QLatin1String("config_save_on_exit = \"false\"")) ||
                !raAppend.contains(QLatin1String("libretro_info_path = \"/usr/share/libretro/info\"")) ||
                !raAppend.contains(QLatin1String("core_info_savestate_bypass = \"true\"")) ||
                !raAppend.contains(QLatin1String("vrr_runloop_enable = \"false\"")) ||
                !raAppend.contains(QLatin1String("video_refresh_rate = \"59.812000\"")) ||
                !raAppend.contains(QLatin1String("audio_rate_control = \"true\"")) ||
                !raAppend.contains(QLatin1String("audio_latency = \"64\"")) ||
                !raAppend.contains(QLatin1String("sort_savefiles_enable = \"false\"")) ||
                !raAppend.contains(QLatin1String("sort_savestates_enable = \"false\""))) {
                return fail(QStringLiteral("RetroArch --appendconfig missing DSI-1 1200x675 swapchain, 59.812 Hz DRC, or sort_savefiles_enable=false fix"));
            }
            {
                RomEntry psxRom;
                psxRom.systemId = QStringLiteral("psx");
                psxRom.filePath = QStringLiteral("/tmp/vagrant.cue");
                SystemSpec psxSys;
                psxSys.id = QStringLiteral("psx");
                const StandaloneLaunchPlan raPlan = RetroidDeckWindow::buildStandaloneLaunchPlan(
                    QStringLiteral("/usr/bin/retroarch"), {psxRom.filePath}, psxRom, psxSys, pspCfg, true, mhDir,
                    QStringLiteral("/usr/bin/taskset"), QStringLiteral("/usr/bin/uclampset"),
                    QStringLiteral("/usr/bin/mangohud"), cleanEnv);
                if (raPlan.env.value(QStringLiteral("TU_DEBUG")) != QLatin1String("noconform") ||
                    raPlan.env.value(QStringLiteral("MESA_VK_WSI_PRESENT_MODE")) != QLatin1String("fifo") ||
                    raPlan.env.value(QStringLiteral("DUO_RA_VSYNC_PACE")) != QLatin1String("1")) {
                    return fail(QStringLiteral("RetroArch launch plan missing GMEM+LRZ / FIFO / VBlank PLL pacer env"));
                }
            }

            // Verify MangoHud v0.7.x timestamped CSV ingestion (skips _summary.csv, parses multi-line v0.7.1 header)
            QDir(mhDir).removeRecursively();
            QDir().mkpath(mhDir);
            {
                QFile sumF(mhDir + QStringLiteral("/PPSSPPSDL_2026-12-02_08-00-02_summary.csv"));
                sumF.open(QIODevice::WriteOnly);
                sumF.write("fps,frametime\n999.0,1.0\n");
            }
            {
                QFile csvF(mhDir + QStringLiteral("/PPSSPPSDL_2026-12-02_08-00-01.csv"));
                csvF.open(QIODevice::WriteOnly);
                csvF.write("os,cpu,gpu,ram,kernel,driver,cpuscheduler\n"
                           "Debian,SM6125,Adreno 610,4096,6.12,Turnip,schedutil\n"
                           "fps,frametime,cpu_load,gpu_load\n"
                           "60.0,16.67,35,50\n"
                           "59.5,16.81,36,52\n"
                           "55.0,18.18,38,55\n"
                           "60.1,16.64,34,49\n"
                           "40.0,25.00,45,62\n");
            }
            deck.m_podFrameTimeGraph->clearSamples();
            deck.resetMangoHudReader();
            const QVector<double> ingested = deck.ingestMangoHudCsv(mhDir);
            if (ingested.size() != 5 || deck.m_podFrameTimeGraph->sampleCount() != 5 ||
                deck.m_podFrameTimeGraph->avgFrameTimeMs() < 15.0 || deck.m_podFrameTimeGraph->p99FrameTimeMs() < 24.0) {
                return fail(QStringLiteral("MangoHud v0.7.x CSV ingestion failed (ingested=%1 count=%2 avg=%3 p99=%4)")
                                .arg(ingested.size())
                                .arg(deck.m_podFrameTimeGraph->sampleCount())
                                .arg(deck.m_podFrameTimeGraph->avgFrameTimeMs())
                                .arg(deck.m_podFrameTimeGraph->p99FrameTimeMs()));
            }
            QDir(mhDir).removeRecursively();
            std::printf("PASS: PerformanceMode matrix, SM6125 core defaults, StandaloneLaunchPlan, & MangoHud v0.7.x CSV ingestion verified\n");
        }

        // 5. Verify Native C++ Embedded LibretroHost: Zero-Copy RGB565/SubImage2D + Frame-Time Graph + Companion Pod + RAII Gamemode!
        if (!mockCorePath.isEmpty() && QFileInfo::exists(mockCorePath)) {
            // 5A. Verify zero-copy RGB565 & glTexSubImage2D texture reuse directly on RetroGlCanvas
            {
                stage.showGameStage(false, false, ShaderPreset::SharpBilinear);
                auto *cv = stage.gameCanvas();
                auto mkRgb565 = [](uint64_t seq, uint16_t fill) {
                    auto p = std::make_shared<FramePacket>();
                    p->width = 240;
                    p->height = 160;
                    p->pitchBytes = 240 * 2;
                    p->aspect = 1.5f;
                    p->format = FramePixelFormat::Rgb565;
                    p->sequence = seq;
                    p->pixels.resize(240u * 160u * 2u);
                    auto *u16 = reinterpret_cast<uint16_t *>(p->pixels.data());
                    std::fill(u16, u16 + 240u * 160u, fill);
                    return p;
                };
                cv->presentFrame(mkRgb565(1, 0x07E0u));
                pumpEvents(80);
                const uint64_t realloc1 = cv->texReallocCount();
                const uint64_t upload1 = cv->texUploadCount();
                cv->presentFrame(mkRgb565(2, 0xF800u));
                pumpEvents(80);
                cv->presentFrame(mkRgb565(3, 0x001Fu));
                pumpEvents(80);
                if (cv->texFormat() != FramePixelFormat::Rgb565 ||
                    cv->texWidth() != 240 || cv->texHeight() != 160 ||
                    cv->texReallocCount() != realloc1 || cv->texUploadCount() < upload1 + 2 ||
                    cv->lastGlError() != GL_NO_ERROR) {
                    return fail(QStringLiteral("Zero-copy RGB565 glTexSubImage2D reuse failed (fmt=%1 %2x%3 realloc=%4->%5 upload=%6->%7 glErr=%8)")
                                    .arg(static_cast<int>(cv->texFormat()))
                                    .arg(cv->texWidth()).arg(cv->texHeight())
                                    .arg(realloc1).arg(cv->texReallocCount())
                                    .arg(upload1).arg(cv->texUploadCount())
                                    .arg(static_cast<unsigned>(cv->lastGlError())));
                }
                std::printf("PASS: Zero-copy RGB565 native upload & glTexSubImage2D texture reuse verified (realloc=%llu, uploads=%llu)\n",
                            static_cast<unsigned long long>(cv->texReallocCount()),
                            static_cast<unsigned long long>(cv->texUploadCount()));

                // 5B. Verify ARMv8 CRC32 Dirty-Screen Zero-Upload Gating on RetroGlCanvas
                {
                    auto *bcv = deck.ensureDsBottomCanvas();
                    bcv->setSlice(CanvasSlice::BottomHalf);
                    bcv->setDirtyScreenGatingEnabled(true);
                    bcv->resetDirtyStats();
                    auto mkDs565 = [](uint64_t seq, uint16_t topFill, uint16_t botFill) {
                        auto p = std::make_shared<FramePacket>();
                        p->width = 256;
                        p->height = 384;
                        p->pitchBytes = 256 * 2;
                        p->aspect = 256.0f / 384.0f;
                        p->format = FramePixelFormat::Rgb565;
                        p->dualScreen = true;
                        p->sequence = seq;
                        p->pixels.resize(256u * 384u * 2u);
                        auto *u16 = reinterpret_cast<uint16_t *>(p->pixels.data());
                        std::fill(u16, u16 + 256u * 192u, topFill);
                        std::fill(u16 + 256u * 192u, u16 + 256u * 384u, botFill);
                        return p;
                    };
                    auto f1 = mkDs565(10, 0x001Fu, 0x1234u);
                    const uint64_t h1 = RetroGlCanvas::computeSliceHash64(
                        f1->pixels.data() + 256u * 192u * 2u, 256, 192, 2, 256 * 2);
                    const uint64_t h2 = RetroGlCanvas::computeSliceHash64(
                        f1->pixels.data() + 256u * 192u * 2u, 256, 192, 2, 256 * 2);
                    auto fDiff = mkDs565(11, 0x001Fu, 0x1234u);
                    fDiff->pixels[256u * 192u * 2u + 100u] ^= 0x01u;
                    const uint64_t h3 = RetroGlCanvas::computeSliceHash64(
                        fDiff->pixels.data() + 256u * 192u * 2u, 256, 192, 2, 256 * 2);
                    if (h1 != h2 || h1 == h3)
                        return fail(QStringLiteral("CRC32 slice hash determinism/sensitivity failed"));

                    // First 2 frames always force-upload; next 3 identical bottom frames (even with changing top!) MUST skip!
                    bcv->presentFrame(mkDs565(20, 0x1111u, 0x5555u));
                    bcv->presentFrame(mkDs565(21, 0x2222u, 0x5555u));
                    bcv->presentFrame(mkDs565(22, 0x3333u, 0x5555u));
                    bcv->presentFrame(mkDs565(23, 0x4444u, 0x5555u));
                    bcv->presentFrame(mkDs565(24, 0x5555u, 0x5555u));
                    if (bcv->presentedFrames() != 2 || bcv->skippedFrames() != 3)
                        return fail(QStringLiteral("DP-1 Dirty-Screen gating expected pres=2 skip=3, got pres=%1 skip=%2")
                                        .arg(bcv->presentedFrames()).arg(bcv->skippedFrames()));
                    // Changing 1 pixel in bottom slice MUST present immediately
                    bcv->presentFrame(fDiff);
                    if (bcv->presentedFrames() != 3 || bcv->skippedFrames() != 3)
                        return fail(QStringLiteral("DP-1 Dirty-Screen gating failed to present on 1-pixel diff"));
                    // forceNextUpload(1) MUST bypass skip on identical frame
                    bcv->forceNextUpload(1);
                    bcv->presentFrame(fDiff);
                    if (bcv->presentedFrames() != 4)
                        return fail(QStringLiteral("DP-1 Dirty-Screen gating forceNextUpload(1) did not force present"));
                    bcv->clearFrame();
                    std::printf("PASS: ARMv8 CRC32 Dirty-Screen Zero-Upload Gating verified (hw_crc32=%d, pres=4, skip=3)\n",
                                RetroGlCanvas::usingHardwareCrc32() ? 1 : 0);
                }
            }

            const auto gbaList = lib.romsForSystem(QStringLiteral("gba"));
            if (gbaList.isEmpty())
                return fail(QStringLiteral("Missing seeded GBA ROM"));
            RomEntry gba = gbaList.first();
            // Under PerformanceMode::Auto, lightweight GBA must NOT activate duo-gamemode!
            const int gmOnBeforeGba = gmOnCount;
            deck.launchRom(gba, mockCorePath);
            if (deck.isGamemodeActive() || gmOnCount != gmOnBeforeGba)
                return fail(QStringLiteral("Auto PerformanceMode unexpectedly triggered duo-gamemode on GBA"));
            if (!waitUntil([&]() {
                    return deck.m_host->isRunning() &&
                           deck.m_host->frameCount() >= 18 &&
                           deck.m_podFrameTimeGraph->sampleCount() > 0;
                }, 5000)) {
                return fail(QStringLiteral("LibretroHost did not render >=18 frames + live frame-time samples"));
            }

            const HostFrameStats gbaStats = deck.m_host->latestStats();
            if (gbaStats.frameTimeSamplesMs.isEmpty() ||
                gbaStats.avgFrameMs <= 0.5 || gbaStats.avgFrameMs > 200.0 ||
                gbaStats.p99FrameMs < gbaStats.avgFrameMs * 0.5) {
                return fail(QStringLiteral("Invalid LibretroHost frame-time stats (samples=%1 avg=%2 p99=%3)")
                                .arg(gbaStats.frameTimeSamplesMs.size())
                                .arg(gbaStats.avgFrameMs)
                                .arg(gbaStats.p99FrameMs));
            }
            if (!gbaStats.runAheadActive)
                return fail(QStringLiteral("1-Frame Predictive Run-Ahead did not activate on 2D GBA mock core"));
            if (!gbaStats.pinnedEcoLittle)
                return fail(QStringLiteral("Eco-60 LITTLE (0-3) cluster pinning did not activate on 2D GBA core"));
            std::printf("PASS: 2D GBA Eco-60 LITTLE pinning & 1-Frame Predictive Run-Ahead verified (ser=%.3fms, vb=%d)\n",
                        gbaStats.avgSerializeMs, gbaStats.vblankSynced ? 1 : 0);

            // Save State Slot 0 + verify thumbnail & state file created
            if (!deck.m_host->saveState(0))
                return fail(QStringLiteral("LibretroHost saveState(0) failed"));
            const auto slots = RetroidLibrary::saveSlotsForRom(gba);
            if (!slots.first().exists || !QFileInfo::exists(slots.first().thumbPath))
                return fail(QStringLiteral("Save state file or PNG thumbnail missing after saveState(0)"));

            // Advance frames then Load State Slot 0
            const quint64 beforeLoad = deck.m_host->frameCount();
            pumpEvents(120);
            if (!deck.m_host->loadState(0))
                return fail(QStringLiteral("LibretroHost loadState(0) failed"));
            if (deck.m_host->frameCount() < beforeLoad)
                return fail(QStringLiteral("Unexpected frame counter regression"));

            // Show Companion Pod & verify Horizontal FrameTimeGraphWidget + strict 800x520 zero-clipping!
            deck.m_rootStack->setCurrentIndex(0);
            deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabPlaying);
            deck.refreshCompanionSlots();
            deck.updateTelemetryStrip();
            pumpEvents(200);
            if (!deck.m_podFrameTimeGraph->isVisible() || !deck.m_podMetricsRow->isVisible())
                return fail(QStringLiteral("Companion Pod Frame-Time Graph or Hardware Metrics row not visible"));
            const QPoint graphBr = deck.m_podFrameTimeGraph->mapTo(
                &deck, QPoint(deck.m_podFrameTimeGraph->width(), deck.m_podFrameTimeGraph->height()));
            const QPoint volBr = deck.m_podVolSlider->mapTo(
                &deck, QPoint(deck.m_podVolSlider->width(), deck.m_podVolSlider->height()));
            if (graphBr.x() > deck.width() || graphBr.y() > deck.height() ||
                volBr.x() > deck.width() || volBr.y() > deck.height()) {
                return fail(QStringLiteral("Companion Pod clipped 800x520 (graph=%1,%2 vol=%3,%4 deck=%5x%6)")
                                .arg(graphBr.x()).arg(graphBr.y())
                                .arg(volBr.x()).arg(volBr.y())
                                .arg(deck.width()).arg(deck.height()));
            }
            // Verify Settings telemetry toggles hide/show graph & metrics live
            deck.m_showGraphCheck->setChecked(false);
            deck.m_showMetricsCheck->setChecked(false);
            pumpEvents(40);
            if (deck.m_podFrameTimeGraph->isVisible() || deck.m_podMetricsRow->isVisible())
                return fail(QStringLiteral("Disabling Settings telemetry checkboxes did not hide graph/metrics"));
            deck.m_showGraphCheck->setChecked(true);
            deck.m_showMetricsCheck->setChecked(true);
            pumpEvents(40);
            if (!deck.m_podFrameTimeGraph->isVisible() || !deck.m_podMetricsRow->isVisible())
                return fail(QStringLiteral("Re-enabling Settings telemetry checkboxes did not restore graph/metrics"));

            if (!shotDir.isEmpty()) {
                stage.grab().save(shotDir + QStringLiteral("/duoretroid_game_stage.png"));
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_companion_pod.png"));
            }

            // Test IPS Sleep Shield wake-on-first-tap swallow
            deck.setDeckSleep(true);
            pumpEvents(100);
            if (!deck.m_deckAsleep || !deck.m_sleepShield->isVisible())
                return fail(QStringLiteral("IPS sleep shield did not activate"));
            QMouseEvent wakeEv(QEvent::MouseButtonPress, QPointF(100, 100), QPointF(100, 100),
                               Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(deck.m_sleepShield, &wakeEv);
            pumpEvents(100);
            if (deck.m_deckAsleep || deck.m_sleepShield->isVisible())
                return fail(QStringLiteral("First tap did not wake IPS sleep shield"));

            deck.stopActiveGame();
            pumpEvents(150);

            // 6. Verify Native Nintendo DS Dual-Screen Split (RAII gamemode ON->OFF + half-height slice upload + 1-tap Perf drawer + Quick Overlay)
            const auto ndsList = lib.romsForSystem(QStringLiteral("nds"));
            if (ndsList.isEmpty())
                return fail(QStringLiteral("Missing seeded NDS ROM"));
            const int gmOnBeforeNds = gmOnCount;
            const int gmOffBeforeNds = gmOffCount;
            deck.launchRom(ndsList.first(), mockCorePath);
            if (!deck.isGamemodeActive() || gmOnCount != gmOnBeforeNds + 1)
                return fail(QStringLiteral("Auto PerformanceMode did not activate RAII duo-gamemode on NDS"));
            if (!waitUntil([&]() { return deck.m_host->isRunning() && deck.m_host->frameCount() >= 10 && deck.m_rootStack->currentIndex() == 1; }, 5000))
                return fail(QStringLiteral("Native NDS dual-screen split did not activate on DSI-1 + DP-1"));

            // Verify zero-copy half-height slice texture uploads (256x192 instead of full 256x384!)
            // AND verify DP-1 Dirty-Screen Zero-Upload Gating skipped redundant static bottom frames!
            pumpEvents(180);
            if (stage.gameCanvas()->texHeight() != 192 || deck.m_dsBottomCanvas->texHeight() != 192) {
                return fail(QStringLiteral("NDS dual-screen slice upload expected half-height 192, got top=%1 bottom=%2")
                                .arg(stage.gameCanvas()->texHeight())
                                .arg(deck.m_dsBottomCanvas->texHeight()));
            }
            const uint64_t dsSkipBeforeTouch = deck.m_dsBottomCanvas->skippedFrames();
            const uint64_t dsPresBeforeTouch = deck.m_dsBottomCanvas->presentedFrames();
            if (dsSkipBeforeTouch < 2) {
                return fail(QStringLiteral("NDS DP-1 Dirty-Screen gating expected skipped frames on static bottom slice (pres=%1 skip=%2)")
                                .arg(dsPresBeforeTouch).arg(dsSkipBeforeTouch));
            }

            // Send stylus touch on DP-1 bottom canvas -> verify core receives pointer & updates framebuffer
            deck.m_host->setPointerState(true, 0, 0);
            pumpEvents(120);
            deck.m_host->setPointerState(false, 0, 0);
            pumpEvents(80);
            if (deck.m_dsBottomCanvas->presentedFrames() <= dsPresBeforeTouch) {
                return fail(QStringLiteral("NDS DP-1 canvas did not present after stylus touch changed bottom framebuffer"));
            }
            std::printf("PASS: Live NDS DP-1 Dirty-Screen Gating verified (skip=%.1f%%, pres=%llu, skip=%llu)\n",
                        deck.m_dsBottomCanvas->skipPercent(),
                        static_cast<unsigned long long>(deck.m_dsBottomCanvas->presentedFrames()),
                        static_cast<unsigned long long>(deck.m_dsBottomCanvas->skippedFrames()));
            if (!shotDir.isEmpty()) {
                stage.grab().save(shotDir + QStringLiteral("/duoretroid_ds_top.png"));
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_ds_bottom.png"));
            }

            // Verify 1-tap NDS Perf Drawer opens cleanly inside 800x520 without pausing gameplay
            deck.toggleDsPerfDrawer();
            pumpEvents(120);
            if (!deck.m_dsPerfDrawer || !deck.m_dsPerfDrawer->isVisible() || deck.m_host->isPaused())
                return fail(QStringLiteral("NDS 1-tap Perf drawer did not open cleanly without pausing"));
            const QPoint drawerBr = deck.m_dsPerfDrawer->mapTo(
                &deck, QPoint(deck.m_dsPerfDrawer->width(), deck.m_dsPerfDrawer->height()));
            if (drawerBr.x() > deck.width() || drawerBr.y() > deck.height())
                return fail(QStringLiteral("NDS Perf drawer clipped 800x520"));
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_ds_perf_drawer.png"));
            deck.toggleDsPerfDrawer();
            pumpEvents(60);

            // Trigger Select+Start Quick Menu Overlay on DS bottom screen
            deck.toggleDsQuickOverlay();
            pumpEvents(150);
            if (!deck.m_dsQuickOverlay->isVisible())
                return fail(QStringLiteral("DS Quick Menu overlay did not open"));
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_ds_overlay.png"));

            deck.stopActiveGame();
            if (deck.isGamemodeActive() || gmOffCount != gmOffBeforeNds + 1 || gmOnCount != gmOffCount) {
                return fail(QStringLiteral("RAII duo-gamemode teardown unbalanced (active=%1 on=%2 off=%3)")
                                .arg(deck.isGamemodeActive() ? 1 : 0).arg(gmOnCount).arg(gmOffCount));
            }
            std::printf("PASS: Native C++ LibretroHost (60fps GL shaders, Frame-Time Graph, Save/Load + PNG thumbs, IPS Sleep Shield, NDS Dual-Screen Half-Slice + Perf Drawer + RAII Gamemode) verified\n");
        }

        // Verify zero AMOLED theme option & DuoCheckBoxStyle white ✓ ON / red ✕ OFF rendering
        {
            if (!deck.m_colorThemeCombo || deck.m_colorThemeCombo->count() != 2 ||
                deck.m_colorThemeCombo->findText(QStringLiteral("AMOLED"), Qt::MatchContains) != -1)
                return fail(QStringLiteral("AMOLED theme still present in DuoRetroid colorThemeCombo"));
            QCheckBox probeCb(QStringLiteral("Probe"), &deck);
            probeCb.setStyleSheet(QStringLiteral("QCheckBox { background-color: #0F172A; }"));
            probeCb.setGeometry(8, 8, 180, 40);
            probeCb.setChecked(true);
            probeCb.show();
            pumpEvents(40);
            const QImage onImg = probeCb.grab().toImage().convertToFormat(QImage::Format_ARGB32);
            int whiteOn = 0, redOn = 0;
            for (int y = 0; y < onImg.height(); ++y) {
                for (int x = 0; x < std::min(36, onImg.width()); ++x) {
                    const QRgb px = onImg.pixel(x, y);
                    if (qRed(px) >= 230 && qGreen(px) >= 230 && qBlue(px) >= 230) ++whiteOn;
                    if (qRed(px) >= 200 && qGreen(px) <= 100 && qBlue(px) <= 100) ++redOn;
                }
            }
            probeCb.setChecked(false);
            pumpEvents(40);
            const QImage offImg = probeCb.grab().toImage().convertToFormat(QImage::Format_ARGB32);
            int whiteOff = 0, redOff = 0;
            for (int y = 0; y < offImg.height(); ++y) {
                for (int x = 0; x < std::min(36, offImg.width()); ++x) {
                    const QRgb px = offImg.pixel(x, y);
                    if (qRed(px) >= 230 && qGreen(px) >= 230 && qBlue(px) >= 230) ++whiteOff;
                    if (qRed(px) >= 200 && qGreen(px) <= 100 && qBlue(px) <= 100) ++redOff;
                }
            }
            if (whiteOn < 15 || redOn > 5 || redOff < 15 || whiteOff > 5)
                return fail(QStringLiteral("DuoCheckBoxStyle QCheckBox pixel check failed in DuoRetroid (whiteOn=%1 redOn=%2 redOff=%3 whiteOff=%4)")
                                .arg(whiteOn).arg(redOn).arg(redOff).arg(whiteOff));
            std::printf("PASS: DuoRetroid zero-AMOLED & DuoCheckBoxStyle (white ✓ ON, red ✕ OFF) verified\n");
        }

        // 10. Full RomM 5.4.1 Mock-HTTP End-to-End Verification (Catalog, Offline CBOR, Covers, Interrupted HTTP 206 Multi-File Resume, Eviction, Save/State Sync + Mid-Sync Kill Offline Queue + Auto-Flush, Strict 800x520 UI Bounds)
        {
            // 10A. Verify exact 14-slug mapper & SM6125 playability metadata
            struct SlugCase { const char *slug; const char *expected; bool playable; };
            static const SlugCase kCases[] = {
                {"gb", "gb", true}, {"gbc", "gbc", true}, {"gba", "gba", true},
                {"snes", "snes", true}, {"nds", "nds", true}, {"n3ds", "3ds", true},
                {"gamecube", "gc", true}, {"wii", "wii", true}, {"wiiu", "wiiu", false},
                {"switch", "switch", false}, {"ps", "psx", true}, {"ps2", "ps2", true},
                {"ps3", "ps3", false}, {"psp", "psp", true},
            };
            for (const auto &c : kCases) {
                bool playable = true;
                const QString mapped = mapRommSlugToDuoSystem(QString::fromLatin1(c.slug), {}, &playable);
                if (mapped != QLatin1String(c.expected) || playable != c.playable) {
                    return fail(QStringLiteral("RomM slug mapping failed for %1 (got %2 playable=%3)")
                                    .arg(QString::fromLatin1(c.slug), mapped).arg(playable ? 1 : 0));
                }
            }

            // 10B. Verify 0600 romm_auth.json secret storage (never in config.json)
            const QString testToken = QStringLiteral("romm_selftest_secret_bearer_token_98765");
            if (!RetroidLibrary::saveRommToken(testToken) || RetroidLibrary::loadRommToken() != testToken)
                return fail(QStringLiteral("Failed roundtripping 0600 romm_auth.json token"));
            struct stat stAuth{};
            if (::stat(QFile::encodeName(RetroidLibrary::rommAuthPath()).constData(), &stAuth) != 0 ||
                (stAuth.st_mode & 0777) != 0600) {
                return fail(QStringLiteral("romm_auth.json does not have strict 0600 permissions"));
            }

            // Pick an ephemeral localhost port for our local Python mock RomM 5.4.1 HTTP server
            quint16 mockPort = 0;
            {
                QTcpServer probe;
                if (!probe.listen(QHostAddress::LocalHost, 0))
                    return fail(QStringLiteral("Failed allocating ephemeral port for RomM mock server"));
                mockPort = probe.serverPort();
                probe.close();
            }

            const QString mockWorkDir = QDir::tempPath() + QStringLiteral("/duoretroid_romm_mock_%1").arg(mockPort);
            QDir(mockWorkDir).removeRecursively();
            QDir().mkpath(mockWorkDir);
            const QString mockScript = mockWorkDir + QStringLiteral("/mock_romm.py");
            const QString mockStateFile = mockWorkDir + QStringLiteral("/mock_state.json");

            // Write compact deterministic RomM 5.4.1 Python mock HTTP server supporting:
            //  - /api/heartbeat, /api/users/me, /api/platforms, /api/roms, /api/roms/{id}
            //  - /assets/covers/101.png (PNG image, checks Bearer auth)
            //  - /api/roms/{file_id}/files/content/{name} with simulated mid-transfer drop on first GET + HTTP 206 Range resume!
            //  - /api/devices, /api/sync/negotiate, /api/sync/sessions/{id}/complete
            //  - /api/saves, /api/saves/{id}/content, /api/saves/{id}/downloaded, /api/states, /api/states/{id}/content
            {
                QFile sf(mockScript);
                if (!sf.open(QIODevice::WriteOnly | QIODevice::Text))
                    return fail(QStringLiteral("Failed writing mock_romm.py"));
                sf.write(R"PY(
import hashlib, http.server, json, os, socketserver, struct, sys, urllib.parse, zlib

PORT = int(sys.argv[1])
STATE_PATH = sys.argv[2]
TOKEN = "romm_selftest_secret_bearer_token_98765"

DISC1_DATA = (b"PSX_DISC1_PAYLOAD_CHUNK_" * 2048) # 49152 bytes
DISC2_DATA = (b"PSX_DISC2_PAYLOAD_CHUNK_" * 1024) # 24576 bytes
DISC1_SHA1 = hashlib.sha1(DISC1_DATA).hexdigest()
DISC2_SHA1 = hashlib.sha1(DISC2_DATA).hexdigest()
SERVER_SAVE_V1 = b"ROMM_SERVER_SAVE_DATA_V1_GOLDEN_SUN_2026"
SERVER_SAVE_V1_SHA256 = hashlib.sha256(SERVER_SAVE_V1).hexdigest()
SERVER_STATE_V1 = b"ROMM_SERVER_STATE_SLOT0_DATA"

def make_png(w, h):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            r = (40 + (x * 160) // max(1, w)) & 255
            g = (90 + (y * 120) // max(1, h)) & 255
            b = 220
            raw.extend((r, g, b))
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")

PNG_COVER = make_png(96, 128)

def load_state():
    if os.path.exists(STATE_PATH):
        with open(STATE_PATH, "r", encoding="utf-8") as f:
            return json.load(f)
    return {
        "disc1_dropped_once": False,
        "range_206_hits": 0,
        "cover_bearer_ok": False,
        "saves_uploaded": 0,
        "states_uploaded": 0,
        "saves_acked": 0,
        "sessions_completed": 0,
        "last_save_slot": "",
    }

def save_state(st):
    with open(STATE_PATH, "w", encoding="utf-8") as f:
        json.dump(st, f)

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *args):
        pass

    def _send_json(self, code, obj):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _check_auth(self):
        return self.headers.get("Authorization", "") == f"Bearer {TOKEN}"

    def do_GET(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        st = load_state()

        if path == "/api/heartbeat":
            self._send_json(200, {
                "SYSTEM": {"VERSION": "5.4.1", "SHOW_SETUP_WIZARD": False},
                "FILESYSTEM": {"FS_PLATFORMS": ["gba", "ps", "switch"]},
                "DEVICE_INSTALL": {"ENABLED": True},
            })
            return

        if not self._check_auth():
            self._send_json(401, {"detail": "Unauthorized"})
            return

        if path == "/api/users/me":
            self._send_json(200, {
                "id": 1, "username": "duoplayer", "role": "admin",
                "enabled": True, "oauth_scopes": ["me.read", "roms.read", "assets.write"],
                "current_device_id": "dev-selftest-1",
            })
            return

        if path == "/api/platforms":
            self._send_json(200, [
                {"id": 1, "slug": "gba", "fs_slug": "gba", "name": "Game Boy Advance", "display_name": "GBA", "rom_count": 1, "fs_size_bytes": 16777216},
                {"id": 2, "slug": "ps", "fs_slug": "ps", "name": "PlayStation", "display_name": "PS1", "rom_count": 1, "fs_size_bytes": len(DISC1_DATA) + len(DISC2_DATA)},
                {"id": 3, "slug": "switch", "fs_slug": "switch", "name": "Nintendo Switch", "display_name": "Switch", "rom_count": 1, "fs_size_bytes": 4294967296},
            ])
            return

        if path == "/api/roms":
            items = [
                {
                    "id": 101, "platform_id": 1, "platform_slug": "gba", "platform_fs_slug": "gba",
                    "platform_display_name": "GBA", "name": "Chrono Trigger Advance",
                    "summary": "Classic RPG synced via RomM 5.4.1 with cloud saves and box art.",
                    "regions": ["USA"], "metadatum": {"genres": ["RPG"]},
                    "fs_name": "Chrono Trigger Advance (USA).gba", "fs_name_no_tags": "Chrono Trigger Advance",
                    "fs_extension": "gba", "fs_size_bytes": 34,
                    "has_simple_single_file": True, "has_multiple_files": False,
                    "path_cover_small": "/assets/covers/101.png", "path_cover_large": "/assets/covers/101.png",
                },
                {
                    "id": 102, "platform_id": 2, "platform_slug": "ps", "platform_fs_slug": "ps",
                    "platform_display_name": "PlayStation", "name": "Final Fantasy VII",
                    "summary": "Multi-disc PlayStation RPG testing HTTP 206 resume and M3U playlists.",
                    "regions": ["USA"], "metadatum": {"genres": ["RPG"]},
                    "fs_name": "Final Fantasy VII", "fs_name_no_tags": "Final Fantasy VII",
                    "fs_extension": "chd", "fs_size_bytes": len(DISC1_DATA) + len(DISC2_DATA),
                    "has_simple_single_file": False, "has_multiple_files": True,
                    "path_cover_small": "/assets/covers/101.png", "path_cover_large": "/assets/covers/101.png",
                },
                {
                    "id": 103, "platform_id": 3, "platform_slug": "switch", "platform_fs_slug": "switch",
                    "platform_display_name": "Nintendo Switch", "name": "Zelda TOTK",
                    "summary": "Browse and download only on SM6125.",
                    "regions": ["USA"], "metadatum": {"genres": ["Adventure"]},
                    "fs_name": "Zelda TOTK.nsp", "fs_name_no_tags": "Zelda TOTK",
                    "fs_extension": "nsp", "fs_size_bytes": 1048576,
                    "has_simple_single_file": True, "has_multiple_files": False,
                },
            ]
            self._send_json(200, {"items": items, "total": len(items), "limit": 200, "offset": 0})
            return

        if path == "/api/roms/102":
            self._send_json(200, {
                "id": 102, "platform_id": 2, "platform_slug": "ps", "platform_fs_slug": "ps",
                "name": "Final Fantasy VII", "fs_name": "Final Fantasy VII",
                "fs_size_bytes": len(DISC1_DATA) + len(DISC2_DATA),
                "has_simple_single_file": False, "has_multiple_files": True,
                "files": [
                    {"id": 5001, "rom_id": 102, "file_name": "Disc 1.chd", "file_path": "Disc 1.chd", "file_size_bytes": len(DISC1_DATA), "category": "game", "sha1_hash": DISC1_SHA1},
                    {"id": 5002, "rom_id": 102, "file_name": "Disc 2.chd", "file_path": "Disc 2.chd", "file_size_bytes": len(DISC2_DATA), "category": "game", "sha1_hash": DISC2_SHA1},
                ],
            })
            return

        if path == "/assets/covers/101.png":
            st["cover_bearer_ok"] = True
            save_state(st)
            self.send_response(200)
            self.send_header("Content-Type", "image/png")
            self.send_header("Content-Length", str(len(PNG_COVER)))
            self.end_headers()
            self.wfile.write(PNG_COVER)
            return

        # Multi-file per-file static resumable endpoint (uses RomFileSchema.id 5001 / 5002!)
        if path.startswith("/api/roms/5001/files/content/") or path.startswith("/api/roms/5002/files/content/"):
            is_d1 = path.startswith("/api/roms/5001/")
            data = DISC1_DATA if is_d1 else DISC2_DATA
            rng = self.headers.get("Range", "")
            start = 0
            if rng.startswith("bytes="):
                spec = rng[6:].split("-")[0]
                start = int(spec) if spec else 0
            if is_d1 and start == 0 and not st["disc1_dropped_once"]:
                # Deliberately send half and drop connection to test HTTP 206 resume!
                st["disc1_dropped_once"] = True
                save_state(st)
                half = len(data) // 2
                self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()
                self.wfile.write(data[:half])
                self.wfile.flush()
                self.close_connection = True
                return
            chunk = data[start:]
            if start > 0:
                st["range_206_hits"] += 1
                save_state(st)
                self.send_response(206)
                self.send_header("Content-Range", f"bytes {start}-{len(data)-1}/{len(data)}")
            else:
                self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("Content-Length", str(len(chunk)))
            self.end_headers()
            self.wfile.write(chunk)
            return

        if path == "/api/saves":
            self._send_json(200, [{
                "id": 701, "rom_id": 101, "user_id": 1,
                "file_name": "Chrono_Trigger_Advance__USA_.srm",
                "file_size_bytes": len(SERVER_SAVE_V1),
                "emulator": "mgba", "slot": "default",
                "content_hash": SERVER_SAVE_V1_SHA256,
                "updated_at": "2030-01-01T00:00:00Z",
            }])
            return

        if path == "/api/saves/701/content":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(SERVER_SAVE_V1)))
            self.end_headers()
            self.wfile.write(SERVER_SAVE_V1)
            return

        if path == "/api/states":
            self._send_json(200, [{
                "id": 801, "rom_id": 101, "user_id": 1,
                "file_name": "Chrono_Trigger_Advance__USA_.slot0.state",
                "file_size_bytes": len(SERVER_STATE_V1),
                "emulator": "mgba", "core": "mgba",
                "updated_at": "2030-01-01T00:00:00Z",
            }])
            return

        if path == "/api/states/801/content":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(SERVER_STATE_V1)))
            self.end_headers()
            self.wfile.write(SERVER_STATE_V1)
            return

        self._send_json(404, {"detail": "Not Found"})

    def do_POST(self):
        parsed = urllib.parse.urlparse(self.path)
        path = parsed.path
        qs = urllib.parse.parse_qs(parsed.query)
        cl = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(cl) if cl > 0 else b""
        st = load_state()

        if not self._check_auth():
            self._send_json(401, {"detail": "Unauthorized"})
            return

        if path == "/api/devices":
            self._send_json(201, {"device_id": "dev-selftest-1", "name": "Retroid Pocket Duo Lite", "created_at": "2026-12-06T00:00:00Z"})
            return

        if path == "/api/sync/negotiate":
            self._send_json(200, {
                "session_id": 42,
                "operations": [{
                    "action": "upload", "rom_id": 101, "save_id": 701,
                    "file_name": "Chrono_Trigger_Advance__USA_.srm", "slot": "default",
                    "emulator": "libretro", "reason": "local_newer",
                }],
                "total_upload": 1, "total_download": 0, "total_conflict": 0, "total_no_op": 0, "total_delete": 0,
            })
            return

        if path == "/api/saves":
            if b"name=\"saveFile\"" not in body:
                self._send_json(400, {"detail": "Missing saveFile part"})
                return
            st["saves_uploaded"] += 1
            st["last_save_slot"] = (qs.get("slot") or [""])[0]
            save_state(st)
            self._send_json(201, {
                "id": 702, "rom_id": 101, "user_id": 1,
                "file_name": "Chrono_Trigger_Advance__USA_.srm",
                "file_size_bytes": len(body), "emulator": "mgba",
                "slot": st["last_save_slot"], "content_hash": hashlib.sha256(body).hexdigest(),
                "updated_at": "2030-01-02T00:00:00Z",
            })
            return

        if path == "/api/saves/701/downloaded":
            st["saves_acked"] += 1
            save_state(st)
            self._send_json(200, {"ok": True})
            return

        if path == "/api/states":
            if b"name=\"stateFile\"" not in body:
                self._send_json(400, {"detail": "Missing stateFile part"})
                return
            st["states_uploaded"] += 1
            save_state(st)
            self._send_json(201, {
                "id": 802, "rom_id": 101, "user_id": 1,
                "file_name": "Chrono_Trigger_Advance__USA_.slot0.state",
                "file_size_bytes": len(body), "emulator": "mgba", "core": "mgba",
                "updated_at": "2030-01-02T00:00:00Z",
            })
            return

        if path.startswith("/api/sync/sessions/") and path.endswith("/complete"):
            st["sessions_completed"] += 1
            save_state(st)
            self._send_json(200, {"ok": True})
            return

        self._send_json(404, {"detail": "Not Found"})

    def do_PUT(self):
        cl = int(self.headers.get("Content-Length", "0"))
        if cl > 0:
            self.rfile.read(cl)
        self._send_json(200, {"ok": True})

class ReusableServer(socketserver.ThreadingTCPServer):
    allow_reuse_address = True
    daemon_threads = True

with ReusableServer(("127.0.0.1", PORT), Handler) as httpd:
    httpd.serve_forever()
)PY");
            }

            auto startMockServer = [&](QProcess &proc) -> bool {
                proc.start(QStringLiteral("python3"), {mockScript, QString::number(mockPort), mockStateFile});
                if (!proc.waitForStarted(3000))
                    return false;
                // Wait deterministically until TCP port is actually accepting connections
                QElapsedTimer waitT;
                waitT.start();
                while (waitT.elapsed() < 4000) {
                    QTcpSocket sock;
                    sock.connectToHost(QHostAddress::LocalHost, mockPort);
                    if (sock.waitForConnected(120)) {
                        sock.disconnectFromHost();
                        return true;
                    }
                    QThread::msleep(60);
                }
                return false;
            };
            auto stopMockServer = [&](QProcess &proc) {
                if (proc.state() != QProcess::NotRunning) {
                    proc.terminate();
                    if (!proc.waitForFinished(1500))
                        proc.kill();
                    proc.waitForFinished(1000);
                }
            };

            QProcess mockProc;
            if (!startMockServer(mockProc))
                return fail(QStringLiteral("Failed starting Python mock RomM 5.4.1 HTTP server"));

            const QString mockRommUrl = QStringLiteral("http://127.0.0.1:%1").arg(mockPort);

            // Configure RomM with an unreachable primary URL + working fallbackUrl to verify fallback failover!
            {
                RetroidConfig cfg = lib.config();
                cfg.romm.enabled = true;
                cfg.romm.serverUrl = QStringLiteral("http://127.0.0.1:1");
                cfg.romm.fallbackUrl = mockRommUrl;
                cfg.romm.saveSyncMode = QStringLiteral("auto");
                lib.setConfig(cfg);
                // Confirm secret token is NEVER written to config.json!
                QFile cfgF(RetroidLibrary::configPath());
                cfgF.open(QIODevice::ReadOnly);
                if (QString::fromUtf8(cfgF.readAll()).contains(testToken))
                    return fail(QStringLiteral("SECURITY VIOLATION: RomM token leaked into config.json!"));
            }
            deck.reconfigureRomm();

            // 10C. Heartbeat fallback + /api/users/me + /api/platforms + /api/roms + CBOR offline reload
            bool hbDone = false, hbOk = false;
            QString hbVer, hbErr, hbUrl;
            deck.rommClient()->checkHeartbeat([&](const RommHeartbeatInfo &hb) {
                hbDone = true;
                hbOk = hb.ok && hb.activeBaseUrl == mockRommUrl;
                hbVer = hb.version;
                hbErr = hb.errorMessage;
                hbUrl = hb.activeBaseUrl;
            });
            if (!waitUntil([&]() { return hbDone; }, 6000) || !hbOk || hbVer != QLatin1String("5.4.1")) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM heartbeat + fallback URL failover failed (done=%1 ok=%2 ver=%3 url=%4 err=%5)")
                                .arg(hbDone ? 1 : 0).arg(hbOk ? 1 : 0).arg(hbVer, hbUrl, hbErr));
            }

            bool userDone = false, userOk = false;
            QString fetchedUser;
            deck.rommClient()->verifyCurrentUser([&](bool ok, const RommUserInfo &u, const QString &) {
                userDone = true;
                userOk = ok;
                fetchedUser = u.username;
            });
            if (!waitUntil([&]() { return userDone; }, 5000) || !userOk || fetchedUser != QLatin1String("duoplayer")) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM /api/users/me verification failed"));
            }

            bool platDone = false;
            int platCount = 0;
            deck.rommClient()->fetchPlatforms({}, [&](bool ok, const QVector<RommPlatform> &ps, const QString &) {
                platDone = ok;
                platCount = ps.size();
            });
            if (!waitUntil([&]() { return platDone; }, 5000) || platCount != 3) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM /api/platforms fetch failed (count=%1)").arg(platCount));
            }

            bool catDone = false, catOk = false;
            deck.syncRommCatalog(true, [&](bool ok, const QString &) {
                catDone = true;
                catOk = ok;
            });
            if (!waitUntil([&]() { return catDone; }, 6000) || !catOk || lib.rommCatalog().size() != 3) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM catalog sync failed (items=%1)").arg(lib.rommCatalog().size()));
            }
            const RomEntry *swRom = lib.findRomByRommId(103);
            if (!swRom || swRom->playableOnDevice || swRom->installedLocally) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Switch RomM entry not marked cloud-only & browse-only on SM6125"));
            }

            // 10D. Cover art fetch + disk cache (same-origin Bearer checked by mock!)
            bool covDone = false;
            QString covPath;
            deck.rommClient()->downloadCover(101, QStringLiteral("/assets/covers/101.png"), true, [&](bool ok, const QString &p) {
                covDone = ok;
                covPath = p;
            });
            if (!waitUntil([&]() { return covDone; }, 5000) || !QFileInfo::exists(covPath)) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM cover download & cache failed"));
            }
            lib.setBoxArtForRommId(101, covPath);

            // Verify offline CBOR cache reload works with server STOPPED!
            stopMockServer(mockProc);
            {
                RetroidLibrary offlineLib;
                if (offlineLib.rommCatalog().size() != 3 || !offlineLib.findRomByRommId(102)) {
                    return fail(QStringLiteral("Offline romm_catalog.cbor reload failed while server stopped"));
                }
            }
            if (!startMockServer(mockProc))
                return fail(QStringLiteral("Failed restarting mock RomM server after offline CBOR check"));

            // 10E. Multi-file download with simulated mid-transfer disconnect -> HTTP 206 Range resume -> atomic install -> .m3u -> Eviction!
            const RommRomItem *ff7Item = lib.findRommCatalogItem(102);
            if (!ff7Item) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Missing FF7 multi-file RomM catalog item 102"));
            }
            bool dlCompleted = false;
            QString dlEntryPath;
            QObject::connect(deck.rommDownloads(), &RommDownloadManager::jobCompleted, [&](const QString &, int rid, const QString &ep) {
                if (rid == 102) {
                    dlCompleted = true;
                    dlEntryPath = ep;
                }
            });
            deck.rommDownloads()->enqueueDownload(*ff7Item);
            if (!waitUntil([&]() { return dlCompleted; }, 10000)) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Multi-file HTTP 206 resumable download did not complete"));
            }
            if (!dlEntryPath.endsWith(QLatin1String(".m3u"), Qt::CaseInsensitive) || !QFileInfo::exists(dlEntryPath) ||
                !deck.rommDownloads()->isRomInstalledLocally(102)) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Multi-file download did not produce .m3u or local installed index (%1)").arg(dlEntryPath));
            }
            // Verify zero .part files leaked into ~/DuoLibrary/Games/ROMs/
            {
                QDirIterator pit(RetroidLibrary::romsRootDir(), {QStringLiteral("*.part")}, QDir::Files, QDirIterator::Subdirectories);
                if (pit.hasNext()) {
                    stopMockServer(mockProc);
                    return fail(QStringLiteral("Found leaked .part file inside ROMs folder: %1").arg(pit.next()));
                }
            }

            // Capture live unified RomM + Local dual-screen screenshots BEFORE evicting FF7!
            deck.m_header->setActiveTab(RetroidDeckWindow::TabLibrary);
            deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabLibrary);
            deck.selectSystem(QStringLiteral("all"), false);
            pumpEvents(250);
            if (!shotDir.isEmpty()) {
                stage.grab().save(shotDir + QStringLiteral("/duoretroid_romm_stage.png"));
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_romm_deck.png"));
            }

            // Verify Downloads sub-tab strict 800x520 bounds + screenshot
            deck.m_header->setActiveTab(RetroidDeckWindow::TabCores);
            deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabCores);
            deck.m_downloadsTabBtn->click();
            deck.refreshDownloadsList();
            pumpEvents(150);
            const QPoint dlEvictBr = deck.m_dlEvictBtn->mapTo(&deck, QPoint(deck.m_dlEvictBtn->width(), deck.m_dlEvictBtn->height()));
            if (dlEvictBr.x() > deck.width() || dlEvictBr.y() > deck.height()) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Downloads sub-tab clipped 800x520 (%1,%2 > %3x%4)")
                                .arg(dlEvictBr.x()).arg(dlEvictBr.y()).arg(deck.width()).arg(deck.height()));
            }
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_downloads.png"));

            // Verify RomM Settings dialog strict <= 680x440 bounds + screenshot
            {
                auto rommDlg = deck.createRommSettingsDialog();
                if (!rommDlg || rommDlg->width() > 680 || rommDlg->height() > 440 ||
                    rommDlg->width() > 800 || rommDlg->height() > 520) {
                    stopMockServer(mockProc);
                    return fail(QStringLiteral("RomM Settings dialog exceeded 680x440 bounds"));
                }
                if (!shotDir.isEmpty()) {
                    rommDlg->show();
                    pumpEvents(120);
                    rommDlg->grab().save(shotDir + QStringLiteral("/duoretroid_romm_settings.png"));
                    rommDlg->hide();
                }
            }

            // Verify clean Eviction removes downloaded multi-file ROM while preserving cloud catalog!
            QString evictErr;
            if (!deck.rommDownloads()->evictRom(102, &evictErr) ||
                QFileInfo::exists(dlEntryPath) ||
                deck.rommDownloads()->isRomInstalledLocally(102) ||
                !lib.findRommCatalogItem(102)) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM local ROM eviction failed: %1").arg(evictErr));
            }

            // 10F. Save & State Pre-Launch Pull (with atomic pre-download backup!) + Post-Exit Push + Mid-Sync Kill Offline Queue + Auto-Flush!
            const RomEntry *gbaLinked = lib.findRomByRommId(101);
            if (!gbaLinked || !gbaLinked->installedLocally) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Local GBA ROM did not link to RomM ID 101"));
            }
            const QString gbaSavePath = RetroidLibrary::saveRamPathForRom(*gbaLinked);
            {
                QFile sf(gbaSavePath);
                sf.open(QIODevice::WriteOnly);
                sf.write("OLD_LOCAL_SAVE_BEFORE_PULL");
            }
            bool pullDone = false, pulledAny = false;
            deck.rommSync()->pullBeforeLaunch(*gbaLinked, QStringLiteral("mgba"), [&](bool pulled, const QString &) {
                pullDone = true;
                pulledAny = pulled;
            });
            if (!waitUntil([&]() { return pullDone; }, 6000) || !pulledAny) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM pre-launch save/state pull failed"));
            }
            // Verify pulled save contents + atomic pre-download backup snapshot in save_backups/gba/
            {
                QFile sf(gbaSavePath);
                sf.open(QIODevice::ReadOnly);
                if (sf.readAll() != "ROMM_SERVER_SAVE_DATA_V1_GOLDEN_SUN_2026") {
                    stopMockServer(mockProc);
                    return fail(QStringLiteral("Pulled RomM save content mismatch"));
                }
                const QStringList baks = QDir(RommSyncManager::saveBackupsDir() + QStringLiteral("/gba")).entryList({QStringLiteral("*.bak")}, QDir::Files);
                if (baks.isEmpty()) {
                    stopMockServer(mockProc);
                    return fail(QStringLiteral("Pre-download atomic local save backup snapshot missing!"));
                }
            }

            // Modify local save + state, KILL mock server mid-sync, verify offline queue persisted in DuoSqliteStore + Offline banner visible!
            {
                QFile sf(gbaSavePath);
                sf.open(QIODevice::WriteOnly);
                sf.write("MODIFIED_OFFLINE_SAVE_DATA_V2");
                const auto slots = RetroidLibrary::saveSlotsForRom(*gbaLinked);
                QFile stf(slots.first().statePath);
                stf.open(QIODevice::WriteOnly);
                stf.write("MODIFIED_OFFLINE_STATE_SLOT0_V2");
            }
            stopMockServer(mockProc);

            bool pushOfflineDone = false, pushOfflineOk = true;
            deck.rommSync()->pushAfterSession(*gbaLinked, QStringLiteral("mgba"),
                                              QDateTime::currentDateTimeUtc().toString(Qt::ISODate), 12000,
                                              [&](bool ok, const QString &) {
                                                  pushOfflineDone = true;
                                                  pushOfflineOk = ok;
                                              });
            if (!waitUntil([&]() { return pushOfflineDone; }, 6000) || pushOfflineOk ||
                deck.rommSync()->pendingQueueCount() < 1) {
                return fail(QStringLiteral("Offline mid-sync push did not persist pending queue (queued=%1)")
                                .arg(deck.rommSync()->pendingQueueCount()));
            }
            deck.m_header->setActiveTab(RetroidDeckWindow::TabLibrary);
            deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabLibrary);
            pumpEvents(120);
            if (!deck.m_offlineBanner || !deck.m_offlineBanner->isVisible()) {
                return fail(QStringLiteral("Offline Mode banner did not appear when RomM server was killed mid-sync"));
            }

            // Restart mock server -> trigger heartbeat reconnect -> verify automatic self-healing queue flush!
            if (!startMockServer(mockProc))
                return fail(QStringLiteral("Failed restarting mock RomM server for auto-flush test"));
            deck.rommSync()->checkReconnectNow();
            if (!waitUntil([&]() { return deck.rommSync()->pendingQueueCount() == 0 && !deck.rommSync()->isOffline(); }, 8000)) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("Offline sync queue did not auto-flush upon heartbeat reconnect (remaining=%1)")
                                .arg(deck.rommSync()->pendingQueueCount()));
            }

            // Also verify 3-way negotiated save sync (/api/devices -> /api/sync/negotiate -> /complete)
            bool negDone = false, negOk = false;
            deck.rommSync()->syncSavesNegotiated({*gbaLinked}, [&](bool ok, int, int, const QString &) {
                negDone = true;
                negOk = ok;
            });
            if (!waitUntil([&]() { return negDone; }, 6000) || !negOk) {
                stopMockServer(mockProc);
                return fail(QStringLiteral("RomM 3-way /api/sync/negotiate failed"));
            }
            pumpEvents(200);

            stopMockServer(mockProc);

            // Assert mock server recorded HTTP 206 resume, Bearer cover auth, save upload with slot="default", state upload, ack, and session complete!
            {
                QFile msf(mockStateFile);
                msf.open(QIODevice::ReadOnly);
                const QJsonObject mso = QJsonDocument::fromJson(msf.readAll()).object();
                if (!mso.value(QStringLiteral("disc1_dropped_once")).toBool() ||
                    mso.value(QStringLiteral("range_206_hits")).toInt() < 1 ||
                    !mso.value(QStringLiteral("cover_bearer_ok")).toBool() ||
                    mso.value(QStringLiteral("saves_uploaded")).toInt() < 2 ||
                    mso.value(QStringLiteral("states_uploaded")).toInt() < 1 ||
                    mso.value(QStringLiteral("saves_acked")).toInt() < 1 ||
                    mso.value(QStringLiteral("sessions_completed")).toInt() < 1 ||
                    mso.value(QStringLiteral("last_save_slot")).toString() != QLatin1String("default")) {
                    return fail(QStringLiteral("Mock RomM server telemetry assertions failed: %1")
                                    .arg(QString::fromUtf8(QJsonDocument(mso).toJson(QJsonDocument::Compact))));
                }
            }
            QDir(mockWorkDir).removeRecursively();
            std::printf("PASS: RomM 5.4.1 full E2E verified (14-slug map, 0600 auth, fallback URL, CBOR offline cache, cover cache, HTTP 206 multi-file resume + M3U + eviction, save/state pull+backup+offline-queue+auto-flush, strict 800x520 UI bounds)\n");
        }

        std::printf("DUORETROID_SELFTEST_PASS\n");
        return 0;
    }
};

} // namespace duoretroid

int main(int argc, char *argv[]) {
    // Safety guard: never allow selftest mock ROMs/BIOS ("MOCK_BIOS") to clobber a real user HOME!
    QTemporaryDir autoSandboxHome;
    if (qEnvironmentVariableIsEmpty("DUORETROID_SELFTEST_ALLOW_REAL_HOME")) {
        const QString curHome = QString::fromLocal8Bit(qgetenv("HOME"));
        if (curHome.isEmpty() || curHome == QLatin1String("/home/duo") || curHome == QLatin1String("/root")) {
            if (autoSandboxHome.isValid()) {
                const QByteArray sb = autoSandboxHome.path().toLocal8Bit();
                qputenv("HOME", sb);
                qputenv("XDG_CONFIG_HOME", sb + "/.config");
                qputenv("XDG_DATA_HOME", sb + "/.local/share");
                qputenv("XDG_CACHE_HOME", sb + "/.cache");
            }
        }
    }

    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setSwapInterval(1);
    glFmt.setDepthBufferSize(0);
    glFmt.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(glFmt);

    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duoretroid"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();

    app.setApplicationName(QStringLiteral("duoretroid"));
    app.setApplicationDisplayName(QStringLiteral("DuoRetroid"));
    app.setApplicationVersion(QStringLiteral(DUORETROID_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoRetroid);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoRetroid));

    QCommandLineParser parser;
    QCommandLineOption coreOpt(QStringLiteral("mock-core"), QStringLiteral("Path to mock_ds_libretro.so"), QStringLiteral("path"));
    QCommandLineOption httpOpt(QStringLiteral("mock-http"), QStringLiteral("Mock HTTP server URL for scraper & Buildbot"), QStringLiteral("url"));
    QCommandLineOption shotOpt(QStringLiteral("shot-dir"), QStringLiteral("Screenshot directory"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Single screen"));
    parser.addOption(coreOpt);
    parser.addOption(httpOpt);
    parser.addOption(shotOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duoretroid::DuoRetroidSelfTest::run(parser.value(coreOpt), parser.value(httpOpt),
                                               parser.value(shotOpt), parser.isSet(singleOpt));
}
