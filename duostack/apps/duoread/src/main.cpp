#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_chapter_pack.h"
#include "duo_icon.h"
#include "duo_native_dom.h"
#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "duoread_app.h"
#include "entity_memory.h"
#include "lnreader_shims.h"
#include "smooth_reader_canvas.h"

extern "C" {
#include "quickjs.h"
}

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QTimer>

#include <algorithm>
#include <clocale>
#include <cstdio>
#include <cstring>

namespace {

int runBenchAB() {
    std::printf("=== DuoRead v3 Hardware A/B Benchmark (--bench-ab) ===\n");

    // -------------------------------------------------------------------------
    // (a) Native C++ DOM (__duoDomQuery) vs Pure-JS Cheerio/Regex Shim (QuickJS)
    // -------------------------------------------------------------------------
    {
        QString sampleHtml;
        sampleHtml.reserve(56000);
        sampleHtml += QStringLiteral("<html><body><div class='chapter-list'><ul>");
        for (int i = 1; i <= 160; ++i) {
            sampleHtml += QStringLiteral(
                "<li class='ch-row' data-num='%1'><a class='ch-link' href='/novel/starlight/ch-%1'>"
                "Chapter %1: Azure Cloud Sect Trial Part %2</a><span class='date'>2026-11-30</span></li>")
                              .arg(i).arg((i % 5) + 1);
        }
        sampleHtml += QStringLiteral("</ul></div><article id='chapter-content'>");
        for (int p = 1; p <= 80; ++p) {
            sampleHtml += QStringLiteral(
                "<p class='story-para'>Elder Mo Feng raised the Sword of Eternity above Starlight Citadel "
                "as Lin Yue channeled the Nine Heavens Thunder Palm across paragraph %1 of the ancient hall.</p>")
                              .arg(p);
        }
        sampleHtml += QStringLiteral("<div class='ad-banner'>Buy coins!</div></article></body></html>");

        JSRuntime *rt = JS_NewRuntime();
        JSContext *ctx = JS_NewContext(rt);
        duoshared::registerNativeDomToQuickJs(ctx);
        const char *shims = duoread::lnReaderRuntimeShimsJs();
        JSValue initR = JS_Eval(ctx, shims, std::strlen(shims), "<shims>", JS_EVAL_TYPE_GLOBAL);
        JS_FreeValue(ctx, initR);

        const QByteArray htmlUtf8 = sampleHtml.toUtf8();
        JSValue global = JS_GetGlobalObject(ctx);
        JS_SetPropertyStr(ctx, global, "__benchHtml",
                          JS_NewStringLen(ctx, htmlUtf8.constData(), static_cast<size_t>(htmlUtf8.size())));
        JS_FreeValue(ctx, global);

        constexpr int kIters = 10;
        const char *jsCode =
            "(function(){ let n=0; n += __duoDomBenchJsOnly(__benchHtml, 'div.chapter-list ul li a.ch-link').length; "
            "n += __duoDomBenchJsOnly(__benchHtml, 'article#chapter-content p.story-para').length; return n; })()";
        const char *nativeCode =
            "(function(){ let n=0; n += __duoDomQuery(__benchHtml, 'div.chapter-list ul li a.ch-link').length; "
            "n += __duoDomQuery(__benchHtml, 'article#chapter-content p.story-para').length; return n; })()";

        // Warm up 1 run each
        int jsCount = 0;
        int nativeCount = 0;
        {
            JSValue v1 = JS_Eval(ctx, jsCode, std::strlen(jsCode), "<js-warm>", JS_EVAL_TYPE_GLOBAL);
            JS_ToInt32(ctx, &jsCount, v1);
            JS_FreeValue(ctx, v1);
            JSValue v2 = JS_Eval(ctx, nativeCode, std::strlen(nativeCode), "<nat-warm>", JS_EVAL_TYPE_GLOBAL);
            JS_ToInt32(ctx, &nativeCount, v2);
            JS_FreeValue(ctx, v2);
        }

        QElapsedTimer tJs;
        tJs.start();
        for (int i = 0; i < kIters; ++i) {
            JSValue v = JS_Eval(ctx, jsCode, std::strlen(jsCode), "<js-bench>", JS_EVAL_TYPE_GLOBAL);
            JS_FreeValue(ctx, v);
        }
        const double jsAvgMs = (static_cast<double>(tJs.nsecsElapsed()) / 1e6) / kIters;

        // Cold native parse (unique HTML whitespace per iter so LRU cache doesn't artificially inflate)
        QElapsedTimer tNatCold;
        tNatCold.start();
        for (int i = 0; i < kIters; ++i) {
            const QByteArray uniqueHtml = htmlUtf8 + QByteArray("<!--") + QByteArray::number(i) + QByteArray("-->");
            JSValue g = JS_GetGlobalObject(ctx);
            JS_SetPropertyStr(ctx, g, "__benchHtmlCold",
                              JS_NewStringLen(ctx, uniqueHtml.constData(), static_cast<size_t>(uniqueHtml.size())));
            JS_FreeValue(ctx, g);
            const char *coldCode =
                "(function(){ let n=0; n += __duoDomQuery(__benchHtmlCold, 'div.chapter-list ul li a.ch-link').length; "
                "n += __duoDomQuery(__benchHtmlCold, 'article#chapter-content p.story-para').length; return n; })()";
            JSValue v = JS_Eval(ctx, coldCode, std::strlen(coldCode), "<nat-cold>", JS_EVAL_TYPE_GLOBAL);
            JS_FreeValue(ctx, v);
        }
        const double natColdAvgMs = (static_cast<double>(tNatCold.nsecsElapsed()) / 1e6) / kIters;

        // Warm LRU native query (multiple selectors on same chapter HTML, typical plugin pattern)
        QElapsedTimer tNatWarm;
        tNatWarm.start();
        for (int i = 0; i < kIters; ++i) {
            JSValue v = JS_Eval(ctx, nativeCode, std::strlen(nativeCode), "<nat-warm>", JS_EVAL_TYPE_GLOBAL);
            JS_FreeValue(ctx, v);
        }
        const double natWarmAvgMs = (static_cast<double>(tNatWarm.nsecsElapsed()) / 1e6) / kIters;

        JS_FreeContext(ctx);
        JS_FreeRuntime(rt);

        std::printf("[A/B DOM] htmlBytes=%d matches(js=%d,native=%d) | pureJsCheerio=%.2fms | nativeDomCold=%.2fms (%.1fx) | nativeDomCached=%.2fms (%.1fx)\n",
                    static_cast<int>(htmlUtf8.size()), jsCount, nativeCount,
                    jsAvgMs, natColdAvgMs, jsAvgMs / std::max(0.001, natColdAvgMs),
                    natWarmAvgMs, jsAvgMs / std::max(0.001, natWarmAvgMs));
        std::fflush(stdout);
    }

    // -------------------------------------------------------------------------
    // (b) SQLite WAL+FTS5 + Zstd .duopack vs Flat Loose .html Files (500 chapters)
    // -------------------------------------------------------------------------
    {
        QTemporaryDir tmpDir;
        const QString flatDir = tmpDir.path() + QStringLiteral("/flat_html");
        QDir().mkpath(flatDir);
        const QString packPath = tmpDir.path() + QStringLiteral("/novel.duopack");
        const QString dbPath = tmpDir.path() + QStringLiteral("/fts.sqlite3");

        constexpr int kChapters = 500;
        QVector<duoshared::PackEntry> packEntries;
        packEntries.reserve(kChapters);
        QVector<QPair<int, QString>> entitySampleChapters;
        entitySampleChapters.reserve(50);

        qint64 flatTotalBytes = 0;
        QElapsedTimer tFlatWrite;
        tFlatWrite.start();
        for (int i = 0; i < kChapters; ++i) {
            QString html;
            html.reserve(6200);
            html += QStringLiteral("<h2>Chapter %1: Echoes of the Azure Cloud Sect</h2>").arg(i + 1);
            for (int p = 0; p < 22; ++p) {
                html += QStringLiteral(
                    "<p>Lin Feng meditated beneath the Jade Dragon Peak while Elder Bai reviewed the "
                    "Celestial Sword Formation. Inside Starlight Citadel, disciples of the Dawn Pavilion "
                    "debated the upcoming tournament in Valley of Mists (section %1-%2).</p>")
                            .arg(i + 1).arg(p + 1);
            }
            if (i == 386) {
                html += QStringLiteral(
                    "<p>Deep beneath the ruins, Elena Vance uncovered the secret Crimson Starlight Pavilion "
                    "monolith inscribed with the forbidden Ninefold Void Sutra.</p>");
            }
            const QByteArray bytes = html.toUtf8();
            flatTotalBytes += bytes.size();

            QFile f(flatDir + QStringLiteral("/ch_%1.html").arg(i));
            if (f.open(QIODevice::WriteOnly))
                f.write(bytes);

            packEntries.append(duoshared::PackEntry{QStringLiteral("ch_%1").arg(i), bytes});
            if (i < 50)
                entitySampleChapters.append({i, html});
        }
        const double flatWriteMs = static_cast<double>(tFlatWrite.nsecsElapsed()) / 1e6;

        // Baseline: Linear full-text scan across 500 flat HTML files on disk
        QElapsedTimer tFlatSearch;
        tFlatSearch.start();
        int flatHits = 0;
        const QByteArray needle = QByteArrayLiteral("Crimson Starlight Pavilion");
        for (int i = 0; i < kChapters; ++i) {
            QFile f(flatDir + QStringLiteral("/ch_%1.html").arg(i));
            if (f.open(QIODevice::ReadOnly)) {
                if (f.readAll().contains(needle))
                    ++flatHits;
            }
        }
        const double flatSearchMs = static_cast<double>(tFlatSearch.nsecsElapsed()) / 1e6;

        // v3: Single-file Zstd .duopack write + random-access read
        QElapsedTimer tPackWrite;
        tPackWrite.start();
        const bool packOk = duoshared::DuoChapterPack::writeZstdPack(packPath, packEntries, 3);
        const double packWriteMs = static_cast<double>(tPackWrite.nsecsElapsed()) / 1e6;
        const qint64 packBytes = QFileInfo(packPath).size();

        QElapsedTimer tPackRead;
        tPackRead.start();
        bool packFound = false;
        const QByteArray readBack = duoshared::DuoChapterPack::readZstdPackEntry(packPath, QStringLiteral("ch_386"), &packFound);
        const double packReadMs = static_cast<double>(tPackRead.nsecsElapsed()) / 1e6;

        // v3: SQLite WAL + FTS5 index + 500-chapter query latency
        duoshared::DuoSqliteStore store;
        double ftsIndexMs = 0.0;
        double ftsQueryAvgMs = 0.0;
        int ftsHits = 0;
        if (store.open(dbPath)) {
            QElapsedTimer tIdx;
            tIdx.start();
            store.beginTransaction();
            for (int i = 0; i < kChapters; ++i) {
                const QString plain = duoread::EntityMemoryEngine::htmlToPlainText(QString::fromUtf8(packEntries.at(i).data));
                store.indexChapterText(QStringLiteral("bench_novel"),
                                       QStringLiteral("ch_%1").arg(i),
                                       QStringLiteral("Chapter %1").arg(i + 1),
                                       plain);
            }
            store.commit();
            ftsIndexMs = static_cast<double>(tIdx.nsecsElapsed()) / 1e6;

            constexpr int kQueryRuns = 20;
            QElapsedTimer tQ;
            tQ.start();
            for (int r = 0; r < kQueryRuns; ++r) {
                const auto hits = store.searchBook(QStringLiteral("bench_novel"), QStringLiteral("Crimson Starlight Pavilion"), 20);
                ftsHits = hits.size();
            }
            ftsQueryAvgMs = (static_cast<double>(tQ.nsecsElapsed()) / 1e6) / kQueryRuns;
            store.close();
        }

        std::printf("[A/B STORAGE+FTS5] chapters=%d zstdAvail=%d packOk=%d readOk=%d(%.2fms) | flatBytes=%lld vs duopackBytes=%lld (%.2fx smaller) | flatWrite=%.1fms vs packWrite=%.1fms | flatScan500=%.2fms(hits=%d) vs fts5Query500=%.3fms(hits=%d, %.1fx faster) | ftsIndex500=%.1fms\n",
                    kChapters,
                    duoshared::DuoChapterPack::isZstdAvailable() ? 1 : 0,
                    packOk ? 1 : 0,
                    (packFound && readBack.contains(needle)) ? 1 : 0,
                    packReadMs,
                    static_cast<long long>(flatTotalBytes),
                    static_cast<long long>(packBytes),
                    static_cast<double>(flatTotalBytes) / std::max(1.0, static_cast<double>(packBytes)),
                    flatWriteMs, packWriteMs,
                    flatSearchMs, flatHits,
                    ftsQueryAvgMs, ftsHits,
                    flatSearchMs / std::max(0.001, ftsQueryAvgMs),
                    ftsIndexMs);
        std::fflush(stdout);

        // ---------------------------------------------------------------------
        // (d) Deterministic C++ Entity Memory Extraction Latency (50 chapters)
        // ---------------------------------------------------------------------
        QElapsedTimer tEnt;
        tEnt.start();
        const auto entities = duoread::EntityMemoryEngine::extractFromChapters(entitySampleChapters, true, 64);
        const double entMs = static_cast<double>(tEnt.nsecsElapsed()) / 1e6;
        QString top3;
        for (int i = 0; i < std::min<int>(3, static_cast<int>(entities.size())); ++i) {
            if (i > 0) top3 += QStringLiteral(", ");
            top3 += QStringLiteral("%1[%2:%3x]").arg(entities.at(i).name, entities.at(i).category).arg(entities.at(i).mentions);
        }
        std::printf("[BENCH ENTITY-MEMORY] chapters=%d elapsed=%.2fms (%.3fms/ch) entities=%d top3={%s}\n",
                    static_cast<int>(entitySampleChapters.size()),
                    entMs,
                    entMs / std::max(1, static_cast<int>(entitySampleChapters.size())),
                    static_cast<int>(entities.size()),
                    qPrintable(top3));
        std::fflush(stdout);
    }

    // -------------------------------------------------------------------------
    // (c) Off-Thread Background Tile Pre-Rasterizer vs Sync Main-Thread Raster
    // -------------------------------------------------------------------------
    {
        QString longHtml = QStringLiteral("<html><body style='color:#E2E8F0; font-family:serif; font-size:22px; line-height:155%;'>");
        for (int p = 1; p <= 90; ++p) {
            longHtml += QStringLiteral(
                "<p>Paragraph %1 — Beneath the luminous canopy of Starlight Citadel, the wind carried echoes of ancient "
                "swords clashing across the Jade Dragon Peak while scholars recorded every glyph onto crystalline tablets.</p>")
                            .arg(p);
        }
        longHtml += QStringLiteral("</body></html>");

        constexpr int kLogicalW = 1200;
        constexpr int kTileLogicalH = 500;
        constexpr qreal kDpr = 1.6;
        const int physW = static_cast<int>(kLogicalW * kDpr);
        const int physH = static_cast<int>(kTileLogicalH * kDpr);

        QTextDocument syncDoc;
        syncDoc.setDocumentMargin(0.0);
        syncDoc.setHtml(longHtml);
        syncDoc.setTextWidth(static_cast<qreal>(kLogicalW));

        constexpr int kTilesToMeasure = 6;
        double syncMaxMs = 0.0;
        double syncTotalMs = 0.0;
        for (int t = 0; t < kTilesToMeasure; ++t) {
            QElapsedTimer tm;
            tm.start();
            QImage img(physW, physH, QImage::Format_RGBA8888);
            img.setDevicePixelRatio(kDpr);
            img.fill(QColor(24, 28, 36));
            QPainter p(&img);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            p.setRenderHint(QPainter::Antialiasing, true);
            const double topY = static_cast<double>(t * kTileLogicalH);
            p.translate(0.0, -topY);
            syncDoc.drawContents(&p, QRectF(0.0, topY, kLogicalW, kTileLogicalH));
            p.end();
            const double ms = static_cast<double>(tm.nsecsElapsed()) / 1e6;
            syncTotalMs += ms;
            if (ms > syncMaxMs) syncMaxMs = ms;
        }
        const double syncAvgMs = syncTotalMs / kTilesToMeasure;

        // v3 Off-Thread Background Pre-Rasterizer on SmoothReaderCanvas
        duoread::SmoothReaderCanvas canvas;
        canvas.resize(kLogicalW, 675);
        canvas.setOffThreadPreRasterEnabled(true);
        canvas.setHtml(longHtml);

        double asyncScheduleMaxMs = 0.0;
        double asyncScheduleTotalMs = 0.0;
        int readyHits = 0;
        for (int t = 0; t < kTilesToMeasure; ++t) {
            canvas.setScrollY(static_cast<double>(t * kTileLogicalH));
            QElapsedTimer schedTimer;
            schedTimer.start();
            canvas.triggerPreRasterNow();
            const double schedMs = static_cast<double>(schedTimer.nsecsElapsed()) / 1e6;
            asyncScheduleTotalMs += schedMs;
            if (schedMs > asyncScheduleMaxMs) asyncScheduleMaxMs = schedMs;
            canvas.waitForPendingPreRaster(2000);
            if (canvas.hasReadyTileImage(t + 1))
                ++readyHits;
        }
        const double asyncScheduleAvgMs = asyncScheduleTotalMs / kTilesToMeasure;

        std::printf("[A/B TILE-RASTER] tiles=%d (%dx%d phys) | syncMainThreadAvg=%.2fms syncMainThreadMax=%.2fms | offThreadMainThreadAvg=%.3fms offThreadMainThreadMax=%.3fms (%.1fx lower main-thread spike) | readyLookaheadHits=%d/%d\n",
                    kTilesToMeasure, physW, physH,
                    syncAvgMs, syncMaxMs,
                    asyncScheduleAvgMs, asyncScheduleMaxMs,
                    syncMaxMs / std::max(0.001, asyncScheduleMaxMs),
                    readyHits, kTilesToMeasure);
        std::fflush(stdout);
    }

    std::printf("=== DuoRead v3 --bench-ab COMPLETE ===\n");
    std::fflush(stdout);
    return 0;
}

} // namespace

int main(int argc, char *argv[]) {
    QElapsedTimer benchTimer;
    benchTimer.start();
    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duoread"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duoread"));
    app.setApplicationDisplayName(QStringLiteral("DuoRead"));
    app.setApplicationVersion(QStringLiteral(DUOREAD_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoRead));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen Calibre-Web & EPUB reader for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption singleScreenOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode (for desktop testing)"));
    QCommandLineOption openEpubOpt(
        QStringLiteral("open-epub"),
        QStringLiteral("Open a local EPUB file immediately"),
        QStringLiteral("path"));
    QCommandLineOption benchStartupOpt(
        QStringLiteral("bench-startup"),
        QStringLiteral("Print first-paint startup latency & VmRSS and exit"));
    QCommandLineOption benchAbOpt(
        QStringLiteral("bench-ab"),
        QStringLiteral("Run DuoRead v3 hardware A/B benchmarks (DOM, FTS5+Zstd, Tile Pre-Raster, Entity Memory) and exit"));
    parser.addOption(singleScreenOpt);
    parser.addOption(openEpubOpt);
    parser.addOption(benchStartupOpt);
    parser.addOption(benchAbOpt);
    parser.process(app);

    if (parser.isSet(benchAbOpt))
        return runBenchAB();

    const bool benchStartup = parser.isSet(benchStartupOpt);
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duoread"));
    if (!benchStartup && !instanceLock)
        return 0;

    const duoread::CalibreConfig cfg = duoread::CalibreConfigStore::loadConfig();
    duoread::CalibreClient client;
    client.setConfig(cfg);

    duoread::ReadStageWindow stageWin(&client);
    duoread::ReadDeckWindow deckWin(&client, &stageWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duoread"),
        QStringLiteral("DuoRead Reader"),
        QStringLiteral("DuoRead Deck"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duoread::ReadDeckWindow::onScreensChanged);
    duoshared::wireDualWindowClose(&stageWin, &deckWin);
    QObject::connect(&deckWin, &duoread::ReadDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    const QString epubPath = parser.value(openEpubOpt);
    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else if (!epubPath.isEmpty()) {
        QTimer::singleShot(100, &deckWin, [&deckWin, epubPath]() {
            deckWin.openLocalEpubPath(epubPath);
        });
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duoread::ReadDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
