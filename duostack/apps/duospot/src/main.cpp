#include "duo_icon.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duospot_app.h"
#include "spot_client.h"
#include "spot_config.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    QElapsedTimer benchTimer;
    benchTimer.start();
    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duospot"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duospot"));
    app.setApplicationDisplayName(QStringLiteral("DuoSpot"));
    app.setApplicationVersion(QStringLiteral(DUOSPOT_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoSpot);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoSpot));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen Spotify Web API & Connect player for Retroid Pocket Duo Lite"));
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
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duospot"));
    if (!benchStartup && !instanceLock)
        return 0;

    const duospot::SpotConfig cfg = duospot::SpotConfigStore::loadConfig();
    duospot::SpotClient client;
    client.setConfig(cfg);

    duospot::SpotStageWindow stageWin(&client);
    duospot::SpotDeckWindow deckWin(&client, &stageWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duospot"),
        QStringLiteral("DuoSpot Library"),
        QStringLiteral("DuoSpot Player"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duospot::SpotDeckWindow::onScreensChanged);
    duoshared::wireDualWindowClose(&stageWin, &deckWin, [&deckWin]() {
        deckWin.stopPlayback();
        duoshared::syncAudioKeepAwakePid(false);
    });
    QObject::connect(&deckWin, &duospot::SpotDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleOpt));
    router.applyPlacement();

    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duospot::SpotDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
