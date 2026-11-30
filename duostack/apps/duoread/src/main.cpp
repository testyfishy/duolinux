#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duoread_app.h"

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
    QGuiApplication::setDesktopFileName(QStringLiteral("duoread"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duoread"));
    app.setApplicationDisplayName(QStringLiteral("DuoRead"));
    app.setApplicationVersion(QStringLiteral(DUOREAD_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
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
    parser.addOption(singleScreenOpt);
    parser.addOption(openEpubOpt);
    parser.addOption(benchStartupOpt);
    parser.process(app);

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
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duoread::ReadDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
