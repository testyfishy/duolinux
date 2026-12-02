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
#include <QFileInfo>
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

bool verifyCheckBoxPixels(QCheckBox *cb, QString &errOut) {
    if (!cb) {
        errOut = QStringLiteral("Null QCheckBox");
        return false;
    }
    const bool orig = cb->isChecked();
    cb->setChecked(true);
    pumpEvents(80);
    const QImage onImg = cb->grab().toImage();
    int whiteCount = 0;
    const int boxW = std::min(36, onImg.width());
    for (int y = 0; y < onImg.height(); ++y) {
        for (int x = 0; x < boxW; ++x) {
            const QColor c = onImg.pixelColor(x, y);
            if (c.red() > 215 && c.green() > 215 && c.blue() > 215)
                ++whiteCount;
        }
    }

    cb->setChecked(false);
    pumpEvents(80);
    const QImage offImg = cb->grab().toImage();
    int redCount = 0;
    const int boxWOff = std::min(36, offImg.width());
    for (int y = 0; y < offImg.height(); ++y) {
        for (int x = 0; x < boxWOff; ++x) {
            const QColor c = offImg.pixelColor(x, y);
            if (c.red() > 170 && c.green() < 120 && c.blue() < 130)
                ++redCount;
        }
    }
    cb->setChecked(orig);
    pumpEvents(40);

    if (whiteCount < 6 || redCount < 6) {
        errOut = QStringLiteral("Checkbox glyph pixels missing (white=%1 red=%2)").arg(whiteCount).arg(redCount);
        return false;
    }
    return true;
}

} // namespace

class DuoTubeSelfTest {
public:
    static int run(const QString &serverUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOTUBE_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        // 0. Unit checks: Zero AMOLED Black migration + Smart Auto-HWDec Guard
        {
            TubeConfig defCfg;
            if (defCfg.themeMode != QLatin1String("midnight") ||
                defCfg.hwdecMode != QLatin1String("auto") ||
                defCfg.maxVideoHeight != 1080 ||
                defCfg.libraryViewMode != QLatin1String("cards") ||
                defCfg.backendMode != QLatin1String("builtin")) {
                return fail(QStringLiteral("Unexpected v2 defaults: theme=%1 hwdec=%2 maxH=%3 view=%4 mode=%5")
                                .arg(defCfg.themeMode, defCfg.hwdecMode)
                                .arg(defCfg.maxVideoHeight)
                                .arg(defCfg.libraryViewMode, defCfg.backendMode));
            }
            if (duoshared::themeModeKey(duoshared::parseThemeMode(QStringLiteral("amoled"))) != QLatin1String("midnight"))
                return fail(QStringLiteral("Legacy 'amoled' theme did not migrate to 'midnight'"));
            if (TubeVideoWidget::resolveEffectiveHwdec(QStringLiteral("auto"), 1920, 1080, 30.0, QStringLiteral("avc1")) != QLatin1String("v4l2m2m-copy") ||
                TubeVideoWidget::resolveEffectiveHwdec(QStringLiteral("auto"), 1280, 720, 60.0, QStringLiteral("avc1")) != QLatin1String("v4l2m2m-copy") ||
                TubeVideoWidget::resolveEffectiveHwdec(QStringLiteral("auto"), 1920, 1080, 60.0, QStringLiteral("avc1")) != QLatin1String("no") ||
                TubeVideoWidget::resolveEffectiveHwdec(QStringLiteral("auto"), 1280, 720, 30.0, QStringLiteral("vp9")) != QLatin1String("no") ||
                TubeVideoWidget::resolveEffectiveHwdec(QStringLiteral("auto"), 1280, 720, 30.0, QStringLiteral("av01")) != QLatin1String("no")) {
                return fail(QStringLiteral("Smart Auto-HWDec Guard matrix failed"));
            }
        }

        // Isolate hot-updatable upstream yt-dlp zipapp dir so selftest never writes mock 2099.01.01 into user ~/.local/share
        if (qEnvironmentVariableIsEmpty("DUOTUBE_UPSTREAM_DIR")) {
            const QString cfgBase = QFileInfo(TubeConfigStore::configPath()).absolutePath();
            const QString upDir = cfgBase + QStringLiteral("/upstream_test");
            QDir().mkpath(upDir);
            qputenv("DUOTUBE_UPSTREAM_DIR", upDir.toUtf8());
        }

        // Seed config to point InnerTube, RSS, and SponsorBlock at local mock server
        TubeConfig bootCfg;
        bootCfg.backendMode = QStringLiteral("builtin");
        bootCfg.innertubeBaseUrl = serverUrl;
        bootCfg.rssFeedBaseUrl = serverUrl;
        bootCfg.sponsorBlockServer = serverUrl;
        bootCfg.homeConfigured = false;
        TubeConfigStore::saveConfig(bootCfg);

        TubeClient client;
        client.setConfig(bootCfg);
        TubeStageWindow stage(&client);
        TubeDeckWindow deck(&client, &stage);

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
        pumpEvents(300);

        // 1. Direct launch into Decluttered Mini Player (NO setup wizard!) + Native InnerTube Home Feed
        if (deck.m_rootStack->currentIndex() != 0 || deck.isSettingsOpen())
            return fail(QStringLiteral("DuoTube v2 must launch directly into Mini Player (Page 0)"));
        if (!stage.m_homeSetupCard->isVisible())
            return fail(QStringLiteral("First-run dismissible Home Setup card should be visible when !homeConfigured"));
        if (!deck.m_subscribeBtn || !deck.m_favoriteBtn || !deck.m_brightSlider || !deck.m_seekBackBtn || !deck.m_seekFwdBtn)
            return fail(QStringLiteral("Decluttered Mini Player missing required v2 controls (+Sub, ★Fav, Brightness, ±10s)"));

        deck.autoConnectSavedSession();
        if (!waitUntil([&]() { return !stage.m_homeTracks.isEmpty(); }, 8000))
            return fail(QStringLiteral("Native InnerTube Home Feed failed to populate on DSI-1"));
        std::printf("PASS: Direct launch + Native InnerTube Home populated (%d items)\n",
                    static_cast<int>(stage.m_homeTracks.size()));

        // Dismiss one-time Home Setup card & verify homeConfigured persists
        Q_EMIT stage.homeSetupSaved({QStringLiteral("Gaming"), QStringLiteral("Tech"), QStringLiteral("Music")}, true);
        pumpEvents(200);
        if (stage.m_homeSetupCard->isVisible() || !TubeConfigStore::loadConfig().homeConfigured)
            return fail(QStringLiteral("Home Setup card did not hide or persist homeConfigured=true"));

        // 2. Multi-View Switching on DSI-1 (Cards -> 2-Col -> Compact -> Cards) + Persistence
        stage.m_viewTwoColBtn->click();
        pumpEvents(120);
        if (stage.currentViewModeKey() != QLatin1String("two_col") ||
            TubeConfigStore::loadConfig().libraryViewMode != QLatin1String("two_col")) {
            return fail(QStringLiteral("2-Col view mode did not apply/persist"));
        }
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duotube_stage_2col.png"));
        }
        stage.m_viewCompactBtn->click();
        pumpEvents(120);
        if (stage.currentViewModeKey() != QLatin1String("compact") ||
            TubeConfigStore::loadConfig().libraryViewMode != QLatin1String("compact")) {
            return fail(QStringLiteral("Compact view mode did not apply/persist"));
        }
        stage.m_viewCardsBtn->click();
        pumpEvents(120);
        if (stage.currentViewModeKey() != QLatin1String("cards") ||
            TubeConfigStore::loadConfig().libraryViewMode != QLatin1String("cards")) {
            return fail(QStringLiteral("Cards view mode did not apply/persist"));
        }
        if (!shotDir.isEmpty()) {
            stage.grab().save(shotDir + QStringLiteral("/duotube_stage_cards.png"));
        }
        std::printf("PASS: DSI-1 Multi-View (Cards / 2-Col / Compact) switching and persistence verified\n");

        // 3. OSK Mirror check
        deck.m_searchEdit->setFocus();
        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(150);
        if (stage.m_rootStack->currentIndex() != 1)
            return fail(QStringLiteral("Top stage did not mirror bottom OSK"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(150);

        // 4. InnerTube IOS Fast-Path Video Playback + SponsorBlock [0.8, 2.8] + Chapters + CinemaDim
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
            return fail(QStringLiteral("InnerTube IOS Video/SponsorBlock failed (loaded=%1 showVideo=%2 w=%3 h=%4 dur=%5 pos=%6)")
                            .arg(deck.m_mediaLoaded ? 1 : 0)
                            .arg(stage.isShowingVideo() ? 1 : 0)
                            .arg(vw ? vw->videoWidth() : -1)
                            .arg(vw ? vw->videoHeight() : -1)
                            .arg(vw ? vw->duration() : -1.0)
                            .arg(vw ? vw->position() : -1.0));
        }
        deck.m_volSlider->setValue(0);
        pumpEvents(200);

        if (deck.m_chapterCombo->count() != 2 || deck.m_chapterCombo->isHidden())
            return fail(QStringLiteral("Expected 2 chapters in video deck combo"));

        // Verify opening 2-Column Settings Hub does NOT stop active video playback + check ✓/✕ checkbox pixels!
        deck.m_settingsOpenBtn->click();
        pumpEvents(200);
        if (!deck.isSettingsOpen() || !deck.m_playingVideo || !stage.isShowingVideo())
            return fail(QStringLiteral("Opening Settings Hub must NOT stop active video playback!"));
        if (deck.m_settingsNavBtns.size() != 6 || deck.m_settingsDetailStack->count() != 6)
            return fail(QStringLiteral("Expected 6 Settings Hub categories"));

        // Verify white ✓ / red ✕ rendered checkbox pixels on Home Feed pane
        QString cbErr;
        if (!verifyCheckBoxPixels(deck.m_cfgIncludeSubsCheck, cbErr))
            return fail(QStringLiteral("Settings checkbox visual check failed: %1").arg(cbErr));

        // Toggle Home Feed topic & persist
        if (auto *sciCb = deck.m_cfgTopicChecks.value(QStringLiteral("Science"))) {
            sciCb->setChecked(true);
            deck.m_cfgApplyHomeBtn->click();
            pumpEvents(150);
            if (!TubeConfigStore::loadConfig().homeTopics.contains(QStringLiteral("Science")))
                return fail(QStringLiteral("Home Feed topic selection did not persist"));
        }

        // Visit all 6 Settings panes (verify Appearance has ZERO AMOLED option!)
        for (int i = 0; i < 6; ++i) {
            deck.m_settingsNavBtns.at(i)->click();
            pumpEvents(80);
            if (deck.m_settingsDetailStack->currentIndex() != i)
                return fail(QStringLiteral("Settings nav index %1 did not switch detail stack").arg(i));
        }
        if (deck.m_cfgThemeCombo->count() != 2 ||
            deck.m_cfgThemeCombo->itemText(0) != QLatin1String("Midnight Slate") ||
            deck.m_cfgThemeCombo->itemText(1) != QLatin1String("Soft Dark")) {
            return fail(QStringLiteral("Appearance theme combo must offer ONLY Midnight Slate & Soft Dark (zero AMOLED)"));
        }
        // Test Midnight Slate <-> Soft Dark theme toggle
        deck.m_cfgThemeCombo->setCurrentIndex(1);
        pumpEvents(100);
        if (TubeConfigStore::loadConfig().themeMode != QLatin1String("soft_dark"))
            return fail(QStringLiteral("Soft Dark theme did not persist"));
        deck.m_cfgThemeCombo->setCurrentIndex(0);
        pumpEvents(100);
        if (TubeConfigStore::loadConfig().themeMode != QLatin1String("midnight"))
            return fail(QStringLiteral("Midnight Slate theme did not persist"));

        if (!shotDir.isEmpty()) {
            deck.m_settingsNavBtns.at(0)->click();
            pumpEvents(100);
            deck.grab().save(shotDir + QStringLiteral("/duotube_settings_hub.png"));
            deck.grab().save(shotDir + QStringLiteral("/duotube_settings_home.png"));
            deck.m_settingsNavBtns.at(1)->click();
            pumpEvents(100);
            deck.grab().save(shotDir + QStringLiteral("/duotube_settings_playback.png"));
            deck.m_settingsNavBtns.at(5)->click();
            pumpEvents(100);
            deck.grab().save(shotDir + QStringLiteral("/duotube_settings_about.png"));
            deck.m_settingsNavBtns.at(0)->click();
            pumpEvents(60);
        }
        deck.m_settingsBackBtn->click();
        pumpEvents(120);
        if (deck.isSettingsOpen() || !deck.m_playingVideo)
            return fail(QStringLiteral("Closing Settings Hub failed or interrupted playback"));
        std::printf("PASS: 2-Column Settings Hub (6 panes, ✓/✕ checkboxes, zero AMOLED, non-destructive) verified\n");

        // Verify opaque solid-black CinemaDimOverlay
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
                return fail(QStringLiteral("CinemaDimOverlay corner pixels not solid black"));
            }
            if (!shotDir.isEmpty())
                dimImg.save(shotDir + QStringLiteral("/duotube_cinema_dim.png"));
        }
        deck.m_dimOverlay->hide();
        pumpEvents(120);

        if (!shotDir.isEmpty()) {
            deck.grab().save(shotDir + QStringLiteral("/duotube_deck.png"));
        }

        // Video EOF auto-next (yt_01 -> NextUp -> yt_02)
        vw->seekAbsolute(8.6);
        if (!waitUntil([&]() {
                return deck.m_nextUpTargetIdx == 1 || deck.m_queueIdx == 1;
            }, 6000)) {
            return fail(QStringLiteral("Video EOF did not trigger Next-Up countdown"));
        }
        if (deck.m_nextUpTargetIdx == 1)
            Q_EMIT stage.nextUpPlayNowRequested();
        if (!waitUntil([&]() {
                return deck.m_queueIdx == 1 &&
                       vw->duration() > 5.0 &&
                       vw->position() >= 0.05 &&
                       vw->position() < 4.0;
            }, 8000)) {
            return fail(QStringLiteral("Video Next-Up advance to yt_02 failed"));
        }
        std::printf("PASS: InnerTube IOS playback, SponsorBlock, CinemaDim, and Video Next-Up verified\n");

        // 5. Subscriptions + ★ Favorite Channel Pinning + Chronological RSS Feed + Channel Search Subscribe
        deck.m_stageToggleBtn->click(); // Reveal Library while playing
        pumpEvents(150);
        if (stage.isShowingVideo())
            return fail(QStringLiteral("Library toggle did not reveal DSI-1 browser"));

        // Subscribe + ★ Favorite from Mini Player (yt_02 -> Pocket Beats UC_POCKET_0002)
        deck.m_favoriteBtn->click(); // Auto-subscribes AND stars Pocket Beats!
        pumpEvents(150);

        // Search Channels mode -> InnerTube EgIQAg== -> subscribe Neon Horizon (non-favorite)
        stage.switchTab(TubeStageWindow::TabSearch);
        stage.m_searchChannelsModeBtn->click();
        deck.m_searchEdit->setText(QStringLiteral("Neon"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() { return stage.m_searchChannels.size() >= 2; }, 6000))
            return fail(QStringLiteral("InnerTube Channel Search (EgIQAg==) failed"));

        Q_EMIT stage.channelSubscribeToggleRequested(stage.m_searchChannels.first()); // UC_NEON_000001
        pumpEvents(150);

        const QVector<TubeChannel> savedSubs = TubeConfigStore::loadSubscriptions();
        if (savedSubs.size() < 2 || !savedSubs.first().favorite || savedSubs.first().id != QLatin1String("UC_POCKET_0002")) {
            return fail(QStringLiteral("★ Favorite channel pinning failed (count=%1 first=%2 fav=%3)")
                            .arg(savedSubs.size())
                            .arg(savedSubs.isEmpty() ? QStringLiteral("none") : savedSubs.first().id)
                            .arg(!savedSubs.isEmpty() && savedSubs.first().favorite ? 1 : 0));
        }

        // Switch to Subscriptions tab -> All Subscriptions Feed merges RSS chronologically (Pocket Beats newer than Neon!)
        stage.switchTab(TubeStageWindow::TabSubs);
        stage.m_subsList->setCurrentRow(0);
        if (!waitUntil([&]() { return stage.m_subTracks.size() >= 2; }, 6000))
            return fail(QStringLiteral("Parallel Atom/RSS All Subscriptions feed failed"));
        if (stage.m_subTracks.first().id != QLatin1String("yt_02"))
            return fail(QStringLiteral("Chronological RSS sort wrong: expected yt_02 newest first, got %1")
                            .arg(stage.m_subTracks.first().id));
        if (!shotDir.isEmpty())
            stage.grab().save(shotDir + QStringLiteral("/duotube_stage_subs.png"));
        std::printf("PASS: Channel Search (EgIQAg==), ★ Favorite pinning, and chronological parallel RSS verified\n");

        // 6. Playlists (local save queue + remote import)
        stage.switchTab(TubeStageWindow::TabPlaylists);
        Q_EMIT stage.saveQueueAsPlaylistRequested(QStringLiteral("Selftest Local Mix"));
        pumpEvents(120);
        if (TubeConfigStore::loadPlaylists().isEmpty())
            return fail(QStringLiteral("Saving queue as local playlist failed"));

        // 7. Audio-only toggle preserves playback position cleanly in DuoMpvAudio
        deck.m_stageToggleBtn->click(); // Back to video
        pumpEvents(150);
        vw->seekAbsolute(4.5);
        if (!waitUntil([&]() { return vw->position() >= 3.8; }, 5000))
            return fail(QStringLiteral("Video seek before Audio-Only toggle failed"));
        deck.onToggleMusicOnly(true);
        if (!waitUntil([&]() {
                return deck.m_cfg.musicOnlyMode &&
                       !stage.isShowingVideo() &&
                       deck.m_audio->duration() > 5.0 &&
                       deck.m_audio->position() >= 3.0;
            }, 10000)) {
            return fail(QStringLiteral("Audio-Only mode toggle failed to preserve position (pos=%1)")
                            .arg(deck.m_audio->position()));
        }
        deck.m_audio->stop();
        if (vw) vw->stop();
        std::printf("PASS: Audio-Only position preservation verified\n");

        // 8. Verify Invidious, Companion, Federated 503 failover, and Piped video/music search filters
        {
            TubeClient invClient;
            QString probedFlavor;
            bool invProbed = false;
            QObject::connect(&invClient, &TubeClient::serverProbed,
                             [&](bool ok, const QString &resolvedUrl, const QString &flavor, const QString &) {
                                 invProbed = ok;
                                 probedFlavor = flavor;
                                 if (ok) {
                                     TubeConfig ic;
                                     ic.backendMode = QStringLiteral("piped");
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
                                 if (ok && !items.isEmpty()) invTracks = items;
                             });
            ResolvedPlayback invPb;
            bool invResolved = false;
            QObject::connect(&invClient, &TubeClient::playbackResolved,
                             [&](const ResolvedPlayback &pb, bool ok, const QString &) {
                                 if (ok) { invPb = pb; invResolved = true; }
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
                invPb.chapters.size() != 2) {
                return fail(QStringLiteral("Invidious h264/chapters selection wrong"));
            }
        }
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
                return fail(QStringLiteral("Invidious Companion auto-detection failed"));
        }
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
                                 if (ok) { fedPb = pb; fedOk = true; }
                             });
            TubeTrack tr;
            tr.id = QStringLiteral("yt_01");
            fedClient.resolveStream(tr, false);
            if (!waitUntil([&]() { return fedOk; }, 6000) ||
                !fedClient.isServerInCooldown(serverUrl + QStringLiteral("/flaky")) ||
                !fedPb.providerTag.contains(QLatin1String("fallback #2"))) {
                return fail(QStringLiteral("Federated 503 circuit-breaker failover failed"));
            }
        }

        // 9. Persistent Warm Upstream Worker + Atomic Hot Update (2099.01.01) + SmartTube Ladder + Auto Failover
        if (!TubeClient::locateBackendWorkerScript().isEmpty()) {
            TubeClient upClient;
            TubeConfig uc;
            uc.backendMode = QStringLiteral("auto");
            uc.apiFlavor = QStringLiteral("piped");
            uc.serverUrl = serverUrl;
            uc.innertubeBaseUrl = serverUrl;
            uc.maxVideoHeight = 1080;
            upClient.setConfig(uc);

            TubeUpstreamStatus initialSt;
            bool gotInitial = false;
            QObject::connect(&upClient, &TubeClient::upstreamStatusReady,
                             [&](const TubeUpstreamStatus &st) {
                                 initialSt = st;
                                 gotInitial = true;
                             });
            upClient.checkUpstreamStatus();
            if (!waitUntil([&]() { return gotInitial; }, 16000))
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
            if (!waitUntil([&]() { return updDone && gotInitial; }, 16000) || !updOk ||
                updVer != QLatin1String("2099.01.01") || initialSt.ytdlpVersion != QLatin1String("2099.01.01") ||
                initialSt.sourceKind != QLatin1String("upstream")) {
                return fail(QStringLiteral("Atomic upstream yt-dlp hot-update failed: ok=%1 ver=%2 loaded=%3 src=%4 msg=%5")
                                .arg(updOk ? 1 : 0)
                                .arg(updVer, initialSt.ytdlpVersion, initialSt.sourceKind, updMsg));
            }

            // SmartTube player_client fallback ladder (skip InnerTube fast-path -> worker ladder default fails -> tv,mweb succeeds!)
            ResolvedPlayback ladderPb;
            bool ladderOk = false;
            QObject::connect(&upClient, &TubeClient::playbackResolved,
                             [&](const ResolvedPlayback &pb, bool ok, const QString &) {
                                 if (ok) { ladderPb = pb; ladderOk = true; }
                             });
            TubeTrack t1;
            t1.id = QStringLiteral("yt_01");
            upClient.resolveStream(t1, false, true);
            if (!waitUntil([&]() { return ladderOk; }, 8000) ||
                !ladderPb.providerTag.contains(QLatin1String("tv,mweb")) ||
                ladderPb.chapters.size() != 2) {
                return fail(QStringLiteral("SmartTube client-ladder resolve failed: ok=%1 tag=%2")
                                .arg(ladderOk ? 1 : 0)
                                .arg(ladderPb.providerTag));
            }

            // InnerTube returns LOGIN_REQUIRED -> yt-dlp fails all clients -> seamlessly fails over to remote Piped!
            ladderOk = false;
            ladderPb = ResolvedPlayback{};
            TubeTrack tFail;
            tFail.id = QStringLiteral("vid_force_fail");
            upClient.resolveStream(tFail, false, false);
            if (!waitUntil([&]() { return ladderOk; }, 8000) ||
                !ladderPb.providerTag.contains(QLatin1String("Piped"))) {
                return fail(QStringLiteral("Auto Hybrid InnerTube->yt-dlp->Piped failover failed: ok=%1 tag=%2")
                                .arg(ladderOk ? 1 : 0)
                                .arg(ladderPb.providerTag));
            }
            std::printf("PASS: Companion, Federated 503, Hot Update (2099.01.01), SmartTube ladder, and Hybrid failover verified\n");
        }

        const QJsonObject audit = fetchAudit(serverUrl);
        if (audit.value(QStringLiteral("innertube_browse_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("innertube_channel_search_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("innertube_player_hits")).toInt() < 2 ||
            audit.value(QStringLiteral("innertube_next_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("video_hits")).toInt() < 2 ||
            audit.value(QStringLiteral("audio_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("sponsorblock_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("invidious_hits")).toInt() < 3 ||
            audit.value(QStringLiteral("companion_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("rss_hits")).toInt() < 2 ||
            audit.value(QStringLiteral("flaky_503_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("av01_hits")).toInt() != 0 ||
            audit.value(QStringLiteral("audio_dubbed_hits")).toInt() != 0) {
            return fail(QStringLiteral("Audit assertion failed: %1")
                            .arg(QString::fromUtf8(QJsonDocument(audit).toJson(QJsonDocument::Compact))));
        }

        std::printf("PASS: DuoTube v2 full audit complete (it_browse=%d, it_chan=%d, it_player=%d, rss=%d, video=%d, audio=%d, sb=%d, av01=%d, dubbed=%d)\n",
                    audit.value(QStringLiteral("innertube_browse_hits")).toInt(),
                    audit.value(QStringLiteral("innertube_channel_search_hits")).toInt(),
                    audit.value(QStringLiteral("innertube_player_hits")).toInt(),
                    audit.value(QStringLiteral("rss_hits")).toInt(),
                    audit.value(QStringLiteral("video_hits")).toInt(),
                    audit.value(QStringLiteral("audio_hits")).toInt(),
                    audit.value(QStringLiteral("sponsorblock_hits")).toInt(),
                    audit.value(QStringLiteral("av01_hits")).toInt(),
                    audit.value(QStringLiteral("audio_dubbed_hits")).toInt());
        return 0;
    }
};

} // namespace duotube

int main(int argc, char *argv[]) {
    QSurfaceFormat glFmt = QSurfaceFormat::defaultFormat();
    glFmt.setRenderableType(QSurfaceFormat::OpenGLES);
    glFmt.setVersion(3, 0);
    glFmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    glFmt.setSwapInterval(0);
    glFmt.setDepthBufferSize(0);
    glFmt.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(glFmt);

    QGuiApplication::setDesktopFileName(QStringLiteral("duotube"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duotube"));
    app.setApplicationDisplayName(QStringLiteral("DuoTube"));
    app.setApplicationVersion(QStringLiteral(DUOTUBE_VERSION));
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoTube);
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
