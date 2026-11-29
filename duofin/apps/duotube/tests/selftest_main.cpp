#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duotube_app.h"
#include "tube_client.h"
#include "tube_config.h"

#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QThread>
#include <QUrl>

#include <clocale>
#include <cstdio>
#include <functional>

namespace duotube {

namespace {

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 8000) {
    QElapsedTimer t;
    t.start();
    while (!pred() && t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
        QThread::msleep(15);
    }
    return pred();
}

void pumpEvents(int ms = 250) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(10);
    }
}

QJsonObject fetchAudit(const QString &baseUrl) {
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(baseUrl + QStringLiteral("/__test/audit"))};
    req.setTransferTimeout(5000);
    QNetworkReply *reply = nam.get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const QByteArray bytes = reply->readAll();
    reply->deleteLater();
    return QJsonDocument::fromJson(bytes).object();
}

} // namespace

class DuoTubeSelfTest {
public:
    static int run(const QString &serverUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOTUBE_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        TubeClient client;
        TubeStageWindow stage(&client);
        TubeDeckWindow deck(&client, &stage);
        QObject::connect(deck.m_audio, &duoshared::DuoMpvAudio::playbackError, [](const QString &msg) {
            std::fprintf(stderr, "MPV_ERROR: %s\n", qPrintable(msg));
        });

        duoshared::DuoScreenRouter router(
            QStringLiteral("duotube"),
            QStringLiteral("DuoTube Library"),
            QStringLiteral("DuoTube Player"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &TubeDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        pumpEvents(300);

        // 1. Bare host:port auto HTTP/HTTPS probe + OSK mirror check
        const QString bare = QUrl(serverUrl).host() + QLatin1Char(':') + QString::number(QUrl(serverUrl).port());
        deck.m_serverEdit->setFocus();
        deck.m_serverEdit->setText(bare);
        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(120);
        if (stage.m_rootStack->currentIndex() != 1)
            return fail(QStringLiteral("Top stage did not mirror bottom OSK"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(120);

        deck.m_probeBtn->click();
        if (!waitUntil([&]() { return deck.m_setupStepStack->currentIndex() == 1; }, 6000))
            return fail(QStringLiteral("Piped server auto HTTP/HTTPS probe failed"));

        deck.m_finishSetupBtn->click();
        if (!waitUntil([&]() { return deck.m_rootStack->currentIndex() == 1 && !stage.m_homeTracks.isEmpty(); }, 8000))
            return fail(QStringLiteral("Failed to load Home tracks on DSI-1 library stage"));
        std::printf("PASS: Piped auto-probe, OSK mirror, and top Library populated (%d tracks)\n",
                    static_cast<int>(stage.m_homeTracks.size()));

        // 2. Search from bottom deck -> displays results on top DSI-1 stage
        deck.m_searchEdit->setText(QStringLiteral("Transit"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return !stage.m_searchTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Search did not populate top Search Results tab"));

        // 3. Activate search result -> bottom DuoMpvAudio plays live WAV stream
        Q_EMIT stage.m_searchList->itemActivated(stage.m_searchList->item(0));
        if (!waitUntil([&]() { return deck.m_audio->duration() > 5.0 && deck.m_audio->position() > 0.15; }, 10000))
            return fail(QStringLiteral("DuoMpvAudio failed to start live playback (dur=%1 pos=%2)")
                            .arg(deck.m_audio->duration())
                            .arg(deck.m_audio->position()));

        // 4. Switch back stage to Home tab for richer screenshot & test seek + pause + R1 next
        stage.switchTab(TubeStageWindow::TabHome);
        pumpEvents(250);
        deck.m_audio->setVolume(0); // keep hardware quiet after verifying start
        deck.m_audio->seekAbsolute(3.0);
        if (!waitUntil([&]() { return deck.m_audio->position() >= 2.5; }, 5000))
            return fail(QStringLiteral("Audio seek did not advance position (pos=%1)").arg(deck.m_audio->position()));

        deck.m_playPauseBtn->click();
        if (!waitUntil([&]() { return deck.m_audio->isPaused(); }, 4000))
            return fail(QStringLiteral("Play/Pause button did not pause audio"));

        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duotube_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duotube_deck.png"));
        }

        // Next track via R1 button
        deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::R1));
        pumpEvents(350);
        deck.m_audio->stop();

        const QJsonObject audit = fetchAudit(serverUrl);
        if (audit.value(QStringLiteral("streams")).toArray().isEmpty())
            return fail(QStringLiteral("Expected /streams/<id> calls in mock audit"));
        std::printf("PASS: DuoTube live audio playback, seek, pause & audit complete (streams=%d, yt-dlp=%s)\n",
                    static_cast<int>(audit.value(QStringLiteral("streams")).toArray().size()),
                    TubeClient::isYtDlpAvailable() ? "yes" : "no");
        return 0;
    }
};

} // namespace duotube

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duotube"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duotube"));
    app.setApplicationDisplayName(QStringLiteral("DuoTube"));
    app.setApplicationVersion(QStringLiteral(DUOTUBE_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoTube));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    QCommandLineOption serverOpt(QStringLiteral("server"), QStringLiteral("Mock Piped base URL"), QStringLiteral("url"));
    QCommandLineOption shotDirOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    parser.addOption(serverOpt);
    parser.addOption(shotDirOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    const QString server = parser.value(serverOpt);
    if (server.isEmpty()) {
        std::fprintf(stderr, "Usage: duotube-selftest --server http://127.0.0.1:PORT\n");
        return 2;
    }
    return duotube::DuoTubeSelfTest::run(server, parser.value(shotDirOpt), parser.isSet(singleOpt));
}
