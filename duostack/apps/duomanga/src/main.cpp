#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duomanga_app.h"
#include "kavita_client.h"
#include "kavita_config.h"
#include "smooth_manga_canvas.h"

#include <QApplication>
#include <QBuffer>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QPixmap>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <clocale>
#include <cstdio>
#include <vector>

namespace {

// Generate a realistic 1200x1800 monochrome B&W scanned manga page with 18% white margins, panel borders & speech bubbles
QImage makeSyntheticMangaPage(int seed, int w = 1200, int h = 1800) {
    QImage img(w, h, QImage::Format_RGB32);
    img.fill(Qt::white);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    const int mx = static_cast<int>(w * 0.14);
    const int my = static_cast<int>(h * 0.10);
    const QRect inner(mx, my, w - 2 * mx, h - 2 * my);

    // 3 manga panels with screentone gray fill, ink outlines, and speech bubbles
    p.setPen(QPen(Qt::black, 5));
    for (int i = 0; i < 3; ++i) {
        const int py = inner.top() + i * (inner.height() / 3 + 6);
        const int ph = inner.height() / 3 - 14;
        const QRect panel(inner.left(), py, inner.width(), ph);
        p.fillRect(panel, QColor(210 - (i * 25 + seed * 7) % 60,
                                 210 - (i * 25 + seed * 7) % 60,
                                 210 - (i * 25 + seed * 7) % 60));
        p.drawRect(panel);
        // Speech bubble
        p.setBrush(Qt::white);
        p.drawEllipse(panel.adjusted(40, 30, -panel.width() / 2, -panel.height() / 3));
        p.setBrush(Qt::NoBrush);
    }
    return img;
}

int runHardwareAbBenchmarks(QApplication &app) {
    std::printf("=== DuoManga v2 Hardware A/B Benchmark Suite (SM6125 + Adreno 610) ===\n");
    std::fflush(stdout);

    // Prepare 12 realistic 1200x1800 B&W manga pages
    std::vector<QImage> pages;
    pages.reserve(12);
    for (int i = 0; i < 12; ++i)
        pages.push_back(makeSyntheticMangaPage(i));

    // --- A/B Test 1 & 2: GL_RGBA8 vs GL_R8 Grayscale Fast Path + Smart Margin Auto-Crop ---
    duomanga::SmoothMangaCanvas canvas;
    canvas.resize(1200, 675);
    canvas.show();

    auto pumpMs = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    pumpMs(250);

    auto runCanvasPass = [&](bool grayFastPath, bool autoCrop, const char *label) {
        canvas.clearAllPages();
        canvas.setGrayscaleFastPath(grayFastPath);
        canvas.setAutoCropMargins(autoCrop);
        canvas.setChapterLayout(static_cast<int>(pages.size()), duomanga::MangaViewMode::ContinuousScroll, 100, 0);
        canvas.resetPerfStats();

        QElapsedTimer prepClk;
        prepClk.start();
        for (int i = 0; i < static_cast<int>(pages.size()); ++i)
            canvas.setPageImageRaw(i, pages[static_cast<size_t>(i)]);
        const double cpuPrepMs = static_cast<double>(prepClk.nsecsElapsed()) * 1e-6;

        // Scroll steadily across pages to trigger GPU uploads + 60Hz active drawing
        canvas.setAutoScrollSpeed(8);
        canvas.setAutoScrollEnabled(true);
        pumpMs(1200);
        canvas.setAutoScrollEnabled(false);
        canvas.stopMotion();
        pumpMs(80);

        const auto st = canvas.perfStats();
        std::printf("  [%s] cpuPrep=%.1fms  gpuUpload=%.2fms (%d pg, %d GL_R8)  VRAM=%.2fMB  "
                    "frames=%d  avgFrame=%.2fms  maxFrame=%.2fms  dropped=%d  avgDraw=%.2fms  cropAreaGain=+%.1f%%\n",
                    label, cpuPrepMs, st.totalUploadMs, st.uploadedPages, st.grayscalePages,
                    static_cast<double>(st.totalVramBytes) / (1024.0 * 1024.0),
                    st.frameCount, st.avgFrameMs, st.maxFrameMs, st.droppedFrames,
                    st.avgGpuDrawMs, autoCrop ? st.avgCropGainPct : 0.0);
        std::fflush(stdout);
        return st;
    };

    // Interleaved A -> B -> A -> B
    runCanvasPass(false, false, "A1: RGBA8 + NoCrop (Run 1)");
    runCanvasPass(true,  true,  "B1: GL_R8 + AutoCrop (Run 1)");
    runCanvasPass(false, false, "A2: RGBA8 + NoCrop (Run 2)");
    runCanvasPass(true,  true,  "B2: GL_R8 + AutoCrop (Run 2)");
    canvas.hide();

    // --- A/B Test 3: Off-Thread QImageReader::setScaledSize() DCT Cover Decode vs Main-Thread Full Decode ---
    std::vector<QByteArray> jpegCovers;
    jpegCovers.reserve(24);
    for (int i = 0; i < 24; ++i) {
        QImage cover = makeSyntheticMangaPage(i + 100, 1000, 1500);
        QByteArray jb;
        QBuffer buf(&jb);
        buf.open(QIODevice::WriteOnly);
        cover.save(&buf, "JPEG", 88);
        jpegCovers.push_back(jb);
    }

    // Baseline A: Main-thread full decode + QImage::scaled (previous KavitaClient behavior!)
    QElapsedTimer covAClk;
    covAClk.start();
    qint64 peakBytesA = 0;
    for (const QByteArray &jb : jpegCovers) {
        QImage full = QImage::fromData(jb);
        peakBytesA += full.sizeInBytes();
        QImage scaled = full.scaled(QSize(240, 340), Qt::KeepAspectRatio, Qt::SmoothTransformation);
        (void)scaled;
    }
    const double covAMs = static_cast<double>(covAClk.nsecsElapsed()) * 1e-6;

    // Candidate B: Off-thread QImageReader::setScaledSize(240x340) DCT decode on QThreadPool!
    QElapsedTimer covBClk;
    covBClk.start();
    std::atomic<int> done{0};
    std::atomic<qint64> peakBytesB{0};
    for (const QByteArray &jb : jpegCovers) {
        QThreadPool::globalInstance()->start([jb, &done, &peakBytesB]() {
            QBuffer buf;
            buf.setData(jb);
            buf.open(QIODevice::ReadOnly);
            QImageReader r(&buf);
            const QSize orig = r.size();
            if (orig.isValid())
                r.setScaledSize(orig.scaled(QSize(240, 340), Qt::KeepAspectRatio));
            QImage im = r.read();
            peakBytesB.fetch_add(im.sizeInBytes(), std::memory_order_relaxed);
            done.fetch_add(1, std::memory_order_release);
        });
    }
    const double mainThreadBlockB = static_cast<double>(covBClk.nsecsElapsed()) * 1e-6;
    QThreadPool::globalInstance()->waitForDone();
    const double covBMs = static_cast<double>(covBClk.nsecsElapsed()) * 1e-6;

    std::printf("  [COVER_A: MainThread Full+SmoothScale] 24 covers: wall=%.1fms  mainBlock=%.1fms  decodedRAM=%.1fMB\n",
                covAMs, covAMs, static_cast<double>(peakBytesA) / (1024.0 * 1024.0));
    std::printf("  [COVER_B: OffThread DCT setScaledSize] 24 covers: wall=%.1fms  mainBlock=%.2fms  decodedRAM=%.1fMB  (%.2fx faster, %.1fx less RAM!)\n",
                covBMs, mainThreadBlockB, static_cast<double>(peakBytesB.load()) / (1024.0 * 1024.0),
                covAMs / std::max(0.1, covBMs),
                static_cast<double>(peakBytesA) / std::max<double>(1.0, static_cast<double>(peakBytesB.load())));
    std::fflush(stdout);
    (void)app;
    return 0;
}

} // namespace

int main(int argc, char *argv[]) {
    QElapsedTimer benchTimer;
    benchTimer.start();

    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setAlphaBufferSize(0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(glFmt);

    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duomanga"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duomanga"));
    app.setApplicationDisplayName(QStringLiteral("DuoManga"));
    app.setApplicationVersion(QStringLiteral(DUOMANGA_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoManga));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen manga & comic reader for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption singleScreenOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode (for desktop testing)"));
    QCommandLineOption benchStartupOpt(
        QStringLiteral("bench-startup"),
        QStringLiteral("Print first-paint startup latency & VmRSS and exit"));
    QCommandLineOption benchAbOpt(
        QStringLiteral("bench-ab"),
        QStringLiteral("Run hardware A/B benchmarks (GL_R8, Auto-Crop, DCT Cover Decode) and exit"));
    parser.addOption(singleScreenOpt);
    parser.addOption(benchStartupOpt);
    parser.addOption(benchAbOpt);
    parser.process(app);

    if (parser.isSet(benchAbOpt))
        return runHardwareAbBenchmarks(app);

    const bool benchStartup = parser.isSet(benchStartupOpt);
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duomanga"));
    if (!benchStartup && !instanceLock)
        return 0;

    const duomanga::KavitaConfig cfg = duomanga::KavitaConfigStore::load();

    duomanga::KavitaClient client;
    client.setConfig(cfg);

    duomanga::MangaStageWindow stageWin(&client);
    duomanga::MangaDeckWindow deckWin(&client, &stageWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duomanga"),
        QStringLiteral("DuoManga Reader"),
        QStringLiteral("DuoManga Deck"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duomanga::MangaDeckWindow::onScreensChanged);
    duoshared::wireDualWindowClose(&stageWin, &deckWin, [&stageWin]() {
        stageWin.flushReadingProgress();
    });
    QObject::connect(&deckWin, &duomanga::MangaDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else {
        // Direct-to-Library startup (no blocking Kavita server gate on first open!)
        QTimer::singleShot(100, &deckWin, &duomanga::MangaDeckWindow::ensureDefaultLibraryAndEnter);
    }

    return app.exec();
}
