#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duoretroid_app.h"
#include "retroid_library.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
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
    parser.addOption(singleOpt);
    parser.addOption(benchOpt);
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
    }

    return app.exec();
}
