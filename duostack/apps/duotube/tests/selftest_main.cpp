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
#include <QSurfaceFormat>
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

        // Idle guard: toggling Music Only before any playback started must NOT auto-start playback
        if (deck.m_mediaLoaded)
            return fail(QStringLiteral("Expected m_mediaLoaded=false right after setup"));
        deck.m_musicOnlyBtn->click();
        pumpEvents(250);
        if (deck.m_mediaLoaded || deck.m_playingVideo)
            return fail(QStringLiteral("Toggling Music Only while idle must not start playback"));
        deck.m_musicOnlyBtn->click();
        pumpEvents(250);

        // Restored/preloaded queue Play button must start playback when !m_mediaLoaded
        deck.m_playPauseBtn->click();
        auto *vw = stage.videoWidget();
        if (!vw || !waitUntil([&]() {
                return deck.m_mediaLoaded &&
                       stage.isShowingVideo() &&
                       vw->videoWidth() == 640 &&
                       vw->videoHeight() == 360 &&
                       vw->duration() > 5.0 &&
                       vw->position() >= 2.5; // SponsorBlock [0.8, 2.8] auto-skip
            }, 12000)) {
            return fail(QStringLiteral("Preloaded-queue Play/Video stage/SponsorBlock failed (loaded=%1 showVideo=%2 w=%3 h=%4 dur=%5 pos=%6)")
                            .arg(deck.m_mediaLoaded ? 1 : 0)
                            .arg(stage.isShowingVideo() ? 1 : 0)
                            .arg(vw ? vw->videoWidth() : -1)
                            .arg(vw ? vw->videoHeight() : -1)
                            .arg(vw ? vw->duration() : -1.0)
                            .arg(vw ? vw->position() : -1.0));
        }
        deck.m_volSlider->setValue(0); // quiet hardware output cleanly
        pumpEvents(200);

        // Verify opaque solid-black CinemaDimOverlay (pixels near corners <= 12)
        deck.m_dimBtn->click();
        pumpEvents(200);
        if (!deck.m_dimOverlay->isVisible())
            return fail(QStringLiteral("CinemaDimOverlay did not open on click"));
        {
            const QImage dimImg = deck.grab().toImage();
            const QColor tl = dimImg.pixelColor(4, 4);
            const QColor br = dimImg.pixelColor(std::max(4, dimImg.width() - 5), std::max(4, dimImg.height() - 5));
            if (tl.red() > 12 || tl.green() > 12 || tl.blue() > 12 ||
                br.red() > 12 || br.green() > 12 || br.blue() > 12) {
                return fail(QStringLiteral("CinemaDimOverlay corner pixels not solid black: tl=(%1,%2,%3) br=(%4,%5,%6)")
                                .arg(tl.red()).arg(tl.green()).arg(tl.blue())
                                .arg(br.red()).arg(br.green()).arg(br.blue()));
            }
            if (!shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                dimImg.save(shotDir + QStringLiteral("/duotube_cinema_dim.png"));
            }
        }
        deck.m_dimOverlay->hide();
        pumpEvents(150);

        // Video Mode Queue Auto-Next on EOF: seek near end of 10s yt_01 -> verify auto-advance to yt_02
        vw->seekAbsolute(8.6);
        if (!waitUntil([&]() {
                return deck.m_queueIdx == 1 &&
                       deck.m_queue.size() >= 2 &&
                       deck.m_queue.at(1).id == QLatin1String("yt_02") &&
                       vw->duration() > 5.0 &&
                       vw->position() >= 0.05;
            }, 10000)) {
            return fail(QStringLiteral("Video EOF auto-next to yt_02 failed (queueIdx=%1 pos=%2 dur=%3)")
                            .arg(deck.m_queueIdx)
                            .arg(vw->position())
                            .arg(vw->duration()));
        }
        std::printf("PASS: Preloaded Play, opaque CinemaDimOverlay, and Video EOF auto-next verified\n");

        // 2. Search in Video+Music mode -> confirm filter=videos -> play yt_01 + check Subscribe + Chapters
        deck.m_searchEdit->setText(QStringLiteral("Nightwave"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return !stage.m_searchTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Video search did not populate Search Results"));

        Q_EMIT stage.m_searchList->itemActivated(stage.m_searchList->item(0));
        if (!waitUntil([&]() {
                return stage.isShowingVideo() &&
                       deck.m_queueIdx == 0 &&
                       vw->videoWidth() == 640 &&
                       vw->videoHeight() == 360 &&
                       vw->duration() > 5.0 &&
                       vw->position() >= 2.5; // SponsorBlock [0.8, 2.8] auto-skip
            }, 12000)) {
            return fail(QStringLiteral("Search playback/SponsorBlock failed"));
        }
        pumpEvents(200);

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

        // Local Playlists: save queue locally AND import remote playlist without hitting 404 GET /playlists
        stage.switchTab(TubeStageWindow::TabPlaylists);
        Q_EMIT stage.saveQueueAsPlaylistRequested(QStringLiteral("Selftest Local Mix"));
        pumpEvents(120);
        stage.m_playlistInput->setText(QStringLiteral("pl_focus"));
        Q_EMIT stage.importPlaylistRequested(QStringLiteral("pl_focus"));
        if (!waitUntil([&]() { return TubeConfigStore::loadPlaylists().size() >= 2 && stage.m_playlistsList->count() >= 2; }, 6000))
            return fail(QStringLiteral("Local save queue / remote playlist import failed"));
        stage.m_playlistsList->setCurrentRow(1);
        Q_EMIT stage.m_playlistsList->itemActivated(stage.m_playlistsList->item(1));
        if (!waitUntil([&]() { return stage.m_playlistTracksList->count() == 2; }, 5000))
            return fail(QStringLiteral("Activating imported playlist did not load its 2 tracks"));

        deck.m_stageToggleBtn->click();
        pumpEvents(150);
        if (!stage.isShowingVideo())
            return fail(QStringLiteral("Show Video button did not return Stage to Video player"));
        std::printf("PASS: Stage Video 640x360, SponsorBlock skip, chapters, local Subscriptions, and Playlists verified\n");

        // 3. Seek video to 4.5s then toggle Music Only ON -> preserves playback position cleanly in DuoMpvAudio
        vw->seekAbsolute(4.5);
        if (!waitUntil([&]() { return vw->position() >= 3.8; }, 5000))
            return fail(QStringLiteral("Video seek before Music Only toggle failed"));
        deck.m_musicOnlyBtn->click();
        if (!waitUntil([&]() {
                return deck.m_cfg.musicOnlyMode &&
                       !stage.isShowingVideo() &&
                       deck.m_audio->duration() > 5.0 &&
                       deck.m_audio->position() >= 3.0;
            }, 10000)) {
            return fail(QStringLiteral("Toggling Music Only ON failed to preserve position in DuoMpvAudio (pos=%1)")
                            .arg(deck.m_audio->position()));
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

        // 4. Verify Invidious auto-detection, trending, local=true stream + h264>av01 + description chapters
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
                                 ic.maxVideoHeight = 720;
                                 invClient.setConfig(ic);
                             }
                         });
        QVector<TubeTrack> invTracks;
        QObject::connect(&invClient, &TubeClient::tracksLoaded,
                         [&](const QString &, bool ok, const QVector<TubeTrack> &items, const QString &) {
                             if (ok && !items.isEmpty())
                                 invTracks = items;
                         });
        ResolvedPlayback invPb;
        bool invResolved = false;
        QObject::connect(&invClient, &TubeClient::playbackResolved,
                         [&](const ResolvedPlayback &pb, bool ok, const QString &) {
                             if (ok) {
                                 invPb = pb;
                                 invResolved = true;
                             }
                         });
        invClient.probeServer(serverUrl + QStringLiteral("/invidious"));
        if (!waitUntil([&]() { return invProbed && probedFlavor == QLatin1String("invidious"); }, 6000))
            return fail(QStringLiteral("Invidious auto-detection probe failed"));
        invClient.fetchTrending();
        if (!waitUntil([&]() { return !invTracks.isEmpty(); }, 6000))
            return fail(QStringLiteral("Invidious /api/v1/trending fetch failed"));
        invClient.resolveStream(invTracks.first(), false);
        if (!waitUntil([&]() { return invResolved; }, 6000))
            return fail(QStringLiteral("Invidious resolveStream failed"));
        if (!invPb.isVideo || !invPb.primaryUrl.contains(QLatin1String("_inv_h264.mp4")) ||
            invPb.chapters.size() != 2 || invPb.chapters.at(1).title != QLatin1String("Main Act")) {
            return fail(QStringLiteral("Invidious h264/720p/description-chapters selection wrong: url=%1 chapters=%2")
                            .arg(invPb.primaryUrl)
                            .arg(invPb.chapters.size()));
        }
        std::printf("PASS: Music Only position preservation, playlists, and Invidious h264+chapters verified\n");

        // 5. Verify Invidious Companion auto-detection (/comp/companion/latest_version)
        {
            TubeClient compClient;
            bool compOk = false;
            QString compFlavor;
            QObject::connect(&compClient, &TubeClient::serverProbed,
                             [&](bool ok, const QString &, const QString &flavor, const QString &) {
                                 compOk = ok;
                                 compFlavor = flavor;
                             });
            compClient.probeServer(serverUrl + QStringLiteral("/comp"));
            if (!waitUntil([&]() { return compOk && compFlavor == QLatin1String("companion"); }, 5000))
                return fail(QStringLiteral("Invidious Companion auto-detection failed (flavor=%1)").arg(compFlavor));
        }

        // 6. Verify PipePipe-style Federated Multi-Instance Circuit Breaker Failover (/flaky -> primary)
        {
            TubeClient fedClient;
            TubeConfig fc;
            fc.backendMode = QStringLiteral("piped");
            fc.apiFlavor = QStringLiteral("piped");
            fc.serverUrl = serverUrl + QStringLiteral("/flaky");
            fc.fallbackServers = {serverUrl};
            fc.maxVideoHeight = 720;
            fedClient.setConfig(fc);

            ResolvedPlayback fedPb;
            bool fedOk = false;
            QObject::connect(&fedClient, &TubeClient::playbackResolved,
                             [&](const ResolvedPlayback &pb, bool ok, const QString &) {
                                 if (ok) {
                                     fedPb = pb;
                                     fedOk = true;
                                 }
                             });
            TubeTrack tr;
            tr.id = QStringLiteral("yt_01");
            fedClient.resolveStream(tr, false);
            if (!waitUntil([&]() { return fedOk; }, 6000))
                return fail(QStringLiteral("Federated circuit-breaker failover did not resolve via fallback #2"));
            if (!fedClient.isServerInCooldown(serverUrl + QStringLiteral("/flaky")) ||
                !fedPb.providerTag.contains(QLatin1String("fallback #2"))) {
                return fail(QStringLiteral("Circuit breaker cooldown or providerTag missing (cooldown=%1 tag=%2)")
                                .arg(fedClient.isServerInCooldown(serverUrl + QStringLiteral("/flaky")) ? 1 : 0)
                                .arg(fedPb.providerTag));
            }
        }

        // 7. Verify FreeTube/NewPipe Atom/RSS Channel Feed Fast-Path (<200 ms, zero bot-check)
        {
            TubeClient rssClient;
            TubeConfig rc;
            rc.backendMode = QStringLiteral("auto");
            rc.useRssChannelFastPath = true;
            rc.rssFeedBaseUrl = serverUrl;
            rssClient.setConfig(rc);

            QVector<TubeTrack> rssTracks;
            bool rssOk = false;
            QObject::connect(&rssClient, &TubeClient::tracksLoaded,
                             [&](const QString &tag, bool ok, const QVector<TubeTrack> &items, const QString &) {
                                 if (tag == QLatin1String("channel") && ok) {
                                     rssTracks = items;
                                     rssOk = true;
                                 }
                             });
            rssClient.fetchChannelVideos(QStringLiteral("UC_NEON_000001"));
            if (!waitUntil([&]() { return rssOk && !rssTracks.isEmpty(); }, 5000))
                return fail(QStringLiteral("YouTube Atom/RSS channel fast-path failed"));
            if (rssTracks.first().id != QLatin1String("yt_01") ||
                !rssTracks.first().title.contains(QLatin1String("RSS Fast-Path")) ||
                rssTracks.first().views != 42000) {
                return fail(QStringLiteral("RSS track parsed incorrectly: id=%1 title=%2 views=%3")
                                .arg(rssTracks.first().id, rssTracks.first().title)
                                .arg(rssTracks.first().views));
            }
        }

        // 8. Verify Persistent Warm Upstream Worker + Atomic Hot Update + SmartTube Client Ladder + FreeTube Hybrid Failover
        if (!TubeClient::locateBackendWorkerScript().isEmpty()) {
            TubeClient upClient;
            TubeConfig uc;
            uc.backendMode = QStringLiteral("auto");
            uc.apiFlavor = QStringLiteral("piped");
            uc.serverUrl = serverUrl;
            uc.maxVideoHeight = 720;
            upClient.setConfig(uc);

            TubeUpstreamStatus initialSt;
            bool gotInitial = false;
            QObject::connect(&upClient, &TubeClient::upstreamStatusReady,
                             [&](const TubeUpstreamStatus &st) {
                                 initialSt = st;
                                 gotInitial = true;
                             });
            upClient.checkUpstreamStatus();
            if (!waitUntil([&]() { return gotInitial; }, 8000))
                return fail(QStringLiteral("Persistent upstream worker initial status RPC timed out"));

            bool updDone = false;
            bool updOk = false;
            QString updVer;
            QString updMsg;
            QObject::connect(&upClient, &TubeClient::upstreamUpdateFinished,
                             [&](bool ok, const QString &msg, const QString &ver) {
                                 updDone = true;
                                 updOk = ok;
                                 updMsg = msg;
                                 updVer = ver;
                             });
            gotInitial = false;
            upClient.updateUpstreamBackend(serverUrl + QStringLiteral("/upstream/yt-dlp"));
            if (!waitUntil([&]() { return updDone && gotInitial; }, 12000) || !updOk ||
                updVer != QLatin1String("2099.01.01") || initialSt.ytdlpVersion != QLatin1String("2099.01.01") ||
                initialSt.sourceKind != QLatin1String("upstream")) {
                return fail(QStringLiteral("Atomic upstream yt-dlp hot-update failed: ok=%1 ver=%2 loaded=%3 src=%4 msg=%5")
                                .arg(updOk ? 1 : 0)
                                .arg(updVer, initialSt.ytdlpVersion, initialSt.sourceKind, updMsg));
            }

            // SmartTube player_client fallback ladder: default fails with 403 -> retries tv,mweb -> succeeds!
            ResolvedPlayback ladderPb;
            bool ladderOk = false;
            QObject::connect(&upClient, &TubeClient::playbackResolved,
                             [&](const ResolvedPlayback &pb, bool ok, const QString &) {
                                 if (ok) {
                                     ladderPb = pb;
                                     ladderOk = true;
                                 }
                             });
            TubeTrack t1;
            t1.id = QStringLiteral("yt_01");
            upClient.resolveStream(t1, false);
            if (!waitUntil([&]() { return ladderOk; }, 8000) ||
                !ladderPb.providerTag.contains(QLatin1String("tv,mweb")) ||
                ladderPb.chapters.size() != 2) {
                return fail(QStringLiteral("SmartTube client-ladder resolve failed: ok=%1 tag=%2 ch=%3")
                                .arg(ladderOk ? 1 : 0)
                                .arg(ladderPb.providerTag)
                                .arg(ladderPb.chapters.size()));
            }

            // FreeTube Hybrid Auto Failover: local yt-dlp fails all clients -> seamlessly fails over to remote Piped!
            ladderOk = false;
            ladderPb = ResolvedPlayback{};
            TubeTrack tFail;
            tFail.id = QStringLiteral("vid_force_fail");
            upClient.resolveStream(tFail, false);
            if (!waitUntil([&]() { return ladderOk; }, 8000) ||
                !ladderPb.providerTag.contains(QLatin1String("Piped"))) {
                return fail(QStringLiteral("FreeTube Auto local->remote failover failed: ok=%1 tag=%2")
                                .arg(ladderOk ? 1 : 0)
                                .arg(ladderPb.providerTag));
            }
            std::printf("PASS: Companion probe, Federated 503 failover, RSS fast-path, Hot Upstream Update (2099.01.01), SmartTube ladder (%s), and Auto Hybrid failover verified\n",
                        qPrintable(initialSt.summaryLine()));
        }

        const QJsonObject audit = fetchAudit(serverUrl);
        const QJsonArray filters = audit.value(QStringLiteral("search_filters")).toArray();
        bool sawVideos = false, sawMusic = false;
        for (const auto &v : filters) {
            if (v.toString() == QLatin1String("videos")) sawVideos = true;
            if (v.toString() == QLatin1String("music_songs")) sawMusic = true;
        }
        if (audit.value(QStringLiteral("video_hits")).toInt() < 2 ||
            audit.value(QStringLiteral("audio_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("sponsorblock_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("invidious_hits")).toInt() < 3 ||
            audit.value(QStringLiteral("companion_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("rss_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("flaky_503_hits")).toInt() < 1 ||
            !audit.value(QStringLiteral("invidious_local_query")).toBool() ||
            audit.value(QStringLiteral("invidious_deprecated_type_music")).toBool() ||
            audit.value(QStringLiteral("playlists_root_404")).toInt() != 0 ||
            audit.value(QStringLiteral("av01_hits")).toInt() != 0 ||
            audit.value(QStringLiteral("audio_dubbed_hits")).toInt() != 0 ||
            !sawVideos || !sawMusic) {
            return fail(QStringLiteral("Audit assertion failed: %1")
                            .arg(QString::fromUtf8(QJsonDocument(audit).toJson(QJsonDocument::Compact))));
        }

        std::printf("PASS: DuoTube audit complete (video=%d, audio=%d, sb=%d, invidious=%d, comp=%d, rss=%d, failover=%d, upd=%d, av01=%d, dubbed=%d, yt-dlp=%s)\n",
                    audit.value(QStringLiteral("video_hits")).toInt(),
                    audit.value(QStringLiteral("audio_hits")).toInt(),
                    audit.value(QStringLiteral("sponsorblock_hits")).toInt(),
                    audit.value(QStringLiteral("invidious_hits")).toInt(),
                    audit.value(QStringLiteral("companion_hits")).toInt(),
                    audit.value(QStringLiteral("rss_hits")).toInt(),
                    audit.value(QStringLiteral("flaky_503_hits")).toInt(),
                    audit.value(QStringLiteral("upstream_update_hits")).toInt(),
                    audit.value(QStringLiteral("av01_hits")).toInt(),
                    audit.value(QStringLiteral("audio_dubbed_hits")).toInt(),
                    TubeClient::isYtDlpAvailable() ? "yes" : "no");
        return 0;
    }
};

} // namespace duotube

int main(int argc, char *argv[]) {
    QSurfaceFormat glFmt;
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setDepthBufferSize(0);
    glFmt.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(glFmt);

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
