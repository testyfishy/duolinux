#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duosetup_app.h"
#include "setup_store.h"

#include <QApplication>
#include <QCheckBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QGuiApplication>
#include <QPushButton>
#include <QStyleFactory>
#include <QThread>

#include <clocale>
#include <cstdio>

namespace duosetup {

namespace {

void pumpEvents(int ms = 200) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(10);
    }
}

bool desktopHasLine(const QString &path, const QString &needle) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    return QString::fromUtf8(f.readAll()).contains(needle);
}

} // namespace

class DuoSetupSelfTest {
public:
    static int run(const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSETUP_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        qputenv("DUOSETUP_SKIP_SYCOCA", "1");

        SetupStageWindow stage;
        SetupDeckWindow deck(&stage);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duosetup"),
            QStringLiteral("DuoSetup Overview"),
            QStringLiteral("DuoSetup Checklist"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &SetupDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        pumpEvents(300);

        // 1. Default state: ALL 6 Duo apps must be checked ON
        if (deck.m_checks.size() != 6)
            return fail(QStringLiteral("Expected 6 apps in catalog, got %1").arg(deck.m_checks.size()));
        for (auto it = deck.m_checks.constBegin(); it != deck.m_checks.constEnd(); ++it) {
            if (!it.value()->isChecked())
                return fail(QStringLiteral("App %1 not checked ON by default").arg(it.key()));
        }

        // 2. Toggle duotube & duospot OFF, click Apply & Save
        deck.m_checks.value(QStringLiteral("duotube"))->setChecked(false);
        deck.m_checks.value(QStringLiteral("duospot"))->setChecked(false);
        deck.m_applyBtn->click();
        pumpEvents(150);

        const QMap<QString, bool> reloaded = SetupStore::loadEnabledMap();
        if (reloaded.value(QStringLiteral("duotube"), true) || reloaded.value(QStringLiteral("duospot"), true))
            return fail(QStringLiteral("Saved enabled.json did not persist disabled apps"));
        if (!reloaded.value(QStringLiteral("duofin"), false) || !reloaded.value(QStringLiteral("duoread"), false))
            return fail(QStringLiteral("Saved enabled.json did not keep enabled apps"));

        if (!desktopHasLine(SetupStore::desktopFilePath(QStringLiteral("duotube")), QStringLiteral("Hidden=true")) ||
            !desktopHasLine(SetupStore::desktopFilePath(QStringLiteral("duospot")), QStringLiteral("Hidden=true")) ||
            !desktopHasLine(SetupStore::desktopFilePath(QStringLiteral("duofin")), QStringLiteral("Hidden=false")) ||
            !desktopHasLine(SetupStore::desktopFilePath(QStringLiteral("duoread")), QStringLiteral("Hidden=false"))) {
            return fail(QStringLiteral(".desktop Hidden=true/false entries did not match selection"));
        }
        std::printf("PASS: DuoSetup default-all-ON, toggle subset OFF, and .desktop Hidden=true/false verified\n");

        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duosetup_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosetup_deck.png"));
        }

        // 3. Re-enable all and apply
        deck.m_enableAllBtn->click();
        deck.m_applyBtn->click();
        pumpEvents(120);
        if (!desktopHasLine(SetupStore::desktopFilePath(QStringLiteral("duotube")), QStringLiteral("Hidden=false")) ||
            !desktopHasLine(SetupStore::desktopFilePath(QStringLiteral("duospot")), QStringLiteral("Hidden=false"))) {
            return fail(QStringLiteral("Enable All did not restore Hidden=false"));
        }

        std::printf("PASS: DuoSetup Enable All restored all 6 apps cleanly\n");
        return 0;
    }
};

} // namespace duosetup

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
    QCommandLineOption shotDirOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    parser.addOption(shotDirOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duosetup::DuoSetupSelfTest::run(parser.value(shotDirOpt), parser.isSet(singleOpt));
}
