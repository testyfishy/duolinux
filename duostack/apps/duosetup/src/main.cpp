#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duosetup_app.h"
#include "setup_store.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QStyleFactory>

#include <clocale>

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duosetup"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duosetup"));
    app.setApplicationDisplayName(QStringLiteral("Duo Suite Setup"));
    app.setApplicationVersion(QStringLiteral(DUOSETUP_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoSetup));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("First-time Duo Suite app checklist for Retroid Pocket Duo Lite"));
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption singleOpt(
        QStringLiteral("single-screen"),
        QStringLiteral("Force single-screen windowed mode"));
    parser.addOption(singleOpt);
    parser.process(app);

    auto instanceLock = duoshared::acquireSingleInstanceLock(QStringLiteral("duosetup"));
    if (!instanceLock)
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
    return app.exec();
}
