#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duomanga_app.h"
#include "kavita_client.h"
#include "kavita_config.h"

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
    QGuiApplication::setDesktopFileName(QStringLiteral("duomanga"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duomanga"));
    app.setApplicationDisplayName(QStringLiteral("DuoManga"));
    app.setApplicationVersion(QStringLiteral(DUOMANGA_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoManga));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen Kavita manga & comic reader for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption singleScreenOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode (for desktop testing)"));
    QCommandLineOption benchStartupOpt(
        QStringLiteral("bench-startup"),
        QStringLiteral("Print first-paint startup latency & VmRSS and exit"));
    parser.addOption(singleScreenOpt);
    parser.addOption(benchStartupOpt);
    parser.process(app);

    const bool benchStartup = parser.isSet(benchStartupOpt);
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duomanga"));
    if (!benchStartup && !instanceLock)
        return 0;

    const duomanga::KavitaConfig cfg = duomanga::KavitaConfigStore::load();

    duomanga::KavitaClient client;
    client.setConfig(cfg);

    duomanga::MangaStageWindow stageWin(&client);
    duomanga::MangaDeckWindow deckWin(&client, &stageWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duomanga"),
        QStringLiteral("DuoManga Reader"),
        QStringLiteral("DuoManga Deck"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duomanga::MangaDeckWindow::onScreensChanged);
    duoshared::wireDualWindowClose(&stageWin, &deckWin, [&stageWin]() {
        stageWin.flushReadingProgress();
    });
    QObject::connect(&deckWin, &duomanga::MangaDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duomanga::MangaDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
