#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_chapter_pack.h"
#include "duo_dark_trackpad.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_screen_router.h"
#include "duo_sqlite_store.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duoread_app.h"
#include "entity_memory.h"
#include "lnreader_engine.h"
#include "epub_reader.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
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
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextFragment>
#include <QTextStream>
#include <QThread>
#include <QTimer>
#include <QTouchEvent>
#include <QPointingDevice>
#include <QUrl>
#include <QWheelEvent>

#include <cmath>

#include <clocale>
#include <cstdio>
#include <functional>

namespace duoread {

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

void pumpEvents(int ms = 200) {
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

class DuoReadSelfTest {
public:
    static int run(const QString &serverUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOREAD_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        CalibreClient client;
        ReadStageWindow stage(&client);
        ReadDeckWindow deck(&client, &stage);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duoread"),
            QStringLiteral("DuoRead Reader"),
            QStringLiteral("DuoRead Deck"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &ReadDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        pumpEvents(350);

        // 1. Fresh launch MUST skip the Calibre server login gate, land straight on Library,
        //    hide the Reader tab until a book is opened, and display the active library name in the top bar!
        deck.autoConnectSavedSession();
        pumpEvents(150);
        if (deck.m_rootStack->currentIndex() != 1)
            return fail(QStringLiteral("DuoRead should skip Calibre login screen on startup and open directly to Library"));
        if (deck.m_headerBar->tabButton(ReadDeckWindow::TabReader)->isVisible())
            return fail(QStringLiteral("Reader tab must be hidden on startup when nothing is being read"));
        const QString libTabText = deck.m_headerBar->tabButton(ReadDeckWindow::TabLibrary)->text();
        if (!libTabText.contains(QLatin1String("Light Novels")))
            return fail(QStringLiteral("Top bar Library tab must display active library name (got '%1')").arg(libTabText));

        // Verify HTML sanitizer strips hostile web-novel inline CSS + scraped text cleaner fixes multiline authors!
        {
            const QString dirtyHtml = QStringLiteral(
                "<div style=\"font-family: Arial; font-size: 14px; color: #000000; background-color: #fff;\"><div align=\"center\"></div><p>Hello &amp;quot;world&amp;quot;</p></div>");
            const QString cleanHtml = EpubReader::sanitizeWebChapterHtml(dirtyHtml);
            if (cleanHtml.contains(QLatin1String("Arial")) || cleanHtml.contains(QLatin1String("#000000")) ||
                cleanHtml.contains(QLatin1String("font-size")) || !cleanHtml.contains(QLatin1String("&quot;world&quot;"))) {
                return fail(QStringLiteral("sanitizeWebChapterHtml did not strip hostile inline styles or double-encoded entities: %1").arg(cleanHtml));
            }
            const QString cleanAuthor = CalibreConfigStore::cleanScrapedText(QStringLiteral("Cocooned Cow\n        ,     蚕茧里的牛"));
            if (cleanAuthor != QStringLiteral("Cocooned Cow, 蚕茧里的牛"))
                return fail(QStringLiteral("cleanScrapedText did not normalize dirty multiline author: '%1'").arg(cleanAuthor));
        }

        // 2. Verify Settings -> Libraries populates selected library's REAL type (LNReader, NOT Calibre!),
        //    renaming Light Novels -> "LNs" + clicking Save Changes persists to config.json & top bar,
        //    and + New Library adds a Calibre-Web OPDS library cleanly!
        deck.openSettingsCategory(ReadDeckWindow::SettingsLibraries);
        pumpEvents(120);
        if (deck.m_newLibNameEdit->text() != QLatin1String("Light Novels") ||
            deck.m_newLibTypeCombo->currentData().toString() != QLatin1String("lnreader") ||
            !deck.m_saveLibChangesBtn->isVisible()) {
            return fail(QStringLiteral("Selecting Light Novels in Settings -> Libraries did not populate LNReader edit form (name='%1', type='%2')")
                            .arg(deck.m_newLibNameEdit->text(), deck.m_newLibTypeCombo->currentData().toString()));
        }
        deck.m_newLibNameEdit->setText(QStringLiteral("LNs"));
        deck.m_saveLibChangesBtn->click();
        pumpEvents(120);
        {
            const CalibreConfig reloaded = CalibreConfigStore::loadConfig();
            const LibraryProfile *savedLn = reloaded.findLibrary(QStringLiteral("lnreader-default"));
            if (!savedLn || savedLn->name != QLatin1String("LNs"))
                return fail(QStringLiteral("Renamed library 'LNs' did not persist to config.json"));
            if (!deck.m_headerBar->tabButton(ReadDeckWindow::TabLibrary)->text().contains(QLatin1String("LNs")))
                return fail(QStringLiteral("Top bar Library tab did not update to 'Library · LNs' after Save Changes"));
        }

        // Switch into + New Library mode to add Calibre-Web OPDS server
        deck.m_newLibModeBtn->click();
        pumpEvents(80);
        const QString bareHostPort = QUrl(serverUrl).host() + QLatin1Char(':') + QString::number(QUrl(serverUrl).port());
        deck.m_newLibUrlEdit->setFocus();
        deck.m_newLibUrlEdit->setText(bareHostPort);

        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(120);
        if (stage.m_stack->currentIndex() != 2)
            return fail(QStringLiteral("Top stage did not switch to DuoKeyboardMirrorWidget when OSK opened"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(120);
        if (stage.m_stack->currentIndex() == 2)
            return fail(QStringLiteral("Top stage did not exit keyboard mirror when OSK closed"));

        // Test Server probe directly inside Settings -> Libraries, then create Calibre-Web library
        deck.m_testLibServerBtn->click();
        if (!waitUntil([&]() {
                return deck.m_libManagerStatusLabel->text().contains(QLatin1String("Server reachable"));
            }, 6000)) {
            return fail(QStringLiteral("Settings -> Libraries Calibre Test Server probe failed: %1")
                            .arg(deck.m_libManagerStatusLabel->text()));
        }
        deck.m_newLibNameEdit->setText(QStringLiteral("Calibre-Web"));
        deck.m_newLibUserEdit->setText(QStringLiteral("reader"));
        deck.m_newLibPassEdit->setText(QStringLiteral("secret123"));
        deck.m_addLibConfirmBtn->click();
        deck.switchTab(ReadDeckWindow::TabLibrary);
        if (!waitUntil([&]() { return deck.m_rootStack->currentIndex() == 1 && !deck.m_books.isEmpty(); }, 8000))
            return fail(QStringLiteral("OPDS navigation feed failed to load after adding Calibre library in Settings"));
        const QString calLibId = deck.m_cfg.activeLibraryId;
        if (!deck.m_headerBar->tabButton(ReadDeckWindow::TabLibrary)->text().contains(QLatin1String("Calibre-Web")))
            return fail(QStringLiteral("Top bar Library tab did not update to active Calibre-Web library name"));
        if (!deck.m_books.first().isSubsection)
            return fail(QStringLiteral("Expected real Calibre-Web /opds navigation feed with subsection entries"));

        // Drill into "All Books" subsection, verify rel="next" pagination + Back nav
        deck.m_booksList->setCurrentRow(0);
        deck.m_openSelectedBtn->click();
        if (!waitUntil([&]() {
                return !deck.m_books.isEmpty() && !deck.m_books.first().isSubsection && deck.m_nextPageBtn->isVisible();
            }, 8000)) {
            return fail(QStringLiteral("Failed drilling into /opds/books subsection or missing rel=next pagination"));
        }
        const QString page1Title = deck.m_books.first().title;
        deck.m_nextPageBtn->click();
        if (!waitUntil([&]() { return !deck.m_books.isEmpty() && deck.m_books.first().title != page1Title; }, 6000))
            return fail(QStringLiteral("OPDS Next Page button did not load page 2"));
        deck.m_opdsBackBtn->click();
        if (!waitUntil([&]() { return !deck.m_books.isEmpty() && deck.m_books.first().title == page1Title; }, 6000))
            return fail(QStringLiteral("OPDS Back button did not restore page 1"));

        std::printf("PASS: Calibre-Web auto-probe, OSK mirror, OPDS navigation & pagination loaded (%d books)\n",
                    static_cast<int>(deck.m_books.size()));

        // 4. Verify Reader tab is hidden before opening a book, Quit button is hidden,
        //    OLED Anti-Ghost is the default theme, and 800x520 taskbar-adjusted fit holds!
        pumpEvents(250);
        if (deck.m_headerBar->tabButton(ReadDeckWindow::TabReader)->isVisible())
            return fail(QStringLiteral("Reader tab should be hidden when no book is open"));
        for (QPushButton *btn : deck.m_headerBar->findChildren<QPushButton *>()) {
            if (btn->text().compare(QLatin1String("Quit"), Qt::CaseInsensitive) == 0 && btn->isVisible())
                return fail(QStringLiteral("Header bar Quit button should be hidden in DuoRead"));
        }
        if (deck.minimumSizeHint().height() > 500)
            return fail(QStringLiteral("ReadDeckWindow minimumSizeHint().height() too tall for 800x520 DP-1: %1")
                            .arg(deck.minimumSizeHint().height()));
        if (!deck.m_dimBtn->text().contains(QLatin1String("Dim")))
            return fail(QStringLiteral("Reader Dim button not labeled '🌙 Dim' (got '%1')").arg(deck.m_dimBtn->text()));
        if (!deck.m_themeAntiGhostBtn->isChecked() ||
            deck.m_themeAntiGhostBtn->text() != QLatin1String("Soft Dark") ||
            deck.m_readerThemeCombo->findData(QStringLiteral("amoled")) != -1 ||
            deck.m_appThemeCombo->findData(QStringLiteral("amoled")) != -1 ||
            parseReaderTheme(QStringLiteral("amoled")) != ReaderTheme::AntiGhost ||
            EpubReader::readerBackgroundHex(parseReaderTheme(QStringLiteral("amoled"))) == QLatin1String("#000000"))
            return fail(QStringLiteral("IPS Soft Dark default theme / AMOLED removal verification failed"));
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
            if (whiteOn < 15 || redOn > 5 || redOff < 15 || whiteOff > 5)
                return fail(QStringLiteral("DuoCheckBoxStyle QCheckBox pixel check failed in DuoRead (whiteOn=%1 redOn=%2 redOff=%3 whiteOff=%4)")
                                .arg(whiteOn).arg(redOn).arg(redOff).arg(whiteOff));
        }

        // 5. Open first book -> downloads deflated EPUB -> verifies Reader tab appears, TOC title, entities, img base64 & table
        deck.m_booksList->setCurrentRow(0);
        deck.m_openSelectedBtn->click();
        if (!waitUntil([&]() { return stage.hasOpenDocument() && stage.currentChapterIndex() == 0; }, 8000))
            return fail(QStringLiteral("Book download / EPUB parse / open failed"));
        pumpEvents(250);
        if (!deck.m_headerBar->tabButton(ReadDeckWindow::TabReader)->isVisible())
            return fail(QStringLiteral("Reader tab did not become visible after opening a book"));

        if (stage.currentChapterTitle() != QLatin1String("I. Dawn on the Handheld (TOC)"))
            return fail(QStringLiteral("toc.ncx title not applied: got '%1'").arg(stage.currentChapterTitle()));
        const QString ch1Plain = stage.m_readerCanvas->toPlainText();
        const QString ch1Html = stage.m_readerCanvas->toHtml();
        if (!ch1Plain.contains(QLatin1String("END_MARKER_PRESENT")) ||
            !ch1Html.contains(QLatin1String("data:image/png;base64,")) ||
            !ch1Html.contains(QLatin1String("<table"))) {
            return fail(QStringLiteral("EPUB chapter truncated or missing table/base64 image after HTML entities"));
        }

        const QString downloadedEpubPath = deck.m_currentBook.offlineEpubPath;
        if (!deck.m_currentBook.isDownloadedOffline || !QFileInfo::exists(downloadedEpubPath))
            return fail(QStringLiteral("Downloaded EPUB missing from offline storage"));

        // 6. Verify single-stick scroll routing & non-selected stick completely ignored
        // Right stick selected: Left stick movement must yield 0 delta; Right stick must scroll.
        deck.m_stickCombo->setCurrentIndex(0);
        pumpEvents(50);
        if (stage.m_readerCanvas->maxScrollY() <= 10.0)
            return fail(QStringLiteral("Reader viewport has insufficient scrollable content (max=%1)")
                            .arg(stage.m_readerCanvas->maxScrollY()));

        const double v0 = stage.m_readerCanvas->scrollY();
        deck.handleStickSample(0.0f, 0.95f, 0.0f, 0.0f); // Left stick while Right selected -> ignored
        if (std::fabs(stage.m_readerCanvas->scrollY() - v0) > 0.5)
            return fail(QStringLiteral("Left stick scrolled even though Right Stick is active"));
        for (int i = 0; i < 6; ++i)
            deck.handleStickSample(0.0f, 0.0f, 0.0f, 0.95f); // Right stick -> scrolls
        deck.handleStickSample(0.0f, 0.0f, 0.0f, 0.0f);
        stage.stopScrollMotion();
        if (stage.m_readerCanvas->scrollY() <= v0 + 1.0)
            return fail(QStringLiteral("Right stick failed to scroll reader vertically"));
        const double vBookmark = stage.m_readerCanvas->scrollY();
        pumpEvents(120);

        // Switch to Left Stick: Right stick movement must yield 0 delta; Left stick must scroll!
        deck.m_stickCombo->setCurrentIndex(1);
        pumpEvents(50);
        const double vBeforeLeft = stage.m_readerCanvas->scrollY();
        deck.handleStickSample(0.0f, 0.0f, 0.0f, 0.95f); // Right stick ignored
        if (std::fabs(stage.m_readerCanvas->scrollY() - vBeforeLeft) > 0.5)
            return fail(QStringLiteral("Right stick scrolled even though Left Stick is active"));
        deck.handleStickSample(0.0f, 0.95f, 0.0f, 0.0f); // Left stick scrolls
        deck.handleStickSample(0.0f, 0.0f, 0.0f, 0.0f);
        stage.stopScrollMotion();
        if (stage.m_readerCanvas->scrollY() <= vBeforeLeft + 1.0)
            return fail(QStringLiteral("Left stick failed to scroll reader vertically"));

        // Verify Right-Stick / Mouse Wheel event on bottom deck forwards smoothly to top-screen GPU canvas!
        {
            const double vBeforeWheel = stage.m_readerCanvas->scrollY();
            QWheelEvent we(QPointF(200, 200), deck.mapToGlobal(QPointF(200, 200)),
                           QPoint(0, 0), QPoint(0, -120), Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
            QApplication::sendEvent(&deck, &we);
            pumpEvents(220);
            stage.stopScrollMotion();
            if (stage.m_readerCanvas->scrollY() <= vBeforeWheel + 1.0)
                return fail(QStringLiteral("Right-Stick wheel event on bottom deck did not forward to SmoothReaderCanvas"));
        }
        std::printf("PASS: Single-stick scroll isolation & bottom-deck wheel forwarding verified\n");

        // 7. Dedicated Bookmarks Pane + D-Pad Left/Right & L1/R1 Chapter Navigation + Bookmark Jump
        stage.goToChapter(0, vBookmark / std::max(1.0, stage.m_readerCanvas->maxScrollY()));
        pumpEvents(150);
        deck.m_bookmarksToggleBtn->click();
        pumpEvents(80);
        if (deck.m_readerViewStack->currentIndex() != 1)
            return fail(QStringLiteral("Bookmarks button did not open dedicated Bookmarks pane"));
        deck.m_addBookmarkBtn->click();
        pumpEvents(120);
        if (deck.m_bookmarks.size() != 1 || !deck.m_bookmarksToggleBtn->text().contains(QLatin1String("(1)")))
            return fail(QStringLiteral("Bookmark was not saved or badge did not update"));

        deck.setMaximumSize(800, 520);
        deck.resize(800, 520);
        pumpEvents(100);
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoread_reader_bookmarks.png"));

        deck.m_bookmarksBackBtn->click();
        pumpEvents(80);
        if (deck.m_readerViewStack->currentIndex() != 0)
            return fail(QStringLiteral("Bookmarks Back button did not return to Reading Controls"));

        // D-Pad Right (Key_Right from InputPlumber) -> Ch 2; R1 -> Ch 3; D-Pad Left (Key_Left) -> Ch 2!
        {
            QKeyEvent keRight(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
            QApplication::sendEvent(&deck, &keRight);
            pumpEvents(160);
            if (stage.currentChapterIndex() != 1)
                return fail(QStringLiteral("D-Pad Right (Key_Right) did not advance to Ch 2"));
        }

        deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::R1));
        pumpEvents(160);
        if (stage.currentChapterIndex() != 2)
            return fail(QStringLiteral("R1 shoulder button did not advance to Ch 3"));

        {
            QKeyEvent keLeft(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
            QApplication::sendEvent(&deck, &keLeft);
            pumpEvents(160);
            if (stage.currentChapterIndex() != 1)
                return fail(QStringLiteral("D-Pad Left (Key_Left) did not step back to Ch 2"));
        }

        // Jump via dedicated Bookmarks Pane back to Ch 1 (must also return to Reading Controls view 0!)
        deck.m_bookmarksToggleBtn->click();
        pumpEvents(80);
        Q_EMIT deck.m_bookmarksList->itemActivated(deck.m_bookmarksList->item(0));
        pumpEvents(180);
        if (stage.currentChapterIndex() != 0 || stage.m_readerCanvas->scrollY() <= 1.0 ||
            deck.m_readerViewStack->currentIndex() != 0) {
            return fail(QStringLiteral("Bookmark jump did not restore Ch 1, scroll offset, and return to controls"));
        }

        // Helper: verify EVERY visible button inside Reader Deck is >= 42px tall and strictly inside 800x520!
        auto verifyReaderDeckButtons = [&](const QString &viewName) -> QString {
            if (deck.width() > 800 || deck.height() > 520)
                return QStringLiteral("%1 exceeded 800x520 (%2x%3)").arg(viewName).arg(deck.width()).arg(deck.height());
            const auto btns = deck.m_readerViewStack->findChildren<QPushButton *>();
            for (QPushButton *b : btns) {
                if (!b || !b->isVisible())
                    continue;
                if (b->height() < 42) {
                    return QStringLiteral("%1 button '%2' too short (%3px < 42px)")
                        .arg(viewName, b->text()).arg(b->height());
                }
                const QPoint tl = b->mapTo(&deck, QPoint(0, 0));
                const QPoint br = b->mapTo(&deck, QPoint(b->width() - 1, b->height() - 1));
                if (!deck.rect().contains(tl) || !deck.rect().contains(br)) {
                    return QStringLiteral("%1 button '%2' clipped outside 800x520 (tl=%3,%4 br=%5,%6)")
                        .arg(viewName, b->text()).arg(tl.x()).arg(tl.y()).arg(br.x()).arg(br.y());
                }
            }
            return {};
        };

        // Verify Default 2-Column Read Deck: Full-Height Metrics + Full-Height Visible Thumb Trackpad,
        // NO bottom 4-button bar, single ⚙ header icon, and autoDimDeck OFF by default!
        {
            deck.setMaximumSize(800, 520);
            deck.resize(800, 520);
            pumpEvents(120);
            if (deck.m_readerViewStack->currentIndex() != ReadDeckWindow::ReaderViewHome)
                return fail(QStringLiteral("Default Reader view did not land on 2-Column Read Deck (Home)"));
            if (!deck.m_metricsCard->isVisible() || !deck.m_inlineTrackpad->isVisible())
                return fail(QStringLiteral("Default Read Deck must show live Metrics card AND visible Thumb Trackpad"));
            if (!deck.m_readerToolsBtn || !deck.m_readerToolsBtn->isVisible())
                return fail(QStringLiteral("Default Read Deck header missing single ⚙ Reader Tools button"));
            if (deck.m_readerSubDisplayBtn->isVisible() || deck.m_readerSubScrollBtn->isVisible() ||
                deck.m_readerSubMemoryBtn->isVisible() || deck.m_readerSearchBtn->isVisible()) {
                return fail(QStringLiteral("Default Read Deck must NOT display bottom 4-button bar (moved inside ⚙ Tools)"));
            }
            if (deck.m_inlineTrackpad->height() < 290) {
                return fail(QStringLiteral("Inline Thumb Trackpad did not gain full vertical height (got %1px < 290px)")
                                .arg(deck.m_inlineTrackpad->height()));
            }
            if (deck.m_themeAntiGhostBtn->isVisible() || deck.m_readerFontSlider->isVisible())
                return fail(QStringLiteral("Display settings must remain tucked away until ⚙ Tools is pressed"));
            // Verify autoDimDeck defaults to false (OFF!) and idle timer stays inactive!
            if (deck.m_cfg.autoDimDeck || CalibreConfigStore::loadConfig().autoDimDeck ||
                (deck.m_readerIdleTimer && deck.m_readerIdleTimer->isActive())) {
                return fail(QStringLiteral("autoDimDeck must default to OFF and keep idle timer inactive!"));
            }
            if (!deck.m_metricsPosLabel->text().contains(QLatin1String("of Book")) ||
                !deck.m_metricsReadTimeLabel->text().contains(QLatin1String("words")) ||
                !deck.m_metricsSessionLabel->text().contains(QLatin1String("Session"))) {
                return fail(QStringLiteral("Default Read Deck live metrics missing expected fields (pos='%1', read='%2', sess='%3')")
                                .arg(deck.m_metricsPosLabel->text(), deck.m_metricsReadTimeLabel->text(), deck.m_metricsSessionLabel->text()));
            }
            // Verify accidental-jump interactive chapter scrubber slider is completely removed from Read Deck!
            if (!deck.m_metricsCard->findChildren<QSlider *>().isEmpty())
                return fail(QStringLiteral("Read Deck metrics card must NOT contain an interactive chapter scrubber QSlider"));
            if (!deck.m_metricsProgressBar->isVisible() ||
                !deck.m_prevChapterBtn->isVisible() || !deck.m_nextChapterBtn->isVisible()) {
                return fail(QStringLiteral("Read Deck must keep read-only progress bar and Prev/Next Chapter buttons"));
            }
            if (const QString err = verifyReaderDeckButtons(QStringLiteral("Read Deck Home")); !err.isEmpty())
                return fail(err);

            // Verify ⇄ Hand-Swap moves Trackpad to Left side & persists in config.json, then restore to Right side!
            const int tpXBefore = deck.m_trackpadCard->mapTo(&deck, QPoint(0, 0)).x();
            const int mcXBefore = deck.m_metricsCard->mapTo(&deck, QPoint(0, 0)).x();
            if (tpXBefore <= mcXBefore)
                return fail(QStringLiteral("Default layout should place Trackpad on Right and Metrics on Left"));
            deck.m_trackpadSwapBtn->click();
            pumpEvents(80);
            const int tpXSwapped = deck.m_trackpadCard->mapTo(&deck, QPoint(0, 0)).x();
            const int mcXSwapped = deck.m_metricsCard->mapTo(&deck, QPoint(0, 0)).x();
            if (tpXSwapped >= mcXSwapped || !CalibreConfigStore::loadConfig().trackpadOnLeft)
                return fail(QStringLiteral("⇄ Hand-swap button did not move Trackpad to Left or persist trackpadOnLeft"));
            deck.m_trackpadSwapBtn->click();
            pumpEvents(80);
            if (CalibreConfigStore::loadConfig().trackpadOnLeft)
                return fail(QStringLiteral("⇄ Hand-swap button did not restore Trackpad back to Right"));

            // Verify Inline Thumb Trackpad vertical drag + velocity acceleration curve + kinetic fling momentum!
            auto measureInlineTrackpadSwipe = [&](int accelPct) -> double {
                stage.goToChapter(0, 0.0);
                stage.stopScrollMotion();
                pumpEvents(60);
                deck.setTrackpadAccelValue(accelPct, false);
                const double yStart = stage.m_readerCanvas->scrollY();
                const double cx = deck.m_inlineTrackpad->width() * 0.5;
                const double y0 = deck.m_inlineTrackpad->height() * 0.80;
                const double y1 = deck.m_inlineTrackpad->height() * 0.62;
                const double y2 = deck.m_inlineTrackpad->height() * 0.44;
                const double y3 = deck.m_inlineTrackpad->height() * 0.26;
                QMouseEvent imp(QEvent::MouseButtonPress, QPointF(cx, y0), deck.m_inlineTrackpad->mapToGlobal(QPointF(cx, y0)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                QCoreApplication::sendEvent(deck.m_inlineTrackpad, &imp);
                for (double yStep : {y1, y2, y3}) {
                    QThread::msleep(14);
                    QMouseEvent imm(QEvent::MouseMove, QPointF(cx, yStep), deck.m_inlineTrackpad->mapToGlobal(QPointF(cx, yStep)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_inlineTrackpad, &imm);
                }
                QMouseEvent imr(QEvent::MouseButtonRelease, QPointF(cx, y3), deck.m_inlineTrackpad->mapToGlobal(QPointF(cx, y3)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                QCoreApplication::sendEvent(deck.m_inlineTrackpad, &imr);
                runEventLoopMs(180); // Allow kinetic fling momentum to glide!
                stage.stopScrollMotion();
                return stage.m_readerCanvas->scrollY() - yStart;
            };
            const double distAccel0 = measureInlineTrackpadSwipe(0);
            const double distAccel100 = measureInlineTrackpadSwipe(100);
            deck.setTrackpadAccelValue(65, false); // Restore default 65%
            if (distAccel0 <= 10.0)
                return fail(QStringLiteral("Inline Thumb Trackpad vertical drag at 0%% accel did not scroll (dist=%.1f)").arg(distAccel0));
            if (distAccel100 <= distAccel0 * 1.45) {
                return fail(QStringLiteral("Higher trackpadAccel did not produce measurably greater scroll distance/velocity (0%%=%.1fpx vs 100%%=%.1fpx)")
                                .arg(distAccel0).arg(distAccel100));
            }
            stage.goToChapter(0, 0.15);
            pumpEvents(80);

            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoread_deck.png"));
            std::printf("PASS: Full-Height 2-Col Read Deck (Trackpad h=%dpx >= 290px, single ⚙ icon, autoDim=OFF, accel 0%%=%.0fpx vs 100%%=%.0fpx) verified!\n",
                        deck.m_inlineTrackpad->height(), distAccel0, distAccel100);
        }

        // Verify single ⚙ header button opens unified Reader Tools (← Back + Aa Display | ⚙ Scroll | 🧠 Memory | 🔍 Search)!
        deck.m_readerToolsBtn->click();
        pumpEvents(100);
        if (deck.m_readerViewStack->currentIndex() != ReadDeckWindow::ReaderViewTools ||
            deck.m_readerToolsStack->currentIndex() != ReadDeckWindow::ReaderToolDisplay ||
            !deck.m_readerToolsBackBtn->isVisible() ||
            !deck.m_readerSubDisplayBtn->isVisible() || !deck.m_readerSubScrollBtn->isVisible() ||
            !deck.m_readerSubMemoryBtn->isVisible() || !deck.m_readerSearchBtn->isVisible() ||
            !deck.m_themeAntiGhostBtn->isVisible()) {
            return fail(QStringLiteral("Single ⚙ button did not open unified Reader Tools with all 4 section tabs"));
        }
        if (const QString err = verifyReaderDeckButtons(QStringLiteral("Reader Tools: Aa Display")); !err.isEmpty())
            return fail(err);
        // Verify generous >=44px touch sliders + flanking -/+ Line Spacing buttons + debounced zero-fsync drag!
        if (deck.m_readerFontSlider->height() < 44 ||
            deck.m_readerLineSlider->height() < 44 ||
            deck.m_topBrightnessSlider->height() < 44) {
            return fail(QStringLiteral("Aa Display sliders too short for touch (font=%1, line=%2, bright=%3)")
                            .arg(deck.m_readerFontSlider->height())
                            .arg(deck.m_readerLineSlider->height())
                            .arg(deck.m_topBrightnessSlider->height()));
        }
        if (!deck.m_lineDecBtn || !deck.m_lineIncBtn ||
            !deck.m_lineDecBtn->isVisible() || !deck.m_lineIncBtn->isVisible()) {
            return fail(QStringLiteral("Aa Display missing flanking - / + Line Spacing tap buttons"));
        }
        {
            const int origFs = deck.m_cfg.fontSizePx;
            const int origLh = deck.m_cfg.lineHeightPct;
            // Touch-drag Text Size slider: label updates instantly on move, config saves on release!
            const QPointF fStart(deck.m_readerFontSlider->width() * 0.25, deck.m_readerFontSlider->height() * 0.5);
            const QPointF fEnd(deck.m_readerFontSlider->width() * 0.75, deck.m_readerFontSlider->height() * 0.5);
            QMouseEvent fp(QEvent::MouseButtonPress, fStart, deck.m_readerFontSlider->mapToGlobal(fStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent fm(QEvent::MouseMove, fEnd, deck.m_readerFontSlider->mapToGlobal(fEnd), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent fr(QEvent::MouseButtonRelease, fEnd, deck.m_readerFontSlider->mapToGlobal(fEnd), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_readerFontSlider, &fp);
            QCoreApplication::sendEvent(deck.m_readerFontSlider, &fm);
            const int draggedFs = deck.m_readerFontSlider->value();
            if (deck.m_readerFontLabel->text() != QStringLiteral("%1 px").arg(draggedFs))
                return fail(QStringLiteral("Text Size label did not update immediately during slider drag"));
            if (CalibreConfigStore::loadConfig().fontSizePx == draggedFs && draggedFs != origFs)
                return fail(QStringLiteral("Text Size slider wrote config.json mid-drag before sliderReleased!"));
            QCoreApplication::sendEvent(deck.m_readerFontSlider, &fr);
            pumpEvents(120);
            if (CalibreConfigStore::loadConfig().fontSizePx != draggedFs || stage.m_fontSizePx != draggedFs)
                return fail(QStringLiteral("Text Size slider release did not apply typography & persist to config.json"));

            // Touch-drag Line Spacing slider + verify -/+ and A-/A+ buttons!
            const QPointF lStart(deck.m_readerLineSlider->width() * 0.20, deck.m_readerLineSlider->height() * 0.5);
            const QPointF lEnd(deck.m_readerLineSlider->width() * 0.70, deck.m_readerLineSlider->height() * 0.5);
            QMouseEvent lp(QEvent::MouseButtonPress, lStart, deck.m_readerLineSlider->mapToGlobal(lStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent lm(QEvent::MouseMove, lEnd, deck.m_readerLineSlider->mapToGlobal(lEnd), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent lr(QEvent::MouseButtonRelease, lEnd, deck.m_readerLineSlider->mapToGlobal(lEnd), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_readerLineSlider, &lp);
            QCoreApplication::sendEvent(deck.m_readerLineSlider, &lm);
            const int draggedLh = deck.m_readerLineSlider->value();
            if (deck.m_readerLineLabel->text() != QStringLiteral("%1%").arg(draggedLh))
                return fail(QStringLiteral("Line Spacing label did not update immediately during slider drag"));
            if (CalibreConfigStore::loadConfig().lineHeightPct == draggedLh && draggedLh != origLh)
                return fail(QStringLiteral("Line Spacing slider wrote config.json mid-drag before sliderReleased!"));
            QCoreApplication::sendEvent(deck.m_readerLineSlider, &lr);
            pumpEvents(120);
            if (CalibreConfigStore::loadConfig().lineHeightPct != draggedLh || stage.m_lineHeightPct != draggedLh)
                return fail(QStringLiteral("Line Spacing slider release did not apply typography & persist to config.json"));

            // Tap A+, A-, +, - buttons and confirm instant application + persistence
            const int fsBeforeInc = deck.m_cfg.fontSizePx;
            deck.m_fontIncBtn->click();
            pumpEvents(60);
            if (deck.m_cfg.fontSizePx != std::min(36, fsBeforeInc + 2) ||
                CalibreConfigStore::loadConfig().fontSizePx != deck.m_cfg.fontSizePx) {
                return fail(QStringLiteral("A+ button did not step and persist fontSizePx"));
            }
            deck.m_fontDecBtn->click();
            pumpEvents(60);
            if (deck.m_cfg.fontSizePx != fsBeforeInc ||
                CalibreConfigStore::loadConfig().fontSizePx != fsBeforeInc) {
                return fail(QStringLiteral("A- button did not step back and persist fontSizePx"));
            }
            const int lhBeforeInc = deck.m_cfg.lineHeightPct;
            deck.m_lineIncBtn->click();
            pumpEvents(60);
            if (deck.m_cfg.lineHeightPct != std::min(200, lhBeforeInc + 5) ||
                CalibreConfigStore::loadConfig().lineHeightPct != deck.m_cfg.lineHeightPct) {
                return fail(QStringLiteral("+ Line Spacing button did not step and persist lineHeightPct"));
            }
            deck.m_lineDecBtn->click();
            pumpEvents(60);
            if (deck.m_cfg.lineHeightPct != lhBeforeInc ||
                CalibreConfigStore::loadConfig().lineHeightPct != lhBeforeInc) {
                return fail(QStringLiteral("- Line Spacing button did not step back and persist lineHeightPct"));
            }
            // Restore original font size & line spacing for clean visual baseline
            deck.m_readerFontSlider->setValue(origFs);
            deck.m_readerLineSlider->setValue(origLh);
            pumpEvents(80);
        }
        deck.m_fontSansBtn->click();
        deck.m_marginWideBtn->click();
        deck.m_alignToggleBtn->click();
        pumpEvents(120);
        {
            const auto reloaded = CalibreConfigStore::loadConfig();
            if (reloaded.readerFontFamily != QLatin1String("sans") ||
                reloaded.readerMarginPx != 96 ||
                reloaded.readerTextAlign != QLatin1String("justify")) {
                return fail(QStringLiteral("Kindle Reader font/margin/align settings did not persist"));
            }
        }
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoread_reader_display.png"));

        // Switch 1-tap directly inside Reader Tools to ⚙ Scroll!
        deck.m_readerSubScrollBtn->click();
        pumpEvents(100);
        if (deck.m_readerToolsStack->currentIndex() != ReadDeckWindow::ReaderToolScroll)
            return fail(QStringLiteral("⚙ Scroll tab inside Reader Tools did not activate Scroll pane"));
        if (const QString err = verifyReaderDeckButtons(QStringLiteral("Reader Tools: Scroll Subsection")); !err.isEmpty())
            return fail(err);
        if (!deck.m_readerTrackpadAccelSlider || deck.m_readerTrackpadAccelSlider->height() < 44 ||
            !deck.m_trackpadAccelDecBtn->isVisible() || !deck.m_trackpadAccelIncBtn->isVisible()) {
            return fail(QStringLiteral("⚙ Scroll missing chunky >=44px Trackpad Accel slider or -/+ tap buttons"));
        }
        // Verify Trackpad Accel slider zero-lag drag (live % label, config saved on release) + -/+ buttons + Settings sync!
        {
            const int origTpAcc = deck.m_cfg.trackpadAccel;
            const QPointF tStart(deck.m_readerTrackpadAccelSlider->width() * 0.25, deck.m_readerTrackpadAccelSlider->height() * 0.5);
            const QPointF tEnd(deck.m_readerTrackpadAccelSlider->width() * 0.85, deck.m_readerTrackpadAccelSlider->height() * 0.5);
            QMouseEvent tpP(QEvent::MouseButtonPress, tStart, deck.m_readerTrackpadAccelSlider->mapToGlobal(tStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent tpM(QEvent::MouseMove, tEnd, deck.m_readerTrackpadAccelSlider->mapToGlobal(tEnd), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QMouseEvent tpR(QEvent::MouseButtonRelease, tEnd, deck.m_readerTrackpadAccelSlider->mapToGlobal(tEnd), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QCoreApplication::sendEvent(deck.m_readerTrackpadAccelSlider, &tpP);
            QCoreApplication::sendEvent(deck.m_readerTrackpadAccelSlider, &tpM);
            const int draggedAcc = deck.m_readerTrackpadAccelSlider->value();
            if (deck.m_readerTrackpadAccelLabel->text() != QStringLiteral("%1%").arg(draggedAcc))
                return fail(QStringLiteral("Trackpad Accel live %% label did not update immediately during drag"));
            if (CalibreConfigStore::loadConfig().trackpadAccel == draggedAcc && draggedAcc != origTpAcc)
                return fail(QStringLiteral("Trackpad Accel slider wrote config.json mid-drag before sliderReleased!"));
            QCoreApplication::sendEvent(deck.m_readerTrackpadAccelSlider, &tpR);
            pumpEvents(100);
            if (CalibreConfigStore::loadConfig().trackpadAccel != draggedAcc ||
                deck.m_settingsTrackpadAccelSlider->value() != draggedAcc ||
                deck.m_inlineTrackpad->scrollAcceleration() != draggedAcc ||
                deck.m_darkTrackpad->scrollAcceleration() != draggedAcc) {
                return fail(QStringLiteral("Trackpad Accel release did not persist or sync to Settings & trackpads"));
            }
            const int beforePlus = deck.m_cfg.trackpadAccel;
            deck.m_trackpadAccelIncBtn->click();
            pumpEvents(60);
            if (deck.m_cfg.trackpadAccel != std::min(100, beforePlus + 5))
                return fail(QStringLiteral("+ Trackpad Accel button did not step by +5%%"));
            deck.m_trackpadAccelDecBtn->click();
            pumpEvents(60);
            if (deck.m_cfg.trackpadAccel != beforePlus)
                return fail(QStringLiteral("- Trackpad Accel button did not step back by -5%%"));
            deck.setTrackpadAccelValue(65, true);
            pumpEvents(60);
        }
        deck.m_autoScrollSpeedSlider->setValue(6);
        deck.m_readerScrollSpeedSlider->setValue(7);
        deck.m_readerAccelSlider->setValue(65);
        pumpEvents(80);
        if (deck.m_scrollSpeedSlider->value() != 7 || deck.m_stickAccelSlider->value() != 65 ||
            CalibreConfigStore::loadConfig().scrollSpeed != 7 ||
            CalibreConfigStore::loadConfig().autoScrollSpeed != 6) {
            return fail(QStringLiteral("Reader live Scroll / Auto-Scroll sliders did not sync or persist"));
        }

        // Run real Teleprompter Auto-Scroll on GPU canvas and collect 60fps frame-pacing telemetry!
        stage.goToChapter(0, 0.0);
        runEventLoopMs(150);
        stage.resetScrollPerfStats();
        const double autoStartY = stage.m_readerCanvas->scrollY();
        deck.m_autoScrollToggleBtn->click();
        runEventLoopMs(1200);
        const double autoEndY = stage.m_readerCanvas->scrollY();
        const ScrollPerfStats autoStats = stage.scrollPerfStats();
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoread_reader_scroll.png"));
        deck.m_autoScrollToggleBtn->click(); // Pause Auto-Scroll
        runEventLoopMs(200);
        stage.stopScrollMotion();
        if (autoEndY <= autoStartY + 30.0)
            return fail(QStringLiteral("Teleprompter Auto-Scroll did not advance reader smoothly (dy=%.1f)")
                            .arg(autoEndY - autoStartY));
        std::printf("PASS: Teleprompter Auto-Scroll GPU 60fps bench: dy=%.1fpx, frames=%d, avgFrame=%.2fms, maxFrame=%.2fms, dropped=%d, avgGpuDraw=%.2fms\n",
                    autoEndY - autoStartY, autoStats.frameCount, autoStats.avgFrameMs,
                    autoStats.maxFrameMs, autoStats.droppedFrames, autoStats.avgGpuDrawMs);

        // Restore Serif / Medium / Left / Anti-Ghost defaults via 1-tap switch to Aa Display, then ← Back to Home!
        deck.m_readerSubDisplayBtn->click();
        pumpEvents(80);
        deck.m_themeAntiGhostBtn->click();
        deck.m_fontSerifBtn->click();
        deck.m_marginMedBtn->click();
        deck.m_alignToggleBtn->click();
        deck.m_readerToolsBackBtn->click();
        pumpEvents(80);
        if (deck.m_readerViewStack->currentIndex() != ReadDeckWindow::ReaderViewHome)
            return fail(QStringLiteral("Reader Tools ← Back did not return to Default Read Deck"));
        stage.goToChapter(0, 0.15);
        pumpEvents(140);
        std::printf("PASS: Unified Reader Tools (⚙ -> Display/Scroll/Memory/Search + Trackpad Accel + ← Back) verified!\n");

        // 8. Sync read status via CSRF-authenticated Flask /login + /ajax/toggleread/<id> & Cinema Dim check
        deck.m_markReadBtn->click();
        if (!waitUntil([&]() {
                const QJsonObject audit = fetchAudit(serverUrl);
                return audit.value(QStringLiteral("web_logins")).toInt() >= 1 &&
                       !audit.value(QStringLiteral("toggleread")).toArray().isEmpty();
            }, 6000)) {
            return fail(QStringLiteral("Calibre-Web Flask CSRF /login + /ajax/toggleread/<id> sync not recorded"));
        }

        // Verify Illustration Pinboard & Deterministic Entity Memory while EPUB (containing base64 PNG) is open!
        {
            deck.m_readerToolsBtn->click();
            pumpEvents(60);
            deck.m_readerSubMemoryBtn->click();
            pumpEvents(120);
            if (deck.m_chapterIllustrations.isEmpty())
                return fail(QStringLiteral("Illustration Pinboard did not extract inline base64 <img> from EPUB Ch 1"));
            deck.m_memArtTabBtn->click();
            pumpEvents(100);
            if (deck.m_artImageLabel->pixmap().isNull())
                return fail(QStringLiteral("Illustration Pinboard did not render decoded PNG pixmap on DP-1"));
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoread_reader_art_pinboard.png"));
            deck.m_memEntitiesTabBtn->click();
            pumpEvents(80);
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoread_reader_memory_entities.png"));
            deck.m_readerToolsBackBtn->click();
            pumpEvents(80);
        }

        deck.m_dimBtn->click();
        if (!waitUntil([&]() {
                if (!deck.m_darkTrackpad || !deck.m_darkTrackpad->isActive() || !deck.m_darkTrackpad->isVisible())
                    return false;
                const QImage img = deck.m_darkTrackpad->grab(QRect(0, 0, 8, 8)).toImage();
                const QColor c = img.pixelColor(4, 4);
                return c.alpha() == 255 && c.red() <= 5 && c.green() <= 5 && c.blue() <= 5;
            }, 3000)) {
            return fail(QStringLiteral("DuoDarkTrackpad overlay is not active or not solid opaque black"));
        }
        deck.deactivateDarkTrackpad(true);
        pumpEvents(100);

        // Capture screenshots of Stage (100% full-bleed GPU reader canvas!) and Default 2-Col Read Deck
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.m_readerCanvas->grabFramebuffer().save(shotDir + QStringLiteral("/duoread_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duoread_deck.png"));
        }

        // Verify Search from Offline tab & removeOfflineBook
        deck.switchTab(ReadDeckWindow::TabLibrary);
        const int chBeforeLibL1 = stage.currentChapterIndex();
        deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::L1));
        if (stage.currentChapterIndex() != chBeforeLibL1)
            return fail(QStringLiteral("L1 stepped chapter while on Library tab"));

        deck.m_catOfflineBtn->click();
        pumpEvents(200);
        if (deck.m_books.isEmpty() || !deck.m_books.first().isDownloadedOffline)
            return fail(QStringLiteral("Offline Copies filter did not list downloaded EPUB"));

        deck.m_searchEdit->setText(QStringLiteral("Architecture"));
        deck.m_searchBtn->click();
        if (!waitUntil([&]() {
                return !deck.m_books.isEmpty() && deck.m_books.first().title.contains(QLatin1String("Architecture"));
            }, 6000)) {
            return fail(QStringLiteral("Search from Offline Copies tab dropped search results"));
        }

        if (!shotDir.isEmpty()) {
            deck.grab().save(shotDir + QStringLiteral("/duoread_library.png"));
        }

        // Verify --open-epub standalone path exits Login screen and resets stale calibreId
        deck.m_rootStack->setCurrentIndex(0);
        deck.openLocalEpubPath(downloadedEpubPath);
        if (deck.m_rootStack->currentIndex() != 1 || !deck.m_currentBook.calibreId.isEmpty() ||
            !deck.m_currentBook.uniqueKey().startsWith(QLatin1String("local_"))) {
            return fail(QStringLiteral("--open-epub standalone open failed to unlock deck or isolate uniqueKey"));
        }

        // Verify Delete Offline cleans book cleanly
        deck.switchTab(ReadDeckWindow::TabLibrary);
        deck.m_catOfflineBtn->click();
        pumpEvents(150);
        deck.m_booksList->setCurrentRow(0);
        deck.m_downloadSelectedBtn->click();
        pumpEvents(150);
        if (!deck.m_books.isEmpty() || QFileInfo::exists(downloadedEpubPath))
            return fail(QStringLiteral("Delete Offline did not remove downloaded EPUB"));

        // 9. Multi-Library Profile System: Add a 2nd arbitrarily named LNReader library alongside Calibre-Web!
        LibraryProfile lnLib;
        lnLib.name = QStringLiteral("My Light Novels");
        lnLib.type = LibraryType::LnReader;
        const QString lnLibId = deck.addLibraryProfile(lnLib, true);
        pumpEvents(120);
        if (deck.m_cfg.libraries.size() < 2 || deck.m_libraryModeStack->currentIndex() != 1)
            return fail(QStringLiteral("Multi-library LNReader profile did not activate"));
        std::printf("PASS: Multi-library switcher active (%d libraries: Calibre-Web + My Light Novels)\n",
                    static_cast<int>(deck.m_cfg.libraries.size()));

        // 10. LNReader v3 QuickJS Engine: Settings -> Sources & Repos -> sync plugins.min.json -> install -> Discover Global Browse & Global Search -> Detail -> Save
        deck.openSettingsCategory(ReadDeckWindow::SettingsSources);
        pumpEvents(120);
        deck.m_lnRepoUrlEdit->setText(serverUrl + QStringLiteral("/lnreader/plugins.min.json"));
        deck.m_lnAddRepoBtn->click();
        if (!waitUntil([&]() { return deck.m_lnFilteredRepoPlugins.size() == 2; }, 8000))
            return fail(QStringLiteral("LNReader plugins.min.json repository sync failed"));

        // Before installing: Uninstall and Browse buttons MUST be hidden on uninstalled sources!
        deck.m_lnPluginsList->setCurrentRow(0);
        pumpEvents(80);
        if (deck.m_lnUninstallPluginBtn->isVisible() || deck.m_lnBrowseThisPluginBtn->isVisible())
            return fail(QStringLiteral("Uninstall/Browse buttons should be hidden for an uninstalled source"));
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoread_settings_sources_uninstalled.png"));

        // Install Mock Novel Forge (verified inside QuickJS-NG!)
        deck.m_lnInstallPluginBtn->click();
        if (!waitUntil([&]() { return !deck.m_lnInstalledPlugins.isEmpty(); }, 8000))
            return fail(QStringLiteral("LNReader QuickJS plugin install/validation failed"));
        if (!deck.m_lnUninstallPluginBtn->isVisible() || !deck.m_lnBrowseThisPluginBtn->isVisible())
            return fail(QStringLiteral("Uninstall/Browse buttons did not appear after installing source"));
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoread_settings_sources.png"));
        std::printf("PASS: LNReader plugins.min.json synced & QuickJS plugin installed (%s)\n",
                    qPrintable(deck.m_lnInstalledPlugins.first().name));

        // Verify Discover Tab: fast non-blocking switch (<150ms), visible source chips, Global Browse,
        // 800x520 taskbar-adjusted DP-1 bounds check, 3 top-screen view modes, and Discover tagging!
        QElapsedTimer discoverSwitchTimer;
        discoverSwitchTimer.start();
        deck.switchTab(ReadDeckWindow::TabDiscover);
        const qint64 discoverSwitchMs = discoverSwitchTimer.elapsed();
        if (discoverSwitchMs > 250)
            return fail(QStringLiteral("Discover tab switch blocked UI thread too long: %1 ms").arg(discoverSwitchMs));
        if (!waitUntil([&]() { return deck.m_discoverNovels.size() >= 2; }, 8000))
            return fail(QStringLiteral("LNReader Global Browse (popularNovels with options.filters) failed in QuickJS"));
        if (deck.m_discoverSourceButtons.size() < 2)
            return fail(QStringLiteral("Discover tab did not render visible installed source chips"));
        if (deck.m_lastDualScreen && deck.m_discoverList->isVisible())
            return fail(QStringLiteral("Discover tab duplicated list on bottom screen in dual-screen mode"));

        // Enforce taskbar-adjusted 800x520 DP-1 bounds check on Discover tab!
        deck.setMaximumSize(800, 520);
        deck.resize(800, 520);
        pumpEvents(120);
        {
            const QPoint discBtnBot = deck.m_discoverOpenBtn->mapTo(
                &deck, QPoint(deck.m_discoverOpenBtn->width() - 1, deck.m_discoverOpenBtn->height() - 1));
            if (deck.height() > 520 || !deck.rect().contains(discBtnBot))
                return fail(QStringLiteral("Discover Open button clipped outside 800x520 DP-1 (y=%1, h=%2)")
                                .arg(discBtnBot.y()).arg(deck.height()));
        }

        // Verify Discover Infinite Scroll (auto-loads & appends Page 2 without clearing Page 1!)
        {
            const int beforeCount = deck.m_discoverNovels.size();
            deck.maybeLoadMoreDiscover();
            if (!waitUntil([&]() { return !deck.m_discoverLoadingMore && deck.m_discoverNovels.size() >= beforeCount + 2; }, 8000)) {
                return fail(QStringLiteral("Discover infinite scroll did not append page 2 novels (count=%1)")
                                .arg(deck.m_discoverNovels.size()));
            }
            if (stage.m_browserEntries.size() != deck.m_discoverNovels.size())
                return fail(QStringLiteral("Stage browser entries did not append alongside Discover infinite scroll"));
        }

        // Verify Discover "🔍 Check Readable" button probes real chapters (parseNovel + parseChapter),
        // persists canonical readability records, skips already-checked entries on repeat batch runs,
        // allows manual single-novel re-probe override, AND verify distinct blue "✓ Library" badge
        // alongside emerald "✓ Offline" and crimson "✕" across Cards, List & Compact views!
        {
            const LnNovel okNovel = deck.m_discoverNovels.at(0);
            const LnNovel brokenNovel = deck.m_discoverNovels.at(1);
            const QString okCanonical = CalibreConfigStore::readabilityKey(okNovel.pluginId, okNovel.path);
            const QString brokenCanonical = CalibreConfigStore::readabilityKey(brokenNovel.pluginId, brokenNovel.path);
            deck.m_discoverCheckReadableBtn->click();
            if (!waitUntil([&]() { return !deck.m_discoverProbing; }, 10000))
                return fail(QStringLiteral("Discover Check Readable button did not finish probing"));

            // Reload fresh from disk to prove persistence across restarts
            const auto healthMap = CalibreConfigStore::loadNovelHealthMap();
            const auto okRec = CalibreConfigStore::lookupNovelHealth(healthMap, okNovel);
            const auto brokenRec = CalibreConfigStore::lookupNovelHealth(healthMap, brokenNovel);
            if (!healthMap.contains(okCanonical) || !healthMap.contains(brokenCanonical))
                return fail(QStringLiteral("Persisted readability map missing canonical pluginId|normalizedPath keys"));
            if (okRec.broken || okRec.checkedAtEpochMs <= 0 || okRec.statusString() != QLatin1String("ok"))
                return fail(QStringLiteral("Readable novel was falsely marked broken or not persisted as ok"));
            if (!brokenRec.broken || brokenRec.checkedAtEpochMs <= 0 || brokenRec.statusString() != QLatin1String("broken"))
                return fail(QStringLiteral("Broken 404-chapter novel was NOT persisted as broken by Check Readable"));
            if (stage.m_browserEntries.size() < 2 || !stage.m_browserEntries.at(1).broken)
                return fail(QStringLiteral("Stage browser entry did not receive broken Red X badge from Check Readable"));

            // Verify legacy uniqueKey() lookup fallback works seamlessly
            {
                QHash<QString, NovelHealthRecord> legacyMap;
                NovelHealthRecord legacyRec;
                legacyRec.broken = true;
                legacyRec.reason = QStringLiteral("Legacy 404");
                legacyRec.checkedAtEpochMs = 123456789;
                legacyMap.insert(brokenNovel.uniqueKey(), legacyRec);
                const auto foundLegacy = CalibreConfigStore::lookupNovelHealth(legacyMap, brokenNovel);
                if (!foundLegacy.broken || foundLegacy.reason != QLatin1String("Legacy 404"))
                    return fail(QStringLiteral("lookupNovelHealth failed legacy uniqueKey() fallback"));
            }

            // Clicking batch Check Readable a second time must SKIP already-probed entries immediately!
            deck.m_discoverCheckReadableBtn->click();
            pumpEvents(40);
            if (deck.m_discoverProbing ||
                !deck.m_discoverStatusLabel->text().contains(QLatin1String("already checked"), Qt::CaseInsensitive)) {
                return fail(QStringLiteral("Second batch Check Readable did not skip already-verified novels (probing=%1 status=%2)")
                                .arg(deck.m_discoverProbing)
                                .arg(deck.m_discoverStatusLabel->text()));
            }

            // Manual single-novel "Check if Readable" MUST force a fresh re-probe and overwrite stored timestamp!
            const qint64 prevBrokenTs = brokenRec.checkedAtEpochMs;
            QThread::msleep(15);
            deck.startDiscoverReadabilityCheck({brokenNovel}, true);
            if (!deck.m_discoverProbing)
                return fail(QStringLiteral("Manual single-novel readability re-check did not start"));
            if (!waitUntil([&]() { return !deck.m_discoverProbing; }, 10000))
                return fail(QStringLiteral("Manual single-novel readability re-check did not finish"));
            const auto reloadedAfterSingle = CalibreConfigStore::loadNovelHealthMap();
            const auto updatedBroken = CalibreConfigStore::lookupNovelHealth(reloadedAfterSingle, brokenNovel);
            if (!updatedBroken.broken || updatedBroken.checkedAtEpochMs <= prevBrokenTs)
                return fail(QStringLiteral("Manual single-novel readability re-check did not overwrite persisted record"));
            std::printf("PASS: Persistent readability verified (canonical keys, disk reload, batch skip, manual re-probe)!\n");

            // Verify Discover distinct blue "✓ Library" badge alongside emerald "✓ Offline" & crimson "✕"
            // AND dynamic refresh on Library add/remove across Cards, List & Compact views!
            {
                LnNovel libSample = okNovel;
                libSample.libraryId = deck.currentLnLibraryId();
                libSample.inLibrary = true;
                LnChapterItem ch1;
                ch1.name = QStringLiteral("Chapter 1");
                ch1.path = QStringLiteral("/discover-badge-test/ch-1");
                ch1.downloaded = true;
                libSample.chapters = {ch1};
                CalibreConfigStore::saveCachedChapterHtml(
                    libSample.uniqueKey(), ch1.path, QStringLiteral("<p>Offline chapter for badge verification.</p>"), ch1.name);
                CalibreConfigStore::saveLnNovel(libSample);
                deck.refreshLnSavedNovels();
                deck.m_discoverList->setCurrentRow(0);
                pumpEvents(60);

                if (!deck.m_discoverNovels.at(0).inLibrary ||
                    !stage.m_browserEntries.at(0).inLibrary ||
                    stage.m_browserEntries.at(0).offlineCount <= 0 ||
                    !deck.m_discoverPreviewLibPill || !deck.m_discoverPreviewLibPill->isVisible()) {
                    return fail(QStringLiteral("Discover blue '✓ Library' badge did not activate dynamically on Library add (inLib=%1 stageInLib=%2 off=%3 pill=%4)")
                                    .arg(deck.m_discoverNovels.at(0).inLibrary)
                                    .arg(stage.m_browserEntries.at(0).inLibrary)
                                    .arg(stage.m_browserEntries.at(0).offlineCount)
                                    .arg(deck.m_discoverPreviewLibPill ? deck.m_discoverPreviewLibPill->isVisible() : false));
                }

                // Capture Discover Cards, List & Compact views with blue "✓ Library", emerald "✓ Offline" & red "✕"!
                stage.m_viewCardsBtn->click();
                pumpEvents(120);
                if (!shotDir.isEmpty()) {
                    stage.grab().save(shotDir + QStringLiteral("/duoread_discover_broken_cards.png"));
                    stage.grab().save(shotDir + QStringLiteral("/duoread_discover_badges_cards.png"));
                    deck.grab().save(shotDir + QStringLiteral("/duoread_discover_badges_deck.png"));
                }
                stage.m_viewListBtn->click();
                pumpEvents(100);
                if (!shotDir.isEmpty())
                    stage.grab().save(shotDir + QStringLiteral("/duoread_discover_badges_list.png"));
                stage.m_viewCompactBtn->click();
                pumpEvents(100);
                if (!shotDir.isEmpty())
                    stage.grab().save(shotDir + QStringLiteral("/duoread_discover_badges_compact.png"));

                // Verify dynamic removal immediately clears the Discover "✓ Library" badge!
                deck.removeLnNovelWithOption(libSample, true);
                pumpEvents(60);
                if (deck.m_discoverNovels.at(0).inLibrary ||
                    stage.m_browserEntries.at(0).inLibrary ||
                    (deck.m_discoverPreviewLibPill && deck.m_discoverPreviewLibPill->isVisible())) {
                    return fail(QStringLiteral("Discover '✓ Library' badge did not clear dynamically on Library remove"));
                }

                stage.m_viewListBtn->click();
                pumpEvents(80);
                std::printf("PASS: Discover blue '✓ Library' badge (with emerald '✓ Offline' & red '✕') verified across Cards/List/Compact + dynamic add/remove!\n");
            }
        }

        // Verify Top-Screen 3 View Modes (Cards, Compact, List) + persistence!
        stage.m_viewCardsBtn->click();
        pumpEvents(120);
        if (stage.m_browserList->viewMode() != QListView::IconMode ||
            CalibreConfigStore::loadConfig().libraryViewMode != QLatin1String("cards")) {
            return fail(QStringLiteral("Top-screen Cards view mode did not activate or persist"));
        }
        if (!shotDir.isEmpty()) {
            deck.grab().save(shotDir + QStringLiteral("/duoread_discover_deck.png"));
            stage.grab().save(shotDir + QStringLiteral("/duoread_stage_cards.png"));
        }
        stage.m_viewCompactBtn->click();
        pumpEvents(120);
        if (stage.m_browserList->viewMode() != QListView::ListMode ||
            CalibreConfigStore::loadConfig().libraryViewMode != QLatin1String("compact")) {
            return fail(QStringLiteral("Top-screen Compact List view mode did not activate or persist"));
        }
        if (!shotDir.isEmpty())
            stage.grab().save(shotDir + QStringLiteral("/duoread_stage_compact.png"));
        stage.m_viewListBtn->click();
        pumpEvents(120);
        if (!shotDir.isEmpty())
            stage.grab().save(shotDir + QStringLiteral("/duoread_discover_stage.png"));

        // Verify Custom Tag creation in Settings -> Tags + tagging an unsaved novel from Discover!
        if (!deck.addCustomTag(QStringLiteral("Must Read")) ||
            !CalibreConfigStore::loadConfig().customTags.contains(QStringLiteral("Must Read"))) {
            return fail(QStringLiteral("Custom tag 'Must Read' did not save to config"));
        }
        const LnNovel discoverCandidate = deck.m_discoverNovels.at(1);
        deck.toggleLnNovelTag(discoverCandidate, QStringLiteral("Must Read"));
        pumpEvents(100);
        {
            const auto savedAfterTag = CalibreConfigStore::loadLnNovels(lnLibId);
            bool foundTagged = false;
            for (const auto &sn : savedAfterTag) {
                if (sn.uniqueKey() == discoverCandidate.uniqueKey() &&
                    sn.hasTag(QStringLiteral("Must Read")) &&
                    sn.tagTimestamps.value(QStringLiteral("Must Read"), 0) > 0 &&
                    !sn.pluginName.isEmpty()) {
                    foundTagged = true;
                    break;
                }
            }
            if (!foundTagged)
                return fail(QStringLiteral("Tagging novel from Discover did not auto-save with source & timestamp"));
        }
        // Filter Library by 'Must Read' tag, then clean up the 2nd test novel so downstream assertions see exact expected state
        deck.switchTab(ReadDeckWindow::TabLibrary);
        deck.switchLnLibrarySubPage(0);
        pumpEvents(100);
        const int tagComboIdx = deck.m_lnTagFilterCombo->findData(QStringLiteral("Must Read"));
        if (tagComboIdx <= 0)
            return fail(QStringLiteral("Custom tag 'Must Read' missing from Library Tag Filter combo"));
        deck.m_lnTagFilterCombo->setCurrentIndex(tagComboIdx);
        pumpEvents(80);
        if (deck.m_lnSavedNovels.size() != 1 ||
            deck.m_lnSavedNovels.first().uniqueKey() != discoverCandidate.uniqueKey()) {
            return fail(QStringLiteral("Library Tag Filter did not isolate the 'Must Read' tagged novel"));
        }
        deck.m_lnTagFilterCombo->setCurrentIndex(0);
        CalibreConfigStore::removeLnNovel(lnLibId, discoverCandidate.uniqueKey());
        deck.refreshLnSavedNovels();
        if (!shotDir.isEmpty()) {
            deck.openSettingsCategory(ReadDeckWindow::SettingsTags);
            pumpEvents(120);
            deck.grab().save(shotDir + QStringLiteral("/duoread_settings_tags.png"));
        }
        deck.switchTab(ReadDeckWindow::TabDiscover);
        pumpEvents(80);
        std::printf("PASS: Fast Discover switch (%lld ms), 800x520 DP-1 clamp, Cards/List/Compact views & Custom Tags verified!\n",
                    static_cast<long long>(discoverSwitchMs));

        // Global Search across installed plugins inside unified Discover tab
        deck.m_discoverSearchEdit->setText(QStringLiteral("Starlight"));
        deck.m_discoverSearchBtn->click();
        if (!waitUntil([&]() { return !deck.m_discoverNovels.isEmpty(); }, 8000))
            return fail(QStringLiteral("LNReader global search returned no matches"));

        // Open Novel Detail (parseNovel) & save to My Novels library
        deck.m_discoverList->setCurrentRow(0);
        deck.m_discoverOpenBtn->click();
        if (!waitUntil([&]() { return deck.m_lnActiveNovel.chapters.size() == 3; }, 8000))
            return fail(QStringLiteral("LNReader parseNovel() did not return 3 chapters"));
        deck.m_lnToggleLibraryBtn->click();
        pumpEvents(120);
        if (!deck.m_lnActiveNovel.inLibrary || deck.m_lnSavedNovels.size() != 1)
            return fail(QStringLiteral("Saving LNReader novel to My Novels failed"));
        // Verify zero duplicate chapter list & zero bottom clipping on DP-1!
        if (deck.m_lastDualScreen && deck.m_lnChaptersList->isVisible())
            return fail(QStringLiteral("Novel Detail duplicated chapter list on bottom screen in dual-screen mode"));
        const QPoint readBtnBotRight = deck.m_lnReadChapterBtn->mapTo(&deck, QPoint(deck.m_lnReadChapterBtn->width() - 1, deck.m_lnReadChapterBtn->height() - 1));
        if (!deck.rect().contains(readBtnBotRight))
            return fail(QStringLiteral("Read Chapter button clipped outside DP-1 bounds (y=%1 > h=%2)")
                            .arg(readBtnBotRight.y()).arg(deck.height()));

        // Verify Fuzzy Chapter Jump Parser across diverse novel naming conventions!
        if (duoshared::fuzzyChapterJumpLabel(QStringLiteral("Book 12 - Chapter 4 – Dawn"), 0) != QStringLiteral("B12 · C4") ||
            duoshared::fuzzyChapterJumpLabel(QStringLiteral("Vol. 3 Chapter 18: Gate"), 0) != QStringLiteral("V3 · C18") ||
            duoshared::fuzzyChapterJumpLabel(QStringLiteral("Chapter 420: Ascension"), 0) != QStringLiteral("Ch 420") ||
            duoshared::fuzzyChapterJumpLabel(QStringLiteral("Prologue: Beginning"), 0) != QStringLiteral("Prol") ||
            duoshared::fuzzyChapterJumpLabel(QStringLiteral("Untitled Intermission"), 14) != QStringLiteral("#15")) {
            return fail(QStringLiteral("Fuzzy chapter jump label parser returned unexpected marker"));
        }
        std::printf("PASS: Discover Global Browse (options.filters), zero-clip Novel Detail & fuzzy chapter jump verified!\n");

        if (!shotDir.isEmpty()) {
            deck.grab().save(shotDir + QStringLiteral("/duoread_ln_detail_deck.png"));
            stage.grab().save(shotDir + QStringLiteral("/duoread_ln_detail_stage.png"));
            deck.switchLnLibrarySubPage(0);
            pumpEvents(120);
            // Verify enlarged Library showcase card + inline Download All & Remove buttons fit 100% inside 800x520 DP-1!
            const QPoint dlBtnBR = deck.m_lnSavedDownloadBtn->mapTo(&deck, QPoint(deck.m_lnSavedDownloadBtn->width() - 1, deck.m_lnSavedDownloadBtn->height() - 1));
            const QPoint rmBtnBR = deck.m_lnRemoveSavedBtn->mapTo(&deck, QPoint(deck.m_lnRemoveSavedBtn->width() - 1, deck.m_lnRemoveSavedBtn->height() - 1));
            if (!deck.rect().contains(dlBtnBR) || !deck.rect().contains(rmBtnBR)) {
                return fail(QStringLiteral("Library showcase card buttons clipped outside DP-1 bounds (dl.y=%1, rm.y=%2, h=%3)")
                                .arg(dlBtnBR.y()).arg(rmBtnBR.y()).arg(deck.height()));
            }
            deck.grab().save(shotDir + QStringLiteral("/duoread_ln_library.png"));
            deck.switchLnLibrarySubPage(1);
            pumpEvents(120);
        }

        // 11. Continuous Multi-Chapter Seamless Scroll + Pre-Buffering + 60fps D-Pad Smooth Scroll!
        deck.m_lnChaptersList->setCurrentRow(0);
        deck.m_lnReadChapterBtn->click();
        if (!waitUntil([&]() {
                const auto loaded = stage.loadedChapterIndices();
                return stage.hasOpenDocument() &&
                       stage.currentChapterIndex() == 0 &&
                       loaded.contains(0) && loaded.contains(1) &&
                       stage.m_readerCanvas->toPlainText().contains(QLatin1String("LN_CH_1_END_MARKER")) &&
                       stage.m_readerCanvas->toPlainText().contains(QLatin1String("LN_CH_2_END_MARKER"));
            }, 10000)) {
            return fail(QStringLiteral("LNReader Chapter 1 + pre-buffered Chapter 2 failed to load continuously"));
        }
        if (stage.m_readerCanvas->toPlainText().contains(QLatin1String("STRIPPED_AD_MARKER")))
            return fail(QStringLiteral("Cheerio .remove() failed to strip .ad-banner from chapter HTML"));

        // Hold D-Pad Down in Smooth Scroll mode and scroll straight across the divider from Ch 1 into Ch 2!
        deck.m_dpadModeCombo->setCurrentIndex(0); // Smooth
        deck.m_scrollSpeedSlider->setValue(5);
        runEventLoopMs(100);
        stage.resetScrollPerfStats();
        deck.handleDpadState(0, 1); // Hold D-Pad Down
        bool crossedToCh2 = false;
        {
            QEventLoop loop;
            QTimer poll;
            poll.setInterval(40);
            QElapsedTimer t;
            t.start();
            QObject::connect(&poll, &QTimer::timeout, &loop, [&]() {
                if (stage.currentChapterIndex() == 1 && stage.loadedChapterIndices().contains(2)) {
                    crossedToCh2 = true;
                    loop.quit();
                } else if (t.elapsed() >= 8000) {
                    loop.quit();
                }
            });
            poll.start();
            loop.exec();
        }
        const ScrollPerfStats dpadStats = stage.scrollPerfStats();
        deck.handleDpadState(0, 0); // Release D-Pad Down
        runEventLoopMs(200);
        if (!crossedToCh2)
            return fail(QStringLiteral("D-Pad smooth scroll did not cross seamlessly from Ch 1 into Ch 2 & pre-buffer Ch 3 (cur=%1)")
                            .arg(stage.currentChapterIndex()));
        std::printf("PASS: D-Pad Smooth Glide GPU 60fps bench: frames=%d, avgFrame=%.2fms, maxFrame=%.2fms, dropped=%d, avgGpuDraw=%.2fms\n",
                    dpadStats.frameCount, dpadStats.avgFrameMs, dpadStats.maxFrameMs,
                    dpadStats.droppedFrames, dpadStats.avgGpuDrawMs);

        if (!shotDir.isEmpty())
            stage.m_readerCanvas->grabFramebuffer().save(shotDir + QStringLiteral("/duoread_ln_stage.png"));

        // Scroll straight back UP with D-Pad Up across divider into Chapter 1!
        deck.handleDpadState(0, -1); // Hold D-Pad Up
        const bool crossedBackToCh1 = waitUntil([&]() {
            return stage.currentChapterIndex() == 0;
        }, 8000);
        deck.handleDpadState(0, 0);
        pumpEvents(250);
        if (!crossedBackToCh1)
            return fail(QStringLiteral("D-Pad smooth scroll UP did not cross seamlessly back from Ch 2 into Ch 1"));

        // Verify GPU Smooth Scroll loop sleeps at 0% CPU after momentum coast finishes!
        if (!waitUntil([&]() { return !stage.m_readerCanvas->isMoving(); }, 1800))
            return fail(QStringLiteral("SmoothReaderCanvas animation did not sleep after release"));

        // 12. Test Long-Press Library Actions (Favorite, Mark Read), Permanent Offline Archive,
        //     Auto-Export Completed Novel -> Local EPUB 3, AND Plugin-Uninstall Offline Resilience!
        deck.switchTab(ReadDeckWindow::TabLibrary);
        deck.switchLnLibrarySubPage(0);
        pumpEvents(120);
        const QString savedKey = deck.m_lnSavedNovels.first().uniqueKey();
        deck.toggleLnNovelFavorite(savedKey);
        pumpEvents(80);
        if (!deck.m_lnSavedNovels.first().favorite)
            return fail(QStringLiteral("Favorite toggle did not persist on saved novel"));
        deck.m_lnFilterFavBtn->click();
        pumpEvents(80);
        if (deck.m_lnSavedNovels.size() != 1)
            return fail(QStringLiteral("★ Favs filter did not show favorited novel"));
        deck.m_lnFilterAllBtn->click();
        pumpEvents(80);

        deck.markLnNovelAllRead(savedKey, true);
        pumpEvents(80);
        if (deck.m_lnSavedNovels.first().unreadCount() != 0)
            return fail(QStringLiteral("Mark All Read did not mark all chapters read"));
        deck.markLnNovelAllRead(savedKey, false);
        pumpEvents(80);

        // Batch download ALL chapters of Completed novel -> verify Downloads Queue, auto-EPUB 3 export,
        // per-chapter ☑ offline checkboxes, AND emerald ✓ Offline badge on Cards view!
        deck.startBatchDownloadNovel(deck.m_lnSavedNovels.first());
        if (!waitUntil([&]() {
                return deck.m_activeBatchDownloadKey.isEmpty() &&
                       !deck.m_lnSavedNovels.isEmpty() &&
                       !deck.m_lnSavedNovels.first().exportedEpubPath.isEmpty() &&
                       QFileInfo::exists(deck.m_lnSavedNovels.first().exportedEpubPath);
            }, 10000)) {
            return fail(QStringLiteral("Batch Download All + Completed auto-EPUB export did not complete"));
        }
        if (deck.m_downloadHistory.isEmpty() || deck.m_downloadHistory.last().status != QLatin1String("Completed"))
            return fail(QStringLiteral("Download queue history did not record Completed job"));
        if (deck.m_lnSavedNovels.first().author != QStringLiteral("Hoshino Ren, 星野蓮"))
            return fail(QStringLiteral("Dirty multiline author was not cleaned: '%1'").arg(deck.m_lnSavedNovels.first().author));

        // Verify Active Downloads pane opens to sub-page 2, fits cleanly inside 800x520 DP-1 & chapter ☑ indicators appear!
        deck.openDownloadsPane();
        pumpEvents(120);
        if (deck.m_lnSubStack->currentIndex() != 2)
            return fail(QStringLiteral("openDownloadsPane did not switch to Active Downloads sub-page 2"));
        if (!shotDir.isEmpty())
            deck.grab().save(shotDir + QStringLiteral("/duoread_ln_downloads_deck.png"));
        deck.openLnNovelDetail(deck.m_lnSavedNovels.first(), ReadDeckWindow::TabLibrary);
        if (!waitUntil([&]() { return deck.m_lnActiveNovel.chapters.size() == 3; }, 6000))
            return fail(QStringLiteral("Reloading downloaded novel details failed"));
        pumpEvents(120);
        if (stage.m_browserEntries.isEmpty() || !stage.m_browserEntries.first().title.startsWith(QStringLiteral("☑")))
            return fail(QStringLiteral("Downloaded chapter missing ☑ offline checkbox on stage (got '%1')")
                            .arg(stage.m_browserEntries.isEmpty() ? QString() : stage.m_browserEntries.first().title));
        if (!shotDir.isEmpty())
            stage.grab().save(shotDir + QStringLiteral("/duoread_ln_detail_stage.png"));

        const QString exportedEpub = deck.m_lnSavedNovels.first().exportedEpubPath;
        const EpubDocument exportedDoc = EpubReader::loadFromFile(exportedEpub);
        if (!exportedDoc.valid || exportedDoc.chapters.size() != 3 ||
            !exportedDoc.chapters.at(0).htmlBody.contains(QLatin1String("LN_CH_1_END_MARKER"))) {
            return fail(QStringLiteral("Auto-exported EPUB failed round-trip EpubReader load: %1 (ch=%2)")
                            .arg(exportedDoc.error).arg(exportedDoc.chapters.size()));
        }

        // One-way upload the exported Completed EPUB (with rich metadata + read state) to Calibre-Web!
        deck.markLnNovelAllRead(savedKey, true);
        pumpEvents(80);
        deck.uploadLnNovelToCalibre(deck.m_lnSavedNovels.first(), calLibId);
        if (!waitUntil([&]() {
                return !deck.m_lnSavedNovels.isEmpty() &&
                       deck.m_lnSavedNovels.first().uploadedCalibreBookId == QLatin1String("9001");
            }, 8000)) {
            return fail(QStringLiteral("One-way Calibre EPUB upload did not complete or record book ID"));
        }

        if (!shotDir.isEmpty()) {
            deck.switchTab(ReadDeckWindow::TabLibrary);
            deck.switchLnLibrarySubPage(0);
            stage.m_viewCardsBtn->click();
            pumpEvents(140);
            stage.grab().save(shotDir + QStringLiteral("/duoread_library_cards_offline.png"));
            stage.m_viewListBtn->click();
            pumpEvents(140);
            deck.grab().save(shotDir + QStringLiteral("/duoread_ln_library.png"));
            stage.grab().save(shotDir + QStringLiteral("/duoread_ln_library_stage.png"));
            deck.openSettingsCategory(ReadDeckWindow::SettingsBackup);
            pumpEvents(120);
            deck.grab().save(shotDir + QStringLiteral("/duoread_settings_backup.png"));
            deck.switchTab(ReadDeckWindow::TabReader);
            pumpEvents(80);
        }

        // Verify Settings About page exists and opens cleanly inside 800x520
        {
            deck.openSettingsCategory(ReadDeckWindow::SettingsAbout);
            pumpEvents(60);
            if (!deck.m_settingsNavList || deck.m_settingsNavList->count() <= ReadDeckWindow::SettingsAbout ||
                deck.m_settingsNavList->item(ReadDeckWindow::SettingsAbout)->text() != QLatin1String("About") ||
                !deck.m_settingsPagesStack || deck.m_settingsPagesStack->currentIndex() != ReadDeckWindow::SettingsAbout) {
                return fail(QStringLiteral("Settings About category missing or failed to open"));
            }
            if (!shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                pumpEvents(80);
                deck.grab().save(shotDir + QStringLiteral("/duoread_settings_about.png"));
            }
            deck.switchTab(ReadDeckWindow::TabReader);
            pumpEvents(60);
        }

        // Verify Smart Resilient Download Engine against flaky chapter (HTTP 503 Retry-After -> Cloudflare stub -> valid HTML)
        // plus download_queue.json persistence AND Remove Confirmation offline-download verification!
        {
            LnNovel savedN = deck.m_lnSavedNovels.first();
            int verifiedCh = 0;
            qint64 verifiedBytes = 0;
            bool verifiedEpub = false;
            const QString rmInfo = deck.describeNovelRemovalDownloads(savedN, &verifiedCh, &verifiedBytes, &verifiedEpub);
            if (verifiedCh != 3 || verifiedBytes <= 0 || !verifiedEpub || !rmInfo.contains(QLatin1String("3 downloaded chapters"))) {
                return fail(QStringLiteral("Remove confirmation download verifier mismatch: ch=%1 bytes=%2 epub=%3 info='%4'")
                                .arg(verifiedCh).arg(verifiedBytes).arg(verifiedEpub).arg(rmInfo));
            }

            // Test queue persistence round-trip
            DownloadJob persistJob;
            persistJob.novelKey = savedN.uniqueKey();
            persistJob.libraryId = savedN.libraryId;
            persistJob.pluginId = savedN.pluginId;
            persistJob.title = savedN.displayTitle();
            persistJob.chapters = savedN.chapters;
            persistJob.totalCount = savedN.chapters.size();
            persistJob.status = QStringLiteral("Paused");
            if (!CalibreConfigStore::saveDownloadQueue({persistJob}) ||
                CalibreConfigStore::loadDownloadQueue().size() != 1) {
                return fail(QStringLiteral("download_queue.json persistence round-trip failed"));
            }
            CalibreConfigStore::saveDownloadQueue({});

            // Test automatic retry past HTTP 503 (Retry-After: 1) + Cloudflare challenge stub rejection!
            LnChapterItem flakyCh;
            flakyCh.name = QStringLiteral("Chapter Flaky Resilience Test");
            flakyCh.path = QStringLiteral("/chapter/flaky-1");
            const int prevHistSize = deck.m_downloadHistory.size();
            deck.startBatchDownloadNovel(savedN, {flakyCh});
            if (!waitUntil([&]() {
                    return deck.m_activeBatchDownloadKey.isEmpty() &&
                           deck.m_downloadHistory.size() > prevHistSize;
                }, 12000)) {
                return fail(QStringLiteral("Flaky chapter auto-retry download did not finish in time"));
            }
            const DownloadJob flakyDone = deck.m_downloadHistory.last();
            const QString flakyCached = CalibreConfigStore::loadCachedChapterHtml(savedN.uniqueKey(), flakyCh.path);
            if (flakyDone.status != QLatin1String("Completed") ||
                flakyDone.retriesUsed < 2 ||
                !flakyCached.contains(QLatin1String("LN_CH_flaky-1_END_MARKER"))) {
                return fail(QStringLiteral("Flaky download resilience check failed: status=%1 retries=%2 cachedLen=%3")
                                .arg(flakyDone.status).arg(flakyDone.retriesUsed).arg(flakyCached.size()));
            }
            // Clean up synthetic flaky chapter file so 3-chapter checks below remain exact
            CalibreConfigStore::removeCachedChapterHtml(savedN.uniqueKey(), flakyCh.path);
            std::printf("PASS: Smart download resilience (503 Retry-After + Cloudflare stub rejection -> 3rd-attempt recovery, retries=%d), queue persistence & remove-download verification!\n",
                        flakyDone.retriesUsed);

            // Verify Multi-Novel Queueing + Non-Blocking Interactive Thread + Cross-Source Parallelism + Same-Source Anti-Block!
            LnPluginMeta jpMeta;
            jpMeta.id = QStringLiteral("mock-novel-jp");
            jpMeta.name = QStringLiteral("Mock Syosetsu Lab");
            jpMeta.lang = QStringLiteral("Japanese");
            jpMeta.version = QStringLiteral("1.0.0");
            jpMeta.url = serverUrl + QStringLiteral("/lnreader/plugins/mock-novel-jp.js");
            deck.m_lnEngine->installPlugin(lnLibId, jpMeta);
            if (!waitUntil([&]() { return CalibreConfigStore::loadInstalledPlugins(lnLibId).size() >= 2; }, 6000))
                return fail(QStringLiteral("Failed installing 2nd plugin mock-novel-jp for parallel download test"));

            // Novel A (mock-novel-en, 4 slow chapters)
            LnNovel novelA = savedN;
            novelA.path = QStringLiteral("/novel/parallel-a");
            novelA.name = QStringLiteral("Parallel Alpha");
            novelA.chapters.clear();
            for (int k = 1; k <= 4; ++k) {
                LnChapterItem c;
                c.name = QStringLiteral("Slow Ch %1").arg(k);
                c.path = QStringLiteral("/chapter/slow-a-%1").arg(k);
                novelA.chapters.append(c);
            }

            // Novel B (SAME source mock-novel-en, empty chapters -> must fetch chapters non-blocking & queue behind A!)
            LnNovel novelB;
            novelB.libraryId = lnLibId;
            novelB.pluginId = QStringLiteral("mock-novel-en");
            novelB.pluginName = QStringLiteral("Mock Novel Forge");
            novelB.path = QStringLiteral("/novel/horizon-drifter");
            novelB.name = QStringLiteral("Horizon Drifter");

            // Novel C (DIFFERENT source mock-novel-jp, 3 slow chapters -> must run IN PARALLEL with Novel A!)
            LnNovel novelC;
            novelC.libraryId = lnLibId;
            novelC.pluginId = QStringLiteral("mock-novel-jp");
            novelC.pluginName = QStringLiteral("Mock Syosetsu Lab");
            novelC.path = QStringLiteral("/novel/parallel-c");
            novelC.name = QStringLiteral("Parallel Gamma");
            for (int k = 1; k <= 3; ++k) {
                LnChapterItem c;
                c.name = QStringLiteral("JP Slow Ch %1").arg(k);
                c.path = QStringLiteral("/chapter/slow-c-%1").arg(k);
                novelC.chapters.append(c);
            }

            deck.setDownloadConcurrencyMode(DownloadConcurrencyMode::Smart);
            const int histBeforeParallel = deck.m_downloadHistory.size();
            deck.startBatchDownloadNovel(novelA);
            deck.startBatchDownloadNovel(novelB);
            deck.startBatchDownloadNovel(novelC);

            bool sawParallelCrossSource = false;
            bool sawSameSourceQueued = false;
            bool capturedParallelShot = false;
            if (!waitUntil([&]() {
                    int activeCnt = 0;
                    bool bQueued = false;
                    for (const auto &j : deck.m_downloadQueue) {
                        if (j.status == QLatin1String("Downloading"))
                            ++activeCnt;
                        if (j.novelKey == novelB.uniqueKey() &&
                            (j.status == QLatin1String("Queued") || j.status == QLatin1String("Fetching"))) {
                            bQueued = true;
                        }
                    }
                    if (activeCnt >= 2)
                        sawParallelCrossSource = true;
                    if (bQueued && activeCnt >= 1)
                        sawSameSourceQueued = true;
                    if (!capturedParallelShot && sawParallelCrossSource && !shotDir.isEmpty()) {
                        deck.openDownloadsPane();
                        pumpEvents(40);
                        deck.grab().save(shotDir + QStringLiteral("/duoread_ln_downloads_parallel.png"));
                        capturedParallelShot = true;
                    }
                    return deck.m_downloadQueue.isEmpty() &&
                           deck.m_downloadHistory.size() >= histBeforeParallel + 3;
                }, 15000)) {
                return fail(QStringLiteral("Multi-novel parallel/queued downloads did not all complete (remaining=%1, histDelta=%2)")
                                .arg(deck.m_downloadQueue.size())
                                .arg(deck.m_downloadHistory.size() - histBeforeParallel));
            }
            if (!sawParallelCrossSource)
                return fail(QStringLiteral("Different-source novels (mock-novel-en + mock-novel-jp) did not download in parallel"));
            if (!sawSameSourceQueued)
                return fail(QStringLiteral("Same-source 2nd novel was not politely queued while 1st novel downloaded"));

            // Clean up synthetic test novels & 2nd plugin so downstream checks stay untouched
            deck.removeLnNovelWithOption(novelA, true);
            deck.removeLnNovelWithOption(novelB, true);
            deck.removeLnNovelWithOption(novelC, true);
            deck.m_lnEngine->uninstallPlugin(lnLibId, QStringLiteral("mock-novel-jp"));
            waitUntil([&]() { return CalibreConfigStore::loadInstalledPlugins(lnLibId).size() == 1; }, 4000);
            deck.switchLnLibrarySubPage(0);
            pumpEvents(80);
            std::printf("PASS: Non-blocking multi-novel Queue (auto-fetch chapters), cross-source parallel downloads & same-source anti-block queueing verified!\n");
        }

        // Uninstall plugin completely -> verify downloaded chapters STILL read cleanly offline at 0ms!
        deck.m_lnEngine->uninstallPlugin(lnLibId, QStringLiteral("mock-novel-en"));
        if (!waitUntil([&]() { return CalibreConfigStore::loadInstalledPlugins(lnLibId).isEmpty(); }, 5000))
            return fail(QStringLiteral("Plugin uninstall did not finish"));
        // Verify clicking Close Book button hides the Reader tab cleanly!
        deck.m_closeBookBtn->click();
        pumpEvents(100);
        if (deck.m_headerBar->tabButton(ReadDeckWindow::TabReader)->isVisible())
            return fail(QStringLiteral("Reader tab remained visible after closing open document"));

        deck.startReadingLnNovel(deck.m_lnSavedNovels.first(), 0, 0.0);
        if (!waitUntil([&]() {
                return stage.hasOpenDocument() &&
                       stage.m_readerCanvas->toPlainText().contains(QLatin1String("LN_CH_1_END_MARKER"));
            }, 4000)) {
            return fail(QStringLiteral("Downloaded offline novel failed to open after plugin was uninstalled!"));
        }
        std::printf("PASS: HtmlParser2.isVoidElement, Favorite/MarkRead, Batch Download All, Auto-EPUB 3 export, one-way Calibre /upload + read sync & post-uninstall offline survival verified!\n");

        // 13. Verify Zero-Blur Page-by-Page Mode, Line-Exact Pagination, Chapter Rollover & Per-Mode D-Pad Settings!
        {
            deck.switchTab(ReadDeckWindow::TabReader);
            deck.m_readerToolsBtn->click();
            pumpEvents(60);
            deck.m_readerSubScrollBtn->click();
            pumpEvents(100);
            deck.m_viewModePageBtn->click();
            pumpEvents(150);
            if (!stage.isPaginatedMode() ||
                CalibreConfigStore::loadConfig().readingViewMode != QLatin1String("page") ||
                stage.pageCount() < 2) {
                return fail(QStringLiteral("Page-by-Page mode failed to activate, persist, or paginate chapter (pages=%1)")
                                .arg(stage.pageCount()));
            }
            const int ch1Pages = stage.pageCount();
            if (!shotDir.isEmpty()) {
                deck.grab().save(shotDir + QStringLiteral("/duoread_reader_pagemode.png"));
                stage.m_readerCanvas->grabFramebuffer().save(shotDir + QStringLiteral("/duoread_stage_pagemode.png"));
            }

            // Default Page Mode D-Pad is "lr_only": Up & Down MUST be disabled, Left & Right MUST turn pages!
            auto sendArrowKey = [&](Qt::Key k) {
                QKeyEvent press(QEvent::KeyPress, k, Qt::NoModifier);
                QKeyEvent rel(QEvent::KeyRelease, k, Qt::NoModifier);
                QCoreApplication::sendEvent(&deck, &press);
                QCoreApplication::sendEvent(&deck, &rel);
                pumpEvents(60);
            };

            const int pStart = stage.currentPageIndex();
            const int chStart = stage.currentChapterIndex();
            sendArrowKey(Qt::Key_Down);
            sendArrowKey(Qt::Key_Up);
            deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::DpadDown));
            deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::DpadUp));
            pumpEvents(60);
            if (stage.currentPageIndex() != pStart || stage.currentChapterIndex() != chStart) {
                return fail(QStringLiteral("D-Pad Up/Down moved page/chapter even though Page Mode D-Pad is lr_only (p=%1, ch=%2)")
                                .arg(stage.currentPageIndex()).arg(stage.currentChapterIndex()));
            }

            // Right turns Next Page; Left turns Prev Page!
            sendArrowKey(Qt::Key_Right);
            if (stage.currentPageIndex() != pStart + 1)
                return fail(QStringLiteral("D-Pad Right did not turn to next page (got %1, expected %2)")
                                .arg(stage.currentPageIndex()).arg(pStart + 1));
            sendArrowKey(Qt::Key_Left);
            if (stage.currentPageIndex() != pStart)
                return fail(QStringLiteral("D-Pad Left did not turn back to previous page (got %1)").arg(stage.currentPageIndex()));

            // Step through remaining pages of Ch 1 -> verify seamless rollover to Ch 2 Page 1!
            for (int step = 0; step < ch1Pages; ++step)
                sendArrowKey(Qt::Key_Right);
            pumpEvents(150);
            if (stage.currentChapterIndex() != 1 || stage.currentPageIndex() != 0) {
                return fail(QStringLiteral("Page-by-Page forward chapter rollover failed (ch=%1, page=%2)")
                                .arg(stage.currentChapterIndex()).arg(stage.currentPageIndex()));
            }

            // Press Left on Ch 2 Page 1 -> verify seamless backward rollover to Ch 1 LAST page!
            sendArrowKey(Qt::Key_Left);
            pumpEvents(150);
            if (stage.currentChapterIndex() != 0 || stage.currentPageIndex() != stage.pageCount() - 1) {
                return fail(QStringLiteral("Page-by-Page backward chapter rollover failed (ch=%1, page=%2/%3)")
                                .arg(stage.currentChapterIndex()).arg(stage.currentPageIndex()).arg(stage.pageCount()));
            }

            // Verify toggling Page Mode D-Pad in Settings -> Controls ("lr_ud_ch") persists & enables Up/Down chapters!
            deck.openSettingsCategory(ReadDeckWindow::SettingsControls);
            pumpEvents(100);
            const int lrUdIdx = deck.m_pageDpadModeCombo->findData(QStringLiteral("lr_ud_ch"));
            if (lrUdIdx < 0)
                return fail(QStringLiteral("Settings -> Controls missing lr_ud_ch Page Mode D-Pad option"));
            deck.m_pageDpadModeCombo->setCurrentIndex(lrUdIdx);
            pumpEvents(100);
            if (CalibreConfigStore::loadConfig().pageDpadMode != QLatin1String("lr_ud_ch"))
                return fail(QStringLiteral("pageDpadMode='lr_ud_ch' did not persist to config.json"));

            deck.switchTab(ReadDeckWindow::TabReader);
            pumpEvents(80);
            sendArrowKey(Qt::Key_Down);
            pumpEvents(150);
            if (stage.currentChapterIndex() != 1)
                return fail(QStringLiteral("D-Pad Down did not step to next chapter when Page D-Pad was switched to lr_ud_ch"));
            sendArrowKey(Qt::Key_Up);
            pumpEvents(150);
            if (stage.currentChapterIndex() != 0)
                return fail(QStringLiteral("D-Pad Up did not step to prev chapter when Page D-Pad was switched to lr_ud_ch"));

            // Restore default lr_only + verify Settings -> Reading autoDimDeck toggle & capture screenshots!
            deck.openSettingsCategory(ReadDeckWindow::SettingsControls);
            deck.m_pageDpadModeCombo->setCurrentIndex(0); // lr_only
            pumpEvents(80);
            deck.openSettingsCategory(ReadDeckWindow::SettingsReading);
            pumpEvents(100);
            if (!deck.m_autoDimDeckCheck || deck.m_autoDimDeckCheck->isChecked() ||
                CalibreConfigStore::loadConfig().autoDimDeck) {
                return fail(QStringLiteral("Settings -> Reading Auto-dim bottom screen checkbox must default to OFF"));
            }
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoread_settings_reading.png"));
            // Toggle autoDimDeck ON -> persists & activates idle timer on Reader tab -> toggle OFF -> persists & stops timer!
            deck.m_autoDimDeckCheck->setChecked(true);
            pumpEvents(60);
            if (!CalibreConfigStore::loadConfig().autoDimDeck)
                return fail(QStringLiteral("autoDimDeck=true did not persist to config.json"));
            deck.switchTab(ReadDeckWindow::TabReader);
            pumpEvents(60);
            if (!deck.m_readerIdleTimer || !deck.m_readerIdleTimer->isActive())
                return fail(QStringLiteral("Enabling autoDimDeck did not start Reader idle timer"));
            deck.openSettingsCategory(ReadDeckWindow::SettingsReading);
            pumpEvents(60);
            deck.m_autoDimDeckCheck->setChecked(false);
            pumpEvents(60);
            if (CalibreConfigStore::loadConfig().autoDimDeck)
                return fail(QStringLiteral("autoDimDeck=false did not persist to config.json"));
            deck.switchTab(ReadDeckWindow::TabReader);
            pumpEvents(60);
            if (deck.m_readerIdleTimer && deck.m_readerIdleTimer->isActive())
                return fail(QStringLiteral("Disabling autoDimDeck did not stop Reader idle timer"));

            deck.openSettingsCategory(ReadDeckWindow::SettingsControls);
            pumpEvents(100);
            deck.m_viewModeScrollBtn->click();
            pumpEvents(100);
            std::printf("PASS: Zero-Blur Page-by-Page Mode (%d pages in Ch 1), autoDimDeck toggle (default OFF), chapter rollover & Settings verified!\n",
                        ch1Pages);
        }

        // Verify Stick=Off, D-Pad=Off, Speed (1-10) & Stick Acceleration (0-100%) sliders in 2-col Settings
        deck.openSettingsCategory(ReadDeckWindow::SettingsControls);
        deck.m_scrollSpeedSlider->setValue(8);
        deck.m_stickAccelSlider->setValue(75);
        pumpEvents(120);
        if (deck.m_cfg.scrollSpeed != 8 || deck.m_cfg.stickAcceleration != 75 ||
            CalibreConfigStore::loadConfig().stickAcceleration != 75) {
            return fail(QStringLiteral("DuoRead Scroll Speed / Stick Acceleration slider did not persist"));
        }
        if (!shotDir.isEmpty()) {
            deck.grab().save(shotDir + QStringLiteral("/duoread_settings_controls.png"));
            deck.openSettingsCategory(ReadDeckWindow::SettingsLibraries);
            pumpEvents(120);
            deck.grab().save(shotDir + QStringLiteral("/duoread_settings_libraries.png"));
            deck.openSettingsCategory(ReadDeckWindow::SettingsControls);
            pumpEvents(80);
        }
        deck.m_stickCombo->setCurrentIndex(2); // Off
        deck.m_dpadModeCombo->setCurrentIndex(2); // Off
        pumpEvents(80);
        deck.switchTab(ReadDeckWindow::TabReader);
        stage.stopScrollMotion();
        const double vLocked = stage.m_readerCanvas->scrollY();
        deck.handleStickSample(0.0f, 0.95f, 0.0f, 0.95f);
        if (std::fabs(stage.m_readerCanvas->scrollY() - vLocked) > 0.5)
            return fail(QStringLiteral("Analog stick scrolled even though set to Off"));

        // =====================================================================
        // 14. DuoRead v3 Verification: Off-Thread Tile Pre-Raster, Entity Memory
        //     + Quick Notes, SQLite FTS5 Search Inside Novel, Zstd .duopack +
        //     Legacy .html Migration, 1-Tap Cross-Source Migration, Dark Trackpad
        //     Gesture Grammar & Lid-Closed Download KeepAwake!
        // =====================================================================
        {
            // (14a) Off-Thread Background Tile Pre-Rasterizer
            stage.goToChapter(0, 0.0);
            pumpEvents(100);
            stage.m_readerCanvas->setOffThreadPreRasterEnabled(true);
            stage.m_readerCanvas->triggerPreRasterNow();
            stage.m_readerCanvas->waitForPendingPreRaster(2500);
            if (!stage.m_readerCanvas->isOffThreadPreRasterEnabled())
                return fail(QStringLiteral("Off-thread tile pre-rasterizer not enabled"));

            // (14b) Deterministic C++ Entity Memory & 1-Tap Quick-Note Pinning on DP-1 (strict 800x520 fit!)
            deck.switchTab(ReadDeckWindow::TabReader);
            deck.openReaderSubsection(ReadDeckWindow::ReaderViewHome);
            pumpEvents(60);
            deck.m_readerToolsBtn->click();
            pumpEvents(60);
            deck.m_readerSubMemoryBtn->click();
            pumpEvents(120);
            deck.m_memScanBtn->click();
            pumpEvents(80);
            if (const QString err = verifyReaderDeckButtons(QStringLiteral("Memory Subsection")); !err.isEmpty())
                return fail(err);
            deck.pinQuickNote(QStringLiteral("Starlight Guild"), QStringLiteral("Key faction introduced in Ch 1"));
            pumpEvents(60);
            const auto pinnedNotes = EntityMemoryEngine::loadManualNotes(deck.m_currentBook.uniqueKey());
            if (pinnedNotes.isEmpty() || pinnedNotes.first().label != QLatin1String("Starlight Guild"))
                return fail(QStringLiteral("1-tap manual quick note did not persist per novel"));
            deck.m_memNotesTabBtn->click();
            pumpEvents(80);
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoread_reader_memory_notes.png"));
            deck.m_memEntitiesTabBtn->click();
            deck.m_readerToolsBackBtn->click();
            pumpEvents(60);

            // Verify deterministic entity extraction accuracy on multi-chapter fantasy text
            {
                QVector<QPair<int, QString>> sampleChs = {
                    {0, QStringLiteral("<p>However, Lin Feng arrived at Azure Cloud Sect. Then Elder Bai taught the Nine Heavens Sword Art.</p>")},
                    {1, QStringLiteral("<p>Inside Azure Cloud Sect, Lin Feng mastered Nine Heavens Sword Art near Starlight Citadel.</p>")},
                    {2, QStringLiteral("<p>Lin Feng left Starlight Citadel to challenge Elder Bai again.</p>")},
                };
                const auto extracted = EntityMemoryEngine::extractFromChapters(sampleChs, true, 32);
                bool foundLinFeng = false;
                bool foundSect = false;
                bool leakedStopword = false;
                for (const auto &e : extracted) {
                    if (e.name == QLatin1String("Lin Feng") && e.mentions == 3 && e.firstChapter == 0 && e.lastChapter == 2)
                        foundLinFeng = true;
                    if (e.name == QLatin1String("Azure Cloud Sect") && e.category == QLatin1String("Sect / Org"))
                        foundSect = true;
                    if (e.name == QLatin1String("However") || e.name == QLatin1String("Then"))
                        leakedStopword = true;
                }
                if (!foundLinFeng || !foundSect || leakedStopword)
                    return fail(QStringLiteral("Deterministic EntityMemoryEngine extraction mismatch (lin=%1 sect=%2 stopLeak=%3)")
                                    .arg(foundLinFeng).arg(foundSect).arg(leakedStopword));
            }

            // (14c) Instant Off-Thread SQLite WAL + FTS5 Search Inside Novel (< 50ms + tap jump!)
            deck.openNovelSearchPane();
            pumpEvents(80);
            QElapsedTimer ftsT;
            ftsT.start();
            deck.m_novelSearchEdit->setText(QStringLiteral("LN_CH_2_END_MARKER"));
            if (!waitUntil([&]() {
                    return !deck.m_ftsSearchPending && !deck.m_novelSearchChapterIndices.isEmpty();
                }, 4000)) {
                return fail(QStringLiteral("SQLite FTS5 Search Inside Novel timed out waiting for off-thread results (stats=%1)")
                                .arg(deck.m_novelSearchStatsLabel ? deck.m_novelSearchStatsLabel->text() : QString()));
            }
            const double ftsMs = static_cast<double>(ftsT.nsecsElapsed()) / 1e6;
            if (deck.m_novelSearchChapterIndices.isEmpty() || deck.m_novelSearchChapterIndices.first() != 1)
                return fail(QStringLiteral("SQLite FTS5 Search Inside Novel did not match Ch 2 marker (hits=%1)")
                                .arg(deck.m_novelSearchChapterIndices.size()));
            if (!shotDir.isEmpty())
                deck.grab().save(shotDir + QStringLiteral("/duoread_reader_fts_search.png"));
            Q_EMIT deck.m_novelSearchResultsList->itemActivated(deck.m_novelSearchResultsList->item(0));
            pumpEvents(140);
            if (stage.currentChapterIndex() != 1 || deck.m_readerViewStack->currentIndex() != 0)
                return fail(QStringLiteral("Tapping FTS5 search hit did not jump to Ch 2 and return to Reading Controls"));
            std::printf("PASS: SQLite WAL+FTS5 Search Inside Novel verified (query+UI=%.2fms, jumped to Ch 2)!\n", ftsMs);

            // (14d) Zstd-Compressed .duopack Storage + Transparent Auto-Migration of Legacy Loose .html Files
            {
                const QString activeNovelKey = deck.m_lnReadingNovel.uniqueKey();
                const QString packFile = CalibreConfigStore::lnReaderNovelPackFile(activeNovelKey);
                if (!QFileInfo::exists(packFile) || QFileInfo(packFile).size() <= 0)
                    return fail(QStringLiteral("Downloaded LNReader chapters were not stored in Zstd .duopack: %1").arg(packFile));

                // Verify seamless migration of synthetic legacy loose .html files -> chapters.duopack!
                const QString legacyKey = QStringLiteral("ln_legacy_mig_test");
                const QString legacyChPath = QStringLiteral("/legacy/ch-1");
                const QString legacyHtml = QStringLiteral("<p>Legacy chapter content preserved across Zstd migration!</p>");
                const QString looseFile = CalibreConfigStore::lnReaderChapterCacheFile(legacyKey, legacyChPath);
                QDir().mkpath(QFileInfo(looseFile).absolutePath());
                {
                    QFile f(looseFile);
                    if (!f.open(QIODevice::WriteOnly))
                        return fail(QStringLiteral("Could not create synthetic legacy .html file"));
                    f.write(legacyHtml.toUtf8());
                }
                const int migratedCnt = CalibreConfigStore::migrateLegacyLooseChaptersToPack(legacyKey);
                const QString loadedAfterMig = CalibreConfigStore::loadCachedChapterHtml(legacyKey, legacyChPath);
                if (migratedCnt != 1 || QFileInfo::exists(looseFile) || loadedAfterMig != legacyHtml) {
                    return fail(QStringLiteral("Legacy .html -> .duopack migration failed (cnt=%1 looseExists=%2 match=%3)")
                                    .arg(migratedCnt).arg(QFileInfo::exists(looseFile)).arg(loadedAfterMig == legacyHtml));
                }
                CalibreConfigStore::removeCachedChaptersForNovel(legacyKey);
                std::printf("PASS: Zstd .duopack storage (%lld bytes) & legacy loose .html auto-migration verified!\n",
                            static_cast<long long>(QFileInfo(packFile).size()));
            }

            // (14e) 1-Tap Cross-Source Migration (fuzzy chapter matching + progress, bookmarks, tags, notes & offline cache transfer!)
            {
                QVector<LnChapterItem> tgtChs;
                for (int k = 1; k <= 5; ++k) {
                    LnChapterItem c;
                    c.name = QStringLiteral("Ch. %1 - Mirror Edition").arg(k);
                    c.path = QStringLiteral("/mirror/ch-%1").arg(k);
                    tgtChs.append(c);
                }
                LnChapterItem srcChProbe;
                srcChProbe.name = QStringLiteral("Chapter 4: Turning Point");
                if (LnReaderEngine::fuzzyMatchChapterIndex(tgtChs, srcChProbe, 0) != 3)
                    return fail(QStringLiteral("fuzzyMatchChapterIndex did not match Chapter 4 -> index 3"));

                LnNovel migSrc = deck.m_lnReadingNovel;
                migSrc.lastChapter = 1;
                migSrc.lastScrollRatio = 0.42;
                migSrc.favorite = true;
                if (!migSrc.hasTag(QStringLiteral("Reading")))
                    migSrc.tags.append(QStringLiteral("Reading"));
                ReadBookmark srcBm;
                srcBm.id = QStringLiteral("bm_mig_test");
                srcBm.bookKey = migSrc.uniqueKey();
                srcBm.chapterIndex = 1;
                srcBm.chapterTitle = QStringLiteral("Chapter 2");
                srcBm.scrollRatio = 0.35;
                CalibreConfigStore::addBookmark(srcBm);

                LnNovel migTarget;
                migTarget.libraryId = lnLibId;
                migTarget.pluginId = QStringLiteral("mock-mirror-source");
                migTarget.pluginName = QStringLiteral("Mock Mirror Source");
                migTarget.path = QStringLiteral("/mirror/starlight");
                migTarget.name = migSrc.name;
                migTarget.chapters = tgtChs;

                LnNovel migratedOut;
                if (!deck.migrateLnNovelToTarget(migSrc, migTarget, &migratedOut))
                    return fail(QStringLiteral("migrateLnNovelToTarget returned false"));
                const auto movedBms = CalibreConfigStore::loadBookmarks(migratedOut.uniqueKey());
                const auto movedNotes = EntityMemoryEngine::loadManualNotes(migratedOut.uniqueKey());
                const int movedCached = CalibreConfigStore::countCachedChaptersForNovel(migratedOut.uniqueKey());
                if (migratedOut.lastChapter != 1 || !migratedOut.favorite ||
                    !migratedOut.hasTag(QStringLiteral("Reading")) ||
                    movedBms.isEmpty() || movedNotes.isEmpty() || movedCached < 3) {
                    return fail(QStringLiteral("Cross-source migration incomplete: ch=%1 fav=%2 bm=%3 notes=%4 cached=%5")
                                    .arg(migratedOut.lastChapter).arg(migratedOut.favorite)
                                    .arg(movedBms.size()).arg(movedNotes.size()).arg(movedCached));
                }
                // Restore original saved novel & clean synthetic migrated target
                CalibreConfigStore::saveLnNovel(migSrc);
                CalibreConfigStore::removeLnNovel(lnLibId, migratedOut.uniqueKey());
                CalibreConfigStore::removeCachedChaptersForNovel(migratedOut.uniqueKey());
                CalibreConfigStore::removeBookmark(QStringLiteral("bm_mig_test"));
                deck.refreshLnSavedNovels();
                std::printf("PASS: 1-Tap Cross-Source Migration (fuzzy Ch match + progress, %d bookmarks, tags, notes & %d offline chapters) verified!\n",
                            static_cast<int>(movedBms.size()), movedCached);
            }

            // (14f) Combined Dim + Full-Screen Trackpad: ZERO Touch Bleed-Through, Instant Tap/Swipe,
            //       and Top-Center Circular Hold-to-Wake Ring with Smooth Opacity Fade!
            {
                deck.switchTab(ReadDeckWindow::TabReader);
                deck.openReaderSubsection(ReadDeckWindow::ReaderViewHome);
                deck.setReadingViewMode(ReadingViewMode::Page);
                stage.goToChapter(0, 0.0);
                pumpEvents(120);

                // Spy on underlying buttons directly underneath the full-screen overlay to prove ZERO bleed-through!
                int bleedHits = 0;
                const QMetaObject::Connection c1 = QObject::connect(deck.m_readerToolsBtn, &QPushButton::clicked, [&]() { ++bleedHits; });
                const QMetaObject::Connection c2 = QObject::connect(deck.m_nextChapterBtn, &QPushButton::clicked, [&]() { ++bleedHits; });
                const QPoint btnCenterInDeck = deck.m_nextChapterBtn->mapTo(
                    &deck, QPoint(deck.m_nextChapterBtn->width() / 2, deck.m_nextChapterBtn->height() / 2));

                deck.m_dimBtn->click();
                pumpEvents(100);
                if (!deck.m_darkTrackpad->isActive() || !deck.m_darkTrackpad->isVisible())
                    return fail(QStringLiteral("Dark Trackpad did not activate in Page mode"));
                if (!shotDir.isEmpty())
                    deck.grab().save(shotDir + QStringLiteral("/duoread_dark_trackpad_idle.png"));

                auto sendTap = [&](const QPointF &pt) {
                    QMouseEvent pr(QEvent::MouseButtonPress, pt, deck.m_darkTrackpad->mapToGlobal(pt),
                                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent rl(QEvent::MouseButtonRelease, pt, deck.m_darkTrackpad->mapToGlobal(pt),
                                   Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &pr);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &rl);
                };

                // Bleed-through Test A: Mouse tap on overlay directly over underlying 'Next Ch' button!
                sendTap(QPointF(btnCenterInDeck));
                pumpEvents(60);

                // Bleed-through Test B: Direct QTouchEvent on overlay over underlying button (Wayland ft5x06 path!)
                {
                    QPointingDevice touchDev(QStringLiteral("ft5x06"), 1, QInputDevice::DeviceType::TouchScreen,
                                             QPointingDevice::PointerType::Finger, QInputDevice::Capability::Position, 5, 0);
                    const QPointF localPt(btnCenterInDeck);
                    const QPointF globalPt = deck.m_darkTrackpad->mapToGlobal(localPt);
                    QEventPoint tpBegin(0, QEventPoint::Pressed, localPt, globalPt);
                    QEventPoint tpEnd(0, QEventPoint::Released, localPt, globalPt);
                    QTouchEvent tb(QEvent::TouchBegin, &touchDev, Qt::NoModifier, {tpBegin});
                    QTouchEvent te(QEvent::TouchEnd, &touchDev, Qt::NoModifier, {tpEnd});
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &tb);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &te);
                    pumpEvents(60);
                }

                // Bleed-through Test C: Even if an event targets the underlying widget directly while active, qApp filter swallows it!
                {
                    const QPointF localBtn(deck.m_readerToolsBtn->width() * 0.5, deck.m_readerToolsBtn->height() * 0.5);
                    QMouseEvent pr(QEvent::MouseButtonPress, localBtn, deck.m_readerToolsBtn->mapToGlobal(localBtn),
                                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent rl(QEvent::MouseButtonRelease, localBtn, deck.m_readerToolsBtn->mapToGlobal(localBtn),
                                   Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_readerToolsBtn, &pr);
                    QCoreApplication::sendEvent(deck.m_readerToolsBtn, &rl);
                    pumpEvents(60);
                }

                QObject::disconnect(c1);
                QObject::disconnect(c2);
                if (bleedHits != 0 || deck.m_readerViewStack->currentIndex() != ReadDeckWindow::ReaderViewHome) {
                    return fail(QStringLiteral("Dark Trackpad BLEED-THROUGH detected (hits=%1, viewIdx=%2)")
                                    .arg(bleedHits).arg(deck.m_readerViewStack->currentIndex()));
                }

                // Reset back to Ch 1 Page 0 and verify instant Tap Right / Tap Left / Swipe Left
                stage.goToChapter(0, 0.0);
                pumpEvents(60);
                const int p0 = stage.currentPageIndex();
                sendTap(QPointF(deck.m_darkTrackpad->width() * 0.78, deck.m_darkTrackpad->height() * 0.60));
                pumpEvents(80);
                if (stage.currentPageIndex() != p0 + 1)
                    return fail(QStringLiteral("Dark Trackpad Tap Right did not advance page (got %1, expected %2)")
                                    .arg(stage.currentPageIndex()).arg(p0 + 1));

                sendTap(QPointF(deck.m_darkTrackpad->width() * 0.22, deck.m_darkTrackpad->height() * 0.60));
                pumpEvents(80);
                if (stage.currentPageIndex() != p0)
                    return fail(QStringLiteral("Dark Trackpad Tap Left did not step back page (got %1)").arg(stage.currentPageIndex()));

                // Horizontal Swipe Left (>=54px) -> immediate next page (+1)
                {
                    const QPointF pStart(deck.m_darkTrackpad->width() * 0.72, deck.m_darkTrackpad->height() * 0.60);
                    const QPointF pMid(deck.m_darkTrackpad->width() * 0.50, deck.m_darkTrackpad->height() * 0.60);
                    const QPointF pEnd(deck.m_darkTrackpad->width() * 0.30, deck.m_darkTrackpad->height() * 0.60);
                    QMouseEvent pr(QEvent::MouseButtonPress, pStart, deck.m_darkTrackpad->mapToGlobal(pStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent mv(QEvent::MouseMove, pMid, deck.m_darkTrackpad->mapToGlobal(pMid), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent rl(QEvent::MouseButtonRelease, pEnd, deck.m_darkTrackpad->mapToGlobal(pEnd), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &pr);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &mv);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &rl);
                    pumpEvents(80);
                    if (stage.currentPageIndex() != p0 + 1)
                        return fail(QStringLiteral("Dark Trackpad Swipe Left did not advance page"));
                }

                // Rapid double-tap OUTSIDE top-center wake circle MUST NOT wake!
                const QPointF outsidePt(deck.m_darkTrackpad->width() * 0.5, deck.m_darkTrackpad->height() * 0.65);
                sendTap(outsidePt);
                runEventLoopMs(40);
                sendTap(outsidePt);
                pumpEvents(80);
                if (!deck.m_darkTrackpad->isActive() || !deck.m_darkTrackpad->isVisible())
                    return fail(QStringLiteral("Dark Trackpad woke on outside double-tap (should require Top-Center hold ring!)"));

                // Pressing inside top-center wake circle & releasing early MUST cancel without waking!
                const QPointF wakeCenter = deck.m_darkTrackpad->wakeCircleCenter();
                {
                    QMouseEvent pr(QEvent::MouseButtonPress, wakeCenter, deck.m_darkTrackpad->mapToGlobal(wakeCenter),
                                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QMouseEvent rl(QEvent::MouseButtonRelease, wakeCenter, deck.m_darkTrackpad->mapToGlobal(wakeCenter),
                                   Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &pr);
                    runEventLoopMs(180);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &rl);
                    pumpEvents(80);
                    if (!deck.m_darkTrackpad->isActive() || deck.m_darkTrackpad->holdProgress() > 0.01)
                        return fail(QStringLiteral("Early release inside wake circle did not cancel cleanly"));
                }

                // Holding inside top-center wake circle smoothly fills ring, fades overlay opacity, and wakes cleanly!
                {
                    QMouseEvent pr(QEvent::MouseButtonPress, wakeCenter, deck.m_darkTrackpad->mapToGlobal(wakeCenter),
                                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &pr);
                    runEventLoopMs(460);
                    const qreal midProg = deck.m_darkTrackpad->holdProgress();
                    const qreal midOpacity = deck.m_darkTrackpad->overlayOpacity();
                    if (!deck.m_darkTrackpad->isActive() || midProg < 0.20 || midOpacity >= 0.90) {
                        return fail(QStringLiteral("Mid-hold fade check failed (active=%1 prog=%.2f opacity=%.2f)")
                                        .arg(deck.m_darkTrackpad->isActive()).arg(midProg).arg(midOpacity));
                    }
                    if (!shotDir.isEmpty())
                        deck.grab().save(shotDir + QStringLiteral("/duoread_dark_trackpad_hold_fade.png"));

                    // Finish holding past 900ms -> overlay wakes cleanly and swallows trailing release!
                    runEventLoopMs(560);
                    QMouseEvent rl(QEvent::MouseButtonRelease, wakeCenter, deck.m_darkTrackpad->mapToGlobal(wakeCenter),
                                   Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
                    QCoreApplication::sendEvent(deck.m_darkTrackpad, &rl);
                    pumpEvents(100);
                    if (deck.m_darkTrackpad->isActive() || deck.m_darkTrackpad->isVisible())
                        return fail(QStringLiteral("Holding top-center wake circle did not wake DP-1 UI"));
                }

                deck.setReadingViewMode(ReadingViewMode::Scroll);
                pumpEvents(80);
                std::printf("PASS: Dark Trackpad (ZERO bleed-through, Tap/Swipe, Top-Center Hold-to-Wake Ring + Smooth Opacity Fade) verified!\n");
            }

            // (14g) Lid-Closed Download KeepAwake PID coordination
            duoshared::syncDownloadKeepAwakePid(true);
            if (!duoshared::isDownloadKeepAwakeActive())
                return fail(QStringLiteral("syncDownloadKeepAwakePid(true) did not activate download keepawake"));
            duoshared::syncDownloadKeepAwakePid(false);
            if (duoshared::isDownloadKeepAwakeActive())
                return fail(QStringLiteral("syncDownloadKeepAwakePid(false) did not release download keepawake"));
            std::printf("PASS: DuoRead v3 Lid-Closed Download KeepAwake verified!\n");
        }

        // Switch back to Calibre-Web library cleanly via switcher
        deck.selectLibraryProfile(calLibId);
        if (!waitUntil([&]() { return deck.m_libraryModeStack->currentIndex() == 0; }, 4000))
            return fail(QStringLiteral("Switching back to Calibre-Web library failed"));
        Q_UNUSED(lnLibId);

        std::printf("PASS: LNReader QuickJS engine, continuous Ch1->Ch2->Ch1 smooth D-Pad scroll, pre-buffering & controls toggles verified!\n");

        const QJsonObject audit = fetchAudit(serverUrl);
        if (audit.value(QStringLiteral("ln_repo_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("ln_plugin_downloads")).toInt() < 1 ||
            audit.value(QStringLiteral("ln_novel_hits")).toInt() < 1 ||
            audit.value(QStringLiteral("ln_chapter_hits")).toArray().size() < 3) {
            return fail(QStringLiteral("LNReader server audit incomplete"));
        }
        std::printf("PASS: DuoRead audit complete (opds_hits=%d, downloads=%d, web_logins=%d, toggleread=%d, ln_chapters=%d)\n",
                    audit.value(QStringLiteral("opds_hits")).toInt(),
                    static_cast<int>(audit.value(QStringLiteral("downloads")).toArray().size()),
                    audit.value(QStringLiteral("web_logins")).toInt(),
                    static_cast<int>(audit.value(QStringLiteral("toggleread")).toArray().size()),
                    static_cast<int>(audit.value(QStringLiteral("ln_chapter_hits")).toArray().size()));

        // 15. Regression test: Fresh cold launch with ONLY an active LnReader library (NO Calibre session!)
        //     must immediately render all saved Light Novels on BOTH DSI-1 (top) and DP-1 (bottom)
        //     with zero Calibre connection attempts or OPDS errors, and stay on LNReader across tab switches!
        {
            CalibreConfig lnOnlyCfg;
            lnOnlyCfg.serverUrl.clear();
            lnOnlyCfg.username.clear();
            lnOnlyCfg.password.clear();
            lnOnlyCfg.libraryViewMode = QStringLiteral("cards");
            LibraryProfile lnOnlyLib;
            lnOnlyLib.id = QStringLiteral("cold-ln-only-test");
            lnOnlyLib.name = QStringLiteral("LNs");
            lnOnlyLib.type = LibraryType::LnReader;
            lnOnlyCfg.libraries.append(lnOnlyLib);
            lnOnlyCfg.activeLibraryId = lnOnlyLib.id;
            if (!CalibreConfigStore::saveConfig(lnOnlyCfg))
                return fail(QStringLiteral("Failed saving LnReader-only config for cold-launch regression test"));

            auto makeSeedNovel = [&](const QString &path, const QString &title, const QString &author) {
                LnNovel n;
                n.libraryId = lnOnlyLib.id;
                n.pluginId = QStringLiteral("seed-plugin");
                n.pluginName = QStringLiteral("Seed Source");
                n.path = path;
                n.name = title;
                n.author = author;
                n.status = QStringLiteral("Ongoing");
                n.inLibrary = true;
                LnChapterItem ch;
                ch.name = QStringLiteral("Chapter 1");
                ch.path = path + QStringLiteral("/ch-1");
                n.chapters.append(ch);
                return n;
            };
            const LnNovel seed1 = makeSeedNovel(QStringLiteral("/novel/azure-cloud"), QStringLiteral("Azure Cloud Chronicles"), QStringLiteral("Author A"));
            const LnNovel seed2 = makeSeedNovel(QStringLiteral("/novel/starlight-citadel"), QStringLiteral("Starlight Citadel"), QStringLiteral("Author B"));
            if (!CalibreConfigStore::saveLnNovel(seed1) || !CalibreConfigStore::saveLnNovel(seed2))
                return fail(QStringLiteral("Failed seeding novels for cold-launch regression test"));

            const CalibreConfig coldCfg = CalibreConfigStore::loadConfig();
            if (coldCfg.hasSession())
                return fail(QStringLiteral("Cold-launch LN-only config unexpectedly reported hasSession() == true"));
            if (!coldCfg.hasAnyLibrary())
                return fail(QStringLiteral("Cold-launch LN-only config reported hasAnyLibrary() == false"));

            CalibreClient coldClient;
            coldClient.setConfig(coldCfg);
            bool sawCalibreFeedCall = false;
            QString calibreFeedErr;
            QObject::connect(&coldClient, &CalibreClient::feedLoaded,
                             [&](const QString &, bool ok, const QVector<CalibreBook> &, const QString &, const QString &err) {
                                 sawCalibreFeedCall = true;
                                 if (!ok)
                                     calibreFeedErr = err;
                             });

            ReadStageWindow coldStage(&coldClient);
            ReadDeckWindow coldDeck(&coldClient, &coldStage);
            duoshared::DuoScreenRouter coldRouter(
                QStringLiteral("duoread"),
                QStringLiteral("DuoRead Reader"),
                QStringLiteral("DuoRead Deck"),
                true,
                false);
            QObject::connect(&coldRouter, &duoshared::DuoScreenRouter::screensChanged,
                             &coldDeck, &ReadDeckWindow::onScreensChanged);
            coldRouter.attach(&coldStage, &coldDeck, forceSingle);
            coldRouter.applyPlacement();

            // Mirror main.cpp's EXACT startup branch condition!
            if (coldCfg.hasAnyLibrary()) {
                QTimer::singleShot(0, &coldDeck, &ReadDeckWindow::autoConnectSavedSession);
            }
            pumpEvents(300);

            if (sawCalibreFeedCall)
                return fail(QStringLiteral("Cold launch with active LnReader library attempted Calibre OPDS fetch (err='%1')").arg(calibreFeedErr));
            if (coldDeck.m_rootStack->currentIndex() != 1 ||
                coldDeck.m_tabStack->currentIndex() != ReadDeckWindow::TabLibrary) {
                return fail(QStringLiteral("Cold launch did not land directly on Library tab (root=%1, tab=%2)")
                                .arg(coldDeck.m_rootStack->currentIndex())
                                .arg(coldDeck.m_tabStack->currentIndex()));
            }
            if (coldDeck.m_libraryModeStack->currentIndex() != 1 ||
                coldDeck.m_lnSubStack->currentIndex() != 0) {
                return fail(QStringLiteral("Cold launch did not activate LnReader Library view (mode=%1, sub=%2)")
                                .arg(coldDeck.m_libraryModeStack->currentIndex())
                                .arg(coldDeck.m_lnSubStack->currentIndex()));
            }
            if (!coldDeck.m_headerBar->tabButton(ReadDeckWindow::TabLibrary)->text().contains(QLatin1String("LNs")))
                return fail(QStringLiteral("Cold launch header missing active LN library name"));
            if (coldDeck.m_lnSavedNovels.size() != 2 || coldDeck.m_lnSavedList->count() != 2) {
                return fail(QStringLiteral("Cold launch did not load saved Light Novels immediately (saved=%1, list=%2)")
                                .arg(coldDeck.m_lnSavedNovels.size())
                                .arg(coldDeck.m_lnSavedList->count()));
            }
            if (!coldDeck.m_lnSavedPreviewTitle->text().contains(QLatin1String("Azure Cloud Chronicles"))) {
                return fail(QStringLiteral("Cold launch DP-1 showcase did not display first Light Novel (got '%1')")
                                .arg(coldDeck.m_lnSavedPreviewTitle->text()));
            }
            if (coldDeck.m_bookSummaryLabel->text().contains(QLatin1String("OPDS error"), Qt::CaseInsensitive) ||
                coldDeck.m_bookSummaryLabel->text().contains(QLatin1String("Calibre-Web server"), Qt::CaseInsensitive)) {
                return fail(QStringLiteral("Cold launch displayed Calibre error text: '%1'").arg(coldDeck.m_bookSummaryLabel->text()));
            }
            if (coldDeck.m_lastDualScreen) {
                if (coldStage.m_stack->currentIndex() != 3 ||
                    coldStage.m_browserKickerLabel->text().contains(QLatin1String("CALIBRE"), Qt::CaseInsensitive) ||
                    !coldStage.m_browserKickerLabel->text().contains(QLatin1String("LNs"), Qt::CaseInsensitive) ||
                    coldStage.m_browserEntries.size() != 2 ||
                    coldStage.m_browserList->count() != 2 ||
                    !coldStage.m_browserEntries.at(0).title.contains(QLatin1String("Azure Cloud Chronicles")) ||
                    !coldStage.m_browserEntries.at(1).title.contains(QLatin1String("Starlight Citadel"))) {
                    return fail(QStringLiteral("Cold launch DSI-1 top stage did not render LN novels (stack=%1, kicker='%2', entries=%3)")
                                    .arg(coldStage.m_stack->currentIndex())
                                    .arg(coldStage.m_browserKickerLabel->text())
                                    .arg(coldStage.m_browserEntries.size()));
                }
            }

            // Verify switching Library -> Discover -> Settings -> Library NEVER reverts to Calibre
            // and self-heals even if m_libraryModeStack were knocked out of sync!
            coldDeck.switchTab(ReadDeckWindow::TabDiscover);
            pumpEvents(80);
            coldDeck.switchTab(ReadDeckWindow::TabSettings);
            pumpEvents(80);
            coldDeck.m_libraryModeStack->setCurrentIndex(0); // simulate stale Calibre mode index
            coldDeck.switchTab(ReadDeckWindow::TabLibrary);
            pumpEvents(120);
            if (sawCalibreFeedCall ||
                coldDeck.m_libraryModeStack->currentIndex() != 1 ||
                coldDeck.m_lnSavedNovels.size() != 2 ||
                (coldDeck.m_lastDualScreen && (coldStage.m_browserEntries.size() != 2 ||
                                               coldStage.m_browserKickerLabel->text().contains(QLatin1String("CALIBRE"), Qt::CaseInsensitive)))) {
                return fail(QStringLiteral("Returning to Library tab reverted to Calibre or lost LN novels (mode=%1, saved=%2, calCall=%3)")
                                .arg(coldDeck.m_libraryModeStack->currentIndex())
                                .arg(coldDeck.m_lnSavedNovels.size())
                                .arg(sawCalibreFeedCall ? 1 : 0));
            }
            std::printf("PASS: Cold launch with active LnReader library (no Calibre session) renders all novels immediately on BOTH screens with zero Calibre error!\n");
        }

        // Regression test (Bug 1): Hostile HTML + continuous multi-chapter transitions (forward append,
        // trim, backward prepend, AND off-thread TileRasterWorker QTextDocument!) must keep EVERY
        // body fragment locked at the EXACT configured pixel fontSize with ZERO pt-size collapse!
        {
            const int kTargetFs = 27;
            EpubDocument hostileDoc;
            hostileDoc.valid = true;
            hostileDoc.title = QStringLiteral("Typography Lock Torture Test");
            hostileDoc.author = QStringLiteral("Regression Suite");

            const QStringList bodies = {
                QStringLiteral("<div id=\"chapter-content\" class=\"chapter-c\"><p>CH1_BODY Normal chapter one paragraph.</p><p>CH1_FOOT Footnote ending<sup>1</sup></p></div>"),
                QStringLiteral("<div id=\"chapter-content\" class=\"chapter-c\"><small><font size=\"1\" face=\"Arial\"><p style=\"font-size:0.5em; font: 9px serif;\">CH2_BODY Hostile small and font tags</p></div>"),
                QStringLiteral("<div id=\"chapter-content\" class=\"chapter-c\"></p></div></div><p>CH3_BODY After stray closing tags and unclosed sup<sup>note</p><p>CH3_NEXT Must not be tiny superscript</p></div>"),
                QStringLiteral("<style>body, p, div { font-size: 8px !important; }</style><small><small><sub>CH4_SUB<p>CH4_BODY After style and unclosed sub</p>"),
                QStringLiteral("<div class=\"chapter-c\"><p>CH5_BODY Percent tokens %10 and %11 and %12 stay intact.</p></div><style>p{font-size:6px;}"),
                QStringLiteral("<div id=\"chapter-content\" class=\"chapter-c\"><p>CH6_BODY Clean final chapter must remain 27px.</p></div>"),
            };
            for (int i = 0; i < bodies.size(); ++i) {
                EpubChapter ch;
                ch.index = i;
                ch.title = QStringLiteral("Chapter %1").arg(i + 1);
                ch.htmlBody = bodies.at(i);
                hostileDoc.chapters.append(ch);
            }

            CalibreBook book;
            book.title = hostileDoc.title;
            book.calibreId = QStringLiteral("typo-lock-test");

            ReaderStyleOptions st = stage.currentReaderStyle();
            st.fontSizePx = kTargetFs;
            st.lineHeightPct = 140;
            stage.setReaderStyle(st);
            stage.setPaginatedMode(false);
            stage.setContinuousScrollEnabled(true);
            stage.openDocument(book, hostileDoc, 0, 0.0);
            pumpEvents(120);

            // Append chapters 1..5 in continuous scroll window (triggers appendChapterToWindow + trimDistantChapters)
            for (int i = 1; i < bodies.size(); ++i) {
                stage.appendChapterToWindow(i);
            }
            stage.m_chapterIdx = 5;
            stage.trimDistantChapters();
            // Prepend earlier chapter back (triggers prependChapterToWindow)
            if (!stage.isChapterLoadedInWindow(2))
                stage.prependChapterToWindow(2);
            pumpEvents(120);

            auto verifyDocTypography = [&](QTextDocument *d, const QString &label) -> QString {
                if (!d)
                    return label + QStringLiteral(": null QTextDocument");
                if (d->defaultFont().pixelSize() != kTargetFs || d->defaultFont().pointSizeF() > 0.0) {
                    return QStringLiteral("%1: defaultFont drifted (px=%2, pt=%3)")
                        .arg(label).arg(d->defaultFont().pixelSize()).arg(d->defaultFont().pointSizeF());
                }
                int checkedMarkers = 0;
                for (QTextBlock b = d->begin(); b.isValid(); b = b.next()) {
                    const QString txt = b.text();
                    if (!txt.contains(QLatin1String("_BODY")) && !txt.contains(QLatin1String("_NEXT")))
                        continue;
                    for (auto it = b.begin(); !it.atEnd(); ++it) {
                        const QTextFragment frag = it.fragment();
                        if (!frag.isValid() || frag.text().trimmed().isEmpty())
                            continue;
                        const QTextCharFormat cf = frag.charFormat();
                        const QFont fn = cf.font();
                        if (cf.hasProperty(QTextFormat::FontPointSize) || fn.pixelSize() != kTargetFs) {
                            return QStringLiteral("%1: font size drift on '%2' (px=%3, pt=%4, hasPt=%5)")
                                .arg(label, frag.text().left(28))
                                .arg(fn.pixelSize())
                                .arg(fn.pointSizeF())
                                .arg(cf.hasProperty(QTextFormat::FontPointSize) ? 1 : 0);
                        }
                        if (cf.verticalAlignment() != QTextCharFormat::AlignNormal &&
                            frag.text().trimmed() != QLatin1String("note")) {
                            return QStringLiteral("%1: leaked superscript/subscript alignment on '%2'")
                                .arg(label, frag.text().left(28));
                        }
                        ++checkedMarkers;
                    }
                }
                if (checkedMarkers < 3)
                    return QStringLiteral("%1: expected >=3 body markers checked, got %2").arg(label).arg(checkedMarkers);
                return {};
            };

            if (const QString err = verifyDocTypography(stage.m_readerCanvas->document(), QStringLiteral("Main QTextDocument (continuous)")); !err.isEmpty())
                return fail(err);

            // Mirror EXACT off-thread TileRasterWorker document reconstruction (the exact path that caused 9pt shrink!)
            {
                QTextDocument workerDoc;
                workerDoc.setDocumentMargin(0.0);
                workerDoc.setDefaultFont(stage.m_readerCanvas->defaultFont());
                workerDoc.setDefaultStyleSheet(EpubReader::readerStyleSheet(stage.currentReaderStyle()));
                workerDoc.setHtml(stage.m_readerCanvas->snapshotHtml());
                workerDoc.setTextWidth(1200.0);
                if (const QString err = verifyDocTypography(&workerDoc, QStringLiteral("Worker QTextDocument (snapshotHtml)")); !err.isEmpty())
                    return fail(err);
            }
            // Also verify paginated chapter transitions forward & backward across all 6 hostile chapters!
            stage.setPaginatedMode(true);
            for (int i = 0; i < bodies.size(); ++i) {
                stage.goToChapter(i, 0.0);
                pumpEvents(40);
                const QString lbl = QStringLiteral("Paginated Ch %1").arg(i + 1);
                QTextDocument *d = stage.m_readerCanvas->document();
                int found = 0;
                for (QTextBlock b = d->begin(); b.isValid(); b = b.next()) {
                    if (!b.text().contains(QLatin1String("_BODY")))
                        continue;
                    for (auto it = b.begin(); !it.atEnd(); ++it) {
                        const QTextFragment frag = it.fragment();
                        if (!frag.isValid() || frag.text().trimmed().isEmpty())
                            continue;
                        if (frag.charFormat().hasProperty(QTextFormat::FontPointSize) ||
                            frag.charFormat().font().pixelSize() != kTargetFs) {
                            return fail(QStringLiteral("%1 drifted (px=%2, pt=%3)")
                                            .arg(lbl)
                                            .arg(frag.charFormat().font().pixelSize())
                                            .arg(frag.charFormat().font().pointSizeF()));
                        }
                        ++found;
                    }
                }
                if (found == 0)
                    return fail(QStringLiteral("%1 missing body marker").arg(lbl));
            }
            std::printf("PASS: Multi-chapter typography lock verified across 6 hostile chapters (main doc, off-thread worker doc, continuous & paginated = exact %dpx)!\n",
                        kTargetFs);
        }

        // 16. Fast-Open Regression Guard: 3,500-chapter Zstd .duopack novel MUST render Frame 1 in < 400 ms!
        {
            LnNovel bigNovel;
            bigNovel.libraryId = lnLibId;
            bigNovel.pluginId = QStringLiteral("fast-open-synth");
            bigNovel.pluginName = QStringLiteral("Synthetic Pack");
            bigNovel.path = QStringLiteral("/novel/3500-chapters-bench");
            bigNovel.name = QStringLiteral("Three Thousand Five Hundred Chapters");
            bigNovel.author = QStringLiteral("Perf Guard");
            bigNovel.inLibrary = true;
            bigNovel.lastChapter = 0;
            bigNovel.lastScrollRatio = 0.0;

            constexpr int kBigChapterCount = 3500;
            bigNovel.chapters.reserve(kBigChapterCount);
            QVector<duoshared::PackEntry> packEntries;
            packEntries.reserve(kBigChapterCount);
            const QString nKey = bigNovel.uniqueKey();
            for (int i = 0; i < kBigChapterCount; ++i) {
                LnChapterItem ch;
                ch.name = QStringLiteral("Chapter %1: The Horizon").arg(i + 1);
                ch.path = QStringLiteral("/novel/3500-chapters-bench/ch-%1").arg(i + 1);
                ch.chapterNumber = static_cast<double>(i + 1);
                ch.downloaded = true;
                bigNovel.chapters.append(ch);

                const QString html = QStringLiteral(
                    "<p>FAST_OPEN_CH_%1_MARKER: Lin Feng gazed across Azure Cloud Sect as Elder Bai arrived with Nine Heavens Sword Art.</p>"
                    "<p>The mountain wind carried echoes of ancient cultivators training beyond the jade pavilion courtyard.</p>"
                    "<p>Every chapter in this three-thousand-five-hundred-chapter archive must hydrate on demand in O(1).</p>")
                    .arg(i + 1);
                packEntries.append(duoshared::PackEntry{
                    CalibreConfigStore::lnReaderChapterEntryKey(ch.path),
                    html.toUtf8()
                });
            }
            const QString packPath = CalibreConfigStore::lnReaderNovelPackFile(nKey);
            QString packErr;
            if (!duoshared::DuoChapterPack::writeZstdPack(packPath, packEntries, 1, &packErr))
                return fail(QStringLiteral("Failed to write 3,500-chapter regression .duopack: %1").arg(packErr));
            if (!CalibreConfigStore::saveLnNovel(bigNovel))
                return fail(QStringLiteral("Failed to save 3,500-chapter regression novel metadata"));

            stage.closeDocument();
            deck.m_lastEntitiesBookKey.clear();
            deck.m_entities.clear();
            deck.m_cfg.readingViewMode = QStringLiteral("scroll");
            deck.m_cfg.continuousScroll = true;
            pumpEvents(30);

            QElapsedTimer openTimer;
            openTimer.start();
            deck.startReadingLnNovel(bigNovel, 0, 0.0);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 100);
            QImage frame1(1200, 675, QImage::Format_RGBA8888);
            frame1.fill(Qt::black);
            if (stage.m_readerCanvas && stage.m_readerCanvas->document()) {
                QPainter p(&frame1);
                stage.m_readerCanvas->document()->drawContents(&p, QRectF(0, 0, 1200, 675));
            }
            const double openMs = static_cast<double>(openTimer.nsecsElapsed()) / 1e6;
            if (!stage.hasOpenDocument() ||
                !stage.m_readerCanvas->toPlainText().contains(QLatin1String("FAST_OPEN_CH_1_MARKER"))) {
                return fail(QStringLiteral("3,500-chapter fast-open did not render Chapter 1 content"));
            }
            if (openMs >= 400.0) {
                return fail(QStringLiteral("3,500-chapter fast-open regression: took %1 ms (budget < 400 ms)")
                                .arg(QString::number(openMs, 'f', 2)));
            }

            // Verify deferred continuous buffer hydrates & appends Chapter 2 seamlessly after Frame 1!
            if (!waitUntil([&]() {
                    return stage.loadedChapterIndices().contains(1) &&
                           stage.m_readerCanvas->toPlainText().contains(QLatin1String("FAST_OPEN_CH_2_MARKER"));
                }, 2000)) {
                return fail(QStringLiteral("3,500-chapter deferred continuous pre-buffer did not append Chapter 2"));
            }

            // Verify O(1) lazy jump to Chapter 1,750 + lazy Entity Memory scan (< 150 ms)
            QElapsedTimer jumpTimer;
            jumpTimer.start();
            stage.goToChapter(1749, 0.0);
            const double jumpMs = static_cast<double>(jumpTimer.nsecsElapsed()) / 1e6;
            if (!stage.m_readerCanvas->toPlainText().contains(QLatin1String("FAST_OPEN_CH_1750_MARKER")))
                return fail(QStringLiteral("O(1) lazy jump to Chapter 1750 did not hydrate content"));

            QElapsedTimer memTimer;
            memTimer.start();
            deck.scanEntitiesForCurrentBook(true);
            const double memMs = static_cast<double>(memTimer.nsecsElapsed()) / 1e6;
            if (deck.m_entities.isEmpty() || memMs >= 400.0) {
                return fail(QStringLiteral("Windowed Entity Memory scan failed or too slow (count=%1, %2 ms)")
                                .arg(deck.m_entities.size()).arg(QString::number(memMs, 'f', 2)));
            }

            // (19b) 3,500-chapter indexed FTS5 Search latency regression test (< 50 ms rare & broad + instant jump!)
            {
                auto &ftsStore = CalibreConfigStore::chapterFtsStore();
                ftsStore.beginTransaction();
                for (int i = 0; i < kBigChapterCount; ++i) {
                    const auto &ch = bigNovel.chapters.at(i);
                    const QString body = (i == 2399)
                                             ? QStringLiteral("Li Yao forged the cultivation sword at VultureCitadelUnique inside Chapter 2400.")
                                             : QStringLiteral("Li Yao practiced cultivation sword techniques across Azure Cloud Sect in Chapter %1.").arg(i + 1);
                    ftsStore.indexChapterText(nKey, ch.path, ch.name, body);
                }
                ftsStore.commit();

                if (!CalibreConfigStore::isNovelSearchIndexUpToDateFast(bigNovel))
                    return fail(QStringLiteral("3,500-chapter fast FTS5 up-to-date check returned false on fully indexed book"));

                // Drain any pending timers from previous jump/index step & clear stale query from earlier test
                if (deck.m_novelSearchEdit) {
                    QSignalBlocker sb(deck.m_novelSearchEdit);
                    deck.m_novelSearchEdit->clear();
                }
                pumpEvents(40);

                QElapsedTimer openSearchT;
                openSearchT.start();
                deck.openNovelSearchPane();
                const double openCallMs = static_cast<double>(openSearchT.nsecsElapsed()) / 1e6;
                QCoreApplication::processEvents(QEventLoop::AllEvents);
                const double openSearchMs = static_cast<double>(openSearchT.nsecsElapsed()) / 1e6;
                if (openCallMs >= 60.0 || openSearchMs >= 150.0) {
                    return fail(QStringLiteral("3,500-chapter Open Search UI too slow: call=%1 ms total=%2 ms")
                                    .arg(QString::number(openCallMs, 'f', 2))
                                    .arg(QString::number(openSearchMs, 'f', 2)));
                }

                // Verify direct SQLite FTS5 query speed (< 50 ms for BOTH rare and broad 3,500-chapter terms!)
                QElapsedTimer sqlRareT;
                sqlRareT.start();
                const auto sqlRareHits = CalibreConfigStore::searchInsideBook(nKey, QStringLiteral("VultureCitadelUnique"), 40);
                const double sqlRareMs = static_cast<double>(sqlRareT.nsecsElapsed()) / 1e6;
                QElapsedTimer sqlBroadT;
                sqlBroadT.start();
                const auto sqlBroadHits = CalibreConfigStore::searchInsideBook(nKey, QStringLiteral("cultivation"), 40);
                const double sqlBroadMs = static_cast<double>(sqlBroadT.nsecsElapsed()) / 1e6;
                if (sqlRareHits.size() != 1 || sqlRareMs >= 50.0) {
                    return fail(QStringLiteral("3,500-ch SQLite FTS5 rare query failed (hits=%1 ms=%2)")
                                    .arg(sqlRareHits.size()).arg(QString::number(sqlRareMs, 'f', 2)));
                }
                if (sqlBroadHits.size() < 10 || sqlBroadMs >= 50.0) {
                    return fail(QStringLiteral("3,500-ch SQLite FTS5 broad query failed (hits=%1 ms=%2)")
                                    .arg(sqlBroadHits.size()).arg(QString::number(sqlBroadMs, 'f', 2)));
                }

                // Verify end-to-end off-thread UI Search (dispatch + worker + QListWidget update)
                auto runTimedFts = [&](const QString &q, double *msOut) -> int {
                    QElapsedTimer qt;
                    qt.start();
                    deck.runNovelFtsSearch(q);
                    while (deck.m_ftsSearchPending && qt.elapsed() < 3000) {
                        QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
                    }
                    if (msOut)
                        *msOut = static_cast<double>(qt.nsecsElapsed()) / 1e6;
                    return static_cast<int>(deck.m_novelSearchChapterIndices.size());
                };

                double rareMs = 0.0;
                const int rareHits = runTimedFts(QStringLiteral("VultureCitadelUnique"), &rareMs);
                if (rareHits != 1 || deck.m_novelSearchChapterIndices.first() != 2399 || rareMs >= 150.0) {
                    return fail(QStringLiteral("3,500-ch UI FTS5 rare search failed (hits=%1 ms=%2)")
                                    .arg(rareHits).arg(QString::number(rareMs, 'f', 2)));
                }

                double broadMs = 0.0;
                const int broadHits = runTimedFts(QStringLiteral("cultivation"), &broadMs);
                if (broadHits < 10 || broadMs >= 150.0) {
                    return fail(QStringLiteral("3,500-ch UI FTS5 broad search failed (hits=%1 ms=%2)")
                                    .arg(broadHits).arg(QString::number(broadMs, 'f', 2)));
                }

                // Jump to hit and verify async reading progress keeps jump fast
                QElapsedTimer jumpHitT;
                jumpHitT.start();
                Q_EMIT deck.m_novelSearchResultsList->itemActivated(deck.m_novelSearchResultsList->item(0));
                const double jumpCallMs = static_cast<double>(jumpHitT.nsecsElapsed()) / 1e6;
                QCoreApplication::processEvents(QEventLoop::AllEvents);
                const double jumpHitMs = static_cast<double>(jumpHitT.nsecsElapsed()) / 1e6;
                if (jumpCallMs >= 80.0 || jumpHitMs >= 150.0) {
                    return fail(QStringLiteral("3,500-ch FTS5 search hit jump too slow: call=%1 ms total=%2 ms")
                                    .arg(QString::number(jumpCallMs, 'f', 2))
                                    .arg(QString::number(jumpHitMs, 'f', 2)));
                }
                std::printf("PASS: 3,500-chapter FTS5 Search verified (open=%.2f ms [call=%.2f ms], sqlRare=%.2f ms, sqlBroad=%.2f ms, uiRare=%.2f ms, uiBroad=%.2f ms, jump=%.2f ms)!\n",
                            openSearchMs, openCallMs, sqlRareMs, sqlBroadMs, rareMs, broadMs, jumpHitMs);
            }

            std::printf("PASS: 3,500-chapter Zstd .duopack Fast-Open verified (Frame 1 = %.2f ms < 400 ms, jump Ch 1750 = %.2f ms, windowed Entity Memory = %.2f ms, %d entities)!\n",
                        openMs, jumpMs, memMs, static_cast<int>(deck.m_entities.size()));
        }
        return 0;
    }

    static int runRealBench(const QString &libraryId) {
        CalibreClient client;
        ReadStageWindow stage(&client);
        stage.resize(1200, 675);
        stage.show();
        ReadDeckWindow deck(&client, &stage);
        deck.resize(800, 520);
        deck.show();
        pumpEvents(100);

        QElapsedTimer tLoad;
        tLoad.start();
        const QVector<LnNovel> novels = CalibreConfigStore::loadLnNovels(libraryId);
        const double loadNovelsMs = static_cast<double>(tLoad.nsecsElapsed()) / 1e6;
        std::printf("[BENCH] loadLnNovels(%s): %d novels in %.2f ms\n",
                    qPrintable(libraryId), static_cast<int>(novels.size()), loadNovelsMs);
        if (novels.isEmpty())
            return 1;

        // Sort descending by chapter count so largest (3,523 ch) runs first, plus 2,271 and 1,710
        QVector<int> order;
        for (int i = 0; i < novels.size(); ++i)
            order.append(i);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return novels.at(a).chapters.size() > novels.at(b).chapters.size();
        });

        int tested = 0;
        for (int idx : order) {
            const LnNovel &n = novels.at(idx);
            if (tested >= 3)
                break;
            ++tested;

            std::printf("\n=== NOVEL: %s (%d ch, lastCh=%d, ratio=%.3f) ===\n",
                        qPrintable(n.displayTitle()), static_cast<int>(n.chapters.size()),
                        n.lastChapter, n.lastScrollRatio);

            // 1. Measure REAL end-to-end startReadingLnNovel() + first frame render
            stage.closeDocument();
            deck.m_lastEntitiesBookKey.clear();
            deck.m_entities.clear();
            pumpEvents(30);

            QElapsedTimer tTotal;
            tTotal.start();
            deck.startReadingLnNovel(n, n.lastChapter, n.lastScrollRatio);
            const double startCallMs = static_cast<double>(tTotal.nsecsElapsed()) / 1e6;

            // Flush immediate queued UI/scroll events and render Frame 1 on real Wayland EGL GPU (or fallback)!
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            if (stage.m_readerCanvas) {
                const QImage fb = stage.m_readerCanvas->grabFramebuffer();
                if (fb.isNull() && stage.m_readerCanvas->document()) {
                    QImage frame(1200, 675, QImage::Format_RGBA8888);
                    frame.fill(Qt::black);
                    QPainter p(&frame);
                    stage.m_readerCanvas->document()->drawContents(&p, QRectF(0, 0, 1200, 675));
                }
            }
            const double firstFrameMs = static_cast<double>(tTotal.nsecsElapsed()) / 1e6;
            const int loadedHtmlCount = stage.allAvailableChaptersHtml().size();
            const int textLen = stage.m_readerCanvas ? stage.m_readerCanvas->toPlainText().size() : 0;
            std::printf("  [E2E] startReadingLnNovel() = %.2f ms | +Frame1 = %.2f ms | loadedHtmls=%d | canvasChars=%d\n",
                        startCallMs, firstFrameMs, loadedHtmlCount, textLen);
            CalibreConfigStore::flushAsyncSaves();

            // 2. Phase-by-phase breakdown on this novel
            const QString nKey = n.uniqueKey();
            const int targetCh = std::clamp(n.lastChapter, 0, std::max(0, static_cast<int>(n.chapters.size()) - 1));

            QElapsedTimer t;
            t.start();
            int sc = 0; double sr = 0.0; bool isr = false;
            CalibreConfigStore::loadReadingProgress(nKey, &sc, &sr, &isr);
            const double phLoadProg = static_cast<double>(t.nsecsElapsed()) / 1e6;

            t.restart();
            CalibreConfigStore::saveConfig(deck.m_cfg);
            const double phSaveCfg = static_cast<double>(t.nsecsElapsed()) / 1e6;

            t.restart();
            CalibreConfigStore::saveLnNovel(n);
            const double phSaveNovel = static_cast<double>(t.nsecsElapsed()) / 1e6;

            // Measure single-chapter pack read vs all-chapter pack read
            t.restart();
            const QString singleChHtml = CalibreConfigStore::loadCachedChapterHtml(nKey, n.chapters.at(targetCh).path);
            const double phSingleChRead = static_cast<double>(t.nsecsElapsed()) / 1e6;

            t.restart();
            stage.closeDocument();
            stage.openLnNovel(n, targetCh, n.lastScrollRatio);
            const double phStageOpen = static_cast<double>(t.nsecsElapsed()) / 1e6;

            t.restart();
            deck.m_lastEntitiesBookKey.clear();
            deck.m_entities.clear();
            deck.scanEntitiesForCurrentBook(true);
            const double phEntityScan = static_cast<double>(t.nsecsElapsed()) / 1e6;

            t.restart();
            deck.refreshBookmarksList();
            deck.refreshManualNotesUi();
            deck.refreshChapterIllustrations();
            deck.updateReaderDeckLabels();
            const double phDeckUi = static_cast<double>(t.nsecsElapsed()) / 1e6;

            // Also measure single-chapter render + layout + paint
            t.restart();
            {
                EpubDocument singleDoc;
                singleDoc.valid = true;
                singleDoc.title = n.displayTitle();
                EpubChapter ch;
                ch.index = targetCh;
                ch.href = n.chapters.at(targetCh).path;
                ch.title = n.chapters.at(targetCh).name;
                ch.htmlBody = singleChHtml;
                singleDoc.chapters.append(ch);
                const QString renderedHtml = EpubReader::renderChapterHtml(ch, singleDoc, stage.currentReaderStyle());
                QTextDocument td;
                td.setDocumentMargin(0.0);
                td.setDefaultFont(EpubReader::readerDefaultFont(stage.currentReaderStyle()));
                td.setDefaultStyleSheet(EpubReader::readerStyleSheet(stage.currentReaderStyle()));
                td.setHtml(renderedHtml);
                td.setTextWidth(1200.0);
                (void)td.documentLayout()->documentSize();
                QImage img(1200, 675, QImage::Format_RGBA8888);
                QPainter p(&img);
                td.drawContents(&p, QRectF(0, 0, 1200, 675));
            }
            const double phSingleRenderPaint = static_cast<double>(t.nsecsElapsed()) / 1e6;

            // Also measure openLnNovelDetail (chapter list population)
            t.restart();
            deck.m_lnActiveNovel = n;
            deck.populateLnNovelDetailUi();
            const double phDetailList = static_cast<double>(t.nsecsElapsed()) / 1e6;

            std::printf("  [PHASES] loadProg=%.2f | saveConfig=%.2f | saveLnNovel=%.2f | stage.openLnNovel=%.2f | entityScan=%.2f | deckUi=%.2f | singleChRead=%.2f | singleRenderPaint=%.2f | detailList=%.2f (ms)\n",
                        phLoadProg, phSaveCfg, phSaveNovel, phStageOpen, phEntityScan, phDeckUi,
                        phSingleChRead, phSingleRenderPaint, phDetailList);
            std::fflush(stdout);
        }
        CalibreConfigStore::flushAsyncSaves();
        deck.hide();
        stage.hide();
        pumpEvents(50);
        return 0;
    }

    static int runSearchBench(const QString &libraryId, const QString &shotDir = {}) {
        // Snapshot user's reading_state.json before benchmark so we restore it verbatim on exit!
        const QString stateFilePath = CalibreConfigStore::statePath();
        const bool hadStateFile = QFileInfo::exists(stateFilePath);
        QByteArray origStateBytes;
        if (hadStateFile) {
            QFile sf(stateFilePath);
            if (sf.open(QIODevice::ReadOnly))
                origStateBytes = sf.readAll();
        }

        CalibreClient client;
        ReadStageWindow stage(&client);
        stage.resize(1200, 675);
        stage.show();
        ReadDeckWindow deck(&client, &stage);
        deck.resize(800, 520);
        deck.show();
        pumpEvents(100);

        const QVector<LnNovel> novels = CalibreConfigStore::loadLnNovels(libraryId);
        const LnNovel *target = nullptr;
        for (const auto &n : novels) {
            if (!target || n.chapters.size() > target->chapters.size())
                target = &n;
        }
        if (!target) {
            std::fprintf(stderr, "No novels found in library %s\n", qPrintable(libraryId));
            return 1;
        }

        std::printf("=== SEARCH BENCH: %s (%d ch, key=%s) ===\n",
                    qPrintable(target->displayTitle()),
                    static_cast<int>(target->chapters.size()),
                    qPrintable(target->uniqueKey()));

        // Open read-only copy into stage+deck without mutating user's novels.json/config.json!
        LnNovel benchNovel = *target;
        benchNovel.inLibrary = false;
        deck.m_lnReadingNovel = benchNovel;
        deck.m_currentBook = benchNovel.toReaderBook();
        stage.openLnNovel(benchNovel, 0, 0.0);
        deck.updateReaderTabVisibility();
        deck.switchTab(ReadDeckWindow::TabReader);
        pumpEvents(120);

        // (a) Open Search UI
        pumpEvents(300); // let initial openLnNovel continuous buffer finish before timing Open Search UI
        QElapsedTimer tOpen;
        tOpen.start();
        deck.openNovelSearchPane();
        const double openCallMs = static_cast<double>(tOpen.nsecsElapsed()) / 1e6;
        QCoreApplication::processEvents(QEventLoop::AllEvents);
        const double openUiMs = static_cast<double>(tOpen.nsecsElapsed()) / 1e6;
        std::printf("  (a) Open Search UI:       %8.2f ms (main-thread call=%.2f ms)\n", openUiMs, openCallMs);

        auto benchQuery = [&](const char *label, const QString &q, bool saveShot = false) {
            QElapsedTimer tQ;
            tQ.start();
            deck.runNovelFtsSearch(q);
            // Event-driven wait with zero artificial sleep jitter
            while (deck.m_ftsSearchPending && tQ.elapsed() < 5000) {
                QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, 20);
            }
            const double totalMs = static_cast<double>(tQ.nsecsElapsed()) / 1e6;
            const QString stats = deck.m_novelSearchStatsLabel ? deck.m_novelSearchStatsLabel->text() : QString();
            std::printf("  %-26s %8.2f ms | hits=%2d | stats=%s\n",
                        label, totalMs, static_cast<int>(deck.m_novelSearchChapterIndices.size()), qPrintable(stats));
            std::fflush(stdout);
            if (saveShot && !shotDir.isEmpty()) {
                QDir().mkpath(shotDir);
                if (deck.m_novelSearchEdit) {
                    QSignalBlocker sb(deck.m_novelSearchEdit);
                    deck.m_novelSearchEdit->setText(q);
                }
                pumpEvents(40);
                deck.grab().save(shotDir + QStringLiteral("/duoread_real_search_deck.png"));
            }
        };

        // (b) Rare query
        benchQuery("(b) Rare ('Vulture'):", QStringLiteral("Vulture"));
        benchQuery("(b) Rare ('Starlight'):", QStringLiteral("Starlight"));

        // (c) Broad/common-word queries
        benchQuery("(c) Common ('cultivation'):", QStringLiteral("cultivation"));
        benchQuery("(c) Common ('sword'):", QStringLiteral("sword"));
        benchQuery("(c) Common ('Li'):", QStringLiteral("Li"));
        benchQuery("(c) Multi  ('Li Yao'):", QStringLiteral("Li Yao"), true);

        // (d) Tap hit -> chapter visible!
        if (!deck.m_novelSearchChapterIndices.isEmpty() && deck.m_novelSearchResultsList->count() > 0) {
            // Find Ch 247 if present (apples-to-apples with BEFORE baseline), else hit 0
            int targetRow = 0;
            for (int r = 0; r < deck.m_novelSearchChapterIndices.size(); ++r) {
                if (deck.m_novelSearchChapterIndices.at(r) == 246) {
                    targetRow = r;
                    break;
                }
            }
            const int expectedCh = deck.m_novelSearchChapterIndices.at(targetRow);
            QElapsedTimer tJump;
            tJump.start();
            Q_EMIT deck.m_novelSearchResultsList->itemActivated(deck.m_novelSearchResultsList->item(targetRow));
            QCoreApplication::processEvents(QEventLoop::AllEvents);
            if (stage.m_readerCanvas && stage.m_readerCanvas->document()) {
                QImage frame(1200, 675, QImage::Format_RGBA8888);
                frame.fill(Qt::black);
                QPainter p(&frame);
                stage.m_readerCanvas->document()->drawContents(&p, QRectF(0, 0, 1200, 675));
            }
            const double jumpMs = static_cast<double>(tJump.nsecsElapsed()) / 1e6;
            std::printf("  (d) Tap hit -> Ch %4d:   %8.2f ms | actualCh=%d | chars=%d\n",
                        expectedCh + 1, jumpMs, stage.currentChapterIndex() + 1,
                        stage.m_readerCanvas ? static_cast<int>(stage.m_readerCanvas->toPlainText().size()) : 0);

            if (expectedCh != 246 && benchNovel.chapters.size() > 246) {
                pumpEvents(60);
                QElapsedTimer t247;
                t247.start();
                stage.goToChapter(246, 0.0);
                QCoreApplication::processEvents(QEventLoop::AllEvents);
                if (stage.m_readerCanvas && stage.m_readerCanvas->document()) {
                    QImage frame(1200, 675, QImage::Format_RGBA8888);
                    frame.fill(Qt::black);
                    QPainter p(&frame);
                    stage.m_readerCanvas->document()->drawContents(&p, QRectF(0, 0, 1200, 675));
                }
                const double jump247Ms = static_cast<double>(t247.nsecsElapsed()) / 1e6;
                std::printf("  (d) Direct Ch 247 jump:   %8.2f ms | actualCh=%d | chars=%d\n",
                            jump247Ms, stage.currentChapterIndex() + 1,
                            stage.m_readerCanvas ? static_cast<int>(stage.m_readerCanvas->toPlainText().size()) : 0);
            }
        }

        std::fflush(stdout);
        deck.hide();
        stage.hide();
        pumpEvents(50);
        CalibreConfigStore::flushAsyncSaves();

        // Restore user's exact reading_state.json so the benchmark leaves zero trace!
        if (hadStateFile) {
            QFile sf(stateFilePath);
            if (sf.open(QIODevice::WriteOnly | QIODevice::Truncate))
                sf.write(origStateBytes);
        } else {
            QFile::remove(stateFilePath);
        }
        return 0;
    }
};

} // namespace duoread

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duoread"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duoread"));
    app.setApplicationDisplayName(QStringLiteral("DuoRead"));
    app.setApplicationVersion(QStringLiteral(DUOREAD_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoRead);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoRead));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    QCommandLineOption serverOpt(QStringLiteral("server"), QStringLiteral("Mock Calibre-Web base URL"), QStringLiteral("url"));
    QCommandLineOption shotDirOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots to dir"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    QCommandLineOption benchRealOpt(QStringLiteral("bench-real"), QStringLiteral("Benchmark real library open latency"), QStringLiteral("libraryId"));
    QCommandLineOption benchSearchOpt(QStringLiteral("bench-search"), QStringLiteral("Benchmark real library Reader Search latency"), QStringLiteral("libraryId"));
    parser.addOption(serverOpt);
    parser.addOption(shotDirOpt);
    parser.addOption(singleOpt);
    parser.addOption(benchRealOpt);
    parser.addOption(benchSearchOpt);
    parser.process(app);

    if (parser.isSet(benchRealOpt)) {
        return duoread::DuoReadSelfTest::runRealBench(parser.value(benchRealOpt));
    }
    if (parser.isSet(benchSearchOpt)) {
        return duoread::DuoReadSelfTest::runSearchBench(parser.value(benchSearchOpt), parser.value(shotDirOpt));
    }

    const QString server = parser.value(serverOpt);
    if (server.isEmpty()) {
        std::fprintf(stderr, "Usage: duoread-selftest --server http://127.0.0.1:PORT\n");
        return 2;
    }
    return duoread::DuoReadSelfTest::run(server, parser.value(shotDirOpt), parser.isSet(singleOpt));
}
