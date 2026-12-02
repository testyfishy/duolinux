#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duo_ui.h"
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
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSlider>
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

void postTestTrigger(const QString &url) {
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(5000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = nam.post(req, QByteArray("{}"));
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    reply->deleteLater();
}

} // namespace

class DuoSpotSelfTest {
public:
    static int run(const QString &serverRootUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSPOT_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        qputenv("DUOSPOT_NO_BROWSER", "1");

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

        // 2. Step 1 OAuth2 PKCE + loopback 127.0.0.1 callback + Liked Songs + /items playlist loading
        QNetworkAccessManager authBrowser;
        QObject::connect(&client, &SpotClient::oauthAuthorizeUrlReady, [&](const QString &authUrl) {
            QNetworkRequest areq{QUrl(authUrl)};
            areq.setTransferTimeout(5000);
            areq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
            QNetworkReply *ar = authBrowser.get(areq);
            QObject::connect(ar, &QNetworkReply::finished, ar, &QObject::deleteLater);
        });
        deck.m_clientIdEdit->setText(QStringLiteral("duo_spot_client_1"));
        deck.m_oauthBtn->click();
        if (!waitUntil([&]() {
                return deck.m_rootStack->currentIndex() == 1 &&
                       stage.m_playlists.size() >= 2 &&
                       !stage.m_playlistTracks.isEmpty() &&
                       deck.m_deviceCombo->count() >= 3;
            }, 8000)) {
            return fail(QStringLiteral("OAuth2 PKCE / playlists + Liked Songs failed to load"));
        }
        if (deck.m_cfg.refreshToken != QLatin1String("spot_refresh_1"))
            return fail(QStringLiteral("Expected OAuth2 refresh_token persisted"));

        // Select Liked Songs entry (index 1) -> triggers /me/tracks
        stage.m_playlistsList->setCurrentRow(1);
        if (!waitUntil([&]() { return stage.m_playlistTracks.size() == 2; }, 5000))
            return fail(QStringLiteral("Liked Songs (/me/tracks) failed to load"));
        std::printf("PASS: OAuth2 PKCE loopback, /playlists/{id}/items, and Liked Songs verified\n");

        // 3. Expire active token on server -> verify Search hits 401 -> refreshes automatically -> limit=10
        postTestTrigger(serverRootUrl + QStringLiteral("/__test/expire_token"));
        deck.m_searchEdit->setText(QStringLiteral("Horizon"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return !stage.m_searchTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Auto 401 token refresh + Search (limit=10) failed"));

        // 4. Switch to Local Preview (__local__) & play sp_01 via DuoMpvAudio
        const int localIdx = deck.m_deviceCombo->findData(QStringLiteral("__local__"));
        if (localIdx < 0)
            return fail(QStringLiteral("Local Preview device item missing"));
        deck.m_deviceCombo->setCurrentIndex(localIdx);
        pumpEvents(150);

        Q_EMIT stage.m_searchList->itemActivated(stage.m_searchList->item(0));
        if (!waitUntil([&]() { return deck.m_audio->duration() > 5.0 && deck.m_audio->position() > 0.15; }, 10000))
            return fail(QStringLiteral("DuoMpvAudio preview playback did not start"));
        deck.m_audio->setVolume(0);
        pumpEvents(150);

        // Verify opaque solid-black CinemaDimOverlay
        deck.m_dimBtn->click();
        pumpEvents(150);
        if (!deck.m_dimOverlay->isVisible())
            return fail(QStringLiteral("CinemaDimOverlay failed to open"));
        {
            const QImage dimImg = deck.grab().toImage();
            const QColor tl = dimImg.pixelColor(4, 4);
            const QColor br = dimImg.pixelColor(std::max(4, dimImg.width() - 5), std::max(4, dimImg.height() - 5));
            if (tl.red() > 12 || tl.green() > 12 || tl.blue() > 12 ||
                br.red() > 12 || br.green() > 12 || br.blue() > 12) {
                return fail(QStringLiteral("CinemaDimOverlay corner pixels not solid black"));
            }
            if (!shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                dimImg.save(shotDir + QStringLiteral("/duospot_cinema_dim.png"));
            }
        }
        deck.m_dimOverlay->hide();
        deck.m_audio->stop();

        // 5. Select Connect Speaker -> PUT /me/player transfer -> play Connect-only track (preview_url=null) + poll state
        const int spkIdx = deck.m_deviceCombo->findData(QStringLiteral("dev_speaker"));
        if (spkIdx < 0)
            return fail(QStringLiteral("Connect speaker dev_speaker missing"));
        deck.m_deviceCombo->setCurrentIndex(spkIdx);
        pumpEvents(200);

        deck.m_searchEdit->setText(QStringLiteral("Night Drive"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return stage.m_searchTracks.size() == 1 && stage.m_searchTracks.first().id == QLatin1String("sp_03"); }, 6000))
            return fail(QStringLiteral("Connect-only track sp_03 search failed"));

        Q_EMIT stage.m_searchList->itemActivated(stage.m_searchList->item(0));
        if (!waitUntil([&]() { return deck.m_usingConnectPlayback && deck.m_connectPositionSec >= 1.5; }, 8000)) {
            return fail(QStringLiteral("Connect-only playback / GET /me/player polling failed (using=%1 pos=%2)")
                            .arg(deck.m_usingConnectPlayback ? 1 : 0)
                            .arg(deck.m_connectPositionSec));
        }

        // Verify volume debouncing: 3 rapid moves -> 1 Connect PUT after debounce
        deck.m_volSlider->setValue(45);
        deck.m_volSlider->setValue(55);
        deck.m_volSlider->setValue(65);
        pumpEvents(450);

        deck.m_playPauseBtn->click(); // pause -> PUT /me/player/pause
        pumpEvents(350);

        stage.switchTab(SpotStageWindow::TabPlaylists);
        pumpEvents(250);
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duospot_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duospot_deck.png"));
        }

        const QJsonObject audit = fetchAudit(serverRootUrl);
        const QJsonArray cmds = audit.value(QStringLiteral("connect_cmds")).toArray();
        const QJsonArray qstrs = audit.value(QStringLiteral("connect_queries")).toArray();
        const QJsonArray lims = audit.value(QStringLiteral("search_limits")).toArray();

        bool sawTransfer = false, sawPlay = false, sawPause = false, sawDevQuery = false;
        for (const auto &v : cmds) {
            const QString s = v.toString();
            if (s == QLatin1String("PUT /v1/me/player")) sawTransfer = true;
            if (s == QLatin1String("PUT /v1/me/player/play")) sawPlay = true;
            if (s == QLatin1String("PUT /v1/me/player/pause")) sawPause = true;
        }
        for (const auto &v : qstrs) {
            if (v.toString().contains(QLatin1String("device_id=dev_speaker"))) sawDevQuery = true;
        }

        if (audit.value(QStringLiteral("art_auth_leaks")).toInt() != 0 ||
            audit.value(QStringLiteral("refresh_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("playlist_items_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("liked_tracks_hits")).toInt() < 2 ||
            audit.value(QStringLiteral("player_state_polls")).toInt() < 1 ||
            audit.value(QStringLiteral("volume_puts")).toInt() != 1 ||
            lims.isEmpty() || lims.first().toInt() != 10 ||
            !sawTransfer || !sawPlay || !sawPause || !sawDevQuery) {
            return fail(QStringLiteral("DuoSpot audit assertion failed: %1")
                            .arg(QString::fromUtf8(QJsonDocument(audit).toJson(QJsonDocument::Compact))));
        }

        std::printf("PASS: DuoSpot full audit verified (refresh=%d, items=%d, liked=%d, polls=%d, vol_puts=%d)\n",
                    audit.value(QStringLiteral("refresh_hits")).toInt(),
                    audit.value(QStringLiteral("playlist_items_hits")).toInt(),
                    audit.value(QStringLiteral("liked_tracks_hits")).toInt(),
                    audit.value(QStringLiteral("player_state_polls")).toInt(),
                    audit.value(QStringLiteral("volume_puts")).toInt());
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
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoSpot);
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
