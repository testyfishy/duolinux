#include "config.h"
#include "deck_window.h"
#include "jellyfin_client.h"
#include "screen_router.h"
#include "stage_window.h"
#include "theme.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duofin"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duofin"));
    app.setApplicationDisplayName(QStringLiteral("DuoFin"));
    app.setApplicationVersion(QStringLiteral(DUOFIN_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duofin::createAppIcon());

    // Required by libmpv before mpv_create()
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen native Jellyfin client for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption testVideoOpt(
        QStringList{QStringLiteral("t"), QStringLiteral("test-video")},
        QStringLiteral("Play a local video file or stream URL directly in Stage+Deck mode"),
        QStringLiteral("path_or_url"));
    QCommandLineOption singleScreenOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode (for desktop testing)"));
    parser.addOption(testVideoOpt);
    parser.addOption(singleScreenOpt);
    parser.process(app);

    const duofin::AppConfig cfg = duofin::ConfigStore::load();

    duofin::JellyfinClient client;
    client.setConfig(cfg);

    duofin::StageWindow stage(&client);
    stage.applyTheme(duofin::parseThemeMode(cfg.themeMode));
    duofin::DeckWindow deck(&client, &stage);
    duofin::ScreenRouter router;

    QObject::connect(&router, &duofin::ScreenRouter::screensChanged, &deck, &duofin::DeckWindow::onScreensChanged);
    QObject::connect(&stage, &duofin::StageWindow::windowClosing, &app, &QApplication::quit);
    QObject::connect(&deck, &duofin::DeckWindow::windowClosing, &app, &QApplication::quit);

    router.attach(&stage, &deck, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    const QString testTarget = parser.value(testVideoOpt);
    if (!testTarget.isEmpty()) {
        QTimer::singleShot(100, &deck, [&deck, testTarget]() { deck.startLocalTestPlayback(testTarget); });
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deck, &duofin::DeckWindow::autoConnectSavedSession);
    } else {
        stage.showWelcome();
    }

    return app.exec();
}
