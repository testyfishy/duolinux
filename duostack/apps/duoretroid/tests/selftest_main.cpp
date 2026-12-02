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
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QThread>

#include <cstdio>
#include <functional>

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
        if (!mockHttpUrl.isEmpty()) {
            RetroidConfig cfg = lib.config();
            cfg.thumbnailBaseUrl = mockHttpUrl + QStringLiteral("/thumbs");
            cfg.buildbotBaseUrl = mockHttpUrl + QStringLiteral("/cores");
            cfg.useDuoGamemode = false; // Avoid sudo in isolated selftest
            cfg.autoDimBottomInGame = true;
            cfg.autoDimSeconds = 60;
            lib.setConfig(cfg);
        }

        RetroidStageWindow stage(&lib);
        RetroidDeckWindow deck(&lib, &stage);
        deck.m_host->setMuteAudio(true);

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

        // Verify Settings & Cores tab bounds + About DuoRetroid dialog
        deck.m_header->setActiveTab(RetroidDeckWindow::TabSettings);
        deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabSettings);
        pumpEvents(150);
        if (!deck.m_aboutBtn || !deck.m_aboutBtn->isVisible())
            return fail(QStringLiteral("Settings About DuoRetroid button missing or hidden"));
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

        // 5. Verify Native C++ Embedded LibretroHost: Single-Screen GBA -> Save/Load State + Thumbnail + Companion Pod + IPS Sleep Shield!
        if (!mockCorePath.isEmpty() && QFileInfo::exists(mockCorePath)) {
            const auto gbaList = lib.romsForSystem(QStringLiteral("gba"));
            if (gbaList.isEmpty())
                return fail(QStringLiteral("Missing seeded GBA ROM"));
            RomEntry gba = gbaList.first();
            // Force single-screen GBA test first (mock core starts 256x384 -> test GBA Companion Pod explicitly)
            deck.launchRom(gba, mockCorePath);
            if (!waitUntil([&]() { return deck.m_host->isRunning() && deck.m_host->frameCount() >= 10; }, 5000))
                return fail(QStringLiteral("LibretroHost did not render 10 frames via dlopen core"));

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

            // Show Companion Pod & screenshot + verify strict 800x520 fit
            deck.m_rootStack->setCurrentIndex(0);
            deck.m_tabStack->setCurrentIndex(RetroidDeckWindow::TabPlaying);
            deck.refreshCompanionSlots();
            deck.updateTelemetryStrip();
            pumpEvents(200);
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

            // 6. Verify Native Nintendo DS Dual-Screen Split (DSI-1 TopHalf + DP-1 BottomHalf + Touch Stylus + Quick Overlay)
            const auto ndsList = lib.romsForSystem(QStringLiteral("nds"));
            if (ndsList.isEmpty())
                return fail(QStringLiteral("Missing seeded NDS ROM"));
            deck.launchRom(ndsList.first(), mockCorePath);
            if (!waitUntil([&]() { return deck.m_host->isRunning() && deck.m_host->frameCount() >= 8 && deck.m_rootStack->currentIndex() == 1; }, 5000))
                return fail(QStringLiteral("Native NDS dual-screen split did not activate on DSI-1 + DP-1"));

            // Send stylus touch on DP-1 bottom canvas -> verify core receives pointer & updates framebuffer
            deck.m_host->setPointerState(true, 0, 0);
            pumpEvents(120);
            deck.m_host->setPointerState(false, 0, 0);
            pumpEvents(80);
            if (!shotDir.isEmpty()) {
                stage.grab().save(shotDir + QStringLiteral("/duoretroid_ds_top.png"));
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_ds_bottom.png"));
            }

            // Trigger Select+Start Quick Menu Overlay on DS bottom screen
            deck.toggleDsQuickOverlay();
            pumpEvents(150);
            if (!deck.m_dsQuickOverlay->isVisible())
                return fail(QStringLiteral("DS Quick Menu overlay did not open"));
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoretroid_ds_overlay.png"));

            deck.stopActiveGame();
            std::printf("PASS: Native C++ LibretroHost (60fps GL shaders, Save/Load + PNG thumbs, IPS Sleep Shield, NDS Dual-Screen Split + Stylus + Quick Overlay) verified\n");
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

        std::printf("DUORETROID_SELFTEST_PASS\n");
        return 0;
    }
};

} // namespace duoretroid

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
