#include "duo_icon.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duoretroid_app.h"
#include "retroid_library.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSocketNotifier>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>

#include <csignal>
#include <cstdio>
#if defined(__linux__)
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

#if defined(__linux__)
int g_sigPipe[2] = {-1, -1};

void posixShutdownSignalHandler(int) {
    if (g_sigPipe[0] >= 0) {
        const char b = 1;
        const ssize_t ignored = ::write(g_sigPipe[0], &b, 1);
        (void)ignored;
    }
}
#endif

bool isSm6125SoC() {
    const QByteArray envBoard = qgetenv("DUO_BOARD").trimmed().toLower();
    if (!envBoard.isEmpty())
        return envBoard == "duo-lite";

    QFile f(QStringLiteral("/proc/device-tree/compatible"));
    if (!f.open(QIODevice::ReadOnly))
        return true; // Conservative Duo Lite default when DT is unavailable
    const QByteArray compat = f.readAll().toLower();
    return compat.contains("sm6125") || compat.contains("qcs6125") || compat.contains("duolite");
}

void applyGraphicsEnvDefaults() {
    auto setIfUnset = [](const char *key, const QByteArray &val) {
        if (qEnvironmentVariableIsEmpty(key))
            qputenv(key, val);
    };
    const bool sm6125 = isSm6125SoC();
    setIfUnset("mesa_glthread", QByteArrayLiteral("true"));
    setIfUnset("MESA_GLTHREAD", QByteArrayLiteral("true"));
    setIfUnset("MESA_VK_ENABLE_SUBMIT_THREAD", QByteArrayLiteral("true"));
    if (sm6125)
        setIfUnset("TU_DEBUG", QByteArrayLiteral("noconform"));
    setIfUnset("MESA_SHADER_CACHE_MAX_SIZE", QByteArrayLiteral("2G"));

    const QString cacheBase = !qEnvironmentVariableIsEmpty("XDG_CACHE_HOME")
                                  ? qEnvironmentVariable("XDG_CACHE_HOME")
                                  : (QDir::homePath() + QStringLiteral("/.cache"));
    const QString shaderDir = cacheBase + QStringLiteral("/duostack/duoretroid/mesa_shaders");
    QDir().mkpath(shaderDir);
    setIfUnset("MESA_SHADER_CACHE_DIR", shaderDir.toUtf8());

    if (sm6125) {
        const QString turnipIcd = QStringLiteral("/usr/share/vulkan/icd.d/10_freedreno_a610.json");
        if (QFileInfo::exists(turnipIcd))
            setIfUnset("VK_ICD_FILENAMES", turnipIcd.toUtf8());
    } else {
        const QString envIcd = qEnvironmentVariable("DUO_VK_ICD").trimmed();
        const QString sysIcd = QStringLiteral("/usr/share/vulkan/icd.d/freedreno_icd.aarch64.json");
        if (!envIcd.isEmpty() && QFileInfo::exists(envIcd))
            setIfUnset("VK_ICD_FILENAMES", envIcd.toUtf8());
        else if (QFileInfo::exists(sysIcd))
            setIfUnset("VK_ICD_FILENAMES", sysIcd.toUtf8());
    }
}

} // namespace

int main(int argc, char *argv[]) {
    QElapsedTimer bootClock;
    bootClock.start();

    // Inject board-aware Freedreno GLES + Turnip Vulkan defaults BEFORE QApplication/EGL init
    applyGraphicsEnvDefaults();

    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setAlphaBufferSize(0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setSwapInterval(1);
    glFmt.setDepthBufferSize(0);
    glFmt.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(glFmt);

    duoshared::ScopedFastQtPlatformTheme fastTheme;
    QGuiApplication::setDesktopFileName(QStringLiteral("duoretroid"));
    QApplication app(argc, argv);
    fastTheme.restoreAfterQAppInit();

#if defined(__linux__)
    QSocketNotifier *sigNotifier = nullptr;
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_sigPipe) == 0) {
        std::signal(SIGINT, posixShutdownSignalHandler);
        std::signal(SIGTERM, posixShutdownSignalHandler);
        sigNotifier = new QSocketNotifier(g_sigPipe[1], QSocketNotifier::Read, &app);
        QObject::connect(sigNotifier, &QSocketNotifier::activated, &app, [&app](QSocketDescriptor) {
            char drain[16];
            const ssize_t ignored = ::read(g_sigPipe[1], drain, sizeof(drain));
            (void)ignored;
            app.quit();
        });
    }
#endif

    app.setApplicationName(QStringLiteral("duoretroid"));
    app.setApplicationDisplayName(QStringLiteral("DuoRetroid"));
    app.setApplicationVersion(QStringLiteral(DUORETROID_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoRetroid);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoRetroid));

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("DuoRetroid — Dual-Screen Retro Gaming Frontend"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen mode"));
    QCommandLineOption benchOpt(QStringLiteral("bench-startup"), QStringLiteral("Print startup latency and exit"));
    QCommandLineOption benchCoreOpt(QStringLiteral("bench-core"), QStringLiteral("Live-benchmark a libretro core .so"), QStringLiteral("corePath"));
    QCommandLineOption benchRomOpt(QStringLiteral("bench-rom"), QStringLiteral("ROM path for --bench-core"), QStringLiteral("romPath"));
    QCommandLineOption benchSysOpt(QStringLiteral("bench-sys"), QStringLiteral("System ID for --bench-core (e.g. gba, snes, nds)"), QStringLiteral("sysId"), QStringLiteral("gba"));
    QCommandLineOption benchMsOpt(QStringLiteral("bench-ms"), QStringLiteral("Duration in ms for --bench-core"), QStringLiteral("ms"), QStringLiteral("3500"));
    parser.addOption(singleOpt);
    parser.addOption(benchOpt);
    parser.addOption(benchCoreOpt);
    parser.addOption(benchRomOpt);
    parser.addOption(benchSysOpt);
    parser.addOption(benchMsOpt);
    parser.process(app);

    duoretroid::RetroidLibrary lib;
    duoretroid::RetroidStageWindow stage(&lib);
    duoretroid::RetroidDeckWindow deck(&lib, &stage);

    duoshared::DuoScreenRouter router(
        QStringLiteral("duoretroid"),
        QStringLiteral("DuoRetroid Stage"),
        QStringLiteral("DuoRetroid Deck"),
        true,
        false);
    QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                     &deck, &duoretroid::RetroidDeckWindow::onScreensChanged);
    QObject::connect(&deck, &duoretroid::RetroidDeckWindow::quitRequested, &app, &QApplication::quit);
    QObject::connect(&stage, &duoretroid::RetroidStageWindow::windowClosing, &app, &QApplication::quit);
    QObject::connect(&deck, &duoretroid::RetroidDeckWindow::windowClosing, &app, &QApplication::quit);

    router.attach(&stage, &deck, parser.isSet(singleOpt));
    router.applyPlacement();

    if (parser.isSet(benchOpt)) {
        QTimer::singleShot(0, &app, [&]() {
            std::printf("BENCH_STARTUP_MS=%lld\n", static_cast<long long>(bootClock.elapsed()));
            std::fflush(stdout);
            app.quit();
        });
    } else if (parser.isSet(benchCoreOpt) && parser.isSet(benchRomOpt)) {
        const QString corePath = parser.value(benchCoreOpt);
        const QString romPath = parser.value(benchRomOpt);
        const QString sysId = parser.value(benchSysOpt);
        const int durMs = std::max(1000, parser.value(benchMsOpt).toInt());

        QTimer::singleShot(150, &app, [&deck, &stage, &app, corePath, romPath, sysId, durMs]() {
            duoretroid::RomEntry rom;
            rom.id = QStringLiteral("bench_") + sysId;
            rom.systemId = sysId;
            rom.fileName = QFileInfo(romPath).fileName();
            rom.title = QFileInfo(romPath).completeBaseName();
            rom.filePath = romPath;
            rom.fileSizeBytes = QFileInfo(romPath).size();

            deck.launchRom(rom, corePath);
            QTimer::singleShot(durMs, &app, [&deck, &stage, &app, corePath]() {
                const auto st = deck.liveHostStats();
                const double glMs = (stage.gameCanvas() ? stage.gameCanvas()->lastPaintMs() : 0.0);
                std::printf("LIVE_BENCH core=%s fps=%.2f avg_run_ms=%.3f p95_run_ms=%.3f p99_run_ms=%.3f "
                            "gl_paint_ms=%.3f frames=%llu a73=%d uclamp=%d rewind_throttled=%d\n",
                            qPrintable(QFileInfo(corePath).baseName()),
                            st.fps, st.avgRunMs, st.p95RunMs, st.p99RunMs, glMs,
                            static_cast<unsigned long long>(st.frames),
                            st.pinnedA73 ? 1 : 0, st.uclampApplied ? 1 : 0, st.rewindThrottled ? 1 : 0);
                std::fflush(stdout);
                deck.stopActiveGame();
                app.quit();
            });
        });
    }

    return app.exec();
}
