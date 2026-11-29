#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duomanga_app.h"
#include "kavita_client.h"
#include "kavita_config.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QTimer>

#include <clocale>

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duomanga"));
    QApplication app(argc, argv);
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
    parser.addOption(singleScreenOpt);
    parser.process(app);

    auto instanceLock = duoshared::acquireSingleInstanceLock(QStringLiteral("duomanga"));
    if (!instanceLock)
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

    if (cfg.hasSession()) {
        QTimer::singleShot(100, &deckWin, &duomanga::MangaDeckWindow::autoConnectSavedSession);
    }

    return app.exec();
}
