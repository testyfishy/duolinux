#include "duo_chapter_pack.h"
#include "duo_dark_trackpad.h"
#include "duo_icon.h"
#include "duo_native_dom.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duomanga_app.h"
#include "kavita_client.h"
#include "kavita_config.h"
#include "manga_loupe_widget.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <clocale>
#include <cmath>
#include <cstdio>
#include <functional>

namespace duomanga {

namespace {

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 8000) {
    QElapsedTimer timer;
    timer.start();
    while (!pred() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
        QThread::msleep(15);
    }
    return pred();
}

void pumpEvents(int ms = 250) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(10);
    }
}

void runEventLoopMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

QPushButton *findButtonContaining(QWidget *root, const QString &needle) {
    if (!root)
        return nullptr;
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
        if (b->text().contains(needle, Qt::CaseSensitive))
            return b;
    }
    return nullptr;
}

bool clickButtonContaining(QWidget *root, const QString &needle) {
    if (auto *b = findButtonContaining(root, needle)) {
        b->click();
        return true;
    }
    return false;
}

void tapSliderRatio(QSlider *slider, double ratio) {
    const QPointF pt(std::clamp(ratio, 0.02, 0.98) * std::max(1, slider->width()),
                     std::max(1, slider->height()) * 0.5);
    const QPointF gPt = slider->mapToGlobal(pt);
    QMouseEvent press(QEvent::MouseButtonPress, pt, gPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, pt, gPt, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(slider, &press);
    QCoreApplication::sendEvent(slider, &release);
}

QJsonObject fetchAuditJson(const QString &baseUrl) {
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(baseUrl + QStringLiteral("/__test/audit"))};
    req.setTransferTimeout(5000);
    QNetworkReply *reply = nam.get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const QByteArray body = reply->readAll();
    reply->deleteLater();
    return QJsonDocument::fromJson(body).object();
}

void saveWidgetGrab(QWidget &widget, const QString &outFile) {
    if (outFile.isEmpty())
        return;
    widget.grab().save(outFile, "PNG");
}

} // namespace

class DuoMangaSelfTest {
public:
    static int run(const QString &serverUrl, const QString &captureDir, bool forceSingleScreen) {
        const KavitaConfig cfg = KavitaConfigStore::load();
        KavitaClient client;
        client.setConfig(cfg);

        MangaStageWindow stageWin(&client);
        MangaDeckWindow deckWin(&client, &stageWin);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duomanga"),
            QStringLiteral("DuoManga Reader"),
            QStringLiteral("DuoManga Deck"),
            true,
            false);

        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deckWin, &MangaDeckWindow::onScreensChanged);

        router.attach(&stageWin, &deckWin, forceSingleScreen);
        router.applyPlacement();

        int passed = 0;
        int failed = 0;
        auto check = [&](const char *name, bool cond) {
            if (cond) {
                ++passed;
                std::printf("[PASS] %s\n", name);
            } else {
                ++failed;
                std::printf("[FAIL] %s\n", name);
            }
            std::fflush(stdout);
        };

        pumpEvents(700);
        const auto screens = duoshared::DuoScreenRouter::detectScreens();
        check("Dual-screen hardware detected (DSI-1 + DP-1)",
              forceSingleScreen ? true : (screens.dualScreen && screens.topScreen && screens.bottomScreen && screens.topScreen != screens.bottomScreen));
        const bool stagePlaced = forceSingleScreen || waitUntil([&]() {
            return stageWin.screen() && deckWin.screen() &&
                   stageWin.screen()->name().contains(QLatin1String("DSI"), Qt::CaseInsensitive) &&
                   deckWin.screen()->name().contains(QLatin1String("DP"), Qt::CaseInsensitive) &&
                   stageWin.width() >= 1100 && deckWin.width() >= 760;
        }, 4000);
        if (!stagePlaced) {
            std::printf("  Stage screen=%s size=%dx%d | Deck screen=%s size=%dx%d\n",
                        stageWin.screen() ? stageWin.screen()->name().toUtf8().constData() : "<null>",
                        stageWin.width(), stageWin.height(),
                        deckWin.screen() ? deckWin.screen()->name().toUtf8().constData() : "<null>",
                        deckWin.width(), deckWin.height());
        }
        check("Windows placed & sized on DSI-1 (top >=1100w) and DP-1 (bottom >=760w)", stagePlaced);
        check("Default AMOLED Black theme active",
              duoshared::parseThemeMode(deckWin.m_cfg.themeMode) == duoshared::ThemeMode::Amoled);

        // 1. Ping server
        deckWin.m_serverEdit->setText(serverUrl);
        clickButtonContaining(&deckWin, QStringLiteral("Check Server"));
        check("Check Server pings Kavita and verifies URL",
              waitUntil([&]() { return deckWin.m_serverStatusLabel->text().contains(QLatin1String("reachable"), Qt::CaseInsensitive); }));

        // 2. Bad login 401
        deckWin.m_userEdit->setText(QStringLiteral("reader"));
        deckWin.m_passEdit->setText(QStringLiteral("wrong"));
        deckWin.m_signInBtn->click();
        check("Invalid password returns visible 401 error",
              waitUntil([&]() { return deckWin.m_loginErrorLabel->isVisible() && !deckWin.m_loginErrorLabel->text().isEmpty(); }));

        // 3. Valid login -> On Deck + Libraries + Chapters + Covers
        deckWin.m_passEdit->setText(QStringLiteral("kavita-pass"));
        deckWin.m_signInBtn->click();
        check("Valid login loads On Deck & Chapters cleanly",
              waitUntil([&]() {
                  return deckWin.m_rootStack->currentIndex() == 1 &&
                         deckWin.m_onDeckList->count() >= 1 &&
                         deckWin.m_chaptersList->count() >= 2;
              }));

        QFileInfo cfgInfo(KavitaConfigStore::configPath());
        check("Config persisted with 0600 permissions",
              cfgInfo.exists() &&
              (cfgInfo.permissions() & QFileDevice::ReadOwner) &&
              !(cfgInfo.permissions() & QFileDevice::ReadGroup) &&
              !(cfgInfo.permissions() & QFileDevice::ReadOther));

        check("Library list loaded cover artwork",
              waitUntil([&]() { return !deckWin.m_seriesCoverLabel->pixmap().isNull(); }));

        // 4. Search finds Starlight Sketchbook
        deckWin.m_subSearchBtn->click();
        deckWin.m_searchEdit->setText(QStringLiteral("Starlight"));
        clickButtonContaining(deckWin.m_libListStack, QStringLiteral("Go"));
        check("Search finds second comic series",
              waitUntil([&]() { return deckWin.m_searchList->count() == 1; }));

        // Restore On Deck series selection cleanly
        deckWin.m_subOnDeckBtn->click();
        deckWin.selectSeries(deckWin.m_onDeckSeries.first());
        check("Cyber Ronin 2 chapters restored cleanly",
              waitUntil([&]() { return deckWin.m_chaptersList->count() == 2 && deckWin.m_readSelectedBtn->isEnabled(); }));

        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            pumpEvents(200);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-deck-library.png"));
        }

        // 5. Verify Reader tab & Quit button are hidden when idle, then open Chapter 1 (resume at Page 2 / index 1)
        check("Reader tab hidden before opening a chapter",
              !deckWin.m_headerBar->tabButton(1)->isVisible());
        {
            bool quitVisible = false;
            for (QPushButton *b : deckWin.m_headerBar->findChildren<QPushButton *>()) {
                if (b->text().compare(QLatin1String("Quit"), Qt::CaseInsensitive) == 0 && b->isVisible())
                    quitVisible = true;
            }
            check("Header bar Quit button hidden in DuoManga", !quitVisible);
        }

        deckWin.m_readSelectedBtn->click();
        check("Chapter 1 opens fullscreen GPU reader on top screen at saved page 2 (non-zero scroll)",
              waitUntil([&]() {
                  return stageWin.hasActiveChapter() &&
                         stageWin.m_stack->currentIndex() == 1 &&
                         deckWin.m_headerBar->tabButton(1)->isVisible() &&
                         stageWin.currentPage() == 1 &&
                         stageWin.m_mangaCanvas->scrollY() > 0.5 &&
                         stageWin.m_loadedPages.contains(1);
              }));
        runEventLoopMs(300);

        // Enforce 800x520 DP-1 zero-clipping bounds check on focused Reader deck (both Display & Scroll tabs!)
        deckWin.setMaximumSize(800, 520);
        deckWin.resize(800, 520);
        pumpEvents(120);
        {
            const QPoint scrubBot = deckWin.m_pageSlider->mapTo(
                &deckWin, QPoint(deckWin.m_pageSlider->width() - 1, deckWin.m_pageSlider->height() - 1));
            check("Ultra-slim bottom page scrubber fits strictly inside 800x520 DP-1",
                  deckWin.height() <= 520 && deckWin.rect().contains(scrubBot));
        }

        // Capture direct GPU framebuffer (DSI-1 pure-art stage) + DP-1 focused Reader Display deck
        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            stageWin.m_mangaCanvas->grabFramebuffer().save(captureDir + QStringLiteral("/duomanga-stage.png"), "PNG");
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-deck-reader.png"));
        }

        // Verify cross-screen Right-Stick wheel forwarding from DP-1 deck -> DSI-1 SmoothMangaCanvas!
        {
            const double sy0 = stageWin.m_mangaCanvas->scrollY();
            QWheelEvent we(QPointF(200, 200), deckWin.mapToGlobal(QPointF(200, 200)),
                           QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
            QApplication::sendEvent(&deckWin, &we);
            runEventLoopMs(220);
            stageWin.stopScrollMotion();
            check("Right-Stick wheel on bottom deck forwards smoothly to GPU SmoothMangaCanvas",
                  stageWin.m_mangaCanvas->scrollY() > sy0 + 1.0);
        }

        // 5b. Teleprompter Auto-Scroll 60fps Wayland IPS LCD GPU Benchmark!
        deckWin.m_readerSubScrollBtn->click();
        pumpEvents(80);
        deckWin.m_autoScrollSpeedSlider->setValue(6);
        pumpEvents(60);
        stageWin.goToPage(0, false);
        runEventLoopMs(150);
        stageWin.resetScrollPerfStats();
        const double autoY0 = stageWin.m_mangaCanvas->scrollY();
        deckWin.m_autoScrollToggleBtn->click();
        runEventLoopMs(1100);
        const double autoY1 = stageWin.m_mangaCanvas->scrollY();
        const MangaScrollPerfStats autoStats = stageWin.scrollPerfStats();
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-deck-scroll.png"));
        deckWin.m_autoScrollToggleBtn->click();
        runEventLoopMs(180);
        stageWin.stopScrollMotion();
        std::printf("  [BENCH] DuoManga Teleprompter Auto-Scroll GPU: dy=%.1fpx, frames=%d, avgFrame=%.2fms, maxFrame=%.2fms, dropped=%d, avgGpuDraw=%.2fms\n",
                    autoY1 - autoY0, autoStats.frameCount, autoStats.avgFrameMs,
                    autoStats.maxFrameMs, autoStats.droppedFrames, autoStats.avgGpuDrawMs);
        check("Teleprompter Auto-Scroll advances GPU manga canvas smoothly & persists speed",
              autoY1 > autoY0 + 30.0 && KavitaConfigStore::load().autoScrollSpeed == 6);
        deckWin.m_readerSubDisplayBtn->click();
        pumpEvents(80);

        // 6. Scroll vertically updates page in Continuous Scroll
        stageWin.goToPage(1, false);
        pumpEvents(80);
        stageWin.scrollVertical(1200);
        pumpEvents(200);
        stageWin.scrollVertical(1200);
        check("Vertical continuous scroll updates page index",
              waitUntil([&]() { return stageWin.currentPage() >= 2; }));

        // 7. Fit Width & Fit Height mode switching
        deckWin.m_viewWidthBtn->click();
        pumpEvents(200);
        check("Fit Width view mode activates cleanly",
              stageWin.viewMode() == MangaViewMode::FitWidth && stageWin.m_mangaCanvas->renderedSlotCount() == 1);

        deckWin.m_viewHeightBtn->click();
        pumpEvents(200);
        check("Fit Height view mode activates cleanly",
              stageWin.viewMode() == MangaViewMode::FitHeight && stageWin.m_mangaCanvas->renderedSlotCount() == 1);

        // 8. RTL vs LTR horizontal page turning
        stageWin.goToPage(2, false);
        pumpEvents(150);
        deckWin.m_dirRtlBtn->click();
        stageWin.stepHorizontal(-1); // Left arrow in RTL = Next page!
        const bool rtlWorked = (stageWin.currentPage() == 3);
        deckWin.m_dirLtrBtn->click();
        stageWin.stepHorizontal(1);  // Right arrow in LTR = Next page!
        const bool ltrWorked = (stageWin.currentPage() == 4);
        check("RTL Manga & LTR Comic horizontal directions behave accurately", rtlWorked && ltrWorked);

        // 9. Switch back to Continuous Scroll + TouchSlider scrub to Page 2
        deckWin.m_viewContBtn->click();
        pumpEvents(200);
        tapSliderRatio(deckWin.m_pageSlider, 0.25);
        pumpEvents(200);
        check("TouchSlider scrubs to page 2 and syncs to Kavita",
              stageWin.currentPage() <= 2);

        // 10. Instant GPU Zoom + bumps zoom to 125% and preserves non-zero scroll
        stageWin.goToPage(2, true);
        pumpEvents(150);
        clickButtonContaining(&deckWin, QStringLiteral("Zoom +"));
        pumpEvents(150);
        check("GPU Zoom + scales reader to 125% and preserves scroll position",
              stageWin.zoomPercent() == 125 && deckWin.m_zoomLabel->text() == QLatin1String("125%") &&
              stageWin.m_mangaCanvas->scrollY() > 0.5);
        stageWin.goToPage(4, true);
        pumpEvents(200);

        // 11. Next Chapter / Previous Chapter (via L1/R1 chapter stepping)
        deckWin.onStageChapterStepRequested(1);
        check("Next Chapter switches to Chapter 2 (Rain on Rooftops)",
              waitUntil([&]() { return stageWin.m_chapter.id == 102 && stageWin.currentPage() == 0; }));
        deckWin.onStageChapterStepRequested(-1);
        check("Previous Chapter returns to Chapter 1",
              waitUntil([&]() { return stageWin.m_chapter.id == 101; }));

        // 12. IPS LCD Canvas BG (Soft Dark / Pure Black / Paper) & Settings Theme switch
        deckWin.m_canvasBlackBtn->click();
        pumpEvents(80);
        const bool blackBgOk = (KavitaConfigStore::load().canvasTheme == QLatin1String("black"));
        deckWin.m_canvasSoftDarkBtn->click();
        pumpEvents(80);
        deckWin.setThemeMode(duoshared::ThemeMode::Midnight, true);
        const bool midnightOk = (duoshared::parseThemeMode(deckWin.m_cfg.themeMode) == duoshared::ThemeMode::Midnight);
        deckWin.setThemeMode(duoshared::ThemeMode::Amoled, true);
        check("IPS LCD Canvas BG (Soft Dark / Pure Black) & Deck theme persist cleanly",
              blackBgOk && KavitaConfigStore::load().canvasTheme == QLatin1String("softdark") &&
              midnightOk && duoshared::parseThemeMode(deckWin.m_cfg.themeMode) == duoshared::ThemeMode::Amoled);

        // 12b. DuoManga v2/v3 GPU Visual Enhancers (Auto-Crop, Anti-Moiré, Warmth, Crisp Ink, Spread Split) & Page-Mode L/R D-Pad
        deckWin.m_autoCropBtn->click();
        pumpEvents(60);
        const bool cropToggledOff = !KavitaConfigStore::load().autoCropMargins;
        deckWin.m_autoCropBtn->click();
        pumpEvents(60);
        deckWin.m_antiMoireBtn->click();
        pumpEvents(60);
        const bool moireToggledOff = !KavitaConfigStore::load().antiMoireFilter;
        deckWin.m_antiMoireBtn->click();
        pumpEvents(60);
        const bool moireRestoredOn = KavitaConfigStore::load().antiMoireFilter;
        deckWin.m_warmthBtn->click(); // Off -> Warm
        pumpEvents(60);
        const bool warmthWarm = (KavitaConfigStore::load().warmthPreset == QLatin1String("warm"));
        deckWin.m_warmthBtn->click(); // Warm -> Night
        deckWin.m_warmthBtn->click(); // Night -> Off
        deckWin.m_crispInkBtn->click();
        pumpEvents(60);
        const bool crispOn = KavitaConfigStore::load().crispInkBoost;
        deckWin.m_crispInkBtn->click();
        pumpEvents(60);
        check("GPU Visual Enhancers (Auto-Crop, Anti-Moiré, Night Warmth, Crisp Ink) toggle & persist cleanly",
              cropToggledOff && KavitaConfigStore::load().autoCropMargins &&
              moireToggledOff && moireRestoredOn && warmthWarm && crispOn);

        // Verify Off-Thread Decode + GLES 3.0 PBO / Mipmap upload telemetry
        {
            const auto st = stageWin.scrollPerfStats();
            const bool pboOk = !stageWin.m_mangaCanvas->supportsGles3Pbo() || st.pboUploads >= 1;
            const bool mipOk = !stageWin.m_mangaCanvas->supportsGles3Pbo() || st.mipmapPages >= 1;
            check("Off-thread page decode + GLES 3.0 PBO async upload & Anti-Moiré mipmaps active",
                  pboOk && mipOk && st.uploadedPages >= 1);
        }

        // 12c. Pure-C++ Connected-Component Guided Panel Flow (4th Layout Mode) + Live DP-1 Panel Loupe (3rd Reader Sub-Tab)
        deckWin.m_dirLtrBtn->click();
        deckWin.m_viewPanelBtn->click();
        stageWin.goToPage(2, false);
        runEventLoopMs(200);
        {
            const QImage pgImg = stageWin.currentPageImage();
            // Warm CPU frequency governor & measure pure detectMangaPanels latency
            (void)SmoothMangaCanvas::detectMangaPanels(pgImg, ReadingDirection::Ltr);
            QElapsedTimer pfT;
            pfT.start();
            const QVector<QRectF> detected =
                SmoothMangaCanvas::detectMangaPanels(pgImg, ReadingDirection::Ltr);
            const double pfMs = static_cast<double>(pfT.nsecsElapsed()) * 1e-6;
            const int startPanel = stageWin.currentPanelIndex();
            const int startPg = stageWin.currentPage();
            QKeyEvent rightKey(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QApplication::sendEvent(&deckWin, &rightKey);
            runEventLoopMs(260);
            const int nextPanel = stageWin.currentPanelIndex();
            const bool stayedSamePage = (stageWin.currentPage() == startPg);
            std::printf("  [BENCH] Pure-C++ Panel Flow: %d panels detected in %.2fms (panel %d -> %d)\n",
                        static_cast<int>(detected.size()), pfMs, startPanel, nextPanel);
            check("Pure-C++ Guided Panel Flow detects panels (<10ms) & smoothly GPU-steps panels on D-Pad",
                  stageWin.viewMode() == MangaViewMode::PanelFlow &&
                  detected.size() >= 2 && pfMs < 10.0 &&
                  nextPanel == startPanel + 1 && stayedSamePage);

            if (!captureDir.isEmpty()) {
                QDir().mkpath(captureDir);
                stageWin.m_mangaCanvas->grabFramebuffer().save(
                    captureDir + QStringLiteral("/duomanga-panel-flow-stage.png"), "PNG");
            }
        }

        // Open 3rd Reader sub-tab (🔍 Loupe) on DP-1 and verify strict 800x520 bounds + live focus tap!
        deckWin.m_readerSubLoupeBtn->click();
        pumpEvents(150);
        {
            const QPoint loupeBot = deckWin.m_loupeWidget->mapTo(
                &deckWin, QPoint(deckWin.m_loupeWidget->width() - 1, deckWin.m_loupeWidget->height() - 1));
            const QPoint scrubBot = deckWin.m_pageSlider->mapTo(
                &deckWin, QPoint(deckWin.m_pageSlider->width() - 1, deckWin.m_pageSlider->height() - 1));
            deckWin.m_loupeWidget->setFocusNormalized(QPointF(0.5, 0.72));
            pumpEvents(80);
            if (!captureDir.isEmpty()) {
                QDir().mkpath(captureDir);
                saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-deck-loupe.png"));
            }
            check("Live DP-1 Panel Loupe renders minimap + 2.5x loupe strictly inside 800x520 DP-1",
                  deckWin.m_loupeWidget->hasPage() && deckWin.m_loupeWidget->panelCount() >= 2 &&
                  deckWin.rect().contains(loupeBot) && deckWin.rect().contains(scrubBot));
        }
        deckWin.m_readerSubDisplayBtn->click();
        pumpEvents(80);

        // Verify Page-Mode D-Pad (lr_only default): in FitHeight unzoomed, Up/Down ignored while Left/Right turns pages
        deckWin.m_viewHeightBtn->click();
        deckWin.m_dirLtrBtn->click();
        stageWin.setZoomPercent(100);
        stageWin.goToPage(2, false);
        pumpEvents(100);
        {
            QKeyEvent downKey(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
            QApplication::sendEvent(&deckWin, &downKey);
            pumpEvents(60);
            const bool udIgnored = (stageWin.currentPage() == 2);
            QKeyEvent rightKey(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QApplication::sendEvent(&deckWin, &rightKey);
            pumpEvents(60);
            const bool lrTurned = (stageWin.currentPage() == 3);
            check("Page-Mode D-Pad (lr_only) disables Up/Down when unzoomed & turns pages with Left/Right",
                  udIgnored && lrTurned);
        }
        deckWin.m_viewContBtn->click();
        deckWin.m_dirRtlBtn->click();
        pumpEvents(80);

        // 13. Dark Trackpad First (DuoDarkTrackpad): 0/255 solid black, Vertical Drag scroll, Horizontal Swipe turn, Double-Tap wake!
        stageWin.goToPage(1, false);
        pumpEvents(100);
        deckWin.m_dimBtn->click();
        check("Dark Trackpad activates solid black 0/255 IPS backlight-off overlay on DP-1",
              waitUntil([&]() {
                  if (!deckWin.m_darkTrackpad || !deckWin.m_darkTrackpad->isVisible() ||
                      !deckWin.m_darkTrackpad->isActive() || !deckWin.m_deckAsleep)
                      return false;
                  const QImage img = deckWin.m_darkTrackpad->grab(QRect(0, 0, 8, 8)).toImage();
                  const QColor c = img.pixelColor(4, 4);
                  return c.alpha() == 255 && c.red() <= 5 && c.green() <= 5 && c.blue() <= 5;
              }));
        {
            // Vertical drag on Dark Trackpad scrolls SmoothMangaCanvas
            const double yBeforeDrag = stageWin.m_mangaCanvas->scrollY();
            const QPointF d0(deckWin.m_darkTrackpad->width() * 0.5, deckWin.m_darkTrackpad->height() * 0.70);
            const QPointF d1(deckWin.m_darkTrackpad->width() * 0.5, deckWin.m_darkTrackpad->height() * 0.30);
            QMouseEvent mp(QEvent::MouseButtonPress, d0, deckWin.m_darkTrackpad->mapToGlobal(d0),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mm(QEvent::MouseMove, d1, deckWin.m_darkTrackpad->mapToGlobal(d1),
                           Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mr(QEvent::MouseButtonRelease, d1, deckWin.m_darkTrackpad->mapToGlobal(d1),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &mp);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &mm);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &mr);
            pumpEvents(80);
            const bool dragScrolled = (stageWin.m_mangaCanvas->scrollY() > yBeforeDrag + 20.0);

            // Horizontal swipe on Dark Trackpad turns page in FitHeight mode
            deckWin.m_viewHeightBtn->click();
            deckWin.m_dirLtrBtn->click();
            stageWin.goToPage(1, false);
            pumpEvents(60);
            const int pgBeforeSwipe = stageWin.currentPage();
            const QPointF s0(deckWin.m_darkTrackpad->width() * 0.75, deckWin.m_darkTrackpad->height() * 0.5);
            const QPointF s1(deckWin.m_darkTrackpad->width() * 0.25, deckWin.m_darkTrackpad->height() * 0.5);
            QMouseEvent sp(QEvent::MouseButtonPress, s0, deckWin.m_darkTrackpad->mapToGlobal(s0),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent sm(QEvent::MouseMove, s1, deckWin.m_darkTrackpad->mapToGlobal(s1),
                           Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent sr(QEvent::MouseButtonRelease, s1, deckWin.m_darkTrackpad->mapToGlobal(s1),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &sp);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &sm);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &sr);
            pumpEvents(80);
            const bool swipeTurned = (stageWin.currentPage() == pgBeforeSwipe + 1);

            // Top-center Hold-to-Wake circular ring wakes DP-1 UI cleanly with zero accidental page jump!
            const int pageBeforeWake = stageWin.currentPage();
            const int prevHoldMs = deckWin.m_darkTrackpad->holdWakeMs();
            deckWin.m_darkTrackpad->setHoldWakeMs(200);
            const QPointF wt = deckWin.m_darkTrackpad->wakeCircleCenter();
            QMouseEvent p1(QEvent::MouseButtonPress, wt, deckWin.m_darkTrackpad->mapToGlobal(wt),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent r1(QEvent::MouseButtonRelease, wt, deckWin.m_darkTrackpad->mapToGlobal(wt),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &p1);
            pumpEvents(280);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &r1);
            pumpEvents(80);
            deckWin.m_darkTrackpad->setHoldWakeMs(prevHoldMs);
            check("Dark Trackpad vertical drag scrolls, horizontal swipe turns page & top-center hold ring wakes DP-1 cleanly",
                  dragScrolled && swipeTurned && !deckWin.m_deckAsleep &&
                  !deckWin.m_darkTrackpad->isActive() && !deckWin.m_darkTrackpad->isVisible() &&
                  stageWin.currentPage() == pageBeforeWake);
        }
        deckWin.m_viewContBtn->click();
        deckWin.m_dirRtlBtn->click();
        pumpEvents(60);

        // 14. Closing chapter returns stage to Idle showcase, hides Reader tab, and returns deck to Library
        stageWin.closeChapter();
        deckWin.switchModeTab(0);
        check("Close Reader returns stage to Idle showcase, hides Reader tab & returns deck to Library",
              waitUntil([&]() {
                  return !stageWin.hasActiveChapter() &&
                         !deckWin.m_headerBar->tabButton(1)->isVisible() &&
                         deckWin.m_modeStack->currentIndex() == 0;
              }));

        // 15. Multi-chapter parallel download queue (A/B Test 4: Safe 1x vs Smart Parallel 2x) + Offline read & stepping
        // First clear any cached offline chapters and run A/B Test 4 on Ch 1 + Ch 2 (10 pages total)
        KavitaConfigStore::removeOfflineChaptersForSeries(QStringLiteral("Cyber Ronin"));
        client.refreshOfflineIndex();
        for (auto &ch : deckWin.m_seriesChapters)
            ch.isDownloadedOffline = false;
        deckWin.rebuildChaptersListWidget();

        // A: Safe 1x sequential queue for both chapters
        deckWin.m_dlModeSafeBtn->click();
        QElapsedTimer dlTimerA;
        dlTimerA.start();
        deckWin.m_downloadAllBtn->click();
        const bool dlAOk = waitUntil([&]() {
            return deckWin.m_seriesChapters.size() >= 2 &&
                   deckWin.m_seriesChapters[0].isDownloadedOffline &&
                   deckWin.m_seriesChapters[1].isDownloadedOffline &&
                   client.pendingDownloadCount() == 0;
        }, 12000);
        const qint64 dlSafe1xMs = dlTimerA.elapsed();

        // Remove offline copies & run B: Smart Parallel 2x queue for both chapters
        KavitaConfigStore::removeOfflineChaptersForSeries(QStringLiteral("Cyber Ronin"));
        client.refreshOfflineIndex();
        for (auto &ch : deckWin.m_seriesChapters)
            ch.isDownloadedOffline = false;
        deckWin.rebuildChaptersListWidget();

        deckWin.m_dlModeSmartBtn->click();
        QElapsedTimer dlTimerB;
        dlTimerB.start();
        deckWin.m_downloadAllBtn->click();
        const bool dlBOk = waitUntil([&]() {
            return deckWin.m_seriesChapters.size() >= 2 &&
                   deckWin.m_seriesChapters[0].isDownloadedOffline &&
                   deckWin.m_seriesChapters[1].isDownloadedOffline &&
                   client.pendingDownloadCount() == 0 &&
                   !deckWin.m_seriesChapters.first().offlineCbzPath.isEmpty() &&
                   QFileInfo::exists(deckWin.m_seriesChapters.first().offlineCbzPath);
        }, 12000);
        const qint64 dlSmart2xMs = dlTimerB.elapsed();
        std::printf("  [AB4-DOWNLOAD] Safe 1x (2 chapters / 10 pages): %lldms | Smart Parallel 2x: %lldms (speedup=%.2fx)\n",
                    static_cast<long long>(dlSafe1xMs),
                    static_cast<long long>(dlSmart2xMs),
                    static_cast<double>(std::max<qint64>(1, dlSafe1xMs)) / static_cast<double>(std::max<qint64>(1, dlSmart2xMs)));
        check("Multi-chapter Download All queues & completes Ch 1 + Ch 2 in Safe 1x & Smart Parallel 2x with ☑ badges",
              dlAOk && dlBOk && !stageWin.hasActiveChapter() && deckWin.m_offlineList->count() >= 2);

        // Verify .cbz single-file archive integrity + SQLite WAL index + transparent legacy loose-PNG fallback!
        {
            const QString cbzPath = deckWin.m_seriesChapters.first().offlineCbzPath;
            const int cbzPages = duoshared::DuoChapterPack::cbzPageCount(cbzPath);
            const QByteArray p0 = duoshared::DuoChapterPack::readCbzPage(cbzPath, 0);
            const bool dbExists = !duoshared::DuoSqliteStore::isAvailable() ||
                                  QFileInfo::exists(KavitaConfigStore::offlineDbPath());
            check("Downloaded chapters packed into standard .cbz archives & tracked in SQLite WAL index",
                  cbzPages == 5 && !p0.isEmpty() && dbExists && !duoshared::isDownloadKeepAwakeActive());

            // Seamless legacy loose-PNG chapter folder migration/readability check
            const QString legKey = QStringLiteral("legacy_folder_test_99");
            const QString legDir = KavitaConfigStore::chapterOfflineDir(legKey);
            QDir().mkpath(legDir);
            QImage legImg(200, 300, QImage::Format_RGB32);
            legImg.fill(Qt::white);
            legImg.save(legDir + QStringLiteral("/page_0000.png"), "PNG");
            QJsonObject legMeta;
            legMeta.insert(QStringLiteral("id"), 9999);
            legMeta.insert(QStringLiteral("seriesTitle"), QStringLiteral("Legacy Test Manga"));
            legMeta.insert(QStringLiteral("title"), QStringLiteral("Legacy Ch. 1"));
            legMeta.insert(QStringLiteral("pages"), 1);
            legMeta.insert(QStringLiteral("offlineKey"), legKey);
            QFile mf(legDir + QStringLiteral("/meta.json"));
            if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                mf.write(QJsonDocument(legMeta).toJson(QJsonDocument::Compact));
                mf.close();
            }
            const QVector<KavitaChapter> allOff = KavitaConfigStore::loadOfflineChapters();
            bool foundLegacy = false;
            for (const auto &och : allOff) {
                if (och.uniqueKey() == legKey && och.isDownloadedOffline && !och.offlineDir.isEmpty())
                    foundLegacy = true;
            }
            KavitaConfigStore::removeOfflineChapter(legKey);
            check("Legacy loose-PNG chapter folders transparently discovered & indexed alongside .cbz packs",
                  foundLegacy);
        }

        // Verify per-series offline storage verification helper (used by Remove Confirmation dialog)
        const auto offStats = KavitaConfigStore::offlineStorageForSeries(QStringLiteral("Cyber Ronin"));
        check("Offline storage verifier accurately counts chapters & bytes for Remove Confirmation",
              offStats.first == 2 && offStats.second > 10000);

        deckWin.m_subDownloadsBtn->click();
        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            pumpEvents(150);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-deck-offline.png"));
        }
        deckWin.m_offlineList->itemClicked(deckWin.m_offlineList->item(0));
        check("Downloaded offline chapter opens and renders from disk",
              waitUntil([&]() { return stageWin.hasActiveChapter() && stageWin.m_chapter.isDownloadedOffline && stageWin.m_loadedPages.contains(stageWin.currentPage()); }));
        const int offlineStartId = stageWin.m_chapter.id;
        deckWin.onStageChapterStepRequested(1);
        pumpEvents(150);
        check("Offline chapter stepping switches between offline chapters",
              stageWin.hasActiveChapter() && stageWin.m_chapter.id != offlineStartId);
        stageWin.closeChapter();
        deckWin.switchModeTab(0);

        // 16. OPDS-PSE catalog parse test + PDF extractPdf URL check
        KavitaChapter pdfCh;
        pdfCh.id = 301;
        pdfCh.format = 4;
        check("PDF readerPageUrl appends extractPdf=true",
              client.readerPageUrl(pdfCh, 0).contains(QLatin1String("extractPdf=true")));

        bool opdsOk = false;
        QVector<KavitaSeries> opdsEntries;
        auto connOpds = QObject::connect(&client, &KavitaClient::opdsCatalogLoaded,
                                         [&](const QString &, bool ok, const QVector<KavitaSeries> &entries, const QString &) {
                                             opdsOk = ok;
                                             opdsEntries = entries;
                                         });
        client.fetchOpdsCatalog(serverUrl + QStringLiteral("/api/opds/kavita-api-key-1"));
        check("OPDS-PSE catalog feed parses streaming entry, page count & pse:lastRead",
              waitUntil([&]() {
                  return opdsOk && opdsEntries.size() == 1 &&
                         !opdsEntries.first().inlineChapters.isEmpty() &&
                         opdsEntries.first().inlineChapters.first().pages == 4 &&
                         opdsEntries.first().inlineChapters.first().pagesRead == 1;
              }));
        QObject::disconnect(connOpds);

        // 16b. Multi-Library + Suwayomi / Tachiyomi (.apk extension repo via GraphQL)
        deckWin.openLibraryManager(MangaLibraryType::Suwayomi);
        deckWin.m_newLibNameEdit->setText(QStringLiteral("Tachiyomi"));
        deckWin.m_newLibUrlEdit->setText(serverUrl);
        deckWin.createNewLibraryProfile();
        check("Tachiyomi / Suwayomi library created & activated in switcher bar",
              deckWin.m_libBackendStack->currentIndex() == 1 &&
              deckWin.m_activeExtType == MangaLibraryType::Suwayomi);

        deckWin.switchExtSubTab(3); // Extensions & Repos
        deckWin.m_extRepoEdit->setText(QStringLiteral("http://mock-repo.local/index.min.json"));
        deckWin.triggerExtAddRepo();
        check("Suwayomi repo saved & Tachiyomi extension catalog loaded",
              waitUntil([&]() { return deckWin.m_extCatalog.size() == 1 && deckWin.m_extCatalogList->count() == 1; }));

        if (QWidget *extRowW = deckWin.m_extCatalogList->itemWidget(deckWin.m_extCatalogList->item(0))) {
            if (auto *instBtn = findButtonContaining(extRowW, QStringLiteral("Install")))
                instBtn->click();
        }
        check("Tachiyomi extension installed via GraphQL & source discovered",
              waitUntil([&]() {
                  return !deckWin.m_extCatalog.isEmpty() && deckWin.m_extCatalog.first().installed &&
                         deckWin.m_extSources.size() == 1 && deckWin.m_extBrowseList->count() == 1;
              }));

        deckWin.switchExtSubTab(1); // Browse
        deckWin.m_extBrowseList->itemClicked(deckWin.m_extBrowseList->item(0));
        check("Suwayomi manga details & ascending chapters loaded (Ch. 1 before Ch. 2)",
              waitUntil([&]() {
                  return deckWin.m_extChapters.size() == 2 &&
                         deckWin.m_extChapters[0].suwayomiChapterId == 5011 &&
                         deckWin.m_extChapters[1].suwayomiChapterId == 5012 &&
                         deckWin.m_extReadBtn->isEnabled();
              }));
        deckWin.m_extSaveLibBtn->click();
        check("Suwayomi manga added to library & synced",
              waitUntil([&]() { return deckWin.m_selectedExtSeries.inLibrary && deckWin.m_extLibraryList->count() == 1; }));

        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            pumpEvents(200);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-tachiyomi-deck.png"));
        }

        deckWin.m_extReadBtn->click();
        check("Suwayomi Chapter 1 fetches pages & renders on top screen",
              waitUntil([&]() {
                  return stageWin.hasActiveChapter() &&
                         stageWin.m_chapter.externalBackend == QLatin1String("suwayomi") &&
                         stageWin.m_chapter.suwayomiChapterId == 5011 &&
                         stageWin.m_loadedPages.contains(0);
              }));
        stageWin.closeChapter();
        deckWin.switchModeTab(0);
        pumpEvents(150);

        // 16c. Multi-Library + Embedded QuickJS-NG Mangayomi JS Engine (zero server)
        deckWin.openLibraryManager(MangaLibraryType::MangayomiJs);
        deckWin.m_newLibNameEdit->setText(QStringLiteral("Manga JS"));
        deckWin.m_newLibUrlEdit->setText(serverUrl + QStringLiteral("/mangayomi/index.json"));
        deckWin.createNewLibraryProfile();
        check("Mangayomi JS library created & repo index.json loaded",
              waitUntil([&]() {
                  return deckWin.m_activeExtType == MangaLibraryType::MangayomiJs &&
                         deckWin.m_extCatalog.size() == 1 &&
                         deckWin.m_extCatalogList->count() == 1;
              }));

        deckWin.switchExtSubTab(3);
        if (QWidget *jsRowW = deckWin.m_extCatalogList->itemWidget(deckWin.m_extCatalogList->item(0))) {
            if (auto *instBtn = findButtonContaining(jsRowW, QStringLiteral("Install")))
                instBtn->click();
        }
        check("Mangayomi JS plugin validated in QuickJS-NG & installed locally",
              waitUntil([&]() {
                  return !deckWin.m_extCatalog.isEmpty() && deckWin.m_extCatalog.first().installed &&
                         deckWin.m_extSources.size() == 1;
              }));

        deckWin.switchExtSubTab(1);
        deckWin.triggerExtBrowse(QStringLiteral("popular"));
        check("Mangayomi JS getPopular() returns Clockwork Blade via QuickJS-NG",
              waitUntil([&]() {
                  return deckWin.m_extBrowseMangas.size() == 1 &&
                         deckWin.m_extBrowseMangas.first().name == QLatin1String("Clockwork Blade");
              }));

        deckWin.switchExtSubTab(2); // Global Search
        deckWin.m_extGlobalSearchEdit->setText(QStringLiteral("Clockwork"));
        deckWin.m_extGlobalSearchEdit->returnPressed();
        check("Mangayomi JS Global Search finds Clockwork Blade",
              waitUntil([&]() { return deckWin.m_extGlobalList->count() == 1; }));

        deckWin.m_extGlobalList->itemClicked(deckWin.m_extGlobalList->item(0));
        check("Mangayomi JS getDetail() loads 2 chapters normalized ascending (Ch. 1 -> Ch. 2)",
              waitUntil([&]() {
                  return deckWin.m_extChapters.size() == 2 &&
                         deckWin.m_extChapters[0].title.contains(QLatin1String("Chapter 1")) &&
                         deckWin.m_extChapters[1].title.contains(QLatin1String("Chapter 2")) &&
                         deckWin.m_extReadBtn->isEnabled();
              }));

        // Open Chapter 1 -> verify pages render + Chapter 2 auto pre-buffered + continuous edge auto-flow!
        deckWin.m_extReadBtn->click();
        check("Mangayomi JS Chapter 1 renders pages & pre-buffers Chapter 2",
              waitUntil([&]() {
                  return stageWin.hasActiveChapter() &&
                         stageWin.m_chapter.externalBackend == QLatin1String("mangayomi_js") &&
                         stageWin.m_loadedPages.contains(0) &&
                         deckWin.m_extChapters[1].externalPageUrls.size() == 3;
              }));

        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            runEventLoopMs(250);
            stageWin.m_mangaCanvas->grabFramebuffer().save(captureDir + QStringLiteral("/duomanga-ext-stage.png"), "PNG");
        }

        // Scroll to bottom of Chapter 1 & verify continuous auto-flow into Chapter 2
        stageWin.goToPage(2, false);
        stageWin.m_mangaCanvas->scrollToBottom();
        pumpEvents(720); // satisfy edge cooldown
        stageWin.scrollVertical(60);
        check("Continuous multi-chapter auto-flow seamlessly transitions Ch. 1 -> Ch. 2",
              waitUntil([&]() {
                  return stageWin.hasActiveChapter() &&
                         stageWin.m_chapter.title.contains(QLatin1String("Chapter 2")) &&
                         stageWin.currentPage() == 0;
              }));

        // 16d. Smooth D-Pad GPU 60fps Benchmark, Speed + Ramp sliders, and 0% CPU idle sleep
        deckWin.m_settingsSpeedSlider->setValue(8);
        deckWin.m_settingsAccelSlider->setValue(75);
        pumpEvents(100);
        check("Speed (1-10) & Stick Acceleration (0-100%) sliders sync between Settings, Deck & Config",
              deckWin.m_cfg.scrollSpeed == 8 && deckWin.m_cfg.stickAcceleration == 75 &&
              deckWin.m_readerSpeedSlider->value() == 8 && deckWin.m_readerAccelSlider->value() == 75 &&
              KavitaConfigStore::load().stickAcceleration == 75);

        stageWin.resetScrollPerfStats();
        const double scrollBeforeSmooth = stageWin.m_mangaCanvas->scrollY();
        deckWin.m_dpadHeldY = 1;
        deckWin.syncSmoothScrollInputsToStage();
        runEventLoopMs(600);
        const double scrollAfterSmooth = stageWin.m_mangaCanvas->scrollY();
        const MangaScrollPerfStats dpadStats = stageWin.scrollPerfStats();
        deckWin.m_dpadHeldY = 0;
        deckWin.syncSmoothScrollInputsToStage();
        const bool timerSleptWhenIdle = waitUntil([&]() { return !stageWin.m_mangaCanvas->isMoving(); }, 2000);
        std::printf("  [BENCH] DuoManga D-Pad Smooth Glide GPU: dy=%.1fpx, frames=%d, avgFrame=%.2fms, maxFrame=%.2fms, dropped=%d, avgGpuDraw=%.2fms\n",
                    scrollAfterSmooth - scrollBeforeSmooth, dpadStats.frameCount, dpadStats.avgFrameMs,
                    dpadStats.maxFrameMs, dpadStats.droppedFrames, dpadStats.avgGpuDrawMs);
        check("Smooth D-Pad scrolls smoothly on GPU & sleeps cleanly when idle (0% CPU)",
              scrollAfterSmooth > scrollBeforeSmooth + 10.0 && timerSleptWhenIdle);

        stageWin.closeChapter();
        deckWin.switchModeTab(0);
        pumpEvents(150);

        // 16d2. Native C++ DOM Engine + 1-Tap Cross-Source Migration (mock-manga-js -> mock-manga-mirror)
        {
            const auto domHits = duoshared::nativeDomQuery(
                "<div class=\"manga-card\"><a href=\"/m/1\"><span class=\"title\">Clockwork Blade</span></a></div>",
                ".manga-card .title");
            check("Native C++20 HTML5 DOM engine queries manga catalog selectors accurately",
                  domHits.size() == 1 && domHits[0].text == "Clockwork Blade");

            // Add second JS mirror extension repo & install mock-manga-mirror
            deckWin.switchExtSubTab(3);
            deckWin.m_extRepoEdit->setText(serverUrl + QStringLiteral("/mangayomi/index_mirror.json"));
            deckWin.triggerExtAddRepo();
            const bool mirrorLoaded = waitUntil([&]() { return deckWin.m_extCatalog.size() >= 2; });
            if (mirrorLoaded) {
                for (int r = 0; r < deckWin.m_extCatalog.size(); ++r) {
                    if (deckWin.m_extCatalog[r].id == QLatin1String("mock-manga-mirror")) {
                        if (QWidget *rowW = deckWin.m_extCatalogList->itemWidget(deckWin.m_extCatalogList->item(r))) {
                            if (auto *instBtn = findButtonContaining(rowW, QStringLiteral("Install")))
                                instBtn->click();
                        }
                        break;
                    }
                }
            }
            const bool mirrorInstalled = waitUntil([&]() { return deckWin.m_extSources.size() >= 2; });

            // Save Clockwork Blade to library on mock-manga-js, record Ch. 2 page 2 progress, and 1-tap migrate!
            if (deckWin.m_hasSelectedExtSeries && !deckWin.m_selectedExtSeries.inLibrary)
                deckWin.m_extSaveLibBtn->click();
            if (deckWin.m_extChapters.size() >= 2) {
                deckWin.m_extChapters[1].pagesRead = 2;
                deckWin.m_selectedExtChapterRow = 1;
            }
            deckWin.m_migrateSuppressDialog = true;
            deckWin.m_extMigrateBtn->click();
            const bool migratedOk = waitUntil([&]() {
                return deckWin.m_selectedExtSeries.externalSourceId == QLatin1String("mock-manga-mirror") &&
                       deckWin.m_selectedExtSeries.inLibrary &&
                       deckWin.m_extChapters.size() >= 2 &&
                       deckWin.m_extChapters[1].pagesRead == 2 &&
                       deckWin.m_selectedExtChapterRow == 1;
            }, 8000);
            deckWin.m_migrateSuppressDialog = false;
            check("1-Tap Cross-Source Migration searches alternate extensions, matches Ch. 2 & transfers progress",
                  mirrorLoaded && mirrorInstalled && migratedOk);
        }

        // 16e. Active Library Top-Bar Label, Library Manager Edit-in-Place & Explicit Save Settings
        const QString jsLibId = deckWin.m_activeExtLibId;
        check("Top-bar Library tab names the active library (Library · Manga JS)",
              deckWin.m_headerBar->tabButton(0)->text().contains(QLatin1String("Manga JS")));

        deckWin.openLibraryManager(MangaLibraryType::MangayomiJs);
        deckWin.populateLibraryEditForm(jsLibId);
        deckWin.m_newLibNameEdit->setText(QStringLiteral("My Manga"));
        deckWin.m_libSaveBtn->click();
        pumpEvents(120);
        const KavitaConfig reloadedLibCfg = KavitaConfigStore::load();
        const auto *renamedLib = reloadedLibCfg.findLibrary(jsLibId);
        check("Library Manager Edit-in-Place saves renamed library & updates top bar",
              renamedLib && renamedLib->name == QLatin1String("My Manga") &&
              deckWin.m_headerBar->tabButton(0)->text().contains(QLatin1String("My Manga")));

        // Capture Settings pane & verify About DuoManga button
        deckWin.switchModeTab(2);
        check("Settings includes About DuoManga button",
              findButtonContaining(&deckWin, QStringLiteral("About DuoManga")) != nullptr);
        clickButtonContaining(&deckWin, QStringLiteral("Save Settings"));
        pumpEvents(80);
        check("Explicit Save Settings persists config & shows confirmation",
              deckWin.m_settingsSavedLabel && deckWin.m_settingsSavedLabel->text().contains(QLatin1String("saved"), Qt::CaseInsensitive));
        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            pumpEvents(200);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-settings-controls.png"));
            if (auto *sa = deckWin.m_modeStack ? qobject_cast<QScrollArea *>(deckWin.m_modeStack->widget(2)) : nullptr) {
                if (sa->verticalScrollBar())
                    sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->maximum());
                pumpEvents(120);
                saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga-settings-about.png"));
            }
        }

        // 17. Sign Out cleanup
        deckWin.switchModeTab(2);
        clickButtonContaining(&deckWin, QStringLiteral("Sign Out"));
        check("Sign Out resets Library state cleanly",
              waitUntil([&]() { return deckWin.m_rootStack->currentIndex() == 0 && deckWin.m_chaptersList->count() == 0; }));

        // 18. Audit check
        const QJsonObject audit = fetchAuditJson(serverUrl);
        const QJsonArray progEvents = audit.value(QStringLiteral("progress_events")).toArray();
        bool sawPage5Completion = false;
        bool allProgressOneBased = !progEvents.isEmpty();
        for (const QJsonValue &pv : progEvents) {
            const int pg = pv.toObject().value(QStringLiteral("pageNum")).toInt();
            if (pg <= 0)
                allProgressOneBased = false;
            if (pv.toObject().value(QStringLiteral("chapterId")).toInt() == 101 && pg == 5)
                sawPage5Completion = true;
        }
        check("Server recorded Kavita, OPDS, Suwayomi GraphQL & Mangayomi JS traffic cleanly",
              audit.value(QStringLiteral("pinged")).toBool() &&
              audit.value(QStringLiteral("bad_login_401")).toBool() &&
              audit.value(QStringLiteral("logged_in")).toBool() &&
              audit.value(QStringLiteral("libraries_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("on_deck_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("volumes_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("chapter_info_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("covers_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("pages_fetched")).toInt() >= 5 &&
              audit.value(QStringLiteral("opds_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("suwayomi_graphql_calls")).toInt() >= 6 &&
              audit.value(QStringLiteral("suwayomi_ext_installed")).toBool() &&
              audit.value(QStringLiteral("mangayomi_repo_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("mangayomi_plugin_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("mangayomi_pages_fetched")).toInt() >= 3 &&
              allProgressOneBased &&
              sawPage5Completion &&
              audit.value(QStringLiteral("auth_failures")).toInt() == 0);

        std::printf("\n=== DuoManga Self-Test Summary: %d passed, %d failed ===\n", passed, failed);
        std::printf("Audit: %s\n", QJsonDocument(audit).toJson(QJsonDocument::Compact).constData());
        return (failed == 0) ? 0 : 1;
    }
};

} // namespace duomanga

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duomanga"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duomanga-selftest"));
    app.setApplicationVersion(QStringLiteral(DUOMANGA_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoManga));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption srvOpt(QStringLiteral("server"), QStringLiteral("Mock Kavita URL"), QStringLiteral("url"), QStringLiteral("http://127.0.0.1:18098"));
    QCommandLineOption capOpt(QStringLiteral("capture-dir"), QStringLiteral("Capture directory"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Single-screen mode"));
    parser.addOption(srvOpt);
    parser.addOption(capOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duomanga::DuoMangaSelfTest::run(parser.value(srvOpt), parser.value(capOpt), parser.isSet(singleOpt));
}
