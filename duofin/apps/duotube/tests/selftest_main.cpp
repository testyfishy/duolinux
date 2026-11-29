#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duotube_app.h"
#include "tube_client.h"
#include "tube_config.h"
#include "tube_video_widget.h"

#include <QApplication>
#include <QCheckBox>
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
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QThread>
#include <QUrl>

#include <clocale>
#include <cstdio>
#include <functional>

namespace duotube {

namespace {

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 10000) {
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
        deck.m_cfg.sponsorBlockServer = serverUrl;
        client.setConfig(deck.m_cfg);

        QObject::connect(deck.m_audio, &duoshared::DuoMpvAudio::playbackError, [](const QString &msg) {
            std::fprintf(stderr, "MPV_AUDIO_ERROR: %s\n", qPrintable(msg));
        });
        if (stage.videoWidget()) {
            QObject::connect(stage.videoWidget(), &TubeVideoWidget::playbackError, [](const QString &msg) {
                std::fprintf(stderr, "MPV_VIDEO_ERROR: %s\n", qPrintable(msg));
            });
        }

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
        pumpEvents(350);

        // 1. Bare host:port auto HTTP/HTTPS probe + OSK mirror check
        const QString bare = QUrl(serverUrl).host() + QLatin1Char(':') + QString::number(QUrl(serverUrl).port());
        deck.m_serverEdit->setFocus();
        deck.m_serverEdit->setText(bare);
        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(150);
        if (stage.m_rootStack->currentIndex() != 1)
            return fail(QStringLiteral("Top stage did not mirror bottom OSK"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(150);

        deck.m_probeBtn->click();
        if (!waitUntil([&]() { return deck.m_setupStepStack->currentIndex() == 1; }, 6000))
            return fail(QStringLiteral("Piped server auto HTTP/HTTPS probe failed"));

        if (deck.m_setupMusicOnlyCheck->isChecked())
            return fail(QStringLiteral("Expected default Video + Music mode (musicOnlyMode=false)"));

        deck.m_finishSetupBtn->click();
        if (!waitUntil([&]() { return deck.m_rootStack->currentIndex() == 1 && !stage.m_homeTracks.isEmpty(); }, 8000))
            return fail(QStringLiteral("Failed to load Home items on DSI-1 library stage"));
        std::printf("PASS: Piped auto-probe, OSK mirror, and Video+Music Home populated (%d items)\n",
                    static_cast<int>(stage.m_homeTracks.size()));

        // 2. Search in Video+Music mode -> confirm filter=videos -> play yt_01 as Stage Video + SponsorBlock
        deck.m_searchEdit->setText(QStringLiteral("Nightwave"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return !stage.m_searchTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Video search did not populate Search Results"));

        Q_EMIT stage.m_searchList->itemActivated(stage.m_searchList->item(0));
        auto *vw = stage.videoWidget();
        if (!vw || !waitUntil([&]() {
                return stage.isShowingVideo() &&
                       vw->videoWidth() == 640 &&
                       vw->videoHeight() == 360 &&
                       vw->duration() > 5.0 &&
                       vw->position() >= 2.5; // SponsorBlock [0.8, 2.8] auto-skip
            }, 12000)) {
            return fail(QStringLiteral("Video stage/decode/SponsorBlock failed (showVideo=%1 w=%2 h=%3 dur=%4 pos=%5)")
                            .arg(stage.isShowingVideo() ? 1 : 0)
                            .arg(vw ? vw->videoWidth() : -1)
                            .arg(vw ? vw->videoHeight() : -1)
                            .arg(vw ? vw->duration() : -1.0)
                            .arg(vw ? vw->position() : -1.0));
        }
        deck.m_volSlider->setValue(0); // quiet hardware output cleanly
        pumpEvents(250);

        // Local subscription persistence + Chapters combo + Browse/Show Video toggle
        if (deck.m_chapterCombo->count() != 2 || deck.m_chapterCombo->isHidden())
            return fail(QStringLiteral("Expected 2 chapters in video deck combo"));
        deck.m_subscribeBtn->click();
        pumpEvents(120);
        const QVector<TubeChannel> subs = TubeConfigStore::loadSubscriptions();
        if (subs.isEmpty() || subs.first().id != QLatin1String("ch_neon"))
            return fail(QStringLiteral("Local subscription did not persist to subscriptions.json"));

        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            pumpEvents(150);
            stage.grab().save(shotDir + QStringLiteral("/duotube_stage_video.png"));
            deck.grab().save(shotDir + QStringLiteral("/duotube_deck.png"));
        }

        // Toggle Browse Library <-> Show Video without stopping video
        deck.m_stageToggleBtn->click();
        pumpEvents(150);
        if (stage.isShowingVideo())
            return fail(QStringLiteral("Browse Library button did not reveal Stage browser"));
        stage.switchTab(TubeStageWindow::TabSubs);
        if (!waitUntil([&]() { return stage.m_subVideosList->count() > 0; }, 5000))
            return fail(QStringLiteral("Subscriptions tab did not load subscribed channel uploads"));
        deck.m_stageToggleBtn->click();
        pumpEvents(150);
        if (!stage.isShowingVideo())
            return fail(QStringLiteral("Show Video button did not return Stage to Video player"));
        std::printf("PASS: Stage Video 640x360, SponsorBlock skip, chapters, and local Subscriptions verified\n");

        // 3. Toggle Music Only ON -> drops Video stage, plays audio via DuoMpvAudio, searches filter=music_songs
        deck.m_musicOnlyBtn->click();
        if (!waitUntil([&]() {
                return deck.m_cfg.musicOnlyMode &&
                       !stage.isShowingVideo() &&
                       deck.m_audio->duration() > 5.0 &&
                       deck.m_audio->position() > 0.15;
            }, 10000)) {
            return fail(QStringLiteral("Toggling Music Only ON failed to switch to DuoMpvAudio"));
        }

        deck.m_searchEdit->setText(QStringLiteral("Transit"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return !stage.m_searchTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Music-only search did not populate Search Results"));

        deck.m_audio->seekAbsolute(3.0);
        if (!waitUntil([&]() { return deck.m_audio->position() >= 2.5; }, 5000))
            return fail(QStringLiteral("Music-only seek failed (pos=%1)").arg(deck.m_audio->position()));
        deck.m_playPauseBtn->click();
        if (!waitUntil([&]() { return deck.m_audio->isPaused(); }, 4000))
            return fail(QStringLiteral("Music-only pause failed"));

        stage.switchTab(TubeStageWindow::TabHome);
        pumpEvents(200);
        if (!shotDir.isEmpty()) {
            stage.grab().save(shotDir + QStringLiteral("/duotube_stage_library.png"));
        }

        deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::R1));
        pumpEvents(300);
        deck.m_audio->stop();
        if (vw) vw->stop();

        // 4. Verify Invidious auto-detection & API fetch against /invidious mount
        TubeClient invClient;
        QString probedFlavor;
        bool invProbed = false;
        QObject::connect(&invClient, &TubeClient::serverProbed,
                         [&](bool ok, const QString &resolvedUrl, const QString &flavor, const QString &) {
                             invProbed = ok;
                             probedFlavor = flavor;
                             if (ok) {
                                 TubeConfig ic = TubeConfigStore::loadConfig();
                                 ic.serverUrl = resolvedUrl;
                                 ic.apiFlavor = flavor;
                                 ic.musicOnlyMode = false;
                                 invClient.setConfig(ic);
                             }
                         });
        bool invLoaded = false;
        QObject::connect(&invClient, &TubeClient::tracksLoaded,
                         [&](const QString &, bool ok, const QVector<TubeTrack> &items, const QString &) {
                             if (ok && !items.isEmpty())
                                 invLoaded = true;
                         });
        invClient.probeServer(serverUrl + QStringLiteral("/invidious"));
        if (!waitUntil([&]() { return invProbed && probedFlavor == QLatin1String("invidious"); }, 6000))
            return fail(QStringLiteral("Invidious auto-detection probe failed"));
        invClient.fetchTrending();
        if (!waitUntil([&]() { return invLoaded; }, 6000))
            return fail(QStringLiteral("Invidious /api/v1/trending fetch failed"));
        std::printf("PASS: Music Only toggle + seek/pause + Invidious auto-detect verified\n");

        const QJsonObject audit = fetchAudit(serverUrl);
        const QJsonArray filters = audit.value(QStringLiteral("search_filters")).toArray();
        bool sawVideos = false, sawMusic = false;
        for (const auto &v : filters) {
            if (v.toString() == QLatin1String("videos")) sawVideos = true;
            if (v.toString() == QLatin1String("music_songs")) sawMusic = true;
        }
        if (audit.value(QStringLiteral("video_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("audio_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("sponsorblock_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("invidious_hits")).toInt() < 1 ||
            !sawVideos || !sawMusic) {
            return fail(QStringLiteral("Audit missing expected video/music/SponsorBlock/Invidious activity: %1")
                            .arg(QString::fromUtf8(QJsonDocument(audit).toJson(QJsonDocument::Compact))));
        }

        std::printf("PASS: DuoTube audit complete (video=%d, audio=%d, sb=%d, invidious=%d, yt-dlp=%s)\n",
                    audit.value(QStringLiteral("video_hits")).toInt(),
                    audit.value(QStringLiteral("audio_hits")).toInt(),
                    audit.value(QStringLiteral("sponsorblock_hits")).toInt(),
                    audit.value(QStringLiteral("invidious_hits")).toInt(),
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
    QCommandLineOption srvOpt(QStringLiteral("server"), QStringLiteral("Mock server URL"), QStringLiteral("url"));
    QCommandLineOption shotOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    parser.addOption(srvOpt);
    parser.addOption(shotOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duotube::DuoTubeSelfTest::run(parser.value(srvOpt), parser.value(shotOpt), parser.isSet(singleOpt));
}
