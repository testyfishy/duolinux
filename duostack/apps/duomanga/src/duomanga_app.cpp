#include "duomanga_app.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "kavita_client.h"
#include "kavita_config.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duomanga {

namespace {

constexpr int kListCoverW = 46;
constexpr int kListCoverH = 64;
constexpr int kDetailCoverW = 72;
constexpr int kDetailCoverH = 100;
constexpr int kStageIdleCoverW = 210;
constexpr int kStageIdleCoverH = 290;

QString formatSeriesRow(const KavitaSeries &s) {
    QStringList meta;
    if (!s.libraryName.isEmpty())
        meta.append(s.libraryName);
    if (s.pages > 0) {
        if (s.pagesRead > 0)
            meta.append(QStringLiteral("%1 / %2p").arg(s.pagesRead).arg(s.pages));
        else
            meta.append(QStringLiteral("%1 pages").arg(s.pages));
    }
    return meta.isEmpty() ? s.displayTitle() : (s.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

QString formatChapterRow(const KavitaChapter &ch) {
    QStringList meta;
    if (!ch.seriesTitle.isEmpty())
        meta.append(ch.seriesTitle);
    if (ch.pages > 0)
        meta.append(QStringLiteral("%1/%2p").arg(std::min(ch.pagesRead, ch.pages)).arg(ch.pages));
    if (ch.isDownloadedOffline)
        meta.append(QStringLiteral("[Offline]"));
    return meta.isEmpty() ? ch.displayTitle() : (ch.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

} // namespace

// ---------------------------------------------------------------------------
// MangaStageWindow (Top Screen DSI-1 1200x675)
// ---------------------------------------------------------------------------

MangaStageWindow::MangaStageWindow(KavitaClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoManga Reader"));
    setFocusPolicy(Qt::StrongFocus);

    const KavitaConfig cfg = m_client ? m_client->config() : KavitaConfigStore::load();
    m_viewMode = parseMangaViewMode(cfg.viewMode);
    m_direction = parseReadingDirection(cfg.readingDirection);
    m_zoomPercent = std::clamp(cfg.zoomPercent, 100, 175);

    m_progressSyncTimer = new QTimer(this);
    m_progressSyncTimer->setSingleShot(true);
    m_progressSyncTimer->setInterval(600);
    connect(m_progressSyncTimer, &QTimer::timeout, this, &MangaStageWindow::flushProgressSync);

    buildUi();
    applyTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client) {
        connect(m_client, &KavitaClient::pageReady, this, &MangaStageWindow::onPageReady);
        connect(m_client, &KavitaClient::coverReady, this, &MangaStageWindow::onCoverReady);
    }
}

void MangaStageWindow::buildUi() {
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_stack = new QStackedWidget(this);
    rootLay->addWidget(m_stack);

    // Page 0: Idle Showcase on DSI-1
    auto *idlePage = new QWidget(this);
    idlePage->setObjectName(QStringLiteral("PageContainer"));
    auto *idleOuter = new QVBoxLayout(idlePage);
    idleOuter->setContentsMargins(64, 48, 64, 48);
    idleOuter->setAlignment(Qt::AlignCenter);

    auto *card = new QFrame(idlePage);
    card->setObjectName(QStringLiteral("CardFrame"));
    card->setMaximumWidth(860);
    auto *cardLay = new QHBoxLayout(card);
    cardLay->setContentsMargins(28, 28, 28, 28);
    cardLay->setSpacing(28);

    m_idleCoverLabel = new QLabel(card);
    m_idleCoverLabel->setFixedSize(kStageIdleCoverW, kStageIdleCoverH);
    m_idleCoverLabel->setAlignment(Qt::AlignCenter);
    m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(128, duoshared::AppId::DuoManga));

    auto *txtCol = new QVBoxLayout();
    txtCol->setSpacing(10);
    auto *brandLbl = new QLabel(QStringLiteral("DuoManga · Kavita Reader"), card);
    brandLbl->setObjectName(QStringLiteral("AccentText"));

    m_idleTitleLabel = new QLabel(QStringLiteral("Ready to Read"), card);
    m_idleTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(
        QStringLiteral("Browse your Kavita library or offline chapters on the bottom screen.\n"
                       "Supports Continuous Scroll, Fit Width, Fit Height, RTL Manga & LTR Comics."),
        card);
    m_idleMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleMetaLabel->setWordWrap(true);

    txtCol->addStretch(1);
    txtCol->addWidget(brandLbl);
    txtCol->addWidget(m_idleTitleLabel);
    txtCol->addWidget(m_idleMetaLabel);
    txtCol->addStretch(1);

    cardLay->addWidget(m_idleCoverLabel);
    cardLay->addLayout(txtCol, 1);
    idleOuter->addWidget(card);
    m_stack->addWidget(idlePage);

    // Page 1: Manga Canvas Stage
    auto *stagePage = new QWidget(this);
    stagePage->setObjectName(QStringLiteral("DuoRoot"));
    auto *stageLay = new QVBoxLayout(stagePage);
    stageLay->setContentsMargins(0, 0, 0, 0);
    stageLay->setSpacing(0);

    m_scrollArea = new QScrollArea(stagePage);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setAlignment(Qt::AlignCenter);
    duoshared::enableTouchScroll(m_scrollArea);

    m_canvasHost = new QWidget(m_scrollArea);
    m_canvasHost->setObjectName(QStringLiteral("DuoRoot"));
    m_canvasLayout = new QVBoxLayout(m_canvasHost);
    m_canvasLayout->setContentsMargins(0, 0, 0, 0);
    m_canvasLayout->setSpacing(8);
    m_canvasLayout->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    m_scrollArea->setWidget(m_canvasHost);

    connect(m_scrollArea->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        onScrollValueChanged();
    });

    stageLay->addWidget(m_scrollArea, 1);
    m_stack->addWidget(stagePage);

    m_hudPill = new QLabel(stagePage);
    m_hudPill->setStyleSheet(QStringLiteral(
        "background-color: rgba(8, 8, 12, 210);"
        "color: #DCE3EE;"
        "border: 1px solid #A855F7;"
        "border-radius: 10px;"
        "padding: 6px 12px;"
        "font-size: 13px;"
        "font-weight: 700;"));
    m_hudPill->hide();

    // Page 2: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoManga, this);
    m_stack->addWidget(m_oskDockHost);

    // Narrow right-edge vertical swipe on DSI-1 for top-screen-only brightness without interfering with continuous scroll
    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);
    m_brightnessGesture = new duoshared::DuoStageGestureFilter(
        this, m_scrollArea->viewport(), duoshared::DuoStageGestureFilter::Mode::RightEdgeOnly, this);
    m_brightnessGesture->setAccentColor(mangaAccent);
    m_brightnessGesture->setEnabledCallback([this]() {
        return m_stack && m_stack->currentIndex() == 1 && m_hasChapter;
    });

    m_scrubOverlay = new duoshared::DuoScrubOverlay(this);
    m_scrubOverlay->setAccentColor(mangaAccent);

    m_stack->setCurrentIndex(0);
}

void MangaStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoManga));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
}

void MangaStageWindow::showSeriesIdle(const KavitaSeries &series) {
    if (m_hasChapter)
        return;
    const QString title = series.displayTitle();
    if (title.isEmpty()) {
        m_expectedIdleCoverKey.clear();
        m_idleTitleLabel->setText(QStringLiteral("Ready to Read"));
        m_idleMetaLabel->setText(
            QStringLiteral("Browse your Kavita library or offline chapters on the bottom screen.\n"
                           "Supports Continuous Scroll, Fit Width, Fit Height, RTL Manga & LTR Comics."));
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(128, duoshared::AppId::DuoManga));
        return;
    }
    m_idleTitleLabel->setText(title);
    QStringList meta;
    if (!series.libraryName.isEmpty())
        meta.append(series.libraryName);
    if (series.pages > 0)
        meta.append(QStringLiteral("%1 / %2 pages read").arg(series.pagesRead).arg(series.pages));
    if (!series.summary.isEmpty())
        meta.append(series.summary);
    m_idleMetaLabel->setText(meta.isEmpty() ? QStringLiteral("Tap a chapter on the bottom screen to read.") : meta.join(QStringLiteral("\n")));

    if (!series.coverUrl.isEmpty() && m_client) {
        m_expectedIdleCoverKey = QStringLiteral("series_%1").arg(series.id > 0 ? QString::number(series.id) : title);
        m_client->requestCover(m_expectedIdleCoverKey, series.coverUrl);
    }
}

void MangaStageWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedIdleCoverKey && !pixmap.isNull()) {
        m_idleCoverLabel->setPixmap(duoshared::roundedCoverPixmap(
            pixmap, QSize(kStageIdleCoverW, kStageIdleCoverH), 14));
    }
}

void MangaStageWindow::openChapter(const KavitaChapter &chapter, int startPage) {
    flushProgressSync();
    m_chapter = chapter;
    m_hasChapter = true;
    m_loadedPages.clear();
    m_progressDirty = false;

    const int maxPage = std::max(0, m_chapter.pages - 1);
    const int resumeIdx = (m_chapter.pages > 0 && m_chapter.pagesRead >= m_chapter.pages)
                              ? 0
                              : std::clamp(m_chapter.pagesRead, 0, maxPage);
    const int initial = (startPage >= 0) ? startPage : resumeIdx;
    m_currentPage = std::clamp(initial, 0, maxPage);

    m_stack->setCurrentIndex(1);
    m_hudPill->show();
    rebuildCanvas();

    if (m_chapter.format == 3) {
        if (!m_pageLabels.isEmpty()) {
            m_pageLabels[0]->setText(
                QStringLiteral("This item is an EPUB book (MangaFormat.Epub).\nOpen EPUB books in DuoRead."));
        }
        updateHud();
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
        return;
    }

    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        const int targetPage = m_currentPage;
        scrollContinuousToPage(targetPage);
        QTimer::singleShot(0, this, [this, targetPage]() {
            if (m_hasChapter && m_viewMode == MangaViewMode::ContinuousScroll && m_currentPage == targetPage)
                scrollContinuousToPage(targetPage);
        });
    }
    if (!m_chapter.isDownloadedOffline && m_chapter.id > 0 && m_client &&
        m_client->config().authMode != QLatin1String("opds")) {
        m_client->fetchChapterInfo(m_chapter.id);
    }
    requestWindowAround(m_currentPage);
    updateHud();
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::closeChapter() {
    if (!m_hasChapter)
        return;
    hidePageScrub();
    m_progressDirty = true;
    flushProgressSync();
    m_hasChapter = false;
    m_loadedPages.clear();
    m_pageLabels.clear();
    while (m_canvasLayout->count() > 0) {
        auto *it = m_canvasLayout->takeAt(0);
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }
    m_hudPill->hide();
    m_stack->setCurrentIndex(0);
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, false);
}

void MangaStageWindow::showPageScrub(int pageIndex, int totalPages, const QString &subtitle) {
    if (!m_scrubOverlay || !m_hasChapter)
        return;
    const int tot = std::max(1, totalPages);
    const int cur = std::clamp(pageIndex + 1, 1, tot);
    const double ratio = (tot > 1) ? static_cast<double>(cur - 1) / static_cast<double>(tot - 1) : 1.0;
    m_scrubOverlay->showLabel(
        QStringLiteral("Page %1 / %2").arg(cur).arg(tot),
        subtitle.isEmpty() ? m_chapter.displayTitle() : subtitle,
        ratio);
}

void MangaStageWindow::hidePageScrub() {
    if (m_scrubOverlay)
        m_scrubOverlay->hideOverlay();
}

void MangaStageWindow::setViewMode(MangaViewMode mode) {
    if (m_viewMode == mode)
        return;
    m_viewMode = mode;
    if (!m_hasChapter)
        return;
    rebuildCanvas();
    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        const int targetPage = m_currentPage;
        scrollContinuousToPage(targetPage);
        QTimer::singleShot(0, this, [this, targetPage]() {
            if (m_hasChapter && m_viewMode == MangaViewMode::ContinuousScroll && m_currentPage == targetPage)
                scrollContinuousToPage(targetPage);
        });
    }
    requestWindowAround(m_currentPage);
    updateHud();
}

void MangaStageWindow::setReadingDirection(ReadingDirection dir) {
    m_direction = dir;
    if (m_hasChapter)
        updateHud();
}

void MangaStageWindow::setZoomPercent(int zoomPercent) {
    const int clamped = std::clamp(zoomPercent, 100, 175);
    if (m_zoomPercent == clamped)
        return;
    m_zoomPercent = clamped;
    if (!m_hasChapter)
        return;
    rebuildCanvas();
    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        const int targetPage = m_currentPage;
        scrollContinuousToPage(targetPage);
        QTimer::singleShot(0, this, [this, targetPage]() {
            if (m_hasChapter && m_viewMode == MangaViewMode::ContinuousScroll && m_currentPage == targetPage)
                scrollContinuousToPage(targetPage);
        });
    }
    updateHud();
}

void MangaStageWindow::rebuildCanvas() {
    m_ignoreScrollUpdate = true;
    m_pageLabels.clear();
    while (m_canvasLayout->count() > 0) {
        auto *it = m_canvasLayout->takeAt(0);
        if (it->widget())
            it->widget()->deleteLater();
        delete it;
    }

    const int vpW = std::max(640, m_scrollArea->viewport()->width());
    const int vpH = std::max(360, m_scrollArea->viewport()->height());

    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        m_canvasLayout->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
        const int count = std::max(1, m_chapter.pages);
        const int slotW = std::max(320, static_cast<int>(std::lround((vpW - 24) * (m_zoomPercent / 100.0))));
        for (int i = 0; i < count; ++i) {
            auto *lbl = new QLabel(m_canvasHost);
            lbl->setAlignment(Qt::AlignCenter);
            lbl->setStyleSheet(QStringLiteral("background-color: #050508; color: #8B95A7; font-size: 16px;"));
            lbl->setText(QStringLiteral("Loading page %1 / %2...").arg(i + 1).arg(count));
            lbl->setFixedSize(slotW, std::max(540, static_cast<int>(vpH * 0.92)));
            m_canvasLayout->addWidget(lbl, 0, Qt::AlignHCenter);
            m_pageLabels.append(lbl);
            if (m_loadedPages.contains(i))
                renderLoadedPageSlot(i);
        }
    } else {
        m_canvasLayout->setAlignment(Qt::AlignCenter);
        auto *lbl = new QLabel(m_canvasHost);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral("background-color: #000000; color: #8B95A7; font-size: 18px;"));
        lbl->setText(QStringLiteral("Loading page %1 / %2...")
                         .arg(m_currentPage + 1)
                         .arg(std::max(1, m_chapter.pages)));
        lbl->setMinimumSize(vpW - 16, vpH - 16);
        m_canvasLayout->addWidget(lbl, 0, Qt::AlignCenter);
        m_pageLabels.append(lbl);
        if (m_loadedPages.contains(m_currentPage))
            renderLoadedPageSlot(0);
    }

    if (m_canvasLayout)
        m_canvasLayout->activate();
    m_canvasHost->adjustSize();
    m_ignoreScrollUpdate = false;
}

void MangaStageWindow::renderLoadedPageSlot(int slotOrPage) {
    if (!m_hasChapter)
        return;

    const int pageIndex = (m_viewMode == MangaViewMode::ContinuousScroll) ? slotOrPage : m_currentPage;
    const int labelIdx = (m_viewMode == MangaViewMode::ContinuousScroll) ? slotOrPage : 0;
    if (labelIdx < 0 || labelIdx >= m_pageLabels.size() || !m_loadedPages.contains(pageIndex))
        return;

    const QPixmap &src = m_loadedPages[pageIndex];
    if (src.isNull())
        return;

    QLabel *lbl = m_pageLabels[labelIdx];
    const int vpW = std::max(640, m_scrollArea->viewport()->width());
    const int vpH = std::max(360, m_scrollArea->viewport()->height());
    const double scale = m_zoomPercent / 100.0;

    QPixmap scaled;
    if (m_viewMode == MangaViewMode::FitHeight) {
        const int targetH = std::max(240, static_cast<int>(std::lround(vpH * scale)));
        scaled = src.scaledToHeight(targetH, Qt::SmoothTransformation);
    } else {
        const int targetW = std::max(320, static_cast<int>(std::lround((vpW - 16) * scale)));
        scaled = src.scaledToWidth(targetW, Qt::SmoothTransformation);
    }

    const int oldH = lbl->height();
    lbl->setText(QString());
    lbl->setFixedSize(scaled.size());
    lbl->setPixmap(scaled);
    m_canvasHost->adjustSize();

    if (m_viewMode == MangaViewMode::ContinuousScroll && pageIndex < m_currentPage && !m_ignoreScrollUpdate) {
        const int diff = scaled.height() - oldH;
        if (diff != 0) {
            m_ignoreScrollUpdate = true;
            m_scrollArea->verticalScrollBar()->setValue(m_scrollArea->verticalScrollBar()->value() + diff);
            m_ignoreScrollUpdate = false;
        }
    }
}

void MangaStageWindow::requestWindowAround(int centerPage) {
    if (!m_client || !m_hasChapter || m_chapter.pages <= 0)
        return;
    const int lo = std::max(0, centerPage - 1);
    const int hi = std::min(m_chapter.pages - 1, centerPage + 2);
    m_client->requestPageImage(m_chapter, centerPage);
    for (int i = lo; i <= hi; ++i) {
        if (i != centerPage && !m_loadedPages.contains(i))
            m_client->requestPageImage(m_chapter, i);
    }
}

void MangaStageWindow::onPageReady(const QString &chapterKey,
                                   int pageIndex,
                                   const QPixmap &pixmap,
                                   bool ok,
                                   const QString &error) {
    if (!m_hasChapter || chapterKey != m_chapter.uniqueKey())
        return;
    if (!ok || pixmap.isNull()) {
        const QString msg = QStringLiteral("Page %1 failed: %2\n(Tap stage or re-open to retry)")
                                .arg(pageIndex + 1)
                                .arg(error.isEmpty() ? QStringLiteral("Load error") : error);
        if (m_viewMode == MangaViewMode::ContinuousScroll) {
            if (pageIndex >= 0 && pageIndex < m_pageLabels.size())
                m_pageLabels[pageIndex]->setText(msg);
        } else if (pageIndex == m_currentPage && !m_pageLabels.isEmpty()) {
            m_pageLabels[0]->setText(msg);
        }
        return;
    }

    m_loadedPages.insert(pageIndex, pixmap);
    for (auto it = m_loadedPages.begin(); it != m_loadedPages.end();) {
        if (std::abs(it.key() - m_currentPage) > 12)
            it = m_loadedPages.erase(it);
        else
            ++it;
    }
    if (m_viewMode == MangaViewMode::ContinuousScroll)
        renderLoadedPageSlot(pageIndex);
    else if (pageIndex == m_currentPage)
        renderLoadedPageSlot(0);
}

void MangaStageWindow::scheduleProgressSync() {
    m_progressDirty = true;
    if (m_progressSyncTimer)
        m_progressSyncTimer->start();
}

void MangaStageWindow::flushProgressSync() {
    if (m_progressSyncTimer && m_progressSyncTimer->isActive())
        m_progressSyncTimer->stop();
    if (!m_progressDirty || !m_hasChapter || !m_client)
        return;
    m_progressDirty = false;
    m_client->saveChapterProgress(m_chapter, m_currentPage + 1);
}

void MangaStageWindow::goToPage(int pageIndex, bool syncRemote) {
    if (!m_hasChapter || m_chapter.pages <= 0)
        return;
    const int target = std::clamp(pageIndex, 0, m_chapter.pages - 1);
    const bool changed = (target != m_currentPage);
    m_currentPage = target;

    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        scrollContinuousToPage(m_currentPage);
    } else if (!m_pageLabels.isEmpty()) {
        m_scrollArea->verticalScrollBar()->setValue(0);
        if (m_loadedPages.contains(m_currentPage)) {
            renderLoadedPageSlot(0);
        } else {
            m_pageLabels[0]->setFixedSize(
                std::max(320, m_scrollArea->viewport()->width() - 16),
                std::max(240, m_scrollArea->viewport()->height() - 16));
            m_pageLabels[0]->setText(QStringLiteral("Loading page %1 / %2...")
                                         .arg(m_currentPage + 1)
                                         .arg(m_chapter.pages));
        }
    }

    requestWindowAround(m_currentPage);
    updateHud();
    if (syncRemote && m_client) {
        m_progressDirty = true;
        flushProgressSync();
    }
    if (changed)
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::scrollContinuousToPage(int pageIndex) {
    if (m_viewMode != MangaViewMode::ContinuousScroll || pageIndex < 0 || pageIndex >= m_pageLabels.size())
        return;
    if (m_canvasLayout)
        m_canvasLayout->activate();
    m_ignoreScrollUpdate = true;
    const int y = m_pageLabels[pageIndex]->y();
    m_scrollArea->verticalScrollBar()->setValue(y);
    m_ignoreScrollUpdate = false;
}

void MangaStageWindow::onScrollValueChanged() {
    if (m_ignoreScrollUpdate || !m_hasChapter || m_viewMode != MangaViewMode::ContinuousScroll || m_pageLabels.isEmpty())
        return;

    const int midY = m_scrollArea->verticalScrollBar()->value() + (m_scrollArea->viewport()->height() / 2);
    int bestIdx = m_currentPage;
    for (int i = 0; i < m_pageLabels.size(); ++i) {
        const QLabel *lbl = m_pageLabels[i];
        if (midY >= lbl->y() && midY <= lbl->y() + lbl->height() + 8) {
            bestIdx = i;
            break;
        }
    }
    if (bestIdx != m_currentPage) {
        m_currentPage = bestIdx;
        requestWindowAround(m_currentPage);
        updateHud();
        scheduleProgressSync();
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
    }
}

void MangaStageWindow::stepPage(int logicalDelta) {
    if (!m_hasChapter)
        return;
    const int next = m_currentPage + logicalDelta;
    if (next < 0) {
        Q_EMIT chapterStepRequested(-1);
        return;
    }
    if (next >= m_chapter.pages) {
        Q_EMIT chapterStepRequested(1);
        return;
    }
    goToPage(next, true);
}

void MangaStageWindow::stepHorizontal(int visualDelta) {
    const int logical = (m_direction == ReadingDirection::Rtl) ? -visualDelta : visualDelta;
    stepPage(logical);
}

void MangaStageWindow::scrollVertical(int deltaPixels) {
    if (!m_hasChapter || deltaPixels == 0)
        return;
    auto *sb = m_scrollArea->verticalScrollBar();
    sb->setValue(sb->value() + deltaPixels);
}

void MangaStageWindow::scrollHorizontal(int deltaPixels) {
    if (!m_hasChapter || deltaPixels == 0)
        return;
    auto *sb = m_scrollArea->horizontalScrollBar();
    sb->setValue(sb->value() + deltaPixels);
}

bool MangaStageWindow::canPanVertically() const {
    return m_hasChapter && m_scrollArea && m_scrollArea->verticalScrollBar()->maximum() > 4;
}

bool MangaStageWindow::canPanHorizontally() const {
    return m_hasChapter && m_scrollArea && m_scrollArea->horizontalScrollBar()->maximum() > 4;
}

bool MangaStageWindow::panOrStepHorizontal(int visualDelta, int pixels) {
    if (!m_hasChapter)
        return false;
    if (canPanHorizontally()) {
        auto *sb = m_scrollArea->horizontalScrollBar();
        if (visualDelta < 0 && sb->value() > 2) {
            sb->setValue(sb->value() - pixels);
            return true;
        }
        if (visualDelta > 0 && sb->value() < sb->maximum() - 2) {
            sb->setValue(sb->value() + pixels);
            return true;
        }
    }
    stepHorizontal(visualDelta);
    return false;
}

bool MangaStageWindow::panOrStepVertical(int dir, int pixels) {
    if (!m_hasChapter)
        return false;
    if (canPanVertically() && (m_viewMode != MangaViewMode::FitHeight || m_zoomPercent > 100)) {
        scrollVertical(dir < 0 ? -pixels : pixels);
        return true;
    }
    stepPage(dir < 0 ? -1 : 1);
    return false;
}

void MangaStageWindow::applyChapterInfo(int chapterId, int pages, int format) {
    if (!m_hasChapter || m_chapter.id != chapterId)
        return;
    bool changed = false;
    if (pages > 0 && m_chapter.pages != pages) {
        m_chapter.pages = pages;
        changed = true;
    }
    if (format > 0 && m_chapter.format != format) {
        m_chapter.format = format;
        changed = true;
    }
    if (!changed)
        return;
    m_currentPage = std::clamp(m_currentPage, 0, std::max(0, m_chapter.pages - 1));
    rebuildCanvas();
    if (m_chapter.format == 3 && !m_pageLabels.isEmpty()) {
        m_pageLabels[0]->setText(
            QStringLiteral("This item is an EPUB book (MangaFormat.Epub).\nOpen EPUB books in DuoRead."));
    } else {
        requestWindowAround(m_currentPage);
    }
    updateHud();
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::flushReadingProgress() {
    flushProgressSync();
}

void MangaStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !m_stack || !deckContent)
        return;
    if (m_stack->currentIndex() != 2)
        m_preDockIdx = m_stack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_stack->setCurrentIndex(2);
}

void MangaStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost || !m_stack)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_stack->currentIndex() == 2)
        m_stack->setCurrentIndex(m_hasChapter ? 1 : 0);
}

bool MangaStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

void MangaStageWindow::closeEvent(QCloseEvent *event) {
    flushProgressSync();
    QWidget::closeEvent(event);
}

void MangaStageWindow::updateHud() {
    if (!m_hasChapter) {
        m_hudPill->hide();
        return;
    }
    m_hudPill->setText(QStringLiteral("%1 / %2 · %3 · %4")
                           .arg(m_currentPage + 1)
                           .arg(std::max(1, m_chapter.pages))
                           .arg(mangaViewModeLabel(m_viewMode),
                                m_direction == ReadingDirection::Rtl ? QStringLiteral("RTL") : QStringLiteral("LTR")));
    m_hudPill->adjustSize();
    m_hudPill->move(std::max(12, width() - m_hudPill->width() - 16),
                    std::max(12, height() - m_hudPill->height() - 14));
    m_hudPill->raise();
}

void MangaStageWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_hasChapter) {
        if (m_viewMode == MangaViewMode::ContinuousScroll) {
            for (int i = 0; i < m_pageLabels.size(); ++i)
                renderLoadedPageSlot(i);
        } else {
            renderLoadedPageSlot(0);
        }
        updateHud();
    }
}

void MangaStageWindow::mousePressEvent(QMouseEvent *event) {
    if (m_hasChapter && event->button() == Qt::LeftButton) {
        if (!m_loadedPages.contains(m_currentPage) && m_client)
            requestWindowAround(m_currentPage);
        if (m_viewMode != MangaViewMode::ContinuousScroll) {
            const double xRatio = event->position().x() / std::max(1, width());
            if (xRatio < 0.35) {
                stepHorizontal(-1);
                event->accept();
                return;
            }
            if (xRatio > 0.65) {
                stepHorizontal(1);
                event->accept();
                return;
            }
        }
    }
    QWidget::mousePressEvent(event);
}

void MangaStageWindow::keyPressEvent(QKeyEvent *event) {
    if (m_hasChapter) {
        switch (event->key()) {
        case Qt::Key_Left:
            panOrStepHorizontal(-1, 120);
            event->accept();
            return;
        case Qt::Key_Right:
            panOrStepHorizontal(1, 120);
            event->accept();
            return;
        case Qt::Key_Up:
            panOrStepVertical(-1, 120);
            event->accept();
            return;
        case Qt::Key_Down:
            panOrStepVertical(1, 120);
            event->accept();
            return;
        case Qt::Key_PageUp:
            Q_EMIT chapterStepRequested(-1);
            event->accept();
            return;
        case Qt::Key_PageDown:
            Q_EMIT chapterStepRequested(1);
            event->accept();
            return;
        case Qt::Key_Escape:
            Q_EMIT closeRequested();
            event->accept();
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

// ---------------------------------------------------------------------------
// MangaDeckWindow (Bottom Screen DP-1 800x600)
// ---------------------------------------------------------------------------

MangaDeckWindow::MangaDeckWindow(KavitaClient *client, MangaStageWindow *stageWin, QWidget *parent)
    : QWidget(parent),
      m_client(client),
      m_stageWin(stageWin),
      m_gamepad(new duoshared::DuoGamepad(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoManga Deck"));

    m_cfg = m_client ? m_client->config() : KavitaConfigStore::load();
    m_horizRepeatClock.start();

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    syncReaderControlState();

    m_gamepadTimer = new QTimer(this);
    m_gamepadTimer->setInterval(16);
    connect(m_gamepadTimer, &QTimer::timeout, this, &MangaDeckWindow::onGamepadTick);
    m_gamepadTimer->start();

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(15000);
    connect(m_telemetryTimer, &QTimer::timeout, this, &MangaDeckWindow::updateTelemetry);
    m_telemetryTimer->start();
    updateTelemetry();

    if (m_client) {
        connect(m_client, &KavitaClient::serverPinged, this, &MangaDeckWindow::onServerPinged);
        connect(m_client, &KavitaClient::authenticated, this, &MangaDeckWindow::onAuthenticated);
        connect(m_client, &KavitaClient::librariesLoaded, this, &MangaDeckWindow::onLibrariesLoaded);
        connect(m_client, &KavitaClient::onDeckLoaded, this, &MangaDeckWindow::onOnDeckLoaded);
        connect(m_client, &KavitaClient::librarySeriesLoaded, this, &MangaDeckWindow::onLibrarySeriesLoaded);
        connect(m_client, &KavitaClient::searchResultsLoaded, this, &MangaDeckWindow::onSearchResultsLoaded);
        connect(m_client, &KavitaClient::seriesVolumesLoaded, this, &MangaDeckWindow::onSeriesVolumesLoaded);
        connect(m_client, &KavitaClient::opdsCatalogLoaded, this, &MangaDeckWindow::onOpdsCatalogLoaded);
        connect(m_client, &KavitaClient::chapterInfoLoaded, this, &MangaDeckWindow::onChapterInfoLoaded);
        connect(m_client, &KavitaClient::coverReady, this, &MangaDeckWindow::onCoverReady);
        connect(m_client, &KavitaClient::offlineDownloadProgress, this, &MangaDeckWindow::onOfflineDownloadProgress);
        connect(m_client, &KavitaClient::offlineDownloadFinished, this, &MangaDeckWindow::onOfflineDownloadFinished);
    }

    if (m_stageWin) {
        connect(m_stageWin, &MangaStageWindow::chapterStateChanged, this, &MangaDeckWindow::onStageChapterStateChanged);
        connect(m_stageWin, &MangaStageWindow::chapterStepRequested, this, &MangaDeckWindow::onStageChapterStepRequested);
        connect(m_stageWin, &MangaStageWindow::closeRequested, this, [this]() {
            if (m_stageWin)
                m_stageWin->closeChapter();
            switchModeTab(0);
        });
    }

    m_oskWatcher = new duoshared::DuoOskWatcher(this);
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskMirror();
    });
    for (QLineEdit *ed : {m_serverEdit, m_userEdit, m_passEdit, m_searchEdit}) {
        if (ed)
            connect(ed, &QLineEdit::textChanged, this, [this]() { syncOskMirror(); });
    }
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *) {
        if (m_oskWatcher && m_oskWatcher->isKeyboardOpen())
            syncOskMirror();
    });

    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if (m_stageWin && m_stageWin->hasActiveChapter()) {
            switch (btn) {
            case B::L1: onStageChapterStepRequested(-1); break;
            case B::R1: onStageChapterStepRequested(1); break;
            case B::DpadLeft:
                m_stageWin->panOrStepHorizontal(-1, 120);
                break;
            case B::DpadRight:
                m_stageWin->panOrStepHorizontal(1, 120);
                break;
            case B::DpadUp:
                m_stageWin->panOrStepVertical(-1, 120);
                break;
            case B::DpadDown:
                m_stageWin->panOrStepVertical(1, 120);
                break;
            case B::East:
                if (m_dimOverlay->isVisible())
                    m_dimOverlay->hide();
                else {
                    m_stageWin->closeChapter();
                    switchModeTab(0);
                }
                break;
            case B::South:
                if (m_dimOverlay->isVisible())
                    m_dimOverlay->hide();
                else {
                    updateDimDetails();
                    m_dimOverlay->setGeometry(rect());
                    m_dimOverlay->show();
                    m_dimOverlay->raise();
                }
                break;
            default: break;
            }
            return;
        }

        // Library / Login navigation via controller when no active chapter
        if (m_rootStack->currentIndex() != 1 || m_modeStack->currentIndex() != 0)
            return;
        QListWidget *activeList = nullptr;
        switch (m_libListStack->currentIndex()) {
        case 0: activeList = m_onDeckList; break;
        case 1: activeList = m_libSeriesList; break;
        case 2: activeList = m_offlineList; break;
        case 3: activeList = m_searchList; break;
        default: break;
        }
        if (btn == B::L1) {
            const int prev = std::max(0, m_libListStack->currentIndex() - 1);
            if (prev == 2) refreshOfflineList();
            switchLibSubTab(prev);
        } else if (btn == B::R1) {
            const int next = std::min(3, m_libListStack->currentIndex() + 1);
            if (next == 2) refreshOfflineList();
            switchLibSubTab(next);
        } else if (btn == B::DpadUp && activeList && activeList->count() > 0) {
            const int row = std::max(0, activeList->currentRow() - 1);
            activeList->setCurrentRow(row);
        } else if (btn == B::DpadDown && activeList && activeList->count() > 0) {
            const int row = std::min(activeList->count() - 1, activeList->currentRow() + 1);
            activeList->setCurrentRow(row);
        } else if (btn == B::South) {
            if (activeList && activeList->currentRow() >= 0)
                activeList->itemClicked(activeList->currentItem());
            else if (m_readSelectedBtn && m_readSelectedBtn->isEnabled())
                m_readSelectedBtn->click();
        }
    });
}

void MangaDeckWindow::buildUi() {
    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setContentsMargins(0, 0, 0, 0);
    m_rootLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoManga"), this);
    m_oskPlaceholder->hide();
    m_rootLayout->addWidget(m_oskPlaceholder);

    m_rootStack = new QStackedWidget(this);
    m_rootLayout->addWidget(m_rootStack, 1);

    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createMainPage());

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, this, [this]() {
        m_dimOverlay->hide();
    });

    m_rootStack->setCurrentIndex(0);
}

QWidget *MangaDeckWindow::createLoginPage() {
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("PageContainer"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(10);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(10);
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoManga));
    auto *title = new QLabel(QStringLiteral("DuoManga — Kavita"), page);
    title->setObjectName(QStringLiteral("PageTitle"));

    m_loginThemeBtn = new QPushButton(duoshared::themeModeDisplayName(duoshared::parseThemeMode(m_cfg.themeMode)), page);
    m_loginThemeBtn->setMinimumWidth(140);
    connect(m_loginThemeBtn, &QPushButton::clicked, this, [this]() {
        const auto next = (duoshared::parseThemeMode(m_cfg.themeMode) == duoshared::ThemeMode::Amoled)
                              ? duoshared::ThemeMode::Midnight
                              : duoshared::ThemeMode::Amoled;
        setThemeMode(next, true);
    });

    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumWidth(88);
    connect(quitBtn, &QPushButton::clicked, this, &MangaDeckWindow::quitRequested);

    topRow->addWidget(iconLbl);
    topRow->addWidget(title, 1);
    topRow->addWidget(m_loginThemeBtn);
    topRow->addWidget(quitBtn);
    lay->addLayout(topRow);

    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(8);
    m_authRestBtn = new QPushButton(QStringLiteral("Kavita Server (REST)"), page);
    m_authOpdsBtn = new QPushButton(QStringLiteral("OPDS / OPDS-PSE Feed"), page);
    m_authRestBtn->setCheckable(true);
    m_authOpdsBtn->setCheckable(true);
    const bool isOpds = (m_cfg.authMode == QLatin1String("opds"));
    m_authRestBtn->setChecked(!isOpds);
    m_authOpdsBtn->setChecked(isOpds);
    connect(m_authRestBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.authMode = QStringLiteral("rest");
        m_authRestBtn->setChecked(true);
        m_authOpdsBtn->setChecked(false);
        m_restCredWidget->setVisible(true);
        m_serverEdit->setPlaceholderText(QStringLiteral("http://your-kavita-server:5000"));
        m_signInBtn->setText(QStringLiteral("Sign In"));
    });
    connect(m_authOpdsBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.authMode = QStringLiteral("opds");
        m_authRestBtn->setChecked(false);
        m_authOpdsBtn->setChecked(true);
        m_restCredWidget->setVisible(false);
        m_serverEdit->setPlaceholderText(QStringLiteral("http://your-kavita-server:5000/api/opds/<api-key>"));
        m_signInBtn->setText(QStringLiteral("Open OPDS Feed"));
    });
    modeRow->addWidget(m_authRestBtn, 1);
    modeRow->addWidget(m_authOpdsBtn, 1);
    lay->addLayout(modeRow);

    auto *srvRow = new QHBoxLayout();
    srvRow->setSpacing(8);
    m_serverEdit = new QLineEdit(page);
    m_serverEdit->setPlaceholderText(QStringLiteral("http://your-kavita-server:5000"));
    m_serverEdit->setText(isOpds ? m_cfg.opdsUrl : m_cfg.serverUrl);
    m_serverOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_serverOskBtn->setFixedWidth(52);
    connect(m_serverOskBtn, &QPushButton::clicked, this, [this]() {
        m_serverEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable())
        m_serverOskBtn->hide();
    auto *pingBtn = new QPushButton(QStringLiteral("Check Server"), page);
    pingBtn->setMinimumWidth(140);
    connect(pingBtn, &QPushButton::clicked, this, &MangaDeckWindow::onPingServer);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &MangaDeckWindow::onPingServer);
    srvRow->addWidget(m_serverEdit, 1);
    srvRow->addWidget(m_serverOskBtn);
    srvRow->addWidget(pingBtn);
    lay->addLayout(srvRow);

    m_serverStatusLabel = new QLabel(QStringLiteral("Enter your Kavita URL or OPDS-PSE feed, or open offline chapters."), page);
    m_serverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_serverStatusLabel->setWordWrap(true);
    lay->addWidget(m_serverStatusLabel);

    m_restCredWidget = new QWidget(page);
    auto *credLay = new QVBoxLayout(m_restCredWidget);
    credLay->setContentsMargins(0, 0, 0, 0);
    credLay->setSpacing(8);
    m_userEdit = new QLineEdit(m_restCredWidget);
    m_userEdit->setPlaceholderText(QStringLiteral("Kavita Username"));
    m_userEdit->setText(m_cfg.username);
    m_passEdit = new QLineEdit(m_restCredWidget);
    m_passEdit->setPlaceholderText(QStringLiteral("Password"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &MangaDeckWindow::onLogin);
    credLay->addWidget(m_userEdit);
    credLay->addWidget(m_passEdit);
    m_restCredWidget->setVisible(!isOpds);
    lay->addWidget(m_restCredWidget);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(10);
    m_signInBtn = new QPushButton(isOpds ? QStringLiteral("Open OPDS Feed") : QStringLiteral("Sign In"), page);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_signInBtn->setMinimumHeight(50);
    connect(m_signInBtn, &QPushButton::clicked, this, &MangaDeckWindow::onLogin);

    auto *offBtn = new QPushButton(QStringLiteral("Offline Downloads"), page);
    offBtn->setMinimumHeight(50);
    connect(offBtn, &QPushButton::clicked, this, [this]() {
        refreshOfflineList();
        m_headerBar->setUserText(QStringLiteral("Offline Mode"));
        m_rootStack->setCurrentIndex(1);
        switchModeTab(0);
        switchLibSubTab(2);
    });

    btnRow->addWidget(m_signInBtn, 1);
    btnRow->addWidget(offBtn, 1);
    lay->addLayout(btnRow);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);
    lay->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

QWidget *MangaDeckWindow::createMainPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(12, 8, 12, 8);
    lay->setSpacing(8);

    m_headerBar = new duoshared::DuoHeaderBar(page);
    m_headerBar->addTab(0, QStringLiteral("Library"));
    m_headerBar->addTab(1, QStringLiteral("Reader"));
    m_headerBar->addTab(2, QStringLiteral("Settings"));
    m_headerBar->setActiveTab(0);
    connect(m_headerBar, &duoshared::DuoHeaderBar::tabSelected, this, &MangaDeckWindow::switchModeTab);
    connect(m_headerBar, &duoshared::DuoHeaderBar::quitClicked, this, &MangaDeckWindow::quitRequested);
    lay->addWidget(m_headerBar);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    m_modeStack = new QStackedWidget(page);
    m_modeStack->addWidget(createLibraryPane());
    m_modeStack->addWidget(createReaderPane());
    m_modeStack->addWidget(createSettingsPane());
    lay->addWidget(m_modeStack, 1);

    return page;
}

QWidget *MangaDeckWindow::createLibraryPane() {
    auto *pane = new QWidget(this);
    pane->setObjectName(QStringLiteral("PageContainer"));
    auto *split = new QHBoxLayout(pane);
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(10);

    // Left column: Sub-tabs + Series / Offline list
    auto *leftCol = new QVBoxLayout();
    leftCol->setSpacing(8);

    // 2x2 grid so all 4 library sub-tabs have generous touch width on 800x600 DP-1
    auto *subGrid = new QGridLayout();
    subGrid->setSpacing(6);
    m_subOnDeckBtn = new QPushButton(QStringLiteral("On Deck"), pane);
    m_subLibBtn = new QPushButton(QStringLiteral("All Series"), pane);
    m_subDownloadsBtn = new QPushButton(QStringLiteral("Offline"), pane);
    m_subSearchBtn = new QPushButton(QStringLiteral("Search"), pane);
    for (QPushButton *b : {m_subOnDeckBtn, m_subLibBtn, m_subDownloadsBtn, m_subSearchBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(44);
    }
    connect(m_subOnDeckBtn, &QPushButton::clicked, this, [this]() { switchLibSubTab(0); });
    connect(m_subLibBtn, &QPushButton::clicked, this, [this]() { switchLibSubTab(1); });
    connect(m_subDownloadsBtn, &QPushButton::clicked, this, [this]() {
        refreshOfflineList();
        switchLibSubTab(2);
    });
    connect(m_subSearchBtn, &QPushButton::clicked, this, [this]() { switchLibSubTab(3); });

    subGrid->addWidget(m_subOnDeckBtn, 0, 0);
    subGrid->addWidget(m_subLibBtn, 0, 1);
    subGrid->addWidget(m_subDownloadsBtn, 1, 0);
    subGrid->addWidget(m_subSearchBtn, 1, 1);
    leftCol->addLayout(subGrid);

    auto *opdsRow = new QHBoxLayout();
    opdsRow->setSpacing(6);
    m_opdsBackBtn = new QPushButton(QStringLiteral("◀ Back"), pane);
    m_opdsBackBtn->setMinimumHeight(38);
    m_opdsBackBtn->setVisible(false);
    connect(m_opdsBackBtn, &QPushButton::clicked, this, [this]() {
        if (m_opdsHistory.isEmpty())
            return;
        const QString prevUrl = m_opdsHistory.takeLast();
        navigateOpds(prevUrl, false);
    });
    m_opdsTitleLabel = new QLabel(QStringLiteral("OPDS Feed"), pane);
    m_opdsTitleLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_opdsTitleLabel->setVisible(false);
    opdsRow->addWidget(m_opdsBackBtn);
    opdsRow->addWidget(m_opdsTitleLabel, 1);
    leftCol->addLayout(opdsRow);

    m_libListStack = new QStackedWidget(pane);

    // Sub 0: On Deck / OPDS Catalog
    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);
    m_onDeckList = new QListWidget(m_libListStack);
    m_onDeckList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_onDeckList);
    duoshared::attachAlphabetFastScroll(m_onDeckList, mangaAccent);
    connect(m_onDeckList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_onDeckList->row(it);
        if (idx >= 0 && idx < m_onDeckSeries.size())
            selectSeries(m_onDeckSeries[idx]);
    });
    m_libListStack->addWidget(m_onDeckList);

    // Sub 1: Libraries + Series
    auto *libPage = new QWidget(m_libListStack);
    auto *libLay = new QVBoxLayout(libPage);
    libLay->setContentsMargins(0, 0, 0, 0);
    libLay->setSpacing(6);
    auto *filterScroll = new QScrollArea(libPage);
    filterScroll->setFixedHeight(50);
    filterScroll->setWidgetResizable(true);
    duoshared::enableHorizontalTouchScroll(filterScroll);
    m_libFilterBar = new QWidget(filterScroll);
    auto *filterLay = new QHBoxLayout(m_libFilterBar);
    filterLay->setContentsMargins(0, 0, 0, 0);
    filterLay->setSpacing(6);
    filterScroll->setWidget(m_libFilterBar);

    auto *unreadRow = new QHBoxLayout();
    unreadRow->setSpacing(6);
    m_filterAllBtn = new QPushButton(QStringLiteral("All"), libPage);
    m_filterUnreadBtn = new QPushButton(QStringLiteral("Unread"), libPage);
    for (QPushButton *fb : {m_filterAllBtn, m_filterUnreadBtn}) {
        fb->setCheckable(true);
        fb->setMinimumHeight(34);
    }
    m_filterAllBtn->setChecked(true);
    connect(m_filterAllBtn, &QPushButton::clicked, this, [this]() {
        m_libUnreadOnly = false;
        m_filterAllBtn->setChecked(true);
        m_filterUnreadBtn->setChecked(false);
        applyLibSeriesFilter();
    });
    connect(m_filterUnreadBtn, &QPushButton::clicked, this, [this]() {
        m_libUnreadOnly = true;
        m_filterAllBtn->setChecked(false);
        m_filterUnreadBtn->setChecked(true);
        applyLibSeriesFilter();
    });
    unreadRow->addWidget(m_filterAllBtn);
    unreadRow->addWidget(m_filterUnreadBtn);
    unreadRow->addStretch(1);

    m_libSeriesList = new QListWidget(libPage);
    m_libSeriesList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_libSeriesList);
    duoshared::attachAlphabetFastScroll(m_libSeriesList, mangaAccent);
    connect(m_libSeriesList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_libSeriesList->row(it);
        if (idx >= 0 && idx < m_libSeries.size())
            selectSeries(m_libSeries[idx]);
    });
    libLay->addWidget(filterScroll);
    libLay->addLayout(unreadRow);
    libLay->addWidget(m_libSeriesList, 1);
    m_libListStack->addWidget(libPage);

    // Sub 2: Offline chapters
    auto *offPage = new QWidget(m_libListStack);
    auto *offLay = new QVBoxLayout(offPage);
    offLay->setContentsMargins(0, 0, 0, 0);
    offLay->setSpacing(6);
    m_offlineStatusLabel = new QLabel(QStringLiteral("Offline Chapters (0)"), offPage);
    m_offlineStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_offlineList = new QListWidget(offPage);
    duoshared::enableTouchScroll(m_offlineList);
    duoshared::attachAlphabetFastScroll(m_offlineList, mangaAccent);
    connect(m_offlineList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_offlineList->row(it);
        if (idx >= 0 && idx < m_offlineChapters.size() && m_stageWin) {
            m_seriesChapters = m_offlineChapters;
            m_selectedChapterRow = idx;
            rebuildChaptersListWidget();
            m_chaptersList->setCurrentRow(idx);
            m_readSelectedBtn->setEnabled(true);
            m_downloadSelectedBtn->setEnabled(true);
            m_downloadSelectedBtn->setText(QStringLiteral("Delete Offline"));
            m_stageWin->openChapter(m_offlineChapters[idx]);
            switchModeTab(1);
        }
    });
    offLay->addWidget(m_offlineStatusLabel);
    offLay->addWidget(m_offlineList, 1);
    m_libListStack->addWidget(offPage);

    // Sub 3: Search
    auto *srchPage = new QWidget(m_libListStack);
    auto *srchLay = new QVBoxLayout(srchPage);
    srchLay->setContentsMargins(0, 0, 0, 0);
    srchLay->setSpacing(6);
    auto *srchBar = new QHBoxLayout();
    srchBar->setSpacing(6);
    m_searchEdit = new QLineEdit(srchPage);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search manga or comics..."));
    m_searchOskBtn = new QPushButton(QStringLiteral("⌨"), srchPage);
    m_searchOskBtn->setFixedWidth(50);
    connect(m_searchOskBtn, &QPushButton::clicked, this, []() { duoshared::DuoOskWatcher::toggleOsk(); });
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable())
        m_searchOskBtn->hide();
    auto *goBtn = new QPushButton(QStringLiteral("Go"), srchPage);
    goBtn->setObjectName(QStringLiteral("PrimaryButton"));
    goBtn->setMinimumWidth(78);
    auto triggerSearch = [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        m_searchSeries.clear();
        m_searchList->clear();
        setLoading(true);
        m_client->searchSeries(m_searchEdit->text());
    };
    connect(goBtn, &QPushButton::clicked, this, triggerSearch);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, triggerSearch);
    srchBar->addWidget(m_searchEdit, 1);
    srchBar->addWidget(m_searchOskBtn);
    srchBar->addWidget(goBtn);
    m_searchList = new QListWidget(srchPage);
    m_searchList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_searchList);
    connect(m_searchList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_searchList->row(it);
        if (idx >= 0 && idx < m_searchSeries.size())
            selectSeries(m_searchSeries[idx]);
    });
    srchLay->addLayout(srchBar);
    srchLay->addWidget(m_searchList, 1);
    m_libListStack->addWidget(srchPage);

    leftCol->addWidget(m_libListStack, 1);
    split->addLayout(leftCol, 5);

    // Right column: Selected Series Showcase + Chapter List
    auto *rightCard = new QFrame(pane);
    rightCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rightLay = new QVBoxLayout(rightCard);
    rightLay->setContentsMargins(10, 10, 10, 10);
    rightLay->setSpacing(8);

    auto *headRow = new QHBoxLayout();
    headRow->setSpacing(10);
    m_seriesCoverLabel = new QLabel(rightCard);
    m_seriesCoverLabel->setFixedSize(kDetailCoverW, kDetailCoverH);
    m_seriesCoverLabel->setAlignment(Qt::AlignCenter);
    m_seriesCoverLabel->setStyleSheet(QStringLiteral("background-color: #101018; border: 1px solid #232332; border-radius: 10px;"));
    m_seriesCoverLabel->setText(QStringLiteral("Cover"));

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(4);
    m_seriesTitleLabel = new QLabel(QStringLiteral("Select a Series"), rightCard);
    m_seriesTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_seriesTitleLabel->setWordWrap(true);
    m_seriesMetaLabel = new QLabel(QStringLiteral("Tap a series on the left to load chapters."), rightCard);
    m_seriesMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_seriesMetaLabel->setWordWrap(true);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_readSelectedBtn = new QPushButton(QStringLiteral(" Read"), rightCard);
    m_readSelectedBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_readSelectedBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 16));
    m_readSelectedBtn->setIconSize(QSize(16, 16));
    m_readSelectedBtn->setEnabled(false);
    connect(m_readSelectedBtn, &QPushButton::clicked, this, [this]() {
        const int row = (m_selectedChapterRow >= 0) ? m_selectedChapterRow : 0;
        openChapterAtRow(row, -1);
    });

    m_downloadSelectedBtn = new QPushButton(QStringLiteral("⬇ Offline"), rightCard);
    m_downloadSelectedBtn->setEnabled(false);
    connect(m_downloadSelectedBtn, &QPushButton::clicked, this, [this]() {
        const int row = (m_selectedChapterRow >= 0) ? m_selectedChapterRow : 0;
        if (row < 0 || row >= m_seriesChapters.size())
            return;
        const KavitaChapter &ch = m_seriesChapters[row];
        if (ch.isDownloadedOffline) {
            KavitaConfigStore::removeOfflineChapter(ch.uniqueKey());
            m_client->refreshOfflineIndex();
            m_seriesChapters[row].isDownloadedOffline = false;
            updateChapterRowDisplay(row);
            m_downloadSelectedBtn->setText(QStringLiteral("⬇ Offline"));
            refreshOfflineList();
        } else {
            m_downloadingChapterKey = ch.uniqueKey();
            m_downloadSelectedBtn->setEnabled(false);
            m_downloadSelectedBtn->setText(QStringLiteral("Downloading..."));
            m_client->downloadChapterOffline(ch);
        }
    });

    actRow->addWidget(m_readSelectedBtn, 1);
    actRow->addWidget(m_downloadSelectedBtn, 1);

    metaCol->addWidget(m_seriesTitleLabel);
    metaCol->addWidget(m_seriesMetaLabel);
    metaCol->addStretch(1);
    metaCol->addLayout(actRow);
    headRow->addWidget(m_seriesCoverLabel);
    headRow->addLayout(metaCol, 1);
    rightLay->addLayout(headRow);

    auto *chHdr = new QLabel(QStringLiteral("Chapters (tap to read · ⬇ saves offline)"), rightCard);
    chHdr->setObjectName(QStringLiteral("SectionHeading"));
    rightLay->addWidget(chHdr);

    m_chaptersList = new QListWidget(rightCard);
    duoshared::enableTouchScroll(m_chaptersList);
    connect(m_chaptersList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= m_seriesChapters.size())
            return;
        m_selectedChapterRow = row;
        updateReadButtonLabel();
        const auto &ch = m_seriesChapters[row];
        if (!m_downloadingChapterKey.isEmpty() && ch.uniqueKey() == m_downloadingChapterKey) {
            m_downloadSelectedBtn->setEnabled(false);
            m_downloadSelectedBtn->setText(QStringLiteral("Downloading..."));
        } else {
            m_downloadSelectedBtn->setEnabled(m_downloadingChapterKey.isEmpty());
            m_downloadSelectedBtn->setText(
                ch.isDownloadedOffline ? QStringLiteral("Delete Offline") : QStringLiteral("⬇ Offline"));
        }
    });
    connect(m_chaptersList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int row = m_chaptersList->row(it);
        if (row >= 0 && row < m_seriesChapters.size()) {
            m_selectedChapterRow = row;
            openChapterAtRow(row, -1);
        }
    });
    rightLay->addWidget(m_chaptersList, 1);

    split->addWidget(rightCard, 6);
    switchLibSubTab(0);
    return pane;
}

QWidget *MangaDeckWindow::createReaderPane() {
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("PageContainer"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *pane = new QWidget(scroll);
    pane->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(8);

    // Header bar inside Reader pane
    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(8);
    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(1);
    m_readerTitleLabel = new QLabel(QStringLiteral("No chapter open"), pane);
    m_readerTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_readerSubtitleLabel = new QLabel(QStringLiteral("Open a chapter from Library to begin reading"), pane);
    m_readerSubtitleLabel->setObjectName(QStringLiteral("PlayStats"));
    titleCol->addWidget(m_readerTitleLabel);
    titleCol->addWidget(m_readerSubtitleLabel);

    m_deviceStatusLabel = new QLabel(duoshared::readDeviceTelemetry(), pane);
    m_deviceStatusLabel->setObjectName(QStringLiteral("DeviceStatus"));

    auto *dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), pane);
    dimBtn->setMinimumWidth(116);
    connect(dimBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stageWin)
            return;
        updateDimDetails();
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
    });

    auto *closeBtn = new QPushButton(QStringLiteral("Close"), pane);
    closeBtn->setObjectName(QStringLiteral("DangerButton"));
    closeBtn->setMinimumWidth(92);
    connect(closeBtn, &QPushButton::clicked, this, [this]() {
        if (m_dimOverlay && m_dimOverlay->isVisible())
            m_dimOverlay->hide();
        if (m_stageWin)
            m_stageWin->closeChapter();
        switchModeTab(0);
    });

    hdrRow->addLayout(titleCol, 1);
    hdrRow->addWidget(m_deviceStatusLabel);
    hdrRow->addWidget(dimBtn);
    hdrRow->addWidget(closeBtn);
    lay->addLayout(hdrRow);

    // Page scrub slider
    auto *scrubRow = new QHBoxLayout();
    scrubRow->setSpacing(8);
    m_pageLeftLabel = new QLabel(QStringLiteral("P. 1"), pane);
    m_pageLeftLabel->setMinimumWidth(52);
    m_pageSlider = new duoshared::TouchSlider(Qt::Horizontal, pane);
    m_pageSlider->setRange(0, 0);
    connect(m_pageSlider, &QSlider::sliderPressed, this, [this]() {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->showPageScrub(m_pageSlider->value(), m_stageWin->totalPages(), m_readerTitleLabel->text());
    });
    connect(m_pageSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_pageLeftLabel->setText(QStringLiteral("P. %1").arg(val + 1));
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->showPageScrub(val, m_stageWin->totalPages(), m_readerTitleLabel->text());
    });
    connect(m_pageSlider, &QSlider::sliderReleased, this, [this]() {
        if (m_stageWin) {
            m_stageWin->hidePageScrub();
            if (m_stageWin->hasActiveChapter())
                m_stageWin->goToPage(m_pageSlider->value(), true);
        }
    });
    m_pageRightLabel = new QLabel(QStringLiteral("/ 1"), pane);
    m_pageRightLabel->setMinimumWidth(52);
    m_pageRightLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    scrubRow->addWidget(m_pageLeftLabel);
    scrubRow->addWidget(m_pageSlider, 1);
    scrubRow->addWidget(m_pageRightLabel);
    lay->addLayout(scrubRow);

    // Page & Chapter transport buttons
    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(8);
    m_prevChBtn = new QPushButton(QStringLiteral("⏮ Ch"), pane);
    m_prevPageBtn = new QPushButton(QStringLiteral("◀ Prev Page"), pane);
    m_nextPageBtn = new QPushButton(QStringLiteral("Next Page ▶"), pane);
    m_nextChBtn = new QPushButton(QStringLiteral("Ch ⏭"), pane);
    m_prevChBtn->setObjectName(QStringLiteral("TransportButton"));
    m_nextChBtn->setObjectName(QStringLiteral("TransportButton"));
    m_prevPageBtn->setObjectName(QStringLiteral("TransportPlayButton"));
    m_nextPageBtn->setObjectName(QStringLiteral("TransportPlayButton"));

    connect(m_prevChBtn, &QPushButton::clicked, this, [this]() { onStageChapterStepRequested(-1); });
    connect(m_nextChBtn, &QPushButton::clicked, this, [this]() { onStageChapterStepRequested(1); });
    connect(m_prevPageBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin) m_stageWin->stepPage(-1);
    });
    connect(m_nextPageBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin) m_stageWin->stepPage(1);
    });

    transRow->addWidget(m_prevChBtn, 1);
    transRow->addWidget(m_prevPageBtn, 2);
    transRow->addWidget(m_nextPageBtn, 2);
    transRow->addWidget(m_nextChBtn, 1);
    lay->addLayout(transRow);

    // View Mode selector card (Continuous Scroll vs Fit Width vs Fit Height)
    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(8);
    auto *modeLbl = new QLabel(QStringLiteral("Layout:"), pane);
    modeLbl->setObjectName(QStringLiteral("SectionHeading"));
    modeLbl->setMinimumWidth(72);
    m_viewContBtn = new QPushButton(QStringLiteral("Continuous Scroll"), pane);
    m_viewWidthBtn = new QPushButton(QStringLiteral("Fit Width"), pane);
    m_viewHeightBtn = new QPushButton(QStringLiteral("Fit Height"), pane);
    for (QPushButton *b : {m_viewContBtn, m_viewWidthBtn, m_viewHeightBtn})
        b->setCheckable(true);
    auto setMode = [this](MangaViewMode vm) {
        m_cfg.viewMode = mangaViewModeKey(vm);
        if (m_stageWin)
            m_stageWin->setViewMode(vm);
        saveConfig();
        syncReaderControlState();
    };
    connect(m_viewContBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::ContinuousScroll); });
    connect(m_viewWidthBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::FitWidth); });
    connect(m_viewHeightBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::FitHeight); });
    modeRow->addWidget(modeLbl);
    modeRow->addWidget(m_viewContBtn, 2);
    modeRow->addWidget(m_viewWidthBtn, 1);
    modeRow->addWidget(m_viewHeightBtn, 1);
    lay->addLayout(modeRow);

    // Direction + Zoom row
    auto *dirRow = new QHBoxLayout();
    dirRow->setSpacing(8);
    auto *dirLbl = new QLabel(QStringLiteral("Order:"), pane);
    dirLbl->setObjectName(QStringLiteral("SectionHeading"));
    dirLbl->setMinimumWidth(72);
    m_dirRtlBtn = new QPushButton(QStringLiteral("RTL (Manga)"), pane);
    m_dirLtrBtn = new QPushButton(QStringLiteral("LTR (Comic)"), pane);
    m_dirRtlBtn->setCheckable(true);
    m_dirLtrBtn->setCheckable(true);
    auto setDir = [this](ReadingDirection rd) {
        m_cfg.readingDirection = readingDirectionKey(rd);
        if (m_stageWin)
            m_stageWin->setReadingDirection(rd);
        saveConfig();
        syncReaderControlState();
    };
    connect(m_dirRtlBtn, &QPushButton::clicked, this, [setDir]() { setDir(ReadingDirection::Rtl); });
    connect(m_dirLtrBtn, &QPushButton::clicked, this, [setDir]() { setDir(ReadingDirection::Ltr); });

    auto *zoomOutBtn = new QPushButton(QStringLiteral("Zoom -"), pane);
    m_zoomLabel = new QLabel(QStringLiteral("100%"), pane);
    m_zoomLabel->setMinimumWidth(54);
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    auto *zoomInBtn = new QPushButton(QStringLiteral("Zoom +"), pane);
    auto bumpZoom = [this](int delta) {
        m_cfg.zoomPercent = std::clamp(m_cfg.zoomPercent + delta, 100, 175);
        if (m_stageWin)
            m_stageWin->setZoomPercent(m_cfg.zoomPercent);
        saveConfig();
        syncReaderControlState();
    };
    connect(zoomOutBtn, &QPushButton::clicked, this, [bumpZoom]() { bumpZoom(-25); });
    connect(zoomInBtn, &QPushButton::clicked, this, [bumpZoom]() { bumpZoom(25); });

    dirRow->addWidget(dirLbl);
    dirRow->addWidget(m_dirRtlBtn, 2);
    dirRow->addWidget(m_dirLtrBtn, 2);
    dirRow->addWidget(zoomOutBtn, 1);
    dirRow->addWidget(m_zoomLabel);
    dirRow->addWidget(zoomInBtn, 1);
    lay->addLayout(dirRow);

    // Joystick scroll speed + AMOLED/Midnight theme sync row
    auto *botRow = new QHBoxLayout();
    botRow->setSpacing(8);
    auto *spdLbl = new QLabel(QStringLiteral("Stick:"), pane);
    spdLbl->setObjectName(QStringLiteral("SectionHeading"));
    spdLbl->setMinimumWidth(72);
    botRow->addWidget(spdLbl);
    const QVector<QPair<int, QString>> speeds{{2, QStringLiteral("Slow")}, {3, QStringLiteral("Normal")}, {5, QStringLiteral("Fast")}};
    for (const auto &sp : speeds) {
        auto *b = new QPushButton(sp.second, pane);
        b->setCheckable(true);
        const int v = sp.first;
        connect(b, &QPushButton::clicked, this, [this, v]() {
            m_cfg.scrollSpeed = v;
            saveConfig();
            syncReaderControlState();
        });
        m_speedBtns.append({v, b});
        botRow->addWidget(b, 1);
    }

    m_readerAmoledBtn = new QPushButton(QStringLiteral("AMOLED Black"), pane);
    m_readerMidnightBtn = new QPushButton(QStringLiteral("Midnight Slate"), pane);
    m_readerAmoledBtn->setCheckable(true);
    m_readerMidnightBtn->setCheckable(true);
    connect(m_readerAmoledBtn, &QPushButton::clicked, this, [this]() { setThemeMode(duoshared::ThemeMode::Amoled); });
    connect(m_readerMidnightBtn, &QPushButton::clicked, this, [this]() { setThemeMode(duoshared::ThemeMode::Midnight); });
    botRow->addWidget(m_readerAmoledBtn, 2);
    botRow->addWidget(m_readerMidnightBtn, 2);
    lay->addLayout(botRow);
    lay->addStretch(1);

    scroll->setWidget(pane);
    return scroll;
}

QWidget *MangaDeckWindow::createSettingsPane() {
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("PageContainer"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *inner = new QWidget(scroll);
    inner->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(inner);
    lay->setContentsMargins(10, 8, 10, 8);
    lay->setSpacing(10);

    m_settingsThemeCombo = new QComboBox(inner);
    m_settingsThemeCombo->addItem(QStringLiteral("AMOLED Black (True #000)"), QStringLiteral("amoled"));
    m_settingsThemeCombo->addItem(QStringLiteral("Midnight Slate (Dark Blue-Grey)"), QStringLiteral("midnight"));
    duoshared::enableTouchCombo(m_settingsThemeCombo);
    connect(m_settingsThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        setThemeMode(duoshared::parseThemeMode(m_settingsThemeCombo->currentData().toString()), true);
    });

    m_settingsViewCombo = new QComboBox(inner);
    m_settingsViewCombo->addItem(QStringLiteral("Continuous Scroll"), QStringLiteral("continuous"));
    m_settingsViewCombo->addItem(QStringLiteral("Fit Width"), QStringLiteral("fit_width"));
    m_settingsViewCombo->addItem(QStringLiteral("Fit Height"), QStringLiteral("fit_height"));
    duoshared::enableTouchCombo(m_settingsViewCombo);
    connect(m_settingsViewCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        const auto vm = parseMangaViewMode(m_settingsViewCombo->currentData().toString());
        m_cfg.viewMode = mangaViewModeKey(vm);
        if (m_stageWin) m_stageWin->setViewMode(vm);
        saveConfig();
        syncReaderControlState();
    });

    m_settingsDirCombo = new QComboBox(inner);
    m_settingsDirCombo->addItem(QStringLiteral("RTL (Manga)"), QStringLiteral("rtl"));
    m_settingsDirCombo->addItem(QStringLiteral("LTR (Comic)"), QStringLiteral("ltr"));
    duoshared::enableTouchCombo(m_settingsDirCombo);
    connect(m_settingsDirCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        const auto rd = parseReadingDirection(m_settingsDirCombo->currentData().toString());
        m_cfg.readingDirection = readingDirectionKey(rd);
        if (m_stageWin) m_stageWin->setReadingDirection(rd);
        saveConfig();
        syncReaderControlState();
    });

    m_settingsSpeedCombo = new QComboBox(inner);
    m_settingsSpeedCombo->addItem(QStringLiteral("Slow (2)"), 2);
    m_settingsSpeedCombo->addItem(QStringLiteral("Normal (3)"), 3);
    m_settingsSpeedCombo->addItem(QStringLiteral("Fast (5)"), 5);
    duoshared::enableTouchCombo(m_settingsSpeedCombo);
    connect(m_settingsSpeedCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.scrollSpeed = m_settingsSpeedCombo->currentData().toInt();
        saveConfig();
        syncReaderControlState();
    });

    auto addRow = [&](const QString &lbl, QWidget *w) {
        auto *r = new QHBoxLayout();
        auto *l = new QLabel(lbl, inner);
        l->setMinimumWidth(170);
        r->addWidget(l);
        r->addWidget(w, 1);
        lay->addLayout(r);
    };
    addRow(QStringLiteral("Theme"), m_settingsThemeCombo);
    addRow(QStringLiteral("Default Layout"), m_settingsViewCombo);
    addRow(QStringLiteral("Reading Order"), m_settingsDirCombo);
    addRow(QStringLiteral("Joystick Scroll Speed"), m_settingsSpeedCombo);

    m_mirrorTopChk = new QCheckBox(QStringLiteral("Mirror text fields on top screen when keyboard opens"), inner);
    m_mirrorTopChk->setChecked(m_cfg.mirrorTopOnKeyboard);
    connect(m_mirrorTopChk, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorTopOnKeyboard = on;
        saveConfig();
        syncOskMirror();
    });
    lay->addWidget(m_mirrorTopChk);

    m_settingsScreenLabel = new QLabel(duoshared::DuoScreenRouter::detectScreens().summary, inner);
    m_settingsScreenLabel->setObjectName(QStringLiteral("AccentText"));
    m_settingsScreenLabel->setWordWrap(true);
    lay->addWidget(m_settingsScreenLabel);

    m_settingsAcctLabel = new QLabel(QStringLiteral("Offline / Not Signed In"), inner);
    m_settingsAcctLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_settingsAcctLabel);

    auto *btns = new QHBoxLayout();
    auto *clearBtn = new QPushButton(QStringLiteral("Clear Image Cache"), inner);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        m_client->clearCaches();
        fetchOnlineHome();
    });
    auto *logoutBtn = new QPushButton(QStringLiteral("Sign Out / Switch Server"), inner);
    logoutBtn->setObjectName(QStringLiteral("DangerButton"));
    connect(logoutBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin) {
            m_stageWin->closeChapter();
            m_stageWin->showSeriesIdle(KavitaSeries{});
        }
        m_cfg.token.clear();
        m_cfg.apiKey.clear();
        m_cfg.opdsUrl.clear();
        saveConfig();
        m_libraries.clear();
        m_onDeckSeries.clear();
        m_libSeries.clear();
        m_searchSeries.clear();
        m_seriesChapters.clear();
        m_opdsHistory.clear();
        m_currentOpdsUrl.clear();
        m_pendingOpdsUrl.clear();
        m_coverTargets.clear();
        m_onDeckList->clear();
        m_libSeriesList->clear();
        m_searchList->clear();
        m_chaptersList->clear();
        m_hasSelectedSeries = false;
        m_seriesTitleLabel->setText(QStringLiteral("Select a Series"));
        m_seriesMetaLabel->setText(QStringLiteral("Tap a series on the left to load chapters."));
        m_seriesCoverLabel->setPixmap(QPixmap());
        m_readSelectedBtn->setEnabled(false);
        m_downloadSelectedBtn->setEnabled(false);
        m_headerBar->setUserText(QStringLiteral("Offline"));
        m_settingsAcctLabel->setText(QStringLiteral("Signed Out"));
        updateOpdsUiChrome();
        m_rootStack->setCurrentIndex(0);
    });
    btns->addWidget(clearBtn, 1);
    btns->addWidget(logoutBtn, 1);
    lay->addLayout(btns);
    lay->addStretch(1);

    scroll->setWidget(inner);
    return scroll;
}

void MangaDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    m_cfg.themeMode = duoshared::themeModeKey(mode);
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoManga));
    m_syncingUi = true;
    if (m_loginThemeBtn)
        m_loginThemeBtn->setText(duoshared::themeModeDisplayName(mode));
    if (m_headerBar)
        m_headerBar->setThemeMode(mode);
    if (m_readerAmoledBtn && m_readerMidnightBtn) {
        m_readerAmoledBtn->setChecked(mode == duoshared::ThemeMode::Amoled);
        m_readerMidnightBtn->setChecked(mode == duoshared::ThemeMode::Midnight);
    }
    if (m_settingsThemeCombo) {
        const int idx = m_settingsThemeCombo->findData(m_cfg.themeMode);
        if (idx >= 0) m_settingsThemeCombo->setCurrentIndex(idx);
    }
    m_syncingUi = false;
}

void MangaDeckWindow::setThemeMode(duoshared::ThemeMode mode, bool persist) {
    applyTheme(mode);
    if (m_stageWin)
        m_stageWin->applyTheme(mode);
    if (persist)
        saveConfig();
}

void MangaDeckWindow::syncReaderControlState() {
    m_syncingUi = true;
    const MangaViewMode vm = parseMangaViewMode(m_cfg.viewMode);
    const ReadingDirection rd = parseReadingDirection(m_cfg.readingDirection);
    m_viewContBtn->setChecked(vm == MangaViewMode::ContinuousScroll);
    m_viewWidthBtn->setChecked(vm == MangaViewMode::FitWidth);
    m_viewHeightBtn->setChecked(vm == MangaViewMode::FitHeight);
    m_dirRtlBtn->setChecked(rd == ReadingDirection::Rtl);
    m_dirLtrBtn->setChecked(rd == ReadingDirection::Ltr);
    m_zoomLabel->setText(QStringLiteral("%1%").arg(m_cfg.zoomPercent));
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(pair.first == m_cfg.scrollSpeed);

    if (m_settingsViewCombo) {
        const int idx = m_settingsViewCombo->findData(m_cfg.viewMode);
        if (idx >= 0) m_settingsViewCombo->setCurrentIndex(idx);
    }
    if (m_settingsDirCombo) {
        const int idx = m_settingsDirCombo->findData(m_cfg.readingDirection);
        if (idx >= 0) m_settingsDirCombo->setCurrentIndex(idx);
    }
    if (m_settingsSpeedCombo) {
        const int idx = m_settingsSpeedCombo->findData(m_cfg.scrollSpeed);
        if (idx >= 0) m_settingsSpeedCombo->setCurrentIndex(idx);
    }
    if (m_mirrorTopChk)
        m_mirrorTopChk->setChecked(m_cfg.mirrorTopOnKeyboard);
    m_syncingUi = false;
}

void MangaDeckWindow::switchModeTab(int idx) {
    m_headerBar->setActiveTab(idx);
    m_modeStack->setCurrentIndex(idx);
}

void MangaDeckWindow::switchLibSubTab(int idx) {
    m_libListStack->setCurrentIndex(idx);
    m_subOnDeckBtn->setChecked(idx == 0);
    m_subLibBtn->setChecked(idx == 1);
    m_subDownloadsBtn->setChecked(idx == 2);
    m_subSearchBtn->setChecked(idx == 3);
}

void MangaDeckWindow::setScreenSummary(const QString &summary) {
    if (m_settingsScreenLabel)
        m_settingsScreenLabel->setText(summary);
}

void MangaDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assign) {
    setScreenSummary(assign.summary);
}

void MangaDeckWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;
    if (m_cfg.authMode == QLatin1String("opds")) {
        m_headerBar->setUserText(QStringLiteral("OPDS Feed"));
        m_settingsAcctLabel->setText(QStringLiteral("OPDS: %1").arg(m_cfg.opdsUrl));
        m_opdsHistory.clear();
        m_currentOpdsUrl.clear();
        navigateOpds(m_cfg.opdsUrl, false);
    } else {
        m_headerBar->setUserText(m_cfg.username.isEmpty() ? QStringLiteral("Connected") : m_cfg.username);
        m_settingsAcctLabel->setText(QStringLiteral("%1 @ %2").arg(m_cfg.username, m_cfg.serverUrl));
        m_rootStack->setCurrentIndex(1);
        updateOpdsUiChrome();
        fetchOnlineHome();
        m_client->syncPendingOfflineProgress();
    }
    refreshOfflineList();
}

void MangaDeckWindow::fetchOnlineHome() {
    if (m_cfg.authMode == QLatin1String("opds")) {
        const QString url = m_currentOpdsUrl.isEmpty() ? m_cfg.opdsUrl : m_currentOpdsUrl;
        if (!url.isEmpty())
            navigateOpds(url, false);
        return;
    }
    if (!m_client->config().hasSession())
        return;
    setLoading(true);
    m_client->fetchLibraries();
    m_client->fetchOnDeck();
}

void MangaDeckWindow::setLoading(bool loading) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
}

void MangaDeckWindow::applyLibSeriesFilter() {
    m_libSeries.clear();
    if (!m_libUnreadOnly) {
        m_libSeries = m_allLibSeries;
    } else {
        for (const auto &s : std::as_const(m_allLibSeries)) {
            if (s.pages <= 0 || s.pagesRead < s.pages)
                m_libSeries.append(s);
        }
    }
    populateSeriesList(m_libSeriesList, m_libSeries);
}

void MangaDeckWindow::updateReadButtonLabel() {
    if (!m_readSelectedBtn)
        return;
    bool resume = false;
    if (m_selectedChapterRow >= 0 && m_selectedChapterRow < m_seriesChapters.size()) {
        const auto &ch = m_seriesChapters[m_selectedChapterRow];
        resume = (ch.pagesRead > 0 && (ch.pages <= 0 || ch.pagesRead < ch.pages));
    } else if (m_hasSelectedSeries) {
        resume = (m_selectedSeries.pagesRead > 0 &&
                  (m_selectedSeries.pages <= 0 || m_selectedSeries.pagesRead < m_selectedSeries.pages));
    }
    m_readSelectedBtn->setText(resume ? QStringLiteral(" Resume") : QStringLiteral(" Read"));
}

void MangaDeckWindow::updateOpdsUiChrome() {
    const bool isOpds = (m_cfg.authMode == QLatin1String("opds"));
    if (m_subOnDeckBtn)
        m_subOnDeckBtn->setText(isOpds ? QStringLiteral("OPDS Catalog") : QStringLiteral("On Deck"));
    if (m_subLibBtn)
        m_subLibBtn->setVisible(!isOpds);
    if (m_subSearchBtn)
        m_subSearchBtn->setVisible(!isOpds);
    if (m_opdsBackBtn)
        m_opdsBackBtn->setVisible(isOpds && !m_opdsHistory.isEmpty());
    if (m_opdsTitleLabel)
        m_opdsTitleLabel->setVisible(isOpds);
}

void MangaDeckWindow::navigateOpds(const QString &url, bool pushHistory) {
    const QString clean = KavitaClient::normalizeUrl(url);
    if (clean.isEmpty())
        return;
    if (pushHistory && !m_currentOpdsUrl.isEmpty() && m_currentOpdsUrl != clean)
        m_opdsHistory.append(m_currentOpdsUrl);
    m_pendingOpdsUrl = clean;
    m_onDeckSeries.clear();
    m_onDeckList->clear();
    setLoading(true);
    if (m_opdsTitleLabel)
        m_opdsTitleLabel->setText(QStringLiteral("Loading OPDS feed..."));
    updateOpdsUiChrome();
    m_client->fetchOpdsCatalog(clean);
}

void MangaDeckWindow::handleAuthErrorRedirect(const QString &error) {
    const bool isAuth = error.contains(QLatin1String("401")) ||
                        error.contains(QLatin1String("403")) ||
                        error.contains(QLatin1String("Unauthorized"), Qt::CaseInsensitive);
    if (isAuth) {
        m_cfg.token.clear();
        saveConfig();
        m_rootStack->setCurrentIndex(0);
        m_loginErrorLabel->setText(QStringLiteral("Session expired (%1). Please sign in again.").arg(error));
        m_loginErrorLabel->show();
        return;
    }
    if (m_seriesMetaLabel && !error.isEmpty())
        m_seriesMetaLabel->setText(QStringLiteral("Network error: %1").arg(error));
}

void MangaDeckWindow::refreshOfflineList() {
    m_offlineChapters = KavitaConfigStore::loadOfflineChapters();
    m_offlineStatusLabel->setText(QStringLiteral("Offline Chapters (%1)").arg(m_offlineChapters.size()));
    m_offlineList->clear();
    for (const auto &ch : std::as_const(m_offlineChapters))
        m_offlineList->addItem(formatChapterRow(ch));
}

void MangaDeckWindow::saveConfig() {
    m_client->setConfig(m_cfg);
    KavitaConfigStore::save(m_cfg);
}

void MangaDeckWindow::onPingServer() {
    duoshared::DuoOskWatcher::hideOsk();
    m_loginErrorLabel->hide();
    m_serverStatusLabel->setText(QStringLiteral("Checking server..."));
    m_client->pingServer(m_serverEdit->text(), m_authOpdsBtn->isChecked());
}

void MangaDeckWindow::onServerPinged(bool ok, const QString &normalizedUrl, const QString &message) {
    if (!ok) {
        m_serverStatusLabel->setText(QStringLiteral("Check failed: %1").arg(message));
        return;
    }
    m_serverEdit->setText(normalizedUrl);
    m_serverStatusLabel->setText(message);
}

void MangaDeckWindow::onLogin() {
    duoshared::DuoOskWatcher::hideOsk();
    m_loginErrorLabel->hide();
    const QString url = KavitaClient::normalizeUrl(m_serverEdit->text());
    if (url.isEmpty()) {
        m_loginErrorLabel->setText(QStringLiteral("Please enter a server URL."));
        m_loginErrorLabel->show();
        return;
    }

    if (m_authOpdsBtn->isChecked()) {
        m_cfg.authMode = QStringLiteral("opds");
        m_cfg.opdsUrl = url;
        saveConfig();
        m_headerBar->setUserText(QStringLiteral("OPDS Feed"));
        m_settingsAcctLabel->setText(QStringLiteral("OPDS: %1").arg(url));
        m_serverStatusLabel->setText(QStringLiteral("Loading OPDS feed..."));
        m_opdsHistory.clear();
        m_currentOpdsUrl.clear();
        navigateOpds(url, false);
        return;
    }

    m_cfg.authMode = QStringLiteral("rest");
    m_cfg.serverUrl = url;
    m_client->login(url, m_userEdit->text(), m_passEdit->text());
}

void MangaDeckWindow::onAuthenticated(bool ok,
                                      const QString &username,
                                      const QString &token,
                                      const QString &apiKey,
                                      const QString &error) {
    if (!ok) {
        m_loginErrorLabel->setText(error.isEmpty() ? QStringLiteral("Login failed") : error);
        m_loginErrorLabel->show();
        return;
    }
    m_cfg.serverUrl = m_client->config().serverUrl;
    m_cfg.username = username;
    m_cfg.token = token;
    m_cfg.apiKey = apiKey;
    saveConfig();
    m_passEdit->clear();
    m_headerBar->setUserText(username);
    m_settingsAcctLabel->setText(QStringLiteral("%1 @ %2").arg(username, m_cfg.serverUrl));
    m_rootStack->setCurrentIndex(1);
    updateOpdsUiChrome();
    fetchOnlineHome();
    m_client->syncPendingOfflineProgress();
    refreshOfflineList();
}

void MangaDeckWindow::onLibrariesLoaded(bool ok, const QVector<KavitaLibrary> &libs, const QString &error) {
    if (!ok) {
        m_offlineStatusLabel->setText(QStringLiteral("Library load failed: %1").arg(error));
        handleAuthErrorRedirect(error);
        return;
    }
    m_libraries = libs;
    m_libFilterBtns.clear();
    if (auto *fl = qobject_cast<QHBoxLayout *>(m_libFilterBar->layout())) {
        while (fl->count() > 0) {
            auto *it = fl->takeAt(0);
            if (it->widget()) it->widget()->deleteLater();
            delete it;
        }
        for (int i = 0; i < m_libraries.size(); ++i) {
            const auto &lib = m_libraries[i];
            auto *btn = new QPushButton(lib.name, m_libFilterBar);
            btn->setCheckable(true);
            btn->setChecked(i == 0);
            connect(btn, &QPushButton::clicked, this, [this, btn, lib]() {
                for (QPushButton *other : std::as_const(m_libFilterBtns))
                    other->setChecked(other == btn);
                m_activeLibraryId = lib.id;
                m_allLibSeries.clear();
                m_libSeries.clear();
                m_libSeriesList->clear();
                setLoading(true);
                m_client->fetchLibrarySeries(lib.id);
            });
            m_libFilterBtns.append(btn);
            fl->addWidget(btn);
        }
        fl->addStretch(1);
    }
    if (!m_libraries.isEmpty()) {
        m_activeLibraryId = m_libraries.first().id;
        setLoading(true);
        m_client->fetchLibrarySeries(m_activeLibraryId);
    }
}

void MangaDeckWindow::populateSeriesList(QListWidget *list, const QVector<KavitaSeries> &series) {
    for (auto it = m_coverTargets.begin(); it != m_coverTargets.end();) {
        auto &vec = it.value();
        vec.erase(std::remove_if(vec.begin(), vec.end(), [list](const CoverTarget &t) { return t.list == list; }), vec.end());
        if (vec.isEmpty())
            it = m_coverTargets.erase(it);
        else
            ++it;
    }

    list->clear();
    const QIcon fallback = duoshared::placeholderCoverIcon(QSize(kListCoverW, kListCoverH), 6);
    for (int i = 0; i < series.size(); ++i) {
        const auto &s = series[i];
        list->addItem(new QListWidgetItem(fallback, formatSeriesRow(s)));
        if (!s.coverUrl.isEmpty()) {
            const QString key = QStringLiteral("series_%1").arg(s.id > 0 ? QString::number(s.id) : s.displayTitle());
            m_coverTargets[key].append(CoverTarget{list, i});
            m_client->requestCover(key, s.coverUrl);
        }
    }
}

void MangaDeckWindow::onOnDeckLoaded(bool ok, const QVector<KavitaSeries> &series, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorRedirect(error);
        return;
    }
    m_onDeckSeries = series;
    populateSeriesList(m_onDeckList, m_onDeckSeries);
    if (!series.isEmpty() && !m_hasSelectedSeries)
        selectSeries(series.first());
}

void MangaDeckWindow::onLibrarySeriesLoaded(int libraryId,
                                            bool ok,
                                            const QVector<KavitaSeries> &series,
                                            const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorRedirect(error);
        return;
    }
    if (libraryId != m_activeLibraryId)
        return;
    m_allLibSeries = series;
    applyLibSeriesFilter();
}

void MangaDeckWindow::onSearchResultsLoaded(bool ok, const QVector<KavitaSeries> &series, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorRedirect(error);
        return;
    }
    m_searchSeries = series;
    populateSeriesList(m_searchList, m_searchSeries);
}

void MangaDeckWindow::onOpdsCatalogLoaded(const QString &feedTitle,
                                           bool ok,
                                           const QVector<KavitaSeries> &entries,
                                           const QString &error) {
    setLoading(false);
    if (!ok) {
        if (m_rootStack->currentIndex() == 0) {
            m_serverStatusLabel->setText(QStringLiteral("OPDS failed"));
            m_loginErrorLabel->setText(QStringLiteral("OPDS failed: %1").arg(error));
            m_loginErrorLabel->show();
        } else {
            if (m_opdsTitleLabel)
                m_opdsTitleLabel->setText(QStringLiteral("OPDS error: %1").arg(error));
            if (m_seriesMetaLabel)
                m_seriesMetaLabel->setText(QStringLiteral("OPDS failed: %1").arg(error));
        }
        m_pendingOpdsUrl.clear();
        return;
    }
    if (!m_pendingOpdsUrl.isEmpty()) {
        m_currentOpdsUrl = m_pendingOpdsUrl;
        m_pendingOpdsUrl.clear();
    }
    if (m_rootStack->currentIndex() == 0) {
        m_rootStack->setCurrentIndex(1);
        switchModeTab(0);
        switchLibSubTab(0);
    }
    if (!feedTitle.isEmpty())
        m_headerBar->setUserText(feedTitle);
    if (m_opdsTitleLabel)
        m_opdsTitleLabel->setText(feedTitle.isEmpty() ? QStringLiteral("OPDS Catalog") : feedTitle);
    updateOpdsUiChrome();
    m_onDeckSeries = entries;
    populateSeriesList(m_onDeckList, m_onDeckSeries);
    if (!entries.isEmpty() && !entries.first().isOpdsSubsection)
        selectSeries(entries.first());
}

void MangaDeckWindow::onChapterInfoLoaded(int chapterId, bool ok, int pages, int seriesFormat, const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    for (int i = 0; i < m_seriesChapters.size(); ++i) {
        if (m_seriesChapters[i].id == chapterId) {
            bool dirty = false;
            if (pages > 0 && m_seriesChapters[i].pages != pages) {
                m_seriesChapters[i].pages = pages;
                dirty = true;
            }
            if (seriesFormat > 0 && m_seriesChapters[i].format != seriesFormat) {
                m_seriesChapters[i].format = seriesFormat;
                dirty = true;
            }
            if (dirty)
                updateChapterRowDisplay(i);
        }
    }
    if (m_stageWin)
        m_stageWin->applyChapterInfo(chapterId, pages, seriesFormat);
}

void MangaDeckWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (cacheKey == m_expectedSeriesCoverKey) {
        m_seriesCoverLabel->setText(QString());
        m_seriesCoverLabel->setPixmap(duoshared::roundedCoverPixmap(
            pixmap, QSize(kDetailCoverW, kDetailCoverH), 8));
    }
    const auto it = m_coverTargets.constFind(cacheKey);
    if (it == m_coverTargets.constEnd())
        return;
    const QIcon icon(duoshared::roundedCoverPixmap(pixmap, QSize(kListCoverW, kListCoverH), 6));
    for (const auto &t : it.value()) {
        if (t.list && t.row >= 0 && t.row < t.list->count()) {
            if (auto *row = t.list->item(t.row))
                row->setIcon(icon);
        }
    }
}

void MangaDeckWindow::rebuildChaptersListWidget() {
    m_chaptersList->clear();
    for (int i = 0; i < m_seriesChapters.size(); ++i) {
        const auto &ch = m_seriesChapters[i];
        auto *it = new QListWidgetItem();
        it->setSizeHint(QSize(0, 68));
        m_chaptersList->addItem(it);

        auto *rowW = new QWidget(m_chaptersList);
        auto *rowLay = new QHBoxLayout(rowW);
        rowLay->setContentsMargins(8, 2, 8, 2);
        rowLay->setSpacing(6);

        auto *lbl = new QLabel(formatChapterRow(ch), rowW);
        lbl->setObjectName(QStringLiteral("ChapterRowLabel"));
        lbl->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        lbl->setWordWrap(false);
        lbl->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

        auto *dlBtn = new QPushButton(ch.isDownloadedOffline ? QStringLiteral("✕") : QStringLiteral("⬇"), rowW);
        dlBtn->setObjectName(QStringLiteral("ChapterDlBtn"));
        dlBtn->setFixedSize(44, 40);
        connect(dlBtn, &QPushButton::clicked, this, [this, i]() {
            if (i < 0 || i >= m_seriesChapters.size())
                return;
            m_selectedChapterRow = i;
            m_chaptersList->setCurrentRow(i);
            const auto &targetCh = m_seriesChapters[i];
            if (targetCh.isDownloadedOffline) {
                KavitaConfigStore::removeOfflineChapter(targetCh.uniqueKey());
                m_client->refreshOfflineIndex();
                m_seriesChapters[i].isDownloadedOffline = false;
                updateChapterRowDisplay(i);
                m_downloadSelectedBtn->setText(QStringLiteral("⬇ Offline"));
                refreshOfflineList();
            } else {
                m_downloadingChapterKey = targetCh.uniqueKey();
                m_downloadSelectedBtn->setEnabled(false);
                m_downloadSelectedBtn->setText(QStringLiteral("Downloading..."));
                updateChapterRowDisplay(i);
                m_client->downloadChapterOffline(targetCh);
            }
        });

        rowLay->addWidget(lbl, 1);
        rowLay->addWidget(dlBtn);
        m_chaptersList->setItemWidget(it, rowW);
    }
}

void MangaDeckWindow::updateChapterRowDisplay(int row) {
    if (row < 0 || row >= m_seriesChapters.size() || row >= m_chaptersList->count())
        return;
    QListWidgetItem *it = m_chaptersList->item(row);
    QWidget *rowW = m_chaptersList->itemWidget(it);
    const auto &ch = m_seriesChapters[row];
    if (!rowW) {
        it->setText(formatChapterRow(ch));
        return;
    }
    if (auto *lbl = rowW->findChild<QLabel *>(QStringLiteral("ChapterRowLabel")))
        lbl->setText(formatChapterRow(ch));
    if (auto *dlBtn = rowW->findChild<QPushButton *>(QStringLiteral("ChapterDlBtn"))) {
        const bool busy = (!m_downloadingChapterKey.isEmpty() && ch.uniqueKey() == m_downloadingChapterKey);
        dlBtn->setEnabled(!busy && m_downloadingChapterKey.isEmpty());
        dlBtn->setText(busy ? QStringLiteral("…") : (ch.isDownloadedOffline ? QStringLiteral("✕") : QStringLiteral("⬇")));
    }
}

void MangaDeckWindow::selectSeries(const KavitaSeries &series) {
    if (series.isOpdsSubsection && !series.opdsHref.isEmpty()) {
        navigateOpds(series.opdsHref, true);
        return;
    }

    m_selectedSeries = series;
    m_hasSelectedSeries = true;
    m_selectedChapterRow = 0;

    m_seriesTitleLabel->setText(series.displayTitle());
    m_seriesMetaLabel->setText(QStringLiteral("%1 · Loading chapters...")
                                   .arg(series.libraryName.isEmpty() ? QStringLiteral("Kavita") : series.libraryName));
    m_seriesCoverLabel->setPixmap(QPixmap());
    m_seriesCoverLabel->setText(QStringLiteral("..."));
    if (!series.coverUrl.isEmpty()) {
        m_expectedSeriesCoverKey = QStringLiteral("series_%1").arg(series.id > 0 ? QString::number(series.id) : series.displayTitle());
        m_client->requestCover(m_expectedSeriesCoverKey, series.coverUrl);
    }

    if (m_stageWin)
        m_stageWin->showSeriesIdle(series);

    if (!series.inlineChapters.isEmpty()) {
        m_seriesChapters = series.inlineChapters;
        rebuildChaptersListWidget();
        m_seriesMetaLabel->setText(QStringLiteral("%1 chapter(s)").arg(m_seriesChapters.size()));
        m_readSelectedBtn->setEnabled(!m_seriesChapters.isEmpty());
        m_downloadSelectedBtn->setEnabled(!m_seriesChapters.isEmpty());
        if (!m_seriesChapters.isEmpty()) {
            m_chaptersList->setCurrentRow(0);
            m_downloadSelectedBtn->setText(
                m_seriesChapters.first().isDownloadedOffline ? QStringLiteral("Delete Offline") : QStringLiteral("⬇ Offline"));
        }
        return;
    }

    m_chaptersList->clear();
    m_readSelectedBtn->setEnabled(false);
    m_downloadSelectedBtn->setEnabled(false);
    setLoading(true);
    m_client->fetchSeriesVolumes(series.id, series.displayTitle(), series.format);
}

void MangaDeckWindow::onSeriesVolumesLoaded(int seriesId,
                                            bool ok,
                                            const QVector<KavitaVolume> &volumes,
                                            const QString &error) {
    setLoading(false);
    if (!ok || !m_hasSelectedSeries || seriesId != m_selectedSeries.id) {
        if (!ok && !error.isEmpty()) {
            m_seriesMetaLabel->setText(error);
            handleAuthErrorRedirect(error);
        }
        return;
    }

    m_seriesChapters.clear();
    int totalPages = 0;
    int totalRead = 0;
    for (const auto &v : volumes) {
        for (KavitaChapter ch : v.chapters) {
            if (ch.seriesTitle.isEmpty())
                ch.seriesTitle = m_selectedSeries.displayTitle();
            if (ch.libraryId <= 0)
                ch.libraryId = m_selectedSeries.libraryId;
            if (ch.format <= 0)
                ch.format = m_selectedSeries.format;
            totalPages += std::max(0, ch.pages);
            totalRead += std::max(0, std::min(ch.pagesRead, ch.pages));
            m_seriesChapters.append(ch);
        }
    }
    rebuildChaptersListWidget();

    if (m_selectedSeries.pages <= 0 && totalPages > 0) {
        m_selectedSeries.pages = totalPages;
        m_selectedSeries.pagesRead = totalRead;
        if (m_stageWin)
            m_stageWin->showSeriesIdle(m_selectedSeries);
    }

    m_seriesMetaLabel->setText(QStringLiteral("%1 chapter(s) · %2 pages")
                                   .arg(m_seriesChapters.size())
                                   .arg(m_selectedSeries.pages > 0 ? m_selectedSeries.pages : totalPages));
    m_readSelectedBtn->setEnabled(!m_seriesChapters.isEmpty());
    m_downloadSelectedBtn->setEnabled(!m_seriesChapters.isEmpty());
    if (!m_seriesChapters.isEmpty()) {
        m_selectedChapterRow = 0;
        m_chaptersList->setCurrentRow(0);
        m_downloadSelectedBtn->setText(
            m_seriesChapters.first().isDownloadedOffline ? QStringLiteral("Delete Offline") : QStringLiteral("⬇ Offline"));
    }
    updateReadButtonLabel();
}

void MangaDeckWindow::openChapterAtRow(int row, int startPage) {
    if (!m_stageWin || row < 0 || row >= m_seriesChapters.size())
        return;
    m_selectedChapterRow = row;
    m_chaptersList->setCurrentRow(row);
    m_stageWin->openChapter(m_seriesChapters[row], startPage);
    switchModeTab(1);
}

void MangaDeckWindow::onStageChapterStateChanged(const KavitaChapter &chapter, int currentPage, bool active) {
    if (m_selectedChapterRow >= 0 && m_selectedChapterRow < m_seriesChapters.size() &&
        m_seriesChapters[m_selectedChapterRow].uniqueKey() == chapter.uniqueKey()) {
        const int stored = currentPage + 1;
        m_seriesChapters[m_selectedChapterRow].pagesRead =
            (chapter.pages > 0) ? std::min(chapter.pages, stored) : stored;
        updateChapterRowDisplay(m_selectedChapterRow);
    }

    if (m_hasSelectedSeries &&
        ((chapter.seriesId > 0 && chapter.seriesId == m_selectedSeries.id) ||
         (!chapter.seriesTitle.isEmpty() && chapter.seriesTitle == m_selectedSeries.displayTitle()))) {
        int totalPages = 0;
        int totalRead = 0;
        for (const auto &ch : std::as_const(m_seriesChapters)) {
            totalPages += std::max(0, ch.pages);
            totalRead += std::max(0, ch.pages > 0 ? std::min(ch.pagesRead, ch.pages) : ch.pagesRead);
        }
        if (totalPages > 0) {
            m_selectedSeries.pages = std::max(m_selectedSeries.pages, totalPages);
            m_selectedSeries.pagesRead = std::min(m_selectedSeries.pages, totalRead);
        } else {
            m_selectedSeries.pagesRead = std::max(m_selectedSeries.pagesRead, currentPage + 1);
        }
        m_seriesMetaLabel->setText(QStringLiteral("%1 chapter(s) · %2 / %3p")
                                       .arg(m_seriesChapters.size())
                                       .arg(m_selectedSeries.pagesRead)
                                       .arg(std::max(m_selectedSeries.pages, m_selectedSeries.pagesRead)));
        auto syncSeriesVec = [&](QVector<KavitaSeries> &vec, QListWidget *lw) {
            for (int i = 0; i < vec.size(); ++i) {
                const bool match = (m_selectedSeries.id > 0 && vec[i].id == m_selectedSeries.id) ||
                                   (vec[i].displayTitle() == m_selectedSeries.displayTitle());
                if (match) {
                    vec[i].pagesRead = m_selectedSeries.pagesRead;
                    if (m_selectedSeries.pages > 0)
                        vec[i].pages = m_selectedSeries.pages;
                    if (lw && i < lw->count()) {
                        if (auto *row = lw->item(i))
                            row->setText(formatSeriesRow(vec[i]));
                    }
                }
            }
        };
        syncSeriesVec(m_onDeckSeries, m_onDeckList);
        syncSeriesVec(m_allLibSeries, nullptr);
        syncSeriesVec(m_libSeries, m_libSeriesList);
        syncSeriesVec(m_searchSeries, m_searchList);
        updateReadButtonLabel();
    }

    if (!active) {
        m_readerTitleLabel->setText(QStringLiteral("No chapter open"));
        m_readerSubtitleLabel->setText(QStringLiteral("Open a chapter from Library to begin reading"));
        refreshOfflineList();
        if (m_hasSelectedSeries && m_stageWin)
            m_stageWin->showSeriesIdle(m_selectedSeries);
        return;
    }

    m_readerTitleLabel->setText(QStringLiteral("%1 · %2")
                                    .arg(chapter.seriesTitle.isEmpty() ? QStringLiteral("Manga") : chapter.seriesTitle,
                                         chapter.displayTitle()));
    m_readerSubtitleLabel->setText(QStringLiteral("%1 · Page %2 of %3 · %4 (%5)")
                                       .arg(chapter.isDownloadedOffline ? QStringLiteral("Offline") : QStringLiteral("Kavita"),
                                            QString::number(currentPage + 1),
                                            QString::number(std::max(1, chapter.pages)),
                                            mangaViewModeLabel(m_stageWin ? m_stageWin->viewMode() : MangaViewMode::ContinuousScroll),
                                            (m_cfg.readingDirection == QLatin1String("ltr")) ? QStringLiteral("LTR") : QStringLiteral("RTL")));

    {
        QSignalBlocker b(m_pageSlider);
        m_pageSlider->setRange(0, std::max(0, chapter.pages - 1));
        m_pageSlider->setValue(currentPage);
    }
    m_pageLeftLabel->setText(QStringLiteral("P. %1").arg(currentPage + 1));
    m_pageRightLabel->setText(QStringLiteral("/ %1").arg(std::max(1, chapter.pages)));
    updateTelemetry();
}

void MangaDeckWindow::onStageChapterStepRequested(int delta) {
    if (m_seriesChapters.isEmpty())
        return;
    const int target = m_selectedChapterRow + delta;
    if (target < 0 || target >= m_seriesChapters.size())
        return;
    const int startPage = (delta > 0) ? 0 : std::max(0, m_seriesChapters[target].pages - 1);
    openChapterAtRow(target, startPage);
}

void MangaDeckWindow::onOfflineDownloadProgress(const QString &chapterKey, int donePages, int totalPages) {
    if (chapterKey == m_downloadingChapterKey)
        m_downloadSelectedBtn->setText(QStringLiteral("Saving %1/%2").arg(donePages).arg(totalPages));
}

void MangaDeckWindow::onOfflineDownloadFinished(const QString &chapterKey, bool ok, const QString &error) {
    if (chapterKey == m_downloadingChapterKey)
        m_downloadingChapterKey.clear();

    m_client->refreshOfflineIndex();
    for (int i = 0; i < m_seriesChapters.size(); ++i) {
        if (m_seriesChapters[i].uniqueKey() == chapterKey && ok) {
            m_seriesChapters[i].isDownloadedOffline = true;
            m_seriesChapters[i].offlineDir = KavitaConfigStore::chapterOfflineDir(chapterKey);
        }
        updateChapterRowDisplay(i);
    }
    m_downloadSelectedBtn->setEnabled(!m_seriesChapters.isEmpty());
    if (m_selectedChapterRow >= 0 && m_selectedChapterRow < m_seriesChapters.size()) {
        m_downloadSelectedBtn->setText(m_seriesChapters[m_selectedChapterRow].isDownloadedOffline
                                           ? QStringLiteral("Delete Offline")
                                           : QStringLiteral("⬇ Offline"));
    }
    refreshOfflineList();
    if (!ok && !error.isEmpty()) {
        m_seriesMetaLabel->setText(QStringLiteral("Offline download failed: %1").arg(error));
        m_offlineStatusLabel->setText(QStringLiteral("Offline download failed: %1").arg(error));
    }
}

void MangaDeckWindow::onGamepadTick() {
    if (!m_stageWin || !m_stageWin->hasActiveChapter() || !m_gamepad || !m_gamepad->isConnected())
        return;

    const float ly = m_gamepad->leftY();
    const float ry = m_gamepad->rightY();
    const float yAxis = (std::abs(ly) >= std::abs(ry)) ? ly : ry;
    if (std::abs(yAxis) > 0.18f &&
        (m_stageWin->viewMode() != MangaViewMode::FitHeight || m_stageWin->zoomPercent() > 100)) {
        const float mag = (std::abs(yAxis) - 0.18f) / 0.82f;
        const float sign = (yAxis >= 0.0f) ? 1.0f : -1.0f;
        const int px = static_cast<int>(std::lround(sign * (mag * mag) * (m_cfg.scrollSpeed * 10.0f)));
        if (px != 0)
            m_stageWin->scrollVertical(px);
    }

    const float lx = m_gamepad->leftX();
    const float rx = m_gamepad->rightX();
    const float xAxis = (std::abs(lx) >= std::abs(rx)) ? lx : rx;
    if (m_stageWin->canPanHorizontally()) {
        if (std::abs(xAxis) > 0.18f) {
            const float mag = (std::abs(xAxis) - 0.18f) / 0.82f;
            const float sign = (xAxis >= 0.0f) ? 1.0f : -1.0f;
            const int px = static_cast<int>(std::lround(sign * (mag * mag) * (m_cfg.scrollSpeed * 10.0f)));
            if (px != 0)
                m_stageWin->scrollHorizontal(px);
        }
    } else if (std::abs(xAxis) > 0.65f && m_horizRepeatClock.elapsed() > 320) {
        m_horizRepeatClock.restart();
        m_stageWin->stepHorizontal(xAxis > 0.0f ? 1 : -1);
    }
}

void MangaDeckWindow::syncOskMirror() {
    if (!m_stageWin || !m_rootStack || !m_rootLayout)
        return;
    const bool open = m_cfg.mirrorTopOnKeyboard && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    if (open) {
        if (!m_stageWin->isDeckDocked()) {
            m_stageWin->dockInteractiveDeck(m_rootStack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_stageWin->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stageWin->undockInteractiveDeck(m_rootLayout, this);
    }
}

void MangaDeckWindow::updateDimDetails() {
    if (!m_dimOverlay || !m_stageWin)
        return;
    const int curPage = m_stageWin->currentPage() + 1;
    const int totPages = std::max(1, m_stageWin->totalPages());
    const double frac = static_cast<double>(curPage) / static_cast<double>(totPages);
    const int pct = std::clamp(static_cast<int>(std::lround(frac * 100.0)), 0, 100);
    const QString primary = m_readerTitleLabel ? m_readerTitleLabel->text() : QString();
    const QString secondary = m_readerSubtitleLabel ? m_readerSubtitleLabel->text() : QString();
    const QString tertiary = QStringLiteral("%1 · %2")
                                 .arg(mangaViewModeLabel(m_stageWin->viewMode()),
                                      m_stageWin->readingDirection() == ReadingDirection::Rtl
                                          ? QStringLiteral("RTL Manga")
                                          : QStringLiteral("LTR Comic"));
    m_dimOverlay->setMediaDetails(primary, secondary, tertiary, true);
    m_dimOverlay->updateCustomProgress(frac, QStringLiteral("Page %1 / %2  (%3%)").arg(curPage).arg(totPages).arg(pct));
}

void MangaDeckWindow::updateTelemetry() {
    m_deviceStatusLabel->setText(duoshared::readDeviceTelemetry());
    if (m_dimOverlay && m_dimOverlay->isVisible() && m_stageWin)
        updateDimDetails();
}

void MangaDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stageWin && m_stageWin->isDeckDocked())
        m_stageWin->undockInteractiveDeck(m_rootLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    if (m_stageWin)
        m_stageWin->flushReadingProgress();
    QWidget::closeEvent(event);
}

void MangaDeckWindow::resizeEvent(QResizeEvent *event) {
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->setGeometry(rect());
    QWidget::resizeEvent(event);
}

void MangaDeckWindow::keyPressEvent(QKeyEvent *event) {
    if (m_stageWin && m_stageWin->hasActiveChapter()) {
        switch (event->key()) {
        case Qt::Key_Left:
            m_stageWin->panOrStepHorizontal(-1, 120);
            event->accept();
            return;
        case Qt::Key_Right:
            m_stageWin->panOrStepHorizontal(1, 120);
            event->accept();
            return;
        case Qt::Key_Up:
            m_stageWin->panOrStepVertical(-1, 120);
            event->accept();
            return;
        case Qt::Key_Down:
            m_stageWin->panOrStepVertical(1, 120);
            event->accept();
            return;
        case Qt::Key_PageUp:
            onStageChapterStepRequested(-1);
            event->accept();
            return;
        case Qt::Key_PageDown:
            onStageChapterStepRequested(1);
            event->accept();
            return;
        case Qt::Key_Escape:
            if (m_dimOverlay->isVisible())
                m_dimOverlay->hide();
            else {
                m_stageWin->closeChapter();
                switchModeTab(0);
            }
            event->accept();
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

} // namespace duomanga
