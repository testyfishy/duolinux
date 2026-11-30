#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duoread_app.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    // Bypass unused KDEPlasmaPlatformTheme6 (~600-925 ms & ~39 MB RAM faster launch;
    // DuoRead uses explicit Fusion style + custom AMOLED/Midnight QSS).
    qputenv("QT_QPA_PLATFORMTHEME", "generic");
    QGuiApplication::setDesktopFileName(QStringLiteral("duoread"));
    QApplication app(argc, argv);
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
    parser.addOption(singleScreenOpt);
    parser.addOption(openEpubOpt);
    parser.process(app);

    auto instanceLock = duoshared::acquireSingleInstanceLock(QStringLiteral("duoread"));
    if (!instanceLock)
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
    if (!epubPath.isEmpty()) {
        QTimer::singleShot(100, &deckWin, [&deckWin, epubPath]() {
            deckWin.openLocalEpubPath(epubPath);
        });
    } else if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duoread::ReadDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
