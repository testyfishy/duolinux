#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duosetup_app.h"
#include "setup_store.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleFactory>

#include <clocale>

int main(int argc, char *argv[]) {
    QElapsedTimer benchTimer;
    benchTimer.start();
    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duosetup"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duosetup"));
    app.setApplicationDisplayName(QStringLiteral("Duo Suite Setup"));
    app.setApplicationVersion(QStringLiteral(DUOSETUP_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoSetup);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoSetup));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("First-time Duo Suite app checklist for Retroid Pocket Duo Lite"));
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
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duosetup"));
    if (!benchStartup && !instanceLock)
        return 0;

    duosetup::SetupStageWindow stageWin;
    duosetup::SetupDeckWindow deckWin(&stageWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duosetup"),
        QStringLiteral("DuoSetup Overview"),
        QStringLiteral("DuoSetup Checklist"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deckWin, &duosetup::SetupDeckWindow::onScreensChanged);
    duoshared::wireDualWindowClose(&stageWin, &deckWin);
    QObject::connect(&deckWin, &duosetup::SetupDeckWindow::quitRequested,
                     &deckWin, &QWidget::close);

    router.attach(&stageWin, &deckWin, parser.isSet(singleOpt));
    router.applyPlacement();
    if (benchStartup)
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    return app.exec();
}
