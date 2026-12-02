#include "abs_client.h"
#include "abs_config.h"
#include "duo_icon.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duobooks_app.h"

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
    QGuiApplication::setDesktopFileName(QStringLiteral("duobooks"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();
    app.setApplicationName(QStringLiteral("duobooks"));
    app.setApplicationDisplayName(QStringLiteral("DuoBooks"));
    app.setApplicationVersion(QStringLiteral(DUOBOOKS_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoBooks);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoBooks));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-screen Audiobookshelf client for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption testAudioOpt(
        QStringList{QStringLiteral("t"), QStringLiteral("test-audio")},
        QStringLiteral("Play a local audio file or URL directly in DuoBooks Player mode"),
        QStringLiteral("path_or_url"));
    QCommandLineOption singleScreenOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode (for desktop testing)"));
    QCommandLineOption benchStartupOpt(
        QStringLiteral("bench-startup"),
        QStringLiteral("Print first-paint startup latency & VmRSS and exit"));
    parser.addOption(testAudioOpt);
    parser.addOption(singleScreenOpt);
    parser.addOption(benchStartupOpt);
    parser.process(app);

    const bool benchStartup = parser.isSet(benchStartupOpt);
    auto instanceLock = benchStartup ? nullptr : duoshared::acquireSingleInstanceLock(QStringLiteral("duobooks"));
    if (!benchStartup && !instanceLock)
        return 0;

    const duobooks::AbsConfig cfg = duobooks::AbsConfigStore::load();

    duobooks::AbsClient client;
    client.setConfig(cfg);

    duobooks::LibraryWindow libWin(&client);
    duobooks::PlayerWindow playerWin(&client, &libWin);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duobooks"),
        QStringLiteral("DuoBooks Library"),
        QStringLiteral("DuoBooks Player"),
        true,
        true);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &playerWin, &duobooks::PlayerWindow::onScreensChanged);
    QObject::connect(&libWin, &duobooks::LibraryWindow::playRequested,
                     &playerWin, &duobooks::PlayerWindow::startBookPlayback);
    QObject::connect(&libWin, &duobooks::LibraryWindow::selectedBookChanged,
                     &playerWin, &duobooks::PlayerWindow::onSelectedBookChanged);
    QObject::connect(&playerWin, &duobooks::PlayerWindow::bookProgressUpdated,
                     &libWin, &duobooks::LibraryWindow::onBookProgressUpdated);
    duoshared::wireDualWindowClose(&libWin, &playerWin, [&playerWin]() {
        playerWin.shutdownPlayback();
        duoshared::syncAudioKeepAwakePid(false);
    });
    QObject::connect(&libWin, &duobooks::LibraryWindow::quitRequested,
                     &playerWin, &QWidget::close);

    router.attach(&libWin, &playerWin, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    const QString testTarget = parser.value(testAudioOpt);
    if (benchStartup) {
        duoshared::scheduleBenchStartupExit(app, benchTimer);
    } else if (!testTarget.isEmpty()) {
        QTimer::singleShot(100, &playerWin, [&playerWin, testTarget]() {
            playerWin.startLocalAudioTest(testTarget);
        });
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &libWin, &duobooks::LibraryWindow::autoConnectSavedSession);
    }

    return app.exec();
}
