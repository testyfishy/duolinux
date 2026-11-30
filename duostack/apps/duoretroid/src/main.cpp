#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duoretroid_app.h"
#include "retroid_library.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>

#include <cstdio>

int main(int argc, char *argv[]) {
    QElapsedTimer bootClock;
    bootClock.start();

    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setAlphaBufferSize(0);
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
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoRetroid));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("DuoRetroid — Dual-screen retro gaming frontend & libretro host"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen mode"));
    QCommandLineOption benchOpt(QStringLiteral("bench-startup"), QStringLiteral("Print startup latency and exit"));
    QCommandLineOption benchCoreOpt(QStringLiteral("bench-core"), QStringLiteral("Live-benchmark a libretro core .so"), QStringLiteral("corePath"));
    QCommandLineOption benchRomOpt(QStringLiteral("bench-rom"), QStringLiteral("ROM path for --bench-core"), QStringLiteral("romPath"));
    QCommandLineOption benchSysOpt(QStringLiteral("bench-sys"), QStringLiteral("System ID for --bench-core (e.g. gba, snes, nds)"), QStringLiteral("sysId"), QStringLiteral("gba"));
    QCommandLineOption benchMsOpt(QStringLiteral("bench-ms"), QStringLiteral("Duration in ms for --bench-core"), QStringLiteral("ms"), QStringLiteral("3500"));
    parser.addOption(singleOpt);
    parser.addOption(benchOpt);
    parser.addOption(benchCoreOpt);
    parser.addOption(benchRomOpt);
    parser.addOption(benchSysOpt);
    parser.addOption(benchMsOpt);
    parser.process(app);

    duoretroid::RetroidLibrary lib;
    duoretroid::RetroidStageWindow stage(&lib);
    duoretroid::RetroidDeckWindow deck(&lib, &stage);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duoretroid"),
        QStringLiteral("DuoRetroid Stage"),
        QStringLiteral("DuoRetroid Deck"),
        true,
        false);
    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deck, &duoretroid::RetroidDeckWindow::onScreensChanged);
    QObject::connect(&deck, &duoretroid::RetroidDeckWindow::quitRequested, &app, &QApplication::quit);
    QObject::connect(&stage, &duoretroid::RetroidStageWindow::windowClosing, &app, &QApplication::quit);
    QObject::connect(&deck, &duoretroid::RetroidDeckWindow::windowClosing, &app, &QApplication::quit);

    router.attach(&stage, &deck, parser.isSet(singleOpt));
    router.applyPlacement();

    if (parser.isSet(benchOpt)) {
        QTimer::singleShot(0, &app, [&]() {
            std::printf("BENCH_STARTUP_MS=%lld\n", static_cast<long long>(bootClock.elapsed()));
            std::fflush(stdout);
            app.quit();
        });
    } else if (parser.isSet(benchCoreOpt) && parser.isSet(benchRomOpt)) {
        const QString corePath = parser.value(benchCoreOpt);
        const QString romPath = parser.value(benchRomOpt);
        const QString sysId = parser.value(benchSysOpt);
        const int durMs = std::max(1000, parser.value(benchMsOpt).toInt());

        QTimer::singleShot(150, &app, [&deck, &stage, &app, corePath, romPath, sysId, durMs]() {
            duoretroid::RomEntry rom;
            rom.id = QStringLiteral("bench_") + sysId;
            rom.systemId = sysId;
            rom.fileName = QFileInfo(romPath).fileName();
            rom.title = QFileInfo(romPath).completeBaseName();
            rom.filePath = romPath;
            rom.fileSizeBytes = QFileInfo(romPath).size();

            deck.launchRom(rom, corePath);
            QTimer::singleShot(durMs, &app, [&deck, &stage, &app, corePath]() {
                const auto st = deck.liveHostStats();
                const double glMs = (stage.gameCanvas() ? stage.gameCanvas()->lastPaintMs() : 0.0);
                std::printf("LIVE_BENCH core=%s fps=%.2f avg_run_ms=%.3f p95_run_ms=%.3f p99_run_ms=%.3f "
                            "gl_paint_ms=%.3f frames=%llu a73=%d uclamp=%d rewind_throttled=%d\n",
                            qPrintable(QFileInfo(corePath).baseName()),
                            st.fps, st.avgRunMs, st.p95RunMs, st.p99RunMs, glMs,
                            static_cast<unsigned long long>(st.frames),
                            st.pinnedA73 ? 1 : 0, st.uclampApplied ? 1 : 0, st.rewindThrottled ? 1 : 0);
                std::fflush(stdout);
                deck.stopActiveGame();
                app.quit();
            });
        });
    }

    return app.exec();
}
