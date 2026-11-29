#include "config.h"
#include "deck_window.h"
#include "jellyfin_client.h"
#include "screen_router.h"
#include "stage_window.h"
#include "theme.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QGuiApplication>
#include <QLockFile>
#include <QStandardPaths>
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

    const QString testTarget = parser.value(testVideoOpt);

    // Prevent stacked duplicate DuoFin instances so Start/Select Window Close always closes the whole app.
    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty())
        runtimeDir = QDir::tempPath();
    QLockFile instanceLock(runtimeDir + QStringLiteral("/duofin.lock"));
    instanceLock.setStaleLockTime(0);
    if (testTarget.isEmpty() && !instanceLock.tryLock(50)) {
        qWarning("duofin: another instance is already running");
        return 0;
    }

    const duofin::AppConfig cfg = duofin::ConfigStore::load();

    duofin::JellyfinClient client;
    client.setConfig(cfg);

    duofin::StageWindow stage(&client);
    stage.applyTheme(duofin::parseThemeMode(cfg.themeMode));
    duofin::DeckWindow deck(&client, &stage);
    duofin::ScreenRouter router;

    QObject::connect(&router, &duofin::ScreenRouter::screensChanged, &deck, &duofin::DeckWindow::onScreensChanged);
    bool shuttingDown = false;
    auto quitBoth = [&]() {
        if (shuttingDown)
            return;
        shuttingDown = true;
        stage.hide();
        deck.hide();
        deck.close();
        stage.close();
        QApplication::quit();
    };
    QObject::connect(&stage, &duofin::StageWindow::windowClosing, &app, quitBoth);
    QObject::connect(&deck, &duofin::DeckWindow::windowClosing, &app, quitBoth);

    router.attach(&stage, &deck, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    if (!testTarget.isEmpty()) {
        QTimer::singleShot(100, &deck, [&deck, testTarget]() { deck.startLocalTestPlayback(testTarget); });
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deck, &duofin::DeckWindow::autoConnectSavedSession);
    } else {
        stage.showWelcome();
    }

    return app.exec();
}
