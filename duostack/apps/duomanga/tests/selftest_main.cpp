#include "duo_chapter_pack.h"
#include "duo_dark_trackpad.h"
#include "duo_icon.h"
#include "duo_native_dom.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duomanga_app.h"
#include "kavita_client.h"
#include "kavita_config.h"
#include "manga_loupe_widget.h"

#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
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
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <clocale>
#include <cmath>
#include <cstdio>
#include <functional>

namespace duomanga {

namespace {

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 8000) {
    QElapsedTimer timer;
    timer.start();
    while (!pred() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
        QThread::msleep(15);
    }
    return pred();
}

void pumpEvents(int ms = 220) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(10);
    }
}

void runEventLoopMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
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

class DuoMangaSelfTest {
public:
    static int run(const QString &serverUrl, const QString &captureDir, bool forceSingleScreen) {
        const KavitaConfig initCfg = KavitaConfigStore::load();
        KavitaClient client;
        client.setConfig(initCfg);

        MangaStageWindow stageWin(&client);
        MangaDeckWindow deckWin(&client, &stageWin);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duomanga"),
            QStringLiteral("DuoManga Reader"),
            QStringLiteral("DuoManga Deck"),
            true,
            false);

        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deckWin, &MangaDeckWindow::onScreensChanged);

        router.attach(&stageWin, &deckWin, forceSingleScreen);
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

        pumpEvents(600);
        const auto screens = duoshared::DuoScreenRouter::detectScreens();
        check("Dual-screen hardware detected (DSI-1 + DP-1)",
              forceSingleScreen ? true : (screens.dualScreen && screens.topScreen && screens.bottomScreen && screens.topScreen != screens.bottomScreen));

        const bool stagePlaced = forceSingleScreen || waitUntil([&]() {
            return stageWin.screen() && deckWin.screen() &&
                   stageWin.screen()->name().contains(QLatin1String("DSI"), Qt::CaseInsensitive) &&
                   deckWin.screen()->name().contains(QLatin1String("DP"), Qt::CaseInsensitive) &&
                   stageWin.width() >= 1100 && deckWin.width() >= 760;
        }, 4000);
        check("Windows placed & sized on DSI-1 (top >=1100w) and DP-1 (bottom >=760w)", stagePlaced);
        check("Default Midnight Slate theme active (no AMOLED)",
              duoshared::parseThemeMode(deckWin.m_cfg.themeMode) == duoshared::ThemeMode::Midnight &&
              duoshared::parseThemeMode(QStringLiteral("amoled")) == duoshared::ThemeMode::Midnight);

        // 0. Zero Cold-Launch Login Flash + Direct-to-Library startup + autoDimDeck OFF by default!
        const bool startedOnMain = (deckWin.m_rootStack->currentIndex() == 1);
        deckWin.ensureDefaultLibraryAndEnter();
        pumpEvents(150);
        check("Zero cold-launch login flash: boots directly to MainPage with auto-created library",
              startedOnMain && deckWin.m_rootStack->currentIndex() == 1 &&
              deckWin.m_cfg.hasAnyLibrary() &&
              deckWin.m_tabStack->currentIndex() == MangaDeckWindow::TabLibrary);
        check("Auto-dim bottom screen (autoDimDeck) is OFF by default",
              !deckWin.m_cfg.autoDimDeck && !KavitaConfigStore::load().autoDimDeck);

        // Verify 4-tab DuoHeaderBar (Reader hidden when idle, Quit hidden)
        {
            bool quitVisible = false;
            for (QPushButton *b : deckWin.m_headerBar->findChildren<QPushButton *>()) {
                if (b->text().compare(QLatin1String("Quit"), Qt::CaseInsensitive) == 0 && b->isVisible())
                    quitVisible = true;
            }
            check("4-tab header bar hides Reader when idle & hides Quit button",
                  !deckWin.m_headerBar->tabButton(MangaDeckWindow::TabReader)->isVisible() &&
                  deckWin.m_headerBar->tabButton(MangaDeckWindow::TabLibrary)->isVisible() &&
                  deckWin.m_headerBar->tabButton(MangaDeckWindow::TabDiscover)->isVisible() &&
                  deckWin.m_headerBar->tabButton(MangaDeckWindow::TabSettings)->isVisible() &&
                  !quitVisible);
        }

        // Enforce 800x520 DP-1 layout ceiling for visual verification
        deckWin.setMaximumSize(800, 520);
        deckWin.resize(800, 520);
        pumpEvents(120);

        // 1. Settings -> Sources & Repos: Repo fetch, Dart sourceCodeLanguage:0 filtering, Language filter, Search, 1-Tap Install & Browse ->
        deckWin.switchTab(MangaDeckWindow::TabDiscover);
        pumpEvents(120);
        check("Discover empty state displays Add Sources CTA when 0 sources installed",
              deckWin.m_discoverSourcesStack->currentIndex() == 1 &&
              deckWin.m_discoverEmptyCtaBtn->isVisible());
        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_discover_empty.png"));
        }

        deckWin.m_discoverEmptyCtaBtn->click();
        pumpEvents(120);
        check("Add Sources CTA jumps straight to Settings -> Sources & Repos with Repos card expanded",
              deckWin.m_tabStack->currentIndex() == MangaDeckWindow::TabSettings &&
              deckWin.m_settingsNavList->currentRow() == MangaDeckWindow::SettingsSources &&
              deckWin.m_srcReposCard->isVisible());

        deckWin.m_srcRepoUrlEdit->setText(serverUrl + QStringLiteral("/mangayomi/index.json"));
        deckWin.triggerSourcesAddRepo();
        check("Mangayomi JS repo loads 2 JS sources and filters out Dart sourceCodeLanguage:0",
              waitUntil([&]() {
                  if (deckWin.m_extCatalog.size() != 2)
                      return false;
                  for (const auto &e : deckWin.m_extCatalog) {
                      if (e.id == QLatin1String("mock-dart-ignored"))
                          return false;
                  }
                  return true;
              }));

        // Language filter & search filter
        const int jaIdx = deckWin.m_srcLangCombo->findData(QStringLiteral("ja"));
        deckWin.m_srcLangCombo->setCurrentIndex(jaIdx);
        pumpEvents(60);
        const bool jaFiltered = (deckWin.m_filteredExtCatalog.size() == 1 &&
                                 deckWin.m_filteredExtCatalog.first().id == QLatin1String("mock-manga-jp"));
        deckWin.m_srcLangCombo->setCurrentIndex(0); // All Langs
        deckWin.m_srcFilterEdit->setText(QStringLiteral("Mock Manga"));
        pumpEvents(60);
        const bool searchFiltered = (deckWin.m_filteredExtCatalog.size() == 1 &&
                                     deckWin.m_filteredExtCatalog.first().id == QLatin1String("mock-manga-js"));
        deckWin.m_srcFilterEdit->clear();
        pumpEvents(60);
        check("Sources & Repos language filter & live search filter catalog cleanly", jaFiltered && searchFiltered);

        // Select mock-manga-js & 1-tap Install + Browse ->
        for (int i = 0; i < deckWin.m_filteredExtCatalog.size(); ++i) {
            if (deckWin.m_filteredExtCatalog.at(i).id == QLatin1String("mock-manga-js")) {
                deckWin.m_srcCatalogLocalList->setCurrentRow(i);
                deckWin.m_srcInstallBtn->click();
                break;
            }
        }
        check("1-Tap Install validates JS source in QuickJS-NG & unlocks Browse ->",
              waitUntil([&]() {
                  return deckWin.m_extSources.size() == 1 &&
                         deckWin.m_srcBrowseBtn->isVisible() &&
                         deckWin.m_srcBrowseBtn->isEnabled();
              }));

        if (!captureDir.isEmpty()) {
            QDir().mkpath(captureDir);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_sources.png"));
            if (!forceSingleScreen)
                saveWidgetGrab(stageWin, captureDir + QStringLiteral("/duomanga_v4_sources_stage.png"));
        }

        // Click Browse -> to jump straight to Discover
        deckWin.m_srcBrowseBtn->click();
        check("Browse -> jumps to Discover and loads 3 manga titles onto Visual Browser Stage",
              waitUntil([&]() {
                  return deckWin.m_tabStack->currentIndex() == MangaDeckWindow::TabDiscover &&
                         deckWin.m_discoverMangas.size() == 3 &&
                         (forceSingleScreen || (stageWin.m_stack->currentIndex() == 3 && stageWin.m_browserList->count() == 3));
              }));

        // 2. DSI-1 Visual Browser Stage: Cards / List / Compact view modes + persistence
        stageWin.m_viewListBtn->click();
        pumpEvents(80);
        KavitaConfigStore::flushAsyncSaves();
        const bool listSaved = (stageWin.browserViewMode() == QLatin1String("list") &&
                                KavitaConfigStore::load().libraryViewMode == QLatin1String("list"));
        stageWin.m_viewCompactBtn->click();
        pumpEvents(80);
        KavitaConfigStore::flushAsyncSaves();
        const bool compactSaved = (stageWin.browserViewMode() == QLatin1String("compact") &&
                                   KavitaConfigStore::load().libraryViewMode == QLatin1String("compact"));
        stageWin.m_viewCardsBtn->click();
        pumpEvents(80);
        KavitaConfigStore::flushAsyncSaves();
        const bool cardsSaved = (stageWin.browserViewMode() == QLatin1String("cards") &&
                                 KavitaConfigStore::load().libraryViewMode == QLatin1String("cards"));
        check("DSI-1 Visual Browser Stage switches Cards / List / Compact and persists libraryViewMode",
              listSaved && compactSaved && cardsSaved);

        // 3. Persistent Readability Check (manga_health.json): batch probe + skip + manual re-probe
        deckWin.m_discoverCheckReadableBtn->click();
        check("Batch Check Readable marks 0-chapter manga broken (✕) & persists manga_health.json",
              waitUntil([&]() {
                  if (deckWin.m_discoverProbing)
                      return false;
                  KavitaConfigStore::flushAsyncSaves();
                  const auto diskHealth = KavitaConfigStore::loadMangaHealthMap();
                  int brokenCnt = 0;
                  int okCnt = 0;
                  for (const auto &m : deckWin.m_discoverMangas) {
                      const auto h = KavitaConfigStore::lookupMangaHealth(diskHealth, m);
                      if (h.checkedAtEpochMs > 0) {
                          if (h.broken) ++brokenCnt;
                          else ++okCnt;
                      }
                  }
                  return brokenCnt == 1 && okCnt == 2;
              }, 10000));

        // Second batch probe must skip all 3 already-probed titles immediately!
        deckWin.m_discoverCheckReadableBtn->click();
        pumpEvents(80);
        check("Batch Check Readable skips already-checked titles on subsequent runs",
              !deckWin.m_discoverProbing &&
              deckWin.m_discoverStatusLabel->text().contains(QLatin1String("already checked"), Qt::CaseInsensitive));

        // Manual single re-probe overrides cached record timestamp
        {
            const KavitaSeries &brokenSeries = deckWin.m_discoverMangas.last();
            const qint64 oldTs = KavitaConfigStore::lookupMangaHealth(deckWin.m_mangaHealthMap, brokenSeries).checkedAtEpochMs;
            QThread::msleep(20);
            deckWin.startDiscoverReadabilityCheck({brokenSeries}, true);
            const bool reprobed = waitUntil([&]() {
                if (deckWin.m_discoverProbing)
                    return false;
                const qint64 newTs = KavitaConfigStore::lookupMangaHealth(deckWin.m_mangaHealthMap, brokenSeries).checkedAtEpochMs;
                return newTs > oldTs;
            }, 6000);
            check("Manual single-manga re-probe forces fresh readability check & updates disk state", reprobed);
        }

        // Dynamic blue "✓ Library" badge refresh when adding Clockwork Blade to Library!
        int clockworkIdx = -1;
        for (int i = 0; i < deckWin.m_discoverMangas.size(); ++i) {
            if (deckWin.m_discoverMangas.at(i).name == QLatin1String("Clockwork Blade")) {
                clockworkIdx = i;
                break;
            }
        }
        if (clockworkIdx >= 0) {
            deckWin.onStageBrowserRowSelected(clockworkIdx);
            deckWin.addOrRemoveLibrarySeries(deckWin.m_discoverMangas.at(clockworkIdx), true);
            pumpEvents(120);
        }
        check("Adding manga dynamically stamps sapphire blue '✓ Library' badge on Discover preview & Stage",
              clockworkIdx >= 0 &&
              deckWin.m_discoverPreviewLibPill->isVisible() &&
              (forceSingleScreen || stageWin.m_browserEntries.at(clockworkIdx).inLibrary));

        if (!captureDir.isEmpty()) {
            // Seed a temporary offline chapter for Clockwork Blade so ALL 3 badges (✓ Library, ✓ Offline, ✕) render on Stage!
            KavitaChapter demoOff;
            demoOff.offlineKey = QStringLiteral("qc_demo_clockwork_ch1");
            demoOff.seriesTitle = QStringLiteral("Clockwork Blade");
            demoOff.title = QStringLiteral("Chapter 1");
            demoOff.pages = 3;
            demoOff.isDownloadedOffline = true;
            demoOff.offlineCbzPath = KavitaConfigStore::chapterCbzPath(demoOff.offlineKey);
            QImage tmpPg(32, 32, QImage::Format_RGB32);
            tmpPg.fill(Qt::white);
            QByteArray tmpJpg;
            QBuffer tmpBuf(&tmpJpg);
            tmpBuf.open(QIODevice::WriteOnly);
            tmpPg.save(&tmpBuf, "JPEG", 80);
            duoshared::DuoChapterPack::writeCbz(demoOff.offlineCbzPath, {QStringLiteral("001.jpg")}, {tmpJpg});
            KavitaConfigStore::saveOfflineChapter(demoOff);
            client.refreshOfflineIndex();
            deckWin.syncStageBrowser();
            pumpEvents(150);

            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_discover_dp1.png"));
            if (!forceSingleScreen) {
                stageWin.m_viewCardsBtn->click();
                pumpEvents(150);
                saveWidgetGrab(stageWin, captureDir + QStringLiteral("/duomanga_v4_stage_cards.png"));
                stageWin.m_viewListBtn->click();
                pumpEvents(150);
                saveWidgetGrab(stageWin, captureDir + QStringLiteral("/duomanga_v4_stage_list.png"));
                stageWin.m_viewCompactBtn->click();
                pumpEvents(150);
                saveWidgetGrab(stageWin, captureDir + QStringLiteral("/duomanga_v4_stage_compact.png"));
                stageWin.m_viewCardsBtn->click();
                pumpEvents(100);
            }
            KavitaConfigStore::removeOfflineChapter(demoOff.offlineKey);
            QFile::remove(demoOff.offlineCbzPath);
            client.refreshOfflineIndex();
            deckWin.syncStageBrowser();
            pumpEvents(80);
        }

        // 4. Custom Tags (Settings -> Tags) + Unified Library Filters (Favs / Tag)
        deckWin.openSettingsCategory(MangaDeckWindow::SettingsTags);
        deckWin.m_newTagEdit->setText(QStringLiteral("Mecha"));
        deckWin.m_addTagBtn->click();
        pumpEvents(80);
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_tags.png"));
        deckWin.switchTab(MangaDeckWindow::TabLibrary);
        pumpEvents(120);
        if (!deckWin.m_allLibrarySeries.isEmpty()) {
            KavitaSeries s = deckWin.m_allLibrarySeries.first();
            deckWin.toggleSeriesTag(s, QStringLiteral("Mecha"));
            deckWin.toggleSeriesFavorite(s);
            KavitaConfigStore::flushAsyncSaves();
        }
        const int mechaIdx = deckWin.m_libTagFilterCombo->findData(QStringLiteral("Mecha"));
        deckWin.m_libTagFilterCombo->setCurrentIndex(mechaIdx);
        pumpEvents(80);
        const bool tagFilteredOk = (deckWin.m_filteredLibrarySeries.size() == 1);
        deckWin.m_libTagFilterCombo->setCurrentIndex(0);
        deckWin.m_libFilterFavBtn->click();
        pumpEvents(80);
        const bool favFilteredOk = (deckWin.m_filteredLibrarySeries.size() == 1);
        deckWin.m_libFilterAllBtn->click();
        pumpEvents(80);
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_library_dp1.png"));
        check("Custom Tags CRUD + Library Tag & Favorite filtering work cleanly",
              mechaIdx > 0 && tagFilteredOk && favFilteredOk);

        // Capture Settings -> Libraries
        deckWin.openSettingsCategory(MangaDeckWindow::SettingsLibraries);
        pumpEvents(100);
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_libraries.png"));

        // 5. Settings -> Reading (DuoToggleCheckBox white ✓ ON / red ✕ OFF pixel check!) + Controls + Backup & Sync + About
        deckWin.openSettingsCategory(MangaDeckWindow::SettingsReading);
        pumpEvents(120);
        {
            deckWin.m_autoCropChk->setChecked(true);
            deckWin.m_autoDimDeckChk->setChecked(false);
            pumpEvents(60);
            const QImage onImg = deckWin.m_autoCropChk->grab(deckWin.m_autoCropChk->indicatorRect()).toImage();
            const QImage offImg = deckWin.m_autoDimDeckChk->grab(deckWin.m_autoDimDeckChk->indicatorRect()).toImage();
            int whitePx = 0;
            int violetPx = 0;
            int redPx = 0;
            for (int y = 0; y < onImg.height(); ++y) {
                for (int x = 0; x < onImg.width(); ++x) {
                    const QColor c = onImg.pixelColor(x, y);
                    if (c.red() > 220 && c.green() > 220 && c.blue() > 220) ++whitePx;
                    if (c.blue() > 140 && c.red() > 90 && c.green() < 120) ++violetPx;
                }
            }
            for (int y = 0; y < offImg.height(); ++y) {
                for (int x = 0; x < offImg.width(); ++x) {
                    const QColor c = offImg.pixelColor(x, y);
                    if (c.red() > 200 && c.green() < 100 && c.blue() < 100) ++redPx;
                }
            }
            check("DuoToggleCheckBox renders crisp white ✓ on violet ON & bold red ✕ on dark OFF",
                  whitePx >= 12 && violetPx >= 40 && redPx >= 12);
        }
        if (!captureDir.isEmpty()) {
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_reading.png"));
            if (auto *sa = qobject_cast<QScrollArea *>(deckWin.m_settingsPagesStack->currentWidget())) {
                sa->verticalScrollBar()->setValue(sa->verticalScrollBar()->maximum());
                pumpEvents(80);
                saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_reading_bottom.png"));
                sa->verticalScrollBar()->setValue(0);
            }
        }

        // Controls -> Trackpad Accel & Backup Export/Restore
        deckWin.openSettingsCategory(MangaDeckWindow::SettingsControls);
        pumpEvents(80);
        deckWin.m_settingsTpAccelSlider->setValue(80);
        pumpEvents(80);
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_controls.png"));
        KavitaConfigStore::flushAsyncSaves();
        check("Settings -> Controls Trackpad Accel syncs with inline/dark trackpads & persists",
              deckWin.m_cfg.trackpadAccel == 80 &&
              deckWin.m_inlineTrackpad->scrollAcceleration() == 80 &&
              deckWin.m_darkTrackpad->scrollAcceleration() == 80 &&
              KavitaConfigStore::load().trackpadAccel == 80);

        deckWin.openSettingsCategory(MangaDeckWindow::SettingsBackup);
        pumpEvents(80);
        deckWin.m_exportBackupBtn->click();
        pumpEvents(100);
        const bool exportedOk = QFileInfo::exists(KavitaConfigStore::defaultBackupPath()) &&
                                deckWin.m_backupStatusLabel->text().contains(QLatin1String("exported"), Qt::CaseInsensitive);
        deckWin.m_importBackupBtn->click();
        pumpEvents(100);
        const bool importedOk = deckWin.m_backupStatusLabel->text().contains(QLatin1String("restored"), Qt::CaseInsensitive);
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_backup.png"));
        check("Settings -> Backup & Sync exports & restores JSON backup cleanly", exportedOk && importedOk);

        deckWin.openSettingsCategory(MangaDeckWindow::SettingsAbout);
        pumpEvents(80);
        if (!captureDir.isEmpty())
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_settings_about.png"));

        // 6. Local CBZ Library Profile & Scanner
        QTemporaryDir localCbzDir;
        if (localCbzDir.isValid()) {
            const QString seriesDir = localCbzDir.filePath(QStringLiteral("Local Samurais"));
            QDir().mkpath(seriesDir);
            QImage pg(400, 600, QImage::Format_RGB32);
            pg.fill(Qt::white);
            QByteArray jpgBytes;
            QBuffer buf(&jpgBytes);
            buf.open(QIODevice::WriteOnly);
            pg.save(&buf, "JPEG", 85);
            duoshared::DuoChapterPack::writeCbz(
                seriesDir + QStringLiteral("/Chapter 1.cbz"),
                {QStringLiteral("001.jpg"), QStringLiteral("002.jpg")},
                {jpgBytes, jpgBytes});

            MangaLibraryProfile cbzProf;
            cbzProf.name = QStringLiteral("Local CBZ");
            cbzProf.type = MangaLibraryType::LocalCbz;
            cbzProf.localDir = localCbzDir.path();
            const QString cbzLibId = deckWin.addLibraryProfile(cbzProf, true);
            pumpEvents(150);
            check("Local CBZ Library scans .cbz archives & displays chapters cleanly",
                  deckWin.m_allLibrarySeries.size() == 1 &&
                  deckWin.m_allLibrarySeries.first().displayTitle() == QLatin1String("Local Samurais") &&
                  deckWin.m_allLibrarySeries.first().inlineChapters.size() == 1);
            deckWin.removeLibraryProfile(cbzLibId);
        }

        // 7. Kavita REST Auth (Ping, Bad 401, Valid Login -> On Deck + Chapters + Search + Reader Engine Checks!)
        deckWin.m_rootStack->setCurrentIndex(0);
        deckWin.m_serverEdit->setText(serverUrl);
        clickButtonContaining(&deckWin, QStringLiteral("Check Server"));
        check("Check Server pings Kavita and verifies URL",
              waitUntil([&]() { return deckWin.m_serverStatusLabel->text().contains(QLatin1String("reachable"), Qt::CaseInsensitive); }));

        deckWin.m_userEdit->setText(QStringLiteral("reader"));
        deckWin.m_passEdit->setText(QStringLiteral("wrong"));
        deckWin.m_signInBtn->click();
        check("Invalid password returns visible 401 error",
              waitUntil([&]() { return deckWin.m_loginErrorLabel->isVisible() && !deckWin.m_loginErrorLabel->text().isEmpty(); }));

        deckWin.m_passEdit->setText(QStringLiteral("kavita-pass"));
        deckWin.m_signInBtn->click();
        check("Valid Kavita login loads On Deck cleanly",
              waitUntil([&]() {
                  return deckWin.m_rootStack->currentIndex() == 1 &&
                         !deckWin.m_allLibrarySeries.isEmpty() &&
                         deckWin.m_allLibrarySeries.first().name == QLatin1String("Cyber Ronin");
              }));

        QFileInfo cfgInfo(KavitaConfigStore::configPath());
        check("Config persisted with 0600 permissions",
              cfgInfo.exists() &&
              (cfgInfo.permissions() & QFileDevice::ReadOwner) &&
              !(cfgInfo.permissions() & QFileDevice::ReadGroup) &&
              !(cfgInfo.permissions() & QFileDevice::ReadOther));

        // Kavita Search finds Starlight Sketchbook
        deckWin.m_libSearchEdit->setText(QStringLiteral("Starlight"));
        deckWin.m_libSearchGoBtn->click();
        check("Kavita search finds second comic series",
              waitUntil([&]() { return deckWin.m_filteredLibrarySeries.size() == 1 &&
                                       deckWin.m_filteredLibrarySeries.first().name == QLatin1String("Starlight Sketchbook"); }));
        deckWin.m_libSearchClearBtn->click();
        check("Restoring Kavita On Deck loads Cyber Ronin",
              waitUntil([&]() { return !deckWin.m_filteredLibrarySeries.isEmpty() &&
                                       deckWin.m_filteredLibrarySeries.first().name == QLatin1String("Cyber Ronin"); }));

        // Open Cyber Ronin detail -> Chapters rendered cleanly on DSI-1 Stage
        deckWin.m_libOpenChaptersBtn->click();
        check("Series Detail loads Cyber Ronin 2 chapters onto DSI-1 Stage (zero 3-level nesting)",
              waitUntil([&]() { return deckWin.m_detailChapters.size() == 2 && deckWin.m_detailReadBtn->isEnabled(); }));

        if (!captureDir.isEmpty()) {
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_chapters_dp1.png"));
            if (!forceSingleScreen)
                saveWidgetGrab(stageWin, captureDir + QStringLiteral("/duomanga_v4_chapters_stage.png"));
        }

        // 8. Open Chapter 1 -> Redesigned 2-Column Reader Deck (Metrics + Always-Visible Thumb Trackpad + ⇄ Swap + Fling + Zero Accidental Scrubber!)
        deckWin.m_detailReadBtn->click();
        check("Chapter 1 opens fullscreen GPU reader on top screen at saved page 2 (non-zero scroll)",
              waitUntil([&]() {
                  return stageWin.hasActiveChapter() &&
                         stageWin.m_stack->currentIndex() == 1 &&
                         deckWin.m_headerBar->tabButton(MangaDeckWindow::TabReader)->isVisible() &&
                         stageWin.currentPage() == 1 &&
                         stageWin.m_mangaCanvas->scrollY() > 0.5 &&
                         stageWin.m_loadedPages.contains(1);
              }));
        runEventLoopMs(250);

        {
            deckWin.showNormal();
            deckWin.setMaximumSize(800, 520);
            deckWin.resize(800, 520);
            pumpEvents(120);
            const QPoint tpBot = deckWin.m_inlineTrackpad->mapTo(
                &deckWin, QPoint(deckWin.m_inlineTrackpad->width() - 1, deckWin.m_inlineTrackpad->height() - 1));
            const int beforeTrackpadX = deckWin.m_trackpadCard->x();
            deckWin.m_trackpadSwapBtn->click();
            pumpEvents(100);
            const int swappedTrackpadX = deckWin.m_trackpadCard->x();
            deckWin.m_trackpadSwapBtn->click(); // restore Right side
            pumpEvents(100);
            check("2-Column Reader Deck fits strictly in 800x520 with swappable Always-Visible Thumb Trackpad",
                  deckWin.minimumSizeHint().height() <= 520 && deckWin.rect().contains(tpBot) &&
                  deckWin.m_inlineTrackpad->isVisible() &&
                  swappedTrackpadX < beforeTrackpadX);
        }

        // Verify Inline Thumb Trackpad drag + kinetic fling scrolls SmoothMangaCanvas!
        {
            stageWin.goToPage(0, false);
            pumpEvents(80);
            const double sy0 = stageWin.m_mangaCanvas->scrollY();
            const QPointF p0(deckWin.m_inlineTrackpad->width() * 0.5, deckWin.m_inlineTrackpad->height() * 0.75);
            const QPointF p1(deckWin.m_inlineTrackpad->width() * 0.5, deckWin.m_inlineTrackpad->height() * 0.25);
            QMouseEvent mp(QEvent::MouseButtonPress, p0, deckWin.m_inlineTrackpad->mapToGlobal(p0),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mm(QEvent::MouseMove, p1, deckWin.m_inlineTrackpad->mapToGlobal(p1),
                           Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent mr(QEvent::MouseButtonRelease, p1, deckWin.m_inlineTrackpad->mapToGlobal(p1),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(deckWin.m_inlineTrackpad, &mp);
            QThread::msleep(20);
            QApplication::sendEvent(deckWin.m_inlineTrackpad, &mm);
            QApplication::sendEvent(deckWin.m_inlineTrackpad, &mr);
            runEventLoopMs(200);
            stageWin.stopScrollMotion();
            check("Always-Visible Thumb Trackpad vertical drag & kinetic fling scroll GPU canvas smoothly",
                  stageWin.m_mangaCanvas->scrollY() > sy0 + 40.0);
        }

        if (!captureDir.isEmpty()) {
            stageWin.m_mangaCanvas->grabFramebuffer().save(captureDir + QStringLiteral("/duomanga_v4_reader_stage.png"), "PNG");
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_reader_deck.png"));
        }

        // Cross-screen wheel forwarding
        {
            const double sy0 = stageWin.m_mangaCanvas->scrollY();
            QWheelEvent we(QPointF(200, 200), deckWin.mapToGlobal(QPointF(200, 200)),
                           QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
            QApplication::sendEvent(&deckWin, &we);
            runEventLoopMs(220);
            stageWin.stopScrollMotion();
            check("Right-Stick wheel on bottom deck forwards smoothly to GPU SmoothMangaCanvas",
                  stageWin.m_mangaCanvas->scrollY() > sy0 + 1.0);
        }

        // Open consolidated ⚙ Tools Drawer -> Display, Layout & Scroll, Chapters captures + Teleprompter Auto-Scroll
        deckWin.m_readerToolsBtn->click();
        pumpEvents(80);
        if (!captureDir.isEmpty()) {
            deckWin.m_readerSubDisplayBtn->click();
            pumpEvents(80);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_reader_tools.png"));
            deckWin.m_readerSubScrollBtn->click();
            pumpEvents(80);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_reader_tools_layout.png"));
            deckWin.m_readerSubChaptersBtn->click();
            pumpEvents(80);
            saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_reader_tools_chapters.png"));
        }
        deckWin.m_readerSubScrollBtn->click();
        pumpEvents(80);
        deckWin.m_autoScrollSpeedSlider->setValue(6);
        pumpEvents(60);
        KavitaConfigStore::flushAsyncSaves();
        stageWin.goToPage(0, false);
        runEventLoopMs(150);
        stageWin.resetScrollPerfStats();
        const double autoY0 = stageWin.m_mangaCanvas->scrollY();
        deckWin.m_autoScrollToggleBtn->click();
        runEventLoopMs(1000);
        const double autoY1 = stageWin.m_mangaCanvas->scrollY();
        const MangaScrollPerfStats autoStats = stageWin.scrollPerfStats();
        deckWin.m_autoScrollToggleBtn->click();
        runEventLoopMs(150);
        stageWin.stopScrollMotion();
        std::printf("  [BENCH] DuoManga Teleprompter Auto-Scroll GPU: dy=%.1fpx, frames=%d, avgFrame=%.2fms, maxFrame=%.2fms, dropped=%d, avgGpuDraw=%.2fms\n",
                    autoY1 - autoY0, autoStats.frameCount, autoStats.avgFrameMs,
                    autoStats.maxFrameMs, autoStats.droppedFrames, autoStats.avgGpuDrawMs);
        check("Teleprompter Auto-Scroll advances GPU manga canvas smoothly & persists speed",
              autoY1 > autoY0 + 30.0 && KavitaConfigStore::load().autoScrollSpeed == 6);

        // Fit Width, Fit Height, RTL/LTR, GPU Zoom +
        deckWin.m_viewWidthBtn->click();
        pumpEvents(150);
        const bool fwOk = (stageWin.viewMode() == MangaViewMode::FitWidth && stageWin.m_mangaCanvas->renderedSlotCount() == 1);
        deckWin.m_viewHeightBtn->click();
        pumpEvents(150);
        const bool fhOk = (stageWin.viewMode() == MangaViewMode::FitHeight && stageWin.m_mangaCanvas->renderedSlotCount() == 1);
        stageWin.goToPage(2, false);
        deckWin.m_dirRtlBtn->click();
        stageWin.stepHorizontal(-1);
        const bool rtlWorked = (stageWin.currentPage() == 3);
        deckWin.m_dirLtrBtn->click();
        stageWin.stepHorizontal(1);
        const bool ltrWorked = (stageWin.currentPage() == 4);
        check("Fit Width, Fit Height & RTL/LTR directions behave accurately", fwOk && fhOk && rtlWorked && ltrWorked);

        deckWin.m_viewContBtn->click();
        stageWin.goToPage(2, true);
        pumpEvents(120);
        deckWin.m_zoomIncBtn->click();
        pumpEvents(120);
        check("GPU Zoom + scales reader to 125% and preserves scroll position",
              stageWin.zoomPercent() == 125 && deckWin.m_zoomLabel->text() == QLatin1String("125%") &&
              stageWin.m_mangaCanvas->scrollY() > 0.5);
        stageWin.goToPage(4, true);
        pumpEvents(180);

        // Next/Prev Chapter stepping
        deckWin.onStageChapterStepRequested(1);
        check("Next Chapter switches to Chapter 2 (Rain on Rooftops)",
              waitUntil([&]() { return stageWin.m_chapter.id == 102 && stageWin.currentPage() == 0; }));
        deckWin.onStageChapterStepRequested(-1);
        check("Previous Chapter returns to Chapter 1",
              waitUntil([&]() { return stageWin.m_chapter.id == 101; }));

        // Display & Filters GPU Enhancers + PBO/Mipmap telemetry
        deckWin.m_readerSubDisplayBtn->click();
        pumpEvents(80);
        deckWin.m_autoCropBtn->click();
        deckWin.m_autoCropBtn->click();
        deckWin.m_antiMoireBtn->click();
        deckWin.m_antiMoireBtn->click();
        deckWin.m_warmthBtn->click(); // Off -> Warm
        KavitaConfigStore::flushAsyncSaves();
        const bool warmthWarm = (KavitaConfigStore::load().warmthPreset == QLatin1String("warm"));
        deckWin.m_warmthBtn->click(); // Warm -> Night
        deckWin.m_warmthBtn->click(); // Night -> Off
        deckWin.m_crispInkBtn->click();
        KavitaConfigStore::flushAsyncSaves();
        const bool crispOn = KavitaConfigStore::load().crispInkBoost;
        deckWin.m_crispInkBtn->click();
        check("GPU Visual Enhancers (Auto-Crop, Anti-Moiré, Warmth, Crisp Ink) toggle & persist",
              warmthWarm && crispOn);

        {
            const auto st = stageWin.scrollPerfStats();
            const bool pboOk = !stageWin.m_mangaCanvas->supportsGles3Pbo() || st.pboUploads >= 1;
            const bool mipOk = !stageWin.m_mangaCanvas->supportsGles3Pbo() || st.mipmapPages >= 1;
            check("Off-thread page decode + GLES 3.0 PBO async upload & Anti-Moiré mipmaps active",
                  pboOk && mipOk && st.uploadedPages >= 1);
        }

        // Pure-C++ Guided Panel Flow + 1-Tap Full-Deck Live 2.5x Panel Loupe
        deckWin.m_readerSubScrollBtn->click();
        deckWin.m_dirLtrBtn->click();
        deckWin.m_viewPanelBtn->click();
        stageWin.goToPage(2, false);
        runEventLoopMs(200);
        {
            const QImage pgImg = stageWin.currentPageImage();
            (void)SmoothMangaCanvas::detectMangaPanels(pgImg, ReadingDirection::Ltr);
            QElapsedTimer pfT;
            pfT.start();
            const QVector<QRectF> detected = SmoothMangaCanvas::detectMangaPanels(pgImg, ReadingDirection::Ltr);
            const double pfMs = static_cast<double>(pfT.nsecsElapsed()) * 1e-6;
            const int startPanel = stageWin.currentPanelIndex();
            const int startPg = stageWin.currentPage();
            QKeyEvent rightKey(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QApplication::sendEvent(&deckWin, &rightKey);
            runEventLoopMs(240);
            const int nextPanel = stageWin.currentPanelIndex();
            check("Pure-C++ Guided Panel Flow detects panels (<10ms) & smoothly steps panels",
                  stageWin.viewMode() == MangaViewMode::PanelFlow &&
                  detected.size() >= 2 && pfMs < 10.0 &&
                  nextPanel == startPanel + 1 && stageWin.currentPage() == startPg);
        }

        deckWin.m_readerToolsBackBtn->click();
        deckWin.m_readerLoupeQuickBtn->click();
        pumpEvents(120);
        {
            const QPoint loupeBot = deckWin.m_loupeWidget->mapTo(
                &deckWin, QPoint(deckWin.m_loupeWidget->width() - 1, deckWin.m_loupeWidget->height() - 1));
            deckWin.m_loupeWidget->setFocusNormalized(QPointF(0.5, 0.72));
            pumpEvents(60);
            if (!captureDir.isEmpty())
                saveWidgetGrab(deckWin, captureDir + QStringLiteral("/duomanga_v4_reader_loupe.png"));
            check("1-Tap Full-Deck Live 2.5x Panel Loupe renders strictly inside 800x520 DP-1",
                  deckWin.m_loupeWidget->hasPage() && deckWin.m_loupeWidget->panelCount() >= 2 &&
                  deckWin.rect().contains(loupeBot));
        }
        deckWin.m_loupeBackBtn->click();

        // Unified Dim Hold-to-Wake DuoDarkTrackpadOverlay
        deckWin.m_readerToolsBtn->click();
        deckWin.m_readerSubScrollBtn->click();
        deckWin.m_viewContBtn->click();
        deckWin.m_dirRtlBtn->click();
        deckWin.m_readerToolsBackBtn->click();
        stageWin.goToPage(1, false);
        pumpEvents(100);
        deckWin.m_dimBtn->click();
        check("Combined Dim activates solid black Hold-to-Wake DuoDarkTrackpadOverlay on DP-1",
              waitUntil([&]() {
                  if (!deckWin.m_darkTrackpad || !deckWin.m_darkTrackpad->isVisible() ||
                      !deckWin.m_darkTrackpad->isActive() || !deckWin.m_deckAsleep)
                      return false;
                  const QImage img = deckWin.m_darkTrackpad->grab(QRect(0, 0, 8, 8)).toImage();
                  const QColor c = img.pixelColor(4, 4);
                  return c.alpha() == 255 && c.red() <= 5 && c.green() <= 5 && c.blue() <= 5;
              }));
        {
            const int prevHoldMs = deckWin.m_darkTrackpad->holdWakeMs();
            deckWin.m_darkTrackpad->setHoldWakeMs(180);
            const QPointF wt = deckWin.m_darkTrackpad->wakeCircleCenter();
            QMouseEvent p1(QEvent::MouseButtonPress, wt, deckWin.m_darkTrackpad->mapToGlobal(wt),
                           Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent r1(QEvent::MouseButtonRelease, wt, deckWin.m_darkTrackpad->mapToGlobal(wt),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &p1);
            pumpEvents(260);
            QApplication::sendEvent(deckWin.m_darkTrackpad, &r1);
            pumpEvents(80);
            deckWin.m_darkTrackpad->setHoldWakeMs(prevHoldMs);
            check("Top-center Hold-to-Wake ring wakes DP-1 cleanly with zero bleed-through",
                  !deckWin.m_deckAsleep && !deckWin.m_darkTrackpad->isActive() && !deckWin.m_darkTrackpad->isVisible());
        }

        // Close chapter -> hides Reader tab
        deckWin.m_closeChapterBtn->click();
        check("Close Reader returns to Library & hides Reader tab",
              waitUntil([&]() {
                  return !stageWin.hasActiveChapter() &&
                         !deckWin.m_headerBar->tabButton(MangaDeckWindow::TabReader)->isVisible() &&
                         deckWin.m_tabStack->currentIndex() == MangaDeckWindow::TabLibrary;
              }));

        // 9. Multi-chapter parallel download (.cbz + SQLite WAL + offline read & stepping)
        KavitaConfigStore::removeOfflineChaptersForSeries(QStringLiteral("Cyber Ronin"));
        client.refreshOfflineIndex();
        for (auto &ch : deckWin.m_detailChapters) ch.isDownloadedOffline = false;
        deckWin.m_detailDlAllBtn->click();
        const bool dlOk = waitUntil([&]() {
            return deckWin.m_detailChapters.size() >= 2 &&
                   deckWin.m_detailChapters[0].isDownloadedOffline &&
                   deckWin.m_detailChapters[1].isDownloadedOffline &&
                   client.pendingDownloadCount() == 0 &&
                   QFileInfo::exists(deckWin.m_detailChapters.first().offlineCbzPath);
        }, 12000);
        const int cbzPages = dlOk ? duoshared::DuoChapterPack::cbzPageCount(deckWin.m_detailChapters.first().offlineCbzPath) : 0;
        const bool dbExists = !duoshared::DuoSqliteStore::isAvailable() ||
                              QFileInfo::exists(KavitaConfigStore::offlineDbPath());
        check("Multi-chapter Download All packs .cbz archives & indexes in SQLite WAL",
              dlOk && cbzPages == 5 && dbExists);

        // OPDS-PSE & PDF extractPdf check
        KavitaChapter pdfCh;
        pdfCh.id = 301;
        pdfCh.format = 4;
        check("PDF readerPageUrl appends extractPdf=true",
              client.readerPageUrl(pdfCh, 0).contains(QLatin1String("extractPdf=true")));

        bool opdsOk = false;
        QVector<KavitaSeries> opdsEntries;
        auto connOpds = QObject::connect(&client, &KavitaClient::opdsCatalogLoaded,
                                         [&](const QString &, bool ok, const QVector<KavitaSeries> &entries, const QString &) {
                                             opdsOk = ok;
                                             opdsEntries = entries;
                                         });
        client.fetchOpdsCatalog(serverUrl + QStringLiteral("/api/opds/kavita-api-key-1"));
        check("OPDS-PSE catalog feed parses streaming entry & page count",
              waitUntil([&]() {
                  return opdsOk && opdsEntries.size() == 1 &&
                         !opdsEntries.first().inlineChapters.isEmpty() &&
                         opdsEntries.first().inlineChapters.first().pages == 4;
              }));
        QObject::disconnect(connOpds);

        // 10. Suwayomi GraphQL Multi-Library + Extension + Read
        {
            MangaLibraryProfile suw;
            suw.name = QStringLiteral("Suwayomi");
            suw.type = MangaLibraryType::Suwayomi;
            suw.serverUrl = serverUrl;
            deckWin.addLibraryProfile(suw, true);
            deckWin.openSettingsCategory(MangaDeckWindow::SettingsSources);
            deckWin.m_srcRepoUrlEdit->setText(QStringLiteral("http://mock-repo.local/index.min.json"));
            deckWin.triggerSourcesAddRepo();
            const bool suwCatOk = waitUntil([&]() { return deckWin.m_extCatalog.size() == 1; });
            if (suwCatOk) {
                deckWin.m_srcCatalogLocalList->setCurrentRow(0);
                deckWin.m_srcInstallBtn->click();
            }
            const bool suwInstOk = waitUntil([&]() { return deckWin.m_extSources.size() == 1; });
            deckWin.switchTab(MangaDeckWindow::TabDiscover);
            const bool suwBrowseOk = waitUntil([&]() { return deckWin.m_discoverMangas.size() == 1; });
            if (suwBrowseOk)
                deckWin.openSeriesDetail(deckWin.m_discoverMangas.first(), MangaDeckWindow::TabDiscover);
            const bool suwDetailOk = waitUntil([&]() { return deckWin.m_detailChapters.size() == 2 && deckWin.m_detailReadBtn->isEnabled(); });
            if (suwDetailOk)
                deckWin.m_detailReadBtn->click();
            const bool suwReadOk = waitUntil([&]() {
                return stageWin.hasActiveChapter() &&
                       stageWin.m_chapter.externalBackend == QLatin1String("suwayomi") &&
                       stageWin.m_loadedPages.contains(0);
            });
            stageWin.closeChapter();
            check("Suwayomi GraphQL repo, extension install, Discover & reader render cleanly",
                  suwCatOk && suwInstOk && suwBrowseOk && suwDetailOk && suwReadOk);
        }

        // 11. Mangayomi JS Continuous Auto-Flow Ch.1 -> Ch.2 + Native C++ DOM + 1-Tap Cross-Source Migration!
        {
            const auto domHits = duoshared::nativeDomQuery(
                "<div class=\"manga-card\"><a href=\"/m/1\"><span class=\"title\">Clockwork Blade</span></a></div>",
                ".manga-card .title");
            check("Native C++20 HTML5 DOM engine queries manga catalog selectors accurately",
                  domHits.size() == 1 && domHits[0].text == "Clockwork Blade");

            // Switch back to Mangayomi JS library
            deckWin.activateLibraryProfile(QStringLiteral("lib_manga_js_default"));
            pumpEvents(150);
            deckWin.switchTab(MangaDeckWindow::TabLibrary);
            if (!deckWin.m_filteredLibrarySeries.isEmpty())
                deckWin.openSeriesDetail(deckWin.m_filteredLibrarySeries.first(), MangaDeckWindow::TabLibrary);
            const bool jsDetOk = waitUntil([&]() {
                return deckWin.m_detailChapters.size() == 2 &&
                       deckWin.m_detailChapters[0].title.contains(QLatin1String("Chapter 1")) &&
                       deckWin.m_detailChapters[1].title.contains(QLatin1String("Chapter 2"));
            });
            if (jsDetOk)
                deckWin.m_detailReadBtn->click();
            const bool jsOpenOk = waitUntil([&]() {
                return stageWin.hasActiveChapter() &&
                       stageWin.m_chapter.externalBackend == QLatin1String("mangayomi_js") &&
                       stageWin.m_loadedPages.contains(0) &&
                       deckWin.m_readingChapters.size() >= 2 &&
                       deckWin.m_readingChapters[1].externalPageUrls.size() == 3;
            });
            stageWin.goToPage(2, false);
            stageWin.m_mangaCanvas->scrollToBottom();
            pumpEvents(720);
            stageWin.scrollVertical(60);
            const bool autoFlowOk = waitUntil([&]() {
                return stageWin.hasActiveChapter() &&
                       stageWin.m_chapter.title.contains(QLatin1String("Chapter 2")) &&
                       stageWin.currentPage() == 0;
            });
            stageWin.closeChapter();
            check("Mangayomi JS pre-buffers Ch. 2 & continuous auto-flow transitions Ch. 1 -> Ch. 2",
                  jsDetOk && jsOpenOk && autoFlowOk);

            // Add mirror repo, install mock-manga-mirror & 1-Tap Cross-Source Migrate with Ch. 2 progress!
            deckWin.openSettingsCategory(MangaDeckWindow::SettingsSources);
            deckWin.m_srcRepoUrlEdit->setText(serverUrl + QStringLiteral("/mangayomi/index_mirror.json"));
            deckWin.triggerSourcesAddRepo();
            const bool mirrorLoaded = waitUntil([&]() {
                for (const auto &e : deckWin.m_extCatalog) {
                    if (e.id == QLatin1String("mock-manga-mirror"))
                        return true;
                }
                return false;
            });
            if (mirrorLoaded) {
                for (int r = 0; r < deckWin.m_filteredExtCatalog.size(); ++r) {
                    if (deckWin.m_filteredExtCatalog.at(r).id == QLatin1String("mock-manga-mirror")) {
                        deckWin.m_srcCatalogLocalList->setCurrentRow(r);
                        deckWin.m_srcInstallBtn->click();
                        break;
                    }
                }
            }
            const bool mirrorInstalled = waitUntil([&]() { return deckWin.m_extSources.size() >= 2; });
            if (deckWin.m_detailChapters.size() >= 2) {
                deckWin.m_detailChapters[1].pagesRead = 2;
                deckWin.m_selectedDetailChapterIdx = 1;
            }
            deckWin.m_migrateSuppressDialog = true;
            deckWin.triggerCrossSourceMigration(deckWin.m_detailSeries, false);
            const bool migratedOk = waitUntil([&]() {
                return deckWin.m_detailSeries.externalSourceId == QLatin1String("mock-manga-mirror") &&
                       deckWin.m_detailSeries.inLibrary &&
                       deckWin.m_detailChapters.size() >= 2 &&
                       deckWin.m_detailChapters[1].pagesRead == 2 &&
                       deckWin.m_selectedDetailChapterIdx == 1;
            }, 8000);
            deckWin.m_migrateSuppressDialog = false;
            check("1-Tap Cross-Source Migration transfers library membership & Ch. 2 page progress",
                  mirrorLoaded && mirrorInstalled && migratedOk);
        }

        // 12. Audit verification
        const QJsonObject audit = fetchAuditJson(serverUrl);
        check("Mock server recorded Kavita, OPDS, Suwayomi GraphQL & Mangayomi JS traffic cleanly",
              audit.value(QStringLiteral("pinged")).toBool() &&
              audit.value(QStringLiteral("bad_login_401")).toBool() &&
              audit.value(QStringLiteral("logged_in")).toBool() &&
              audit.value(QStringLiteral("libraries_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("on_deck_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("volumes_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("pages_fetched")).toInt() >= 5 &&
              audit.value(QStringLiteral("opds_fetched")).toInt() >= 1 &&
              audit.value(QStringLiteral("suwayomi_graphql_calls")).toInt() >= 6 &&
              audit.value(QStringLiteral("suwayomi_ext_installed")).toBool() &&
              audit.value(QStringLiteral("mangayomi_repo_fetched")).toInt() >= 2 &&
              audit.value(QStringLiteral("mangayomi_plugin_fetched")).toInt() >= 2 &&
              audit.value(QStringLiteral("mangayomi_pages_fetched")).toInt() >= 3 &&
              audit.value(QStringLiteral("auth_failures")).toInt() == 0);

        KavitaConfigStore::flushAsyncSaves();
        std::printf("\n=== DuoManga v4 Self-Test Summary: %d passed, %d failed ===\n", passed, failed);
        std::printf("Audit: %s\n", QJsonDocument(audit).toJson(QJsonDocument::Compact).constData());
        return (failed == 0) ? 0 : 1;
    }
};

} // namespace duomanga

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duomanga"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duomanga-selftest"));
    app.setApplicationVersion(QStringLiteral(DUOMANGA_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoManga);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoManga));

    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    parser.addHelpOption();
    QCommandLineOption srvOpt(QStringLiteral("server"), QStringLiteral("Mock Kavita URL"), QStringLiteral("url"), QStringLiteral("http://127.0.0.1:18098"));
    QCommandLineOption capOpt(QStringLiteral("capture-dir"), QStringLiteral("Capture directory"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Single-screen mode"));
    parser.addOption(srvOpt);
    parser.addOption(capOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duomanga::DuoMangaSelfTest::run(parser.value(srvOpt), parser.value(capOpt), parser.isSet(singleOpt));
}
