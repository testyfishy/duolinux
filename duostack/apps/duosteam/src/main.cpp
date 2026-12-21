#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duosteam_app.h"
#include "steam_auth_depot.h"
#include "steam_library.h"

#include <QApplication>
#include <QColor>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QSurfaceFormat>

#include <cstdio>

int main(int argc, char *argv[]) {
    QElapsedTimer bootClock;
    bootClock.start();

    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setSwapInterval(1);
    glFmt.setDepthBufferSize(0);
    glFmt.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(glFmt);

    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duosteam"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();

    app.setApplicationName(QStringLiteral("duosteam"));
    app.setApplicationDisplayName(QStringLiteral("DuoSteam"));
    app.setApplicationVersion(QStringLiteral(DUOSTEAM_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, QColor(QStringLiteral("#2563EB")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(
        QColor(QStringLiteral("#1B2838")),
        QColor(QStringLiteral("#66C0F4")),
        QStringLiteral("gamepad")));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("DuoSteam — Dual-Screen PC & Steam Launcher"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen mode"));
    QCommandLineOption benchOpt(QStringLiteral("bench-startup"), QStringLiteral("Print startup latency + RSS and exit"));
    QCommandLineOption dlAppOpt(QStringLiteral("download-app"), QStringLiteral("Headlessly download/install a Steam AppID using session.vault and exit"), QStringLiteral("appid"));
    parser.addOption(singleOpt);
    parser.addOption(benchOpt);
    parser.addOption(dlAppOpt);
    parser.process(app);

    if (parser.isSet(dlAppOpt)) {
        bool okId = false;
        const quint32 appId = parser.value(dlAppOpt).toUInt(&okId);
        if (!okId || appId == 0) {
            std::fprintf(stderr, "Invalid --download-app AppID.\n");
            return 2;
        }
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        duosteam::SteamLibrary lib;
        duosteam::SteamAuthDepotManager authDepot(&lib);
        if (!authDepot.isSignedIn()) {
            std::fprintf(stderr, "DuoSteam is not signed in (session.vault unavailable).\n");
            return 3;
        }
        const duosteam::SteamGameEntry *entry = lib.findByAppId(appId);
        const QString title = entry ? entry->title : QStringLiteral("Steam App %1").arg(appId);
        const QString customDir = qEnvironmentVariable("DUOSTEAM_DOWNLOAD_DIR").trimmed();
        std::printf("Starting download: appId=%u title=\"%s\"\n", appId, qPrintable(title));
        int lastPctPrinted = -1;
        QString lastStatus;
        QObject::connect(&authDepot, &duosteam::SteamAuthDepotManager::queueChanged, &app, [&]() {
            for (const auto &it : authDepot.queue()) {
                if (it.appId == appId) {
                    const int p = static_cast<int>(it.progressPct);
                    if (it.status != lastStatus || (p != lastPctPrinted && (p % 2 == 0 || p == 100))) {
                        lastStatus = it.status;
                        lastPctPrinted = p;
                        std::printf("DOWNLOAD_PROGRESS app=%u status=%s pct=%.1f%% speed=%.2fMB/s bytes=%lld/%lld\n",
                                    appId, qPrintable(it.status), it.progressPct, it.speedMBps,
                                    static_cast<long long>(it.downloadedBytes),
                                    static_cast<long long>(it.totalBytes));
                    }
                    break;
                }
            }
        });
        QObject::connect(&authDepot, &duosteam::SteamAuthDepotManager::downloadCompleted, &app,
                         [&](quint32 doneApp, const QString &dir, const QString &exePath) {
                             if (doneApp == appId) {
                                 std::printf("DOWNLOAD_COMPLETED app=%u dir=%s exe=%s\n",
                                             doneApp, qPrintable(dir), qPrintable(exePath));
                                 app.exit(0);
                             }
                         });
        QObject::connect(&authDepot, &duosteam::SteamAuthDepotManager::downloadFailed, &app,
                         [&](quint32 failApp, const QString &err) {
                             if (failApp == appId) {
                                 std::fprintf(stderr, "DOWNLOAD_FAILED app=%u err=%s\n", failApp, qPrintable(err));
                                 app.exit(1);
                             }
                         });
        const QString jobId = authDepot.enqueueDownload(appId, title, customDir);
        if (jobId.isEmpty()) {
            std::fprintf(stderr, "Failed to enqueue download for appId=%u\n", appId);
            return 4;
        }
        // If an earlier interrupted job for this appId was restored as paused, resume it automatically.
        for (const auto &it : authDepot.queue()) {
            if (it.jobId == jobId && it.status == QLatin1String("paused")) {
                authDepot.resumeDownload(jobId);
                break;
            }
        }
        return app.exec();
    }

    auto singleLock = duoshared::acquireSingleInstanceLock(QStringLiteral("duosteam"));
    if (!singleLock && !parser.isSet(benchOpt)) {
        std::fprintf(stderr, "DuoSteam is already running.\n");
        return 0;
    }

    duosteam::SteamLibrary lib;
    duosteam::SteamAuthDepotManager authDepot(&lib);
    duosteam::SteamStageWindow stage(&lib);
    duosteam::SteamDeckWindow deck(&lib, &authDepot, &stage);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duosteam"),
        QStringLiteral("DuoSteam Stage"),
        QStringLiteral("DuoSteam Deck"),
        true,
        false);
    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deck, &duosteam::SteamDeckWindow::onScreensChanged);
    QObject::connect(&deck, &duosteam::SteamDeckWindow::quitRequested, &app, &QApplication::quit);
    duoshared::wireDualWindowClose(&stage, &deck, [&deck]() { deck.forceExitGame(); });

    router.attach(&stage, &deck, parser.isSet(singleOpt));
    router.applyPlacement();

    if (parser.isSet(benchOpt)) {
        duoshared::scheduleBenchStartupExit(app, bootClock);
    }

    return app.exec();
}
