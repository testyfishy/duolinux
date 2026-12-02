#include "duo_chapter_pack.h"
#include "duo_icon.h"
#include "duo_native_dom.h"
#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "duomanga_app.h"
#include "kavita_client.h"
#include "kavita_config.h"
#include "mangayomi_shims.h"
#include "smooth_manga_canvas.h"

extern "C" {
#include "quickjs.h"
}

#include <QApplication>
#include <QBuffer>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QImageReader>
#include <QPainter>
#include <QPixmap>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QTimer>

#include <algorithm>
#include <atomic>
#include <clocale>
#include <cstdio>
#include <cstring>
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
    std::printf("=== DuoManga v3 Hardware A/B Benchmark Suite (SM6125 + Adreno 610) ===\n");
    std::fflush(stdout);

    // Prepare 12 realistic 1200x1800 B&W manga pages + encoded JPEG blobs
    std::vector<QImage> pages;
    std::vector<QByteArray> pageJpegs;
    pages.reserve(12);
    pageJpegs.reserve(12);
    for (int i = 0; i < 12; ++i) {
        QImage pg = makeSyntheticMangaPage(i);
        QByteArray jb;
        QBuffer buf(&jb);
        buf.open(QIODevice::WriteOnly);
        pg.save(&buf, "JPEG", 88);
        pages.push_back(std::move(pg));
        pageJpegs.push_back(std::move(jb));
    }

    // --- A/B Test 1: GL_RGBA8 vs GL_R8 + Auto-Crop & Anti-Moiré GPU Draw Cost ---
    duomanga::SmoothMangaCanvas canvas;
    canvas.resize(1200, 675);
    canvas.show();

    auto pumpMs = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    pumpMs(250);

    auto runCanvasPass = [&](bool grayFastPath, bool autoCrop, bool antiMoire, bool pboUpload, const char *label) {
        canvas.clearAllPages();
        canvas.setGrayscaleFastPath(grayFastPath);
        canvas.setAutoCropMargins(autoCrop);
        canvas.setAntiMoireFilter(antiMoire);
        canvas.setPboUploadEnabled(pboUpload);
        canvas.setChapterLayout(static_cast<int>(pages.size()), duomanga::MangaViewMode::ContinuousScroll, 100, 0);
        canvas.resetPerfStats();

        QElapsedTimer prepClk;
        prepClk.start();
        for (int i = 0; i < static_cast<int>(pages.size()); ++i)
            canvas.setPageImageRaw(i, pages[static_cast<size_t>(i)]);
        const double cpuPrepMs = static_cast<double>(prepClk.nsecsElapsed()) * 1e-6;

        canvas.setAutoScrollSpeed(8);
        canvas.setAutoScrollEnabled(true);
        pumpMs(1000);
        canvas.setAutoScrollEnabled(false);
        canvas.stopMotion();
        pumpMs(60);

        const auto st = canvas.perfStats();
        std::printf("  [%s] cpuPrep=%.1fms  gpuUpload=%.2fms (%d pg, %d R8, %d PBO, %d mip)  VRAM=%.2fMB  "
                    "frames=%d  avgFrame=%.2fms  maxFrame=%.2fms  dropped=%d  avgDraw=%.2fms  cropGain=+%.1f%%\n",
                    label, cpuPrepMs, st.totalUploadMs, st.uploadedPages, st.grayscalePages,
                    st.pboUploads, st.mipmapPages,
                    static_cast<double>(st.totalVramBytes) / (1024.0 * 1024.0),
                    st.frameCount, st.avgFrameMs, st.maxFrameMs, st.droppedFrames,
                    st.avgGpuDrawMs, autoCrop ? st.avgCropGainPct : 0.0);
        std::fflush(stdout);
        return st;
    };

    runCanvasPass(false, false, false, false, "A1: RGBA8 + NoCrop + NoMoire + Direct");
    runCanvasPass(true,  true,  false, true,  "B1: GL_R8 + AutoCrop + NoMoire + PBO ");
    runCanvasPass(true,  true,  true,  true,  "B2: GL_R8 + AutoCrop + Moire4x + PBO ");

    // --- A/B Test 2 (v3): Off-Thread Decode + PBO vs Sync Main-Thread Decode + Direct Upload ---
    {
        // Baseline A: Sync main-thread QImage::fromData + convert + crop + direct glTexImage2D
        canvas.clearAllPages();
        canvas.setGrayscaleFastPath(true);
        canvas.setAutoCropMargins(true);
        canvas.setAntiMoireFilter(true);
        canvas.setPboUploadEnabled(false);
        canvas.setChapterLayout(static_cast<int>(pageJpegs.size()), duomanga::MangaViewMode::ContinuousScroll, 100, 0);
        canvas.resetPerfStats();

        QElapsedTimer syncClk;
        syncClk.start();
        for (int i = 0; i < static_cast<int>(pageJpegs.size()); ++i) {
            QImage raw = QImage::fromData(pageJpegs[static_cast<size_t>(i)]);
            canvas.setPageImageRaw(i, raw);
        }
        const double syncMainBlockMs = static_cast<double>(syncClk.nsecsElapsed()) * 1e-6;
        canvas.setAutoScrollSpeed(9);
        canvas.setAutoScrollEnabled(true);
        pumpMs(450);
        canvas.setAutoScrollEnabled(false);
        canvas.stopMotion();
        const auto syncSt = canvas.perfStats();

        // Candidate B: Off-thread QThreadPool decodePageBytesOffThread + GLES 3.0 PBO upload
        canvas.clearAllPages();
        canvas.setPboUploadEnabled(true);
        canvas.setChapterLayout(static_cast<int>(pageJpegs.size()), duomanga::MangaViewMode::ContinuousScroll, 100, 0);
        canvas.resetPerfStats();

        std::vector<duomanga::DecodedMangaPage> decodedVec(pageJpegs.size());
        QElapsedTimer asyncWallClk;
        asyncWallClk.start();
        for (size_t i = 0; i < pageJpegs.size(); ++i) {
            const QByteArray jb = pageJpegs[i];
            QThreadPool::globalInstance()->start([jb, i, &decodedVec]() {
                decodedVec[i] = duomanga::SmoothMangaCanvas::decodePageBytesOffThread(jb, true, true);
            });
        }
        const double asyncDispatchMs = static_cast<double>(asyncWallClk.nsecsElapsed()) * 1e-6;
        QThreadPool::globalInstance()->waitForDone();
        const double asyncWallMs = static_cast<double>(asyncWallClk.nsecsElapsed()) * 1e-6;

        QElapsedTimer deliverClk;
        deliverClk.start();
        for (int i = 0; i < static_cast<int>(decodedVec.size()); ++i)
            canvas.setPageDecoded(i, decodedVec[static_cast<size_t>(i)]);
        const double asyncMainDeliverMs = static_cast<double>(deliverClk.nsecsElapsed()) * 1e-6;
        canvas.setAutoScrollSpeed(9);
        canvas.setAutoScrollEnabled(true);
        pumpMs(450);
        canvas.setAutoScrollEnabled(false);
        canvas.stopMotion();
        const auto asyncSt = canvas.perfStats();

        std::printf("  [DECODE_A: Sync MainThread + DirectGL] 12x 1200x1800: mainBlock=%.1fms  gpuUpload=%.2fms (%d PBO)\n",
                    syncMainBlockMs, syncSt.totalUploadMs, syncSt.pboUploads);
        std::printf("  [DECODE_B: OffThread Pool + GLES3 PBO] 12x 1200x1800: wall=%.1fms  mainBlock=%.2fms (dispatch=%.2f + deliver=%.2f)  gpuUpload=%.2fms (%d PBO)  (%.1fx less main-thread hitch!)\n",
                    asyncWallMs, asyncDispatchMs + asyncMainDeliverMs, asyncDispatchMs, asyncMainDeliverMs,
                    asyncSt.totalUploadMs, asyncSt.pboUploads,
                    syncMainBlockMs / std::max(0.05, asyncDispatchMs + asyncMainDeliverMs));
        std::fflush(stdout);
    }
    canvas.hide();

    // --- A/B Test 3 (v3): Pure-C++ Connected-Component Guided Panel Flow Detection Latency ---
    {
        QElapsedTimer pfClk;
        pfClk.start();
        int totalPanels = 0;
        for (const QImage &pg : pages) {
            const auto boxes = duomanga::SmoothMangaCanvas::detectMangaPanels(pg, duomanga::ReadingDirection::Rtl);
            totalPanels += boxes.size();
        }
        const double pfTotalMs = static_cast<double>(pfClk.nsecsElapsed()) * 1e-6;
        std::printf("  [PANEL_FLOW_CPP] 12x 1200x1800 pages: total=%.2fms  avg=%.2fms/page  detectedPanels=%d (avg %.1f/page)\n",
                    pfTotalMs, pfTotalMs / static_cast<double>(pages.size()),
                    totalPanels, static_cast<double>(totalPanels) / static_cast<double>(pages.size()));
        std::fflush(stdout);
    }

    // --- A/B Test 4 (v3): .cbz Chapter Pack I/O & Storage vs Loose PNG/JPG Files ---
    {
        QTemporaryDir tmpDir;
        if (tmpDir.isValid()) {
            const int nPages = 20;
            QStringList names;
            QVector<QByteArray> blobs;
            names.reserve(nPages);
            blobs.reserve(nPages);
            for (int i = 0; i < nPages; ++i) {
                names.append(QStringLiteral("page_%1.jpg").arg(i, 4, 10, QLatin1Char('0')));
                blobs.append(pageJpegs[static_cast<size_t>(i % pageJpegs.size())]);
            }

            // A: Loose files on ext4/flash
            const QString looseDir = tmpDir.filePath(QStringLiteral("loose_ch"));
            QDir().mkpath(looseDir);
            QElapsedTimer looseWClk;
            looseWClk.start();
            qint64 looseBytes = 0;
            for (int i = 0; i < nPages; ++i) {
                QFile f(looseDir + QLatin1Char('/') + names[i]);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    f.write(blobs[i]);
                    f.close();
                    looseBytes += QFileInfo(f).size();
                }
            }
            const double looseWriteMs = static_cast<double>(looseWClk.nsecsElapsed()) * 1e-6;

            QElapsedTimer looseRClk;
            looseRClk.start();
            qint64 looseReadSum = 0;
            for (int i = 0; i < nPages; ++i) {
                QFile f(looseDir + QLatin1Char('/') + names[i]);
                if (f.open(QIODevice::ReadOnly))
                    looseReadSum += f.readAll().size();
            }
            const double looseReadMs = static_cast<double>(looseRClk.nsecsElapsed()) * 1e-6;

            // B: Single-file standard .cbz via DuoChapterPack
            const QString cbzPath = tmpDir.filePath(QStringLiteral("chapter_pack.cbz"));
            QElapsedTimer cbzWClk;
            cbzWClk.start();
            QString cbzErr;
            const bool cbzWOk = duoshared::DuoChapterPack::writeCbz(cbzPath, names, blobs, &cbzErr);
            const double cbzWriteMs = static_cast<double>(cbzWClk.nsecsElapsed()) * 1e-6;
            const qint64 cbzBytes = QFileInfo(cbzPath).size();

            QElapsedTimer cbzRClk;
            cbzRClk.start();
            qint64 cbzReadSum = 0;
            duoshared::DuoCbzReader reader;
            if (reader.open(cbzPath)) {
                for (int i = 0; i < reader.pageCount(); ++i)
                    cbzReadSum += reader.readPage(i).size();
            }
            const double cbzReadMs = static_cast<double>(cbzRClk.nsecsElapsed()) * 1e-6;

            std::printf("  [PACK_A: Loose Files] %d files: write=%.2fms  read=%.2fms  bytes=%lld  inodes=%d\n",
                        nPages, looseWriteMs, looseReadMs, static_cast<long long>(looseBytes), nPages + 1);
            std::printf("  [PACK_B: Single .cbz] ok=%d  1 file: write=%.2fms  mmapRead=%.2fms  bytes=%lld  inodes=1 (readMatch=%d)\n",
                        cbzWOk ? 1 : 0, cbzWriteMs, cbzReadMs, static_cast<long long>(cbzBytes),
                        (cbzReadSum == looseReadSum) ? 1 : 0);
            std::fflush(stdout);
        }
    }

    // --- A/B Test 5 (v3): Native C++ DOM vs Pure-JS DOM/Regex Shim inside QuickJS-NG ---
    {
        QString html = QStringLiteral("<html><body><div class=\"catalog\">");
        for (int i = 0; i < 120; ++i) {
            html += QStringLiteral(
                        "<div class=\"manga-card\" data-id=\"%1\">"
                        "<a href=\"/manga/%1\"><img data-src=\"https://cdn.example.com/c/%1.jpg\" alt=\"Cover\"/>"
                        "<span class=\"title\">Cyber Blade Chronicles Vol. %1</span></a>"
                        "<span class=\"meta\">Ch. %2</span></div>")
                        .arg(i + 1)
                        .arg((i + 1) * 3);
        }
        html += QStringLiteral("</div></body></html>");
        const QByteArray htmlUtf8 = html.toUtf8();

        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        duoshared::registerNativeDomToQuickJs(ctx);
        const char *shims = duomanga::mangayomiRuntimeShimsJs();
        JSValue initRes = JS_Eval(ctx, shims, std::strlen(shims), "<shims>", JS_EVAL_TYPE_GLOBAL);
        JS_FreeValue(ctx, initRes);

        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "__benchHtml",
                          JS_NewStringLen(ctx, htmlUtf8.constData(), static_cast<size_t>(htmlUtf8.size())));
        JS_FreeValue(ctx, global);

        auto evalInt = [&](const char *code) -> int {
            JSValue v = JS_Eval(ctx, code, std::strlen(code), "<bench>", JS_EVAL_TYPE_GLOBAL);
            int32_t out = 0;
            JS_ToInt32(ctx, &out, v);
            JS_FreeValue(ctx, v);
            return static_cast<int>(out);
        };

        const char *jsFallbackScript =
            "(function(){ var n=0; for(var r=0;r<10;++r){"
            "  var cards = globalThis.__duoJsDomQueryFallback(__benchHtml, '.manga-card a');"
            "  n += cards.length;"
            "} return n; })()";
        const char *nativeDomScript =
            "(function(){ var n=0; for(var r=0;r<10;++r){"
            "  var cards = globalThis.__duoDomQuery(__benchHtml, '.manga-card a');"
            "  n += cards.length;"
            "} return n; })()";

        QElapsedTimer domAClk;
        domAClk.start();
        const int jsHits = evalInt(jsFallbackScript);
        const double domAMs = static_cast<double>(domAClk.nsecsElapsed()) * 1e-6;

        QElapsedTimer domBClk;
        domBClk.start();
        const int cppHits = evalInt(nativeDomScript);
        const double domBMs = static_cast<double>(domBClk.nsecsElapsed()) * 1e-6;

        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);

        std::printf("  [DOM_A: JS Parser/Regex Shim] 10x 120-card HTML: %.2fms (hits=%d)\n", domAMs, jsHits);
        std::printf("  [DOM_B: Native C++20 DOM QJS] 10x 120-card HTML: %.2fms (hits=%d, %.1fx faster!)\n",
                    domBMs, cppHits, domAMs / std::max(0.05, domBMs));
        std::fflush(stdout);
    }

    // --- A/B Test 6: Off-Thread QImageReader::setScaledSize() DCT Cover Decode vs Main-Thread Full Decode ---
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
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoManga);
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
        duomanga::KavitaConfigStore::flushAsyncSaves();
    });
    QObject::connect(&deckWin, &duomanga::MangaDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else {
        // Direct-to-Library cold startup (zero Kavita login flash!)
        QTimer::singleShot(0, &deckWin, &duomanga::MangaDeckWindow::ensureDefaultLibraryAndEnter);
    }

    const int rc = app.exec();
    duomanga::KavitaConfigStore::flushAsyncSaves();
    return rc;
}
