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
#include "epub_reader.h"
#include "lnreader_shims.h"
#include "smooth_reader_canvas.h"

extern "C" {
#include "quickjs.h"
}

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPainter>
#include <QSet>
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

struct PackMigrateStats {
    qint64 beforeBytes = 0;
    qint64 afterBytes = 0;
    int looseFound = 0;
    int looseRemoved = 0;
    int emptyLoose = 0;
    int totalPacked = 0;
    int sanitizedCount = 0;
    bool rewrotePack = false;
    bool verified = false;
    QString error;
};

PackMigrateStats migrateAndSanitizeArchiveDir(const QString &archiveDir) {
    PackMigrateStats st;
    const QDir dir(archiveDir);
    if (!dir.exists()) {
        st.verified = true;
        return st;
    }

    const QString packPath = archiveDir + QStringLiteral("/chapters.duopack");
    const QFileInfo packFi(packPath);
    if (packFi.exists() && packFi.size() > 0)
        st.beforeBytes += packFi.size();

    const QFileInfoList looseFiles = dir.entryInfoList({QStringLiteral("*.html")}, QDir::Files, QDir::Name);
    st.looseFound = static_cast<int>(looseFiles.size());
    for (const QFileInfo &fi : looseFiles)
        st.beforeBytes += fi.size();

    QMap<QString, QByteArray> merged;
    if (packFi.exists() && packFi.size() > 0) {
        duoshared::DuoZstdPackReader reader;
        QString err;
        if (!reader.open(packPath, &err)) {
            st.error = QStringLiteral("Failed to open existing pack: %1").arg(err);
            return st;
        }
        const QStringList keys = reader.entryKeys();
        for (const QString &k : keys) {
            bool found = false;
            const QByteArray blob = reader.readEntry(k, &found, &err);
            if (!found) {
                st.error = QStringLiteral("Corrupt existing pack entry %1: %2").arg(k, err);
                return st;
            }
            merged.insert(k, blob);
        }
        reader.close();
    }

    QStringList loosePathsToRemove;
    loosePathsToRemove.reserve(looseFiles.size());
    for (const QFileInfo &fi : looseFiles) {
        if (fi.size() <= 0) {
            ++st.emptyLoose;
            continue;
        }
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly)) {
            st.error = QStringLiteral("Failed to read loose chapter %1").arg(fi.fileName());
            return st;
        }
        const QByteArray blob = f.readAll();
        if (blob.isEmpty()) {
            ++st.emptyLoose;
            continue;
        }
        merged.insert(fi.completeBaseName(), blob);
        loosePathsToRemove.append(fi.absoluteFilePath());
    }

    if (merged.isEmpty()) {
        st.afterBytes = packFi.exists() ? packFi.size() : 0;
        st.verified = true;
        return st;
    }

    for (auto it = merged.begin(); it != merged.end(); ++it) {
        const QString rawHtml = QString::fromUtf8(it.value());
        const QString cleanHtml = duoread::EpubReader::sanitizeWebChapterHtml(rawHtml);
        if (!cleanHtml.isEmpty() && cleanHtml != rawHtml) {
            it.value() = cleanHtml.toUtf8();
            ++st.sanitizedCount;
        }
    }

    const bool needWrite = !loosePathsToRemove.isEmpty() || st.sanitizedCount > 0 || !packFi.exists();
    if (needWrite) {
        QVector<duoshared::PackEntry> entries;
        entries.reserve(merged.size());
        for (auto it = merged.cbegin(); it != merged.cend(); ++it)
            entries.append(duoshared::PackEntry{it.key(), it.value()});

        QString err;
        if (!duoshared::DuoChapterPack::writeZstdPack(packPath, entries, 3, &err)) {
            st.error = QStringLiteral("writeZstdPack failed: %1").arg(err);
            return st;
        }
        st.rewrotePack = true;
    }

    // Mandatory verification BEFORE deleting any legacy loose .html files!
    {
        duoshared::DuoZstdPackReader verifier;
        QString err;
        if (!verifier.open(packPath, &err)) {
            st.error = QStringLiteral("Pack verification open failed: %1").arg(err);
            return st;
        }
        const int count = verifier.entryCount();
        if (count != static_cast<int>(merged.size())) {
            st.error = QStringLiteral("Pack entry count mismatch: got %1 expected %2")
                           .arg(count)
                           .arg(static_cast<int>(merged.size()));
            return st;
        }
        const QList<int> probeIndices = {0, count / 2, count - 1};
        for (int idx : probeIndices) {
            if (idx < 0 || idx >= count)
                continue;
            const QByteArray blob = verifier.readEntryAt(idx, &err);
            if (blob.isEmpty()) {
                st.error = QStringLiteral("Pack verification readEntryAt(%1) failed: %2").arg(idx).arg(err);
                return st;
            }
        }
        st.totalPacked = count;
        verifier.close();
    }

    for (const QString &p : loosePathsToRemove) {
        if (QFile::remove(p))
            ++st.looseRemoved;
    }

    st.afterBytes = QFileInfo(packPath).size();
    st.verified = true;
    return st;
}

bool novelMetadataNeedsCleanup(const QJsonObject &rawObj) {
    static const char *kNovelFields[] = {"pluginName", "name", "summary", "author", "artist", "status", "genres"};
    for (const char *fld : kNovelFields) {
        const QString v = rawObj.value(QLatin1String(fld)).toString();
        if (v != duoread::CalibreConfigStore::cleanScrapedText(v))
            return true;
    }
    const QString epub = rawObj.value(QStringLiteral("exportedEpubPath")).toString();
    if (!epub.isEmpty() && !QFileInfo::exists(epub))
        return true;
    for (const QJsonValue &cv : rawObj.value(QStringLiteral("chapters")).toArray()) {
        const QJsonObject co = cv.toObject();
        const QString cname = co.value(QStringLiteral("name")).toString();
        const QString crel = co.value(QStringLiteral("releaseTime")).toString();
        if (cname != duoread::CalibreConfigStore::cleanScrapedText(cname) ||
            crel != duoread::CalibreConfigStore::cleanScrapedText(crel)) {
            return true;
        }
    }
    return false;
}

int runMigrateLibrary() {
    QElapsedTimer totalTimer;
    totalTimer.start();

    std::printf("=== DuoRead v3 Library Migration & Verification (--migrate-library) ===\n");
    std::printf("[ENV] configDir=%s\n", qPrintable(duoread::CalibreConfigStore::configDir()));
    std::printf("[ENV] novelsDir=%s\n", qPrintable(duoread::CalibreConfigStore::lnReaderRootDir()));
    std::printf("[ENV] booksDir=%s\n", qPrintable(duoread::CalibreConfigStore::offlineBooksDir()));
    std::printf("[ENV] ftsDb=%s\n", qPrintable(duoread::CalibreConfigStore::ftsDatabasePath()));
    std::printf("[ENV] zstdAvail=%d sqliteAvail=%d\n",
                duoshared::DuoChapterPack::isZstdAvailable() ? 1 : 0,
                duoshared::DuoSqliteStore::isAvailable() ? 1 : 0);
    std::fflush(stdout);

    auto &fts = duoread::CalibreConfigStore::chapterFtsStore();
    if (!fts.isOpen()) {
        std::fprintf(stderr, "[ERROR] Failed to open SQLite FTS5 store: %s\n", qPrintable(fts.lastError()));
        return 1;
    }
    std::printf("[ENV] sqliteOpen=1 fts5=%d\n", fts.hasFts5() ? 1 : 0);

    const duoread::CalibreConfig cfg = duoread::CalibreConfigStore::loadConfig();

    // Collect all LNReader library IDs from config + disk
    QStringList lnLibraryIds;
    for (const auto &lib : cfg.libraries) {
        if (lib.type == duoread::LibraryType::LnReader && !lnLibraryIds.contains(lib.id))
            lnLibraryIds.append(lib.id);
    }
    {
        const QDir rootDir(duoread::CalibreConfigStore::lnReaderRootDir());
        for (const QFileInfo &sub : rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (sub.fileName() == QLatin1String("chapters"))
                continue;
            if (QFileInfo::exists(sub.absoluteFilePath() + QStringLiteral("/novels.json")) &&
                !lnLibraryIds.contains(sub.fileName())) {
                lnLibraryIds.append(sub.fileName());
            }
        }
    }

    qint64 grandBeforeBytes = 0;
    qint64 grandAfterBytes = 0;
    int grandNovels = 0;
    int grandPacked = 0;
    int grandLooseRemoved = 0;
    int grandSanitized = 0;
    int grandFtsTotal = 0;
    int grandFtsAdded = 0;
    int grandMetaCleaned = 0;
    int errors = 0;
    QSet<QString> processedArchiveDirs;

    for (const QString &libId : lnLibraryIds) {
        const QString novelsFile = duoread::CalibreConfigStore::lnReaderLibraryNovelsFile(libId);
        QFile nf(novelsFile);
        if (!nf.open(QIODevice::ReadOnly))
            continue;
        const QJsonArray rawNovels = QJsonDocument::fromJson(nf.readAll()).object().value(QStringLiteral("novels")).toArray();
        nf.close();

        std::printf("\n--- Library: %s (%d novels) ---\n",
                    qPrintable(libId), static_cast<int>(rawNovels.size()));

        QHash<QString, PackMigrateStats> statsByKey;
        QSet<QString> dirtyMetaKeys;

        // Pass 1: Sanitize & pack chapters BEFORE loadLnNovels() auto-migrates raw HTML
        for (const QJsonValue &nv : rawNovels) {
            const QJsonObject no = nv.toObject();
            duoread::LnNovel stub;
            stub.pluginId = no.value(QStringLiteral("pluginId")).toString();
            stub.path = no.value(QStringLiteral("path")).toString();
            if (stub.pluginId.isEmpty() || stub.path.isEmpty())
                continue;
            const QString nKey = stub.uniqueKey();
            const QString archiveDir = duoread::CalibreConfigStore::lnReaderNovelArchiveDir(nKey);
            processedArchiveDirs.insert(QFileInfo(archiveDir).fileName());

            const PackMigrateStats st = migrateAndSanitizeArchiveDir(archiveDir);
            statsByKey.insert(nKey, st);
            if (!st.verified) {
                std::fprintf(stderr, "[ERROR] Archive migration failed for %s: %s\n",
                             qPrintable(nKey), qPrintable(st.error));
                ++errors;
            }
            if (novelMetadataNeedsCleanup(no))
                dirtyMetaKeys.insert(nKey);
        }

        // Pass 2: Load cleaned LnNovel structs, fix any dirty metadata, and build SQLite WAL + FTS5 index
        const QVector<duoread::LnNovel> novels = duoread::CalibreConfigStore::loadLnNovels(libId);
        for (duoread::LnNovel n : novels) {
            ++grandNovels;
            const QString nKey = n.uniqueKey();
            const PackMigrateStats st = statsByKey.value(nKey);
            grandBeforeBytes += st.beforeBytes;
            grandAfterBytes += st.afterBytes;
            grandPacked += st.totalPacked;
            grandLooseRemoved += st.looseRemoved;
            grandSanitized += st.sanitizedCount;

            if (dirtyMetaKeys.contains(nKey)) {
                if (!n.exportedEpubPath.isEmpty() && !QFileInfo::exists(n.exportedEpubPath))
                    n.exportedEpubPath.clear();
                if (duoread::CalibreConfigStore::saveLnNovel(n))
                    ++grandMetaCleaned;
            }

            // Bulk SQLite WAL + FTS5 indexing using a single open DuoZstdPackReader
            int indexedNow = 0;
            const QString packPath = duoread::CalibreConfigStore::lnReaderNovelPackFile(nKey);
            duoshared::DuoZstdPackReader reader;
            const bool readerOpen = QFileInfo::exists(packPath) && reader.open(packPath);
            if (readerOpen && !n.chapters.isEmpty()) {
                QVector<int> toIndex;
                toIndex.reserve(n.chapters.size());
                for (int i = 0; i < n.chapters.size(); ++i) {
                    const auto &ch = n.chapters.at(i);
                    if (ch.path.isEmpty())
                        continue;
                    const QString eKey = duoread::CalibreConfigStore::lnReaderChapterEntryKey(ch.path);
                    if (!reader.contains(eKey))
                        continue;
                    if (st.sanitizedCount > 0 || !fts.hasChapter(nKey, ch.path))
                        toIndex.append(i);
                }
                if (!toIndex.isEmpty()) {
                    fts.beginTransaction();
                    for (int idx : toIndex) {
                        const auto &ch = n.chapters.at(idx);
                        const QString eKey = duoread::CalibreConfigStore::lnReaderChapterEntryKey(ch.path);
                        bool found = false;
                        const QByteArray blob = reader.readEntry(eKey, &found);
                        if (!found || blob.isEmpty())
                            continue;
                        const QString title = ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(idx + 1) : ch.name;
                        const QString plain = duoread::EntityMemoryEngine::htmlToPlainText(QString::fromUtf8(blob));
                        if (!plain.isEmpty() && fts.indexChapterText(nKey, ch.path, title, plain))
                            ++indexedNow;
                    }
                    fts.commit();
                }
                reader.close();
            }

            const int ftsCount = fts.chapterCount(nKey);
            grandFtsTotal += ftsCount;
            grandFtsAdded += indexedNow;

            const double ratio = (st.afterBytes > 0)
                                     ? static_cast<double>(st.beforeBytes) / static_cast<double>(st.afterBytes)
                                     : 0.0;
            const char *epubState = n.exportedEpubPath.isEmpty()
                                        ? "NONE"
                                        : (QFileInfo::exists(n.exportedEpubPath) ? "OK" : "MISSING");

            // Quick FTS5 live query latency check on first word of title
            QString probeWord;
            for (const QString &w : n.displayTitle().split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
                QString cleaned;
                for (const QChar c : w) {
                    if (c.isLetterOrNumber())
                        cleaned.append(c);
                }
                if (cleaned.size() >= 4) {
                    probeWord = cleaned;
                    break;
                }
            }
            if (probeWord.isEmpty())
                probeWord = QStringLiteral("chapter");
            QElapsedTimer qTimer;
            qTimer.start();
            const auto hits = fts.searchBook(nKey, probeWord, 10);
            const double qMs = static_cast<double>(qTimer.nsecsElapsed()) / 1e6;

            std::printf("[NOVEL] \"%s\" | key=%s | ch=%d/%d | packed=%d looseMigrated=%d sanitized=%d | bytes=%lld->%lld (%.2fx) | fts=%d (+%d) | ftsProbe('%s')=%d hits in %.3fms | epub=%s\n",
                        qPrintable(n.displayTitle()),
                        qPrintable(nKey),
                        n.downloadedCount(),
                        static_cast<int>(n.chapters.size()),
                        st.totalPacked,
                        st.looseRemoved,
                        st.sanitizedCount,
                        static_cast<long long>(st.beforeBytes),
                        static_cast<long long>(st.afterBytes),
                        ratio,
                        ftsCount,
                        indexedNow,
                        qPrintable(probeWord),
                        static_cast<int>(hits.size()),
                        qMs,
                        epubState);
            std::fflush(stdout);
        }
    }

    // Pass 3: Migrate any orphan chapter cache directories (e.g. removed novels with loose .html)
    {
        const QDir chaptersRoot(duoread::CalibreConfigStore::lnReaderRootDir() + QStringLiteral("/chapters"));
        if (chaptersRoot.exists()) {
            for (const QFileInfo &sub : chaptersRoot.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
                if (processedArchiveDirs.contains(sub.fileName()))
                    continue;
                const PackMigrateStats st = migrateAndSanitizeArchiveDir(sub.absoluteFilePath());
                if (!st.verified) {
                    std::fprintf(stderr, "[ERROR] Orphan archive migration failed for %s: %s\n",
                                 qPrintable(sub.fileName()), qPrintable(st.error));
                    ++errors;
                }
                if (st.beforeBytes > 0 || st.totalPacked > 0) {
                    grandBeforeBytes += st.beforeBytes;
                    grandAfterBytes += st.afterBytes;
                    grandPacked += st.totalPacked;
                    grandLooseRemoved += st.looseRemoved;
                    grandSanitized += st.sanitizedCount;
                    std::printf("[ORPHAN] dir=%s | packed=%d looseMigrated=%d sanitized=%d | bytes=%lld->%lld\n",
                                qPrintable(sub.fileName()),
                                st.totalPacked,
                                st.looseRemoved,
                                st.sanitizedCount,
                                static_cast<long long>(st.beforeBytes),
                                static_cast<long long>(st.afterBytes));
                }
            }
        }
    }

    // Pass 4: Validate all exported / local EPUBs using DuoRead's own EpubReader
    int epubsTotal = 0;
    int epubsValid = 0;
    {
        const QDir booksDir(duoread::CalibreConfigStore::offlineBooksDir());
        const QFileInfoList epubs = booksDir.entryInfoList({QStringLiteral("*.epub")}, QDir::Files, QDir::Name);
        if (!epubs.isEmpty())
            std::printf("\n--- Local / Exported EPUBs (%d files) ---\n", static_cast<int>(epubs.size()));
        for (const QFileInfo &fi : epubs) {
            ++epubsTotal;
            QElapsedTimer epTimer;
            epTimer.start();
            const duoread::EpubDocument doc = duoread::EpubReader::loadFromFile(fi.absoluteFilePath());
            const double epMs = static_cast<double>(epTimer.nsecsElapsed()) / 1e6;
            if (doc.valid) {
                ++epubsValid;
                std::printf("[EPUB] \"%s\" | valid=1 | title=\"%s\" | chapters=%d | bytes=%lld | parse=%.1fms\n",
                            qPrintable(fi.fileName()),
                            qPrintable(doc.title),
                            static_cast<int>(doc.chapters.size()),
                            static_cast<long long>(fi.size()),
                            epMs);
            } else {
                ++errors;
                std::fprintf(stderr, "[EPUB] \"%s\" | valid=0 | error=%s\n",
                             qPrintable(fi.fileName()), qPrintable(doc.error));
            }
            std::fflush(stdout);
        }
    }

    fts.close();

    const qint64 savedBytes = std::max<qint64>(0, grandBeforeBytes - grandAfterBytes);
    const double grandRatio = (grandAfterBytes > 0)
                                  ? static_cast<double>(grandBeforeBytes) / static_cast<double>(grandAfterBytes)
                                  : 0.0;
    std::printf("\n[MIGRATE SUMMARY] novels=%d packedChapters=%d looseMigrated=%d htmlSanitized=%d metaCleaned=%d | bytes=%lld->%lld (saved=%lld, %.2fx) | ftsTotal=%d (+%d) | epubs=%d/%d | errors=%d | elapsed=%.2fs\n",
                grandNovels,
                grandPacked,
                grandLooseRemoved,
                grandSanitized,
                grandMetaCleaned,
                static_cast<long long>(grandBeforeBytes),
                static_cast<long long>(grandAfterBytes),
                static_cast<long long>(savedBytes),
                grandRatio,
                grandFtsTotal,
                grandFtsAdded,
                epubsValid,
                epubsTotal,
                errors,
                static_cast<double>(totalTimer.elapsed()) / 1000.0);
    std::fflush(stdout);
    return errors == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--migrate-library") == 0) {
            QCoreApplication app(argc, argv);
            app.setApplicationName(QStringLiteral("duoread"));
            app.setApplicationVersion(QStringLiteral(DUOREAD_VERSION));
            std::setlocale(LC_NUMERIC, "C");
            return runMigrateLibrary();
        }
    }

    QElapsedTimer benchTimer;
    benchTimer.start();
    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duoread"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duoread"));
    app.setApplicationDisplayName(QStringLiteral("DuoRead"));
    app.setApplicationVersion(QStringLiteral(DUOREAD_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoRead);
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
    QCommandLineOption migrateLibraryOpt(
        QStringLiteral("migrate-library"),
        QStringLiteral("Migrate legacy loose HTML chapters to Zstd .duopack, sanitize HTML, build SQLite FTS5 index, and verify EPUBs"));
    parser.addOption(singleScreenOpt);
    parser.addOption(openEpubOpt);
    parser.addOption(benchStartupOpt);
    parser.addOption(benchAbOpt);
    parser.addOption(migrateLibraryOpt);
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
    } else if (cfg.hasAnyLibrary()) {
        QTimer::singleShot(0, &deckWin, &duoread::ReadDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
