#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duospot_app.h"
#include "spot_client.h"
#include "spot_config.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duospot"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duospot"));
    app.setApplicationDisplayName(QStringLiteral("DuoSpot"));
    app.setApplicationVersion(QStringLiteral(DUOSPOT_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoSpot));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen Spotify Web API & Connect player for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption singleOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode"));
    parser.addOption(singleOpt);
    parser.process(app);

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
        false);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duospot::SpotDeckWindow::onScreensChanged);
    QObject::connect(&deckWin, &duospot::SpotDeckWindow::quitRequested,
                     &app, &QApplication::quit);
    QObject::connect(&deckWin, &duospot::SpotDeckWindow::windowClosing,
                     &app, &QApplication::quit);
    QObject::connect(&stageWin, &duospot::SpotStageWindow::windowClosing,
                     &app, &QApplication::quit);

    router.attach(&stageWin, &deckWin, parser.isSet(singleOpt));
    router.applyPlacement();

    if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duospot::SpotDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
