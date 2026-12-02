#include "abs_client.h"
#include "abs_config.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duobooks_app.h"

#include <QApplication>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTabWidget>
#include <QThread>
#include <QUrl>

#include <clocale>
#include <cmath>
#include <cstdio>
#include <functional>

namespace duobooks {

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
    for (QPushButton *b : root->findChildren<QPushButton *>()) {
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
    const QPointF gPt = slider->mapToGlobal(pt);
    QMouseEvent press(QEvent::MouseButtonPress, pt, gPt, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, pt, gPt, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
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

void captureSpectacle(const QString &outFile) {
    if (outFile.isEmpty())
        return;
    QProcess proc;
    proc.start(QStringLiteral("spectacle"),
               {QStringLiteral("-b"), QStringLiteral("-n"), QStringLiteral("-f"), QStringLiteral("-o"), outFile});
    proc.waitForFinished(15000);
}

} // namespace

class DuoBooksSelfTest {
public:
    static int run(const QString &serverUrl, const QString &captureDir, bool forceSingleScreen) {
        const AbsConfig cfg = AbsConfigStore::load();
        AbsClient client;
        client.setConfig(cfg);

        LibraryWindow libWin(&client);
        PlayerWindow playerWin(&client, &libWin);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duobooks"),
            QStringLiteral("DuoBooks Library"),
            QStringLiteral("DuoBooks Player"),
            true,
            false);

        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &playerWin, &PlayerWindow::onScreensChanged);
        QObject::connect(&libWin, &LibraryWindow::playRequested,
                         &playerWin, &PlayerWindow::startBookPlayback);
        QObject::connect(&libWin, &LibraryWindow::selectedBookChanged,
                         &playerWin, &PlayerWindow::onSelectedBookChanged);
        QObject::connect(&playerWin, &PlayerWindow::bookProgressUpdated,
                         &libWin, &LibraryWindow::onBookProgressUpdated);

        router.attach(&libWin, &playerWin, forceSingleScreen);
        router.applyPlacement();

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

        const auto assign = duoshared::DuoScreenRouter::detectScreens();
        check(forceSingleScreen ? "Single-screen mode active" : "Dual-screen hardware detected (DSI-1 + DP-1)",
              forceSingleScreen || assign.dualScreen);
        check("Default Midnight Slate theme active (no AMOLED)",
              duoshared::parseThemeMode(libWin.m_cfg.themeMode) == duoshared::ThemeMode::Midnight &&
              duoshared::parseThemeMode(QStringLiteral("amoled")) == duoshared::ThemeMode::Midnight);

        // 1. Ping server & URL normalization
        const QUrl parsed(serverUrl);
        libWin.m_serverEdit->setText(parsed.host() + QLatin1Char(':') + QString::number(parsed.port(18097)) + QLatin1Char('/'));
        check("Check Server pings Audiobookshelf and normalizes URL",
              clickButtonContaining(&libWin, QStringLiteral("Check Server")) &&
              waitUntil([&]() {
                  return libWin.m_serverEdit->text() == serverUrl &&
                         libWin.m_serverStatusLabel->text().contains(QStringLiteral("Ready:"));
              }));

        // 2. Bad login rejection
        libWin.m_userEdit->setText(QStringLiteral("reader"));
        libWin.m_passEdit->setText(QStringLiteral("badpass"));
        check("Invalid password returns visible 401 error",
              clickButtonContaining(&libWin, QStringLiteral("Sign In")) &&
              waitUntil([&]() {
                  return libWin.m_loginErrorLabel->isVisible() &&
                         libWin.m_loginErrorLabel->text().contains(QStringLiteral("401"));
              }));

        // 3. Valid login + config 0600 persistence
        libWin.m_passEdit->setText(QStringLiteral("abs-pass"));
        check("Valid login loads Continue & Libraries on top screen",
              clickButtonContaining(&libWin, QStringLiteral("Sign In")) &&
              waitUntil([&]() {
                  return libWin.m_rootStack->currentIndex() == 1 &&
                         libWin.m_libraries.size() == 2 &&
                         libWin.m_continueItems.size() >= 1 &&
                         libWin.m_libItems.size() >= 2;
              }));

        const QFileInfo cfgInfo(AbsConfigStore::configPath());
        const auto perms = cfgInfo.permissions();
        check("Config persisted with 0600 permissions",
              cfgInfo.exists() &&
              (perms & QFileDevice::ReadOwner) &&
              (perms & QFileDevice::WriteOwner) &&
              !(perms & QFileDevice::ReadGroup) &&
              !(perms & QFileDevice::ReadOther));

        // 4. Detail view, cover load, & bottom idle companion sync
        libWin.m_continueList->setCurrentRow(0);
        check("Book detail & bottom companion card show Resume 00:04, Restart, and Cover",
              waitUntil([&]() {
                  return libWin.m_detailCoverLabel->pixmap().width() > 0 &&
                         libWin.m_listenBtn->text().contains(QStringLiteral("Resume 00:04")) &&
                         libWin.m_restartBtn->isVisible() &&
                         playerWin.m_idleListenBtn->text().contains(QStringLiteral("Resume 00:04"));
              }));

        // 5. Search
        libWin.switchLeftTab(3);
        libWin.m_searchEdit->setText(QStringLiteral("Silent Night"));
        check("Search finds second book",
              clickButtonContaining(libWin.m_leftStack->widget(3), QStringLiteral("Search")) &&
              waitUntil([&]() {
                  return libWin.m_searchItems.size() == 1 &&
                         libWin.m_searchItems[0].id == QLatin1String("book-2");
              }));
        libWin.switchLeftTab(0);
        libWin.m_continueList->setCurrentRow(0);

        // 6. Start multi-track streaming playback from Resume (00:04)
        playerWin.m_idleListenBtn->click();
        auto *audio = playerWin.m_audio;
        check("Audiobookshelf play session starts multi-track playback (3 chapters, saved bookmark)",
              waitUntil([&]() {
                  return playerWin.m_stack->currentIndex() == 1 &&
                         playerWin.m_chaptersList->count() == 3 &&
                         playerWin.m_bookmarksList->count() >= 1 &&
                         audio->duration() > 8.0 &&
                         playerWin.m_currentGlobalPos >= 3.2;
              }, 15000));

        if (!captureDir.isEmpty()) {
            pumpEvents(350);
            captureSpectacle(captureDir + QStringLiteral("/duobooks-dual.png"));
        }

        // 7. Pause/Resume, +15s / TouchSlider seek crossing Track 0 -> Track 1 (>= 10s!)
        playerWin.m_playPauseBtn->click();
        check("Pause toggles audio pause state",
              waitUntil([&]() { return audio->isPaused() && playerWin.m_playPauseBtn->text().contains(QStringLiteral("Play")); }));
        playerWin.m_playPauseBtn->click();
        check("Resume unpauses playback",
              waitUntil([&]() { return !audio->isPaused() && playerWin.m_playPauseBtn->text().contains(QStringLiteral("Pause")); }));

        // Jump via TouchSlider to ~75% (~15s -> Track 1, Chapter 3: Arrival!)
        tapSliderRatio(playerWin.m_seekSlider, 0.75);
        check("TouchSlider seek across track boundary advances to Track 1 & Chapter 3",
              waitUntil([&]() {
                  return playerWin.m_currentTrackIdx == 1 &&
                         playerWin.m_currentGlobalPos >= 12.5 &&
                         playerWin.m_playChapterLabel->text().contains(QStringLiteral("Arrival"));
              }, 8000));

        // Prev chapter twice (Chapter 3 -> Chapter 2 @ 6s -> Track 0!)
        playerWin.m_prevChBtn->click();
        check("Previous Chapter seeks back across track boundary into Chapter 2 / Track 0",
              waitUntil([&]() {
                  return playerWin.m_currentTrackIdx == 0 &&
                         playerWin.m_playChapterLabel->text().contains(QStringLiteral("Journey"));
              }, 8000));

        // 8. Bookmarks & Speed tab
        auto *tabs = playerWin.findChild<QTabWidget *>();
        if (tabs)
            tabs->setCurrentIndex(1);
        playerWin.m_bmNoteEdit->setText(QStringLiteral("Great Quote"));
        playerWin.m_addBmBtn->click();
        check("Create bookmark posts to server and adds to list",
              waitUntil([&]() { return playerWin.m_bookmarksList->count() == 2; }));

        if (auto *bmRow = playerWin.m_bookmarksList->item(1)) {
            playerWin.m_bookmarksList->setCurrentItem(bmRow);
            playerWin.m_delBmBtn->click();
            check("Delete bookmark removes from server and list",
                  waitUntil([&]() { return playerWin.m_bookmarksList->count() == 1; }));
        }

        playerWin.m_speedBtns[3].second->click(); // 1.5x
        check("Speed 1.5x updates DuoMpvAudio & button highlight",
              waitUntil([&]() {
                  return std::abs(audio->speed() - 1.5) < 0.05 &&
                         playerWin.m_speedBtns[3].second->isChecked();
              }));
        playerWin.m_speedBtns[1].second->click(); // 1.0x

        // 9. Controls & Sleep tab (Volume TouchSlider, Mute/Unmute, Sleep Timer, AMOLED toggle)
        if (tabs)
            tabs->setCurrentIndex(2);
        pumpEvents(150);

        tapSliderRatio(playerWin.m_volSlider, 0.50);
        check("Volume TouchSlider sets ~50%",
              waitUntil([&]() { return playerWin.m_volSlider->value() >= 35 && playerWin.m_volSlider->value() <= 65; }));
        playerWin.m_muteBtn->click();
        check("Mute mutes audio",
              waitUntil([&]() { return playerWin.m_muteBtn->isChecked() && playerWin.m_volSlider->value() == 0; }));
        playerWin.m_muteBtn->click();
        check("Unmute restores volume",
              waitUntil([&]() { return !playerWin.m_muteBtn->isChecked() && playerWin.m_volSlider->value() >= 35; }));

        playerWin.m_sleepBtns[1].second->click(); // 15m
        check("Sleep Timer 15m arms countdown",
              playerWin.m_sleepStatusLabel->text().contains(QStringLiteral("Sleep in")));
        playerWin.m_sleepBtns[0].second->click(); // Off
        check("Sleep Timer Off clears timer",
              playerWin.m_sleepStatusLabel->text().contains(QStringLiteral("off"), Qt::CaseInsensitive));

        playerWin.m_playSoftDarkBtn->click();
        pumpEvents(100);
        check("Soft Dark / Midnight toggle synchronizes to Soft Dark across both windows",
              duoshared::parseThemeMode(libWin.m_cfg.themeMode) == duoshared::ThemeMode::SoftDark &&
              duoshared::parseThemeMode(playerWin.m_cfg.themeMode) == duoshared::ThemeMode::SoftDark);
        playerWin.m_playMidnightBtn->click();
        pumpEvents(100);
        check("Soft Dark / Midnight toggle synchronizes back to Midnight across both windows",
              duoshared::parseThemeMode(libWin.m_cfg.themeMode) == duoshared::ThemeMode::Midnight &&
              duoshared::parseThemeMode(playerWin.m_cfg.themeMode) == duoshared::ThemeMode::Midnight);

        // 10. Cinema Dim show (verify solid black pixels, 2s hold guard, wake & Stop)
        clickButtonContaining(&playerWin, QStringLiteral("Cinema Dim"));
        check("Cinema Dim activates", waitUntil([&]() { return playerWin.m_dimOverlay->isVisible(); }));
        {
            const QImage dimShot = playerWin.m_dimOverlay->grab().toImage();
            const QRgb cornerPx = dimShot.pixel(8, 8);
            check("Cinema Dim renders solid AMOLED black background",
                  qRed(cornerPx) <= 8 && qGreen(cornerPx) <= 8 && qBlue(cornerPx) <= 8);

            // Accidental quick tap must NOT wake 2s hold-to-unlock Cinema Dim
            const QPointF pt(playerWin.m_dimOverlay->width() * 0.5, playerWin.m_dimOverlay->height() * 0.5);
            QMouseEvent press(QEvent::MouseButtonPress, pt, playerWin.m_dimOverlay->mapToGlobal(pt),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent release(QEvent::MouseButtonRelease, pt, playerWin.m_dimOverlay->mapToGlobal(pt),
                                Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(playerWin.m_dimOverlay, &press);
            QCoreApplication::sendEvent(playerWin.m_dimOverlay, &release);
            pumpEvents(120);
            check("Cinema Dim ignores accidental quick tap in 2s hold mode", playerWin.m_dimOverlay->isVisible());

            // Escape wakes Cinema Dim cleanly
            QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
            QCoreApplication::sendEvent(playerWin.m_dimOverlay, &esc);
        }
        check("Cinema Dim wakes cleanly", waitUntil([&]() { return !playerWin.m_dimOverlay->isVisible(); }));

        // Jump to Track 1 end to verify final-track EOF finishes cleanly with Replay button
        tapSliderRatio(playerWin.m_seekSlider, 0.96);
        check("Final track EOF completes cleanly with Replay state",
              waitUntil([&]() {
                  return playerWin.m_sessionEnded &&
                         playerWin.m_playPauseBtn->text().contains(QStringLiteral("Replay"));
              }, 10000));

        clickButtonContaining(&playerWin, QStringLiteral("Stop"));
        check("Stop closes playback and returns to Companion Idle page",
              waitUntil([&]() { return playerWin.m_stack->currentIndex() == 0 && !playerWin.m_hasActiveSession; }));

        // 11. Offline Download + Offline Playback
        libWin.m_offlineBtn->click();
        check("Download Offline saves multi-track audiobook + metadata locally",
              waitUntil([&]() {
                  return libWin.m_selectedBook.isDownloadedOffline &&
                         !AbsConfigStore::loadOfflineBooks().isEmpty();
              }, 15000));

        libWin.switchLeftTab(2);
        libWin.m_offlineList->setCurrentRow(0);
        libWin.m_listenBtn->click();
        check("Downloaded offline book plays cleanly from local disk",
              waitUntil([&]() {
                  return playerWin.m_stack->currentIndex() == 1 &&
                         playerWin.m_session.isOffline &&
                         playerWin.m_playChapterLabel->text().contains(QStringLiteral("Offline")) &&
                         audio->duration() > 8.0;
              }, 12000));
        clickButtonContaining(&playerWin, QStringLiteral("Stop"));

        // 12. Settings About button & Sign Out cleanup check
        libWin.switchLeftTab(4);
        pumpEvents(150);
        check("Settings includes About DuoBooks button",
              findButtonContaining(&libWin, QStringLiteral("About DuoBooks")) != nullptr);
        check("Sign Out resets Library state cleanly",
              clickButtonContaining(&libWin, QStringLiteral("Sign Out")) &&
              waitUntil([&]() {
                  return libWin.m_rootStack->currentIndex() == 0 &&
                         libWin.m_libraries.isEmpty() &&
                         !libWin.m_hasSelectedBook;
              }));

        const QJsonObject audit = fetchAuditJson(serverUrl);
        check("Server recorded ping, auth, search, covers, play session, both tracks, ranges, bookmarks, and close",
              audit.value(QStringLiteral("pinged")).toBool() &&
              audit.value(QStringLiteral("bad_login_401")).toBool() &&
              audit.value(QStringLiteral("logged_in")).toBool() &&
              audit.value(QStringLiteral("libraries_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("in_progress_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("covers_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("play_sessions")).toInt() >= 1 &&
              !audit.value(QStringLiteral("device_id_seen")).toString().isEmpty() &&
              audit.value(QStringLiteral("track0_hits")).toInt() >= 1 &&
              audit.value(QStringLiteral("track1_hits")).toInt() >= 1 &&
              audit.value(QStringLiteral("range_206_hits")).toInt() >= 1 &&
              audit.value(QStringLiteral("bookmarks_created")).toArray().size() >= 1 &&
              audit.value(QStringLiteral("bookmarks_deleted")).toArray().size() >= 1 &&
              audit.value(QStringLiteral("close_events")).toArray().size() >= 1 &&
              audit.value(QStringLiteral("auth_failures")).toInt() == 0);

        std::printf("\n=== DuoBooks Self-Test Summary: %d passed, %d failed ===\n", passed, failed);
        std::printf("Audit: %s\n", QJsonDocument(audit).toJson(QJsonDocument::Compact).constData());
        return (failed == 0) ? 0 : 1;
    }
};

} // namespace duobooks

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duobooks"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duobooks-selftest"));
    app.setApplicationVersion(QStringLiteral(DUOBOOKS_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoBooks);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoBooks));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption srvOpt(QStringLiteral("server"), QStringLiteral("Mock ABS URL"), QStringLiteral("url"), QStringLiteral("http://127.0.0.1:18097"));
    QCommandLineOption capOpt(QStringLiteral("capture-dir"), QStringLiteral("Capture directory"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Single-screen mode"));
    parser.addOption(srvOpt);
    parser.addOption(capOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duobooks::DuoBooksSelfTest::run(
        duobooks::AbsClient::normalizeUrl(parser.value(srvOpt)),
        parser.value(capOpt),
        parser.isSet(singleOpt));
}
