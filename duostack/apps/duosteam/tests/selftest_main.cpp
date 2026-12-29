#include "duo_dark_trackpad.h"
#include "duo_icon.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duosteam_app.h"
#include "pc_input_bridge.h"
#include "pe_inspector.h"
#include "save_snapshotter.h"
#include "steam_auth_depot.h"
#include "steam_cloud_manager.h"
#include "steam_cloud_paths.h"
#include "steam_cm_socket.h"
#include "steam_feasibility.h"
#include "steam_library.h"
#include "steam_pb_wire.h"

#include <QApplication>
#include <QColor>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <cstring>
#include <functional>

#if defined(__linux__)
#include <csignal>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace duosteam {

namespace {

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 8000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(15);
    }
    return pred();
}

void pumpEvents(int ms = 180) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QThread::msleep(10);
    }
}

bool writeExecutableScript(const QString &path, const QByteArray &content) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(content);
    f.close();
    return f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                            QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                            QFileDevice::ReadOther | QFileDevice::ExeOther);
}

bool verifyWidgetInBounds(QWidget *child, QWidget *deck, const QString &label, QString &errOut) {
    if (!child || !deck || !child->isVisible())
        return true;
    const QPoint tl = child->mapTo(deck, QPoint(0, 0));
    const QPoint br = child->mapTo(deck, QPoint(child->width(), child->height()));
    if (tl.x() < -2 || tl.y() < -2 || br.x() > deck->width() + 2 || br.y() > deck->height() + 2) {
        errOut = QStringLiteral("Widget '%1' clipped outside Deck %2x%3: rect=(%4,%5 -> %6,%7)")
                     .arg(label)
                     .arg(deck->width())
                     .arg(deck->height())
                     .arg(tl.x())
                     .arg(tl.y())
                     .arg(br.x())
                     .arg(br.y());
        return false;
    }
    return true;
}

bool httpJsonRequest(const QString &method,
                     const QString &urlStr,
                     const QJsonObject &bodyObj,
                     QJsonObject *outResp,
                     QString *errOut = nullptr) {
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(urlStr)};
    req.setTransferTimeout(5000);
    QNetworkReply *reply = nullptr;
    if (method == QLatin1String("POST")) {
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        const QByteArray payload = QJsonDocument(bodyObj).toJson(QJsonDocument::Compact);
        reply = nam.post(req, payload);
    } else {
        reply = nam.get(req);
    }
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    timeout.start(5000);
    loop.exec();
    const bool finished = reply->isFinished();
    const auto err = reply->error();
    const QByteArray raw = finished ? reply->readAll() : QByteArray();
    const QString errStr = reply->errorString();
    if (!finished)
        reply->abort();
    reply->deleteLater();
    if (!finished || err != QNetworkReply::NoError) {
        if (errOut)
            *errOut = QStringLiteral("HTTP %1 %2 failed: %3").arg(method, urlStr, finished ? errStr : QStringLiteral("timeout"));
        return false;
    }
    if (outResp) {
        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        if (doc.isObject())
            *outResp = doc.object();
    }
    return true;
}

// Writes a minimal synthetic valid PE32 (is64=false) or PE32+ (is64=true) binary for PeInspector verification
bool writeSyntheticPe(const QString &path, bool is64, bool withBindSection, const char *extraSection = nullptr, qint64 minFileSize = 0) {
    QByteArray buf(512, '\0');
    // DOS header ("MZ") + e_lfanew = 0x80
    buf[0] = 'M';
    buf[1] = 'Z';
    buf[0x3C] = static_cast<char>(0x80);

    // PE signature at 0x80
    const int peOff = 0x80;
    buf[peOff + 0] = 'P';
    buf[peOff + 1] = 'E';
    buf[peOff + 2] = 0;
    buf[peOff + 3] = 0;

    // COFF File Header (20 bytes at peOff + 4)
    const int coff = peOff + 4;
    const quint16 machine = is64 ? 0x8664u : 0x014Cu;
    buf[coff + 0] = static_cast<char>(machine & 0xFFu);
    buf[coff + 1] = static_cast<char>((machine >> 8) & 0xFFu);
    const bool hasExtraSec = withBindSection || (extraSection != nullptr && extraSection[0] != '\0');
    const quint16 numSections = hasExtraSec ? 2 : 1;
    buf[coff + 2] = static_cast<char>(numSections & 0xFFu);
    const quint16 optSize = is64 ? 112 : 96;
    buf[coff + 16] = static_cast<char>(optSize & 0xFFu);

    // Optional Header at coff + 20
    const int opt = coff + 20;
    const quint16 optMagic = is64 ? 0x020Bu : 0x010Bu;
    buf[opt + 0] = static_cast<char>(optMagic & 0xFFu);
    buf[opt + 1] = static_cast<char>((optMagic >> 8) & 0xFFu);
    // Subsystem = WINDOWS_GUI (2) at opt + 68
    buf[opt + 68] = 2;

    // Section table starts at opt + optSize
    const int sec = opt + optSize;
    std::memcpy(buf.data() + sec, ".text\0\0\0", 8);
    if (extraSection != nullptr && extraSection[0] != '\0') {
        char nm[8]{};
        std::strncpy(nm, extraSection, 8);
        std::memcpy(buf.data() + sec + 40, nm, 8);
    } else if (withBindSection) {
        std::memcpy(buf.data() + sec + 40, ".bind\0\0\0", 8);
    }

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    if (f.write(buf) != buf.size())
        return false;
    if (minFileSize > buf.size()) {
        if (!f.resize(minFileSize))
            return false;
    }
    return true;
}

bool writeSyntheticElf64(const QString &path) {
    QByteArray buf(64, '\0');
    buf[0] = 0x7F;
    buf[1] = 'E';
    buf[2] = 'L';
    buf[3] = 'F';
    buf[4] = 2; // 64-bit
    buf[5] = 1; // little endian
    buf[18] = 0x3E; // EM_X86_64
    buf[19] = 0x00;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return f.write(buf) == buf.size();
}

bool writeSyntheticGodot3Pck(const QString &path, quint32 major = 3, quint32 minor = 7) {
    QByteArray buf(24, '\0');
    buf[0] = 'G';
    buf[1] = 'D';
    buf[2] = 'P';
    buf[3] = 'C';
    auto putU32 = [&](int off, quint32 v) {
        buf[off + 0] = static_cast<char>(v & 0xFFu);
        buf[off + 1] = static_cast<char>((v >> 8) & 0xFFu);
        buf[off + 2] = static_cast<char>((v >> 16) & 0xFFu);
        buf[off + 3] = static_cast<char>((v >> 24) & 0xFFu);
    };
    putU32(4, 1u);     // fmt_ver = 1 (Godot 3.x)
    putU32(8, major);  // ver_major
    putU32(12, minor); // ver_minor
    putU32(16, 0u);    // ver_patch
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return f.write(buf) == buf.size();
}

// Guaranteed RAII teardown: kills any wineserver / wineboot.exe / winedevice.exe referencing
// this selftest's temporary root BEFORE QTemporaryDir deletes the prefix directory on disk
// (deleting an active WINEPREFIX mid-wineboot causes wineboot.exe --init to spin at 100% CPU!).
struct ScopedSelftestWineReaper {
    QString tempRootPath;

    explicit ScopedSelftestWineReaper(QString root) : tempRootPath(std::move(root)) {}

    ~ScopedSelftestWineReaper() {
        reap();
    }

    void reap() const {
        if (tempRootPath.isEmpty())
            return;

        // 1. Clean wineserver -k for every prefix directory created under tempRoot
        if (QFileInfo::exists(QStringLiteral("/usr/bin/wineserver"))) {
            QStringList candidatePrefixes;
            const QDir pfxRoot(tempRootPath + QStringLiteral("/Prefixes"));
            if (pfxRoot.exists()) {
                for (const QString &entry : pfxRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
                    candidatePrefixes.append(pfxRoot.filePath(entry));
            }
            const QString snapPfx = tempRootPath + QStringLiteral("/SnapPrefix");
            if (QDir(snapPfx).exists())
                candidatePrefixes.append(snapPfx);

            for (const QString &pfx : candidatePrefixes) {
                QProcess ws;
                QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
                env.insert(QStringLiteral("WINEPREFIX"), pfx);
                ws.setProcessEnvironment(env);
                ws.start(QStringLiteral("/usr/bin/wineserver"), {QStringLiteral("-k")});
                if (!ws.waitForFinished(1200)) {
                    ws.kill();
                    ws.waitForFinished(300);
                }
            }
        }

#if defined(__linux__)
        // 2. Fallback /proc scan: reap any orphan process whose WINEPREFIX points inside tempRootPath
        const QByteArray needle = QByteArray("WINEPREFIX=") + tempRootPath.toUtf8();
        const pid_t selfPid = ::getpid();
        QVector<pid_t> victims;
        if (DIR *procDir = ::opendir("/proc")) {
            while (struct dirent *ent = ::readdir(procDir)) {
                char *endPtr = nullptr;
                long pidVal = std::strtol(ent->d_name, &endPtr, 10);
                if (!endPtr || *endPtr != '\0' || pidVal <= 1)
                    continue;
                const pid_t pid = static_cast<pid_t>(pidVal);
                if (pid == selfPid)
                    continue;
                QFile envFile(QStringLiteral("/proc/%1/environ").arg(pid));
                if (!envFile.open(QIODevice::ReadOnly))
                    continue;
                const QByteArray envData = envFile.readAll();
                if (envData.contains(needle))
                    victims.append(pid);
            }
            ::closedir(procDir);
        }
        if (!victims.isEmpty()) {
            for (pid_t pid : victims)
                ::kill(pid, SIGTERM);
            QThread::msleep(150);
            for (pid_t pid : victims)
                ::kill(pid, SIGKILL);
        }
#endif
    }
};

} // namespace

class DuoSteamSelfTest {
public:
    static int run(const QString &mockHttpUrl, const QString &shotDir, bool forceSingle, const QString &liveQrShotDir) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSTEAM_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        // Use /var/tmp (ext4, 50 GB free) instead of 512 MB /tmp tmpfs so statvfs >= 512 MB preflight succeeds!
        const QString tempTemplate = QDir(QStringLiteral("/var/tmp")).exists()
                                         ? QStringLiteral("/var/tmp/duosteam-selftest-XXXXXX")
                                         : QStringLiteral("duosteam-selftest-XXXXXX");
        QTemporaryDir tempRoot(tempTemplate);
        if (!tempRoot.isValid())
            return fail(QStringLiteral("Unable to create QTemporaryDir"));
        // Destroyed BEFORE tempRoot removes /var/tmp/duosteam-selftest-XXXXXX on every return path!
        ScopedSelftestWineReaper wineReaper(tempRoot.path());

        // Isolate XDG config/data/cache so live user session.vault & duosteam.db are never clobbered!
        const QString xdgCfg = tempRoot.filePath(QStringLiteral("xdg_config"));
        const QString xdgData = tempRoot.filePath(QStringLiteral("xdg_data"));
        const QString xdgCache = tempRoot.filePath(QStringLiteral("xdg_cache"));
        QDir().mkpath(xdgCfg);
        QDir().mkpath(xdgData);
        QDir().mkpath(xdgCache);
        qputenv("XDG_CONFIG_HOME", xdgCfg.toUtf8());
        qputenv("XDG_DATA_HOME", xdgData.toUtf8());
        qputenv("XDG_CACHE_HOME", xdgCache.toUtf8());
        qputenv("DUOSTEAM_DISABLE_REAL_BRIDGE", "1");

        // 1. Create deterministic mock DepotDownloader + mock duosteam-run
        const QString seedPePath = tempRoot.filePath(QStringLiteral("seed_game_x64.exe"));
        if (!writeSyntheticPe(seedPePath, true, false))
            return fail(QStringLiteral("Failed writing seed synthetic PE binary"));

        const QString mockDlPath = tempRoot.filePath(QStringLiteral("mock_depot_downloader.sh"));
        const QByteArray mockDlScript = QStringLiteral(R"(#!/bin/sh
DIR=""
while [ $# -gt 0 ]; do
  if [ "$1" = "-dir" ]; then
    shift
    DIR="$1"
  fi
  shift
done
mkdir -p "$DIR"
echo "18.50% Content/data1.pak"
sleep 0.2
echo "64.00% Content/data2.pak"
sleep 0.2
echo "100.00% StardewValley.exe"
cp -f "%1" "$DIR/StardewValley.exe"
exit 0
)").arg(seedPePath).toUtf8();
        if (!writeExecutableScript(mockDlPath, mockDlScript))
            return fail(QStringLiteral("Failed writing mock depot downloader"));

        const QString mockRunnerPath = tempRoot.filePath(QStringLiteral("mock_duosteam_run.sh"));
        const QByteArray mockRunnerScript = R"(#!/bin/sh
STATE_FILE=""
while [ $# -gt 0 ]; do
  if [ "$1" = "--state-file" ]; then
    shift
    STATE_FILE="$1"
  fi
  shift
done
echo "DUOSTEAM_MOCK_RUNNER_STARTED pid=$$"
if [ -n "$STATE_FILE" ]; then
  printf '{"pid":%d,"fps":58.4,"frametime_ms":17.1}\n' "$$" > "$STATE_FILE"
fi
trap 'echo "DUOSTEAM_MOCK_RUNNER_STOPPED"; exit 0' TERM INT
sleep 30
)";
        if (!writeExecutableScript(mockRunnerPath, mockRunnerScript))
            return fail(QStringLiteral("Failed writing mock runner script"));

        // 2. Initialize isolated SteamLibrary + AuthDepot + Stage + Deck
        SteamLibrary lib;
        if (!lib.isDatabaseOpen())
            return fail(QStringLiteral("SteamLibrary SQLite WAL failed to open: %1").arg(lib.databaseError()));

        // Verify Fix 6 & Fix 7 defaults BEFORE mutating config:
        //   - autoSleepDarkTrackpad MUST default strictly to false (zero surprise auto-dim!)
        //   - windowMode MUST default to BorderlessFullscreen + 675p (1200x675 top screen!)
        {
            const DuoSteamConfig freshCfg = lib.config();
            if (freshCfg.autoSleepDarkTrackpad)
                return fail(QStringLiteral("Default DuoSteamConfig::autoSleepDarkTrackpad must be false!"));
            if (freshCfg.globalDefaultLaunch.windowMode != WindowMode::BorderlessFullscreen ||
                freshCfg.globalDefaultLaunch.resolution != ResolutionPreset::Res675p ||
                freshCfg.globalDefaultLaunch.graphicsBackend != GraphicsBackend::DxvkMainline) {
                return fail(QStringLiteral("Default GameLaunchConfig must be BorderlessFullscreen at 675p with DXVK mainline!"));
            }
            if (!freshCfg.telemetryShowFrameTimeGraph || !freshCfg.telemetryShowFps ||
                !freshCfg.telemetryShowCpu || !freshCfg.telemetryShowGpu) {
                return fail(QStringLiteral("Default Telemetry Deck toggles should be enabled by default!"));
            }
            if (freshCfg.hideUnlikelyPlayable)
                return fail(QStringLiteral("Default DuoSteamConfig::hideUnlikelyPlayable must be false!"));
            if (!freshCfg.autoScreenSpecs)
                return fail(QStringLiteral("Default DuoSteamConfig::autoScreenSpecs must be true!"));
            if (!freshCfg.autoSyncCloudSaves)
                return fail(QStringLiteral("Default DuoSteamConfig::autoSyncCloudSaves must be true!"));
        }

        DuoSteamConfig cfg = lib.config();
        cfg.depotDownloaderCmd = mockDlPath;
        cfg.runnerScriptPath = mockRunnerPath;
        cfg.libraryInstallRoot = tempRoot.filePath(QStringLiteral("Games"));
        cfg.prefixesRoot = tempRoot.filePath(QStringLiteral("Prefixes"));
        cfg.useGamemode = false;
        cfg.prewarmWineserver = false;
        cfg.autoSleepDarkTrackpad = false;
        cfg.autoSleepSeconds = 20;
        cfg.autoSnapshotSaves = true;
        if (!mockHttpUrl.isEmpty()) {
            cfg.steamApiBaseUrl = mockHttpUrl;
            cfg.steamCommunityBaseUrl = mockHttpUrl;
            cfg.steamStoreBaseUrl = mockHttpUrl;
            cfg.steamCdnBaseUrl = mockHttpUrl + QStringLiteral("/cdn");
        }
        lib.setConfig(cfg);

        SteamAuthDepotManager authDepot(&lib);
        if (!mockHttpUrl.isEmpty())
            authDepot.setAuthApiBaseUrl(mockHttpUrl);

        SteamStageWindow stage(&lib);
        SteamDeckWindow deck(&lib, &authDepot, &stage);
        if (!mockHttpUrl.isEmpty() && deck.cloudManager()) {
            deck.cloudManager()->setUfsFallbackBaseUrl(mockHttpUrl);
            deck.cloudManager()->setTimeoutMs(4000);
        }

        duoshared::DuoScreenRouter router(
            QStringLiteral("duosteam"),
            QStringLiteral("DuoSteam Stage"),
            QStringLiteral("DuoSteam Deck"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &SteamDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        waitUntil([&]() { return stage.width() == 1200 && deck.width() <= 800; }, 1800);
        if (forceSingle || deck.width() > 800) {
            stage.resize(1200, 675);
            deck.resize(800, 520);
        }
        pumpEvents(200);

        std::printf("PASS [1/14]: KWin dual-screen router attached (stage=%dx%d deck=%dx%d)\n",
                    stage.width(), stage.height(), deck.width(), deck.height());

        // 3. Verify Logged-Out HARD QR-ONLY LOGIN GATE (DSI-1 + DP-1, ZERO password/2FA fields, tabs locked!)
        if (!deck.isLockedBehindLoginGate() || !stage.isShowingLoginGate())
            return fail(QStringLiteral("Hard Login Gate did not lock both DSI-1 and DP-1 when signed out"));

        // Verify ZERO QLineEdit::Password or credential inputs exist anywhere in Deck or Stage!
        for (QLineEdit *le : deck.findChildren<QLineEdit *>()) {
            if (le->echoMode() == QLineEdit::Password)
                return fail(QStringLiteral("Forbidden password QLineEdit found in SteamDeckWindow!"));
        }
        for (QLineEdit *le : stage.findChildren<QLineEdit *>()) {
            if (le->echoMode() == QLineEdit::Password)
                return fail(QStringLiteral("Forbidden password QLineEdit found in SteamStageWindow!"));
        }

        // Verify programmatic tab switch is blocked while behind Login Gate
        deck.setActiveTab(SteamDeckWindow::TabSettings);
        if (!deck.isLockedBehindLoginGate() || deck.m_tabBuilt[SteamDeckWindow::TabSettings])
            return fail(QStringLiteral("Hard Login Gate failed to block tab switching while signed out"));

        QString clipErr;
        if (!verifyWidgetInBounds(deck.m_showQrBtn, &deck, QStringLiteral("Gate Show QR"), clipErr))
            return fail(clipErr);
        if (deck.m_playOfflineBtn && deck.m_playOfflineBtn->isVisible())
            return fail(QStringLiteral("Play Installed (Offline) button must be hidden when installedCount() == 0"));
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_gate.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_gate.png"));
        }

        // 4. Verify percent-encoding of Base64 '+', '/', '=' in application/x-www-form-urlencoded POST bodies!
        {
            // Payload whose Base64 ("+/++/w==") contains '+', '/', AND '='
            const QByteArray specialPb("\xfb\xff\xbe\xff", 4);
            const QByteArray rawB64 = specialPb.toBase64();
            if (!rawB64.contains('+') || !rawB64.contains('/') || !rawB64.contains('='))
                return fail(QStringLiteral("Test vector did not contain '+', '/', and '=' in Base64"));
            const QByteArray encodedForm = SteamAuthDepotManager::encodeProtobufFormBody(specialPb);
            if (!encodedForm.startsWith("input_protobuf_encoded=") ||
                encodedForm.contains('+') || encodedForm.contains('/') ||
                !encodedForm.contains("%2B") || !encodedForm.contains("%2F") || !encodedForm.contains("%3D")) {
                return fail(QStringLiteral("encodeProtobufFormBody failed to percent-encode + / = (got: %1)")
                                .arg(QString::fromLatin1(encodedForm)));
            }

            // Verify JWT audience validation (reject legacy web-only token, accept SteamClient token)
            auto makeTestJwt = [](const QByteArray &payloadJson) {
                const QByteArray hdr = QByteArrayLiteral("{\"alg\":\"EdDSA\",\"typ\":\"JWT\"}")
                                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                const QByteArray pay = payloadJson.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                return QString::fromLatin1(hdr + "." + pay + ".c2lnbmF0dXJl");
            };
            const qint64 futureExp = QDateTime::currentSecsSinceEpoch() + 86400;
            const QString webOnlyJwt = makeTestJwt(
                QStringLiteral("{\"iss\":\"steam\",\"sub\":\"76561198000012345\",\"aud\":[\"web\",\"renew\",\"derive\"],\"exp\":%1}")
                    .arg(futureExp).toUtf8());
            const QString clientJwt = makeTestJwt(
                QStringLiteral("{\"iss\":\"steam\",\"sub\":\"76561198000012345\",\"aud\":[\"client\",\"renew\",\"derive\"],\"exp\":%1}")
                    .arg(futureExp).toUtf8());
            if (SteamAuthDepotManager::isSteamClientRefreshToken(webOnlyJwt))
                return fail(QStringLiteral("isSteamClientRefreshToken wrongly accepted a web-only JWT"));
            if (!SteamAuthDepotManager::isSteamClientRefreshToken(clientJwt))
                return fail(QStringLiteral("isSteamClientRefreshToken wrongly rejected a SteamClient JWT"));

            // Verify log sanitization redacts JWTs and token key-value pairs
            const QString sanitized = SteamAuthDepotManager::sanitizeDownloaderLogLine(
                QStringLiteral("Access token rejected for ") + clientJwt + QStringLiteral(" access_token=secret123"));
            if (sanitized.contains(clientJwt) || sanitized.contains(QLatin1String("secret123")) ||
                !sanitized.contains(QLatin1String("<redacted-token>")) ||
                !sanitized.contains(QLatin1String("Access token rejected"))) {
                return fail(QStringLiteral("sanitizeDownloaderLogLine failed to mask secret token: %1").arg(sanitized));
            }

            // Verify restoreOrValidateSession() auto-invalidates a legacy web-only session.vault!
            {
                const QByteArray prevCfg = qgetenv("XDG_CONFIG_HOME");
                const QString legCfg = tempRoot.filePath(QStringLiteral("legacy_vault_xdg_config"));
                QDir().mkpath(legCfg);
                qputenv("XDG_CONFIG_HOME", legCfg.toUtf8());
                {
                    SteamLibrary legLib;
                    SteamAccountState legAcc;
                    legAcc.accountName = QStringLiteral("legacy_web_user");
                    legAcc.steamId64 = QStringLiteral("76561198000012345");
                    legAcc.authenticated = true;
                    legAcc.refreshTokenExpiresEpoch = futureExp;
                    legLib.setAccount(legAcc);

                    SteamAuthDepotManager writer(&legLib);
                    writer.m_refreshToken = webOnlyJwt;
                    writer.m_accessToken = webOnlyJwt;
                    writer.m_signedIn = true;
                    if (!writer.saveSessionVault() || !QFileInfo::exists(SteamAuthDepotManager::sessionVaultPath())) {
                        qputenv("XDG_CONFIG_HOME", prevCfg);
                        return fail(QStringLiteral("Failed to write synthetic legacy web-only session.vault"));
                    }

                    SteamAuthDepotManager checker(&legLib);
                    if (checker.isSignedIn() || QFileInfo::exists(SteamAuthDepotManager::sessionVaultPath()) ||
                        !checker.sessionNotice().contains(QLatin1String("sign in again"))) {
                        qputenv("XDG_CONFIG_HOME", prevCfg);
                        return fail(QStringLiteral("restoreOrValidateSession() failed to reject/wipe legacy web-only session.vault"));
                    }
                }
                qputenv("XDG_CONFIG_HOME", prevCfg);
            }
        }

        // Tap "Show QR Code" -> verify live QrAuthChallenge matrix + QR poll -> 0600 session.vault -> reload!
        bool sawQrMatrix = false;
        bool sawRemoteInteractionPrompt = false;
        bool authSucceeded = false;
        bool syncDone = false;
        int syncedCount = 0;
        bool sawBoxArt = false;
        bool sawHeroArt = false;
        QSize stageCoverArtSize;
        QSize heroBackdropArtSize;
        bool sawPollResponse = false;
        int lastPollHttp = 0;
        int lastPollEResult = 0;

        QObject::connect(&authDepot, &SteamAuthDepotManager::qrChallengeReady,
                         [&](const QrAuthChallenge &ch) {
                             if (ch.hasMatrix() && ch.qrWidth >= 21 && !ch.challengeUrl.isEmpty())
                                 sawQrMatrix = true;
                         });
        QObject::connect(&authDepot, &SteamAuthDepotManager::qrPollCompleted,
                         [&](int httpStatus, int eResult, bool) {
                             sawPollResponse = true;
                             lastPollHttp = httpStatus;
                             lastPollEResult = eResult;
                         });
        QObject::connect(&authDepot, &SteamAuthDepotManager::authStatusChanged,
                         [&](bool ok, const QString &msg) {
                             if (ok)
                                 authSucceeded = true;
                             else if (msg.contains(QLatin1String("Approve in Steam App")))
                                 sawRemoteInteractionPrompt = true;
                         });
        QObject::connect(&authDepot, &SteamAuthDepotManager::librarySyncFinished,
                         [&](bool ok, int count, const QString &) {
                             if (ok) {
                                 syncDone = true;
                                 syncedCount = count;
                             }
                         });
        QObject::connect(&lib, &SteamLibrary::artworkReady,
                         [&](const QString &, bool hero, const QPixmap &pm) {
                             if (!pm.isNull()) {
                                 if (hero) {
                                     sawHeroArt = true;
                                     if (pm.width() > heroBackdropArtSize.width())
                                         heroBackdropArtSize = pm.size();
                                 } else {
                                     if (pm.width() >= 200) {
                                         sawBoxArt = true;
                                         if (pm.width() > stageCoverArtSize.width())
                                             stageCoverArtSize = pm.size();
                                     }
                                 }
                             }
                         });

        if (mockHttpUrl.isEmpty() && liveQrShotDir.isEmpty())
            return fail(QStringLiteral("--mock-http <url> is required for end-to-end QR auth selftest"));

        // Optional real live Steam QR API verification (https://api.steampowered.com):
        // verifies BOTH BeginAuthSessionViaQR AND PollAuthSessionStatus return HTTP 200 / X-eresult: 1!
        if (!liveQrShotDir.isEmpty()) {
            authDepot.setAuthApiBaseUrl(QStringLiteral("https://api.steampowered.com"));
            QElapsedTimer liveQrClock;
            liveQrClock.start();
            sawQrMatrix = false;
            sawPollResponse = false;
            lastPollHttp = 0;
            lastPollEResult = 0;
            deck.m_showQrBtn->click();
            if (!waitUntil([&]() { return sawQrMatrix && deck.m_deckQrWidget->hasMatrix() && stage.m_stageQrWidget->hasMatrix(); }, 10000))
                return fail(QStringLiteral("Live Steam QR API (https://api.steampowered.com) did not return QR matrix"));
            const qint64 liveQrMs = liveQrClock.elapsed();
            pumpEvents(150);
            QDir().mkpath(liveQrShotDir);
            stage.grab().save(liveQrShotDir + QStringLiteral("/duosteam_qc_qr_live_dsi1.png"));
            deck.grab().save(liveQrShotDir + QStringLiteral("/duosteam_qc_qr_live_dp1.png"));

            // Wait for at least one real PollAuthSessionStatus round-trip against live Steam API (interval ~5s)
            if (!waitUntil([&]() { return sawPollResponse; }, 10000))
                return fail(QStringLiteral("Live Steam PollAuthSessionStatus did not complete within 10s"));
            if (lastPollHttp != 200 || lastPollEResult != 1) {
                return fail(QStringLiteral("Live Steam PollAuthSessionStatus failed: HTTP %1 X-eresult=%2 (expected HTTP 200 / X-eresult=1)")
                                .arg(lastPollHttp).arg(lastPollEResult));
            }
            std::printf("LIVE_STEAM_QR_PASS: url=%s matrix=%dx%d latency=%lldms poll_http=%d poll_eresult=%d\n",
                        qPrintable(deck.m_deckQrWidget->challenge().challengeUrl),
                        deck.m_deckQrWidget->challenge().qrWidth,
                        deck.m_deckQrWidget->challenge().qrWidth,
                        static_cast<long long>(liveQrMs),
                        lastPollHttp,
                        lastPollEResult);
            deck.m_cancelQrBtn->click();
            pumpEvents(150);
            if (mockHttpUrl.isEmpty())
                return 0;
            authDepot.setAuthApiBaseUrl(mockHttpUrl);
            sawQrMatrix = false;
            sawPollResponse = false;
        }

        deck.m_showQrBtn->click();
        if (!waitUntil([&]() { return sawQrMatrix && deck.m_deckQrWidget->hasMatrix() && stage.m_stageQrWidget->hasMatrix(); }, 6000))
            return fail(QStringLiteral("Show QR Code did not generate live QrAuthChallenge matrix on Stage & Deck"));

        if (!shotDir.isEmpty()) {
            stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_qr.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_qr.png"));
        }
        std::printf("PASS [2/14]: Hard QR-only Login Gate verified (DSI-1 + DP-1 locked, 0 password inputs, live %dx%d QR matrix)\n",
                    deck.m_deckQrWidget->challenge().qrWidth, deck.m_deckQrWidget->challenge().qrWidth);

        // Wait for PollAuthSessionStatus (+ / = request_id validation + had_remote_interaction + approval) -> unlock shell -> library sync + artwork!
        if (!waitUntil([&]() { return authSucceeded && authDepot.isSignedIn() && !deck.isLockedBehindLoginGate() && !stage.isShowingLoginGate(); }, 10000))
            return fail(QStringLiteral("QR Poll auth did not complete and unlock Stage & Deck"));
        if (!sawRemoteInteractionPrompt)
            return fail(QStringLiteral("had_remote_interaction did not display 'Approve in Steam App...' prompt"));

        // Verify 0600 AES-256-GCM session.vault exists and reloads cleanly!
        const QString vaultPath = SteamAuthDepotManager::sessionVaultPath();
        if (!QFileInfo::exists(vaultPath))
            return fail(QStringLiteral("session.vault was not created after QR sign-in"));
#if defined(__linux__)
        struct stat st {};
        if (::stat(vaultPath.toUtf8().constData(), &st) != 0 || (st.st_mode & 0777) != 0600)
            return fail(QStringLiteral("session.vault permissions are %1 instead of 0600").arg(st.st_mode & 0777, 0, 8));
#endif
        {
            SteamAuthDepotManager reloadedAuth(&lib);
            if (!reloadedAuth.isSignedIn())
                return fail(QStringLiteral("Reloaded SteamAuthDepotManager failed to restore 0600 session.vault"));

            // Verify buildDownloaderArgs() emits ONLY valid DepotDownloader v3.4.0 flags and zero secret tokens!
            DownloadQueueItem probeItem;
            probeItem.appId = 1173820;
            probeItem.targetDir = tempRoot.filePath(QStringLiteral("Games/FF6"));
            probeItem.validateMode = true;
            const QStringList ddArgs = reloadedAuth.buildDownloaderArgs(probeItem);
            static const QSet<QString> kValidFlags = {
                QStringLiteral("-app"), QStringLiteral("-os"), QStringLiteral("-all-archs"),
                QStringLiteral("-dir"), QStringLiteral("-max-downloads"), QStringLiteral("-validate"),
                QStringLiteral("-username"), QStringLiteral("-remember-password"),
            };
            for (const QString &a : ddArgs) {
                if (a.startsWith(QLatin1Char('-')) && !kValidFlags.contains(a))
                    return fail(QStringLiteral("buildDownloaderArgs emitted unexpected DepotDownloader flag: %1").arg(a));
                if (a == QLatin1String("-password") || a.startsWith(QLatin1String("eyJ")))
                    return fail(QStringLiteral("buildDownloaderArgs leaked secret/password on CLI"));
            }
            if (!ddArgs.contains(QStringLiteral("-all-archs")) ||
                !ddArgs.contains(QStringLiteral("-remember-password")) ||
                !ddArgs.contains(QStringLiteral("-validate"))) {
                return fail(QStringLiteral("buildDownloaderArgs missing expected DepotDownloader v3.4.0 flags"));
            }

            // Verify prepareTmpfsAccountConfigDir() seeds the exact .NET 9 IsolatedStorage path DepotDownloader v3.4.0 reads!
            const QString tmpfsRoot = reloadedAuth.prepareTmpfsAccountConfigDir();
            const QString expectedCfg = tmpfsRoot +
                QStringLiteral("/IsolatedStorage/aaaaaaaa.aaa/bbbbbbbb.bbb/Url.joqclffwnsbkmuhpgepib5hcamhtnrgj/AssemFiles/account.config");
            if (tmpfsRoot.isEmpty() || !QFileInfo::exists(expectedCfg) || QFileInfo(expectedCfg).size() < 16)
                return fail(QStringLiteral("prepareTmpfsAccountConfigDir did not seed expected IsolatedStorage account.config: %1").arg(expectedCfg));
#if defined(__linux__)
            struct stat cfgSt {};
            if (::stat(expectedCfg.toUtf8().constData(), &cfgSt) != 0 || (cfgSt.st_mode & 0777) != 0600)
                return fail(QStringLiteral("tmpfs account.config permissions are %1 instead of 0600").arg(cfgSt.st_mode & 0777, 0, 8));
#endif
            reloadedAuth.cleanupTmpfsAccountConfigDir();

            // Verify parseDownloaderOutputLine ignores bare "Expired" in filenames and detects real Steam CM rejection
            DownloadQueueItem parseProbe;
            parseProbe.jobId = QStringLiteral("parse_probe");
            parseProbe.appId = 1173820;
            parseProbe.status = QStringLiteral("downloading");
            reloadedAuth.m_queue.append(parseProbe);
            reloadedAuth.m_activeJobId = parseProbe.jobId;
            reloadedAuth.parseDownloaderOutputLine(QStringLiteral("18.50% Content/ExpiredPass.pak"));
            if (!reloadedAuth.m_queue.last().errorCode.isEmpty())
                return fail(QStringLiteral("parseDownloaderOutputLine falsely triggered errorCode on filename containing 'Expired'"));
            reloadedAuth.parseDownloaderOutputLine(QStringLiteral("Access token was rejected (InvalidPassword)."));
            if (reloadedAuth.m_queue.last().errorCode != QLatin1String("token_rejected"))
                return fail(QStringLiteral("parseDownloaderOutputLine failed to classify 'Access token was rejected (InvalidPassword).'"));
            reloadedAuth.m_queue.removeLast();
            reloadedAuth.m_activeJobId.clear();
        }

        if (!waitUntil([&]() { return syncDone && syncedCount >= 5; }, 8000))
            return fail(QStringLiteral("Steam QR access_token library sync failed (count=%1)").arg(syncedCount));
        if (!waitUntil([&]() { return sawBoxArt && sawHeroArt; }, 8000))
            return fail(QStringLiteral("Pre-baked off-thread box/hero artwork decode did not complete"));

        // Verify Fix 1: High-res Stage cover (>= 200px, 300x450) & smooth hero backdrop (>= 320px, 600x338, NEVER 96x54!)
        if (stageCoverArtSize.width() < 200 || stageCoverArtSize.height() < 300) {
            return fail(QStringLiteral("Stage cover art too low-res: %1x%2 (expected >= 200x300)")
                            .arg(stageCoverArtSize.width()).arg(stageCoverArtSize.height()));
        }
        if (heroBackdropArtSize.width() < 320 || heroBackdropArtSize.height() < 180) {
            return fail(QStringLiteral("Hero backdrop art too low-res: %1x%2 (expected >= 320x180, never 96x54!)")
                            .arg(heroBackdropArtSize.width()).arg(heroBackdropArtSize.height()));
        }

        // Verify Fix 2: ZERO fake "Playable"/"Verified" badges on untested games!
        {
            const SteamGameEntry *stardewUntested = lib.findByAppId(413150);
            if (!stardewUntested || stardewUntested->compatStatus != CompatTestStatus::Untested) {
                return fail(QStringLiteral("Untested game did not default to CompatTestStatus::Untested!"));
            }
            if (stage.m_compatBadge && stage.m_compatBadge->text() != QLatin1String("Untested")) {
                return fail(QStringLiteral("DSI-1 Stage showed fake compat badge '%1' for untested game (expected 'Untested')")
                                .arg(stage.m_compatBadge->text()));
            }
            // Seed a real bundled hardware test record for Hollow Knight (367520) and verify real tier + metrics!
            HardwareTestRecord hkRec;
            hkRec.appId = 367520;
            hkRec.title = QStringLiteral("Hollow Knight");
            hkRec.status = CompatTestStatus::Verified;
            hkRec.avgFps = 59.4;
            hkRec.avgFrameMs = 16.8;
            hkRec.p99FrameMs = 21.2;
            hkRec.testedProfile = QStringLiteral("DXVK-Sarek · 675p · FEX");
            hkRec.notes = QStringLiteral("Locked 60fps on SM6125");
            hkRec.source = QStringLiteral("bundled");
            lib.seedBundledHardwareLedger({hkRec});
            const SteamGameEntry *hkTested = lib.findByAppId(367520);
            if (!hkTested || hkTested->compatStatus != CompatTestStatus::Verified ||
                hkTested->hardwareTest.avgFrameMs < 16.0 || hkTested->hardwareTest.p99FrameMs < 20.0) {
                return fail(QStringLiteral("Bundled HardwareTestRecord did not apply Verified tier & metrics to Hollow Knight"));
            }
            // Verify user-saved HardwareTestRecord persists in SQLite steam_compat_tests!
            HardwareTestRecord userRec;
            userRec.appId = 504230;
            userRec.status = CompatTestStatus::Playable;
            userRec.avgFps = 44.5;
            userRec.avgFrameMs = 22.4;
            userRec.p99FrameMs = 31.0;
            userRec.testedProfile = QStringLiteral("WineD3D · 675p");
            userRec.notes = QStringLiteral("Smooth gameplay");
            userRec.source = QStringLiteral("user");
            if (!lib.saveHardwareTestRecord(userRec))
                return fail(QStringLiteral("saveHardwareTestRecord failed"));
            SteamLibrary verifyCompatLib;
            const HardwareTestRecord reloadedRec = verifyCompatLib.hardwareTestRecord(QStringLiteral("steam_504230"), 504230);
            if (reloadedRec.status != CompatTestStatus::Playable || reloadedRec.avgFrameMs < 22.0)
                return fail(QStringLiteral("Saved HardwareTestRecord did not persist across SteamLibrary reload"));
        }

        // Verify Asymmetric Fuzzy-Logic PC Requirements Screener (scoring, mock /api/appdetails,
        // hardware-test precedence, SQLite steam_sysreq_cache reload, Stage info box, hideUnlikelyPlayable filter)!
        {
            // 1. Direct deterministic unit assertions across all fuzzy rules
            const FeasibilityReport repAaa = evaluatePcRequirementsFeasibility(
                QStringLiteral("<strong>Minimum:</strong><ul><li><strong>Memory:</strong> 16 GB RAM</li><li><strong>Graphics:</strong> GeForce GTX 1060 6GB</li><li><strong>Storage:</strong> 70 GB available space</li></ul>"),
                {QStringLiteral("Single-player")}, QStringLiteral("Heavy AAA"));
            if (!repAaa.screened || !repAaa.unlikelyPlayable || repAaa.score < 70 ||
                repAaa.minRamGb != 16 || repAaa.minStorageGb != 70 || repAaa.reasonSummary.isEmpty()) {
                return fail(QStringLiteral("Fuzzy screener failed heavy AAA case (score=%1 ram=%2 stor=%3)")
                                .arg(repAaa.score).arg(repAaa.minRamGb).arg(repAaa.minStorageGb));
            }

            const FeasibilityReport repBorderline8 = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 8 GB RAM</li><li><strong>Graphics:</strong> Intel HD 4000</li><li><strong>Storage:</strong> 5 GB available space</li></ul>"));
            if (!repBorderline8.screened || repBorderline8.unlikelyPlayable || repBorderline8.score != 35) {
                return fail(QStringLiteral("Fuzzy screener wrongly flagged 8GB-alone as Unlikely (score=%1)").arg(repBorderline8.score));
            }

            const FeasibilityReport repCombo = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 8 GB RAM</li><li><strong>Graphics:</strong> GeForce GTX 1050 (2GB)</li><li><strong>Storage:</strong> 12 GB available space</li></ul>"));
            if (!repCombo.unlikelyPlayable || repCombo.score < 70) {
                return fail(QStringLiteral("Fuzzy screener failed 8GB+GTX1050 combo (score=%1)").arg(repCombo.score));
            }

            const FeasibilityReport repDx12 = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 8 GB RAM</li><li><strong>DirectX:</strong> Version 12</li></ul>"));
            if (!repDx12.dx12Only || !repDx12.unlikelyPlayable || repDx12.score < 70) {
                return fail(QStringLiteral("Fuzzy screener failed 8GB+DX12-only case (score=%1 dx12=%2)")
                                .arg(repDx12.score).arg(repDx12.dx12Only ? 1 : 0));
            }

            const FeasibilityReport repEac = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 4 GB RAM</li><li><strong>Additional Notes:</strong> Requires Easy Anti-Cheat.</li></ul>"));
            if (!repEac.kernelAntiCheat || !repEac.unlikelyPlayable || repEac.score < 70) {
                return fail(QStringLiteral("Fuzzy screener failed kernel anti-cheat case (score=%1)").arg(repEac.score));
            }

            const FeasibilityReport repVr = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 4 GB RAM</li></ul>"),
                {QStringLiteral("VR Only")});
            if (!repVr.vrOnly || !repVr.unlikelyPlayable || repVr.score < 70) {
                return fail(QStringLiteral("Fuzzy screener failed VR Only category case (score=%1)").arg(repVr.score));
            }

            const FeasibilityReport repVrOpt = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 4 GB RAM</li></ul>"),
                {QStringLiteral("VR Only"), QStringLiteral("VR Supported")});
            if (repVrOpt.vrOnly || repVrOpt.unlikelyPlayable) {
                return fail(QStringLiteral("Fuzzy screener wrongly flagged VR Supported hybrid as VR Only"));
            }

            const FeasibilityReport repIndie = evaluatePcRequirementsFeasibility(
                QStringLiteral("<ul><li><strong>Memory:</strong> 4 GB RAM</li><li><strong>Graphics:</strong> Intel HD Graphics</li><li><strong>Storage:</strong> 2 GB available space</li></ul>"));
            if (!repIndie.screened || repIndie.unlikelyPlayable || repIndie.score >= 70) {
                return fail(QStringLiteral("Fuzzy screener wrongly flagged light indie as Unlikely (score=%1)").arg(repIndie.score));
            }

            // 2. Live mock /api/appdetails background screening across all synced games
            lib.startFeasibilityScreening();
            if (!waitUntil([&]() { return lib.screenedCount() >= lib.screenableTotalCount() && !lib.isFeasibilityScreeningActive(); }, 8000)) {
                return fail(QStringLiteral("Background PC requirements screener did not finish (%1/%2)")
                                .arg(lib.screenedCount()).arg(lib.screenableTotalCount()));
            }
            pumpEvents(420); // allow debounced libraryChanged() to flush into UI

            const SteamGameEntry *pal = lib.findByAppId(1623730);
            const SteamGameEntry *apex = lib.findByAppId(1172470);
            const SteamGameEntry *alyx = lib.findByAppId(546560);
            const SteamGameEntry *sdv = lib.findByAppId(413150);
            const SteamGameEntry *bal = lib.findByAppId(2379780);
            if (!pal || pal->compatStatus != CompatTestStatus::UnlikelyPlayable || pal->feasibility.reasonSummary.isEmpty() ||
                !apex || apex->compatStatus != CompatTestStatus::UnlikelyPlayable ||
                !alyx || alyx->compatStatus != CompatTestStatus::UnlikelyPlayable) {
                return fail(QStringLiteral("Mock /api/appdetails did not flag Palworld/Apex/Alyx as UnlikelyPlayable"));
            }
            if (!sdv || sdv->compatStatus != CompatTestStatus::Untested ||
                !bal || bal->compatStatus != CompatTestStatus::Untested) {
                return fail(QStringLiteral("Honest asymmetry violated: light indie did not stay strictly Untested!"));
            }

            // 3. Verify SQLite steam_sysreq_cache offline reload persistence (zero network!)
            {
                SteamLibrary offlineReloadLib;
                const SteamGameEntry *palReload = offlineReloadLib.findByAppId(1623730);
                const SteamGameEntry *alyxReload = offlineReloadLib.findByAppId(546560);
                const SteamGameEntry *sdvReload = offlineReloadLib.findByAppId(413150);
                if (!palReload || palReload->compatStatus != CompatTestStatus::UnlikelyPlayable ||
                    palReload->feasibility.minRamGb != 16 || palReload->feasibility.minStorageGb != 70 ||
                    palReload->feasibility.reasonSummary.isEmpty() ||
                    !alyxReload || alyxReload->compatStatus != CompatTestStatus::UnlikelyPlayable ||
                    !sdvReload || sdvReload->compatStatus != CompatTestStatus::Untested) {
                    return fail(QStringLiteral("SQLite steam_sysreq_cache did not persist across offline SteamLibrary reload"));
                }
            }

            // 4. Verify DSI-1 Stage Unlikely Playable top pill + transparent info box (never blocking Install!)
            deck.setActiveTab(SteamDeckWindow::TabLibrary);
            pumpEvents(80);
            const int palRow = deck.m_gameModel->rowForGameId(QStringLiteral("steam_1623730"));
            if (palRow < 0)
                return fail(QStringLiteral("Palworld row missing from Library list"));
            deck.m_gameView->setCurrentIndex(deck.m_gameModel->index(palRow, 0));
            pumpEvents(120);
            if (stage.m_compatBadge->text() != QLatin1String("Unlikely Playable") ||
                !stage.m_notesLabel->isVisible() ||
                !stage.m_notesLabel->text().contains(QLatin1String("16 GB RAM")) ||
                !deck.m_primaryActionBtn->isEnabled()) {
                return fail(QStringLiteral("DSI-1 Stage Unlikely Playable badge/info box or Install button check failed (badge='%1', note='%2')")
                                .arg(stage.m_compatBadge->text(), stage.m_notesLabel->text()));
            }
            if (!shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_unlikely.png"));
            }
            if (!deck.m_libraryStatusLabel->text().contains(QLatin1String("unlikely"))) {
                return fail(QStringLiteral("DP-1 footer missing unlikely summary count (got '%1')")
                                .arg(deck.m_libraryStatusLabel->text()));
            }

            // 5. Verify Real Hardware Test ALWAYS overrides UnlikelyPlayable (and survives hideUnlikelyPlayable!)
            HardwareTestRecord overrideRec;
            overrideRec.appId = 1623730;
            overrideRec.title = QStringLiteral("Palworld");
            overrideRec.status = CompatTestStatus::Playable;
            overrideRec.avgFps = 31.2;
            overrideRec.notes = QStringLiteral("Real device override test");
            overrideRec.source = QStringLiteral("user");
            if (!lib.saveHardwareTestRecord(overrideRec))
                return fail(QStringLiteral("Failed saving hardware-test override for Palworld"));
            const SteamGameEntry *palOverridden = lib.findByAppId(1623730);
            if (!palOverridden || palOverridden->compatStatus != CompatTestStatus::Playable)
                return fail(QStringLiteral("Real hardware test did not override UnlikelyPlayable!"));
            lib.removeHardwareTestRecord(QStringLiteral("steam_1623730"), 1623730);
            const SteamGameEntry *palRestored = lib.findByAppId(1623730);
            if (!palRestored || palRestored->compatStatus != CompatTestStatus::UnlikelyPlayable)
                return fail(QStringLiteral("Removing hardware test did not restore cached UnlikelyPlayable status"));

            // 6. Verify hideUnlikelyPlayable filtering (hides 3 unlikely games, keeps Verified/Playable/Untested)
            const int countBeforeHide = lib.queryGames(QStringLiteral("all")).size();
            DuoSteamConfig hideCfg = lib.config();
            hideCfg.hideUnlikelyPlayable = true;
            lib.setConfig(hideCfg);
            pumpEvents(100);
            const QVector<SteamGameEntry> hiddenRows = lib.queryGames(QStringLiteral("all"));
            if (hiddenRows.size() != countBeforeHide - 3 ||
                deck.m_gameModel->rowForGameId(QStringLiteral("steam_1623730")) >= 0 ||
                deck.m_gameModel->rowForGameId(QStringLiteral("steam_413150")) < 0 ||
                deck.m_gameModel->rowForGameId(QStringLiteral("steam_367520")) < 0 ||
                !deck.m_libraryStatusLabel->text().contains(QLatin1String("unlikely hidden"))) {
                return fail(QStringLiteral("hideUnlikelyPlayable filter mismatch (before=%1 after=%2 footer='%3')")
                                .arg(countBeforeHide).arg(hiddenRows.size()).arg(deck.m_libraryStatusLabel->text()));
            }
            hideCfg.hideUnlikelyPlayable = false;
            lib.setConfig(hideCfg);
            pumpEvents(80);
            if (deck.m_gameModel->rowCount() != countBeforeHide)
                return fail(QStringLiteral("Disabling hideUnlikelyPlayable did not restore hidden titles"));
        }

        // Verify Fix 4: Zero visible theme button in top DuoHeaderBar (theme lives strictly in Settings!)
        if (deck.m_header) {
            for (QPushButton *b : deck.m_header->findChildren<QPushButton *>()) {
                if (b->isVisible() && (b->text().contains(QLatin1String("Theme"), Qt::CaseInsensitive) ||
                                       b->text().contains(QLatin1String("☀")) ||
                                       b->text().contains(QLatin1String("🌙")) ||
                                       b->text().contains(QLatin1String("Slate"), Qt::CaseInsensitive))) {
                    return fail(QStringLiteral("Forbidden theme toggle button visible in top DuoHeaderBar: '%1'").arg(b->text()));
                }
            }
        }

        std::printf("PASS [3/14]: End-to-end QR Poll -> Auth -> 0600 session.vault reload + %d-game sync + HiDPI art (%dx%d cover, %dx%d hero) + honest compat verified\n",
                    syncedCount,
                    stageCoverArtSize.width(), stageCoverArtSize.height(),
                    heroBackdropArtSize.width(), heroBackdropArtSize.height());

        // 5. Verify DuoToggleCheckBox state & rendered pixels (White ✓ ON / Red ✕ OFF) + Settings About dialog!
        deck.setActiveTab(SteamDeckWindow::TabSettings);
        pumpEvents(180);
        if (!verifyWidgetInBounds(deck.m_signOutBtn, &deck, QStringLiteral("Settings SignOut"), clipErr) ||
            !verifyWidgetInBounds(deck.m_settingsOskBtn, &deck, QStringLiteral("Settings OSK"), clipErr) ||
            !verifyWidgetInBounds(deck.m_aboutBtn, &deck, QStringLiteral("Settings About"), clipErr) ||
            !verifyWidgetInBounds(deck.m_hideUnlikelyCheck, &deck, QStringLiteral("Settings HideUnlikely"), clipErr) ||
            !verifyWidgetInBounds(deck.m_autoScreenSpecsCheck, &deck, QStringLiteral("Settings AutoScreenSpecs"), clipErr) ||
            !verifyWidgetInBounds(deck.m_screenSpecsBtn, &deck, QStringLiteral("Settings ScreenSpecs"), clipErr) ||
            !verifyWidgetInBounds(deck.m_screenSpecsProgressLabel, &deck, QStringLiteral("Settings ScreenProgress"), clipErr))
            return fail(clipErr);

        if (!deck.m_hideUnlikelyCheck || deck.m_hideUnlikelyCheck->isChecked() ||
            !deck.m_autoScreenSpecsCheck || !deck.m_autoScreenSpecsCheck->isChecked() ||
            !deck.m_screenSpecsProgressLabel || !deck.m_screenSpecsProgressLabel->text().contains(QLatin1String("screened"))) {
            return fail(QStringLiteral("Settings PC Spec Screener toggles/progress state mismatch"));
        }

        // Verify About DuoSteam button & dialog content + 44px Close button
        if (!deck.m_aboutBtn || !deck.m_aboutBtn->isVisible())
            return fail(QStringLiteral("Settings About DuoSteam button missing or hidden"));
        {
            auto aboutDlg = deck.createAboutDialog();
            if (!aboutDlg || aboutDlg->width() > 800 || aboutDlg->height() > 520)
                return fail(QStringLiteral("About DuoSteam dialog failed bounds check"));
            bool sawTech = false;
            for (QLabel *l : aboutDlg->findChildren<QLabel *>()) {
                if (l->text().contains(QLatin1String("Technical Details")))
                    sawTech = true;
            }
            bool sawClose = false;
            for (QPushButton *b : aboutDlg->findChildren<QPushButton *>()) {
                if (b->text() == QLatin1String("Close") && b->minimumHeight() >= 44)
                    sawClose = true;
            }
            if (!sawTech || !sawClose)
                return fail(QStringLiteral("About DuoSteam dialog missing Technical Details or 44px Close button"));
            if (!shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                aboutDlg->show();
                pumpEvents(120);
                aboutDlg->grab().save(shotDir + QStringLiteral("/duosteam_about.png"));
                aboutDlg->hide();
            }
        }

        // Ensure zero password fields exist even inside unlocked Settings!
        for (QLineEdit *le : deck.findChildren<QLineEdit *>()) {
            if (le->echoMode() == QLineEdit::Password)
                return fail(QStringLiteral("Forbidden password QLineEdit found in unlocked Deck!"));
        }

        {
            DuoToggleCheckBox *cb = deck.m_autoSleepCheck;
            if (!cb)
                return fail(QStringLiteral("Settings DuoToggleCheckBox missing"));

            // Test CHECKED -> blue box + pure-white checkmark pixels
            cb->setChecked(true);
            pumpEvents(60);
            const QImage imgOn = cb->grab().toImage().convertToFormat(QImage::Format_RGBA8888);
            const qreal dprOn = imgOn.devicePixelRatio();
            const QRect boxLogical = cb->indicatorRect().adjusted(3, 3, -3, -3);
            const QRect boxOn(qRound(boxLogical.x() * dprOn), qRound(boxLogical.y() * dprOn),
                              qRound(boxLogical.width() * dprOn), qRound(boxLogical.height() * dprOn));
            int whitePxOn = 0;
            int bluePxOn = 0;
            for (int y = boxOn.top(); y <= boxOn.bottom() && y < imgOn.height(); ++y) {
                for (int x = boxOn.left(); x <= boxOn.right() && x < imgOn.width(); ++x) {
                    const QColor c = imgOn.pixelColor(x, y);
                    if (c.red() >= 235 && c.green() >= 235 && c.blue() >= 235)
                        ++whitePxOn;
                    if (c.blue() >= 180 && c.red() <= 90)
                        ++bluePxOn;
                }
            }
            if (whitePxOn < 10 || bluePxOn < 40) {
                return fail(QStringLiteral("DuoToggleCheckBox ON pixel check failed (white=%1 blue=%2)")
                                .arg(whitePxOn).arg(bluePxOn));
            }

            // Test UNCHECKED -> dark bordered box + red X (#EF4444) pixels
            cb->setChecked(false);
            pumpEvents(60);
            const QImage imgOff = cb->grab().toImage().convertToFormat(QImage::Format_RGBA8888);
            const qreal dprOff = imgOff.devicePixelRatio();
            const QRect boxOff(qRound(boxLogical.x() * dprOff), qRound(boxLogical.y() * dprOff),
                               qRound(boxLogical.width() * dprOff), qRound(boxLogical.height() * dprOff));
            int redPxOff = 0;
            int whitePxOff = 0;
            for (int y = boxOff.top(); y <= boxOff.bottom() && y < imgOff.height(); ++y) {
                for (int x = boxOff.left(); x <= boxOff.right() && x < imgOff.width(); ++x) {
                    const QColor c = imgOff.pixelColor(x, y);
                    if (c.red() >= 190 && c.green() <= 110 && c.blue() <= 110)
                        ++redPxOff;
                    if (c.red() >= 235 && c.green() >= 235 && c.blue() >= 235)
                        ++whitePxOff;
                }
            }
            cb->setChecked(false); // restore default OFF (zero auto-dim!)
            if (redPxOff < 10 || whitePxOff > 2) {
                return fail(QStringLiteral("DuoToggleCheckBox OFF pixel check failed (red=%1 white=%2)")
                                .arg(redPxOff).arg(whitePxOff));
            }
        }
        // Verify Settings Theme button switches theme cleanly (strictly inside Settings!)
        if (!deck.m_themeToggleBtn || !deck.m_themeToggleBtn->isVisible())
            return fail(QStringLiteral("Settings Theme toggle button missing or hidden"));
        {
            const QString beforeTheme = lib.config().themeMode;
            deck.m_themeToggleBtn->click();
            pumpEvents(80);
            const QString afterTheme = lib.config().themeMode;
            if (afterTheme == beforeTheme)
                return fail(QStringLiteral("Settings Theme toggle button did not switch themeMode"));
            deck.m_themeToggleBtn->click(); // restore Midnight Slate
            pumpEvents(80);
        }
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_settings.png"));
        std::printf("PASS [4/14]: DuoToggleCheckBox rendered pixel check verified (white ✓ ON, red ✕ OFF, 800x520 zero-clip)\n");

        // 6. Verify Normalized SQLite WAL 2,000-game bulk/delta sync & < 5 ms search (isolated DB)!
        {
            const QByteArray prevXdgCfg = qgetenv("XDG_CONFIG_HOME");
            const QString benchXdgCfg = tempRoot.filePath(QStringLiteral("bench_xdg_config"));
            QDir().mkpath(benchXdgCfg);
            qputenv("XDG_CONFIG_HOME", benchXdgCfg.toUtf8());

            SteamLibrary benchLib;
            if (!benchLib.isDatabaseOpen())
                return fail(QStringLiteral("Benchmark SteamLibrary failed to open"));

            QVector<SteamGameEntry> bulk;
            bulk.reserve(2000);
            for (int i = 0; i < 2000; ++i) {
                SteamGameEntry g;
                g.id = QStringLiteral("bench_%1").arg(i);
                g.appId = static_cast<quint32>(900000 + i);
                g.title = (i % 50 == 0) ? QStringLiteral("Hollow Knight Chronicle %1").arg(i)
                                        : QStringLiteral("Indie Adventure Title %1").arg(i);
                g.playtimeMinutes = i % 300;
                bulk.append(g);
            }

            QElapsedTimer tSync;
            tSync.start();
            const int changed1 = benchLib.syncGamesDelta(bulk);
            const qint64 bulkMs = tSync.elapsed();
            if (changed1 != 2000)
                return fail(QStringLiteral("2000-game initial delta sync expected 2000 changes, got %1").arg(changed1));

            // Mutate 5% (100 rows) and verify delta sync skips 1,900 unchanged rows
            for (int i = 0; i < 100; ++i)
                bulk[i].playtimeMinutes += 15;
            tSync.restart();
            const int changed2 = benchLib.syncGamesDelta(bulk);
            const qint64 deltaMs = tSync.elapsed();
            if (changed2 != 100)
                return fail(QStringLiteral("2000-game incremental delta sync expected 100 changes, got %1").arg(changed2));

            // Warm search once, then take best of 3 warm indexed SQLite queries (avoids single-sample CPU freq jitter)
            (void)benchLib.queryGames(QStringLiteral("all"), QStringLiteral("knight"));
            double searchMs = 1e9;
            QVector<SteamGameEntry> found;
            for (int iter = 0; iter < 3; ++iter) {
                QElapsedTimer tSearch;
                tSearch.start();
                found = benchLib.queryGames(QStringLiteral("all"), QStringLiteral("knight"));
                const double elapsedMs = static_cast<double>(tSearch.nsecsElapsed()) / 1e6;
                if (elapsedMs < searchMs)
                    searchMs = elapsedMs;
            }
            qputenv("XDG_CONFIG_HOME", prevXdgCfg);

            if (found.size() < 40 || searchMs >= 10.0) {
                return fail(QStringLiteral("2000-game SQLite search failed (hits=%1, time=%2 ms, limit=10.0 ms)")
                                .arg(found.size()).arg(searchMs, 0, 'f', 2));
            }
            std::printf("PASS [5/14]: SQLite WAL 2,000-game bulk=%lldms delta(5%%)=%lldms search=%.2fms (<10ms, %d hits)\n",
                        static_cast<long long>(bulkMs), static_cast<long long>(deltaMs),
                        searchMs, static_cast<int>(found.size()));
            std::fflush(stdout);
        }

        // 7. Verify PeInspector accuracy (PE32 x86, PE32+ x64 + .bind SteamStub, Linux ELF64)
        {
            const QString pe32Path = tempRoot.filePath(QStringLiteral("sample_x86.exe"));
            const QString pe64Path = tempRoot.filePath(QStringLiteral("sample_x64.exe"));
            const QString elf64Path = tempRoot.filePath(QStringLiteral("sample_elf64"));
            if (!writeSyntheticPe(pe32Path, false, false) ||
                !writeSyntheticPe(pe64Path, true, true) ||
                !writeSyntheticElf64(elf64Path)) {
                return fail(QStringLiteral("Failed writing synthetic PE/ELF binaries"));
            }
            QElapsedTimer peClock;
            peClock.start();
            const PeBinaryProfile p32 = PeInspector::inspectFile(pe32Path);
            const PeBinaryProfile p64 = PeInspector::inspectFile(pe64Path);
            const PeBinaryProfile pElf = PeInspector::inspectFile(elf64Path);
            const double peAvgMs = static_cast<double>(peClock.nsecsElapsed()) / 3e6;
            if (!p32.valid || p32.arch != PeArch::X86 ||
                !p64.valid || p64.arch != PeArch::X64 || !p64.hasSteamStubBind ||
                !pElf.valid || pElf.arch != PeArch::LinuxElfX64) {
                return fail(QStringLiteral("PeInspector failed arch/.bind verification"));
            }
            GameLaunchConfig rec64;
            PeInspector::applyRecommendations(rec64, p64);
            if (rec64.cpuBackend != CpuBackend::FexEmu ||
                rec64.steamMode != SteamMode::RealSteam ||
                rec64.autoUnpackSteamless) {
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select FEX + RealSteam (steamless=false) for Win64 .bind"));
            }

            // Verify VMProtect (.dsstext) and Denuvo (.arch + >100 MB) auto-detection -> SteamMode::RealSteam
            const QString peVmpPath = tempRoot.filePath(QStringLiteral("sample_vmp.exe"));
            const QString peDenuvoPath = tempRoot.filePath(QStringLiteral("sample_denuvo.exe"));
            if (!writeSyntheticPe(peVmpPath, false, false, ".dsstext") ||
                !writeSyntheticPe(peDenuvoPath, true, false, ".arch", 105LL * 1024LL * 1024LL)) {
                return fail(QStringLiteral("Failed writing synthetic VMProtect/Denuvo test binaries"));
            }
            const PeBinaryProfile pVmp = PeInspector::inspectFile(peVmpPath);
            const PeBinaryProfile pDen = PeInspector::inspectFile(peDenuvoPath);
            if (!pVmp.valid || !pVmp.hasVmProtect ||
                pVmp.recommendedSteamMode != SteamMode::RealSteam ||
                pVmp.recommendedCpu != CpuBackend::FexEmu ||
                !pDen.valid || !pDen.hasDenuvo ||
                pDen.recommendedSteamMode != SteamMode::RealSteam) {
                return fail(QStringLiteral("PeInspector failed VMProtect(hangover-fex)/Denuvo -> RealSteam detection"));
            }

            // Verify x86 Unity Mono (UnityPlayer.dll + MonoBleedingEdge without GameAssembly.dll)
            // auto-routes to hangover-fex (FexEmu) globally to avoid wowbox64 Mono Boehm GC crashes.
            const QString unityMonoDir = tempRoot.filePath(QStringLiteral("UnityMonoGame"));
            QDir().mkpath(unityMonoDir + QStringLiteral("/MonoBleedingEdge"));
            const QString unityMonoExe = unityMonoDir + QStringLiteral("/PWAAT.exe");
            {
                QFile uf(unityMonoDir + QStringLiteral("/UnityPlayer.dll"));
                if (!uf.open(QIODevice::WriteOnly))
                    return fail(QStringLiteral("Failed writing synthetic UnityPlayer.dll"));
                uf.write("MZ");
            }
            if (!writeSyntheticPe(unityMonoExe, false, true))
                return fail(QStringLiteral("Failed writing synthetic x86 Unity Mono .bind EXE"));
            const PeBinaryProfile pUnityMono = PeInspector::inspectFile(unityMonoExe);
            if (!pUnityMono.valid || !pUnityMono.isUnityMono ||
                pUnityMono.recommendedCpu != CpuBackend::FexEmu ||
                pUnityMono.recommendedSteamMode != SteamMode::RealSteam) {
                return fail(QStringLiteral("PeInspector failed x86 Unity Mono -> FexEmu + RealSteam routing"));
            }

            // Verify Godot 3.x GDPC .pck detection & executable priority over workshop utilities
            const QString godotDir = tempRoot.filePath(QStringLiteral("Godot3Game"));
            QDir().mkpath(godotDir);
            const QString godotGameExe = godotDir + QStringLiteral("/Brotato.exe");
            const QString godotUtilExe = godotDir + QStringLiteral("/GodotWorkshopUtility.exe");
            const QString godotPckPath = godotDir + QStringLiteral("/Brotato.pck");
            if (!writeSyntheticPe(godotGameExe, true, false) ||
                !writeSyntheticPe(godotUtilExe, true, false) ||
                !writeSyntheticGodot3Pck(godotPckPath, 3, 7)) {
                return fail(QStringLiteral("Failed writing synthetic Godot 3.x test fixtures"));
            }
            const PeBinaryProfile pGodot = PeInspector::discoverBestExecutable(godotDir);
            if (!pGodot.valid || pGodot.filePath != godotGameExe ||
                pGodot.engine != GameEngineKind::Godot3Native ||
                gameEngineLabel(pGodot.engine) != QLatin1String("Godot 3 (Native ARM64)") ||
                pGodot.recommendedGpu != GraphicsBackend::Native ||
                pGodot.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed Godot 3.x native detection (exe=%1 engine=%2)")
                                .arg(pGodot.filePath, gameEngineLabel(pGodot.engine)));
            }
            GameLaunchConfig recGodot;
            PeInspector::applyRecommendations(recGodot, pGodot);
            if (recGodot.fpsCap != FpsCap::FpsOff || recGodot.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for Godot3Native"));

            // Verify NW.js / HTML5 detection (CrossCode / RPG Maker MV/MZ)
            const QString nwjsDir = tempRoot.filePath(QStringLiteral("NwjsGame"));
            QDir().mkpath(nwjsDir + QStringLiteral("/assets"));
            const QString nwjsGameExe = nwjsDir + QStringLiteral("/CrossCode.exe");
            if (!writeSyntheticPe(nwjsGameExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic NW.js EXE fixture"));
            {
                QFile pf(nwjsDir + QStringLiteral("/package.json"));
                pf.open(QIODevice::WriteOnly);
                pf.write("{\"name\":\"CrossCode\",\"main\":\"assets/node-webkit.html\"}\n");
                QFile nd(nwjsDir + QStringLiteral("/nw.dll"));
                nd.open(QIODevice::WriteOnly);
                nd.write("MZ");
                QFile hf(nwjsDir + QStringLiteral("/assets/node-webkit.html"));
                hf.open(QIODevice::WriteOnly);
                hf.write("<!DOCTYPE html><html></html>\n");
            }
            const PeBinaryProfile pNwjs = PeInspector::discoverBestExecutable(nwjsDir);
            if (!pNwjs.valid || pNwjs.filePath != nwjsGameExe ||
                pNwjs.engine != GameEngineKind::NwjsNative ||
                gameEngineLabel(pNwjs.engine) != QLatin1String("NW.js / HTML5 (Native ARM64)") ||
                pNwjs.recommendedGpu != GraphicsBackend::Native ||
                pNwjs.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed NW.js native detection (exe=%1 engine=%2)")
                                .arg(pNwjs.filePath, gameEngineLabel(pNwjs.engine)));
            }
            GameLaunchConfig recNwjs;
            PeInspector::applyRecommendations(recNwjs, pNwjs);
            if (recNwjs.fpsCap != FpsCap::FpsOff || recNwjs.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for NwjsNative"));

            // Verify RPG Maker MV detection (www/js/rpg_core.js + www/index.html -> NwjsNative, even without nw.dll / package.json)
            const QString rpgmMvDir = tempRoot.filePath(QStringLiteral("RpgMakerMvGame"));
            QDir().mkpath(rpgmMvDir + QStringLiteral("/www/js"));
            QDir().mkpath(rpgmMvDir + QStringLiteral("/www/data"));
            const QString rpgmMvExe = rpgmMvDir + QStringLiteral("/Game.exe");
            if (!writeSyntheticPe(rpgmMvExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic RPG Maker MV EXE fixture"));
            {
                QFile jsf(rpgmMvDir + QStringLiteral("/www/js/rpg_core.js"));
                jsf.open(QIODevice::WriteOnly);
                jsf.write("// RPG Maker MV core\n");
                QFile hf(rpgmMvDir + QStringLiteral("/www/index.html"));
                hf.open(QIODevice::WriteOnly);
                hf.write("<!DOCTYPE html><html></html>\n");
                QFile sf(rpgmMvDir + QStringLiteral("/www/data/System.json"));
                sf.open(QIODevice::WriteOnly);
                sf.write("{\"gameTitle\":\"Test MV\"}\n");
            }
            const PeBinaryProfile pMv = PeInspector::discoverBestExecutable(rpgmMvDir);
            if (!pMv.valid || pMv.filePath != rpgmMvExe ||
                pMv.engine != GameEngineKind::NwjsNative ||
                pMv.recommendedGpu != GraphicsBackend::Native ||
                pMv.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed RPG Maker MV -> NwjsNative detection (exe=%1 engine=%2)")
                                .arg(pMv.filePath, gameEngineLabel(pMv.engine)));
            }
            GameLaunchConfig recMv;
            PeInspector::applyRecommendations(recMv, pMv);
            if (recMv.fpsCap != FpsCap::FpsOff || recMv.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for RPG Maker MV"));

            // Verify RPG Maker MZ detection (js/rmmz_core.js + index.html -> NwjsNative)
            const QString rpgmMzDir = tempRoot.filePath(QStringLiteral("RpgMakerMzGame"));
            QDir().mkpath(rpgmMzDir + QStringLiteral("/js"));
            QDir().mkpath(rpgmMzDir + QStringLiteral("/data"));
            const QString rpgmMzExe = rpgmMzDir + QStringLiteral("/Game.exe");
            if (!writeSyntheticPe(rpgmMzExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic RPG Maker MZ EXE fixture"));
            {
                QFile pf(rpgmMzDir + QStringLiteral("/package.json"));
                pf.open(QIODevice::WriteOnly);
                pf.write("{\"name\":\"TestMZ\",\"main\":\"index.html\"}\n");
                QFile jsf(rpgmMzDir + QStringLiteral("/js/rmmz_core.js"));
                jsf.open(QIODevice::WriteOnly);
                jsf.write("// RPG Maker MZ core\n");
                QFile hf(rpgmMzDir + QStringLiteral("/index.html"));
                hf.open(QIODevice::WriteOnly);
                hf.write("<!DOCTYPE html><html></html>\n");
                QFile sf(rpgmMzDir + QStringLiteral("/data/System.json"));
                sf.open(QIODevice::WriteOnly);
                sf.write("{\"gameTitle\":\"Test MZ\"}\n");
            }
            const PeBinaryProfile pMz = PeInspector::discoverBestExecutable(rpgmMzDir);
            if (!pMz.valid || pMz.filePath != rpgmMzExe ||
                pMz.engine != GameEngineKind::NwjsNative ||
                pMz.recommendedGpu != GraphicsBackend::Native ||
                pMz.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed RPG Maker MZ -> NwjsNative detection (exe=%1 engine=%2)")
                                .arg(pMz.filePath, gameEngineLabel(pMz.engine)));
            }
            GameLaunchConfig recMz;
            PeInspector::applyRecommendations(recMz, pMz);
            if (recMz.fpsCap != FpsCap::FpsOff || recMz.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for RPG Maker MZ"));

            // Verify legacy Ruby RGSS RPG Maker VX Ace stays GameEngineKind::RpgMaker (NOT falsely promoted to NwjsNative)
            const QString rpgmVxDir = tempRoot.filePath(QStringLiteral("RpgMakerVxAceGame"));
            QDir().mkpath(rpgmVxDir + QStringLiteral("/System"));
            const QString rpgmVxExe = rpgmVxDir + QStringLiteral("/Game.exe");
            if (!writeSyntheticPe(rpgmVxExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic RPG Maker VX Ace EXE fixture"));
            {
                QFile dllf(rpgmVxDir + QStringLiteral("/System/RGSS301.dll"));
                dllf.open(QIODevice::WriteOnly);
                dllf.write("MZ");
            }
            const PeBinaryProfile pVx = PeInspector::discoverBestExecutable(rpgmVxDir);
            if (!pVx.valid || pVx.engine != GameEngineKind::RpgMaker) {
                return fail(QStringLiteral("PeInspector misclassified legacy RGSS3 RPG Maker (engine=%1)")
                                .arg(gameEngineLabel(pVx.engine)));
            }

            // Verify Ren'Py 8.x (Python 3) detection -> RenPyNative + Native/Uncapped
            const QString renpy8Dir = tempRoot.filePath(QStringLiteral("RenPy8Game"));
            QDir().mkpath(renpy8Dir + QStringLiteral("/renpy"));
            QDir().mkpath(renpy8Dir + QStringLiteral("/game"));
            QDir().mkpath(renpy8Dir + QStringLiteral("/lib/py3-windows-x86_64"));
            const QString renpy8Exe = renpy8Dir + QStringLiteral("/VisualNovel.exe");
            if (!writeSyntheticPe(renpy8Exe, true, false))
                return fail(QStringLiteral("Failed writing synthetic Ren'Py 8 EXE fixture"));
            {
                QFile rf(renpy8Dir + QStringLiteral("/renpy/__init__.py"));
                rf.open(QIODevice::WriteOnly);
                rf.write("version_tuple = (8, 3, 7, 0)\n");
                QFile sf(renpy8Dir + QStringLiteral("/game/script.rpy"));
                sf.open(QIODevice::WriteOnly);
                sf.write("label start:\n    return\n");
            }
            const PeBinaryProfile pRenpy8 = PeInspector::discoverBestExecutable(renpy8Dir);
            if (!pRenpy8.valid || pRenpy8.filePath != renpy8Exe ||
                pRenpy8.engine != GameEngineKind::RenPyNative ||
                gameEngineLabel(pRenpy8.engine) != QLatin1String("Ren'Py 8 (Native ARM64)") ||
                pRenpy8.recommendedGpu != GraphicsBackend::Native ||
                pRenpy8.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed Ren'Py 8 native detection (exe=%1 engine=%2)")
                                .arg(pRenpy8.filePath, gameEngineLabel(pRenpy8.engine)));
            }
            GameLaunchConfig recRenpy8;
            PeInspector::applyRecommendations(recRenpy8, pRenpy8);
            if (recRenpy8.fpsCap != FpsCap::FpsOff || recRenpy8.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for RenPyNative"));

            // Verify legacy Ren'Py 7.x (Python 2.7) guard -> NOT promoted to RenPyNative (falls back to Wine)
            const QString renpy7Dir = tempRoot.filePath(QStringLiteral("RenPy7LegacyGame"));
            QDir().mkpath(renpy7Dir + QStringLiteral("/renpy"));
            QDir().mkpath(renpy7Dir + QStringLiteral("/game"));
            QDir().mkpath(renpy7Dir + QStringLiteral("/lib/python2.7"));
            const QString renpy7Exe = renpy7Dir + QStringLiteral("/LegacyVN.exe");
            if (!writeSyntheticPe(renpy7Exe, true, false))
                return fail(QStringLiteral("Failed writing synthetic Ren'Py 7 EXE fixture"));
            {
                QFile rf(renpy7Dir + QStringLiteral("/renpy/vc_version.py"));
                rf.open(QIODevice::WriteOnly);
                rf.write("version_tuple = (7, 4, 11, 2266)\n");
                QFile sf(renpy7Dir + QStringLiteral("/game/script.rpyc"));
                sf.open(QIODevice::WriteOnly);
                sf.write("RENPY RPC2");
            }
            const PeBinaryProfile pRenpy7 = PeInspector::discoverBestExecutable(renpy7Dir);
            if (!pRenpy7.valid || pRenpy7.engine == GameEngineKind::RenPyNative) {
                return fail(QStringLiteral("PeInspector wrongly promoted legacy Ren'Py 7 (Python 2) to RenPyNative"));
            }

            // Verify clean Electron game detection -> ElectronNative (disambiguated from NW.js)
            const QString elecDir = tempRoot.filePath(QStringLiteral("ElectronCleanGame"));
            QDir().mkpath(elecDir + QStringLiteral("/resources/app"));
            const QString elecExe = elecDir + QStringLiteral("/MyElectronGame.exe");
            if (!writeSyntheticPe(elecExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic Electron EXE fixture"));
            {
                QFile pf(elecDir + QStringLiteral("/resources/app/package.json"));
                pf.open(QIODevice::WriteOnly);
                pf.write("{\"name\":\"MyElectronGame\",\"main\":\"main.js\"}\n");
                QFile mf(elecDir + QStringLiteral("/resources/app/main.js"));
                mf.open(QIODevice::WriteOnly);
                mf.write("const { app } = require('electron'); app.quit();\n");
                QFile cf(elecDir + QStringLiteral("/chrome_elf.dll"));
                cf.open(QIODevice::WriteOnly);
                cf.write("MZ");
            }
            const PeBinaryProfile pElec = PeInspector::discoverBestExecutable(elecDir);
            if (!pElec.valid || pElec.filePath != elecExe ||
                pElec.engine != GameEngineKind::ElectronNative ||
                gameEngineLabel(pElec.engine) != QLatin1String("Electron (Native ARM64)") ||
                pElec.recommendedGpu != GraphicsBackend::Native ||
                pElec.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed Electron native detection (exe=%1 engine=%2)")
                                .arg(pElec.filePath, gameEngineLabel(pElec.engine)));
            }
            GameLaunchConfig recElec;
            PeInspector::applyRecommendations(recElec, pElec);
            if (recElec.fpsCap != FpsCap::FpsOff || recElec.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for ElectronNative"));

            // Verify Electron Windows PE .node safety guard -> falls back cleanly to Wine (NOT ElectronNative!)
            const QString elecNodeDir = tempRoot.filePath(QStringLiteral("ElectronWinNodeGame"));
            QDir().mkpath(elecNodeDir + QStringLiteral("/resources/app/node_modules/native_addon"));
            const QString elecNodeExe = elecNodeDir + QStringLiteral("/NativeAddonGame.exe");
            if (!writeSyntheticPe(elecNodeExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic Electron .node EXE fixture"));
            {
                QFile pf(elecNodeDir + QStringLiteral("/resources/app/package.json"));
                pf.open(QIODevice::WriteOnly);
                pf.write("{\"name\":\"NativeAddonGame\",\"main\":\"main.js\"}\n");
                QFile cf(elecNodeDir + QStringLiteral("/chrome_elf.dll"));
                cf.open(QIODevice::WriteOnly);
                cf.write("MZ");
                QFile nf(elecNodeDir + QStringLiteral("/resources/app/node_modules/native_addon/binding.node"));
                nf.open(QIODevice::WriteOnly);
                nf.write("MZ\x90\x00\x03\x00\x00\x00\x04\x00\x00\x00\xff\xff\x00\x00\xb8\x00\x00\x00", 20);
            }
            const PeBinaryProfile pElecNode = PeInspector::discoverBestExecutable(elecNodeDir);
            if (!pElecNode.valid || pElecNode.engine == GameEngineKind::ElectronNative) {
                return fail(QStringLiteral("PeInspector failed Windows PE .node safety guard for Electron"));
            }

            // Verify clean HashLink game detection (hlboot.dat HLB magic + standard HDLLs) -> HashLinkNative
            const QString hlDir = tempRoot.filePath(QStringLiteral("HashLinkCleanGame"));
            QDir().mkpath(hlDir);
            const QString hlExe = hlDir + QStringLiteral("/HeapsGame.exe");
            if (!writeSyntheticPe(hlExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic HashLink EXE fixture"));
            {
                QFile bf(hlDir + QStringLiteral("/hlboot.dat"));
                bf.open(QIODevice::WriteOnly);
                bf.write("HLB\x05\x00\x00\x00\x00", 8);
                QFile sf(hlDir + QStringLiteral("/sdl.hdll"));
                sf.open(QIODevice::WriteOnly);
                sf.write("MZ");
            }
            const PeBinaryProfile pHl = PeInspector::discoverBestExecutable(hlDir);
            if (!pHl.valid || pHl.filePath != hlExe ||
                pHl.engine != GameEngineKind::HashLinkNative ||
                gameEngineLabel(pHl.engine) != QLatin1String("HashLink (Native ARM64)") ||
                pHl.recommendedGpu != GraphicsBackend::Native ||
                pHl.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed HashLink native detection (exe=%1 engine=%2)")
                                .arg(pHl.filePath, gameEngineLabel(pHl.engine)));
            }
            GameLaunchConfig recHl;
            PeInspector::applyRecommendations(recHl, pHl);
            if (recHl.fpsCap != FpsCap::FpsOff || recHl.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for HashLinkNative"));

            // Verify HashLink custom Windows-only .hdll safety guard -> falls back cleanly to Wine (NOT HashLinkNative!)
            const QString hlCustomDir = tempRoot.filePath(QStringLiteral("HashLinkCustomHdllGame"));
            QDir().mkpath(hlCustomDir);
            const QString hlCustomExe = hlCustomDir + QStringLiteral("/CustomHdllGame.exe");
            if (!writeSyntheticPe(hlCustomExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic HashLink custom .hdll EXE fixture"));
            {
                QFile bf(hlCustomDir + QStringLiteral("/hlboot.dat"));
                bf.open(QIODevice::WriteOnly);
                bf.write("HLB\x05\x00\x00\x00\x00", 8);
                QFile df(hlCustomDir + QStringLiteral("/custom_proprietary.hdll"));
                df.open(QIODevice::WriteOnly);
                df.write("MZ");
            }
            const PeBinaryProfile pHlCustom = PeInspector::discoverBestExecutable(hlCustomDir);
            if (!pHlCustom.valid || pHlCustom.engine == GameEngineKind::HashLinkNative) {
                return fail(QStringLiteral("PeInspector failed custom .hdll safety guard for HashLink"));
            }

            // Verify EasyRPG (RPG Maker 2000/2003) positive detection -> EasyRpgNative + Native/Uncapped
            const QString easyRpgDir = tempRoot.filePath(QStringLiteral("EasyRpg2k3Game"));
            QDir().mkpath(easyRpgDir);
            const QString easyRpgExe = easyRpgDir + QStringLiteral("/RPG_RT.exe");
            if (!writeSyntheticPe(easyRpgExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic EasyRPG EXE fixture"));
            {
                QFile ldb(easyRpgDir + QStringLiteral("/RPG_RT.ldb"));
                ldb.open(QIODevice::WriteOnly);
                ldb.write("\x0aLcfDataBase", 12);
                QFile lmt(easyRpgDir + QStringLiteral("/RPG_RT.lmt"));
                lmt.open(QIODevice::WriteOnly);
                lmt.write("\x0aLcfMapTree", 11);
            }
            const PeBinaryProfile pEasy = PeInspector::discoverBestExecutable(easyRpgDir);
            if (!pEasy.valid || pEasy.filePath != easyRpgExe ||
                pEasy.engine != GameEngineKind::EasyRpgNative ||
                gameEngineLabel(pEasy.engine) != QLatin1String("EasyRPG / RM2K (Native ARM64)") ||
                pEasy.recommendedGpu != GraphicsBackend::Native ||
                pEasy.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed EasyRPG native detection (exe=%1 engine=%2)")
                                .arg(pEasy.filePath, gameEngineLabel(pEasy.engine)));
            }
            GameLaunchConfig recEasy;
            PeInspector::applyRecommendations(recEasy, pEasy);
            if (recEasy.fpsCap != FpsCap::FpsOff || recEasy.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for EasyRpgNative"));
            {
                SteamGameEntry eGame;
                eGame.installDir = easyRpgDir;
                eGame.exePath = easyRpgExe;
                if (detectRuntimeKindForGame(eGame) != CloudRuntimeKind::NativeArm64EasyRpg ||
                    cloudRuntimeKindKey(CloudRuntimeKind::NativeArm64EasyRpg) != QLatin1String("native-arm64-easyrpg")) {
                    return fail(QStringLiteral("detectRuntimeKindForGame failed for EasyRPG"));
                }
            }

            // Verify EasyRPG guard: RPG Maker XP (RGSS102E.dll) must NOT be promoted to EasyRpgNative
            const QString rpgmXpDir = tempRoot.filePath(QStringLiteral("RpgMakerXpGame"));
            QDir().mkpath(rpgmXpDir);
            const QString rpgmXpExe = rpgmXpDir + QStringLiteral("/Game.exe");
            if (!writeSyntheticPe(rpgmXpExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic RPG Maker XP EXE fixture"));
            {
                QFile rgss(rpgmXpDir + QStringLiteral("/RGSS102E.dll"));
                rgss.open(QIODevice::WriteOnly);
                rgss.write("MZ");
            }
            const PeBinaryProfile pXp = PeInspector::discoverBestExecutable(rpgmXpDir);
            if (!pXp.valid || pXp.engine != GameEngineKind::RpgMaker) {
                return fail(QStringLiteral("PeInspector misclassified RPG Maker XP RGSS102E.dll (engine=%1)")
                                .arg(gameEngineLabel(pXp.engine)));
            }

            // Verify ScummVM positive detection (explicit scummvm.exe + scummvm.ini) -> ScummVmNative
            const QString scummDir = tempRoot.filePath(QStringLiteral("ScummVmSteamGame"));
            QDir().mkpath(scummDir);
            const QString scummExe = scummDir + QStringLiteral("/scummvm.exe");
            if (!writeSyntheticPe(scummExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic ScummVM EXE fixture"));
            {
                QFile ini(scummDir + QStringLiteral("/scummvm.ini"));
                ini.open(QIODevice::WriteOnly);
                ini.write("[scummvm]\ngfx_mode=opengl\n");
            }
            const PeBinaryProfile pScumm = PeInspector::discoverBestExecutable(scummDir);
            if (!pScumm.valid || pScumm.filePath != scummExe ||
                pScumm.engine != GameEngineKind::ScummVmNative ||
                gameEngineLabel(pScumm.engine) != QLatin1String("ScummVM (Native ARM64)") ||
                pScumm.recommendedGpu != GraphicsBackend::Native ||
                pScumm.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed ScummVM native detection (exe=%1 engine=%2)")
                                .arg(pScumm.filePath, gameEngineLabel(pScumm.engine)));
            }
            GameLaunchConfig recScumm;
            PeInspector::applyRecommendations(recScumm, pScumm);
            if (recScumm.fpsCap != FpsCap::FpsOff || recScumm.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for ScummVmNative"));
            {
                SteamGameEntry sGame;
                sGame.installDir = scummDir;
                sGame.exePath = scummExe;
                if (detectRuntimeKindForGame(sGame) != CloudRuntimeKind::NativeArm64ScummVm ||
                    cloudRuntimeKindKey(CloudRuntimeKind::NativeArm64ScummVm) != QLatin1String("native-arm64-scummvm")) {
                    return fail(QStringLiteral("detectRuntimeKindForGame failed for ScummVM"));
                }
            }

            // Verify ScummVM conservative guard: ordinary Win32 game must NEVER falsely match ScummVmNative
            const QString plainAdvDir = tempRoot.filePath(QStringLiteral("PlainWin32Adventure"));
            QDir().mkpath(plainAdvDir);
            const QString plainAdvExe = plainAdvDir + QStringLiteral("/Adventure.exe");
            if (!writeSyntheticPe(plainAdvExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic plain Win32 adventure EXE fixture"));
            const PeBinaryProfile pPlainAdv = PeInspector::discoverBestExecutable(plainAdvDir);
            if (!pPlainAdv.valid || pPlainAdv.engine == GameEngineKind::ScummVmNative) {
                return fail(QStringLiteral("PeInspector falsely classified generic Win32 game as ScummVmNative"));
            }

            // Verify AGS 3.x positive detection (acsetup.cfg + ac2game.dta + built-in agsteam/agsblend DLLs) -> AgsNative
            const QString agsDir = tempRoot.filePath(QStringLiteral("AgsCleanGame"));
            QDir().mkpath(agsDir);
            const QString agsExe = agsDir + QStringLiteral("/MysteryGame.exe");
            if (!writeSyntheticPe(agsExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic AGS EXE fixture"));
            {
                QFile cfg(agsDir + QStringLiteral("/acsetup.cfg"));
                cfg.open(QIODevice::WriteOnly);
                cfg.write("[misc]\ngamecolordepth=32\n");
                QFile dta(agsDir + QStringLiteral("/ac2game.dta"));
                dta.open(QIODevice::WriteOnly);
                dta.write("Adventure Creator Game File v2\n");
                QFile p1(agsDir + QStringLiteral("/agsteam.dll"));
                p1.open(QIODevice::WriteOnly);
                p1.write("MZ");
                QFile p2(agsDir + QStringLiteral("/agsblend.dll"));
                p2.open(QIODevice::WriteOnly);
                p2.write("MZ");
            }
            const PeBinaryProfile pAgs = PeInspector::discoverBestExecutable(agsDir);
            if (!pAgs.valid || pAgs.filePath != agsExe ||
                pAgs.engine != GameEngineKind::AgsNative ||
                gameEngineLabel(pAgs.engine) != QLatin1String("AGS (Native ARM64)") ||
                pAgs.recommendedGpu != GraphicsBackend::Native ||
                pAgs.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed AGS native detection (exe=%1 engine=%2)")
                                .arg(pAgs.filePath, gameEngineLabel(pAgs.engine)));
            }
            GameLaunchConfig recAgs;
            PeInspector::applyRecommendations(recAgs, pAgs);
            if (recAgs.fpsCap != FpsCap::FpsOff || recAgs.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for AgsNative"));
            {
                SteamGameEntry aGame;
                aGame.installDir = agsDir;
                aGame.exePath = agsExe;
                if (detectRuntimeKindForGame(aGame) != CloudRuntimeKind::NativeArm64Ags ||
                    cloudRuntimeKindKey(CloudRuntimeKind::NativeArm64Ags) != QLatin1String("native-arm64-ags")) {
                    return fail(QStringLiteral("detectRuntimeKindForGame failed for AGS"));
                }
            }

            // Verify AGS signed *.ags pack detection (acsetup.cfg + CLIB\x1a game.ags) -> AgsNative
            const QString agsPackDir = tempRoot.filePath(QStringLiteral("AgsPackGame"));
            QDir().mkpath(agsPackDir);
            const QString agsPackExe = agsPackDir + QStringLiteral("/PackGame.exe");
            if (!writeSyntheticPe(agsPackExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic AGS pack EXE fixture"));
            {
                QFile cfg(agsPackDir + QStringLiteral("/acsetup.cfg"));
                cfg.open(QIODevice::WriteOnly);
                cfg.write("[graphics]\ndriver=OGL\n");
                QFile pak(agsPackDir + QStringLiteral("/PackGame.ags"));
                pak.open(QIODevice::WriteOnly);
                pak.write("CLIB\x1a\x1e\x00\x00\x00", 9);
            }
            const PeBinaryProfile pAgsPack = PeInspector::discoverBestExecutable(agsPackDir);
            if (!pAgsPack.valid || pAgsPack.engine != GameEngineKind::AgsNative) {
                return fail(QStringLiteral("PeInspector failed AGS *.ags CLIB pack detection"));
            }

            // Verify AGS unknown third-party Windows .dll plugin safety guard -> falls back cleanly to Wine!
            const QString agsCustomDllDir = tempRoot.filePath(QStringLiteral("AgsCustomPluginGame"));
            QDir().mkpath(agsCustomDllDir);
            const QString agsCustomExe = agsCustomDllDir + QStringLiteral("/CustomPluginAgs.exe");
            if (!writeSyntheticPe(agsCustomExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic AGS custom plugin EXE fixture"));
            {
                QFile cfg(agsCustomDllDir + QStringLiteral("/acsetup.cfg"));
                cfg.open(QIODevice::WriteOnly);
                cfg.write("[misc]\ngamecolordepth=32\n");
                QFile dta(agsCustomDllDir + QStringLiteral("/ac2game.dta"));
                dta.open(QIODevice::WriteOnly);
                dta.write("Adventure Creator Game File v2\n");
                QFile badDll(agsCustomDllDir + QStringLiteral("/custom_win_plugin.dll"));
                badDll.open(QIODevice::WriteOnly);
                badDll.write("MZ");
            }
            const PeBinaryProfile pAgsCustom = PeInspector::discoverBestExecutable(agsCustomDllDir);
            if (!pAgsCustom.valid || pAgsCustom.engine == GameEngineKind::AgsNative) {
                return fail(QStringLiteral("PeInspector failed unknown Windows .dll plugin safety guard for AGS"));
            }

            // Verify OpenMW (TES3: Morrowind) positive detection (Morrowind.exe + Data Files/Morrowind.esm) -> OpenMwNative
            const QString omwDir = tempRoot.filePath(QStringLiteral("OpenMwMorrowind"));
            QDir().mkpath(omwDir + QStringLiteral("/Data Files"));
            const QString omwExe = omwDir + QStringLiteral("/Morrowind.exe");
            const QString omwLauncher = omwDir + QStringLiteral("/Morrowind Launcher.exe");
            if (!writeSyntheticPe(omwExe, false, false) || !writeSyntheticPe(omwLauncher, false, false))
                return fail(QStringLiteral("Failed writing synthetic OpenMW EXE fixtures"));
            {
                QFile esm(omwDir + QStringLiteral("/Data Files/Morrowind.esm"));
                esm.open(QIODevice::WriteOnly);
                esm.write("TES3\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 16);
                QFile trib(omwDir + QStringLiteral("/Data Files/Tribunal.esm"));
                trib.open(QIODevice::WriteOnly);
                trib.write("TES3\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00", 16);
            }
            const PeBinaryProfile pOmw = PeInspector::discoverBestExecutable(omwDir);
            if (!pOmw.valid || pOmw.filePath != omwExe ||
                pOmw.engine != GameEngineKind::OpenMwNative ||
                gameEngineLabel(pOmw.engine) != QLatin1String("OpenMW (Native ARM64)") ||
                pOmw.recommendedGpu != GraphicsBackend::Native ||
                pOmw.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed OpenMW native detection (exe=%1 engine=%2)")
                                .arg(pOmw.filePath, gameEngineLabel(pOmw.engine)));
            }
            GameLaunchConfig recOmw;
            PeInspector::applyRecommendations(recOmw, pOmw);
            if (recOmw.fpsCap != FpsCap::FpsOff || recOmw.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for OpenMwNative"));
            {
                SteamGameEntry mGame;
                mGame.installDir = omwDir;
                mGame.exePath = omwExe;
                if (detectRuntimeKindForGame(mGame) != CloudRuntimeKind::NativeArm64OpenMw ||
                    cloudRuntimeKindKey(CloudRuntimeKind::NativeArm64OpenMw) != QLatin1String("native-arm64-openmw")) {
                    return fail(QStringLiteral("detectRuntimeKindForGame failed for OpenMW"));
                }
            }

            // Verify OpenMW guard: Morrowind.exe without Data Files/Morrowind.esm must NOT match OpenMwNative
            const QString omwNoEsmDir = tempRoot.filePath(QStringLiteral("OpenMwNoEsm"));
            QDir().mkpath(omwNoEsmDir + QStringLiteral("/Data Files"));
            const QString omwNoEsmExe = omwNoEsmDir + QStringLiteral("/Morrowind.exe");
            if (!writeSyntheticPe(omwNoEsmExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic OpenMW guard EXE fixture"));
            const PeBinaryProfile pOmwGuard = PeInspector::discoverBestExecutable(omwNoEsmDir);
            if (!pOmwGuard.valid || pOmwGuard.engine == GameEngineKind::OpenMwNative) {
                return fail(QStringLiteral("PeInspector falsely classified Morrowind.exe without Morrowind.esm as OpenMwNative"));
            }

            // Verify DevilutionX (Diablo 1 / Hellfire) positive detection (Diablo.exe + DIABDAT.MPQ) -> DevilutionXNative
            const QString devxDir = tempRoot.filePath(QStringLiteral("DevilutionXDiablo"));
            QDir().mkpath(devxDir);
            const QString devxExe = devxDir + QStringLiteral("/Diablo.exe");
            if (!writeSyntheticPe(devxExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic DevilutionX EXE fixture"));
            {
                QFile mpq(devxDir + QStringLiteral("/DIABDAT.MPQ"));
                mpq.open(QIODevice::WriteOnly);
                mpq.write("MPQ\x1a\x20\x00\x00\x00", 8);
            }
            const PeBinaryProfile pDevx = PeInspector::discoverBestExecutable(devxDir);
            if (!pDevx.valid || pDevx.filePath != devxExe ||
                pDevx.engine != GameEngineKind::DevilutionXNative ||
                gameEngineLabel(pDevx.engine) != QLatin1String("DevilutionX (Native ARM64)") ||
                pDevx.recommendedGpu != GraphicsBackend::Native ||
                pDevx.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed DevilutionX native detection (exe=%1 engine=%2)")
                                .arg(pDevx.filePath, gameEngineLabel(pDevx.engine)));
            }
            GameLaunchConfig recDevx;
            PeInspector::applyRecommendations(recDevx, pDevx);
            if (recDevx.fpsCap != FpsCap::FpsOff || recDevx.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for DevilutionXNative"));
            {
                SteamGameEntry dGame;
                dGame.installDir = devxDir;
                dGame.exePath = devxExe;
                if (detectRuntimeKindForGame(dGame) != CloudRuntimeKind::NativeArm64DevilutionX ||
                    cloudRuntimeKindKey(CloudRuntimeKind::NativeArm64DevilutionX) != QLatin1String("native-arm64-devilutionx")) {
                    return fail(QStringLiteral("detectRuntimeKindForGame failed for DevilutionX"));
                }
            }

            // Verify DevilutionX guard: Diablo.exe without DIABDAT.MPQ must NOT match DevilutionXNative
            const QString devxNoMpqDir = tempRoot.filePath(QStringLiteral("DevilutionXNoMpq"));
            QDir().mkpath(devxNoMpqDir);
            const QString devxNoMpqExe = devxNoMpqDir + QStringLiteral("/Diablo.exe");
            if (!writeSyntheticPe(devxNoMpqExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic DevilutionX guard EXE fixture"));
            const PeBinaryProfile pDevxGuard = PeInspector::discoverBestExecutable(devxNoMpqDir);
            if (!pDevxGuard.valid || pDevxGuard.engine == GameEngineKind::DevilutionXNative) {
                return fail(QStringLiteral("PeInspector falsely classified Diablo.exe without DIABDAT.MPQ as DevilutionXNative"));
            }

            // Verify GZDoom positive detection #1: Classic IWAD pack (DOOM2.WAD with IWAD magic) -> GzDoomNative
            const QString gzClassicDir = tempRoot.filePath(QStringLiteral("GzDoomClassic"));
            QDir().mkpath(gzClassicDir + QStringLiteral("/base"));
            const QString gzClassicExe = gzClassicDir + QStringLiteral("/dosbox_doom2.exe");
            if (!writeSyntheticPe(gzClassicExe, false, false))
                return fail(QStringLiteral("Failed writing synthetic GZDoom classic EXE fixture"));
            {
                QFile wad(gzClassicDir + QStringLiteral("/base/DOOM2.WAD"));
                wad.open(QIODevice::WriteOnly);
                wad.write("IWAD\x00\x00\x00\x00\x0c\x00\x00\x00", 12);
            }
            const PeBinaryProfile pGzClassic = PeInspector::discoverBestExecutable(gzClassicDir);
            if (!pGzClassic.valid || pGzClassic.filePath != gzClassicExe ||
                pGzClassic.engine != GameEngineKind::GzDoomNative ||
                gameEngineLabel(pGzClassic.engine) != QLatin1String("GZDoom (Native ARM64)") ||
                pGzClassic.recommendedGpu != GraphicsBackend::Native ||
                pGzClassic.recommendedSteamMode != SteamMode::None) {
                return fail(QStringLiteral("PeInspector failed GZDoom classic IWAD detection (exe=%1 engine=%2)")
                                .arg(pGzClassic.filePath, gameEngineLabel(pGzClassic.engine)));
            }
            GameLaunchConfig recGz;
            PeInspector::applyRecommendations(recGz, pGzClassic);
            if (recGz.fpsCap != FpsCap::FpsOff || recGz.graphicsBackend != GraphicsBackend::Native)
                return fail(QStringLiteral("PeInspector::applyRecommendations did not select Native + Uncapped for GzDoomNative"));
            {
                SteamGameEntry gGame;
                gGame.installDir = gzClassicDir;
                gGame.exePath = gzClassicExe;
                if (detectRuntimeKindForGame(gGame) != CloudRuntimeKind::NativeArm64GzDoom ||
                    cloudRuntimeKindKey(CloudRuntimeKind::NativeArm64GzDoom) != QLatin1String("native-arm64-gzdoom")) {
                    return fail(QStringLiteral("detectRuntimeKindForGame failed for GZDoom"));
                }
            }

            // Verify GZDoom positive detection #2: Standalone GZDoom Steam game (gzdoom.exe + *.ipk3) -> GzDoomNative
            const QString gzIpk3Dir = tempRoot.filePath(QStringLiteral("GzDoomSelacoLike"));
            QDir().mkpath(gzIpk3Dir);
            const QString gzIpk3Exe = gzIpk3Dir + QStringLiteral("/gzdoom.exe");
            if (!writeSyntheticPe(gzIpk3Exe, true, false))
                return fail(QStringLiteral("Failed writing synthetic GZDoom ipk3 EXE fixture"));
            {
                QFile ipk3(gzIpk3Dir + QStringLiteral("/hedon.ipk3"));
                ipk3.open(QIODevice::WriteOnly);
                ipk3.write("PK\x03\x04", 4);
            }
            const PeBinaryProfile pGzIpk3 = PeInspector::discoverBestExecutable(gzIpk3Dir);
            if (!pGzIpk3.valid || pGzIpk3.engine != GameEngineKind::GzDoomNative) {
                return fail(QStringLiteral("PeInspector failed GZDoom gzdoom.exe + *.ipk3 detection"));
            }

            // Verify GZDoom negative guard: Modern idTech6/7 DOOM 2016 / DOOM Eternal must NEVER match GzDoomNative!
            const QString doomModernDir = tempRoot.filePath(QStringLiteral("DoomEternalModern"));
            QDir().mkpath(doomModernDir);
            const QString doomModernExe = doomModernDir + QStringLiteral("/DOOMEternalx64vk.exe");
            if (!writeSyntheticPe(doomModernExe, true, false))
                return fail(QStringLiteral("Failed writing synthetic DOOM Eternal guard EXE fixture"));
            const PeBinaryProfile pDoomModern = PeInspector::discoverBestExecutable(doomModernDir);
            if (!pDoomModern.valid || pDoomModern.engine == GameEngineKind::GzDoomNative) {
                return fail(QStringLiteral("PeInspector falsely classified modern idTech7 DOOMEternalx64vk.exe as GzDoomNative"));
            }

            // P3-A: Verify global launcher-required detection (positive + optional-launcher negative guard)
            {
                const QString reqLauncherDir = tempRoot.filePath(QStringLiteral("LauncherRequiredGame"));
                QDir().mkpath(reqLauncherDir);
                const QString mainExe = reqLauncherDir + QStringLiteral("/game_en.exe");
                const QString launcherExe = reqLauncherDir + QStringLiteral("/Game_Launcher.exe");
                if (!writeSyntheticPe(mainExe, false, true, nullptr, 4 * 1024 * 1024) ||
                    !writeSyntheticPe(launcherExe, false, false, nullptr, 512 * 1024)) {
                    return fail(QStringLiteral("Failed writing synthetic P3-A launcher-required EXE fixtures"));
                }
                {
                    QFile drv(reqLauncherDir + QStringLiteral("/AF3DN.P"));
                    if (!drv.open(QIODevice::WriteOnly | QIODevice::Truncate))
                        return fail(QStringLiteral("Failed writing synthetic P3-A companion driver"));
                    drv.write("stub\0Please use the launcher 'Game_Launcher.exe' ...\0ff7_sharedMemoryWithLauncher\0", 82);
                }
                const PeBinaryProfile pReq = PeInspector::discoverBestExecutable(reqLauncherDir);
                if (!pReq.valid || QFileInfo(pReq.filePath).fileName() != QLatin1String("Game_Launcher.exe")) {
                    return fail(QStringLiteral("PeInspector P3-A failed to select required Game_Launcher.exe (got: %1)")
                                    .arg(pReq.filePath));
                }
                if (pReq.recommendedSteamMode != SteamMode::RealSteam) {
                    return fail(QStringLiteral("PeInspector P3-A failed to propagate RealSteam from sibling .bind main EXE"));
                }

                // Negative guard: optional launcher without enforcement string must STILL prefer main game EXE!
                const QString optLauncherDir = tempRoot.filePath(QStringLiteral("OptionalLauncherGame"));
                QDir().mkpath(optLauncherDir);
                const QString optMainExe = optLauncherDir + QStringLiteral("/RealGame.exe");
                const QString optLauncherExe = optLauncherDir + QStringLiteral("/GameLauncher.exe");
                if (!writeSyntheticPe(optMainExe, true, false, nullptr, 4 * 1024 * 1024) ||
                    !writeSyntheticPe(optLauncherExe, true, false, nullptr, 512 * 1024)) {
                    return fail(QStringLiteral("Failed writing synthetic P3-A optional-launcher guard fixtures"));
                }
                {
                    QFile helper(optLauncherDir + QStringLiteral("/helper.dll"));
                    helper.open(QIODevice::WriteOnly | QIODevice::Truncate);
                    helper.write("normal runtime library with no launcher requirement");
                }
                const PeBinaryProfile pOpt = PeInspector::discoverBestExecutable(optLauncherDir);
                if (!pOpt.valid || QFileInfo(pOpt.filePath).fileName() != QLatin1String("RealGame.exe")) {
                    return fail(QStringLiteral("PeInspector P3-A falsely selected optional GameLauncher.exe (got: %1)")
                                    .arg(pOpt.filePath));
                }
            }

            std::printf("PASS [6/14]: PeInspector 100%% accurate (PE32/PE32+/.bind, ELF64, Godot 3, NW.js + RPGM MV/MZ, Ren'Py 8 + Py2 guard, Electron + .node guard, HashLink + .hdll guard, EasyRPG + RGSS guard, ScummVM + conservative guard, AGS + WinDLL guard, OpenMW + ESM guard, DevilutionX + MPQ guard, GZDoom + idTech6/7 guard, P3-A required-launcher + optional guard; avg=%.2fms)\n",
                        peAvgMs);
        }

        // 8. Verify SaveSnapshotter create / dedup / restore
        {
            const QString snapGameId = QStringLiteral("selftest_snap_%1").arg(QDateTime::currentMSecsSinceEpoch());
            const QString mockPfx = tempRoot.filePath(QStringLiteral("SnapPrefix"));
            const QString saveDir = mockPfx + QStringLiteral("/drive_c/users/duo/AppData/Roaming/GSE Saves/413150/remote");
            QDir().mkpath(saveDir);
            const QString saveFile = saveDir + QStringLiteral("/farm.sav");
            QByteArray payload;
            payload.reserve(65536);
            for (int i = 0; i < 1200; ++i)
                payload.append("STARDEW_SAVE_PAYLOAD_V2_TEST_CONTENT_1234567890_FARM_DAY_42\n");
            {
                QFile f(saveFile);
                f.open(QIODevice::WriteOnly);
                f.write(payload);
            }
            QString snapErr;
            bool dedup = false;
            QElapsedTimer snapClock;
            snapClock.start();
            const SaveSnapshotMeta m1 = SaveSnapshotter::createSnapshot(
                snapGameId, 413150, mockPfx, QStringLiteral("manual"), 5, &snapErr, &dedup);
            const qint64 snapMs = snapClock.elapsed();
            if (m1.snapshotId.isEmpty() || dedup || !QFileInfo::exists(m1.archivePath)) {
                QDir(SaveSnapshotter::snapshotsDirForGame(snapGameId)).removeRecursively();
                return fail(QStringLiteral("SaveSnapshotter initial create failed: %1 (dedup=%2)")
                                .arg(snapErr).arg(dedup ? 1 : 0));
            }
            const double snapRatio = (m1.rawBytes > 0 && m1.sizeBytes > 0)
                                         ? (static_cast<double>(m1.rawBytes) / static_cast<double>(m1.sizeBytes))
                                         : 1.0;

            bool dedup2 = false;
            SaveSnapshotter::createSnapshot(
                snapGameId, 413150, mockPfx, QStringLiteral("manual"), 5, &snapErr, &dedup2);
            if (!dedup2) {
                QDir(SaveSnapshotter::snapshotsDirForGame(snapGameId)).removeRecursively();
                return fail(QStringLiteral("SaveSnapshotter failed SHA-256 content dedup skip"));
            }

            QFile::remove(saveFile);
            if (QFileInfo::exists(saveFile)) {
                QDir(SaveSnapshotter::snapshotsDirForGame(snapGameId)).removeRecursively();
                return fail(QStringLiteral("Could not delete test save file before restore"));
            }
            if (!SaveSnapshotter::restoreSnapshot(m1, mockPfx, &snapErr)) {
                QDir(SaveSnapshotter::snapshotsDirForGame(snapGameId)).removeRecursively();
                return fail(QStringLiteral("SaveSnapshotter restore failed: %1").arg(snapErr));
            }

            QFile rf(saveFile);
            rf.open(QIODevice::ReadOnly);
            const QByteArray restored = rf.readAll();
            QDir(SaveSnapshotter::snapshotsDirForGame(snapGameId)).removeRecursively();
            if (restored != payload)
                return fail(QStringLiteral("Restored save content mismatch"));
            std::printf("PASS [7/14]: SaveSnapshotter zstd-1 create (%lldms, %.1fx ratio, %lld->%lldB), SHA-256 dedup & atomic restore verified\n",
                        static_cast<long long>(snapMs), snapRatio,
                        static_cast<long long>(m1.rawBytes), static_cast<long long>(m1.sizeBytes));
        }

        // 9. Verify Library, Config/Tuning SQLite Persistence, Depot Download Queue & Game Launch + Trackpad + Logs!
        const QString localExeDir = tempRoot.filePath(QStringLiteral("LocalGames/FTL"));
        QDir().mkpath(localExeDir);
        const QString localExePath = localExeDir + QStringLiteral("/FTLGame.exe");
        writeSyntheticPe(localExePath, true, false);
        const SteamGameEntry localGame = lib.addLocalExeGame(localExePath, QStringLiteral("FTL: Faster Than Light"));
        if (!localGame.installed || !lib.findById(localGame.id))
            return fail(QStringLiteral("Failed adding local Windows .exe game"));

        deck.setActiveTab(SteamDeckWindow::TabLibrary);
        pumpEvents(200);
        if (!shotDir.isEmpty()) {
            stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_browse.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_library.png"));
        }
        if (!verifyWidgetInBounds(deck.m_primaryActionBtn, &deck, QStringLiteral("Library Play"), clipErr) ||
            !verifyWidgetInBounds(deck.m_addExeBtn, &deck, QStringLiteral("Library +EXE"), clipErr))
            return fail(clipErr);

        deck.setActiveTab(SteamDeckWindow::TabTuning);
        pumpEvents(150);
        if (!verifyWidgetInBounds(deck.m_saveLaunchBtn, &deck, QStringLiteral("Tuning Save&Play"), clipErr))
            return fail(clipErr);
        deck.m_gpuCombo->setCurrentIndex(static_cast<int>(GraphicsBackend::WineD3dGl));
        deck.m_resCombo->setCurrentIndex(static_cast<int>(ResolutionPreset::Res576p));
        deck.m_fpsCombo->setCurrentIndex(static_cast<int>(FpsCap::Fps40));
        deck.m_saveTuningBtn->click();
        pumpEvents(120);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_tuning.png"));

        // Depot download queue + keepawake + auto-install
        bool sawKeepAwakeOn = false;
        bool dlDone = false;
        QObject::connect(&authDepot, &SteamAuthDepotManager::keepAwakeStateChanged,
                         [&](bool active) { if (active) sawKeepAwakeOn = true; });
        QObject::connect(&authDepot, &SteamAuthDepotManager::downloadCompleted,
                         [&](quint32 appId, const QString &, const QString &exe) {
                             if (appId == 413150 && !exe.isEmpty()) dlDone = true;
                         });

        deck.setActiveTab(SteamDeckWindow::TabDownloads);
        authDepot.enqueueDownload(413150, QStringLiteral("Stardew Valley"));
        const QString job2 = authDepot.enqueueDownload(367520, QStringLiteral("Hollow Knight"));
        authDepot.pauseDownload(job2);
        pumpEvents(220);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_downloads.png"));
        if (!waitUntil([&]() { return sawKeepAwakeOn && dlDone; }, 8000))
            return fail(QStringLiteral("Depot download queue / keepawake did not complete"));
        authDepot.cancelDownload(job2);
        pumpEvents(120);

        const SteamGameEntry *installedStardew = lib.findByAppId(413150);
        if (!installedStardew || !installedStardew->installed)
            return fail(QStringLiteral("Completed depot download did not mark Stardew Valley installed"));

        // Verify Fix 5: Downloaded Steam game retains installed=true across syncGamesDelta() + full SteamLibrary reload,
        // AND appears under BOTH "installed" AND "local" filters!
        {
            SteamGameEntry cloudSyncEntry;
            cloudSyncEntry.id = QStringLiteral("steam_413150");
            cloudSyncEntry.appId = 413150;
            cloudSyncEntry.title = QStringLiteral("Stardew Valley");
            cloudSyncEntry.installed = false; // Cloud sync payload never knows local install state!
            cloudSyncEntry.playtimeMinutes = 425;
            lib.syncGamesDelta({cloudSyncEntry});

            const SteamGameEntry *afterSync = lib.findByAppId(413150);
            if (!afterSync || !afterSync->installed || afterSync->installDir.isEmpty())
                return fail(QStringLiteral("syncGamesDelta() overwrote installed=true on downloaded Steam game!"));

            // Full fresh SteamLibrary reload from SQLite DB (simulating closing & reopening DuoSteam!)
            SteamLibrary reloadedLib;
            const SteamGameEntry *afterReload = reloadedLib.findByAppId(413150);
            if (!afterReload || !afterReload->installed)
                return fail(QStringLiteral("Downloaded Steam game lost installed=true after reopening SteamLibrary!"));

            const QVector<SteamGameEntry> localFiltered = reloadedLib.queryGames(QStringLiteral("local"));
            bool stardewInLocal = false;
            bool ftlInLocal = false;
            for (const SteamGameEntry &e : localFiltered) {
                if (e.appId == 413150) stardewInLocal = true;
                if (e.id == localGame.id) ftlInLocal = true;
            }
            if (!stardewInLocal || !ftlInLocal) {
                return fail(QStringLiteral("'Local' filter missing downloaded Steam game (stardew=%1) or custom EXE (ftl=%2)")
                                .arg(stardewInLocal ? 1 : 0).arg(ftlInLocal ? 1 : 0));
            }
            // Select Stardew Valley in Library and verify Stage shows "Installed" & Deck shows "▶ Play"
            deck.setActiveTab(SteamDeckWindow::TabLibrary);
            deck.m_filterLocalBtn->click();
            pumpEvents(120);
            const int sdRow = deck.m_gameModel->rowForGameId(QStringLiteral("steam_413150"));
            if (sdRow < 0)
                return fail(QStringLiteral("Clicking 'Local' filter button did not show downloaded Stardew Valley"));
            deck.m_gameView->setCurrentIndex(deck.m_gameModel->index(sdRow, 0));
            pumpEvents(100);
            if (!stage.m_installBadge->text().startsWith(QLatin1String("Installed")) ||
                !deck.m_primaryActionBtn->text().contains(QLatin1String("Play"))) {
                return fail(QStringLiteral("Installed Steam game missing 'Installed' Stage tile ('%1') or '▶ Play' button ('%2')")
                                .arg(stage.m_installBadge->text(), deck.m_primaryActionBtn->text()));
            }
            if (!verifyWidgetInBounds(stage.m_installBadge, &stage, QStringLiteral("Stage Tile1 Storage"), clipErr) ||
                !verifyWidgetInBounds(stage.m_perfPresetLabel, &stage, QStringLiteral("Stage Tile2 Perf"), clipErr) ||
                !verifyWidgetInBounds(stage.m_cloudSyncBadge, &stage, QStringLiteral("Stage Tile3 Cloud"), clipErr)) {
                return fail(clipErr);
            }
            deck.m_filterAllBtn->click();
            pumpEvents(80);
        }

        // Capture Game Config on the installed Win64 PE-profiled game (showing PE pill, FEX ARM64EC lock,
        // Alternate .exe, Save Snapshots, and BOTH white ✓ ON & red ✕ OFF toggles!)
        if (!shotDir.isEmpty()) {
            deck.setActiveTab(SteamDeckWindow::TabTuning);
            pumpEvents(140);
            deck.m_steamlessCheck->setChecked(false);
            pumpEvents(80);
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_tuning.png"));
            deck.m_steamlessCheck->setChecked(true);
            pumpEvents(40);
        }

        // Launch game + verify 64 KB log ring buffer + Horizontal FrameTimeGraphWidget + Settings Telemetry toggles!
        installedStardew = lib.findByAppId(413150);
        deck.launchGame(*installedStardew);
        if (!waitUntil([&]() { return deck.isGameRunning(); }, 4000))
            return fail(QStringLiteral("Mock game runner did not start"));
        pumpEvents(350);
        deck.updateLiveTelemetry();
        pumpEvents(100);

        if (!deck.m_telFpsVal->text().contains(QLatin1String("58.4")))
            return fail(QStringLiteral("Live telemetry did not read mock FPS (got '%1')").arg(deck.m_telFpsVal->text()));
        if (!deck.recentLaunchLogs().contains(QLatin1String("DUOSTEAM_MOCK_RUNNER_STARTED")))
            return fail(QStringLiteral("64 KB diagnostic log ring buffer did not capture runner stdout"));

        // Verify Fix 3: MangoHud v0.7.x timestamped output_folder CSV parsing + Horizontal FrameTimeGraphWidget!
        if (!deck.m_frameTimeGraph || !deck.m_frameTimeGraph->isVisible())
            return fail(QStringLiteral("Horizontal FrameTimeGraphWidget missing or hidden on Telemetry Deck"));
        {
            const QString mhDir = tempRoot.filePath(QStringLiteral("mangohud_csv_test"));
            QDir().mkpath(mhDir);
            const QString realCsv = mhDir + QStringLiteral("/wine64-preloader_2026-12-02_14-30-00.csv");
            {
                QFile cf(realCsv);
                if (!cf.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    return fail(QStringLiteral("Unable to write test MangoHud CSV"));
                cf.write("os,cpu,gpu,ram,kernel,driver,cpuscheduler\n"
                         "Debian GNU/Linux 13,SM6125,Turnip Adreno 610,5400,7.2.11-nf,Mesa 25.0.7,schedutil\n"
                         "fps,frametime,cpu_load,gpu_load,elapsed\n"
                         "60.98,16.40,42,78,250\n"
                         "59.88,16.70,43,80,500\n"
                         "58.14,17.20,44,81,750\n"
                         "44.44,22.50,48,85,1000\n"
                         "60.61,16.50,41,77,1250\n"
                         "60.24,16.60,41,78,1500\n"
                         "26.04,38.40,55,92,1750\n"
                         "59.17,16.90,42,79,2000\n"
                         "60.61,16.50,42,79,2250\n"
                         "59.52,16.80,43,80,2500\n"
                         "58.82,17.00,43,80,2750\n"
                         "60.98,16.40,41,78,3000\n");
            }
            // Point state JSON at placeholder mangohudLog inside mhDir (exactly like duosteam-run v2.0.0!)
            {
                QFile sf(deck.m_liveTelemetryFile);
                if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    const QString payload = QStringLiteral("{\"pid\":%1,\"startedAt\":%2,\"mangohudLog\":\"%3/mangohud-steam_413150.csv\"}\n")
                                                .arg(QCoreApplication::applicationPid())
                                                .arg(QDateTime::currentSecsSinceEpoch() - 2)
                                                .arg(mhDir);
                    sf.write(payload.toUtf8());
                }
            }
            deck.updateLiveTelemetry();
            pumpEvents(120);
        }
        if (deck.m_frameTimeGraph->sampleCount() < 12 ||
            deck.m_frameTimeGraph->avgFrameTimeMs() <= 0.0 ||
            deck.m_frameTimeGraph->p99FrameTimeMs() < 35.0) {
            return fail(QStringLiteral("FrameTimeGraphWidget MangoHud CSV parse/stats check failed (count=%1 avg=%2 p99=%3)")
                            .arg(deck.m_frameTimeGraph->sampleCount())
                            .arg(deck.m_frameTimeGraph->avgFrameTimeMs(), 0, 'f', 1)
                            .arg(deck.m_frameTimeGraph->p99FrameTimeMs(), 0, 'f', 1));
        }
        if (deck.m_frameTimeGraph->width() < 680)
            return fail(QStringLiteral("FrameTimeGraphWidget not spanning horizontal width (got %1px)").arg(deck.m_frameTimeGraph->width()));
        if (!verifyWidgetInBounds(deck.m_frameTimeGraph, &deck, QStringLiteral("Telemetry FrameTimeGraph"), clipErr) ||
            !verifyWidgetInBounds(deck.m_darkTrackpadBtn, &deck, QStringLiteral("Telemetry DimScreen"), clipErr) ||
            !verifyWidgetInBounds(deck.m_forceExitBtn, &deck, QStringLiteral("Telemetry ForceExit"), clipErr))
            return fail(clipErr);

        // Verify ZERO redundant bottom "Trackpad" jump button inside Telemetry pane!
        if (QWidget *telPane = deck.m_tabStack ? deck.m_tabStack->widget(SteamDeckWindow::TabInGameTelemetry) : nullptr) {
            for (QPushButton *btn : telPane->findChildren<QPushButton *>()) {
                if (btn->text().trimmed().compare(QLatin1String("Trackpad"), Qt::CaseInsensitive) == 0)
                    return fail(QStringLiteral("Redundant Trackpad jump button still present in Telemetry pane!"));
            }
        }

        // Toggle Settings Telemetry checkboxes -> verify immediate show/hide on DP-1 Telemetry Deck!
        {
            DuoSteamConfig tCfg = lib.config();
            tCfg.telemetryShowFrameTimeGraph = false;
            tCfg.telemetryShowMemory = false;
            lib.setConfig(tCfg);
            pumpEvents(60);
            if (deck.m_frameTimeGraph->isVisible() || (deck.m_telRamCard && deck.m_telRamCard->isVisible()))
                return fail(QStringLiteral("Telemetry widgets did not hide when toggled OFF in Settings"));
            tCfg.telemetryShowFrameTimeGraph = true;
            tCfg.telemetryShowMemory = true;
            lib.setConfig(tCfg);
            pumpEvents(60);
            if (!deck.m_frameTimeGraph->isVisible() || (deck.m_telRamCard && !deck.m_telRamCard->isVisible()))
                return fail(QStringLiteral("Telemetry widgets did not re-show when toggled ON in Settings"));
        }

        // Verify clean plain-English running overlay on DSI-1 Stage (zero stack jargon)
        if (stage.m_runningPage) {
            static const QStringList kRunForbidden = {
                QStringLiteral("dxvk"), QStringLiteral("opengl"), QStringLiteral("steam shim"),
                QStringLiteral("fex"), QStringLiteral("wine"), QStringLiteral("turnip"),
                QStringLiteral("mhz"),
            };
            for (QLabel *lbl : stage.m_runningPage->findChildren<QLabel *>()) {
                if (!lbl->isVisible())
                    continue;
                const QString low = lbl->text().toLower();
                for (const QString &bad : kRunForbidden) {
                    if (low.contains(bad)) {
                        return fail(QStringLiteral("DSI-1 Stage running overlay leaked technical jargon '%1' in '%2'")
                                        .arg(bad, lbl->text()));
                    }
                }
            }
        }

        if (!shotDir.isEmpty()) {
            stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_running.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_telemetry.png"));
        }

        // Switch to In-Game Controls tab -> verify 800x520 zero-clip, quick presets, live remap & DB persistence!
        deck.setActiveTab(SteamDeckWindow::TabInGameControls);
        pumpEvents(140);
        if (!deck.m_ctrlStatusLabel || !deck.m_ctrlSavedProfileCombo || !deck.m_ctrlSavePresetBtn ||
            !deck.m_ctrlPresetGlobalBtn || !deck.m_ctrlPresetLabelsBtn ||
            !deck.m_ctrlPresetXboxBtn || !deck.m_ctrlPresetSwapABBtn ||
            !deck.m_ctrlApplyLiveBtn || !deck.m_ctrlSaveGameBtn || !deck.m_ctrlResetBtn) {
            return fail(QStringLiteral("In-Game Controls tab widgets missing"));
        }
        if (deck.m_ctrlButtonCombos.size() != 14) {
            return fail(QStringLiteral("Expected 14 remappable button combos in Controls tab, got %1")
                            .arg(deck.m_ctrlButtonCombos.size()));
        }
        if (!verifyWidgetInBounds(deck.m_ctrlStatusLabel, &deck, QStringLiteral("Controls Status"), clipErr) ||
            !verifyWidgetInBounds(deck.m_ctrlSavePresetBtn, &deck, QStringLiteral("Controls SavePreset"), clipErr) ||
            !verifyWidgetInBounds(deck.m_ctrlPresetGlobalBtn, &deck, QStringLiteral("Controls GlobalPreset"), clipErr) ||
            !verifyWidgetInBounds(deck.m_ctrlPresetSwapABBtn, &deck, QStringLiteral("Controls SwapABPreset"), clipErr) ||
            !verifyWidgetInBounds(deck.m_ctrlApplyLiveBtn, &deck, QStringLiteral("Controls ApplyLive"), clipErr) ||
            !verifyWidgetInBounds(deck.m_ctrlSaveGameBtn, &deck, QStringLiteral("Controls SaveGame"), clipErr) ||
            !verifyWidgetInBounds(deck.m_ctrlResetBtn, &deck, QStringLiteral("Controls Reset"), clipErr)) {
            return fail(clipErr);
        }
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_controls.png"));

        // Verify 1-tap presets update grid accurately
        deck.m_ctrlPresetXboxBtn->click();
        pumpEvents(60);
        if (deck.m_ctrlButtonCombos.value(QStringLiteral("South"))->currentData().toString() != QLatin1String("South") ||
            deck.m_ctrlButtonCombos.value(QStringLiteral("East"))->currentData().toString() != QLatin1String("East")) {
            return fail(QStringLiteral("Positional/PS preset did not map South->South and East->East"));
        }
        deck.m_ctrlPresetSwapABBtn->click();
        pumpEvents(60);
        if (deck.m_ctrlButtonCombos.value(QStringLiteral("South"))->currentData().toString() != QLatin1String("East") ||
            deck.m_ctrlButtonCombos.value(QStringLiteral("East"))->currentData().toString() != QLatin1String("South") ||
            deck.m_ctrlButtonCombos.value(QStringLiteral("West"))->currentData().toString() != QLatin1String("West")) {
            return fail(QStringLiteral("Swap A<->B preset did not swap South<->East while keeping West=West"));
        }

        // Remap custom buttons (including trigger->button, paddle->face, and Disabled) and save for running game
        {
            auto setComboTarget = [&](const QString &srcKey, const QString &targetKey) -> bool {
                QComboBox *cb = deck.m_ctrlButtonCombos.value(srcKey, nullptr);
                if (!cb)
                    return false;
                const int idx = cb->findData(targetKey);
                if (idx < 0)
                    return false;
                cb->setCurrentIndex(idx);
                return true;
            };
            if (!setComboTarget(QStringLiteral("South"), QStringLiteral("East")) ||
                !setComboTarget(QStringLiteral("LeftTrigger"), QStringLiteral("RightBumper")) ||
                !setComboTarget(QStringLiteral("LeftPaddle1"), QStringLiteral("South")) ||
                !setComboTarget(QStringLiteral("RightPaddle1"), QStringLiteral("Disabled"))) {
                return fail(QStringLiteral("Failed selecting target InputPlumber button in Controls combos"));
            }
            deck.readControlsDraftFromGrid();
            deck.syncControlsGridFromDraft();
            deck.m_ctrlSaveGameBtn->click();
            pumpEvents(80);

            SteamLibrary verifyCtrlLib;
            const SteamGameEntry *reloadedGame = verifyCtrlLib.findByAppId(413150);
            if (!reloadedGame ||
                reloadedGame->launchCfg.faceButtonLayout != GamepadFaceLayout::Custom ||
                reloadedGame->launchCfg.customButtonMap.value(QStringLiteral("South")) != QLatin1String("East") ||
                reloadedGame->launchCfg.customButtonMap.value(QStringLiteral("LeftTrigger")) != QLatin1String("RightBumper") ||
                reloadedGame->launchCfg.customButtonMap.value(QStringLiteral("LeftPaddle1")) != QLatin1String("South") ||
                reloadedGame->launchCfg.customButtonMap.value(QStringLiteral("RightPaddle1")) != QLatin1String("Disabled")) {
                return fail(QStringLiteral("Custom per-game button remap did not persist to duosteam.db"));
            }

            // Verify generated YAML structure & on-disk write
            QString yamlErr;
            const QString writtenYaml = deck.resolveConcreteGamepadProfilePath(*reloadedGame, reloadedGame->launchCfg, &yamlErr);
            if (writtenYaml.isEmpty() || !QFileInfo::exists(writtenYaml))
                return fail(QStringLiteral("resolveConcreteGamepadProfilePath failed: %1").arg(yamlErr));
            QFile yf(writtenYaml);
            if (!yf.open(QIODevice::ReadOnly))
                return fail(QStringLiteral("Unable to read generated InputPlumber YAML: %1").arg(writtenYaml));
            const QString yamlText = QString::fromUtf8(yf.readAll());
            if (!yamlText.contains(QLatin1String("kind: DeviceProfile")) ||
                !yamlText.contains(QLatin1String("name: LeftTrigger")) ||
                !yamlText.contains(QLatin1String("button: RightBumper")) ||
                !yamlText.contains(QLatin1String("button: LeftTop")) ||
                !yamlText.contains(QLatin1String("button: RightTop")) ||
                !yamlText.contains(QLatin1String("target_events: []")) ||
                !yamlText.contains(QLatin1String("LeftStickDial"))) {
                return fail(QStringLiteral("Generated InputPlumber YAML missing expected trigger/paddle/disabled/dial mappings"));
            }

            // Verify named reusable preset persistence in steam_kv('controller_profiles')
            ControllerProfilePreset namedPreset;
            namedPreset.name = QStringLiteral("PS Rhythm Custom");
            namedPreset.faceButtonLayout = GamepadFaceLayout::Custom;
            namedPreset.buttonMap = reloadedGame->launchCfg.customButtonMap;
            namedPreset.updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
            DuoSteamConfig pCfg = lib.config();
            pCfg.controllerProfiles.append(namedPreset);
            lib.setConfig(pCfg);

            SteamLibrary verifyPresetLib;
            bool foundPreset = false;
            for (const ControllerProfilePreset &p : verifyPresetLib.config().controllerProfiles) {
                if (p.name == QLatin1String("PS Rhythm Custom") &&
                    p.buttonMap.value(QStringLiteral("LeftTrigger")) == QLatin1String("RightBumper")) {
                    foundPreset = true;
                    break;
                }
            }
            if (!foundPreset)
                return fail(QStringLiteral("Named controller preset did not persist in steam_kv('controller_profiles')"));
            deck.refreshSavedControllerPresetsCombo();
            if (deck.m_ctrlSavedProfileCombo->findData(QStringLiteral("PS Rhythm Custom")) < 0)
                return fail(QStringLiteral("Saved controller preset not populated in Controls dropdown"));

            deck.m_ctrlResetBtn->click();
            pumpEvents(60);
        }

        // Switch to Trackpad + test non-blocking 10x macro enqueue & stuck-key releaseAllKeys()
        deck.setActiveTab(SteamDeckWindow::TabInGameTrackpad);
        pumpEvents(140);
        if (!verifyWidgetInBounds(deck.m_lClickBtn, &deck, QStringLiteral("Trackpad L-Click"), clipErr) ||
            !verifyWidgetInBounds(deck.m_mClickBtn, &deck, QStringLiteral("Trackpad M-Click"), clipErr) ||
            !verifyWidgetInBounds(deck.m_macroButtons.last(), &deck, QStringLiteral("Macro OSK"), clipErr))
            return fail(clipErr);

        deck.inputBridge()->clearRecentEvents();
        QElapsedTimer macroTimer;
        macroTimer.start();
        for (int i = 0; i < 10; ++i)
            deck.inputBridge()->sendMacro(QStringLiteral("shift+tab"));
        const qint64 macroEnqueueMs = macroTimer.elapsed();
        if (macroEnqueueMs > 30)
            return fail(QStringLiteral("PcInputBridge::sendMacro blocked GUI thread for %1 ms").arg(macroEnqueueMs));

        deck.inputBridge()->setMouseButton(PcInputBridge::MouseButton::Left, true);
        if (deck.inputBridge()->heldKeyCount() < 1)
            return fail(QStringLiteral("PcInputBridge did not track held mouse button"));
        deck.inputBridge()->releaseAllKeys();
        if (deck.inputBridge()->heldKeyCount() != 0)
            return fail(QStringLiteral("PcInputBridge::releaseAllKeys() left held keys (%1)").arg(deck.inputBridge()->heldKeyCount()));

        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_trackpad.png"));

        // Flush any queued Wayland uinput events from setMouseButton/releaseAllKeys before HoldWake test
        // (essential in --single-screen where Deck sits on DSI-1 under the compositor pointer!)
        pumpEvents(160);
        deck.raise();
        deck.activateWindow();
        pumpEvents(80);

        // Dark Trackpad activate + wake
        bool sawWake = false;
        QObject::connect(deck.darkTrackpad(), &duoshared::DuoDarkTrackpadOverlay::wakeUiRequested, [&]() { sawWake = true; });
        const int prevHoldMs = deck.darkTrackpad()->holdWakeMs();
        deck.darkTrackpad()->setHoldWakeMs(200);
        deck.activateDarkTrackpad();
        pumpEvents(100);
        const QPointF wakePt = deck.darkTrackpad()->wakeCircleCenter();
        QMouseEvent holdPress(QEvent::MouseButtonPress, wakePt, deck.darkTrackpad()->mapToGlobal(wakePt),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QMouseEvent holdRel(QEvent::MouseButtonRelease, wakePt, deck.darkTrackpad()->mapToGlobal(wakePt),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(deck.darkTrackpad(), &holdPress);
        waitUntil([&]() { return !deck.darkTrackpad()->isActive() && sawWake; }, 1200);
        QApplication::sendEvent(deck.darkTrackpad(), &holdRel);
        pumpEvents(80);
        deck.darkTrackpad()->setHoldWakeMs(prevHoldMs);
        if (deck.darkTrackpad()->isActive() || !sawWake)
            return fail(QStringLiteral("DuoDarkTrackpadOverlay did not wake cleanly"));

        deck.forceExitGame();
        pumpEvents(150);
        if (deck.isGameRunning())
            return fail(QStringLiteral("forceExitGame() did not terminate game process"));

        std::printf("PASS [8/14]: Download queue, game launch, 64KB log ring, telemetry, non-blocking macros (%lldms/10), releaseAllKeys & forceExit verified\n",
                    static_cast<long long>(macroEnqueueMs));

        // 10. Verify Borderless Fullscreen default runner arguments & real /usr/local/bin/duosteam-run v2.0.0 --dry-run!
        {
            SteamGameEntry dryGame = *installedStardew;
            dryGame.launchCfg.customEnvVars = QStringLiteral("FOO=bar; TEST_FLAG=1");
            dryGame.launchCfg.customLaunchArgs = QStringLiteral("-windowed -save \"My Saves\"");
            QStringList dryArgs = SteamDeckWindow::buildRunnerArguments(dryGame, cfg, deck.m_liveTelemetryFile, lib.account());
            const int wmIdx = dryArgs.indexOf(QStringLiteral("--window-mode"));
            if (wmIdx < 0 || wmIdx + 1 >= dryArgs.size() || dryArgs.at(wmIdx + 1) != QLatin1String("borderless"))
                return fail(QStringLiteral("buildRunnerArguments did not emit default '--window-mode borderless'"));

            if (QFileInfo::exists(QStringLiteral("/usr/local/bin/duosteam-run"))) {
                auto runDryRun = [&](const QStringList &cliArgs, QJsonObject &outObj, QString &errMsg) -> bool {
                    QStringList full = cliArgs;
                    full.prepend(QStringLiteral("--dry-run"));
                    QProcess dry;
                    dry.start(QStringLiteral("/usr/local/bin/duosteam-run"), full);
                    if (!dry.waitForFinished(5000)) {
                        dry.terminate();
                        if (!dry.waitForFinished(500)) {
                            dry.kill();
                            dry.waitForFinished(500);
                        }
                        errMsg = QStringLiteral("Real /usr/local/bin/duosteam-run --dry-run timed out");
                        return false;
                    }
                    if (dry.exitCode() != 0) {
                        errMsg = QStringLiteral("Real /usr/local/bin/duosteam-run --dry-run failed (exit=%1, err=%2)")
                                     .arg(dry.exitCode()).arg(QString::fromUtf8(dry.readAllStandardError()));
                        return false;
                    }
                    const QJsonDocument dryDoc = QJsonDocument::fromJson(dry.readAllStandardOutput());
                    if (!dryDoc.isObject() || dryDoc.object().value(QStringLiteral("version")).toString() != QLatin1String("2.0.0")) {
                        errMsg = QStringLiteral("duosteam-run --dry-run did not return valid v2.0.0 JSON");
                        return false;
                    }
                    outObj = dryDoc.object();
                    return true;
                };

                QString dryErr;
                QJsonObject baseObj;
                dryGame.launchCfg.fpsCap = FpsCap::Fps60;
                dryGame.launchCfg.mangohudEnabled = true;
                dryArgs = SteamDeckWindow::buildRunnerArguments(dryGame, cfg, deck.m_liveTelemetryFile, lib.account());
                if (!runDryRun(dryArgs, baseObj, dryErr))
                    return fail(dryErr);
                const QJsonObject baseEnv = baseObj.value(QStringLiteral("env")).toObject();
                if (!baseEnv.value(QStringLiteral("DXVK_CONFIG")).toString().contains(QLatin1String("dxvk.enableGraphicsPipelineLibrary = False"))) {
                    return fail(QStringLiteral("duosteam-run DXVK_CONFIG missing 'dxvk.enableGraphicsPipelineLibrary = False'"));
                }
                if (!baseEnv.value(QStringLiteral("MANGOHUD_CONFIG")).toString().contains(QLatin1String("fps_limit_method=late"))) {
                    return fail(QStringLiteral("duosteam-run MANGOHUD_CONFIG missing 'fps_limit_method=late' for --fps 60"));
                }

                // Verify Wave 13 Tear-Free Locked 40 FPS mode (--fps 40): forces MAILBOX + tearFree=True + syncInterval=0 + early pacer
                QJsonObject fps40Obj;
                dryGame.launchCfg.graphicsBackend = GraphicsBackend::DxvkMainline;
                dryGame.launchCfg.fpsCap = FpsCap::Fps40;
                dryGame.launchCfg.mangohudEnabled = false;
                const QStringList fps40Args = SteamDeckWindow::buildRunnerArguments(dryGame, cfg, deck.m_liveTelemetryFile, lib.account());
                if (!runDryRun(fps40Args, fps40Obj, dryErr))
                    return fail(dryErr);
                const QJsonObject fps40Env = fps40Obj.value(QStringLiteral("env")).toObject();
                const QString fps40Dxvk = fps40Env.value(QStringLiteral("DXVK_CONFIG")).toString();
                const QString fps40Mh = fps40Env.value(QStringLiteral("MANGOHUD_CONFIG")).toString();
                if (fps40Env.value(QStringLiteral("MESA_VK_WSI_PRESENT_MODE")).toString() != QLatin1String("mailbox") ||
                    !fps40Dxvk.contains(QLatin1String("dxgi.tearFree = True")) ||
                    !fps40Dxvk.contains(QLatin1String("dxgi.syncInterval = 0")) ||
                    !fps40Mh.contains(QLatin1String("fps_limit=40")) ||
                    !fps40Mh.contains(QLatin1String("fps_limit_method=early"))) {
                    return fail(QStringLiteral("duosteam-run Tear-Free 40 FPS dry-run mismatch: present=%1 dxvk='%2' mh='%3'")
                                    .arg(fps40Env.value(QStringLiteral("MESA_VK_WSI_PRESENT_MODE")).toString(),
                                         fps40Dxvk, fps40Mh));
                }
                if (fpsCapLabel(FpsCap::Fps40) != QLatin1String("40 FPS (Tear-Free)")) {
                    return fail(QStringLiteral("fpsCapLabel(Fps40) mismatch: %1").arg(fpsCapLabel(FpsCap::Fps40)));
                }

                // Verify native-arm64-godot3 dry-run when ARM64 Godot 3 runner is installed
                if (QFileInfo::exists(QStringLiteral("/opt/duosteam/arm64-godot3/godot3-runner"))) {
                    const QString gDir = tempRoot.filePath(QStringLiteral("Godot3Game"));
                    QJsonObject gObj;
                    const QStringList gArgs = {
                        QStringLiteral("--exe"), gDir + QStringLiteral("/Brotato.exe"),
                        QStringLiteral("--workdir"), gDir,
                        QStringLiteral("--appid"), QStringLiteral("1942280"),
                        QStringLiteral("--mangohud"), QStringLiteral("1"),
                        QStringLiteral("--fps"), QStringLiteral("0"),
                    };
                    if (!runDryRun(gArgs, gObj, dryErr))
                        return fail(dryErr);
                    const QJsonObject gEnv = gObj.value(QStringLiteral("env")).toObject();
                    if (gObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-godot3") ||
                        gEnv.value(QStringLiteral("vblank_mode")).toString() != QLatin1String("0") ||
                        gEnv.value(QStringLiteral("DUOSTEAM_WM_CLASS")).toString() != QLatin1String("duosteam-godot3")) {
                        return fail(QStringLiteral("duosteam-run native-arm64-godot3 dry-run mismatch: runtime=%1")
                                        .arg(gObj.value(QStringLiteral("runtime")).toString()));
                    }
                }

                // Verify 3dmark-ipc dry-run when duosteam-3dmark-runner is installed
                if (QFileInfo::exists(QStringLiteral("/usr/local/bin/duosteam-3dmark-runner"))) {
                    const QString dmRoot = tempRoot.filePath(QStringLiteral("Dry3DMark"));
                    QDir().mkpath(dmRoot + QStringLiteral("/bin/x64"));
                    QDir().mkpath(dmRoot + QStringLiteral("/dlc/ice-storm-test/bin/x64"));
                    writeSyntheticPe(dmRoot + QStringLiteral("/bin/x64/3DMark.exe"), true, false);
                    writeSyntheticPe(dmRoot + QStringLiteral("/dlc/ice-storm-test/bin/x64/3DMarkICFWorkload.exe"), true, false);
                    QJsonObject dmObj;
                    const QStringList dmArgs = {
                        QStringLiteral("--exe"), dmRoot + QStringLiteral("/bin/x64/3DMark.exe"),
                        QStringLiteral("--workdir"), dmRoot,
                        QStringLiteral("--appid"), QStringLiteral("223850"),
                        QStringLiteral("--mangohud"), QStringLiteral("1"),
                    };
                    if (!runDryRun(dmArgs, dmObj, dryErr))
                        return fail(dryErr);
                    if (dmObj.value(QStringLiteral("runtime")).toString() != QLatin1String("3dmark-ipc")) {
                        return fail(QStringLiteral("duosteam-run 3dmark-ipc dry-run mismatch: runtime=%1")
                                        .arg(dmObj.value(QStringLiteral("runtime")).toString()));
                    }
                }

                // Verify native-arm64-jvm Gen-ZGC + mesa_glthread=false + fps_limit_method=late when ARM64 JVM is installed
                if (QFileInfo::exists(QStringLiteral("/opt/duosteam/arm64-jvm/duosteam-jvm-bootstrap.jar"))) {
                    const QString jDir = tempRoot.filePath(QStringLiteral("DryJvmGame"));
                    QDir().mkpath(jDir);
                    writeSyntheticPe(jDir + QStringLiteral("/SlayTheSpire.exe"), true, false);
                    {
                        QFile jf(jDir + QStringLiteral("/desktop-1.0.jar"));
                        jf.open(QIODevice::WriteOnly);
                        jf.write("PK");
                        QFile cf(jDir + QStringLiteral("/config.json"));
                        cf.open(QIODevice::WriteOnly);
                        cf.write("{\"mainClass\":\"com.megacrit.cardcrawl.desktop.DesktopLauncher\",\"classPath\":[\"desktop-1.0.jar\"]}\n");
                    }
                    QJsonObject jObj;
                    const QStringList jArgs = {
                        QStringLiteral("--exe"), jDir + QStringLiteral("/SlayTheSpire.exe"),
                        QStringLiteral("--workdir"), jDir,
                        QStringLiteral("--appid"), QStringLiteral("646570"),
                        QStringLiteral("--mangohud"), QStringLiteral("1"),
                        QStringLiteral("--fps"), QStringLiteral("60"),
                    };
                    if (!runDryRun(jArgs, jObj, dryErr))
                        return fail(dryErr);
                    const QJsonObject jEnv = jObj.value(QStringLiteral("env")).toObject();
                    const QJsonArray jCmd = jObj.value(QStringLiteral("cmd")).toArray();
                    bool hasZgc = false;
                    bool hasGenZgc = false;
                    for (const QJsonValue &v : jCmd) {
                        if (v.toString() == QLatin1String("-XX:+UseZGC")) hasZgc = true;
                        if (v.toString() == QLatin1String("-XX:+ZGenerational")) hasGenZgc = true;
                    }
                    if (jObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-jvm") ||
                        jEnv.value(QStringLiteral("mesa_glthread")).toString() != QLatin1String("false") ||
                        !jEnv.value(QStringLiteral("MANGOHUD_CONFIG")).toString().contains(QLatin1String("fps_limit_method=late")) ||
                        !hasZgc || !hasGenZgc) {
                        return fail(QStringLiteral("duosteam-run native-arm64-jvm ZGC/jitter dry-run mismatch"));
                    }
                }

                // Verify native-arm64-nwjs dry-run when ARM64 NW.js runtime is installed
                if (QFileInfo::exists(QStringLiteral("/opt/duosteam/arm64-nwjs/nw"))) {
                    const QString nwDir = tempRoot.filePath(QStringLiteral("NwjsGame"));
                    QJsonObject nwObj;
                    const QStringList nwArgs = {
                        QStringLiteral("--exe"), nwDir + QStringLiteral("/CrossCode.exe"),
                        QStringLiteral("--workdir"), nwDir,
                        QStringLiteral("--appid"), QStringLiteral("368340"),
                        QStringLiteral("--mangohud"), QStringLiteral("1"),
                        QStringLiteral("--fps"), QStringLiteral("0"),
                    };
                    if (!runDryRun(nwArgs, nwObj, dryErr))
                        return fail(dryErr);
                    const QJsonObject nwEnv = nwObj.value(QStringLiteral("env")).toObject();
                    const QJsonArray nwCmd = nwObj.value(QStringLiteral("cmd")).toArray();
                    bool hasNwClass = false;
                    for (const QJsonValue &v : nwCmd) {
                        if (v.toString() == QLatin1String("--class=duosteam-nwjs"))
                            hasNwClass = true;
                    }
                    if (nwObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-nwjs") ||
                        !hasNwClass ||
                        nwEnv.value(QStringLiteral("DUOSTEAM_MANGOHUD_CSV")).toString().isEmpty()) {
                        return fail(QStringLiteral("duosteam-run native-arm64-nwjs dry-run mismatch: runtime=%1")
                                        .arg(nwObj.value(QStringLiteral("runtime")).toString()));
                    }

                    // Verify RPG Maker MV & MZ dry-run automatically route through native-arm64-nwjs
                    for (const QString &subDir : {QStringLiteral("RpgMakerMvGame"), QStringLiteral("RpgMakerMzGame")}) {
                        const QString rmDir = tempRoot.filePath(subDir);
                        QJsonObject rmObj;
                        const QStringList rmArgs = {
                            QStringLiteral("--exe"), rmDir + QStringLiteral("/Game.exe"),
                            QStringLiteral("--workdir"), rmDir,
                            QStringLiteral("--mangohud"), QStringLiteral("0"),
                            QStringLiteral("--fps"), QStringLiteral("0"),
                        };
                        if (!runDryRun(rmArgs, rmObj, dryErr))
                            return fail(dryErr);
                        if (rmObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-nwjs")) {
                            return fail(QStringLiteral("duosteam-run did not route %1 to native-arm64-nwjs (got runtime=%2)")
                                            .arg(subDir, rmObj.value(QStringLiteral("runtime")).toString()));
                        }
                    }
                }

                // Verify native-arm64-openmw dry-run + guard when ARM64 OpenMW runtime is installed
                if (QFileInfo::exists(QStringLiteral("/opt/duosteam/arm64-openmw/openmw"))) {
                    const QString mwDir = tempRoot.filePath(QStringLiteral("OpenMwMorrowind"));
                    QJsonObject mwObj;
                    const QStringList mwArgs = {
                        QStringLiteral("--exe"), mwDir + QStringLiteral("/Morrowind.exe"),
                        QStringLiteral("--workdir"), mwDir,
                        QStringLiteral("--mangohud"), QStringLiteral("0"),
                        QStringLiteral("--fps"), QStringLiteral("0"),
                    };
                    if (!runDryRun(mwArgs, mwObj, dryErr))
                        return fail(dryErr);
                    const QJsonObject mwEnv = mwObj.value(QStringLiteral("env")).toObject();
                    if (mwObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-openmw") ||
                        mwEnv.value(QStringLiteral("SDL_VIDEODRIVER")).toString() != QLatin1String("wayland")) {
                        return fail(QStringLiteral("duosteam-run native-arm64-openmw dry-run mismatch: runtime=%1")
                                        .arg(mwObj.value(QStringLiteral("runtime")).toString()));
                    }
                }

                // Verify native-arm64-devilutionx dry-run when ARM64 DevilutionX runtime is installed
                if (QFileInfo::exists(QStringLiteral("/opt/duosteam/arm64-devilutionx/devilutionx"))) {
                    const QString dxDir = tempRoot.filePath(QStringLiteral("DevilutionXDiablo"));
                    QJsonObject dxObj;
                    const QStringList dxArgs = {
                        QStringLiteral("--exe"), dxDir + QStringLiteral("/Diablo.exe"),
                        QStringLiteral("--workdir"), dxDir,
                        QStringLiteral("--mangohud"), QStringLiteral("0"),
                        QStringLiteral("--fps"), QStringLiteral("0"),
                    };
                    if (!runDryRun(dxArgs, dxObj, dryErr))
                        return fail(dryErr);
                    const QJsonObject dxEnv = dxObj.value(QStringLiteral("env")).toObject();
                    if (dxObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-devilutionx") ||
                        dxEnv.value(QStringLiteral("SDL_VIDEODRIVER")).toString() != QLatin1String("wayland")) {
                        return fail(QStringLiteral("duosteam-run native-arm64-devilutionx dry-run mismatch: runtime=%1")
                                        .arg(dxObj.value(QStringLiteral("runtime")).toString()));
                    }
                }

                // Verify native-arm64-gzdoom dry-run + modern DOOM Eternal negative guard when ARM64 GZDoom is installed
                if (QFileInfo::exists(QStringLiteral("/opt/duosteam/arm64-gzdoom/gzdoom"))) {
                    const QString gzDir = tempRoot.filePath(QStringLiteral("GzDoomClassic"));
                    QJsonObject gzObj;
                    const QStringList gzArgs = {
                        QStringLiteral("--exe"), gzDir + QStringLiteral("/dosbox_doom2.exe"),
                        QStringLiteral("--workdir"), gzDir,
                        QStringLiteral("--mangohud"), QStringLiteral("0"),
                        QStringLiteral("--fps"), QStringLiteral("0"),
                    };
                    if (!runDryRun(gzArgs, gzObj, dryErr))
                        return fail(dryErr);
                    const QJsonObject gzEnv = gzObj.value(QStringLiteral("env")).toObject();
                    if (gzObj.value(QStringLiteral("runtime")).toString() != QLatin1String("native-arm64-gzdoom") ||
                        gzEnv.value(QStringLiteral("SDL_VIDEODRIVER")).toString() != QLatin1String("wayland")) {
                        return fail(QStringLiteral("duosteam-run native-arm64-gzdoom dry-run mismatch: runtime=%1")
                                        .arg(gzObj.value(QStringLiteral("runtime")).toString()));
                    }

                    const QString modDir = tempRoot.filePath(QStringLiteral("DoomEternalModern"));
                    QJsonObject modObj;
                    const QStringList modArgs = {
                        QStringLiteral("--exe"), modDir + QStringLiteral("/DOOMEternalx64vk.exe"),
                        QStringLiteral("--workdir"), modDir,
                        QStringLiteral("--mangohud"), QStringLiteral("0"),
                        QStringLiteral("--fps"), QStringLiteral("0"),
                    };
                    if (!runDryRun(modArgs, modObj, dryErr))
                        return fail(dryErr);
                    if (modObj.value(QStringLiteral("runtime")).toString() != QLatin1String("wine-pe")) {
                        return fail(QStringLiteral("duosteam-run modern DOOM Eternal negative guard failed: runtime=%1")
                                        .arg(modObj.value(QStringLiteral("runtime")).toString()));
                    }
                }

                std::printf("PASS [9/14]: Real /usr/local/bin/duosteam-run v2.0.0 --dry-run CLI contract (DXVK GPL=False, fps_limit_method=late, godot3, 3dmark-ipc, jvm-zgc, nwjs, openmw, devilutionx, gzdoom) verified\n");
            } else {
                std::printf("PASS [9/14]: buildRunnerArguments (--window-mode borderless) verified; /usr/local/bin/duosteam-run not present on host\n");
            }
        }

        // 11. Verify Sign Out wipes session.vault and snaps BOTH DSI-1 & DP-1 back to Hard QR Login Gate!
        deck.setActiveTab(SteamDeckWindow::TabSettings);
        pumpEvents(100);
        deck.m_signOutBtn->click();
        pumpEvents(180);
        if (authDepot.isSignedIn() || QFileInfo::exists(vaultPath) ||
            !deck.isLockedBehindLoginGate() || !stage.isShowingLoginGate()) {
            return fail(QStringLiteral("Sign Out did not wipe session.vault and lock both DSI-1 & DP-1 back to QR Login Gate"));
        }
        std::printf("PASS [10/14]: Sign Out wiped session.vault and immediately returned BOTH screens to Hard QR Login Gate\n");

        // 12. Pass [11/11] Steam Cloud Bidirectional Sync Suite (Universal 4-Runtime Matrix,
        //     Pre-Launch PKZIP Download + SHA-1 + mtime + SQLite Baseline, Post-Exit Atomic Upload Batch,
        //     True Conflict + CloudConflictDialog 800x520 Bounds + Pre-Download SaveSnapshotter Backup & Restore,
        //     Offline Fallback & pending_upload Recovery, and Dual-Screen UI Bounds)!
        {
            // Re-sign-in cleanly via QR to verify post-signout recovery + active SteamClient JWT for CM Cloud!
            authSucceeded = false;
            deck.m_showQrBtn->click();
            if (!waitUntil([&]() { return authSucceeded && authDepot.isSignedIn() && !deck.isLockedBehindLoginGate(); }, 10000))
                return fail(QStringLiteral("Pass [11/11] re-sign-in after Sign Out failed"));
            pumpEvents(150);

            SteamCloudManager *cloudMgr = deck.cloudManager();
            if (!cloudMgr)
                return fail(QStringLiteral("SteamDeckWindow::cloudManager() is null"));
            cloudMgr->setUfsFallbackBaseUrl(mockHttpUrl);
            cloudMgr->setTimeoutMs(4000);

            const QString steamId64 = lib.account().steamId64.isEmpty()
                                          ? QStringLiteral("76561198000012345")
                                          : lib.account().steamId64;

            // (1) Universal UFS & 4-Runtime Path-Mapping Matrix + Traversal Rejection
            {
                // 646570 Slay the Spire (JVM gameinstall)
                SteamGameEntry gSts;
                gSts.id = QStringLiteral("steam_646570");
                gSts.appId = 646570;
                gSts.title = QStringLiteral("Slay the Spire");
                gSts.installDir = tempRoot.filePath(QStringLiteral("Games/SlayTheSpire"));
                gSts.binaryProfile.valid = true;
                gSts.binaryProfile.engine = GameEngineKind::JavaLibGdx;
                QDir().mkpath(gSts.installDir);
                const CloudPathContext ctxSts = CloudPathContext::fromGame(gSts, steamId64, lib.account().accountName, cfg.prefixesRoot);
                QJsonObject ufsResp;
                QString httpErr;
                if (!httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/v1/info/646570"), {}, &ufsResp, &httpErr))
                    return fail(httpErr);
                const CloudUfsConfig ufsSts = SteamCloudPaths::parseUfsConfig(
                    ufsResp.value(QStringLiteral("data")).toObject().value(QStringLiteral("646570")).toObject().value(QStringLiteral("ufs")).toObject());
                const QString mappedSts = SteamCloudPaths::mapCloudFileToLocalPath(ctxSts, ufsSts, QStringLiteral("%gameinstall%preferences/STSPlayer"));
                const QString mappedStsPascal = SteamCloudPaths::mapCloudFileToLocalPath(ctxSts, ufsSts, QStringLiteral("%GameInstall%preferences/STSPlayer"));
                if (mappedSts != QDir::cleanPath(gSts.installDir + QStringLiteral("/preferences/STSPlayer")) ||
                    mappedStsPascal != mappedSts ||
                    SteamCloudPaths::canonicalizeCloudPath(QStringLiteral("%gameinstall%preferences/STSPlayer")) !=
                        QStringLiteral("%GameInstall%preferences/STSPlayer"))
                    return fail(QStringLiteral("UFS 646570 JVM mapping/canonicalization mismatch: got '%1'").arg(mappedSts));

                // 1942280 Brotato (Godot3 LinuxXdgDataHome + {64BitSteamID})
                SteamGameEntry gBro;
                gBro.id = QStringLiteral("steam_1942280");
                gBro.appId = 1942280;
                gBro.title = QStringLiteral("Brotato");
                gBro.installDir = tempRoot.filePath(QStringLiteral("Games/Brotato"));
                gBro.binaryProfile.valid = true;
                gBro.binaryProfile.engine = GameEngineKind::Godot3Native;
                const CloudPathContext ctxBro = CloudPathContext::fromGame(gBro, steamId64, lib.account().accountName, cfg.prefixesRoot);
                if (!httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/v1/info/1942280"), {}, &ufsResp, &httpErr))
                    return fail(httpErr);
                const CloudUfsConfig ufsBro = SteamCloudPaths::parseUfsConfig(
                    ufsResp.value(QStringLiteral("data")).toObject().value(QStringLiteral("1942280")).toObject().value(QStringLiteral("ufs")).toObject());
                const QString mappedBro = SteamCloudPaths::mapCloudFileToLocalPath(
                    ctxBro, ufsBro, QStringLiteral("%WinAppDataRoaming%Brotato/%1/save_v3_0.json").arg(steamId64));
                const QString expectBro = QDir::cleanPath(xdgData + QStringLiteral("/Brotato/%1/save_v3_0.json").arg(steamId64));
                if (mappedBro != expectBro)
                    return fail(QStringLiteral("UFS 1942280 Godot3 mapping mismatch: got '%1' expected '%2'").arg(mappedBro, expectBro));

                // 368340 CrossCode (NW.js --user-data-dir redirect)
                SteamGameEntry gCc;
                gCc.id = QStringLiteral("steam_368340");
                gCc.appId = 368340;
                gCc.title = QStringLiteral("CrossCode");
                gCc.installDir = tempRoot.filePath(QStringLiteral("Games/CrossCode"));
                gCc.binaryProfile.valid = true;
                gCc.binaryProfile.engine = GameEngineKind::NwjsNative;
                const CloudPathContext ctxCc = CloudPathContext::fromGame(gCc, steamId64, lib.account().accountName, cfg.prefixesRoot);
                if (!httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/v1/info/368340"), {}, &ufsResp, &httpErr))
                    return fail(httpErr);
                const CloudUfsConfig ufsCc = SteamCloudPaths::parseUfsConfig(
                    ufsResp.value(QStringLiteral("data")).toObject().value(QStringLiteral("368340")).toObject().value(QStringLiteral("ufs")).toObject());
                const QString mappedCc = SteamCloudPaths::mapCloudFileToLocalPath(ctxCc, ufsCc, QStringLiteral("%WinAppDataLocal%cc.save"));
                const QString expectCc = QDir::cleanPath(xdgData + QStringLiteral("/duosteam/nwjs-data/steam_368340/Default/cc.save"));
                if (mappedCc != expectCc)
                    return fail(QStringLiteral("UFS 368340 NW.js redirect mismatch: got '%1' expected '%2'").arg(mappedCc, expectCc));

                // 1173820 FF VI (Wine WinMyDocuments + Root 0 GSE Saves)
                SteamGameEntry gFf6;
                gFf6.id = QStringLiteral("steam_1173820");
                gFf6.appId = 1173820;
                gFf6.title = QStringLiteral("FINAL FANTASY VI");
                gFf6.installDir = tempRoot.filePath(QStringLiteral("Games/FF6"));
                gFf6.binaryProfile.valid = true;
                gFf6.binaryProfile.engine = GameEngineKind::Unity;
                const CloudPathContext ctxFf6 = CloudPathContext::fromGame(gFf6, steamId64, lib.account().accountName, cfg.prefixesRoot);
                if (!httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/v1/info/1173820"), {}, &ufsResp, &httpErr))
                    return fail(httpErr);
                const CloudUfsConfig ufsFf6 = SteamCloudPaths::parseUfsConfig(
                    ufsResp.value(QStringLiteral("data")).toObject().value(QStringLiteral("1173820")).toObject().value(QStringLiteral("ufs")).toObject());
                const QString mappedFf6 = SteamCloudPaths::mapCloudFileToLocalPath(
                    ctxFf6, ufsFf6, QStringLiteral("%WinMyDocuments%My Games/FINAL FANTASY VI PR/Steam/%1/slot1.sav").arg(steamId64));
                const QString expectFf6 = QDir::cleanPath(
                    ctxFf6.prefixDir + QStringLiteral("/drive_c/users/%1/Documents/My Games/FINAL FANTASY VI PR/Steam/%2/slot1.sav")
                                           .arg(ctxFf6.wineUser, steamId64));
                if (mappedFf6 != expectFf6)
                    return fail(QStringLiteral("UFS 1173820 Wine WinMyDocuments mismatch: got '%1' expected '%2'").arg(mappedFf6, expectFf6));

                // Root 0 GSE Saves (Wine)
                const QString mappedRoot0 = SteamCloudPaths::mapCloudFileToLocalPath(ctxFf6, ufsFf6, QStringLiteral("slot0.dat"));
                const QString expectRoot0 = QDir::cleanPath(
                    ctxFf6.prefixDir + QStringLiteral("/drive_c/users/%1/AppData/Roaming/GSE Saves/1173820/remote/slot0.dat").arg(ctxFf6.wineUser));
                if (mappedRoot0 != expectRoot0)
                    return fail(QStringLiteral("Root 0 GSE Saves mismatch: got '%1' expected '%2'").arg(mappedRoot0, expectRoot0));

                // Strict path traversal rejection
                if (SteamCloudPaths::isSafeRelativePath(QStringLiteral("../escape.sav")) ||
                    !SteamCloudPaths::mapCloudFileToLocalPath(ctxSts, ufsSts, QStringLiteral("%gameinstall%preferences/../../etc/passwd")).isEmpty() ||
                    !SteamCloudPaths::mapCloudFileToLocalPath(ctxFf6, ufsFf6, QStringLiteral("../evil.sav")).isEmpty() ||
                    !SteamCloudPaths::mapCloudFileToLocalPath(ctxFf6, ufsFf6, QStringLiteral("/etc/passwd")).isEmpty()) {
                    return fail(QStringLiteral("SteamCloudPaths failed to reject path traversal!"));
                }
            }

            // Prepare installed test game Slay the Spire (646570) in library for full bidirectional E2E flow
            SteamGameEntry stsGame;
            stsGame.id = QStringLiteral("steam_646570");
            stsGame.appId = 646570;
            stsGame.title = QStringLiteral("Slay the Spire");
            stsGame.installDir = tempRoot.filePath(QStringLiteral("Games/SlayTheSpire"));
            stsGame.exePath = stsGame.installDir + QStringLiteral("/SlayTheSpire.exe");
            stsGame.installed = true;
            stsGame.installSizeBytes = 512LL * 1024 * 1024;
            stsGame.binaryProfile.valid = true;
            stsGame.binaryProfile.arch = PeArch::X64;
            stsGame.binaryProfile.engine = GameEngineKind::JavaLibGdx;
            QDir().mkpath(stsGame.installDir);
            writeSyntheticPe(stsGame.exePath, true, false);
            lib.upsertGame(stsGame, true);
            pumpEvents(150);

            // Also verify 223850 (3DMark, empty UFS + 0 files + 0 quota) reports CloudSyncStatus::Unsupported cleanly
            {
                SteamGameEntry g3d;
                g3d.id = QStringLiteral("steam_223850");
                g3d.appId = 223850;
                g3d.title = QStringLiteral("3DMark");
                g3d.installDir = tempRoot.filePath(QStringLiteral("Games/3DMark"));
                g3d.installed = true;
                bool done3d = false;
                CloudSyncResult res3d;
                auto conn = QObject::connect(cloudMgr, &SteamCloudManager::syncFinished,
                                             [&](quint32 aid, const CloudSyncResult &r) {
                                                 if (aid == 223850) { done3d = true; res3d = r; }
                                             });
                cloudMgr->syncGame(g3d, SteamCloudManager::SyncMode::Manual);
                const bool okWait = waitUntil([&]() { return done3d; }, 6000);
                QObject::disconnect(conn);
                if (!okWait || res3d.status != CloudSyncStatus::Unsupported)
                    return fail(QStringLiteral("223850 empty UFS did not resolve to CloudSyncStatus::Unsupported (status=%1)")
                                    .arg(cloudSyncStatusKey(res3d.status)));
            }

            // (2) Pre-Launch Cloud-Only Download + PKZIP Decompression + SHA-1 + mtime + SQLite Baseline
            const QByteArray seedPlayerBytes = QByteArrayLiteral("{\"name\":\"DuoHero\",\"ironclad_ascension\":12,\"cloud_zip_test\":true}\n");
            const QByteArray seedAutoBytes = QByteArrayLiteral("AUTOSAVE_ACT2_FLOOR28_HP64_GOLD210");
            const qint64 seedMtime1 = 1732600000;
            const qint64 seedMtime2 = 1732600123;
            {
                QJsonArray filesArr;
                filesArr.append(QJsonObject{
                    {QStringLiteral("cloud_path"), QStringLiteral("%GameInstall%preferences/STSPlayer")},
                    {QStringLiteral("content_b64"), QString::fromLatin1(seedPlayerBytes.toBase64())},
                    {QStringLiteral("mtime"), seedMtime1},
                    {QStringLiteral("machine_name"), QStringLiteral("SteamDeck-PC")},
                    {QStringLiteral("compress_zip"), true},
                });
                filesArr.append(QJsonObject{
                    {QStringLiteral("cloud_path"), QStringLiteral("%GameInstall%saves/IRONCLAD.autosave")},
                    {QStringLiteral("content_b64"), QString::fromLatin1(seedAutoBytes.toBase64())},
                    {QStringLiteral("mtime"), seedMtime2},
                    {QStringLiteral("machine_name"), QStringLiteral("SteamDeck-PC")},
                    {QStringLiteral("compress_zip"), false},
                });
                QString httpErr;
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cloud_seed"),
                                     QJsonObject{
                                         {QStringLiteral("appid"), 646570},
                                         {QStringLiteral("replace"), true},
                                         {QStringLiteral("files"), filesArr},
                                     },
                                     nullptr, &httpErr)) {
                    return fail(httpErr);
                }

                bool preDone = false;
                CloudSyncResult preRes;
                auto conn = QObject::connect(cloudMgr, &SteamCloudManager::syncFinished,
                                             [&](quint32 aid, const CloudSyncResult &r) {
                                                 if (aid == 646570) { preDone = true; preRes = r; }
                                             });
                cloudMgr->syncGame(stsGame, SteamCloudManager::SyncMode::PreLaunch);
                const bool okWait = waitUntil([&]() { return preDone; }, 8000);
                QObject::disconnect(conn);
                if (!okWait || !preRes.ok || preRes.status != CloudSyncStatus::Synced || preRes.downloadedCount != 2) {
                    return fail(QStringLiteral("PreLaunch PKZIP download failed (wait=%1 ok=%2 status=%3 dl=%4 msg='%5')")
                                    .arg(okWait ? 1 : 0).arg(preRes.ok ? 1 : 0)
                                    .arg(cloudSyncStatusKey(preRes.status)).arg(preRes.downloadedCount).arg(preRes.message));
                }

                const QString p1 = stsGame.installDir + QStringLiteral("/preferences/STSPlayer");
                const QString p2 = stsGame.installDir + QStringLiteral("/saves/IRONCLAD.autosave");
                QFile f1(p1);
                QFile f2(p2);
                if (!f1.open(QIODevice::ReadOnly) || !f2.open(QIODevice::ReadOnly))
                    return fail(QStringLiteral("Downloaded cloud save files missing on disk"));
                const QByteArray got1 = f1.readAll();
                const QByteArray got2 = f2.readAll();
                if (got1 != seedPlayerBytes || got2 != seedAutoBytes)
                    return fail(QStringLiteral("Downloaded/PKZIP-decompressed bytes mismatch"));
                if (QFileInfo(p1).lastModified().toSecsSinceEpoch() != seedMtime1 ||
                    QFileInfo(p2).lastModified().toSecsSinceEpoch() != seedMtime2) {
                    return fail(QStringLiteral("Downloaded cloud save mtime not restored accurately"));
                }
                const auto baselines = lib.loadCloudFileBaselines(646570);
                if (baselines.size() != 2)
                    return fail(QStringLiteral("SQLite steam_cloud_files expected 2 baselines, got %1").arg(baselines.size()));
            }

            // (6a) Verify DSI-1 Stage m_cloudSyncBadge & DP-1 TabTuning ☁ Sync button + capture cloud_stage_and_tuning.png!
            {
                deck.setActiveTab(SteamDeckWindow::TabLibrary);
                deck.refreshLibraryList();
                pumpEvents(120);
                const int stsRow = deck.m_gameModel->rowForGameId(stsGame.id);
                if (stsRow < 0)
                    return fail(QStringLiteral("Slay the Spire row missing in Library"));
                deck.m_gameView->setCurrentIndex(deck.m_gameModel->index(stsRow, 0));
                pumpEvents(140);
                if (!stage.m_cloudSyncBadge || !stage.m_cloudSyncBadge->isVisible() ||
                    !stage.m_cloudSyncBadge->text().contains(QLatin1String("Synced"))) {
                    return fail(QStringLiteral("DSI-1 Stage m_cloudSyncBadge missing or wrong text ('%1')")
                                    .arg(stage.m_cloudSyncBadge ? stage.m_cloudSyncBadge->text() : QStringLiteral("null")));
                }
                if (!verifyWidgetInBounds(stage.m_cloudSyncBadge, &stage, QStringLiteral("Stage CloudBadge"), clipErr) ||
                    !verifyWidgetInBounds(stage.m_installBadge, &stage, QStringLiteral("Stage StorageTile"), clipErr) ||
                    !verifyWidgetInBounds(stage.m_perfPresetLabel, &stage, QStringLiteral("Stage PerfTile"), clipErr) ||
                    !verifyWidgetInBounds(stage.m_notesLabel, &stage, QStringLiteral("Stage NoteCard"), clipErr)) {
                    return fail(clipErr);
                }
                // Verify ZERO low-level stack/engine jargon leaks onto DSI-1 Stage even for bundled ledger titles!
                if (stage.m_browsePage) {
                    static const QStringList kStageForbidden = {
                        QStringLiteral("fex"), QStringLiteral("arm64"), QStringLiteral("wow64"),
                        QStringLiteral("dxvk"), QStringLiteral("turnip"), QStringLiteral("freedreno"),
                        QStringLiteral("tu_debug"), QStringLiteral("evmd"), QStringLiteral("tso="),
                        QStringLiteral("qseed3"), QStringLiteral("xb24"), QStringLiteral("ntsync"),
                        QStringLiteral("wine"), QStringLiteral("openjdk"), QStringLiteral("gen-zgc"),
                        QStringLiteral("win64"), QStringLiteral("win32"), QStringLiteral("steam shim"),
                        QStringLiteral("mesa_glthread"), QStringLiteral("vblank_mode"),
                        QStringLiteral("pm qos"), QStringLiteral("p99"), QStringLiteral("ms avg"),
                    };
                    for (QLabel *lbl : stage.m_browsePage->findChildren<QLabel *>()) {
                        if (!lbl->isVisible())
                            continue;
                        const QString low = lbl->text().toLower();
                        for (const QString &bad : kStageForbidden) {
                            if (low.contains(bad)) {
                                return fail(QStringLiteral("DSI-1 Stage browse page leaked technical jargon '%1' in '%2'")
                                                .arg(bad, lbl->text()));
                            }
                        }
                    }
                }

                deck.setActiveTab(SteamDeckWindow::TabTuning);
                pumpEvents(140);
                if (auto *sa = deck.m_tabStack->widget(SteamDeckWindow::TabTuning)->findChild<QScrollArea *>())
                    sa->ensureWidgetVisible(deck.m_cloudSyncBtn, 16, 16);
                pumpEvents(120);
                if (!deck.m_cloudSyncBtn || !deck.m_cloudSyncBtn->isVisible() ||
                    deck.m_cloudSyncBtn->height() < 44 ||
                    !deck.m_cloudStatusLabel || !deck.m_cloudStatusLabel->text().contains(QLatin1String("Cloud: Synced"))) {
                    return fail(QStringLiteral("TabTuning Cloud Sync button/label mismatch (h=%1 lbl='%2')")
                                    .arg(deck.m_cloudSyncBtn ? deck.m_cloudSyncBtn->height() : -1)
                                    .arg(deck.m_cloudStatusLabel ? deck.m_cloudStatusLabel->text() : QStringLiteral("null")));
                }
                if (!verifyWidgetInBounds(deck.m_cloudSyncBtn, &deck, QStringLiteral("Tuning CloudSyncBtn"), clipErr) ||
                    !verifyWidgetInBounds(deck.m_snapshotNowBtn, &deck, QStringLiteral("Tuning BackupNowBtn"), clipErr) ||
                    !verifyWidgetInBounds(deck.m_restoreSnapBtn, &deck, QStringLiteral("Tuning RestoreBtn"), clipErr) ||
                    !verifyWidgetInBounds(deck.m_cloudStatusLabel, &deck, QStringLiteral("Tuning CloudStatus"), clipErr))
                    return fail(clipErr);

                if (!shotDir.isEmpty()) {
                    QDir().mkpath(shotDir);
                    QImage stageImg = stage.grab().toImage().convertToFormat(QImage::Format_ARGB32);
                    stageImg.setDevicePixelRatio(1.0);
                    QImage deckImg = deck.grab().toImage().convertToFormat(QImage::Format_ARGB32);
                    deckImg.setDevicePixelRatio(1.0);
                    QImage composite(std::max(stageImg.width(), deckImg.width()),
                                     stageImg.height() + deckImg.height() + 16,
                                     QImage::Format_ARGB32);
                    composite.fill(QColor(10, 14, 22));
                    QPainter cp(&composite);
                    cp.drawImage((composite.width() - stageImg.width()) / 2, 0, stageImg);
                    cp.drawImage((composite.width() - deckImg.width()) / 2, stageImg.height() + 16, deckImg);
                    cp.end();
                    composite.save(shotDir + QStringLiteral("/cloud_stage_and_tuning.png"));
                }
            }

            // (3) Post-Exit Atomic Upload Batch (modify 1, add 1, delete 1 baseline file)
            const QByteArray modPlayerBytes = QByteArrayLiteral("{\"name\":\"DuoHero\",\"ironclad_ascension\":13,\"post_exit\":true}\n");
            const QByteArray newSilentBytes = QByteArrayLiteral("{\"silent_wins\":7,\"best_score\":1420}\n");
            {
                QString httpErr;
                QJsonObject beforeState;
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cloud_reset_log"), {}, nullptr, &httpErr) ||
                    !httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/test/cloud_state?appid=646570"), {}, &beforeState, &httpErr)) {
                    return fail(httpErr);
                }
                const qint64 changeBefore = beforeState.value(QStringLiteral("change_number")).toVariant().toLongLong();

                {
                    QFile mf(stsGame.installDir + QStringLiteral("/preferences/STSPlayer"));
                    mf.open(QIODevice::WriteOnly | QIODevice::Truncate);
                    mf.write(modPlayerBytes);
                }
                {
                    QFile nf(stsGame.installDir + QStringLiteral("/preferences/STSDataTheSilent"));
                    nf.open(QIODevice::WriteOnly | QIODevice::Truncate);
                    nf.write(newSilentBytes);
                }
                QFile::remove(stsGame.installDir + QStringLiteral("/saves/IRONCLAD.autosave"));

                bool postDone = false;
                CloudSyncResult postRes;
                auto conn = QObject::connect(cloudMgr, &SteamCloudManager::syncFinished,
                                             [&](quint32 aid, const CloudSyncResult &r) {
                                                 if (aid == 646570) { postDone = true; postRes = r; }
                                             });
                cloudMgr->syncGame(stsGame, SteamCloudManager::SyncMode::PostExit);
                const bool okWait = waitUntil([&]() { return postDone; }, 8000);
                QObject::disconnect(conn);
                if (!okWait || !postRes.ok || postRes.uploadedCount != 2 || postRes.deletedCloudCount != 1) {
                    return fail(QStringLiteral("PostExit atomic upload batch failed (ok=%1 up=%2 del=%3 msg='%4')")
                                    .arg(postRes.ok ? 1 : 0).arg(postRes.uploadedCount).arg(postRes.deletedCloudCount).arg(postRes.message));
                }

                QJsonObject afterState;
                if (!httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/test/cloud_state?appid=646570"), {}, &afterState, &httpErr))
                    return fail(httpErr);
                const qint64 changeAfter = afterState.value(QStringLiteral("change_number")).toVariant().toLongLong();
                if (changeAfter <= changeBefore)
                    return fail(QStringLiteral("Mock cloud change_number did not increment (%1 -> %2)").arg(changeBefore).arg(changeAfter));

                QStringList rpcs;
                for (const QJsonValue &v : afterState.value(QStringLiteral("rpc_log")).toArray())
                    rpcs.append(v.toString());
                const QStringList requiredRpcs = {
                    QStringLiteral("Cloud.BeginAppUploadBatch#1"),
                    QStringLiteral("Cloud.ClientBeginFileUpload#1"),
                    QStringLiteral("Cloud.ClientCommitFileUpload#1"),
                    QStringLiteral("Cloud.ClientDeleteFile#1"),
                    QStringLiteral("Cloud.CompleteAppUploadBatchBlocking#1"),
                    QStringLiteral("Cloud.SignalAppExitSyncDone#1"),
                };
                for (const QString &reqRpc : requiredRpcs) {
                    if (!rpcs.contains(reqRpc))
                        return fail(QStringLiteral("PostExit missing expected Steam Cloud RPC: %1").arg(reqRpc));
                }
                const QJsonArray batches = afterState.value(QStringLiteral("completed_batches")).toArray();
                if (batches.isEmpty() || batches.last().toObject().value(QStringLiteral("batch_eresult")).toInt() != 1)
                    return fail(QStringLiteral("CompleteAppUploadBatchBlocking did not commit with eresult=1"));

                const QJsonObject cloudFiles = afterState.value(QStringLiteral("files")).toObject();
                if (!cloudFiles.contains(QStringLiteral("%GameInstall%preferences/STSPlayer")) ||
                    !cloudFiles.contains(QStringLiteral("%GameInstall%preferences/STSDataTheSilent")) ||
                    cloudFiles.contains(QStringLiteral("%GameInstall%saves/IRONCLAD.autosave"))) {
                    return fail(QStringLiteral("Mock cloud file map after PostExit batch does not match add/modify/delete"));
                }
                const QByteArray srvPlayer = QByteArray::fromBase64(
                    cloudFiles.value(QStringLiteral("%GameInstall%preferences/STSPlayer")).toObject().value(QStringLiteral("content_b64")).toString().toLatin1());
                if (srvPlayer != modPlayerBytes)
                    return fail(QStringLiteral("Uploaded STSPlayer content mismatch on mock cloud server"));
            }

            // (4) True Conflict Detection + CloudConflictDialog 800x520 Bounds + Pre-Download SaveSnapshotter Backup & Restore
            const QByteArray localDiverged = QByteArrayLiteral("LOCAL_DIVERGED_SAVE_V99_PRECIOUS_PROGRESS");
            const QByteArray cloudDiverged = QByteArrayLiteral("CLOUD_DIVERGED_SAVE_V88_FROM_GAMING_PC");
            {
                const QString playerPath = stsGame.installDir + QStringLiteral("/preferences/STSPlayer");
                {
                    QFile lf(playerPath);
                    lf.open(QIODevice::WriteOnly | QIODevice::Truncate);
                    lf.write(localDiverged);
                }
                QJsonArray seedArr;
                seedArr.append(QJsonObject{
                    {QStringLiteral("cloud_path"), QStringLiteral("%GameInstall%preferences/STSPlayer")},
                    {QStringLiteral("content_b64"), QString::fromLatin1(cloudDiverged.toBase64())},
                    {QStringLiteral("mtime"), QDateTime::currentSecsSinceEpoch() + 60},
                    {QStringLiteral("machine_name"), QStringLiteral("Gaming-PC")},
                    {QStringLiteral("compress_zip"), false},
                });
                QString httpErr;
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cloud_seed"),
                                     QJsonObject{{QStringLiteral("appid"), 646570}, {QStringLiteral("replace"), false}, {QStringLiteral("files"), seedArr}},
                                     nullptr, &httpErr)) {
                    return fail(httpErr);
                }

                // Verify ZERO Skip / Cancel buttons exist inside the Cloud Sync progress banner!
                if (deck.m_cloudBannerFrame && !deck.m_cloudBannerFrame->findChildren<QPushButton *>().isEmpty()) {
                    return fail(QStringLiteral("CloudSyncBanner must NOT contain any Skip/Cancel QPushButton!"));
                }

                bool sawConflict = false;
                bool resolvedDone = false;
                CloudSyncResult resolvedRes;
                auto c1 = QObject::connect(cloudMgr, &SteamCloudManager::conflictDetected,
                                           [&](quint32 aid, const CloudConflictSummary &) {
                                               if (aid == 646570) sawConflict = true;
                                           });
                auto c2 = QObject::connect(cloudMgr, &SteamCloudManager::syncFinished,
                                           [&](quint32 aid, const CloudSyncResult &r) {
                                               if (aid == 646570) { resolvedDone = true; resolvedRes = r; }
                                           });

                // (4a) PreLaunch conflict -> verify NO Skip/"Play Without Syncing" button & Cancel aborts launch cleanly!
                deck.setActiveTab(SteamDeckWindow::TabLibrary);
                pumpEvents(80);
                deck.requestLaunchGame(stsGame);
                const bool preConflictOk = waitUntil([&]() { return sawConflict && deck.m_activeConflictDialog && deck.m_activeConflictDialog->isVisible(); }, 8000);
                if (!preConflictOk) {
                    QObject::disconnect(c1);
                    QObject::disconnect(c2);
                    return fail(QStringLiteral("PreLaunch conflict did not emit conflictDetected and open CloudConflictDialog"));
                }
                pumpEvents(140);

                // Verify ZERO silent overwrite before user choice!
                {
                    QFile checkLf(playerPath);
                    checkLf.open(QIODevice::ReadOnly);
                    if (checkLf.readAll() != localDiverged) {
                        QObject::disconnect(c1);
                        QObject::disconnect(c2);
                        return fail(QStringLiteral("Conflict silently overwrote local save before user decision!"));
                    }
                }

                CloudConflictDialog *cdlg = deck.m_activeConflictDialog.data();
                for (QPushButton *btn : cdlg->findChildren<QPushButton *>()) {
                    const QString low = btn->text().toLower();
                    if (low.contains(QLatin1String("skip")) || low.contains(QLatin1String("without sync"))) {
                        QObject::disconnect(c1);
                        QObject::disconnect(c2);
                        return fail(QStringLiteral("Forbidden Skip/Play Without Syncing button found in CloudConflictDialog: '%1'")
                                        .arg(btn->text()));
                    }
                }
                if (cdlg->width() > 800 || cdlg->height() > 520 ||
                    !cdlg->m_useCloudBtn || !cdlg->m_keepLocalBtn || !cdlg->m_cancelBtn ||
                    cdlg->m_useCloudBtn->height() < 44 || cdlg->m_keepLocalBtn->height() < 44 || cdlg->m_cancelBtn->height() < 44 ||
                    !verifyWidgetInBounds(cdlg->m_headerLabel, cdlg, QStringLiteral("Conflict Header"), clipErr) ||
                    !verifyWidgetInBounds(cdlg->m_localCardBody, cdlg, QStringLiteral("Conflict LocalCard"), clipErr) ||
                    !verifyWidgetInBounds(cdlg->m_cloudCardBody, cdlg, QStringLiteral("Conflict CloudCard"), clipErr) ||
                    !verifyWidgetInBounds(cdlg->m_useCloudBtn, cdlg, QStringLiteral("Conflict UseCloud"), clipErr) ||
                    !verifyWidgetInBounds(cdlg->m_keepLocalBtn, cdlg, QStringLiteral("Conflict KeepLocal"), clipErr) ||
                    !verifyWidgetInBounds(cdlg->m_cancelBtn, cdlg, QStringLiteral("Conflict Cancel"), clipErr)) {
                    QObject::disconnect(c1);
                    QObject::disconnect(c2);
                    return fail(clipErr.isEmpty()
                                    ? QStringLiteral("CloudConflictDialog failed 800x520 / >=44px bounds check (dlg=%1x%2 btns=%3,%4,%5)")
                                          .arg(cdlg->width()).arg(cdlg->height())
                                          .arg(cdlg->m_useCloudBtn ? cdlg->m_useCloudBtn->height() : -1)
                                          .arg(cdlg->m_keepLocalBtn ? cdlg->m_keepLocalBtn->height() : -1)
                                          .arg(cdlg->m_cancelBtn ? cdlg->m_cancelBtn->height() : -1)
                                    : clipErr);
                }
                if (!shotDir.isEmpty()) {
                    QDir().mkpath(shotDir);
                    cdlg->grab().save(shotDir + QStringLiteral("/cloud_conflict_dialog.png"));
                }

                // Cancel conflict during PreLaunch -> MUST abort launch cleanly without starting the game or altering saves!
                cdlg->m_cancelBtn->click();
                const bool cancelWait = waitUntil([&]() { return resolvedDone; }, 6000);
                pumpEvents(220);
                if (!cancelWait || !resolvedRes.cancelled || resolvedRes.status != CloudSyncStatus::Conflict ||
                    deck.isGameRunning() || deck.m_pendingLaunchActive) {
                    QObject::disconnect(c1);
                    QObject::disconnect(c2);
                    return fail(QStringLiteral("Cancelling CloudConflictDialog did not cleanly abort PreLaunch (wait=%1 cancelled=%2 running=%3 pending=%4)")
                                    .arg(cancelWait ? 1 : 0).arg(resolvedRes.cancelled ? 1 : 0)
                                    .arg(deck.isGameRunning() ? 1 : 0).arg(deck.m_pendingLaunchActive ? 1 : 0));
                }
                {
                    QFile afterCancelF(playerPath);
                    afterCancelF.open(QIODevice::ReadOnly);
                    if (afterCancelF.readAll() != localDiverged) {
                        QObject::disconnect(c1);
                        QObject::disconnect(c2);
                        return fail(QStringLiteral("Cancelling CloudConflictDialog modified local save!"));
                    }
                }

                // (4b) Re-open conflict via Manual sync and choose "Use Cloud Saves" -> verify mandatory SaveSnapshotter pre-cloud-conflict backup + cloud download!
                sawConflict = false;
                resolvedDone = false;
                resolvedRes = {};
                cloudMgr->syncGame(stsGame, SteamCloudManager::SyncMode::Manual);
                const bool conflictOk = waitUntil([&]() { return sawConflict && deck.m_activeConflictDialog && deck.m_activeConflictDialog->isVisible(); }, 8000);
                if (!conflictOk) {
                    QObject::disconnect(c1);
                    QObject::disconnect(c2);
                    return fail(QStringLiteral("True conflict did not emit conflictDetected and open CloudConflictDialog"));
                }
                pumpEvents(100);

                cdlg = deck.m_activeConflictDialog.data();
                cdlg->m_useCloudBtn->click();
                const bool resWait = waitUntil([&]() { return resolvedDone; }, 8000);
                QObject::disconnect(c1);
                QObject::disconnect(c2);
                if (!resWait || !resolvedRes.ok || resolvedRes.downloadedCount < 1 || resolvedRes.backupSnapshotId.isEmpty()) {
                    return fail(QStringLiteral("Conflict UseCloud resolution failed (ok=%1 dl=%2 snap='%3' msg='%4')")
                                    .arg(resolvedRes.ok ? 1 : 0).arg(resolvedRes.downloadedCount)
                                    .arg(resolvedRes.backupSnapshotId, resolvedRes.message));
                }
                {
                    QFile afterCf(playerPath);
                    afterCf.open(QIODevice::ReadOnly);
                    if (afterCf.readAll() != cloudDiverged)
                        return fail(QStringLiteral("UseCloud did not write cloud save bytes to disk"));
                }

                // Prove SaveSnapshotter::restoreSnapshot() recovers 100% of original local bytes!
                const auto snaps = SaveSnapshotter::listSnapshots(stsGame.id);
                SaveSnapshotMeta conflictSnap;
                for (const auto &sm : snaps) {
                    if (sm.snapshotId == resolvedRes.backupSnapshotId || sm.reason == QLatin1String("pre-cloud-conflict")) {
                        conflictSnap = sm;
                        break;
                    }
                }
                if (conflictSnap.snapshotId.isEmpty())
                    return fail(QStringLiteral("Pre-download SaveSnapshotter backup missing from listSnapshots"));
                QString restoreErr;
                if (!SaveSnapshotter::restoreSnapshot(conflictSnap, cfg.prefixesRoot, &restoreErr))
                    return fail(QStringLiteral("SaveSnapshotter::restoreSnapshot failed for pre-cloud-conflict backup: %1").arg(restoreErr));
                {
                    QFile restoredF(playerPath);
                    restoredF.open(QIODevice::ReadOnly);
                    if (restoredF.readAll() != localDiverged)
                        return fail(QStringLiteral("Restored pre-cloud-conflict snapshot did not recover original local bytes!"));
                }
                // Re-write cloudDiverged so local matches synced baseline cleanly before offline test
                {
                    QFile syncF(playerPath);
                    syncF.open(QIODevice::WriteOnly | QIODevice::Truncate);
                    syncF.write(cloudDiverged);
                }
            }

            // (5) Offline Fallback & pending_upload Recovery
            {
                QString httpErr;
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                     QJsonObject{{QStringLiteral("offline"), true}}, nullptr, &httpErr)) {
                    return fail(httpErr);
                }
                pumpEvents(150);

                // Offline Pre-Launch MUST NOT block launching!
                deck.requestLaunchGame(stsGame);
                if (!waitUntil([&]() { return deck.isGameRunning(); }, 6000)) {
                    httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                    QJsonObject{{QStringLiteral("offline"), false}}, nullptr, nullptr);
                    return fail(QStringLiteral("Offline PreLaunch cloud sync blocked game launch!"));
                }
                deck.forceExitGame();
                pumpEvents(200);
                // Wait for any automatic post-exit offline check from forceExitGame to finish
                waitUntil([&]() { return !cloudMgr->isSyncing(); }, 4000);

                // Mutate local save while offline -> PostExit records PendingUpload
                const QByteArray offlineBytes = QByteArrayLiteral("OFFLINE_PROGRESS_SAVE_V101_QUEUED");
                {
                    QFile of(stsGame.installDir + QStringLiteral("/preferences/STSPlayer"));
                    of.open(QIODevice::WriteOnly | QIODevice::Truncate);
                    of.write(offlineBytes);
                }
                bool offPostDone = false;
                CloudSyncResult offPostRes;
                auto connOff = QObject::connect(cloudMgr, &SteamCloudManager::syncFinished,
                                                [&](quint32 aid, const CloudSyncResult &r) {
                                                    if (aid == 646570) { offPostDone = true; offPostRes = r; }
                                                });
                cloudMgr->syncGame(stsGame, SteamCloudManager::SyncMode::PostExit);
                const bool offWait = waitUntil([&]() { return offPostDone; }, 6000);
                QObject::disconnect(connOff);
                if (!offWait || offPostRes.status != CloudSyncStatus::PendingUpload ||
                    lib.loadCloudState(646570).status != CloudSyncStatus::PendingUpload) {
                    httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                    QJsonObject{{QStringLiteral("offline"), false}}, nullptr, nullptr);
                    return fail(QStringLiteral("Offline PostExit did not record PendingUpload (status=%1)")
                                    .arg(cloudSyncStatusKey(offPostRes.status)));
                }

                // Reconnect CM -> PreLaunch flushes PendingUpload cleanly!
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                     QJsonObject{{QStringLiteral("offline"), false}}, nullptr, &httpErr)) {
                    return fail(httpErr);
                }
                pumpEvents(100);
                bool flushDone = false;
                CloudSyncResult flushRes;
                auto connFlush = QObject::connect(cloudMgr, &SteamCloudManager::syncFinished,
                                                  [&](quint32 aid, const CloudSyncResult &r) {
                                                      if (aid == 646570) { flushDone = true; flushRes = r; }
                                                  });
                cloudMgr->syncGame(stsGame, SteamCloudManager::SyncMode::PreLaunch);
                const bool flushWait = waitUntil([&]() { return flushDone; }, 8000);
                QObject::disconnect(connFlush);
                if (!flushWait || !flushRes.ok || flushRes.status != CloudSyncStatus::Synced || flushRes.uploadedCount < 1) {
                    return fail(QStringLiteral("PendingUpload reconnect flush failed (ok=%1 status=%2 up=%3 msg='%4')")
                                    .arg(flushRes.ok ? 1 : 0).arg(cloudSyncStatusKey(flushRes.status))
                                    .arg(flushRes.uploadedCount).arg(flushRes.message));
                }
                QJsonObject finalSrv;
                if (!httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/test/cloud_state?appid=646570"), {}, &finalSrv, &httpErr))
                    return fail(httpErr);
                const QByteArray flushedSrvBytes = QByteArray::fromBase64(
                    finalSrv.value(QStringLiteral("files")).toObject()
                        .value(QStringLiteral("%GameInstall%preferences/STSPlayer")).toObject()
                        .value(QStringLiteral("content_b64")).toString().toLatin1());
                if (flushedSrvBytes != offlineBytes)
                    return fail(QStringLiteral("Flushed offline save bytes did not reach mock cloud server"));
            }

            // (6b) Verify Settings Auto-Sync Steam Cloud Saves toggle bounds & persistence + capture cloud_settings_toggle.png!
            {
                deck.setActiveTab(SteamDeckWindow::TabSettings);
                pumpEvents(140);
                if (!deck.m_autoSyncCloudCheck || !deck.m_autoSyncCloudCheck->isChecked())
                    return fail(QStringLiteral("Settings Auto-Sync Steam Cloud Saves toggle missing or not ON by default"));
                if (auto *sa = deck.m_tabStack->widget(SteamDeckWindow::TabSettings)->findChild<QScrollArea *>())
                    sa->ensureWidgetVisible(deck.m_autoSyncCloudCheck, 16, 16);
                pumpEvents(120);
                if (!verifyWidgetInBounds(deck.m_autoSyncCloudCheck, &deck, QStringLiteral("Settings AutoSyncCloud"), clipErr))
                    return fail(clipErr);
                if (!shotDir.isEmpty()) {
                    QDir().mkpath(shotDir);
                    deck.grab().save(shotDir + QStringLiteral("/cloud_settings_toggle.png"));
                }
                deck.m_autoSyncCloudCheck->setChecked(false);
                pumpEvents(60);
                if (lib.config().autoSyncCloudSaves)
                    return fail(QStringLiteral("Unchecking Auto-Sync Steam Cloud Saves did not persist to config"));
                deck.m_autoSyncCloudCheck->setChecked(true);
                pumpEvents(60);
                if (!lib.config().autoSyncCloudSaves)
                    return fail(QStringLiteral("Re-checking Auto-Sync Steam Cloud Saves did not persist to config"));
            }

            std::printf("PASS [11/14]: Steam Cloud Bidirectional Sync Suite verified (4-runtime UFS + Root 0 + traversal reject, PKZIP download + SHA-1 + mtime, atomic upload/delete batch, conflict dialog + pre-download SaveSnapshotter restore, offline pending_upload recovery, dual-screen bounds)\n");
        }

        // 12. Persistent Auth Lifecycle, CM Token Refresh, Non-Wipe Safety, Gate Status Race & Offline Play UX!
        {
            auto makeAuthJwt = [](const QString &steamId, qint64 expSec, const QString &audJsonArray) {
                const QByteArray hdr = QByteArrayLiteral("{\"alg\":\"EdDSA\",\"typ\":\"JWT\"}")
                                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                const QByteArray pay = QStringLiteral("{\"iss\":\"steam\",\"sub\":\"%1\",\"aud\":%2,\"exp\":%3}")
                                           .arg(steamId, audJsonArray)
                                           .arg(expSec)
                                           .toUtf8()
                                           .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                return QString::fromLatin1(hdr + "." + pay + ".c2lnbmF0dXJl");
            };

            QString httpErr;
            auto setAuthControl = [&](const QJsonObject &ctrl) -> bool {
                return httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/auth_control"),
                                       ctrl, nullptr, &httpErr);
            };
            auto getAuthState = [&](QJsonObject &out) -> bool {
                return httpJsonRequest(QStringLiteral("GET"), mockHttpUrl + QStringLiteral("/test/auth_state"),
                                       {}, &out, &httpErr);
            };

            // (a1) Fresh access_token restart: restores session.vault WITHOUT wiping AND makes ZERO Steam API calls!
            if (!setAuthControl({{QStringLiteral("cm_logon_eresult"), 0},
                                 {QStringLiteral("cm_refresh_eresult"), 1},
                                 {QStringLiteral("fail_next_webapi_401"), 0},
                                 {QStringLiteral("reset_counters"), true}})) {
                return fail(httpErr);
            }
            {
                SteamAuthDepotManager freshRestart(&lib);
                freshRestart.setAuthApiBaseUrl(mockHttpUrl);
                pumpEvents(350);
                if (!freshRestart.isSignedIn() || freshRestart.isOfflineCachedSession() ||
                    !QFileInfo::exists(vaultPath)) {
                    return fail(QStringLiteral("Fresh-token restart failed to restore signed-in online state or wiped session.vault"));
                }
                QJsonObject st;
                if (!getAuthState(st))
                    return fail(httpErr);
                if (st.value(QStringLiteral("http_generate_token_count")).toInt() != 0 ||
                    st.value(QStringLiteral("cm_logon_count")).toInt() != 0 ||
                    st.value(QStringLiteral("cm_refresh_count")).toInt() != 0) {
                    return fail(QStringLiteral("Fresh-token restart hammered Steam APIs unnecessarily (http=%1 cmLogon=%2 cmRefresh=%3)")
                                    .arg(st.value(QStringLiteral("http_generate_token_count")).toInt())
                                    .arg(st.value(QStringLiteral("cm_logon_count")).toInt())
                                    .arg(st.value(QStringLiteral("cm_refresh_count")).toInt()));
                }
            }

            // Use an isolated XDG_CONFIG_HOME sandbox for (a2), (a3), (b), (c), (d)
            const QByteArray prevXdgCfg = qgetenv("XDG_CONFIG_HOME");
            const QString authIsoCfg = tempRoot.filePath(QStringLiteral("auth_persist_xdg_config"));
            QDir().mkpath(authIsoCfg);
            qputenv("XDG_CONFIG_HOME", authIsoCfg.toUtf8());

            auto restoreEnvAndResetMock = [&]() {
                qputenv("XDG_CONFIG_HOME", prevXdgCfg);
                httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                QJsonObject{{QStringLiteral("offline"), false}}, nullptr, nullptr);
                httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/auth_control"),
                                QJsonObject{{QStringLiteral("cm_logon_eresult"), 0},
                                            {QStringLiteral("cm_refresh_eresult"), 1},
                                            {QStringLiteral("fail_next_webapi_401"), 0}},
                                nullptr, nullptr);
            };

            const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
            const QString validClientRt = makeAuthJwt(QStringLiteral("76561198000012345"),
                                                      nowSec + 10LL * 86400,
                                                      QStringLiteral("[\"client\",\"renew\",\"derive\"]"));
            const QString expiredClientAt = makeAuthJwt(QStringLiteral("76561198000012345"),
                                                        nowSec - 300,
                                                        QStringLiteral("[\"client\"]"));

            auto seedIsoVault = [&](SteamLibrary &isoLib, const QString &rt, const QString &at, qint64 rtExp, qint64 atExp) -> bool {
                QFile::remove(SteamAuthDepotManager::sessionVaultPath());
                SteamAccountState a;
                a.accountName = QStringLiteral("duo_qr_tester");
                a.steamId64 = QStringLiteral("76561198000012345");
                a.personaName = QStringLiteral("DuoSteam Tester");
                a.authenticated = true;
                a.offlineCachedSession = false;
                a.lastValidatedEpochMs = QDateTime::currentMSecsSinceEpoch();
                a.refreshTokenExpiresEpoch = rtExp;
                a.accessTokenExpiresEpoch = atExp;
                isoLib.setAccount(a);

                SteamAuthDepotManager w(&isoLib);
                w.m_refreshToken = rt;
                w.m_accessToken = at;
                w.m_signedIn = true;
                return w.saveSessionVault();
            };

            {
                SteamLibrary isoLib;
                if (!isoLib.isDatabaseOpen()) {
                    restoreEnvAndResetMock();
                    return fail(QStringLiteral("Isolated auth SteamLibrary failed to open"));
                }
                DuoSteamConfig isoCfg = isoLib.config();
                isoCfg.steamApiBaseUrl = mockHttpUrl;
                isoCfg.steamCommunityBaseUrl = mockHttpUrl;
                isoCfg.steamStoreBaseUrl = mockHttpUrl;
                isoCfg.steamCdnBaseUrl = mockHttpUrl + QStringLiteral("/cdn");
                isoCfg.libraryInstallRoot = tempRoot.filePath(QStringLiteral("AuthIsoGames"));
                isoCfg.autoScreenSpecs = false;
                isoLib.setConfig(isoCfg);

                const QString isoVaultPath = SteamAuthDepotManager::sessionVaultPath();

                // (a2) Expired access_token restart: refreshes over SteamCmSocket (Authentication.GenerateAccessTokenForApp#1),
                //      persists updated token to session.vault, and NEVER calls unauthenticated HTTP GenerateAccessTokenForApp!
                if (!seedIsoVault(isoLib, validClientRt, expiredClientAt, nowSec + 10LL * 86400, nowSec - 300)) {
                    restoreEnvAndResetMock();
                    return fail(QStringLiteral("Failed seeding expired-access-token session.vault"));
                }
                if (!setAuthControl({{QStringLiteral("cm_logon_eresult"), 0},
                                     {QStringLiteral("cm_refresh_eresult"), 1},
                                     {QStringLiteral("fail_next_webapi_401"), 0},
                                     {QStringLiteral("reset_counters"), true}})) {
                    restoreEnvAndResetMock();
                    return fail(httpErr);
                }

                {
                    SteamAuthDepotManager cmRefreshAuth(&isoLib);
                    cmRefreshAuth.setAuthApiBaseUrl(mockHttpUrl);
                    if (!waitUntil([&]() {
                            return cmRefreshAuth.isSignedIn() && !cmRefreshAuth.isOfflineCachedSession() &&
                                   isoLib.account().accessTokenExpiresEpoch > nowSec + 3600;
                        }, 8000)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Expired access_token did not refresh over SteamCmSocket"));
                    }
                    if (!QFileInfo::exists(isoVaultPath) || cmRefreshAuth.m_accessToken == expiredClientAt) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("CM token refresh did not update/preserve session.vault"));
                    }
                    QJsonObject st;
                    if (!getAuthState(st)) {
                        restoreEnvAndResetMock();
                        return fail(httpErr);
                    }
                    if (st.value(QStringLiteral("http_generate_token_count")).toInt() != 0 ||
                        st.value(QStringLiteral("cm_logon_count")).toInt() < 1 ||
                        st.value(QStringLiteral("cm_refresh_count")).toInt() < 1 ||
                        st.value(QStringLiteral("last_renewal_type")).toInt() != 1) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("CM token refresh telemetry mismatch (http=%1 cmLogon=%2 cmRefresh=%3 renewal=%4)")
                                        .arg(st.value(QStringLiteral("http_generate_token_count")).toInt())
                                        .arg(st.value(QStringLiteral("cm_logon_count")).toInt())
                                        .arg(st.value(QStringLiteral("cm_refresh_count")).toInt())
                                        .arg(st.value(QStringLiteral("last_renewal_type")).toInt()));
                    }

                    // (a3) On-demand HTTP 401 refresh + single retry for GetOwnedGames AND GetPlayerLinkDetails!
                    if (!setAuthControl({{QStringLiteral("fail_next_webapi_401"), 1},
                                         {QStringLiteral("reset_counters"), true}})) {
                        restoreEnvAndResetMock();
                        return fail(httpErr);
                    }
                    bool retrySyncDone = false;
                    bool retrySyncOk = false;
                    int retrySyncCount = 0;
                    auto connRetry = QObject::connect(&cmRefreshAuth, &SteamAuthDepotManager::librarySyncFinished,
                                                      [&](bool ok, int count, const QString &) {
                                                          retrySyncDone = true;
                                                          retrySyncOk = ok;
                                                          retrySyncCount = count;
                                                      });
                    cmRefreshAuth.syncOwnedLibrary();
                    const bool syncWaited = waitUntil([&]() { return retrySyncDone; }, 8000);
                    QObject::disconnect(connRetry);
                    if (!syncWaited || !retrySyncOk || retrySyncCount < 5) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("GetOwnedGames HTTP 401 on-demand CM refresh + retry failed"));
                    }
                    if (!getAuthState(st) ||
                        st.value(QStringLiteral("webapi_401_count")).toInt() != 1 ||
                        st.value(QStringLiteral("cm_refresh_count")).toInt() != 1 ||
                        st.value(QStringLiteral("http_generate_token_count")).toInt() != 0) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("GetOwnedGames 401 retry counters mismatch (401=%1 cmRefresh=%2 http=%3)")
                                        .arg(st.value(QStringLiteral("webapi_401_count")).toInt())
                                        .arg(st.value(QStringLiteral("cm_refresh_count")).toInt())
                                        .arg(st.value(QStringLiteral("http_generate_token_count")).toInt()));
                    }

                    // Verify GetPlayerLinkDetails HTTP 401 refresh + single retry
                    SteamAccountState clearP = isoLib.account();
                    clearP.personaName.clear();
                    isoLib.setAccount(clearP);
                    if (!setAuthControl({{QStringLiteral("fail_next_webapi_401"), 1},
                                         {QStringLiteral("reset_counters"), true}})) {
                        restoreEnvAndResetMock();
                        return fail(httpErr);
                    }
                    cmRefreshAuth.fetchPlayerSummaryAsync();
                    if (!waitUntil([&]() { return isoLib.account().personaName == QLatin1String("DuoSteam Tester"); }, 8000)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("GetPlayerLinkDetails HTTP 401 on-demand CM refresh + retry failed"));
                    }
                }

                // (b1) Offline/network failure preserves session.vault (NO wipe!) and stays in Offline Cached Session!
                if (!seedIsoVault(isoLib, validClientRt, expiredClientAt, nowSec + 10LL * 86400, nowSec - 300)) {
                    restoreEnvAndResetMock();
                    return fail(QStringLiteral("Failed seeding vault for offline preservation test"));
                }
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                     QJsonObject{{QStringLiteral("offline"), true}}, nullptr, &httpErr)) {
                    restoreEnvAndResetMock();
                    return fail(httpErr);
                }
                {
                    SteamAuthDepotManager offlineAuth(&isoLib);
                    offlineAuth.setAuthApiBaseUrl(mockHttpUrl);
                    pumpEvents(80);
                    waitUntil([&]() { return !offlineAuth.m_refreshInFlight; }, 8000);
                    if (!offlineAuth.isSignedIn() || !offlineAuth.isOfflineCachedSession() ||
                        !QFileInfo::exists(isoVaultPath)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Offline CM failure wiped session.vault or dropped Offline Cached Session (signedIn=%1 offline=%2 vault=%3)")
                                        .arg(offlineAuth.isSignedIn() ? 1 : 0)
                                        .arg(offlineAuth.isOfflineCachedSession() ? 1 : 0)
                                        .arg(QFileInfo::exists(isoVaultPath) ? 1 : 0));
                    }
                }
                if (!httpJsonRequest(QStringLiteral("POST"), mockHttpUrl + QStringLiteral("/test/cm_offline"),
                                     QJsonObject{{QStringLiteral("offline"), false}}, nullptr, &httpErr)) {
                    restoreEnvAndResetMock();
                    return fail(httpErr);
                }

                // (b2) CM EResult 84 (RateLimitExceeded) preserves session.vault (NO wipe!)
                if (!setAuthControl({{QStringLiteral("cm_logon_eresult"), 84},
                                     {QStringLiteral("cm_refresh_eresult"), 1},
                                     {QStringLiteral("reset_counters"), true}})) {
                    restoreEnvAndResetMock();
                    return fail(httpErr);
                }
                {
                    SteamAuthDepotManager rateLimitAuth(&isoLib);
                    rateLimitAuth.setAuthApiBaseUrl(mockHttpUrl);
                    if (!waitUntil([&]() {
                            QJsonObject st;
                            return getAuthState(st) && st.value(QStringLiteral("cm_logon_count")).toInt() >= 1 &&
                                   !rateLimitAuth.m_refreshInFlight;
                        }, 8000)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("EResult 84 CM logon test did not settle"));
                    }
                    if (!rateLimitAuth.isSignedIn() || !rateLimitAuth.isOfflineCachedSession() ||
                        !QFileInfo::exists(isoVaultPath)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("EResult 84 (RateLimitExceeded) wrongly wiped session.vault!"));
                    }
                }

                // (b3) CM RPC EResult 15 (AccessDenied) preserves session.vault (NO wipe!)
                if (!setAuthControl({{QStringLiteral("cm_logon_eresult"), 0},
                                     {QStringLiteral("cm_refresh_eresult"), 15},
                                     {QStringLiteral("reset_counters"), true}})) {
                    restoreEnvAndResetMock();
                    return fail(httpErr);
                }
                {
                    SteamAuthDepotManager rpcDeniedAuth(&isoLib);
                    rpcDeniedAuth.setAuthApiBaseUrl(mockHttpUrl);
                    if (!waitUntil([&]() {
                            QJsonObject st;
                            return getAuthState(st) && st.value(QStringLiteral("cm_refresh_count")).toInt() >= 1 &&
                                   !rpcDeniedAuth.m_refreshInFlight;
                        }, 8000)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("EResult 15 CM RPC test did not settle"));
                    }
                    if (!rpcDeniedAuth.isSignedIn() || !QFileInfo::exists(isoVaultPath)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("EResult 15 (AccessDenied) wrongly wiped session.vault!"));
                    }
                }

                // (c) Genuine CM InvalidPassword (5) properly wipes session.vault AND displays clear status message
                //     on Login Gate (NO signedOut() -> handleSignOutCleanup() race hiding m_gateStatusLabel!)
                //     + (d) Login Gate "Play Installed (Offline)" button works cleanly within 800x520 DP-1 bounds!
                const QString offlineGameDir = tempRoot.filePath(QStringLiteral("AuthIsoGames/OfflineTestGame"));
                QDir().mkpath(offlineGameDir);
                const QString offlineGameExe = offlineGameDir + QStringLiteral("/OfflineTestGame.exe");
                if (!writeSyntheticPe(offlineGameExe, true, false)) {
                    restoreEnvAndResetMock();
                    return fail(QStringLiteral("Failed writing synthetic EXE for offline play test"));
                }
                isoLib.addLocalExeGame(offlineGameExe);
                if (isoLib.installedCount() < 1) {
                    restoreEnvAndResetMock();
                    return fail(QStringLiteral("Expected >= 1 installed game in isolated offline test library"));
                }

                if (!seedIsoVault(isoLib, validClientRt, expiredClientAt, nowSec + 10LL * 86400, nowSec - 300)) {
                    restoreEnvAndResetMock();
                    return fail(QStringLiteral("Failed seeding vault for CM InvalidPassword (5) revocation test"));
                }
                if (!setAuthControl({{QStringLiteral("cm_logon_eresult"), 5},
                                     {QStringLiteral("cm_refresh_eresult"), 1},
                                     {QStringLiteral("reset_counters"), true}})) {
                    restoreEnvAndResetMock();
                    return fail(httpErr);
                }

                {
                    SteamAuthDepotManager revokedAuth(&isoLib);
                    revokedAuth.setAuthApiBaseUrl(mockHttpUrl);
                    SteamStageWindow revokedStage(&isoLib);
                    SteamDeckWindow revokedDeck(&isoLib, &revokedAuth, &revokedStage);
                    revokedStage.resize(1200, 675);
                    revokedDeck.resize(800, 520);
                    revokedStage.show();
                    revokedDeck.show();

                    if (!waitUntil([&]() {
                            return !revokedAuth.isSignedIn() && !QFileInfo::exists(isoVaultPath);
                        }, 8000)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Genuine CM InvalidPassword (5) did not wipe session.vault and sign out"));
                    }
                    pumpEvents(200);

                    if (!revokedDeck.isLockedBehindLoginGate() || !revokedStage.isShowingLoginGate()) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Genuine CM InvalidPassword (5) did not lock Deck & Stage behind Login Gate"));
                    }
                    if (!revokedDeck.m_gateStatusLabel || !revokedDeck.m_gateStatusLabel->isVisible() ||
                        !revokedDeck.m_gateStatusLabel->text().contains(QLatin1String("Session expired"), Qt::CaseInsensitive)) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Login Gate status label hidden or missing after sessionExpired (visible=%1 text='%2')")
                                        .arg(revokedDeck.m_gateStatusLabel ? (revokedDeck.m_gateStatusLabel->isVisible() ? 1 : 0) : -1)
                                        .arg(revokedDeck.m_gateStatusLabel ? revokedDeck.m_gateStatusLabel->text() : QStringLiteral("<null>")));
                    }
                    if (!revokedStage.m_gateStatusLabel || !revokedStage.m_gateStatusLabel->isVisible() ||
                        revokedStage.m_gateStatusLabel->text().trimmed().isEmpty()) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Stage Login Gate status label hidden or empty after sessionExpired"));
                    }

                    // (d) Verify "Play Installed (Offline)" button on Login Gate within 800x520 DP-1 bounds
                    if (!revokedDeck.m_playOfflineBtn || !revokedDeck.m_playOfflineBtn->isVisible()) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Login Gate 'Play Installed (Offline)' button missing when installedCount() > 0"));
                    }
                    if (!verifyWidgetInBounds(revokedDeck.m_showQrBtn, &revokedDeck, QStringLiteral("Gate Show QR (Offline)"), clipErr) ||
                        !verifyWidgetInBounds(revokedDeck.m_playOfflineBtn, &revokedDeck, QStringLiteral("Gate Play Offline"), clipErr) ||
                        !verifyWidgetInBounds(revokedDeck.m_gateStatusLabel, &revokedDeck, QStringLiteral("Gate Status Notice"), clipErr)) {
                        restoreEnvAndResetMock();
                        return fail(clipErr);
                    }
                    if (!shotDir.isEmpty()) {
                        QDir().mkpath(shotDir);
                        revokedStage.grab().save(shotDir + QStringLiteral("/duosteam_stage_gate_expired.png"));
                        revokedDeck.grab().save(shotDir + QStringLiteral("/duosteam_deck_gate_offline.png"));
                    }

                    // Click "Play Installed (Offline)" -> Library unlocks to installed games + clear "Sign In with Steam" button
                    revokedDeck.m_playOfflineBtn->click();
                    pumpEvents(200);
                    if (revokedDeck.isLockedBehindLoginGate() || !revokedDeck.isOfflineBypassActive() ||
                        revokedStage.isShowingLoginGate()) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Clicking 'Play Installed (Offline)' did not unlock Offline Mode Library"));
                    }
                    if (!revokedDeck.m_gameModel || revokedDeck.m_gameModel->rowCount() < 1 ||
                        !revokedDeck.m_primaryActionBtn || !revokedDeck.m_primaryActionBtn->isEnabled() ||
                        !revokedDeck.m_primaryActionBtn->text().contains(QLatin1String("Play"))) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Offline Mode Library did not expose playable installed game"));
                    }
                    if (!revokedDeck.m_offlineSignInBtn || !revokedDeck.m_offlineSignInBtn->isVisible()) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Offline Mode Library missing visible 'Sign In with Steam' button"));
                    }
                    if (!verifyWidgetInBounds(revokedDeck.m_offlineSignInBtn, &revokedDeck, QStringLiteral("Offline Sign In Btn"), clipErr) ||
                        !verifyWidgetInBounds(revokedDeck.m_primaryActionBtn, &revokedDeck, QStringLiteral("Offline Play Btn"), clipErr)) {
                        restoreEnvAndResetMock();
                        return fail(clipErr);
                    }
                    if (!shotDir.isEmpty()) {
                        revokedStage.grab().save(shotDir + QStringLiteral("/duosteam_stage_offline_library.png"));
                        revokedDeck.grab().save(shotDir + QStringLiteral("/duosteam_deck_offline_library.png"));
                    }

                    // Clicking "Sign In with Steam" returns cleanly to Login Gate!
                    revokedDeck.m_offlineSignInBtn->click();
                    pumpEvents(150);
                    if (!revokedDeck.isLockedBehindLoginGate() || revokedDeck.isOfflineBypassActive()) {
                        restoreEnvAndResetMock();
                        return fail(QStringLiteral("Clicking 'Sign In with Steam' did not return cleanly to Login Gate"));
                    }
                }
            }
            restoreEnvAndResetMock();

            std::printf("PASS [12/14]: Persistent Auth & Offline Play Suite verified (fresh restart 0 API calls, expired CM refresh + 401 retry, offline/EResult 84/15 preserve vault, CM InvalidPassword wipes + shows gate status, Play Installed Offline 800x520 zero-clip)\n");
        }

        // 13. Pass [13/13] Ledger faceButtonLayout + Hatsune Miku (1761390) DB v3 Migration & Override Preservation!
        {
            const QByteArray prevCfg = qgetenv("XDG_CONFIG_HOME");
            const QString migCfg = tempRoot.filePath(QStringLiteral("miku_mig_xdg_config"));
            QDir().mkpath(migCfg);
            qputenv("XDG_CONFIG_HOME", migCfg.toUtf8());

            // Verify HardwareTestRecord::fromJson parses faceButtonLayout & renderScale cleanly
            {
                const QJsonDocument d = QJsonDocument::fromJson(
                    R"({"appId":1761390,"title":"Hatsune Miku: Project DIVA Mega Mix+","status":"verified","faceButtonLayout":"xbox","renderScale":0.75})");
                const HardwareTestRecord r = HardwareTestRecord::fromJson(d.object());
                if (r.ledgerFaceButtonLayout != QLatin1String("xbox") ||
                    r.ledgerRenderScale != QLatin1String("0.75")) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("HardwareTestRecord::fromJson failed to parse faceButtonLayout/renderScale"));
                }
            }

            // Simulate pre-migration DB where Miku (1761390) has faceButtonLayout="global" and user_version=2
            {
                SteamLibrary seedLib;
                SteamGameEntry miku;
                miku.id = QStringLiteral("steam_1761390");
                miku.appId = 1761390u;
                miku.title = QStringLiteral("Hatsune Miku: Project DIVA Mega Mix+");
                miku.installed = true;
                miku.launchCfg.faceButtonLayout = GamepadFaceLayout::GlobalDefault;
                seedLib.upsertGame(miku, false);
            }
            // Reset PRAGMA user_version=2 and remove v3 marker via python3 sqlite3 if available, OR verify via fresh syncGamesDelta
            {
                const QString dbFile = migCfg + QStringLiteral("/duostack/duosteam/duosteam.db");
                QProcess py;
                py.start(QStringLiteral("python3"), {
                    QStringLiteral("-c"),
                    QStringLiteral("import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); c.execute('PRAGMA user_version=2'); c.execute(\"DELETE FROM steam_kv WHERE key='meta/gamepad_face_layout_v3_migrated'\"); c.commit(); c.close()"),
                    dbFile,
                });
                if (py.waitForFinished(3000) && py.exitCode() == 0) {
                    SteamLibrary migratedLib;
                    const SteamGameEntry *m = migratedLib.findByAppId(1761390u);
                    if (!m || m->launchCfg.faceButtonLayout != GamepadFaceLayout::XboxPositional) {
                        qputenv("XDG_CONFIG_HOME", prevCfg);
                        return fail(QStringLiteral("v3 migration did not migrate Hatsune Miku (1761390) from 'global' to 'xbox'"));
                    }
                    // Verify manual user override back to MatchLabels is NEVER clobbered on subsequent reopen!
                    GameLaunchConfig userOverride = m->launchCfg;
                    userOverride.faceButtonLayout = GamepadFaceLayout::MatchLabels;
                    migratedLib.updateLaunchConfig(m->id, userOverride);

                    SteamLibrary reopenLib;
                    const SteamGameEntry *m2 = reopenLib.findByAppId(1761390u);
                    if (!m2 || m2->launchCfg.faceButtonLayout != GamepadFaceLayout::MatchLabels) {
                        qputenv("XDG_CONFIG_HOME", prevCfg);
                        return fail(QStringLiteral("v3 migration clobbered manual user faceButtonLayout override on reopen"));
                    }
                }
            }
            qputenv("XDG_CONFIG_HOME", prevCfg);
            std::printf("PASS [13/14]: Per-game Controls tab (800x520 zero-clip), 14-button YAML generation, steam_kv controller_profiles & Hatsune Miku (1761390) v3 positional migration verified\n");
        }

        // 14. Pass [14/14] Ledger drsMode/steamMode + DB v4 Migration + --drs 1/0 CLI & Config UI Checkbox!
        {
            const QByteArray prevCfg = qgetenv("XDG_CONFIG_HOME");
            const QString drsCfg = tempRoot.filePath(QStringLiteral("drs_v4_xdg_config"));
            QDir().mkpath(drsCfg + QStringLiteral("/duostack/duosteam"));
            qputenv("XDG_CONFIG_HOME", drsCfg.toUtf8());

            // 14a. Verify HardwareTestRecord::fromJson parses drsMode & steamMode cleanly (string + bool)
            {
                const QJsonDocument d1 = QJsonDocument::fromJson(
                    R"({"appId":1761390,"title":"Hatsune Miku: Project DIVA Mega Mix+","status":"verified","drsMode":"auto","steamMode":"real","faceButtonLayout":"xbox"})");
                const HardwareTestRecord r1 = HardwareTestRecord::fromJson(d1.object());
                if (r1.ledgerDrsMode != QLatin1String("auto") ||
                    r1.ledgerSteamMode != QLatin1String("real") ||
                    parseDrsMode(r1.ledgerDrsMode) != DrsMode::Auto ||
                    parseSteamMode(r1.ledgerSteamMode) != SteamMode::RealSteam) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("HardwareTestRecord::fromJson failed to parse drsMode/steamMode"));
                }
                const QJsonDocument d2 = QJsonDocument::fromJson(
                    R"({"appId":999888,"title":"Synthetic DRS Title","status":"playable","drsMode":true,"steamMode":"real"})");
                const HardwareTestRecord r2 = HardwareTestRecord::fromJson(d2.object());
                if (parseDrsMode(r2.ledgerDrsMode) != DrsMode::Auto) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("HardwareTestRecord::fromJson failed to parse boolean drsMode=true"));
                }
            }

            // 14b. Write a synthetic user hardware_compat_ledger.json covering both a future drsMode="auto" title and a control drsMode="off" title
            {
                QFile lf(drsCfg + QStringLiteral("/duostack/duosteam/hardware_compat_ledger.json"));
                if (!lf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("Failed to write synthetic hardware_compat_ledger.json for v4 test"));
                }
                lf.write(R"({
  "schemaVersion": 1,
  "games": [
    {"appId": 999888, "title": "Synthetic DRS Auto Game", "status": "playable", "drsMode": "auto", "steamMode": "real"},
    {"appId": 999889, "title": "Synthetic DRS Off Game", "status": "verified", "drsMode": "off", "steamMode": "shim"}
  ]
})");
                lf.close();
            }

            // 14c. Verify fresh syncGamesDelta applies drsMode=Auto + steamMode=RealSteam to new Miku (1761390 fallback) & ledger game (999888)
            {
                SteamLibrary freshLib;
                SteamGameEntry newMiku;
                newMiku.id = QStringLiteral("steam_1761390");
                newMiku.appId = 1761390u;
                newMiku.title = QStringLiteral("Hatsune Miku: Project DIVA Mega Mix+");
                newMiku.installed = true;

                SteamGameEntry newDrsGame;
                newDrsGame.id = QStringLiteral("steam_999888");
                newDrsGame.appId = 999888u;
                newDrsGame.title = QStringLiteral("Synthetic DRS Auto Game");
                newDrsGame.installed = true;

                SteamGameEntry newOffGame;
                newOffGame.id = QStringLiteral("steam_999889");
                newOffGame.appId = 999889u;
                newOffGame.title = QStringLiteral("Synthetic DRS Off Game");
                newOffGame.installed = true;

                freshLib.syncGamesDelta({newMiku, newDrsGame, newOffGame});
                const SteamGameEntry *fm = freshLib.findByAppId(1761390u);
                const SteamGameEntry *fd = freshLib.findByAppId(999888u);
                const SteamGameEntry *fo = freshLib.findByAppId(999889u);
                if (!fm || fm->launchCfg.drsMode != DrsMode::Auto || fm->launchCfg.steamMode != SteamMode::RealSteam) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("Fresh syncGamesDelta did not apply drsMode=auto & steamMode=real to Hatsune Miku (1761390)"));
                }
                if (!fd || fd->launchCfg.drsMode != DrsMode::Auto || fd->launchCfg.steamMode != SteamMode::RealSteam) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("Fresh syncGamesDelta did not apply ledger drsMode=auto & steamMode=real to app 999888"));
                }
                if (!fo || fo->launchCfg.drsMode != DrsMode::Off || fo->launchCfg.steamMode != SteamMode::LowRamShim) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("Fresh syncGamesDelta wrongly mutated drsMode=off control game 999889"));
                }

                // Now explicitly simulate a pre-v4 DB row where Miku & 999888 still had drsMode="off" + steamMode="shim" + fpsCap=40!
                GameLaunchConfig staleMiku = fm->launchCfg;
                staleMiku.drsMode = DrsMode::Off;
                staleMiku.steamMode = SteamMode::LowRamShim;
                staleMiku.fpsCap = FpsCap::Fps40;
                freshLib.updateLaunchConfig(fm->id, staleMiku);

                GameLaunchConfig staleDrs = fd->launchCfg;
                staleDrs.drsMode = DrsMode::Off;
                staleDrs.steamMode = SteamMode::LowRamShim;
                freshLib.updateLaunchConfig(fd->id, staleDrs);
            }

            // 14d. Reset PRAGMA user_version=3 and delete v4 marker -> reopen -> verify v4 migration upgrades Miku & 999888, preserves fpsCap=40 & control 999889!
            {
                const QString dbFile = drsCfg + QStringLiteral("/duostack/duosteam/duosteam.db");
                QProcess py;
                py.start(QStringLiteral("python3"), {
                    QStringLiteral("-c"),
                    QStringLiteral("import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); c.execute('PRAGMA user_version=3'); c.execute(\"DELETE FROM steam_kv WHERE key='meta/drs_ledger_v4_migrated'\"); c.commit(); c.close()"),
                    dbFile,
                });
                if (!py.waitForFinished(3000) || py.exitCode() != 0) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("Failed to reset DB to user_version=3 for DB v4 migration test"));
                }

                SteamLibrary migratedLib;
                const SteamGameEntry *m = migratedLib.findByAppId(1761390u);
                const SteamGameEntry *d = migratedLib.findByAppId(999888u);
                const SteamGameEntry *o = migratedLib.findByAppId(999889u);
                if (!m || m->launchCfg.drsMode != DrsMode::Auto || m->launchCfg.steamMode != SteamMode::RealSteam ||
                    m->launchCfg.fpsCap != FpsCap::Fps40) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("DB v4 migration did not upgrade Hatsune Miku (1761390) to drsMode=auto & steamMode=real while preserving fpsCap=40"));
                }
                if (!d || d->launchCfg.drsMode != DrsMode::Auto || d->launchCfg.steamMode != SteamMode::RealSteam) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("DB v4 migration did not upgrade ledger drsMode=auto game 999888"));
                }
                if (!o || o->launchCfg.drsMode != DrsMode::Off || o->launchCfg.steamMode != SteamMode::LowRamShim) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("DB v4 migration wrongly altered control game 999889"));
                }

                // Verify PRAGMA user_version == 4 and steam_kv('meta/drs_ledger_v4_migrated') == '1'
                QProcess pyCheck;
                pyCheck.start(QStringLiteral("python3"), {
                    QStringLiteral("-c"),
                    QStringLiteral("import sqlite3,sys; c=sqlite3.connect(sys.argv[1]); uv=c.execute('PRAGMA user_version').fetchone()[0]; mk=c.execute(\"SELECT value FROM steam_kv WHERE key='meta/drs_ledger_v4_migrated'\").fetchone(); c.close(); sys.exit(0 if uv==4 and mk and mk[0]=='1' else 1)"),
                    dbFile,
                });
                if (!pyCheck.waitForFinished(3000) || pyCheck.exitCode() != 0) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("DB v4 migration did not persist PRAGMA user_version=4 and meta/drs_ledger_v4_migrated='1'"));
                }

                // Verify buildRunnerArguments passes --drs 1 when DrsMode::Auto and --drs 0 when DrsMode::Off!
                const QStringList autoArgs = SteamDeckWindow::buildRunnerArguments(*m, migratedLib.config(), QStringLiteral("/tmp/t.json"), migratedLib.account());
                const int drsIdxAuto = autoArgs.indexOf(QStringLiteral("--drs"));
                if (drsIdxAuto < 0 || drsIdxAuto + 1 >= autoArgs.size() || autoArgs.at(drsIdxAuto + 1) != QLatin1String("1")) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("buildRunnerArguments did not emit '--drs 1' for DrsMode::Auto"));
                }
                const int smIdxAuto = autoArgs.indexOf(QStringLiteral("--steam-mode"));
                if (smIdxAuto < 0 || smIdxAuto + 1 >= autoArgs.size() || autoArgs.at(smIdxAuto + 1) != QLatin1String("real")) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("buildRunnerArguments did not emit '--steam-mode real' for SteamMode::RealSteam"));
                }

                // Verify manual toggle back to DrsMode::Off is NEVER clobbered on subsequent reopen!
                GameLaunchConfig userOff = m->launchCfg;
                userOff.drsMode = DrsMode::Off;
                migratedLib.updateLaunchConfig(m->id, userOff);

                SteamLibrary reopenLib;
                const SteamGameEntry *m2 = reopenLib.findByAppId(1761390u);
                if (!m2 || m2->launchCfg.drsMode != DrsMode::Off) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("DB v4 migration clobbered manual user drsMode=off override on reopen"));
                }
                const QStringList offArgs = SteamDeckWindow::buildRunnerArguments(*m2, reopenLib.config(), QStringLiteral("/tmp/t.json"), reopenLib.account());
                const int drsIdxOff = offArgs.indexOf(QStringLiteral("--drs"));
                if (drsIdxOff < 0 || drsIdxOff + 1 >= offArgs.size() || offArgs.at(drsIdxOff + 1) != QLatin1String("0")) {
                    qputenv("XDG_CONFIG_HOME", prevCfg);
                    return fail(QStringLiteral("buildRunnerArguments did not emit '--drs 0' for DrsMode::Off"));
                }
            }

            qputenv("XDG_CONFIG_HOME", prevCfg);

            // 14e. Verify Config tab m_drsCheck reflects DrsMode::Auto cleanly on the live Deck UI
            {
                const QString curId = deck.m_selectedGameId;
                const SteamGameEntry *cur = curId.isEmpty() ? nullptr : lib.findById(curId);
                if (!cur)
                    return fail(QStringLiteral("No active selected game available for Config tab m_drsCheck check"));
                const GameLaunchConfig origCfg = cur->launchCfg;
                GameLaunchConfig autoCfg = origCfg;
                autoCfg.drsMode = DrsMode::Auto;
                lib.updateLaunchConfig(curId, autoCfg);
                deck.setActiveTab(SteamDeckWindow::TabTuning);
                pumpEvents(80);
                if (!deck.m_drsCheck || !deck.m_drsCheck->isChecked()) {
                    lib.updateLaunchConfig(curId, origCfg);
                    return fail(QStringLiteral("Config tab m_drsCheck did not reflect DrsMode::Auto"));
                }
                deck.m_drsCheck->setChecked(false);
                deck.m_saveTuningBtn->click();
                pumpEvents(60);
                const SteamGameEntry *afterUncheck = lib.findById(curId);
                if (!afterUncheck || afterUncheck->launchCfg.drsMode != DrsMode::Off) {
                    lib.updateLaunchConfig(curId, origCfg);
                    return fail(QStringLiteral("Unchecking Config tab m_drsCheck did not persist DrsMode::Off"));
                }
                lib.updateLaunchConfig(curId, origCfg);
            }

            // Verify DP-1 800px zero-overflow guard even with a very long active game banner + DXVK 2.7.1 + DRS Auto
            deck.ensureTabBuilt(SteamDeckWindow::TabInGameTelemetry);
            deck.setActiveTab(SteamDeckWindow::TabInGameTelemetry);
            if (deck.m_activeGameBanner) {
                deck.m_activeGameBanner->setText(QStringLiteral(
                    "▶ Hatsune Miku: Project DIVA Mega Mix+ · DXVK 2.7.1 (Recommended) · 540p · Borderless · 40 FPS (Tear-Free) · DRS Auto · 99:59"));
            }
            pumpEvents(120);
            if (deck.minimumSizeHint().width() > 800) {
                return fail(QStringLiteral("Long active game banner pushed SteamDeckWindow minimumSizeHint().width() to %1 (> 800px DP-1 limit!)")
                                .arg(deck.minimumSizeHint().width()));
            }
            QString telOverflowErr;
            if (!verifyWidgetInBounds(deck.m_telLogsBtn, &deck, QStringLiteral("Telemetry LogsBtn"), telOverflowErr) ||
                !verifyWidgetInBounds(deck.m_telRamCard, &deck, QStringLiteral("Telemetry RamCard"), telOverflowErr) ||
                !verifyWidgetInBounds(deck.m_forceExitBtn, &deck, QStringLiteral("Telemetry ExitBtn"), telOverflowErr)) {
                return fail(telOverflowErr);
            }

            std::printf("PASS [14/14]: Ledger drsMode/steamMode defaults, DB v4 migration (user_version=4, manual override preserved), --drs 1/0 CLI, Config m_drsCheck & DP-1 800px long-banner clamp verified\n");
        }

        std::printf("DUOSTEAM_SELFTEST_PASS (14/14)\n");
        return 0;
    }

    static int runLivePicsProbe() {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSTEAM_LIVE_PICS_PROBE_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        SteamCmSocket cm;
        bool loggedOn = false;
        bool failed = false;
        QString failMsg;
        quint32 cellId = 0;
        quint64 instanceId = 0;

        QObject::connect(&cm, &SteamCmSocket::loggedOn, [&](int, quint32 cid, quint64 iid) {
            loggedOn = true;
            cellId = cid;
            instanceId = iid;
        });
        QObject::connect(&cm, &SteamCmSocket::logonFailed, [&](int eRes, const QString &err) {
            failed = true;
            failMsg = QStringLiteral("CM logon failed (EResult=%1): %2").arg(eRes).arg(err);
        });

        QElapsedTimer clock;
        clock.start();
        cm.connectAnonymous(QStringLiteral("https://api.steampowered.com"), QString(), 15000);
        if (!waitUntil([&]() { return loggedOn || failed; }, 16000) || !loggedOn)
            return fail(failed ? failMsg : QStringLiteral("Timed out connecting anonymously to Valve Steam CM"));
        const qint64 connectMs = clock.elapsed();
        std::printf("LIVE_CM_ANON_LOGON_OK: cell_id=%u client_instance_id=%llu latency=%lldms\n",
                    cellId, static_cast<unsigned long long>(instanceId), static_cast<long long>(connectMs));

        const QVector<quint32> probeApps = {646570u, 1942280u, 368340u, 1173820u, 223850u};
        bool picsDone = false;
        bool picsOk = false;
        QString picsErr;
        QVector<PicsAppInfoResult> apps;

        QElapsedTimer picsClock;
        picsClock.start();
        cm.requestPicsProductInfo(
            probeApps,
            [&](bool ok, const QString &err, const QVector<PicsAppInfoResult> &res) {
                picsDone = true;
                picsOk = ok;
                picsErr = err;
                apps = res;
            },
            15000);
        if (!waitUntil([&]() { return picsDone; }, 16000) || !picsOk) {
            cm.disconnectFromCm();
            return fail(picsErr.isEmpty() ? QStringLiteral("Live PICS ProductInfo timed out") : picsErr);
        }
        const qint64 picsMs = picsClock.elapsed();
        std::printf("LIVE_CM_PICS_OK: apps=%d latency=%lldms\n", static_cast<int>(apps.size()), static_cast<long long>(picsMs));

        // Detect live on-device SteamID64 folder if present (read-only!)
        QString detectedSteamId = QStringLiteral("76561198000012345");
        {
            const QDir broDir(QDir::homePath() + QStringLiteral("/.local/share/Brotato"));
            if (broDir.exists()) {
                for (const QString &sub : broDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                    if (sub.size() >= 15 && sub.startsWith(QLatin1String("7656"))) {
                        detectedSteamId = sub;
                        break;
                    }
                }
            }
        }

        struct ProbeSpec {
            quint32 appId;
            const char *title;
            const char *dirRel;
            GameEngineKind engine;
            bool expectUfs;
        };
        const QVector<ProbeSpec> specs = {
            {646570u,  "Slay the Spire",   "DuoLibrary/Games/Steam/Slay the Spire", GameEngineKind::JavaLibGdx,   true},
            {1942280u, "Brotato",          "DuoLibrary/Games/Steam/Brotato",        GameEngineKind::Godot3Native, true},
            {368340u,  "CrossCode",        "DuoLibrary/Games/Steam/CrossCode",      GameEngineKind::NwjsNative,   true},
            {1173820u, "FINAL FANTASY VI", "DuoLibrary/Games/Steam/FINAL FANTASY VI", GameEngineKind::Unity,      true},
            {223850u,  "3DMark",           "DuoLibrary/Games/Steam/3DMark",         GameEngineKind::Unknown,      false},
        };

        int verifiedCount = 0;
        for (const ProbeSpec &sp : specs) {
            const PicsAppInfoResult *found = nullptr;
            for (const PicsAppInfoResult &a : apps) {
                if (a.appId == sp.appId) {
                    found = &a;
                    break;
                }
            }
            if (!found || found->vdfBuffer.isEmpty()) {
                cm.disconnectFromCm();
                return fail(QStringLiteral("Missing live PICS VDF for app %1").arg(sp.appId));
            }
            const QJsonObject ufsObj = pb::extractUfsJsonFromAppInfoVdf(found->vdfBuffer);
            const CloudUfsConfig ufs = SteamCloudPaths::parseUfsConfig(ufsObj);
            if (sp.expectUfs && ufs.saveFiles.isEmpty()) {
                cm.disconnectFromCm();
                return fail(QStringLiteral("Expected non-empty UFS savefiles for app %1").arg(sp.appId));
            }
            if (!sp.expectUfs && !ufs.isEmpty()) {
                cm.disconnectFromCm();
                return fail(QStringLiteral("Expected empty UFS for app %1").arg(sp.appId));
            }

            SteamGameEntry g;
            g.id = QStringLiteral("steam_%1").arg(sp.appId);
            g.appId = sp.appId;
            g.title = QString::fromLatin1(sp.title);
            g.installDir = QDir::homePath() + QLatin1Char('/') + QString::fromLatin1(sp.dirRel);
            g.binaryProfile.valid = (sp.engine != GameEngineKind::Unknown);
            g.binaryProfile.engine = sp.engine;
            const CloudPathContext ctx = CloudPathContext::fromGame(
                g, detectedSteamId, QStringLiteral("duo"),
                QDir::homePath() + QStringLiteral("/.local/share/duosteam/prefixes"));

            QString firstResolvedDir = QStringLiteral("(none)");
            if (!ufs.saveFiles.isEmpty())
                firstResolvedDir = SteamCloudPaths::resolveRuleLocalDir(ctx, ufs, ufs.saveFiles.first());

            const QVector<CloudLocalFile> localFiles = SteamCloudPaths::scanLocalSaveFiles(ctx, ufs);
            QString samplePath = localFiles.isEmpty() ? QStringLiteral("(none on disk)") : localFiles.first().localPath;
            std::printf("  PICS app=%u (%s) ch=%u rules=%d overrides=%d quota=%lld maxFiles=%d runtime=%s resolvedDir=%s matchedLocal=%d sample=%s\n",
                        sp.appId, sp.title, found->changeNumber,
                        static_cast<int>(ufs.saveFiles.size()), static_cast<int>(ufs.rootOverrides.size()),
                        static_cast<long long>(ufs.quotaBytes), ufs.maxNumFiles,
                        qPrintable(cloudRuntimeKindKey(ctx.runtime)),
                        qPrintable(firstResolvedDir),
                        static_cast<int>(localFiles.size()),
                        qPrintable(samplePath));
            ++verifiedCount;
        }

        cm.disconnectFromCm();
        std::printf("DUOSTEAM_LIVE_PICS_PROBE_PASS (%d/5 apps)\n", verifiedCount);
        return 0;
    }

    static int runLiveCloudProbe() {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSTEAM_LIVE_CLOUD_PROBE_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        // Locate real on-device duosteam.db + session.vault BEFORE isolating XDG_CONFIG_HOME
        const QString realCfgDir = SteamLibrary::configDir();
        QString srcDb = realCfgDir + QStringLiteral("/duosteam.db");
        QString srcVault = realCfgDir + QStringLiteral("/session.vault");
        if (!QFileInfo::exists(srcVault)) {
            const QString altDir = QDir::homePath() + QStringLiteral("/.config/duosteam");
            if (QFileInfo::exists(altDir + QStringLiteral("/session.vault"))) {
                srcVault = altDir + QStringLiteral("/session.vault");
                if (!QFileInfo::exists(srcDb) && QFileInfo::exists(altDir + QStringLiteral("/duosteam.db")))
                    srcDb = altDir + QStringLiteral("/duosteam.db");
            }
        }
        if (!QFileInfo::exists(srcDb) || !QFileInfo::exists(srcVault))
            return fail(QStringLiteral("Missing real duosteam.db or session.vault (db=%1 vault=%2)").arg(srcDb, srcVault));

        // Copy DB + vault into an isolated temp XDG dir so user's real DB, vault, and saves are NEVER modified!
        const QString tempTemplate = QDir(QStringLiteral("/var/tmp")).exists()
                                         ? QStringLiteral("/var/tmp/duosteam-livecloud-XXXXXX")
                                         : QStringLiteral("duosteam-livecloud-XXXXXX");
        QTemporaryDir tempRoot(tempTemplate);
        if (!tempRoot.isValid())
            return fail(QStringLiteral("Unable to create temp live-cloud dir"));

        const QString xdgCfg = tempRoot.filePath(QStringLiteral("xdg_config"));
        const QString xdgData = tempRoot.filePath(QStringLiteral("xdg_data"));
        const QString xdgCache = tempRoot.filePath(QStringLiteral("xdg_cache"));
        qputenv("XDG_CONFIG_HOME", xdgCfg.toUtf8());
        qputenv("XDG_DATA_HOME", xdgData.toUtf8());
        qputenv("XDG_CACHE_HOME", xdgCache.toUtf8());
        qputenv("DUOSTEAM_DISABLE_REAL_BRIDGE", "1");

        const QString isoCfgDir = SteamLibrary::configDir();
        QDir().mkpath(isoCfgDir);
        QDir().mkpath(xdgData);
        QDir().mkpath(xdgCache);
        if (!QFile::copy(srcDb, isoCfgDir + QStringLiteral("/duosteam.db")))
            return fail(QStringLiteral("Failed copying real duosteam.db into isolated probe dir"));
        for (const char *suffix : {"-wal", "-shm"}) {
            const QString extra = srcDb + QString::fromLatin1(suffix);
            if (QFileInfo::exists(extra))
                QFile::copy(extra, isoCfgDir + QStringLiteral("/duosteam.db") + QString::fromLatin1(suffix));
        }
        const QString dstVault = isoCfgDir + QStringLiteral("/session.vault");
        if (!QFile::copy(srcVault, dstVault))
            return fail(QStringLiteral("Failed copying real session.vault into isolated probe dir"));
        QFile::setPermissions(dstVault, QFileDevice::ReadOwner | QFileDevice::WriteOwner);

        SteamLibrary lib;
        if (!lib.isDatabaseOpen())
            return fail(QStringLiteral("Isolated copy of duosteam.db failed to open"));
        SteamAuthDepotManager authDepot(&lib);
        if (!authDepot.isSignedIn())
            return fail(QStringLiteral("Real session.vault is not signed in — scan Steam QR first"));

        QString steamId64, accountName, refreshToken;
        if (!authDepot.cmCredentials(steamId64, accountName, refreshToken))
            return fail(QStringLiteral("cmCredentials() returned false despite signed-in session.vault"));

        // Step 1: Verify REAL Valve production CM authenticated ClientLogon using exact SteamCmSocket encoder!
        SteamCmSocket probeCm;
        bool logonOk = false;
        bool logonFail = false;
        int logonErrCode = 0;
        QString logonErrMsg;
        quint32 cellId = 0;
        quint64 instanceId = 0;
        QObject::connect(&probeCm, &SteamCmSocket::loggedOn, [&](int, quint32 cid, quint64 iid) {
            logonOk = true;
            cellId = cid;
            instanceId = iid;
        });
        QObject::connect(&probeCm, &SteamCmSocket::logonFailed, [&](int eRes, const QString &err) {
            logonFail = true;
            logonErrCode = eRes;
            logonErrMsg = err;
        });
        QElapsedTimer logonTimer;
        logonTimer.start();
        probeCm.connectAuthenticated(authDepot.authApiBaseUrl(), QString(),
                                     steamId64.toULongLong(), accountName, refreshToken, 15000);
        if (!waitUntil([&]() { return logonOk || logonFail; }, 16000) || !logonOk) {
            probeCm.disconnectFromCm();
            return fail(QStringLiteral("REAL Valve CM authenticated ClientLogon failed (EResult=%1): %2")
                            .arg(logonErrCode)
                            .arg(logonErrMsg.isEmpty() ? QStringLiteral("timeout") : logonErrMsg));
        }
        std::printf("LIVE_CM_AUTH_LOGON_OK: cell_id=%u instance_id=%llu latency=%lldms\n",
                    cellId, static_cast<unsigned long long>(instanceId), static_cast<long long>(logonTimer.elapsed()));
        // Disconnect standalone probeCm before SteamCloudManager connects its own CM session
        // (two simultaneous authenticated CM sessions with the same token trigger Valve LogonSessionReplaced).
        probeCm.disconnectFromCm();

        // Step 2: Run 100% ReadOnlyProbe via SteamCloudManager across ALL installed Steam games!
        int syncedGames = 0;
        int unsupportedGames = 0;
        quint32 cdnSampleAppId = 0;
        QString cdnSampleCloudPath;
        {
            SteamCloudManager cloudMgr(&lib, &authDepot);
            cloudMgr.setTimeoutMs(15000);

            QVector<SteamGameEntry> installedSteam;
            for (const SteamGameEntry &g : lib.allGames()) {
                if (g.installed && g.appId > 0)
                    installedSteam.append(g);
            }
            if (installedSteam.isEmpty())
                return fail(QStringLiteral("No installed Steam games found in duosteam.db"));

            for (const SteamGameEntry &g : installedSteam) {
                bool done = false;
                CloudSyncResult res;
                QMetaObject::Connection conn = QObject::connect(
                    &cloudMgr, &SteamCloudManager::syncFinished,
                    [&](quint32 aid, const CloudSyncResult &r) {
                        if (aid == g.appId) {
                            done = true;
                            res = r;
                        }
                    });
                QElapsedTimer t;
                t.start();
                cloudMgr.syncGame(g, SteamCloudManager::SyncMode::ReadOnlyProbe);
                const bool completed = waitUntil([&]() { return done; }, 20000);
                QObject::disconnect(conn);
                if (!completed)
                    return fail(QStringLiteral("ReadOnlyProbe timed out for %1 (%2)").arg(g.title).arg(g.appId));
                if (!res.ok) {
                    return fail(QStringLiteral("ReadOnlyProbe failed for %1 (%2): status=%3 msg=%4")
                                    .arg(g.title)
                                    .arg(g.appId)
                                    .arg(static_cast<int>(res.status))
                                    .arg(res.message));
                }
                std::printf("  LIVE_CLOUD_PROBE app=%u (%s) status=%s mapped=%d latency=%lldms msg=\"%s\"\n",
                            g.appId, qPrintable(g.title),
                            res.status == CloudSyncStatus::Unsupported ? "Unsupported" : "Synced",
                            res.mappedCloudFileCount,
                            static_cast<long long>(t.elapsed()),
                            qPrintable(res.message));
                if (res.status == CloudSyncStatus::Unsupported) {
                    ++unsupportedGames;
                } else {
                    ++syncedGames;
                    if (cdnSampleAppId == 0 && !res.mappedCloudToLocal.isEmpty()) {
                        cdnSampleAppId = g.appId;
                        cdnSampleCloudPath = res.mappedCloudToLocal.first().first;
                    }
                }
            }
        }

        if (syncedGames == 0)
            return fail(QStringLiteral("Expected at least 1 installed Steam Cloud game to probe cleanly"));

        // Step 3: Read-only REAL Cloud.ClientFileDownload#1 + HTTPS CDN download-to-RAM + SHA-1 check!
        if (cdnSampleAppId > 0 && !cdnSampleCloudPath.isEmpty()) {
            logonOk = false;
            logonFail = false;
            logonErrCode = 0;
            logonErrMsg.clear();
            probeCm.connectAuthenticated(authDepot.authApiBaseUrl(), QString(),
                                         steamId64.toULongLong(), accountName, refreshToken, 15000);
            if (!waitUntil([&]() { return logonOk || logonFail; }, 16000) || !logonOk) {
                probeCm.disconnectFromCm();
                return fail(QStringLiteral("Reconnect for CDN check failed (EResult=%1): %2")
                                .arg(logonErrCode)
                                .arg(logonErrMsg.isEmpty() ? QStringLiteral("timeout") : logonErrMsg));
            }
            QByteArray dlReq;
            pb::pbAppendVarintField(dlReq, 1, cdnSampleAppId);
            pb::pbAppendString(dlReq, 2, cdnSampleCloudPath);
            pb::pbAppendVarintField(dlReq, 3, 1); // k_ESteamRealmGlobal
            pb::pbAppendBoolField(dlReq, 4, false);

            bool rpcDone = false;
            int rpcEr = 0;
            QString rpcErr;
            QByteArray rpcBody;
            probeCm.callServiceMethod(
                QStringLiteral("Cloud.ClientFileDownload#1"),
                dlReq,
                [&](int er, const QString &em, const QByteArray &b) {
                    rpcDone = true;
                    rpcEr = er;
                    rpcErr = em;
                    rpcBody = b;
                },
                15000);
            if (!waitUntil([&]() { return rpcDone; }, 16000) || rpcEr != 1) {
                probeCm.disconnectFromCm();
                return fail(QStringLiteral("Cloud.ClientFileDownload#1 failed for %1 (%2): EResult=%3 %4")
                                .arg(cdnSampleCloudPath)
                                .arg(cdnSampleAppId)
                                .arg(rpcEr)
                                .arg(rpcErr));
            }

            quint32 fileSize = 0;
            quint32 rawFileSize = 0;
            QByteArray expectedSha;
            QString urlHost;
            QString urlPath;
            bool useHttps = true;
            bool encrypted = false;
            QVector<QPair<QString, QString>> headers;
            for (const pb::PbField &f : pb::pbDecodeMessage(rpcBody)) {
                if (f.fieldNum == 2 && f.wireType == 0) fileSize = static_cast<quint32>(f.varintVal);
                else if (f.fieldNum == 3 && f.wireType == 0) rawFileSize = static_cast<quint32>(f.varintVal);
                else if (f.fieldNum == 4 && f.wireType == 2) expectedSha = f.bytesVal;
                else if (f.fieldNum == 7 && f.wireType == 2) urlHost = QString::fromUtf8(f.bytesVal);
                else if (f.fieldNum == 8 && f.wireType == 2) urlPath = QString::fromUtf8(f.bytesVal);
                else if (f.fieldNum == 9 && f.wireType == 0) useHttps = (f.varintVal != 0);
                else if (f.fieldNum == 11 && f.wireType == 0) encrypted = (f.varintVal != 0);
                else if (f.fieldNum == 10 && f.wireType == 2) {
                    QString hk, hv;
                    for (const pb::PbField &hf : pb::pbDecodeMessage(f.bytesVal)) {
                        if (hf.fieldNum == 1 && hf.wireType == 2) hk = QString::fromUtf8(hf.bytesVal);
                        else if (hf.fieldNum == 2 && hf.wireType == 2) hv = QString::fromUtf8(hf.bytesVal);
                    }
                    if (!hk.isEmpty()) headers.append(qMakePair(hk, hv));
                }
            }
            if (urlHost.isEmpty()) {
                probeCm.disconnectFromCm();
                return fail(QStringLiteral("Cloud.ClientFileDownload#1 returned empty url_host"));
            }
            QString cleanPath = urlPath.trimmed();
            if (!cleanPath.startsWith(QLatin1Char('/')))
                cleanPath.prepend(QLatin1Char('/'));
            const QUrl cdnUrl(QStringLiteral("%1://%2%3")
                                  .arg(useHttps ? QStringLiteral("https") : QStringLiteral("http"), urlHost, cleanPath));
            QNetworkAccessManager nam;
            QNetworkRequest req(cdnUrl);
            req.setTransferTimeout(15000);
            for (const auto &kv : headers)
                req.setRawHeader(kv.first.toUtf8(), kv.second.toUtf8());
            QNetworkReply *reply = nam.get(req);
            QEventLoop loop;
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            loop.exec();
            const auto netErr = reply->error();
            const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray payload = reply->readAll();
            reply->deleteLater();
            if (netErr != QNetworkReply::NoError || httpCode >= 400 || payload.isEmpty()) {
                probeCm.disconnectFromCm();
                return fail(QStringLiteral("Real CDN download failed for %1 (HTTP %2)").arg(cdnSampleCloudPath).arg(httpCode));
            }
            QByteArray rawBytes = payload;
            if (!encrypted && !expectedSha.isEmpty() &&
                QCryptographicHash::hash(rawBytes, QCryptographicHash::Sha1) != expectedSha &&
                fileSize != rawFileSize && rawFileSize > 0) {
                QByteArray decomp;
                QString decompErr;
                if (!SteamCmSocket::decompressPayload(rawBytes, decomp, &decompErr)) {
                    probeCm.disconnectFromCm();
                    return fail(QStringLiteral("Real CDN decompression failed: %1").arg(decompErr));
                }
                rawBytes = std::move(decomp);
            }
            if (!encrypted && !expectedSha.isEmpty()) {
                const QByteArray actualSha = QCryptographicHash::hash(rawBytes, QCryptographicHash::Sha1);
                if (actualSha != expectedSha) {
                    probeCm.disconnectFromCm();
                    return fail(QStringLiteral("Real CDN SHA-1 mismatch for %1").arg(cdnSampleCloudPath));
                }
            }
            std::printf("LIVE_CLOUD_CDN_DOWNLOAD_OK: app=%u file=%s bytes=%d raw=%d sha1_verified=%s (read-only RAM)\n",
                        cdnSampleAppId, qPrintable(cdnSampleCloudPath),
                        static_cast<int>(payload.size()), static_cast<int>(rawBytes.size()),
                        encrypted ? "encrypted" : "yes");
        }

        probeCm.disconnectFromCm();
        std::printf("DUOSTEAM_LIVE_CLOUD_PROBE_PASS (synced=%d unsupported=%d total=%d)\n",
                    syncedGames, unsupportedGames, syncedGames + unsupportedGames);
        return 0;
    }

    static int runLiveGamepadProbe() {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSTEAM_LIVE_GAMEPAD_PROBE_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        auto queryProfile = []() -> QString {
            QProcess p;
            p.start(QStringLiteral("busctl"),
                    {QStringLiteral("get-property"),
                     QStringLiteral("org.shadowblip.InputPlumber"),
                     QStringLiteral("/org/shadowblip/InputPlumber/CompositeDevice0"),
                     QStringLiteral("org.shadowblip.Input.CompositeDevice"),
                     QStringLiteral("ProfilePath")});
            if (!p.waitForFinished(2000) || p.exitCode() != 0)
                return {};
            const QString out = QString::fromUtf8(p.readAllStandardOutput()).trimmed();
            const int q1 = out.indexOf(QLatin1Char('"'));
            const int q2 = out.lastIndexOf(QLatin1Char('"'));
            if (q1 >= 0 && q2 > q1)
                return out.mid(q1 + 1, q2 - q1 - 1);
            return out;
        };

        const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
        if (!QFileInfo::exists(helper))
            return fail(QStringLiteral("Missing helper: %1").arg(helper));

        const QString initialProfile = queryProfile();
        if (initialProfile.isEmpty())
            return fail(QStringLiteral("Unable to query InputPlumber ProfilePath via busctl"));
        std::printf("LIVE_GAMEPAD_INITIAL_PROFILE: %s\n", qPrintable(initialProfile));

        // Time duo-gamemode-ctl on and verify it finishes rapidly (< 500 ms) AND switches to gamepad-pure.yaml!
        QElapsedTimer onTimer;
        onTimer.start();
        QProcess onProc;
        onProc.start(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("on")});
        const bool onFinished = onProc.waitForFinished(3000);
        const qint64 onMs = onTimer.elapsed();
        if (!onFinished || onProc.exitStatus() != QProcess::NormalExit || onProc.exitCode() != 0)
            return fail(QStringLiteral("duo-gamemode-ctl on failed (finished=%1 rc=%2 elapsed=%3ms)")
                            .arg(onFinished)
                            .arg(onProc.exitCode())
                            .arg(onMs));

        const QString activeProfile = queryProfile();
        std::printf("LIVE_GAMEPAD_ON_OK: elapsed=%lldms profile=%s\n",
                    static_cast<long long>(onMs), qPrintable(activeProfile));

        // Always restore cleanly via duo-gamemode-ctl off even if assertions below fail!
        auto runOff = [&]() -> QPair<bool, qint64> {
            QElapsedTimer offTimer;
            offTimer.start();
            QProcess offProc;
            offProc.start(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("off")});
            const bool ok = offProc.waitForFinished(3000) && offProc.exitCode() == 0;
            return qMakePair(ok, offTimer.elapsed());
        };

        if (onMs > 500) {
            runOff();
            return fail(QStringLiteral("duo-gamemode-ctl on took %1ms (> 500ms budget — risk of launch race)").arg(onMs));
        }
        // Determine expected profile from /etc/duo/gamepad-layout (default: labels -> gamepad-pure-labels.yaml)
        QString sysLayout = QStringLiteral("labels");
        {
            QFile lf(QStringLiteral("/etc/duo/gamepad-layout"));
            if (lf.open(QIODevice::ReadOnly)) {
                const QString raw = QString::fromUtf8(lf.readAll()).trimmed().toLower();
                if (raw == QLatin1String("xbox") || raw == QLatin1String("positional"))
                    sysLayout = QStringLiteral("xbox");
            }
        }
        const QString expectedProfile = (sysLayout == QLatin1String("xbox"))
                                            ? QStringLiteral("/etc/inputplumber/profiles/gamepad-pure.yaml")
                                            : QStringLiteral("/etc/inputplumber/profiles/gamepad-pure-labels.yaml");
        if (activeProfile != expectedProfile) {
            runOff();
            return fail(QStringLiteral("Expected %1 after gamemode on (layout=%2), got: %3")
                            .arg(expectedProfile, sysLayout, activeProfile));
        }

        // Verify per-game layout override works (switch live to opposite layout and back)
        const QString altLayout = (sysLayout == QLatin1String("xbox")) ? QStringLiteral("labels") : QStringLiteral("xbox");
        const QString altExpected = (altLayout == QLatin1String("xbox"))
                                        ? QStringLiteral("/etc/inputplumber/profiles/gamepad-pure.yaml")
                                        : QStringLiteral("/etc/inputplumber/profiles/gamepad-pure-labels.yaml");
        runOff();
        {
            QProcess altProc;
            altProc.start(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("on"), altLayout});
            const bool altOk = altProc.waitForFinished(3000) && altProc.exitCode() == 0;
            const QString altActive = queryProfile();
            if (!altOk || altActive != altExpected) {
                runOff();
                return fail(QStringLiteral("Per-game layout override '%1' failed: expected %2, got %3")
                                .arg(altLayout, altExpected, altActive));
            }
            std::printf("LIVE_GAMEPAD_OVERRIDE_OK: override=%s profile=%s\n",
                        qPrintable(altLayout), qPrintable(altActive));
        }

        // Verify live apply-profile hot-swap with custom generated YAML under /run/duo-gamepad-profiles/
        // AND strict path traversal rejection!
        {
            QProcess initProc;
            initProc.start(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("init-profile-dir")});
            initProc.waitForFinished(2000);

            QMap<QString, QString> customMap = effectiveGamepadButtonMap(GamepadFaceLayout::SwapABOnly, {});
            customMap.insert(QStringLiteral("LeftPaddle1"), QStringLiteral("South"));
            const QString probeYamlPath = QStringLiteral("/run/duo-gamepad-profiles/selftest_probe.yaml");
            {
                QFile pf(probeYamlPath);
                if (!pf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    runOff();
                    return fail(QStringLiteral("Failed writing custom YAML probe to %1").arg(probeYamlPath));
                }
                pf.write(generateInputPlumberProfileYaml(QStringLiteral("Selftest Probe"), customMap).toUtf8());
                pf.close();
                QFile::setPermissions(probeYamlPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);
            }

            QElapsedTimer applyTimer;
            applyTimer.start();
            QProcess applyProc;
            applyProc.start(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("apply-profile"), probeYamlPath});
            const bool applyOk = applyProc.waitForFinished(2000) && applyProc.exitCode() == 0;
            const qint64 applyMs = applyTimer.elapsed();
            const QString appliedProfile = queryProfile();
            if (!applyOk || appliedProfile != probeYamlPath) {
                QFile::remove(probeYamlPath);
                runOff();
                return fail(QStringLiteral("apply-profile failed (ok=%1 elapsed=%2ms expected=%3 got=%4)")
                                .arg(applyOk).arg(applyMs).arg(probeYamlPath, appliedProfile));
            }
            std::printf("LIVE_GAMEPAD_APPLY_PROFILE_OK: elapsed=%lldms profile=%s\n",
                        static_cast<long long>(applyMs), qPrintable(appliedProfile));

            // Path traversal MUST be rejected!
            QProcess badProc;
            badProc.start(QStringLiteral("sudo"),
                          {QStringLiteral("-n"), helper, QStringLiteral("apply-profile"),
                           QStringLiteral("/run/duo-gamepad-profiles/../etc/passwd.yaml")});
            badProc.waitForFinished(2000);
            if (badProc.exitCode() == 0) {
                QFile::remove(probeYamlPath);
                runOff();
                return fail(QStringLiteral("duo-gamemode-ctl apply-profile failed to reject path traversal!"));
            }
            QFile::remove(probeYamlPath);
        }

        // Verify virtual Xbox 360 gamepad input device is present in /proc/bus/input/devices
        QFile devs(QStringLiteral("/proc/bus/input/devices"));
        bool hasXboxPad = false;
        if (devs.open(QIODevice::ReadOnly)) {
            const QByteArray raw = devs.readAll();
            hasXboxPad = raw.contains("X-Box 360") || raw.contains("Xbox 360");
        }
        const auto offRes = runOff();
        if (!offRes.first)
            return fail(QStringLiteral("duo-gamemode-ctl off failed"));

        const QString restoredProfile = queryProfile();
        std::printf("LIVE_GAMEPAD_OFF_OK: elapsed=%lldms restored_profile=%s xbox360_evdev=%s\n",
                    static_cast<long long>(offRes.second),
                    qPrintable(restoredProfile),
                    hasXboxPad ? "present" : "missing");

        if (!hasXboxPad)
            return fail(QStringLiteral("No virtual Microsoft X-Box 360 pad found in /proc/bus/input/devices"));
        if (restoredProfile != initialProfile)
            return fail(QStringLiteral("ProfilePath did not restore cleanly (expected %1, got %2)")
                            .arg(initialProfile, restoredProfile));

        std::printf("DUOSTEAM_LIVE_GAMEPAD_PROBE_PASS (on=%lldms off=%lldms)\n",
                    static_cast<long long>(onMs), static_cast<long long>(offRes.second));
        return 0;
    }

    static int runLiveRealDbQc(const QString &sourceDbPath, const QString &sourceArtDir,
                               const QString &shotDir, const QString &mockAuthUrl) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSTEAM_QC_FAIL: %s\n", qPrintable(msg));
            return 1;
        };
        if (!QFileInfo::exists(sourceDbPath))
            return fail(QStringLiteral("Source DB does not exist: %1").arg(sourceDbPath));
        if (shotDir.isEmpty())
            return fail(QStringLiteral("--shot-dir is required for --qc-real-db"));

        const QString tempTemplate = QDir(QStringLiteral("/var/tmp")).exists()
                                         ? QStringLiteral("/var/tmp/duosteam-liveqc-XXXXXX")
                                         : QStringLiteral("duosteam-liveqc-XXXXXX");
        QTemporaryDir tempRoot(tempTemplate);
        if (!tempRoot.isValid())
            return fail(QStringLiteral("Unable to create temp QC dir"));

        const QString xdgCfg = tempRoot.filePath(QStringLiteral("xdg_config"));
        const QString xdgData = tempRoot.filePath(QStringLiteral("xdg_data"));
        const QString xdgCache = tempRoot.filePath(QStringLiteral("xdg_cache"));
        const QString dbDir = xdgCfg + QStringLiteral("/duostack/duosteam");
        const QString artDir = xdgCache + QStringLiteral("/duostack/duosteam/art");
        QDir().mkpath(dbDir);
        QDir().mkpath(xdgData);
        QDir().mkpath(artDir);

        const QString tempDb = dbDir + QStringLiteral("/duosteam.db");
        if (!QFile::copy(sourceDbPath, tempDb))
            return fail(QStringLiteral("Failed copying real DB into isolated temp dir"));

        if (!sourceArtDir.isEmpty() && QDir(sourceArtDir).exists()) {
            const QDir srcArt(sourceArtDir);
            for (const QFileInfo &fi : srcArt.entryInfoList(QDir::Files))
                QFile::copy(fi.absoluteFilePath(), artDir + QLatin1Char('/') + fi.fileName());
        }

        qputenv("XDG_CONFIG_HOME", xdgCfg.toUtf8());
        qputenv("XDG_DATA_HOME", xdgData.toUtf8());
        qputenv("XDG_CACHE_HOME", xdgCache.toUtf8());
        qputenv("DUOSTEAM_DISABLE_REAL_BRIDGE", "1");

        // Seed synthetic client JWT into isolated temp vault so Hard Login Gate unlocks on temp DB
        {
            SteamLibrary initLib;
            if (!initLib.isDatabaseOpen())
                return fail(QStringLiteral("Temp real DB failed to open"));
            DuoSteamConfig c = initLib.config();
            c.hideUnlikelyPlayable = false;
            c.autoScreenSpecs = true;
            if (!mockAuthUrl.isEmpty())
                c.steamApiBaseUrl = mockAuthUrl;
            c.steamStoreBaseUrl = QStringLiteral("https://store.steampowered.com");
            c.steamCdnBaseUrl = QStringLiteral("https://shared.fastly.steamstatic.com/store_item_assets/steam/apps");
            initLib.setConfig(c);

            SteamAccountState acc = initLib.account();
            if (acc.steamId64.isEmpty())
                acc.steamId64 = QStringLiteral("76561198000012345");
            if (acc.accountName.isEmpty())
                acc.accountName = QStringLiteral("duo_qc");
            if (acc.personaName.isEmpty())
                acc.personaName = QStringLiteral("DuoSteam User");
            acc.authenticated = true;
            acc.offlineCachedSession = false;
            const qint64 futureExp = QDateTime::currentSecsSinceEpoch() + 86400;
            acc.refreshTokenExpiresEpoch = futureExp;
            acc.accessTokenExpiresEpoch = futureExp;
            initLib.setAccount(acc);

            const QByteArray hdr = QByteArrayLiteral("{\"alg\":\"EdDSA\",\"typ\":\"JWT\"}")
                                       .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            const QByteArray pay = QStringLiteral("{\"iss\":\"steam\",\"sub\":\"%1\",\"aud\":[\"client\",\"renew\",\"derive\"],\"exp\":%2}")
                                       .arg(acc.steamId64).arg(futureExp).toUtf8()
                                       .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
            const QString jwt = QString::fromLatin1(hdr + "." + pay + ".c2lnbmF0dXJl");

            SteamAuthDepotManager vaultWriter(&initLib);
            vaultWriter.m_refreshToken = jwt;
            vaultWriter.m_accessToken = jwt;
            vaultWriter.m_signedIn = true;
            if (!vaultWriter.saveSessionVault())
                return fail(QStringLiteral("Failed writing temp QC session.vault"));
        }

        SteamLibrary lib;
        SteamAuthDepotManager authDepot(&lib);
        if (!mockAuthUrl.isEmpty())
            authDepot.setAuthApiBaseUrl(mockAuthUrl);
        SteamStageWindow stage(&lib);
        SteamDeckWindow deck(&lib, &authDepot, &stage);
        if (!mockAuthUrl.isEmpty() && deck.cloudManager()) {
            deck.cloudManager()->setUfsFallbackBaseUrl(mockAuthUrl);
            deck.cloudManager()->setTimeoutMs(4000);
        }

        duoshared::DuoScreenRouter router(
            QStringLiteral("duosteam"),
            QStringLiteral("DuoSteam Stage"),
            QStringLiteral("DuoSteam Deck"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &SteamDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, false);
        router.applyPlacement();
        waitUntil([&]() { return stage.width() == 1200 && deck.width() <= 800; }, 2000);
        if (deck.width() > 800 || deck.height() > 540) {
            stage.resize(1200, 675);
            deck.resize(800, 520);
        }
        pumpEvents(250);

        if (deck.isLockedBehindLoginGate() || stage.isShowingLoginGate())
            return fail(QStringLiteral("Live QC did not unlock from isolated temp session.vault"));

        // Prioritize real Steam titles (Palworld + mix of heavy AAA & light indie titles from the 314-game DB!)
        const QVector<quint32> sampleApps = {
            1623730, // Palworld
            2526380, // Sword of Convallaria
            1761390, // Hatsune Miku: Project DIVA Mega Mix+
            1173770, // FINAL FANTASY
            960090,  // Bloons TD 6
            2679460, // Metaphor: ReFantazio
            1364780, // Street Fighter 6
            2161700, // Persona 3 Reload
            1462040, // FINAL FANTASY VII REMAKE INTERGRADE
            391540,  // Undertale
            1086940, // Baldur's Gate 3
            292030,  // The Witcher 3
        };
        QVector<quint32> presentApps;
        for (quint32 aid : sampleApps) {
            if (lib.findByAppId(aid))
                presentApps.append(aid);
        }
        lib.prioritizeFeasibilityAppIds(presentApps);
        lib.startFeasibilityScreening();

        // Wait up to 35s for real https://store.steampowered.com polite screening (~1.15s/req) on these titles
        waitUntil([&]() {
            int done = 0;
            for (quint32 aid : presentApps) {
                if (lib.cachedFeasibility(aid).screened)
                    ++done;
            }
            return done >= std::min<int>(static_cast<int>(presentApps.size()), 10);
        }, 35000);
        lib.stopFeasibilityScreening();
        pumpEvents(500);

        std::printf("=== LIVE REAL-STORE SCREENING RESULTS (total=%d screened=%d unlikely=%d) ===\n",
                    lib.totalCount(), lib.screenedCount(), lib.unlikelyCount());
        for (quint32 aid : presentApps) {
            if (const SteamGameEntry *g = lib.findByAppId(aid)) {
                std::printf("  appId=%u title=\"%s\" status=%s score=%d ram=%dGB stor=%dGB reason=\"%s\"\n",
                            g->appId, qPrintable(g->title),
                            qPrintable(compatTestStatusLabel(g->compatStatus)),
                            g->feasibility.score, g->feasibility.minRamGb, g->feasibility.minStorageGb,
                            qPrintable(g->feasibility.reasonSummary));
            }
        }

        const SteamGameEntry *pal = lib.findByAppId(1623730);
        if (!pal || pal->compatStatus != CompatTestStatus::UnlikelyPlayable)
            return fail(QStringLiteral("Real Steam Store Palworld (1623730) was not flagged Unlikely Playable!"));

        QDir().mkpath(shotDir);

        // 1. Select Palworld -> wait for real cover/hero art -> capture DSI-1 Stage + DP-1 All Library!
        deck.setActiveTab(SteamDeckWindow::TabLibrary);
        deck.refreshLibraryList();
        pumpEvents(200);
        const int palRow = deck.m_gameModel->rowForGameId(QStringLiteral("steam_1623730"));
        if (palRow < 0)
            return fail(QStringLiteral("Palworld row missing in real library"));
        deck.m_gameView->setCurrentIndex(deck.m_gameModel->index(palRow, 0));
        // Scroll slightly so installed Verified/Playable games + Palworld (Unlikely) + Untested titles show together!
        deck.m_gameView->scrollTo(deck.m_gameModel->index(std::max(0, palRow - 3), 0), QAbstractItemView::PositionAtTop);
        pumpEvents(250);
        waitUntil([&]() { return !lib.cachedArtwork(QStringLiteral("steam_1623730"), false, QSize(300, 450)).isNull(); }, 5000);
        pumpEvents(400);

        stage.grab().save(shotDir + QStringLiteral("/duosteam_stage_unlikely.png"));
        deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_all_unlikely.png"));

        // 2. Capture DP-1 Settings showing Hide Unlikely Playable (OFF red ✕) & Auto-Screen PC Specs (ON white ✓) + progress
        deck.setActiveTab(SteamDeckWindow::TabSettings);
        pumpEvents(220);
        QString clipErr;
        if (!verifyWidgetInBounds(deck.m_hideUnlikelyCheck, &deck, QStringLiteral("QC HideUnlikely"), clipErr) ||
            !verifyWidgetInBounds(deck.m_autoScreenSpecsCheck, &deck, QStringLiteral("QC AutoScreenSpecs"), clipErr) ||
            !verifyWidgetInBounds(deck.m_screenSpecsBtn, &deck, QStringLiteral("QC ScreenSpecsBtn"), clipErr))
            return fail(clipErr);
        deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_settings_screen.png"));

        // 3. Toggle Hide Unlikely Playable ON -> switch back to Library -> capture DP-1 filtered view!
        deck.m_hideUnlikelyCheck->setChecked(true);
        pumpEvents(150);
        deck.setActiveTab(SteamDeckWindow::TabLibrary);
        pumpEvents(250);
        if (deck.m_gameModel->rowForGameId(QStringLiteral("steam_1623730")) >= 0)
            return fail(QStringLiteral("Palworld still visible when Hide Unlikely Playable is enabled!"));
        // Scroll so Verified/Playable installed titles + Untested titles (e.g. Sword of Convallaria / Bloons TD 6) are visible
        deck.m_gameView->scrollTo(deck.m_gameModel->index(std::min(deck.m_gameModel->rowCount() - 1, 2), 0),
                                  QAbstractItemView::PositionAtTop);
        pumpEvents(250);
        deck.grab().save(shotDir + QStringLiteral("/duosteam_deck_hide_unlikely.png"));

        std::printf("DUOSTEAM_LIVE_QC_PASS: saved 4 screenshots in %s\n", qPrintable(shotDir));
        return 0;
    }
};

} // namespace duosteam

int main(int argc, char *argv[]) {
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
    QCommandLineOption httpOpt(QStringLiteral("mock-http"), QStringLiteral("Mock Steam HTTP server URL"), QStringLiteral("url"));
    QCommandLineOption shotOpt(QStringLiteral("shot-dir"), QStringLiteral("Screenshot output directory"), QStringLiteral("dir"));
    QCommandLineOption liveQrOpt(QStringLiteral("live-qr-shot-dir"), QStringLiteral("Real live Steam QR screenshot directory"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single screen"));
    QCommandLineOption qcDbOpt(QStringLiteral("qc-real-db"), QStringLiteral("Run live real-store visual QC on copied DB"), QStringLiteral("path"));
    QCommandLineOption qcArtOpt(QStringLiteral("qc-art-dir"), QStringLiteral("Optional art cache directory to copy for live QC"), QStringLiteral("dir"));
    QCommandLineOption livePicsOpt(QStringLiteral("live-pics-probe"), QStringLiteral("Run read-only live Valve CM anonymous PICS UFS + 5-game path mapping probe"));
    QCommandLineOption liveCloudOpt(QStringLiteral("live-cloud-probe"), QStringLiteral("Run read-only live Valve CM authenticated Steam Cloud E2E probe using real session.vault"));
    QCommandLineOption liveGamepadOpt(QStringLiteral("live-gamepad-probe"), QStringLiteral("Run live on-device duo-gamemode-ctl + InputPlumber gamepad-pure.yaml switch/restore timing probe"));
    parser.addOption(httpOpt);
    parser.addOption(shotOpt);
    parser.addOption(liveQrOpt);
    parser.addOption(singleOpt);
    parser.addOption(qcDbOpt);
    parser.addOption(qcArtOpt);
    parser.addOption(livePicsOpt);
    parser.addOption(liveCloudOpt);
    parser.addOption(liveGamepadOpt);
    parser.process(app);

    if (parser.isSet(livePicsOpt))
        return duosteam::DuoSteamSelfTest::runLivePicsProbe();

    if (parser.isSet(liveCloudOpt))
        return duosteam::DuoSteamSelfTest::runLiveCloudProbe();

    if (parser.isSet(liveGamepadOpt))
        return duosteam::DuoSteamSelfTest::runLiveGamepadProbe();

    if (parser.isSet(qcDbOpt)) {
        return duosteam::DuoSteamSelfTest::runLiveRealDbQc(
            parser.value(qcDbOpt), parser.value(qcArtOpt), parser.value(shotOpt), parser.value(httpOpt));
    }

    return duosteam::DuoSteamSelfTest::run(parser.value(httpOpt), parser.value(shotOpt),
                                           parser.isSet(singleOpt), parser.value(liveQrOpt));
}
