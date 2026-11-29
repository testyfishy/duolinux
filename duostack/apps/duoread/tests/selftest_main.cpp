#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duoread_app.h"
#include "epub_reader.h"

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
#include <QScrollBar>
#include <QSlider>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTextBrowser>
#include <QThread>
#include <QUrl>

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

        // 1. Step 0 must NOT expose username/password until server check succeeds,
        //    and auto HTTP/HTTPS probe must resolve host:port without scheme.
        if (deck.m_loginStepStack->currentIndex() != 0)
            return fail(QStringLiteral("Expected login step 0 initially"));

        const QString bareHostPort = QUrl(serverUrl).host() + QLatin1Char(':') + QString::number(QUrl(serverUrl).port());
        deck.m_serverEdit->setFocus();
        deck.m_serverEdit->setText(bareHostPort);

        // 2. Verify bottom OSK opening mirrors focused input onto top DSI-1 stage
        deck.m_oskWatcher->setSimulatedOpen(true);
        pumpEvents(120);
        if (stage.m_stack->currentIndex() != 2)
            return fail(QStringLiteral("Top stage did not switch to DuoKeyboardMirrorWidget when OSK opened"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(120);
        if (stage.m_stack->currentIndex() == 2)
            return fail(QStringLiteral("Top stage did not exit keyboard mirror when OSK closed"));

        deck.m_probeBtn->click();
        if (!waitUntil([&]() { return deck.m_loginStepStack->currentIndex() == 1; }, 6000))
            return fail(QStringLiteral("Auto HTTP/HTTPS server probe failed for bare host:port"));

        // 3. Step 1 Basic Auth Sign In & OPDS Navigation Feed -> Sub-Catalog Drill-Down
        deck.m_userEdit->setText(QStringLiteral("reader"));
        deck.m_passEdit->setText(QStringLiteral("secret123"));
        deck.m_signInBtn->click();
        if (!waitUntil([&]() { return deck.m_rootStack->currentIndex() == 1 && !deck.m_books.isEmpty(); }, 8000))
            return fail(QStringLiteral("OPDS navigation feed failed to load after sign-in"));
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

        // 4. Verify Library cover thumbnail fetch & extra-large chapter button geometry
        pumpEvents(350);
        if (deck.m_prevChapterBigBtn->height() < 75 || deck.m_nextChapterBigBtn->height() < 75)
            return fail(QStringLiteral("Reader bottom chapter buttons too small: %1 / %2")
                            .arg(deck.m_prevChapterBigBtn->height())
                            .arg(deck.m_nextChapterBigBtn->height()));

        // 5. Open first book -> downloads deflated EPUB -> verifies TOC title, entities, img base64 & table
        deck.m_booksList->setCurrentRow(0);
        deck.m_openSelectedBtn->click();
        if (!waitUntil([&]() { return stage.hasOpenDocument() && stage.currentChapterIndex() == 0; }, 8000))
            return fail(QStringLiteral("Book download / EPUB parse / open failed"));
        pumpEvents(250);

        if (stage.currentChapterTitle() != QLatin1String("I. Dawn on the Handheld (TOC)"))
            return fail(QStringLiteral("toc.ncx title not applied: got '%1'").arg(stage.currentChapterTitle()));
        const QString ch1Plain = stage.m_textBrowser->toPlainText();
        const QString ch1Html = stage.m_textBrowser->toHtml();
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
        QScrollBar *vb = stage.m_textBrowser->verticalScrollBar();
        if (vb->maximum() <= 10)
            return fail(QStringLiteral("Reader viewport has insufficient scrollable content (max=%1)").arg(vb->maximum()));

        const int v0 = vb->value();
        deck.handleStickSample(0.0f, 0.95f, 0.0f, 0.0f); // Left stick while Right selected -> ignored
        if (vb->value() != v0)
            return fail(QStringLiteral("Left stick scrolled even though Right Stick is active"));
        for (int i = 0; i < 6; ++i)
            deck.handleStickSample(0.0f, 0.0f, 0.0f, 0.95f); // Right stick -> scrolls
        if (vb->value() <= v0)
            return fail(QStringLiteral("Right stick failed to scroll reader vertically"));
        const int vBookmark = vb->value();
        pumpEvents(180);

        // Switch to Left Stick: Right stick movement must yield 0 delta; Left stick must scroll!
        deck.m_stickCombo->setCurrentIndex(1);
        pumpEvents(50);
        const int vBeforeLeft = vb->value();
        deck.handleStickSample(0.0f, 0.0f, 0.0f, 0.95f); // Right stick ignored
        if (vb->value() != vBeforeLeft)
            return fail(QStringLiteral("Right stick scrolled even though Left Stick is active"));
        deck.handleStickSample(0.0f, 0.95f, 0.0f, 0.0f); // Left stick scrolls
        if (vb->value() <= vBeforeLeft)
            return fail(QStringLiteral("Left stick failed to scroll reader vertically"));
        std::printf("PASS: Single-stick scroll isolation verified (unused stick disabled in both modes)\n");

        // 7. Create bookmark at Ch 1 scrolled position -> step Ch 2 (button) & Ch 3 (R1) & Ch 2 (L1) -> jump bookmark
        stage.goToChapter(0, static_cast<double>(vBookmark) / static_cast<double>(vb->maximum()));
        pumpEvents(150);
        deck.m_addBookmarkBtn->click();
        pumpEvents(120);
        if (deck.m_bookmarks.size() != 1)
            return fail(QStringLiteral("Bookmark was not saved"));

        deck.m_nextChapterBigBtn->click();
        pumpEvents(180);
        if (stage.currentChapterIndex() != 1)
            return fail(QStringLiteral("Next chapter giant button did not advance to Ch 2"));

        deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::R1));
        pumpEvents(180);
        if (stage.currentChapterIndex() != 2)
            return fail(QStringLiteral("R1 shoulder button did not advance to Ch 3"));

        deck.onGamepadButton(static_cast<int>(duoshared::DuoGamepad::Button::L1));
        pumpEvents(180);
        if (stage.currentChapterIndex() != 1)
            return fail(QStringLiteral("L1 shoulder button did not step back to Ch 2"));

        // Jump via bookmark list item back to Ch 1
        Q_EMIT deck.m_bookmarksList->itemActivated(deck.m_bookmarksList->item(0));
        pumpEvents(180);
        if (stage.currentChapterIndex() != 0 || vb->value() <= 0)
            return fail(QStringLiteral("Bookmark jump did not restore Ch 1 & scroll offset"));
        std::printf("PASS: Chapter nav (giant buttons + L1/R1) and bookmark jump verified\n");

        // 8. Sync read status via CSRF-authenticated Flask /login + /ajax/toggleread/<id> & Cinema Dim check
        deck.m_markReadBtn->click();
        if (!waitUntil([&]() {
                const QJsonObject audit = fetchAudit(serverUrl);
                return audit.value(QStringLiteral("web_logins")).toInt() >= 1 &&
                       !audit.value(QStringLiteral("toggleread")).toArray().isEmpty();
            }, 6000)) {
            return fail(QStringLiteral("Calibre-Web Flask CSRF /login + /ajax/toggleread/<id> sync not recorded"));
        }

        deck.m_dimBtn->click();
        if (!waitUntil([&]() {
                if (!deck.m_dimOverlay->isVisible())
                    return false;
                const QImage img = deck.m_dimOverlay->grab(QRect(0, 0, 8, 8)).toImage();
                const QColor c = img.pixelColor(4, 4);
                return c.alpha() == 255 && c.red() <= 5 && c.green() <= 5 && c.blue() <= 5;
            }, 3000)) {
            return fail(QStringLiteral("Cinema Dim overlay is not solid opaque black"));
        }
        deck.m_dimOverlay->hide();
        pumpEvents(100);

        // Capture screenshots of Stage (reader) and Deck (reader tab with large Prev/Next buttons)
        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            stage.grab().save(shotDir + QStringLiteral("/duoread_stage.png"));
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

        const QJsonObject audit = fetchAudit(serverUrl);
        std::printf("PASS: DuoRead audit complete (opds_hits=%d, downloads=%d, web_logins=%d, toggleread=%d)\n",
                    audit.value(QStringLiteral("opds_hits")).toInt(),
                    static_cast<int>(audit.value(QStringLiteral("downloads")).toArray().size()),
                    audit.value(QStringLiteral("web_logins")).toInt(),
                    static_cast<int>(audit.value(QStringLiteral("toggleread")).toArray().size()));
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
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoRead));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    QCommandLineOption serverOpt(QStringLiteral("server"), QStringLiteral("Mock Calibre-Web base URL"), QStringLiteral("url"));
    QCommandLineOption shotDirOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots to dir"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    parser.addOption(serverOpt);
    parser.addOption(shotDirOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    const QString server = parser.value(serverOpt);
    if (server.isEmpty()) {
        std::fprintf(stderr, "Usage: duoread-selftest --server http://127.0.0.1:PORT\n");
        return 2;
    }
    return duoread::DuoReadSelfTest::run(server, parser.value(shotDirOpt), parser.isSet(singleOpt));
}
