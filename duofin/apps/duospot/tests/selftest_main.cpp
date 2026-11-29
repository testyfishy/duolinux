#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duospot_app.h"
#include "spot_client.h"
#include "spot_config.h"

#include <QApplication>
#include <QComboBox>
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

namespace duospot {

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

class DuoSpotSelfTest {
public:
    static int run(const QString &serverRootUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSPOT_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        SpotClient client;
        SpotStageWindow stage(&client);
        SpotDeckWindow deck(&client, &stage);
        QObject::connect(deck.m_audio, &duoshared::DuoMpvAudio::playbackError, [](const QString &msg) {
            std::fprintf(stderr, "MPV_ERROR: %s\n", qPrintable(msg));
        });

        duoshared::DuoScreenRouter router(
            QStringLiteral("duospot"),
            QStringLiteral("DuoSpot Library"),
            QStringLiteral("DuoSpot Player"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &SpotDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        pumpEvents(300);

        // 1. Bare host:port/v1 auto HTTP/HTTPS probe + OSK mirror check
        const QString bare = QUrl(serverRootUrl).host() + QLatin1Char(':') + QString::number(QUrl(serverRootUrl).port()) + QStringLiteral("/v1");
        deck.m_apiEdit->setFocus();
        deck.m_apiEdit->setText(bare);
        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(120);
        if (stage.m_rootStack->currentIndex() != 1)
            return fail(QStringLiteral("Top stage did not mirror bottom OSK"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(120);

        deck.m_probeBtn->click();
        if (!waitUntil([&]() { return deck.m_loginStepStack->currentIndex() == 1; }, 6000))
            return fail(QStringLiteral("Spotify endpoint auto HTTP/HTTPS probe failed"));

        // 2. Step 1 OAuth Bearer token verification -> loads Playlists, Albums, Devices
        deck.m_tokenEdit->setText(QStringLiteral("spot_test_token"));
        deck.m_signInBtn->click();
        if (!waitUntil([&]() {
                return deck.m_rootStack->currentIndex() == 1 && !stage.m_playlists.isEmpty() && !stage.m_playlistTracks.isEmpty();
            }, 8000)) {
            return fail(QStringLiteral("Failed to load Spotify playlists & tracks"));
        }
        std::printf("PASS: Spotify auto-probe, OAuth token, OSK mirror, and top Library populated (%d tracks)\n",
                    static_cast<int>(stage.m_playlistTracks.size()));

        // 3. Search track & verify live Connect PUT + DuoMpvAudio preview playback
        deck.m_searchEdit->setText(QStringLiteral("Overdrive"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return !stage.m_searchTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Spotify search did not populate Search Results tab"));

        Q_EMIT stage.m_searchList->itemActivated(stage.m_searchList->item(0));
        if (!waitUntil([&]() { return deck.m_audio->duration() > 5.0 && deck.m_audio->position() > 0.15; }, 10000))
            return fail(QStringLiteral("DuoMpvAudio preview playback did not start"));

        deck.m_audio->setVolume(0);
        stage.switchTab(SpotStageWindow::TabPlaylists);
        pumpEvents(250);

        deck.m_playPauseBtn->click(); // pause -> PUT /me/player/pause
        if (!waitUntil([&]() { return deck.m_audio->isPaused(); }, 4000))
            return fail(QStringLiteral("Play/Pause did not pause audio"));

        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duospot_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duospot_deck.png"));
        }

        deck.m_audio->stop();

        const QJsonObject audit = fetchAudit(serverRootUrl);
        if (audit.value(QStringLiteral("connect_cmds")).toArray().size() < 2)
            return fail(QStringLiteral("Expected Spotify Connect play+pause commands in mock audit"));
        std::printf("PASS: DuoSpot Connect commands + preview playback & audit complete (cmds=%d)\n",
                    static_cast<int>(audit.value(QStringLiteral("connect_cmds")).toArray().size()));
        return 0;
    }
};

} // namespace duospot

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duospot"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duospot"));
    app.setApplicationDisplayName(QStringLiteral("DuoSpot"));
    app.setApplicationVersion(QStringLiteral(DUOSPOT_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoSpot));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    QCommandLineOption serverOpt(QStringLiteral("server"), QStringLiteral("Mock Spotify root URL"), QStringLiteral("url"));
    QCommandLineOption shotDirOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    parser.addOption(serverOpt);
    parser.addOption(shotDirOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    const QString server = parser.value(serverOpt);
    if (server.isEmpty()) {
        std::fprintf(stderr, "Usage: duospot-selftest --server http://127.0.0.1:PORT\n");
        return 2;
    }
    return duospot::DuoSpotSelfTest::run(server, parser.value(shotDirOpt), parser.isSet(singleOpt));
}
