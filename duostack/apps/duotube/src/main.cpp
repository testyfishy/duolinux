#include "duo_icon.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duotube_app.h"
#include "tube_client.h"
#include "tube_config.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    QElapsedTimer benchTimer;
    benchTimer.start();
    duoshared::ScopedFastQtPlatformTheme fastTheme;

    QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
    fmt.setRenderableType(QSurfaceFormat::OpenGLES);
    fmt.setVersion(3, 0);
    fmt.setDepthBufferSize(0);
    fmt.setStencilBufferSize(0);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    fmt.setSwapInterval(0);
    QSurfaceFormat::setDefaultFormat(fmt);

    QGuiApplication::setDesktopFileName(QStringLiteral("duotube"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duotube"));
    app.setApplicationDisplayName(QStringLiteral("DuoTube"));
    app.setApplicationVersion(QStringLiteral(DUOTUBE_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoTube);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoTube));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen YouTube Video and Music player for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption singleOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode"));
    QCommandLineOption benchStartupOpt(
        QStringLiteral("bench-startup"),
        QStringLiteral("Print first-paint startup latency & VmRSS and exit"));
    parser.addOption(singleOpt);
    parser.addOption(benchStartupOpt);
    parser.process(app);

    const bool benchStartup = parser.isSet(benchStartupOpt);
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duotube"));
    if (!benchStartup && !instanceLock)
        return 0;

    const duotube::TubeConfig cfg = duotube::TubeConfigStore::loadConfig();
    duotube::TubeClient client;
    client.setConfig(cfg);

    duotube::TubeStageWindow stageWin(&client);
    duotube::TubeDeckWindow deckWin(&client, &stageWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duotube"),
        QStringLiteral("DuoTube Library"),
        QStringLiteral("DuoTube Player"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duotube::TubeDeckWindow::onScreensChanged);
    duoshared::wireDualWindowClose(&stageWin, &deckWin, [&deckWin]() {
        deckWin.stopPlayback();
        duoshared::syncAudioKeepAwakePid(false);
    });
    QObject::connect(&deckWin, &duotube::TubeDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleOpt));
    router.applyPlacement();

    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else {
        QTimer::singleShot(80, &deckWin, &duotube::TubeDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
