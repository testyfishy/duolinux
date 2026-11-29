#include "abs_client.h"
#include "abs_config.h"
#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duobooks_app.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duobooks"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duobooks"));
    app.setApplicationDisplayName(QStringLiteral("DuoBooks"));
    app.setApplicationVersion(QStringLiteral(DUOBOOKS_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(
        QColor(245, 158, 11), QColor(180, 83, 9), QStringLiteral("audiobooks")));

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
    parser.addOption(testAudioOpt);
    parser.addOption(singleScreenOpt);
    parser.process(app);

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
        false);

    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &playerWin, &duobooks::PlayerWindow::onScreensChanged);
    QObject::connect(&libWin, &duobooks::LibraryWindow::playRequested,
                     &playerWin, &duobooks::PlayerWindow::startBookPlayback);
    QObject::connect(&libWin, &duobooks::LibraryWindow::selectedBookChanged,
                     &playerWin, &duobooks::PlayerWindow::onSelectedBookChanged);
    QObject::connect(&libWin, &duobooks::LibraryWindow::quitRequested,
                     &app, &QApplication::quit);
    QObject::connect(&playerWin, &duobooks::PlayerWindow::bookProgressUpdated,
                     &libWin, &duobooks::LibraryWindow::onBookProgressUpdated);
    QObject::connect(&playerWin, &duobooks::PlayerWindow::windowClosing,
                     &app, &QApplication::quit);

    router.attach(&libWin, &playerWin, parser.isSet(singleScreenOpt));
    router.applyPlacement();

    const QString testTarget = parser.value(testAudioOpt);
    if (!testTarget.isEmpty()) {
        QTimer::singleShot(100, &playerWin, [&playerWin, testTarget]() {
            playerWin.startLocalAudioTest(testTarget);
        });
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &libWin, &duobooks::LibraryWindow::autoConnectSavedSession);
    }

    return app.exec();
}
