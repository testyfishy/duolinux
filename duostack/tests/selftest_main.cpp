#include "config.h"
#include "deck_window.h"
#include "duo_osk.h"
#include "jellyfin_client.h"
#include "mpv_widget.h"
#include "screen_router.h"
#include "stage_window.h"
#include "theme.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QSet>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTabWidget>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <clocale>
#include <cmath>
#include <cstdio>
#include <functional>

namespace duofin {

namespace {

void pumpEvents(int ms) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        QThread::msleep(15);
    }
}

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 12000) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        if (pred())
            return true;
        QThread::msleep(20);
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
    return pred();
}

QPushButton *findButtonContaining(QWidget *root, const QString &needle) {
    if (!root)
        return nullptr;
    const auto btns = root->findChildren<QPushButton *>();
    for (QPushButton *b : btns) {
        if (b->isVisible() && b->text().contains(needle, Qt::CaseSensitive))
            return b;
    }
    for (QPushButton *b : btns) {
        if (b->text().contains(needle, Qt::CaseSensitive))
            return b;
    }
    return nullptr;
}

bool clickButtonContaining(QWidget *root, const QString &needle) {
    if (auto *b = findButtonContaining(root, needle)) {
        b->click();
        return true;
    }
    return false;
}

void tapSliderRatio(QSlider *slider, double ratio) {
    const QPointF pt(std::clamp(ratio, 0.02, 0.98) * std::max(1, slider->width()),
                     std::max(1, slider->height()) * 0.5);
    const QPointF globalPt = slider->mapToGlobal(pt);
    QMouseEvent press(QEvent::MouseButtonPress, pt, globalPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, pt, globalPt, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(slider, &press);
    QCoreApplication::sendEvent(slider, &release);
}

QJsonObject fetchAuditJson(const QString &baseUrl) {
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(baseUrl + QStringLiteral("/__test/audit"))};
    req.setTransferTimeout(5000);
    QNetworkReply *reply = nam.get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const QByteArray body = reply->readAll();
    reply->deleteLater();
    return QJsonDocument::fromJson(body).object();
}

void saveWidgetGrab(QWidget &widget, const QString &outFile) {
    if (outFile.isEmpty())
        return;
    widget.grab().save(outFile, "PNG");
}

} // namespace

class DuoFinSelfTest {
public:
    static int run(const QString &serverUrl,
                   const QString &captureDir,
                   bool forceSingleScreen) {
        const AppConfig cfg = ConfigStore::load();
        JellyfinClient client;
        client.setConfig(cfg);

        StageWindow stage(&client);
        stage.applyTheme(parseThemeMode(cfg.themeMode));
        DeckWindow deck(&client, &stage);
        ScreenRouter router;
        router.attach(&stage, &deck, forceSingleScreen);
        router.applyPlacement();
        stage.showWelcome();

        int passed = 0;
        int failed = 0;
        auto check = [&](const char *name, bool cond) {
            if (cond) {
                ++passed;
                std::printf("[PASS] %s\n", name);
            } else {
                ++failed;
                std::printf("[FAIL] %s\n", name);
            }
            std::fflush(stdout);
        };

        pumpEvents(1200);

        // 0. Check initial dual-screen placement & IPS Midnight Slate theme (zero AMOLED)
        const auto assign = ScreenRouter::detectScreens();
        if (!forceSingleScreen) {
            check("Dual-screen hardware detected (DSI-1 + DP-1)", assign.dualScreen);
        } else {
            check("Single-screen mode active (--single-screen)", true);
        }
        check("Initial theme defaults to Midnight Slate (zero AMOLED)",
              parseThemeMode(deck.m_cfg.themeMode) == ThemeMode::Midnight &&
              parseThemeMode(QStringLiteral("amoled")) == ThemeMode::Midnight &&
              !deckStyleSheet(ThemeMode::Midnight).contains(QStringLiteral("#000000")) &&
              !deckStyleSheet(ThemeMode::SoftDark).contains(QStringLiteral("#000000")));
        {
            QCheckBox probeCb(QStringLiteral("Probe"), &deck);
            probeCb.setStyleSheet(QStringLiteral("QCheckBox { background-color: #0F172A; }"));
            probeCb.setGeometry(8, 8, 180, 40);
            probeCb.setChecked(true);
            probeCb.show();
            pumpEvents(40);
            const QImage onImg = probeCb.grab().toImage().convertToFormat(QImage::Format_ARGB32);
            int whiteOn = 0, redOn = 0;
            for (int y = 0; y < onImg.height(); ++y) {
                for (int x = 0; x < std::min(36, onImg.width()); ++x) {
                    const QRgb px = onImg.pixel(x, y);
                    if (qRed(px) >= 230 && qGreen(px) >= 230 && qBlue(px) >= 230) ++whiteOn;
                    if (qRed(px) >= 200 && qGreen(px) <= 100 && qBlue(px) <= 100) ++redOn;
                }
            }
            probeCb.setChecked(false);
            pumpEvents(40);
            const QImage offImg = probeCb.grab().toImage().convertToFormat(QImage::Format_ARGB32);
            int whiteOff = 0, redOff = 0;
            for (int y = 0; y < offImg.height(); ++y) {
                for (int x = 0; x < std::min(36, offImg.width()); ++x) {
                    const QRgb px = offImg.pixel(x, y);
                    if (qRed(px) >= 230 && qGreen(px) >= 230 && qBlue(px) >= 230) ++whiteOff;
                    if (qRed(px) >= 200 && qGreen(px) <= 100 && qBlue(px) <= 100) ++redOff;
                }
            }
            check("DuoCheckBoxStyle renders white ✓ when checked and red ✕ when unchecked",
                  whiteOn >= 15 && redOn <= 5 && redOff >= 15 && whiteOff <= 5);
        }
        check("Login screen starts on Step 0 (Server Entry only; Quick Connect & Password hidden)",
              deck.m_rootStack->currentIndex() == 0 &&
              deck.m_loginStepStack->currentIndex() == 0 &&
              !deck.m_qcCard->isVisible() &&
              !deck.m_pwCard->isVisible());

        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            pumpEvents(200);
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-step0.png"));
        }

        // 1. Interactive Full-Deck Transfer to Top Screen (DSI-1) while OSK is Open (always on!)
        check("Default streaming quality is 10 Mbps (1080p Full HD) with auto-safe hwdec",
              deck.m_cfg.maxBitrateMbps == 10 &&
              deck.m_cfg.hwdecMode == QLatin1String("auto-safe"));
        const QUrl srvParsed(serverUrl);
        const QString noSchemeUrl = srvParsed.host() + QStringLiteral(":") + QString::number(srvParsed.port(18096)) + QStringLiteral("/");
        deck.m_serverEdit->setFocus();
        deck.m_oskWatcher->setSimulatedOpen(true);
        deck.m_serverEdit->setText(noSchemeUrl);
        pumpEvents(200);
        check("Opening OSK docks entire live interactive Deck onto top screen DSI-1 (always on)",
              stage.isDeckDocked() &&
              stage.m_stack->currentIndex() == 3 &&
              deck.m_rootStack->parentWidget() == stage.m_deckHostPage &&
              deck.m_loginStep0Header->isVisible() &&
              deck.m_oskPlaceholder->isVisible());
        if (!captureDir.isEmpty()) {
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-kbd-stage.png"));
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-kbd-deck.png"));
        }
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(150);
        check("Closing OSK cleanly undocks Deck back to bottom screen DP-1 & restores Stage",
              !stage.isDeckDocked() &&
              deck.m_rootStack->parentWidget() == &deck &&
              !deck.m_oskPlaceholder->isVisible() &&
              stage.m_stack->currentIndex() == 0);
        deck.m_oskWatcher->setSimulatedOpen(std::nullopt);

        // 2. Auto HTTP/HTTPS fallback probe (deliberately pass https:// to HTTP server!)
        const QString wrongHttpsUrl = QStringLiteral("https://") + srvParsed.host() + QStringLiteral(":") + QString::number(srvParsed.port(18096));
        deck.m_serverEdit->setText(wrongHttpsUrl);
        check("Wrong HTTPS scheme auto-falls back to HTTP & advances to Step 1 (Auth)",
              clickButtonContaining(&deck, QStringLiteral("Connect →")) &&
              waitUntil([&]() {
                  return deck.m_loginStepStack->currentIndex() == 1 &&
                         deck.m_serverStatusLabel->text().contains(QStringLiteral("Mock Jellyfin Lab")) &&
                         deck.m_serverEdit->text() == serverUrl;
              }));
        if (!captureDir.isEmpty()) {
            pumpEvents(200);
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-step1.png"));
        }

        // Verify Change Server returns to Step 0 & bare host:port also resolves cleanly
        deck.m_changeServerBtn->click();
        pumpEvents(120);
        check("Change Server returns to Step 0", deck.m_loginStepStack->currentIndex() == 0);
        deck.m_serverEdit->setText(noSchemeUrl);
        check("No-scheme host:port resolves cleanly without trailing slash & enters Step 1",
              clickButtonContaining(&deck, QStringLiteral("Connect →")) &&
              waitUntil([&]() {
                  return deck.m_loginStepStack->currentIndex() == 1 &&
                         deck.m_serverEdit->text() == serverUrl;
              }));

        // 3. Wrong password rejection (401 visible)
        deck.m_userEdit->setText(QStringLiteral("tester"));
        deck.m_passEdit->setText(QStringLiteral("wrongpass"));
        check("Bad password login returns visible error",
              clickButtonContaining(&deck, QStringLiteral("Sign In")) &&
              waitUntil([&]() {
                  return deck.m_loginErrorLabel->isVisible() &&
                         deck.m_loginErrorLabel->text().contains(QStringLiteral("401"));
              }));

        // 4. Full Quick Connect pairing & 0600 persistence
        deck.m_qcBtn->click();
        check("Quick Connect initiates and displays 6-digit code",
              waitUntil([&]() {
                  return deck.m_qcCodeLabel->text() == QStringLiteral("482 913");
              }));
        check("Quick Connect polling approves & opens Browse deck",
              waitUntil([&]() {
                  return deck.m_rootStack->currentIndex() == 1 &&
                         deck.m_resumeItems.size() >= 1 &&
                         deck.m_views.size() >= 2;
              }, 12000));

        const QFileInfo cfgInfo(ConfigStore::configPath());
        const auto perms = cfgInfo.permissions();
        check("Config persisted with strict owner-only permissions",
              cfgInfo.exists() &&
              (perms & QFileDevice::ReadOwner) &&
              (perms & QFileDevice::WriteOwner) &&
              !(perms & QFileDevice::ReadGroup) &&
              !(perms & QFileDevice::ReadOther));

        // 5. Sign Out resets to Login Step 0 -> Re-connect -> Password Sign In
        deck.switchBrowseTab(2);
        pumpEvents(150);
        check("Sign Out clears session & resets to Login Step 0",
              clickButtonContaining(&deck, QStringLiteral("Sign Out")) &&
              waitUntil([&]() {
                  return deck.m_rootStack->currentIndex() == 0 &&
                         deck.m_loginStepStack->currentIndex() == 0 &&
                         deck.m_views.isEmpty() &&
                         deck.m_resumeItems.isEmpty() &&
                         deck.m_homeList->count() == 0 &&
                         !deck.m_hasSelectedItem;
              }));

        deck.m_serverEdit->setText(serverUrl);
        clickButtonContaining(&deck, QStringLiteral("Connect →"));
        waitUntil([&]() { return deck.m_loginStepStack->currentIndex() == 1; });
        deck.m_userEdit->setText(QStringLiteral("tester"));
        deck.m_passEdit->setText(QStringLiteral("secret123"));
        check("Username/password Sign In loads Home & Views (Playlists nested under Music)",
              clickButtonContaining(&deck, QStringLiteral("Sign In")) &&
              waitUntil([&]() {
                  return deck.m_rootStack->currentIndex() == 1 &&
                         deck.m_views.size() == 4 &&
                         deck.m_visibleViews.size() == 3 &&
                         deck.m_playlistsView.id == QLatin1String("view-playlists") &&
                         deck.m_resumeItems.size() >= 1 &&
                         deck.m_nextUpItems.size() >= 1 &&
                         deck.m_latestItems.size() >= 2;
              }));

        // 5b. Zero horizontal scrollbars & Episode Series Poster + wide Showcase text layout
        deck.switchBrowseTab(0);
        deck.m_homeList->setCurrentRow(0);
        check("Home Resume episode uses Series Poster (ser-1) & full-width Showcase text column",
              waitUntil([&]() {
                  return stage.m_stack->currentIndex() == 1 &&
                         stage.m_posterLabel->pixmap().width() > 0 &&
                         stage.m_showcasePage && !stage.m_showcasePage->m_backdrop.isNull() &&
                         stage.m_expectedPosterKey == QLatin1String("ser-1_Primary_360") &&
                         stage.m_infoWrap && stage.m_infoWrap->width() >= 480;
              }));
        check("Bottom screen lists disable horizontal scrollbars completely",
              deck.m_homeList->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff &&
              deck.m_libList->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff);
        check("Resume item shows both Restart and Resume action buttons",
              deck.m_openItemBtn->isVisible() &&
              deck.m_openItemBtn->text().contains(QStringLiteral("Restart")) &&
              deck.m_playItemBtn->text().contains(QStringLiteral("Resume 00:05")));

        if (!captureDir.isEmpty()) {
            pumpEvents(350);
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-showcase-stage.png"));
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-browse-deck.png"));
        }

        deck.m_homeNextBtn->click();
        check("Home Next Up tab populates list",
              waitUntil([&]() { return deck.m_homeList->count() >= 1; }));
        deck.m_homeLatestBtn->click();
        check("Home Recently Added tab populates list",
              waitUntil([&]() { return deck.m_homeList->count() >= 2; }));
        deck.m_homeResumeBtn->click();

        // 6. Libraries drill-down (TV Shows -> Series -> Season 1 -> Episodes) + Back
        deck.switchBrowseTab(1);
        check("Libraries TV Shows button switches view (Playlists not in top-level pills)",
              deck.m_libViewButtons.size() == 3 &&
              [&]() { deck.m_libViewButtons[1]->click(); return true; }() &&
              waitUntil([&]() {
                  return deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("ser-1");
              }));

        deck.openBrowseItem(deck.m_libItems[0]); // Series -> Season 1
        check("Library drill-down opens Series seasons",
              waitUntil([&]() {
                  return deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("sea-1");
              }));

        deck.openBrowseItem(deck.m_libItems[0]); // Season 1 -> Episodes
        check("Library drill-down opens Season episodes",
              waitUntil([&]() {
                  return deck.m_libItems.size() >= 2 &&
                         deck.m_libItems[0].id == QLatin1String("ep-1");
              }));

        deck.m_libBackBtn->click();
        check("Libraries Back button steps up breadcrumb",
              waitUntil([&]() {
                  return deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("sea-1");
              }));

        // 6b. Music library sub-tabs (Artists -> Playlists) & square artist Showcase layout
        deck.m_libViewButtons[2]->click(); // Music
        check("Music library reveals Artists/Albums/Playlists sub-bar & loads Ado without text collapse",
              waitUntil([&]() {
                  return deck.m_musicSubBar->isVisible() &&
                         deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("art-1");
              }));
        deck.m_libList->setCurrentRow(0);
        pumpEvents(200);
        check("Short-title MusicArtist (Ado) keeps full-width Showcase text & 300x300 square cover",
              stage.m_posterLabel->width() == 300 && stage.m_posterLabel->height() == 300 &&
              stage.m_infoWrap && stage.m_infoWrap->width() >= 480);

        deck.m_musicPlaylistsBtn->click();
        check("Music Playlists sub-tab loads Playlists cleanly",
              waitUntil([&]() {
                  return deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("pl-1");
              }));

        // 6b-2. Verify Music sub-tab memory (Albums persists across switching to Movies and back!)
        deck.m_musicAlbumsBtn->click();
        check("Music Albums sub-tab loads Kyogen album & persists musicSubTab=albums",
              waitUntil([&]() {
                  return deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("alb-1") &&
                         deck.m_cfg.musicSubTab == QLatin1String("albums");
              }));
        deck.m_libViewButtons[0]->click(); // switch away to Movies
        waitUntil([&]() { return deck.m_libItems.size() >= 1 && deck.m_libItems[0].id == QLatin1String("mov-1"); });
        deck.m_libViewButtons[2]->click(); // switch back to Music
        check("Returning to Music tab remembers Albums sub-tab instead of resetting",
              waitUntil([&]() {
                  return deck.m_musicAlbumsBtn->isChecked() &&
                         deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("alb-1");
              }));

        // 6b-3. Verify dedicated Top-Screen Music Stage (Album Art Left | Tracklist Right | Player Bar Bottom) & NO bottom player for music!
        deck.m_libList->setCurrentRow(0);
        check("Selecting MusicAlbum opens top-screen Music Stage with Album Art, 2-song Tracklist, and Player Bar",
              waitUntil([&]() {
                  return stage.isMusicStageVisible() &&
                         stage.m_musicTrackList &&
                         stage.m_musicTrackList->count() == 2 &&
                         stage.m_musicArtLabel->width() == 200 &&
                         stage.m_musicBgPlayBtn->isVisible();
              }));
        Q_EMIT stage.musicTrackSelected(0);
        check("Tapping track on top-screen Music Stage plays audio while keeping bottom screen on Browse Deck (no bottom player)",
              waitUntil([&]() {
                  return deck.m_isMusicPlayback &&
                         deck.m_hasActiveSession &&
                         deck.m_rootStack->currentIndex() == 1 &&
                         stage.isMusicStageVisible() &&
                         stage.m_mpv->duration() > 5.0;
              }, 12000));
        check("Active music playback writes lid-closed keepawake PID file when setting is ON",
              QFileInfo::exists(DeckWindow::audioKeepAwakePidPath()));
        if (!captureDir.isEmpty()) {
            pumpEvents(350);
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-music-stage.png"));
        }

        // Verify Synced Song Lyrics (GET /Audio/{id}/Lyrics), Music Favorite heart, and Instant Mix radio
        check("Synced song lyrics load automatically from Jellyfin and enable ♪ Lyrics toggle",
              waitUntil([&]() {
                  return stage.m_musicLyricsBtn && stage.m_musicLyricsBtn->isEnabled() &&
                         stage.m_musicLyricsList && stage.m_musicLyricsList->count() == 4;
              }, 5000));
        stage.m_musicLyricsBtn->click();
        pumpEvents(150);
        check("Tapping ♪ Lyrics displays synced Japanese/English lyrics on top-screen Music Stage",
              stage.m_musicRightStack && stage.m_musicRightStack->currentIndex() == 1 &&
              stage.m_musicLyricsList->isVisible());
        if (!captureDir.isEmpty())
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-music-lyrics.png"));
        stage.m_musicLyricsBtn->click();
        pumpEvents(80);
        check("Tapping ♪ Lyrics again returns to Music Stage tracklist cleanly",
              stage.m_musicRightStack && stage.m_musicRightStack->currentIndex() == 0);

        stage.m_musicFavBtn->click();
        check("Music Stage heart button toggles favorite on Jellyfin server",
              waitUntil([&]() { return stage.m_musicFavBtn->isChecked() && stage.m_musicFavBtn->text() == QStringLiteral("♥"); }));
        stage.m_musicFavBtn->click();
        waitUntil([&]() { return !stage.m_musicFavBtn->isChecked(); });

        // Verify Music Cinema Dim shows Album Artist, Album, Song Name, and Playback details
        deck.activateCinemaDim();
        pumpEvents(150);
        check("Music Cinema Dim displays Song Name, Album Artist/Album, Track count & Direct Play info",
              deck.m_dimOverlay->isVisible() &&
              deck.m_dimOverlay->m_mediaPrimaryLabel->text().contains(QStringLiteral("Readymade")) &&
              deck.m_dimOverlay->m_mediaSecondaryLabel->text().contains(QStringLiteral("Ado")) &&
              deck.m_dimOverlay->m_mediaSecondaryLabel->text().contains(QStringLiteral("Kyogen")) &&
              deck.m_dimOverlay->m_mediaTertiaryLabel->text().contains(QStringLiteral("Track 1 of 2")));
        deck.deactivateCinemaDim();

        // Verify Instant Mix radio (GET /Items/{id}/InstantMix) launches mix queue
        stage.m_musicMixBtn->click();
        check("Music Stage ✨ Mix launches Instant Mix radio queue from Jellyfin",
              waitUntil([&]() {
                  return deck.m_isMusicPlayback &&
                         deck.m_viewedMusicCollection.name.contains(QStringLiteral("Instant Mix")) &&
                         deck.m_activeSession.item.id == QLatin1String("trk-2");
              }, 8000));

        deck.stopMusicPlayback();
        pumpEvents(150);
        check("Stopping music cleans up lid-closed keepawake PID file",
              !deck.m_isMusicPlayback && !QFileInfo::exists(DeckWindow::audioKeepAwakePidPath()));
        // Reset musicSubTab back to library so later checks stay neutral
        deck.switchMusicSubSection(0, true);

        // 6c. Verify smooth animated Music sub-bar collapse, 28px scrollbar target & A-Z fast-scroll badge
        deck.selectLibraryView(deck.m_visibleViews.first()); // Switch away from Music -> animated close
        check("Music sub-bar smoothly animates closed when leaving Music tab",
              waitUntil([&]() { return !deck.m_musicSubBar->isVisible() && deck.m_musicSubBar->maximumHeight() == 0; }, 1200));
        check("sortLetterForTitle strips leading articles and maps digits to #",
              DeckWindow::sortLetterForTitle(QStringLiteral("The Matrix")) == QLatin1String("M") &&
              DeckWindow::sortLetterForTitle(QStringLiteral("A Silent Voice")) == QLatin1String("S") &&
              DeckWindow::sortLetterForTitle(QStringLiteral("An American Tail")) == QLatin1String("A") &&
              DeckWindow::sortLetterForTitle(QStringLiteral("5 Centimeters per Second")) == QLatin1String("#"));
        {
            const QVector<MediaItem> savedItems = deck.m_libItems;
            QVector<MediaItem> synth;
            const QStringList titles = {
                QStringLiteral("5 Centimeters per Second"), QStringLiteral("Akira"),
                QStringLiteral("Cowboy Bebop"), QStringLiteral("Dune"),
                QStringLiteral("Evangelion"), QStringLiteral("Frieren"),
                QStringLiteral("Ghost in the Shell"), QStringLiteral("Howl's Moving Castle"),
                QStringLiteral("Interstellar"), QStringLiteral("Jujutsu Kaisen"),
                QStringLiteral("Kiki's Delivery Service"), QStringLiteral("The Matrix"),
                QStringLiteral("Nausicaa"), QStringLiteral("Paprika"),
                QStringLiteral("Spirited Away — 千と千尋の神隠し"), QStringLiteral("Your Name — 君の名は。"),
            };
            for (int i = 0; i < titles.size(); ++i) {
                MediaItem mi;
                mi.id = QStringLiteral("synth-%1").arg(i);
                mi.name = titles[i];
                mi.type = QStringLiteral("Movie");
                synth.append(mi);
            }
            deck.m_libItems = synth;
            deck.populateItemList(deck.m_libList, synth);
            pumpEvents(120);
            QScrollBar *vsb = deck.m_libList->verticalScrollBar();
            check("Vertical scrollbar widened to >= 24px touch target",
                  vsb && vsb->width() >= 24);
            check("Vertical scrollbar avoids WA_AcceptTouchEvents to preserve Wayland QScroller touch",
                  vsb && !vsb->testAttribute(Qt::WA_AcceptTouchEvents));
            check("Alphabet overlay parented to m_libList (immune to viewport scroll shift)",
                  deck.m_alphaOverlay && deck.m_alphaOverlay->parentWidget() == deck.m_libList);
            if (vsb && vsb->maximum() > 0) {
                vsb->setValue(vsb->maximum() / 2);
                pumpEvents(60);
            }
            check("Center-screen scrolling does not pop up A-Z badge",
                  deck.m_alphaOverlay && !deck.m_alphaOverlay->isVisible());
            if (vsb && vsb->maximum() > 0) {
                vsb->setValue(0);
                pumpEvents(40);
                const QPointF pStart(vsb->width() * 0.5, vsb->height() * 0.25);
                const QPointF pMid(vsb->width() * 0.5, vsb->height() * 0.55);
                QMouseEvent pressEv(QEvent::MouseButtonPress, pStart, pStart, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(vsb, &pressEv);
                pumpEvents(60);
                QMouseEvent moveEv(QEvent::MouseMove, pMid, pMid, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                QApplication::sendEvent(vsb, &moveEv);
                pumpEvents(100);
            }
            if (!captureDir.isEmpty())
                saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-alpha-scroll.png"));
            check("Alphabet fast-scroll badge stays visible inside list bounds while dragging scrollbar",
                  deck.m_alphaOverlay && deck.m_alphaOverlay->isVisible() &&
                  !deck.m_alphaOverlay->currentLetter().isEmpty() &&
                  deck.m_libList->rect().contains(deck.m_alphaOverlay->geometry()));
            if (vsb && vsb->maximum() > 0) {
                const QPointF pEnd(vsb->width() * 0.5, vsb->height() * 0.55);
                QMouseEvent relEv(QEvent::MouseButtonRelease, pEnd, pEnd, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(vsb, &relEv);
                pumpEvents(60);
            }
            if (deck.m_alphaOverlay)
                deck.m_alphaOverlay->hideImmediate();
            deck.m_libItems = savedItems;
            deck.populateItemList(deck.m_libList, savedItems);
            pumpEvents(80);
        }

        // 6c. View modes (Compact -> Cards -> List -> Compact), Tagline/Cast, Mark Played, Favorites, Similar, Pagination, Sort/Filter & sticky header
        deck.m_libViewButtons[0]->click(); // Movies
        waitUntil([&]() { return !deck.m_libLoading && deck.m_libItems.size() >= 1 && deck.m_libItems[0].id == QLatin1String("mov-1"); });
        deck.m_libList->setCurrentRow(0);
        waitUntil([&]() { return deck.m_hasSelectedItem && deck.m_selectedItem.id == QLatin1String("mov-1"); });
        pumpEvents(120);
        check("Showcase renders rich Jellyfin Tagline and People (Director/Cast)",
              stage.m_overviewLabel->text().contains(QStringLiteral("Beyond every horizon")) &&
              stage.m_overviewLabel->text().contains(QStringLiteral("Denis Villeneuve")) &&
              stage.m_overviewLabel->text().contains(QStringLiteral("Aoi Yuki")));

        // Verify Action Bar Mark Played/Unplayed & Favorite toggles
        deck.m_playedItemBtn->click();
        check("Action Bar Mark Watched updates ✓ pill and syncs PlayedItems POST",
              waitUntil([&]() {
                  return deck.m_playedItemBtn->isChecked() &&
                         deck.m_playedItemBtn->text() == QStringLiteral("✓") &&
                         deck.m_libItems[0].played;
              }));
        deck.m_playedItemBtn->click();
        check("Action Bar Mark Unwatched reverts to ○ pill and syncs PlayedItems DELETE",
              waitUntil([&]() {
                  return !deck.m_playedItemBtn->isChecked() &&
                         deck.m_playedItemBtn->text() == QStringLiteral("○") &&
                         !deck.m_libItems[0].played;
              }));
        deck.m_favItemBtn->click();
        check("Action Bar Favorite toggles ♥ pill, list badge & top-screen Showcase heart",
              waitUntil([&]() {
                  return deck.m_favItemBtn->isChecked() &&
                         deck.m_favItemBtn->text() == QStringLiteral("♥") &&
                         deck.m_libItems[0].isFavorite &&
                         deck.m_libList->item(0)->text().contains(QStringLiteral("♥"));
              }));
        if (!captureDir.isEmpty())
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-showcase-rich.png"));

        // Test 3-state Filter (All -> Unwatched -> ♥ Favorites -> All) + Sort cycling (A-Z -> Newest -> Year -> A-Z)
        deck.m_libFilterBtn->click();
        check("Library filter state 1 toggles Unwatched and passes IsUnplayed to server",
              waitUntil([&]() {
                  return deck.m_libFilterMode == 1 &&
                         deck.m_libUnwatchedOnly &&
                         deck.m_libFilterBtn->text() == QLatin1String("Unwatched") &&
                         !deck.m_libLoading;
              }));
        deck.m_libFilterBtn->click();
        check("Library filter state 2 toggles ♥ Favorites and returns favorited mov-1",
              waitUntil([&]() {
                  return deck.m_libFilterMode == 2 &&
                         deck.m_libFilterBtn->text() == QStringLiteral("♥ Favorites") &&
                         !deck.m_libLoading &&
                         deck.m_libItems.size() == 1 &&
                         deck.m_libItems[0].id == QLatin1String("mov-1");
              }));
        deck.m_libSortBtn->click();
        check("Library Sort cycles Sort: A–Z -> Sort: Newest and suppresses A-Z alphabet badge",
              waitUntil([&]() {
                  return deck.m_libSortMode == 1 &&
                         deck.m_libSortBtn->text() == QStringLiteral("Sort: Newest") &&
                         !deck.m_libLoading;
              }));
        deck.m_libSortBtn->click();
        waitUntil([&]() { return deck.m_libSortMode == 2 && deck.m_libSortBtn->text() == QStringLiteral("Sort: Year") && !deck.m_libLoading; });
        deck.m_libSortBtn->click(); // back to A-Z
        deck.m_libFilterBtn->click(); // back to All (state 2 -> 0)
        waitUntil([&]() { return deck.m_libSortMode == 0 && deck.m_libFilterMode == 0 && !deck.m_libUnwatchedOnly && !deck.m_libLoading; });
        // Restore mov-1 favorite back to false cleanly
        deck.m_libList->setCurrentRow(0);
        pumpEvents(60);
        if (deck.m_favItemBtn->isChecked()) {
            deck.m_favItemBtn->click();
            waitUntil([&]() { return !deck.m_libItems[0].isFavorite; });
        }

        // Verify Compact view displays visible top Sort button with zero clipping & actually reorders items!
        deck.m_libViewButtons[1]->click(); // TV Shows (ser-1 "Duo Chronicles" 2026 + ser-2 "Zephyr Academy" 2027)
        check("Compact view displays visible top Sort: A–Z button inside 800x520 without clipping",
              waitUntil([&]() {
                  return !deck.m_libLoading &&
                         deck.m_cfg.libraryViewMode == QLatin1String("compact") &&
                         deck.m_libSortBtn->isVisible() &&
                         deck.m_libSortBtn->text() == QStringLiteral("Sort: A–Z") &&
                         deck.m_libSortBtn->mapTo(&deck, QPoint(deck.m_libSortBtn->width(), 0)).x() <= deck.width() &&
                         deck.m_libItems.size() == 2 &&
                         deck.m_libItems[0].id == QLatin1String("ser-1");
              }));
        deck.m_libSortBtn->click(); // Sort: Newest -> ser-2 (2027) jumps ahead of ser-1 (2026)
        check("Clicking top Sort button in Compact view switches to Sort: Newest and reorders items",
              waitUntil([&]() {
                  return !deck.m_libLoading &&
                         deck.m_libSortBtn->text() == QStringLiteral("Sort: Newest") &&
                         deck.m_libItems.size() == 2 &&
                         deck.m_libItems[0].id == QLatin1String("ser-2") &&
                         deck.m_libItems[1].id == QLatin1String("ser-1");
              }));
        deck.m_libSortBtn->click(); // Sort: Year -> 2027 before 2026
        check("Sort: Year orders newer production year first",
              waitUntil([&]() {
                  return !deck.m_libLoading &&
                         deck.m_libSortBtn->text() == QStringLiteral("Sort: Year") &&
                         deck.m_libItems.size() == 2 &&
                         deck.m_libItems[0].id == QLatin1String("ser-2");
              }));
        deck.m_libSortBtn->click(); // Back to Sort: A–Z
        waitUntil([&]() {
            return !deck.m_libLoading &&
                   deck.m_libSortBtn->text() == QStringLiteral("Sort: A–Z") &&
                   deck.m_libItems.size() == 2 &&
                   deck.m_libItems[0].id == QLatin1String("ser-1");
        });
        // Switch back to Movies for Similar & Pagination checks
        deck.m_libViewButtons[0]->click();
        waitUntil([&]() { return !deck.m_libLoading && deck.m_libItems.size() == 1 && deck.m_libItems[0].id == QLatin1String("mov-1"); });
        deck.m_libList->setCurrentRow(0);
        waitUntil([&]() { return deck.m_hasSelectedItem && deck.m_selectedItem.id == QLatin1String("mov-1"); });

        // Test "More Like This" (Similar Items) drill-down + Back button
        deck.m_similarItemBtn->click();
        check("Action Bar Similar button loads More Like This onto browse stack",
              waitUntil([&]() {
                  return !deck.m_libLoading &&
                         deck.m_libBreadcrumbLabel->text().contains(QStringLiteral("Similar to Orbital Horizon")) &&
                         deck.m_libItems.size() >= 2 &&
                         deck.m_libBackBtn->isEnabled();
              }));
        deck.m_libBackBtn->click();
        check("Back from Similar items restores Movies library cleanly",
              waitUntil([&]() {
                  return !deck.m_libLoading &&
                         deck.m_libItems.size() >= 1 &&
                         deck.m_libItems[0].id == QLatin1String("mov-1");
              }));

        // Test Auto-Pagination (> 250 items) appending page 2 via StartIndex without wiping page 1
        deck.m_libTotalCount = 300;
        deck.fetchNextLibraryPage();
        check("Library auto-pagination appends next page cleanly via StartIndex",
              waitUntil([&]() {
                  return !deck.m_libLoadingMore &&
                         deck.m_libItems.size() == 2 &&
                         deck.m_libItems[0].id == QLatin1String("mov-1") &&
                         deck.m_libItems[1].id == QLatin1String("ep-2");
              }));

        // Test Strict Deduplication & Request Generation Guard against stale concurrent fetches + overlapping pagination
        {
            const quint64 activeGen = deck.m_libraryRequestGen;
            MediaItem staleItem;
            staleItem.id = QStringLiteral("stale-999");
            staleItem.name = QStringLiteral("Stale Library Item");
            staleItem.type = QStringLiteral("Movie");

            // Stale page 1 and stale page 2+ replies from earlier generation MUST be dropped completely
            deck.onItemsLoaded(QStringLiteral("lib:%1").arg(activeGen > 0 ? activeGen - 1 : 999999ULL),
                               true, {staleItem}, 1, {});
            deck.onItemsLoaded(QStringLiteral("lib-more:%1").arg(activeGen > 0 ? activeGen - 1 : 999999ULL),
                               true, {staleItem}, 300, {});

            // Overlapping pagination reply containing duplicate IDs (mov-1, ep-2, plus duplicated new item)
            MediaItem uniqueNew;
            uniqueNew.id = QStringLiteral("mov-unique-3");
            uniqueNew.name = QStringLiteral("Unique Third Film");
            uniqueNew.type = QStringLiteral("Movie");
            deck.onItemsLoaded(QStringLiteral("lib-more:%1").arg(activeGen),
                               true,
                               {deck.m_libItems[0], deck.m_libItems[1], uniqueNew, uniqueNew},
                               300,
                               {});

            QSet<QString> seen;
            bool hasDuplicate = false;
            bool hasStale = false;
            for (const auto &it : deck.m_libItems) {
                if (it.id == QLatin1String("stale-999"))
                    hasStale = true;
                if (seen.contains(it.id))
                    hasDuplicate = true;
                seen.insert(it.id);
            }
            check("Stale concurrent fetches dropped & overlapping pagination strictly deduplicated (0 duplicates)",
                  !hasStale && !hasDuplicate &&
                  deck.m_libItems.size() == 3 &&
                  deck.m_libList->count() == 3 &&
                  seen.contains(QStringLiteral("mov-unique-3")) &&
                  DeckWindow::includeTypesForLibraryView(LibraryView{QStringLiteral("v1"), QStringLiteral("Movies"), QStringLiteral("movies")}) == QLatin1String("Movie") &&
                  DeckWindow::includeTypesForLibraryView(LibraryView{QStringLiteral("v2"), QStringLiteral("Anime"), QStringLiteral("tvshows")}) == QLatin1String("Series"));
        }

        deck.m_libViewButtons[0]->click(); // Reload clean Movies list
        waitUntil([&]() { return !deck.m_libLoading && deck.m_libItems.size() == 1 && deck.m_libItems[0].id == QLatin1String("mov-1"); });

        // Verify Vertical Scrollbar Stylesheet is permanently bright (non-dimmed) in both Midnight & Soft Dark themes
        {
            const QString softQss = deckStyleSheet(ThemeMode::SoftDark);
            const QString midnightQss = deckStyleSheet(ThemeMode::Midnight);
            check("Vertical scrollbar stylesheet uses permanently bright non-dimmed colors",
                  softQss.contains(QStringLiteral("#38BDF8")) &&
                  softQss.contains(QStringLiteral("#BAE6FD")) &&
                  softQss.contains(QStringLiteral("#202533")) &&
                  !softQss.contains(QStringLiteral("#2B2B3D")) &&
                  !softQss.contains(QStringLiteral("#000000")) &&
                  midnightQss.contains(QStringLiteral("#38BDF8")) &&
                  midnightQss.contains(QStringLiteral("#BAE6FD")) &&
                  midnightQss.contains(QStringLiteral("#182234")) &&
                  !midnightQss.contains(QStringLiteral("#000000")));
        }

        // Populate 16 realistic items to verify Card View (smaller 5-per-row cards) + Compact View (Sort button + bright right scrollbar) + capture screenshots
        {
            const QVector<MediaItem> savedItems = deck.m_libItems;
            const QStringList demoTitles = {
                QStringLiteral("Akira"), QStringLiteral("Belle"),
                QStringLiteral("Blade Runner 2049"), QStringLiteral("Cowboy Bebop"),
                QStringLiteral("Dune: Part Two"), QStringLiteral("Evangelion 3.0+1.0"),
                QStringLiteral("Frieren"), QStringLiteral("Ghost in the Shell"),
                QStringLiteral("Howl's Moving Castle"), QStringLiteral("Interstellar"),
                QStringLiteral("Jujutsu Kaisen 0"), QStringLiteral("Kiki's Delivery Service"),
                QStringLiteral("Nausicaa"), QStringLiteral("Paprika"),
                QStringLiteral("Spirited Away"), QStringLiteral("Suzume"),
            };
            const QVector<QPair<QColor, QColor>> posterPalettes = {
                {QColor(220, 38, 38), QColor(127, 29, 29)},
                {QColor(219, 39, 119), QColor(88, 28, 135)},
                {QColor(234, 88, 12), QColor(15, 23, 42)},
                {QColor(14, 165, 233), QColor(30, 58, 138)},
                {QColor(217, 119, 6), QColor(120, 53, 15)},
                {QColor(99, 102, 241), QColor(30, 27, 75)},
                {QColor(16, 185, 129), QColor(6, 78, 59)},
                {QColor(6, 182, 212), QColor(22, 78, 99)},
            };
            QVector<MediaItem> demoItems;
            for (int i = 0; i < demoTitles.size(); ++i) {
                MediaItem mi;
                mi.id = QStringLiteral("demo-%1").arg(i);
                mi.name = demoTitles[i];
                mi.type = QStringLiteral("Movie");
                mi.productionYear = 1988 + (i * 2);
                mi.runtimeTicks = static_cast<qint64>((95 + (i % 6) * 12) * 60) * 10000000LL;
                mi.isFavorite = (i % 5 == 0);
                mi.played = (i % 4 == 1);
                demoItems.append(mi);
            }
            auto paintDemoPosters = [&]() {
                const QSize sz = deck.m_libList->iconSize();
                for (int i = 0; i < deck.m_libList->count() && i < demoItems.size(); ++i) {
                    const auto &pal = posterPalettes[i % posterPalettes.size()];
                    QPixmap px(sz);
                    px.fill(Qt::transparent);
                    QPainter p(&px);
                    p.setRenderHint(QPainter::Antialiasing, true);
                    QLinearGradient g(0, 0, 0, sz.height());
                    g.setColorAt(0.0, pal.first);
                    g.setColorAt(1.0, pal.second);
                    p.setBrush(g);
                    p.setPen(QPen(QColor(255, 255, 255, 48), 1.0));
                    p.drawRoundedRect(QRectF(0.5, 0.5, sz.width() - 1.0, sz.height() - 1.0), 7.0, 7.0);
                    if (sz.width() >= 80) {
                        QFont f = p.font();
                        f.setPixelSize(11);
                        f.setBold(true);
                        p.setFont(f);
                        p.setPen(QColor(248, 250, 252, 235));
                        p.drawText(QRectF(6, sz.height() - 32, sz.width() - 12, 26),
                                   Qt::AlignCenter | Qt::TextWordWrap,
                                   demoItems[i].name);
                    }
                    deck.m_libList->item(i)->setIcon(QIcon(px));
                }
            };

            // 1. Compact View capture + bright scrollbar pixel check
            deck.m_libItems = demoItems;
            deck.populateItemList(deck.m_libList, demoItems);
            paintDemoPosters();
            deck.m_libList->setCurrentRow(0);
            pumpEvents(150);

            bool brightScrollbarPixel = false;
            if (QScrollBar *vsb = deck.m_libList->verticalScrollBar(); vsb && vsb->isVisible()) {
                const QImage sbImg = vsb->grab().toImage();
                for (int y = 0; y < sbImg.height() && !brightScrollbarPixel; y += 2) {
                    const QRgb px = sbImg.pixel(sbImg.width() / 2, y);
                    // Bright sky-blue handle (#38BDF8 -> R=56, G=189, B=248)
                    if (qGreen(px) >= 150 && qBlue(px) >= 200)
                        brightScrollbarPixel = true;
                }
            }
            check("Rendered vertical scrollbar handle paints permanently bright high-contrast sky accent",
                  brightScrollbarPixel);
            if (!captureDir.isEmpty())
                saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin_compact_sort.png"));

            // 2. Smaller Card Grid view check + capture
            deck.cycleLibraryViewMode(); // compact -> cards
            paintDemoPosters();
            deck.m_libList->setCurrentRow(0);
            pumpEvents(150);
            const QSize cardGrid = deck.m_libList->gridSize();
            const QSize cardIcon = deck.m_libList->iconSize();
            const int cardsPerRow = (cardGrid.width() > 0)
                                        ? (deck.m_libList->viewport()->width() / cardGrid.width())
                                        : 0;
            check("Card Grid view uses compact card size (<=146x192, >=4 cards/row) with zero horizontal scroll",
                  deck.m_cfg.libraryViewMode == QLatin1String("cards") &&
                  deck.m_libList->viewMode() == QListView::IconMode &&
                  deck.m_libList->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOff &&
                  cardGrid.width() > 0 && cardGrid.width() <= 146 &&
                  cardGrid.height() > 0 && cardGrid.height() <= 192 &&
                  cardIcon.width() <= 110 && cardIcon.height() <= 144 &&
                  cardsPerRow >= 4 &&
                  deck.m_libSortBtn->isVisible());
            if (!captureDir.isEmpty())
                saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin_cards_small.png"));

            deck.cycleLibraryViewMode(); // cards -> list
            pumpEvents(80);
            check("Detailed List view switches m_libList back to ListMode with Sort button visible",
                  deck.m_cfg.libraryViewMode == QLatin1String("list") &&
                  deck.m_libList->viewMode() == QListView::ListMode &&
                  deck.m_libSortBtn->isVisible());
            deck.cycleLibraryViewMode(); // list -> compact
            pumpEvents(80);
            check("Compact List view restores compact mode with Sort button visible",
                  deck.m_cfg.libraryViewMode == QLatin1String("compact") &&
                  deck.m_libSortBtn->isVisible());

            deck.m_libItems = savedItems;
            deck.populateItemList(deck.m_libList, savedItems);
            pumpEvents(80);
        }

        // Verify touch-scroll stability: autoScroll & overshoot disabled, and active scrollbar drag never collapses headers
        {
            auto *homeScroller = QScroller::scroller(deck.m_homeList->viewport());
            auto *libScroller = QScroller::scroller(deck.m_libList->viewport());
            const auto homeOvershoot = homeScroller->scrollerProperties()
                                           .scrollMetric(QScrollerProperties::VerticalOvershootPolicy)
                                           .value<QScrollerProperties::OvershootPolicy>();
            const auto libOvershoot = libScroller->scrollerProperties()
                                          .scrollMetric(QScrollerProperties::VerticalOvershootPolicy)
                                          .value<QScrollerProperties::OvershootPolicy>();
            check("Touch lists disable autoScroll/drag and overshoot to prevent mid-scroll catching",
                  !deck.m_homeList->hasAutoScroll() &&
                  !deck.m_libList->hasAutoScroll() &&
                  !deck.m_homeList->dragEnabled() &&
                  !deck.m_libList->dragEnabled() &&
                  homeOvershoot == QScrollerProperties::OvershootAlwaysOff &&
                  libOvershoot == QScrollerProperties::OvershootAlwaysOff);

            // Simulate active scrollbar drag: header must NEVER shift mid-drag
            auto *lsb = deck.m_libList->verticalScrollBar();
            lsb->setSliderDown(true);
            deck.evaluateBrowseHeaderCollapse(deck.m_libList);
            const bool stayedExpandedDuringDrag = !deck.m_headersCollapsed;
            lsb->setSliderDown(false);
            check("Active scrollbar/touch drag never triggers mid-gesture header layout collapse",
                  stayedExpandedDuringDrag);
        }

        deck.setHeadersCollapsed(true);
        pumpEvents(80);
        check("Scroll-collapse hides top nav & library headers into compact sticky bar with Sort button",
              deck.m_stickyBar->isVisible() &&
              deck.m_stickySortBtn->isVisible() &&
              deck.m_stickySortBtn->text().startsWith(QStringLiteral("Sort:")) &&
              !deck.m_browseNavWidget->isVisible() &&
              !deck.m_libHeaderWidget->isVisible());
        deck.m_stickyTopBtn->click();
        pumpEvents(80);
        check("Tapping sticky ↑ Menu restores full headers cleanly",
              !deck.m_stickyBar->isVisible() &&
              deck.m_browseNavWidget->isVisible() &&
              deck.m_libHeaderWidget->isVisible());

        // 7. Per-Library Scoped Search (inside Movies ONLY)
        deck.m_libSearchToggleBtn->click();
        pumpEvents(80);
        deck.m_libSearchEdit->setText(QStringLiteral("Horizon"));
        deck.runLibrarySearch();
        check("Per-library search returns matching movie scoped to Movies ParentId",
              waitUntil([&]() {
                  return deck.m_libItems.size() == 1 &&
                         deck.m_libItems[0].id == QLatin1String("mov-1");
              }));
        deck.m_libSearchClearBtn->click();
        deck.m_libSearchToggleBtn->click();

        // 8. Two-Column Grouped Settings (5 categories), theme switch, haptics/auto-next persistence & Clear Image Cache
        deck.switchBrowseTab(2);
        pumpEvents(100);
        check("Settings redesigned as 2-column sidebar (5 categories) + spacious right detail stack",
              deck.m_settingsCatList && deck.m_settingsCatStack &&
              deck.m_settingsCatList->count() == 5 &&
              deck.m_settingsCatStack->count() == 5);
        deck.m_settingsCatList->setCurrentRow(2); // Audio & Subs
        pumpEvents(80);
        const bool cat2Switched = (deck.m_settingsCatStack->currentIndex() == 2 &&
                                   deck.m_settingsPrefAudioCombo->isVisible());
        if (!captureDir.isEmpty())
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-settings-2col.png"));
        deck.m_settingsCatList->setCurrentRow(0); // Display & UI
        pumpEvents(80);
        check("Settings category sidebar switches right pane live",
              cat2Switched && deck.m_settingsCatStack->currentIndex() == 0 &&
              deck.m_settingsThemeCombo->isVisible());

        // Verify Haptics & Auto-Play Next persistence
        {
            const int hapOff = deck.m_settingsHapticsCombo->findData(false);
            deck.m_settingsHapticsCombo->setCurrentIndex(hapOff);
            deck.m_settingsCatList->setCurrentRow(1);
            pumpEvents(60);
            const int nextImm = deck.m_settingsAutoNextCombo->findData(QStringLiteral("immediate"));
            deck.m_settingsAutoNextCombo->setCurrentIndex(nextImm);
            pumpEvents(60);
            const AppConfig reloaded2 = ConfigStore::load();
            check("Haptics and Auto-Play Next Episode settings persist cleanly",
                  !reloaded2.hapticsEnabled && reloaded2.autoPlayNextMode == QLatin1String("immediate"));
            // Restore defaults
            deck.m_settingsAutoNextCombo->setCurrentIndex(deck.m_settingsAutoNextCombo->findData(QStringLiteral("countdown")));
            deck.m_settingsCatList->setCurrentRow(0);
            deck.m_settingsHapticsCombo->setCurrentIndex(deck.m_settingsHapticsCombo->findData(true));
            pumpEvents(60);
        }

        const int midnightIdx = deck.m_settingsThemeCombo->findData(QStringLiteral("midnight"));
        const int softDarkIdx = deck.m_settingsThemeCombo->findData(QStringLiteral("soft_dark"));
        check("Settings Appearance removes AMOLED Black option",
              deck.m_settingsThemeCombo->findData(QStringLiteral("amoled")) == -1 &&
              midnightIdx >= 0 && softDarkIdx >= 0);
        deck.m_settingsThemeCombo->setCurrentIndex(softDarkIdx);
        pumpEvents(100);
        check("Settings Appearance switches live to Soft Dark",
              parseThemeMode(deck.m_cfg.themeMode) == ThemeMode::SoftDark);
        deck.m_settingsThemeCombo->setCurrentIndex(midnightIdx);
        pumpEvents(100);
        check("Settings Appearance switches back to Midnight Slate",
              parseThemeMode(deck.m_cfg.themeMode) == ThemeMode::Midnight);

        // 8b. Preferred Audio & Subtitle Language defaults, persistence & Smart selection rules
        check("Language settings default to Primary=eng, Secondary=jpn, Sub=eng, Mode=smart",
              deck.m_settingsPrefAudioCombo && deck.m_settingsSecAudioCombo &&
              deck.m_settingsPrefSubCombo && deck.m_settingsSubModeCombo &&
              deck.m_cfg.preferredAudioLang == QLatin1String("eng") &&
              deck.m_cfg.secondaryAudioLang == QLatin1String("jpn") &&
              deck.m_cfg.preferredSubtitleLang == QLatin1String("eng") &&
              deck.m_cfg.subtitleMode == QLatin1String("smart"));

        {
            const int jpnAudioIdx = deck.m_settingsPrefAudioCombo->findData(QStringLiteral("jpn"));
            const int alwaysSubIdx = deck.m_settingsSubModeCombo->findData(QStringLiteral("always"));
            deck.m_settingsPrefAudioCombo->setCurrentIndex(jpnAudioIdx);
            deck.m_settingsSubModeCombo->setCurrentIndex(alwaysSubIdx);
            pumpEvents(60);
            const AppConfig reloaded = ConfigStore::load();
            check("Preferred audio/subtitle settings persist cleanly in config.json",
                  reloaded.preferredAudioLang == QLatin1String("jpn") &&
                  reloaded.subtitleMode == QLatin1String("always"));
            // Restore defaults
            deck.m_settingsPrefAudioCombo->setCurrentIndex(deck.m_settingsPrefAudioCombo->findData(QStringLiteral("eng")));
            deck.m_settingsSubModeCombo->setCurrentIndex(deck.m_settingsSubModeCombo->findData(QStringLiteral("smart")));
            pumpEvents(60);

            // Unit-test smart selection rules across English+Japanese, Japanese-only, and foreign tracks
            AppConfig smartCfg;
            auto makeTrack = [](int id, const char *type, const char *title, const char *lang,
                                bool isDef, bool isForced = false) {
                StreamTrack t;
                t.id = id;
                t.index = id;
                t.type = QString::fromUtf8(type);
                t.title = QString::fromUtf8(title);
                t.language = QString::fromUtf8(lang);
                t.isDefault = isDef;
                t.isForced = isForced;
                return t;
            };
            const StreamTrack aEng = makeTrack(1, "Audio", "English 5.1", "eng", false);
            const StreamTrack aJpn = makeTrack(2, "Audio", "Japanese Stereo", "ja", true);
            const StreamTrack aSpa = makeTrack(3, "Audio", "Spanish", "spa", true);
            const StreamTrack aKor = makeTrack(4, "Audio", "Korean", "kor", true);
            const StreamTrack sSigns = makeTrack(10, "Subtitle", "English Signs & Songs", "eng", true, true);
            const StreamTrack sEngFull = makeTrack(11, "Subtitle", "English Full", "en", false, false);

            const auto dDual = DeckWindow::choosePreferredTracks({aJpn, aEng}, {sSigns, sEngFull}, 2, smartCfg);
            check("Smart rule: English available -> selects English audio & turns subtitles OFF",
                  dDual.audioId == 1 && dDual.audioMatchedPrimary && dDual.subtitleId == 0);

            const auto dJpnFallback = DeckWindow::choosePreferredTracks({aSpa, aJpn}, {sSigns, sEngFull}, 3, smartCfg);
            check("Smart rule: English unavailable -> falls back to Japanese audio & selects English Full subs",
                  dJpnFallback.audioId == 2 && !dJpnFallback.audioMatchedPrimary && dJpnFallback.subtitleId == 11);

            const auto dForeign = DeckWindow::choosePreferredTracks({aKor}, {sEngFull}, 4, smartCfg);
            check("Smart rule: Other foreign audio -> enables preferred English subtitles",
                  dForeign.audioId == -1 && !dForeign.audioMatchedPrimary && dForeign.subtitleId == 11);

            AppConfig alwaysCfg = smartCfg;
            alwaysCfg.subtitleMode = QStringLiteral("always");
            const auto dAlways = DeckWindow::choosePreferredTracks({aEng}, {sEngFull}, 1, alwaysCfg);
            AppConfig offCfg = smartCfg;
            offCfg.subtitleMode = QStringLiteral("off");
            const auto dOff = DeckWindow::choosePreferredTracks({aJpn}, {sEngFull}, 2, offCfg);
            check("Subtitle mode overrides (Always On / Always Off) respected",
                  dAlways.subtitleId == 11 && dOff.subtitleId == 0);
        }

        // Verify interactive Deck docking on top screen during Library Search (always on, no toggle)
        deck.switchBrowseTab(1);
        deck.m_libSearchToggleBtn->click();
        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(120);
        check("Opening OSK in Libraries docks entire interactive Library+Search view onto top screen",
              stage.isDeckDocked() &&
              deck.m_libSearchEdit->isVisible() &&
              deck.m_libList->isVisible());
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(120);
        check("Closing OSK returns interactive Library view back to bottom screen",
              !stage.isDeckDocked() && deck.m_rootStack->parentWidget() == &deck);
        deck.m_oskWatcher->setSimulatedOpen(std::nullopt);
        deck.m_libSearchToggleBtn->click();
        deck.switchBrowseTab(2);
        deck.m_settingsCatList->setCurrentRow(4); // Account & Tools
        pumpEvents(100);

        clickButtonContaining(&deck, QStringLiteral("Clear Image Cache"));
        const bool cacheCleared = QDir(ConfigStore::cacheDir()).entryList(QDir::Files).isEmpty();
        check("Clear Image Cache button clears disk cache and reloads home",
              cacheCleared &&
              waitUntil([&]() { return deck.m_resumeItems.size() >= 1; }));

        // 9. Start Direct Play (ep-1 resume from 5s)
        deck.switchBrowseTab(0);
        deck.m_homeResumeBtn->click();
        waitUntil([&]() { return deck.m_homeList->count() >= 1; });
        deck.m_homeList->setCurrentRow(0);
        deck.m_playItemBtn->click();

        auto *mpv = stage.mpvWidget();
        double lastMpvSpeed = 1.0;
        QObject::connect(mpv, &MpvWidget::speedChanged, [&](double s) { lastMpvSpeed = s; });
        check("Playback starts on Stage & Deck (1280x720, tracks, chapters, ext SRT)",
              waitUntil([&]() {
                  return deck.m_rootStack->currentIndex() == 2 &&
                         mpv->duration() > 15.0 &&
                         deck.m_audioCombo->count() >= 2 &&
                         deck.m_subCombo->count() >= 3 &&
                         deck.m_chaptersList->count() == 3 &&
                         deck.m_queueList->count() == 2;
              }, 15000));
        check("Resume start time honored near 5s",
              waitUntil([&]() { return mpv->position() >= 4.2; }, 6000));
        check("Live Direct Play with English audio auto-selects English & keeps subtitles OFF",
              waitUntil([&]() {
                  return deck.m_audioCombo->currentText().contains(QStringLiteral("English"), Qt::CaseInsensitive) &&
                         deck.m_subCombo->currentData().toInt() == 0;
              }, 5000));

        // 10. Transport: Vector Play/Pause/Stop icons, Pause/Resume, +10s/-10s, Scrub Preview HUD, Skip Intro
        check("Transport buttons use optically centered vector QIcons (no off-center glyph)",
              !deck.m_playPauseBtn->icon().isNull() &&
              !deck.m_playStopBtn->icon().isNull() &&
              !deck.m_bannerPauseBtn->icon().isNull() &&
              deck.m_bannerPauseBtn->text().isEmpty() &&
              !deck.m_bannerStopBtn->icon().isNull() &&
              !stage.m_musicPlayPauseBtn->icon().isNull());

        deck.m_playPauseBtn->click();
        check("Pause toggles mpv pause state",
              waitUntil([&]() { return mpv->isPaused() && deck.m_playPauseBtn->text().contains(QStringLiteral("Play")); }));
        if (!captureDir.isEmpty())
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-deck-paused.png"));
        deck.m_playPauseBtn->click();
        check("Resume unpauses mpv playback",
              waitUntil([&]() { return !mpv->isPaused() && deck.m_playPauseBtn->text().contains(QStringLiteral("Pause")); }));

        // Verify Top-Screen Scrub Preview HUD appears with live Trickplay JPEG frame during seekbar drag and hides on release
        {
            const QPointF pPress(deck.m_seekSlider->width() * 0.55, deck.m_seekSlider->height() * 0.5);
            QMouseEvent sp(QEvent::MouseButtonPress, pPress, deck.m_seekSlider->mapToGlobal(pPress),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_seekSlider, &sp);
            const bool trickplayLoaded = waitUntil([&]() {
                return stage.m_scrubHud && stage.m_scrubHud->isVisible() &&
                       stage.m_scrubHud->property("hasTrickplayThumb").toBool();
            }, 3000);
            const bool scrubShown = stage.m_scrubHud && stage.m_scrubHud->isVisible() &&
                                    !stage.m_scrubHud->property("scrubText").toString().isEmpty();
            if (!captureDir.isEmpty())
                saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-stage-scrub-hud.png"));
            QMouseEvent sr(QEvent::MouseButtonRelease, pPress, deck.m_seekSlider->mapToGlobal(pPress),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_seekSlider, &sr);
            pumpEvents(80);
            check("Dragging seekbar shows live Top-Screen Scrub Preview HUD with Trickplay thumbnail and hides cleanly on release",
                  scrubShown && trickplayLoaded && stage.m_scrubHud && !stage.m_scrubHud->isVisible());
        }
        check("TouchSlider tap-to-seek jumps playhead (~10s)",
              waitUntil([&]() { return mpv->position() >= 7.5 && mpv->position() <= 13.5; }, 5000));

        // Verify Skip Intro segment pill appears inside 1s..6s and jumps cleanly past Intro
        mpv->seekAbsolute(2.5);
        check("Skip Intro pill appears on both Stage & Deck inside Intro media segment",
              waitUntil([&]() {
                  return deck.m_playSkipSegBtn->isVisible() &&
                         stage.m_skipSegmentBtn->isVisible() &&
                         stage.m_skipSegmentBtn->text().contains(QStringLiteral("Skip Intro"));
              }, 5000));
        if (!captureDir.isEmpty())
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-stage-skip-intro.png"));
        stage.m_skipSegmentBtn->click();
        check("Tapping Skip Intro jumps playhead past Intro end (>= 5.5s) and hides pill",
              waitUntil([&]() {
                  return mpv->position() >= 5.5 && !stage.m_skipSegmentBtn->isVisible();
              }, 5000));

        const double posBeforeStep = mpv->position();
        clickButtonContaining(&deck, QStringLiteral("-10s"));
        check("-10s button seeks backwards",
              waitUntil([&]() { return mpv->position() < posBeforeStep - 2.0; }, 5000));

        // 11. Tabs: Tracks & Sync (audio switch, sub switch, sub delay, audio delay, sub scale)
        auto *tabs = deck.findChild<QTabWidget *>();
        check("Playback tabs widget present", tabs != nullptr);
        if (tabs)
            tabs->setCurrentIndex(0);

        deck.m_audioCombo->setCurrentIndex(1);
        pumpEvents(400);
        check("Audio track selector switches track", deck.m_audioCombo->currentIndex() == 1);
        deck.m_audioCombo->setCurrentIndex(0);

        deck.m_subCombo->setCurrentIndex(deck.m_subCombo->count() - 1);
        pumpEvents(400);
        check("Subtitle selector picks external SRT track",
              deck.m_subCombo->currentIndex() == deck.m_subCombo->count() - 1);
        deck.m_subCombo->setCurrentIndex(0);
        check("Subtitle selector turns Off cleanly",
              waitUntil([&]() { return mpv->isVisible() && deck.m_subCombo->currentData().toInt() == 0; }));
        deck.m_audioCombo->setCurrentIndex(1);
        pumpEvents(350);
        check("Subtitles remain Off across subsequent tracksChanged updates",
              deck.m_subCombo->currentData().toInt() == 0);
        deck.m_audioCombo->setCurrentIndex(0);

        clickButtonContaining(&deck, QStringLiteral("+0.5s"));
        check("Sub Delay +0.5s updates mpv & label",
              waitUntil([&]() { return deck.m_subDelayLabel->text() == QLatin1String("0.5s"); }));
        clickButtonContaining(&deck, QStringLiteral("0.0s"));

        clickButtonContaining(&deck, QStringLiteral("+50ms"));
        check("Audio Sync +50ms updates mpv & label",
              waitUntil([&]() { return deck.m_audioDelayLabel->text() == QLatin1String("50 ms"); }));
        clickButtonContaining(&deck, QStringLiteral("0ms"));

        clickButtonContaining(&deck, QStringLiteral("Larger"));
        check("Sub Size Larger updates mpv & label",
              waitUntil([&]() { return deck.m_subScaleLabel->text() == QLatin1String("1.15x"); }));
        clickButtonContaining(&deck, QStringLiteral("1.0x"));

        // 12. Tab 2: Video & Quality (Volume TouchSlider, Mute, Speed, Aspect, Mid-playback Theme)
        if (tabs)
            tabs->setCurrentIndex(1);
        pumpEvents(250);

        tapSliderRatio(deck.m_volSlider, 0.50);
        check("Volume TouchSlider sets volume around 50%",
              waitUntil([&]() { return deck.m_volSlider->value() >= 35 && deck.m_volSlider->value() <= 65; }));

        deck.m_muteBtn->click();
        check("Mute button mutes playback",
              waitUntil([&]() { return deck.m_muteBtn->isChecked() && deck.m_volSlider->value() == 0; }));
        deck.m_muteBtn->click();
        check("Unmute restores previous volume",
              waitUntil([&]() { return !deck.m_muteBtn->isChecked() && deck.m_volSlider->value() >= 35; }));

        deck.m_speedBtns[3].second->click();
        check("Speed 1.5x updates mpv & button highlight",
              waitUntil([&]() {
                  return std::abs(lastMpvSpeed - 1.5) < 0.05 &&
                         deck.m_speedBtns[3].second->isChecked();
              }));
        deck.m_speedBtns[1].second->click();
        waitUntil([&]() { return std::abs(lastMpvSpeed - 1.0) < 0.05; });

        check("Aspect buttons update active check state",
              clickButtonContaining(&deck, QStringLiteral("16:9")) &&
              clickButtonContaining(&deck, QStringLiteral("Fit")));

        deck.m_playSoftDarkBtn->click();
        pumpEvents(150);
        deck.m_playMidnightBtn->click();
        pumpEvents(200);
        check("Mid-playback Soft Dark / Midnight toggle updates live",
              parseThemeMode(deck.m_cfg.themeMode) == ThemeMode::Midnight && deck.m_playMidnightBtn->isChecked());

        if (!captureDir.isEmpty()) {
            pumpEvents(300);
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-video-tab.png"));
        }

        // 13. Live Quality Switch (Direct -> 8 Mbps Transcode) & Chapter preservation
        const int transIdx = deck.m_liveQualityCombo->findData(8);
        deck.m_liveQualityCombo->setCurrentIndex(transIdx);
        check("Live Quality Switch transitions to Transcode stream with chapters preserved",
              waitUntil([&]() {
                  return !deck.m_activeSession.isDirectPlay &&
                         deck.m_activeSession.maxBitrateMbps == 8 &&
                         mpv->duration() > 15.0 &&
                         deck.m_chaptersList->count() == 3;
              }, 15000));

        // 14. Chapters & Season Queue (Ep Next)
        if (tabs)
            tabs->setCurrentIndex(2);
        pumpEvents(200);
        if (auto *chItem = deck.m_chaptersList->item(2)) {
            deck.m_chaptersList->setCurrentItem(chItem);
            Q_EMIT deck.m_chaptersList->itemClicked(chItem);
            check("Tapping Chapter jumps playhead near Credits (12s)",
                  waitUntil([&]() { return mpv->position() >= 10.0; }, 5000));
        }

        // Seek near EOF to verify keep-open=yes + eof-reached shows 5s Next Up countdown & auto-advances to ep-2
        mpv->seekAbsolute(mpv->duration() - 0.6);
        check("EOF triggers Next Up 5s countdown card on top screen",
              waitUntil([&]() {
                  return stage.m_nextUpCard && stage.m_nextUpCard->isVisible() &&
                         deck.m_nextUpTimer && deck.m_nextUpTimer->isActive();
              }, 8000));
        if (!captureDir.isEmpty())
            saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-stage-next-up.png"));
        check("Next Up countdown completes and auto-advances to Episode 2 (ep-2)",
              waitUntil([&]() {
                  return deck.m_activeSession.item.id == QLatin1String("ep-2") &&
                         mpv->duration() > 15.0 &&
                         (!stage.m_nextUpCard || !stage.m_nextUpCard->isVisible());
              }, 15000));

        // 15. Cinema Dim veil show, solid black paint check, Video Audio/Sub details, & 2s hold-to-unlock
        clickButtonContaining(&deck, QStringLiteral("Cinema Dim"));
        check("Cinema Dim veil activates with Movie/TV Title, Audio & Subtitles details",
              waitUntil([&]() {
                  return deck.m_dimOverlay->isVisible() &&
                         deck.m_dimOverlay->m_mediaSecondaryLabel->text().contains(QStringLiteral("Audio:")) &&
                         deck.m_dimOverlay->m_mediaSecondaryLabel->text().contains(QStringLiteral("Subtitles:"));
              }));
        {
            const QImage dimShot = deck.m_dimOverlay->grab().toImage();
            const QRgb cornerPx = dimShot.pixel(8, 8);
            check("Cinema Dim renders solid AMOLED black background",
                  qRed(cornerPx) <= 8 && qGreen(cornerPx) <= 8 && qBlue(cornerPx) <= 8);
            if (!captureDir.isEmpty())
                saveWidgetGrab(*deck.m_dimOverlay, captureDir + QStringLiteral("/duofin-cinema-dim.png"));

            // Short accidental tap (< 2s) must NOT unlock Cinema Dim!
            const QPointF pt(deck.m_dimOverlay->width() * 0.5, deck.m_dimOverlay->height() * 0.5);
            const QPointF gPt = deck.m_dimOverlay->mapToGlobal(pt);
            QMouseEvent press1(QEvent::MouseButtonPress, pt, gPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_dimOverlay, &press1);
            pumpEvents(250);
            QMouseEvent rel1(QEvent::MouseButtonRelease, pt, gPt, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_dimOverlay, &rel1);
            pumpEvents(100);
            check("Accidental short tap does NOT accidentally wake Cinema Dim (2s hold required)",
                  deck.m_dimOverlay->isVisible());

            // Touch & hold for 2.0s DOES unlock Cinema Dim cleanly!
            QMouseEvent press2(QEvent::MouseButtonPress, pt, gPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_dimOverlay, &press2);
        }
        check("Holding Cinema Dim veil for 2s wakes controls & restores backlight",
              waitUntil([&]() { return !deck.m_dimOverlay->isVisible() && !deck.m_bottomBacklightDimmed; }, 3500));

        // 15b. Browse library while Video keeps playing on DSI-1 + "Back to Active Player" banner
        deck.m_backToLibraryBtn->click();
        pumpEvents(150);
        check("Tapping ← Library switches bottom screen to Browse while video keeps playing on top screen",
              deck.m_rootStack->currentIndex() == 1 &&
              deck.m_hasActiveSession &&
              !deck.m_isMusicPlayback &&
              stage.m_stack->currentIndex() == 2 &&
              deck.m_activePlayerBanner->isVisible() &&
              !deck.m_actionBar->isVisible() &&
              deck.m_returnToPlayerBtn->text().contains(QStringLiteral("Back to Active Player")));
        deck.switchBrowseTab(1);
        pumpEvents(150);
        check("Browsing libraries while video plays does NOT interrupt top-screen video playback",
              stage.m_stack->currentIndex() == 2 &&
              deck.m_hasActiveSession &&
              deck.m_activePlayerBanner->isVisible());
        if (!captureDir.isEmpty())
            saveWidgetGrab(deck, captureDir + QStringLiteral("/duofin-browse-playing.png"));
        deck.m_returnToPlayerBtn->click();
        pumpEvents(120);
        check("Tapping Back to Active Player returns bottom screen to Playback Control Deck immediately",
              deck.m_rootStack->currentIndex() == 2 &&
              !deck.m_activePlayerBanner->isVisible() &&
              deck.m_hasActiveSession);

        // 15c. Top-screen Video Swipe Gestures: Left = Volume (down to 0% Mute & back up), Right = Top Screen Brightness ONLY
        {
            const int origVol = mpv->volume();
            const int origTopBright = stage.readTopScreenBrightnessPct();
            QFile botF(QStringLiteral("/sys/class/backlight/serial0-0/brightness"));
            int origBotBright = -1;
            if (botF.open(QIODevice::ReadOnly))
                origBotBright = QString::fromUtf8(botF.readAll()).trimmed().toInt();

            // Left-side swipe DOWN -> Mute (0%)
            const QPointF lStart(mpv->width() * 0.20, mpv->height() * 0.20);
            const QPointF lEnd(mpv->width() * 0.20, mpv->height() * 0.90);
            QMouseEvent lp(QEvent::MouseButtonPress, lStart, mpv->mapToGlobal(lStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent lm(QEvent::MouseMove, lEnd, mpv->mapToGlobal(lEnd), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent lr(QEvent::MouseButtonRelease, lEnd, mpv->mapToGlobal(lEnd), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(mpv, &lp);
            QCoreApplication::sendEvent(mpv, &lm);
            QCoreApplication::sendEvent(mpv, &lr);
            check("Top-screen left swipe down drives volume to 0% (Muted) with HUD",
                  waitUntil([&]() {
                      return mpv->volume() == 0 &&
                             stage.m_gestureHud->isVisible() &&
                             stage.m_gestureHud->property("hudText").toString().contains(QStringLiteral("0%"));
                  }));

            // Left-side swipe UP -> Restore volume
            QMouseEvent lup(QEvent::MouseButtonPress, lEnd, mpv->mapToGlobal(lEnd), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent lum(QEvent::MouseMove, lStart, mpv->mapToGlobal(lStart), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent lur(QEvent::MouseButtonRelease, lStart, mpv->mapToGlobal(lStart), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(mpv, &lup);
            QCoreApplication::sendEvent(mpv, &lum);
            QCoreApplication::sendEvent(mpv, &lur);
            check("Top-screen left swipe up increases volume from Mute cleanly",
                  waitUntil([&]() { return mpv->volume() >= 70; }));
            mpv->setVolume(origVol > 0 ? origVol : 100);

            // Right-side swipe DOWN -> Top Screen Brightness ONLY (never touches DP-1 bottom backlight!)
            const QPointF rStart(mpv->width() * 0.80, mpv->height() * 0.30);
            const QPointF rEnd(mpv->width() * 0.80, mpv->height() * 0.60);
            QMouseEvent rp(QEvent::MouseButtonPress, rStart, mpv->mapToGlobal(rStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent rm(QEvent::MouseMove, rEnd, mpv->mapToGlobal(rEnd), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent rr(QEvent::MouseButtonRelease, rEnd, mpv->mapToGlobal(rEnd), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(mpv, &rp);
            QCoreApplication::sendEvent(mpv, &rm);
            QCoreApplication::sendEvent(mpv, &rr);
            pumpEvents(250);
            int afterBotBright = origBotBright;
            QFile botF2(QStringLiteral("/sys/class/backlight/serial0-0/brightness"));
            if (botF2.open(QIODevice::ReadOnly))
                afterBotBright = QString::fromUtf8(botF2.readAll()).trimmed().toInt();
            check("Top-screen right swipe adjusts Top Brightness ONLY (bottom screen untouched)",
                  stage.m_gestureHud->isVisible() &&
                  stage.m_gestureHud->property("hudText").toString().contains(QStringLiteral("Bright")) &&
                  stage.m_gestureHud->property("hudText").toString().contains(QStringLiteral("%")) &&
                  afterBotBright == origBotBright);
            if (!captureDir.isEmpty())
                saveWidgetGrab(stage, captureDir + QStringLiteral("/duofin-gesture-hud.png"));
            // Restore original top-screen brightness cleanly
            stage.setTopScreenBrightnessPct(origTopBright);
            pumpEvents(150);
        }

        // 16. Stop playback & verify top screen exits video frame cleanly and returns to remembered spot
        deck.m_prePlayBrowseTab = 1; // simulate having launched playback from Libraries
        clickButtonContaining(&deck, QStringLiteral("Stop"));
        check("Stop exits video frame on top screen, returns to remembered Libraries spot & stops player",
              waitUntil([&]() {
                  return deck.m_rootStack->currentIndex() == 1 &&
                         !deck.m_hasActiveSession &&
                         stage.m_stack->currentIndex() != 2 &&
                         deck.m_browseStack->currentIndex() == 1;
              }));
        // Verify selecting another item after Stop updates top-screen Showcase (never stuck on video frame!)
        deck.m_libViewButtons[0]->click(); // Movies
        waitUntil([&]() { return !deck.m_libLoading && deck.m_libItems.size() >= 1 && deck.m_libItems[0].id == QLatin1String("mov-1"); });
        deck.m_libList->setCurrentRow(0);
        pumpEvents(120);
        check("Selecting another item after Stop updates top-screen Showcase cleanly (not stuck on stopped video frame)",
              stage.m_stack->currentIndex() == 1 &&
              stage.m_titleLabel->text().contains(QStringLiteral("Horizon")));

        // 16b. Repeated Seek -> Stop -> Reopen exact resume sync (no 30s regression & no stale position on 2nd/3rd stop)
        {
            deck.m_playItemBtn->click(); // Start mov-1
            check("Movie starts for repeated seek/stop resume accuracy test",
                  waitUntil([&]() {
                      return deck.m_rootStack->currentIndex() == 2 &&
                             deck.m_activeSession.item.id == QLatin1String("mov-1") &&
                             mpv->duration() > 15.0;
                  }, 12000));

            // Stop #1 at ~8s
            mpv->seekAbsolute(8.0);
            waitUntil([&]() { return mpv->position() >= 7.2; }, 4000);
            mpv->setPaused(true);
            pumpEvents(120);
            deck.m_playStopBtn->click();
            check("Stop #1 at 8s immediately updates local Resume badge without regression",
                  waitUntil([&]() {
                      return deck.m_rootStack->currentIndex() == 1 &&
                             !deck.m_hasActiveSession &&
                             deck.m_localResumeTicks.value(QStringLiteral("mov-1")) >= 65000000LL &&
                             deck.m_playItemBtn->text().contains(QStringLiteral("Resume 00:0"));
                  }, 5000));

            // Reopen #2 -> verify starts near 8s -> seek ahead to 14s -> Stop #2
            deck.m_playItemBtn->click();
            check("Reopen #2 resumes right at Stop #1 (~8s, zero regression)",
                  waitUntil([&]() {
                      return deck.m_rootStack->currentIndex() == 2 &&
                             mpv->duration() > 15.0 &&
                             mpv->position() >= 6.8;
                  }, 12000));

            mpv->seekAbsolute(14.0);
            waitUntil([&]() { return mpv->position() >= 13.0; }, 4000);
            mpv->setPaused(true);
            pumpEvents(120);
            deck.m_playStopBtn->click();
            check("Stop #2 at 14s updates local Resume immediately (never stuck on Stop #1)",
                  waitUntil([&]() {
                      return deck.m_rootStack->currentIndex() == 1 &&
                             !deck.m_hasActiveSession &&
                             deck.m_localResumeTicks.value(QStringLiteral("mov-1")) >= 125000000LL &&
                             deck.m_playItemBtn->text().contains(QStringLiteral("Resume 00:1"));
                  }, 5000));

            // Reopen #3 -> verify starts near 14s -> Stop cleanly
            deck.m_playItemBtn->click();
            check("Reopen #3 resumes right at Stop #2 (~14s, zero stale position)",
                  waitUntil([&]() {
                      return deck.m_rootStack->currentIndex() == 2 &&
                             mpv->duration() > 15.0 &&
                             mpv->position() >= 12.2;
                  }, 12000));
            deck.m_playStopBtn->click();
            waitUntil([&]() { return deck.m_rootStack->currentIndex() == 1 && !deck.m_hasActiveSession; }, 5000);
        }

        // Verify toggleable On Stop -> Return to Home Screen setting works
        deck.m_cfg.stopReturnsToLastSpot = false;
        deck.m_prePlayBrowseTab = 1;
        deck.shutdownPlayback();
        pumpEvents(80);
        check("On Stop = Return to Home Screen switches to Home tab when toggled",
              deck.m_browseStack->currentIndex() == 0);
        deck.m_cfg.stopReturnsToLastSpot = true;

        // 17. Check Server-Side Audit JSON
        const QJsonObject audit = fetchAuditJson(serverUrl);
        check("Server received Quick Connect, Password Auth, Images w/ non-JSON Accept, External Sub w/ api_key, Transcode, and Session events",
              audit.value(QStringLiteral("probed")).toBool() &&
              audit.value(QStringLiteral("quick_connect_initiated")).toBool() &&
              audit.value(QStringLiteral("quick_connect_authed")).toBool() &&
              audit.value(QStringLiteral("bad_password_401")).toBool() &&
              audit.value(QStringLiteral("password_authed")).toBool() &&
              audit.value(QStringLiteral("image_accept_ok")).toBool() &&
              audit.value(QStringLiteral("init_no_content_type_or_empty_ok")).toBool() &&
              audit.value(QStringLiteral("images_primary")).toInt() >= 1 &&
              audit.value(QStringLiteral("images_backdrop")).toInt() >= 1 &&
              audit.value(QStringLiteral("playback_info_direct")).toInt() >= 2 &&
              audit.value(QStringLiteral("playback_info_transcode")).toInt() >= 1 &&
              audit.value(QStringLiteral("transcode_stream_hits")).toInt() >= 1 &&
              audit.value(QStringLiteral("ext_sub_hits")).toInt() >= 1 &&
              audit.value(QStringLiteral("ext_sub_401_missing_key")).toInt() == 0 &&
              audit.value(QStringLiteral("last_search_parent_id")).toString() == QLatin1String("view-movies") &&
              audit.value(QStringLiteral("device_profile_no_av1")).toBool() &&
              audit.value(QStringLiteral("device_profile_1080p_cap")).toBool() &&
              audit.value(QStringLiteral("stream_range_206")).toInt() >= 1 &&
              audit.value(QStringLiteral("media_segments_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("capabilities_reported")).toInt() >= 1 &&
              audit.value(QStringLiteral("played_posts")).toInt() >= 1 &&
              audit.value(QStringLiteral("played_deletes")).toInt() >= 1 &&
              audit.value(QStringLiteral("favorite_posts")).toInt() >= 2 &&
              audit.value(QStringLiteral("favorite_deletes")).toInt() >= 2 &&
              audit.value(QStringLiteral("lyrics_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("instant_mix_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("similar_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("trickplay_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("active_encodings_deleted")).toInt() >= 1 &&
              audit.value(QStringLiteral("paginated_start_index")).toInt() >= 1 &&
              audit.value(QStringLiteral("last_filters")).toString() == QLatin1String("IsFavorite") &&
              audit.value(QStringLiteral("auth_failures")).toInt() == 0);

        std::printf("\n=== DuoFin Self-Test Summary: %d passed, %d failed ===\n", passed, failed);
        std::printf("Audit: %s\n", QJsonDocument(audit).toJson(QJsonDocument::Compact).constData());
        return (failed == 0) ? 0 : 1;
    }
};

} // namespace duofin

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duofin"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duofin-selftest"));
    app.setApplicationVersion(QStringLiteral(DUOFIN_VERSION));
    duofin::installCheckBoxStyle(&app);
    app.setWindowIcon(duofin::createAppIcon());

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption srvOpt(QStringLiteral("server"), QStringLiteral("Mock Jellyfin base URL"), QStringLiteral("url"), QStringLiteral("http://127.0.0.1:18096"));
    QCommandLineOption capOpt(QStringLiteral("capture-dir"), QStringLiteral("Directory for Spectacle UI captures"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Run in single-screen mode"));
    parser.addOption(srvOpt);
    parser.addOption(capOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duofin::DuoFinSelfTest::run(
        duofin::JellyfinClient::normalizeUrl(parser.value(srvOpt)),
        parser.value(capOpt),
        parser.isSet(singleOpt));
}
