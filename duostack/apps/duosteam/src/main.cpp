#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duosteam_app.h"
#include "steam_auth_depot.h"
#include "steam_library.h"

#include <QApplication>
#include <QColor>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QSurfaceFormat>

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
    parser.setApplicationDescription(QStringLiteral("DuoSteam — Native C++20 Dual-Screen Windows/Steam Launcher & Companion Deck"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen mode"));
    QCommandLineOption benchOpt(QStringLiteral("bench-startup"), QStringLiteral("Print startup latency + RSS and exit"));
    parser.addOption(singleOpt);
    parser.addOption(benchOpt);
    parser.process(app);

    auto singleLock = duoshared::acquireSingleInstanceLock(QStringLiteral("duosteam"));
    if (!singleLock && !parser.isSet(benchOpt)) {
        std::fprintf(stderr, "DuoSteam is already running.\n");
        return 0;
    }

    duosteam::SteamLibrary lib;
    duosteam::SteamAuthDepotManager authDepot(&lib);
    duosteam::SteamStageWindow stage(&lib);
    duosteam::SteamDeckWindow deck(&lib, &authDepot, &stage);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duosteam"),
        QStringLiteral("DuoSteam Stage"),
        QStringLiteral("DuoSteam Deck"),
        true,
        false);
    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deck, &duosteam::SteamDeckWindow::onScreensChanged);
    QObject::connect(&deck, &duosteam::SteamDeckWindow::quitRequested, &app, &QApplication::quit);
    duoshared::wireDualWindowClose(&stage, &deck, [&deck]() { deck.forceExitGame(); });

    router.attach(&stage, &deck, parser.isSet(singleOpt));
    router.applyPlacement();

    if (parser.isSet(benchOpt)) {
        duoshared::scheduleBenchStartupExit(app, bootClock);
    }

    return app.exec();
}
