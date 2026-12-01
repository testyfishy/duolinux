#include "duomanga_app.h"
#include "duo_dark_trackpad.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "kavita_client.h"
#include "kavita_config.h"
#include "manga_loupe_widget.h"
#include "mangayomi_engine.h"
#include "suwayomi_client.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QFileInfo>
#include <QFormLayout>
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
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <QWheelEvent>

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
    if (!s.externalSourceName.isEmpty())
        meta.append(s.externalSourceName);
    else if (!s.libraryName.isEmpty())
        meta.append(s.libraryName);
    if (!s.status.isEmpty())
        meta.append(s.status);
    if (s.unreadCount > 0)
        meta.append(QStringLiteral("%1 unread").arg(s.unreadCount));
    if (s.pages > 0) {
        if (s.pagesRead > 0)
            meta.append(QStringLiteral("%1 / %2p").arg(s.pagesRead).arg(s.pages));
        else
            meta.append(QStringLiteral("%1 pages").arg(s.pages));
    }
    return meta.isEmpty() ? s.displayTitle() : (s.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

QString formatByteSize(qint64 bytes) {
    if (bytes >= 1024LL * 1024LL)
        return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(std::max<qint64>(1, bytes / 1024));
}

QString formatChapterRow(const KavitaChapter &ch) {
    QStringList meta;
    if (!ch.seriesTitle.isEmpty())
        meta.append(ch.seriesTitle);
    if (ch.pages > 0)
        meta.append(QStringLiteral("%1/%2p").arg(std::min(ch.pagesRead, ch.pages)).arg(ch.pages));
    const QString box = ch.isDownloadedOffline ? QStringLiteral("☑ ") : QStringLiteral("☐ ");
    if (ch.isDownloadedOffline)
        meta.append(QStringLiteral("Offline"));
    return meta.isEmpty() ? (box + ch.displayTitle())
                          : (box + ch.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

QString seriesCoverCacheKey(const KavitaSeries &s) {
    if (!s.externalBackend.isEmpty())
        return QStringLiteral("ext_%1").arg(s.externalUniqueKey());
    return QStringLiteral("series_%1").arg(s.id > 0 ? QString::number(s.id) : s.displayTitle());
}

QColor canvasBackgroundColor(const QString &canvasTheme) {
    const QString k = canvasTheme.trimmed().toLower();
    if (k == QLatin1String("black") || k == QLatin1String("amoled"))
        return QColor(0, 0, 0);
    if (k == QLatin1String("paper") || k == QLatin1String("white"))
        return QColor(250, 249, 246);
    // Low-ghost IPS LCD default charcoal (#181C24)
    return QColor(24, 28, 36);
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
    m_canvasTheme = cfg.canvasTheme.trimmed().isEmpty() ? QStringLiteral("softdark") : cfg.canvasTheme;
    m_continuousChapters = cfg.continuousChapters;
    m_edgeFlowCooldown.start();

    // Debounce DP-1 page-label repaints & remote/flash progress writes so scrolling stays locked at 60 Hz!
    m_pageNotifyTimer = new QTimer(this);
    m_pageNotifyTimer->setSingleShot(true);
    m_pageNotifyTimer->setInterval(300);
    connect(m_pageNotifyTimer, &QTimer::timeout, this, [this]() {
        if (m_pageNotifyDirty && m_hasChapter) {
            m_pageNotifyDirty = false;
            Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
        }
    });

    m_progressSyncTimer = new QTimer(this);
    m_progressSyncTimer->setSingleShot(true);
    m_progressSyncTimer->setInterval(1200);
    connect(m_progressSyncTimer, &QTimer::timeout, this, &MangaStageWindow::flushProgressSync);

    m_bannerTimer = new QTimer(this);
    m_bannerTimer->setSingleShot(true);
    connect(m_bannerTimer, &QTimer::timeout, this, [this]() {
        if (m_bannerPill)
            m_bannerPill->hide();
    });

    buildUi();
    applyTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client) {
        connect(m_client, &KavitaClient::pageReady, this, &MangaStageWindow::onPageReady);
        connect(m_client, &KavitaClient::pageDecodedReady, this, &MangaStageWindow::onPageDecodedReady);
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
    auto *brandLbl = new QLabel(QStringLiteral("DuoManga"), card);
    brandLbl->setObjectName(QStringLiteral("AccentText"));

    m_idleTitleLabel = new QLabel(QStringLiteral("Ready to Read"), card);
    m_idleTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(QString(), card);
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

    // Page 1: Full-Bleed Pure-Art 60fps GPU Manga Canvas Stage (zero permanent HUD clutter!)
    auto *stagePage = new QWidget(this);
    stagePage->setObjectName(QStringLiteral("DuoRoot"));
    auto *stageLay = new QVBoxLayout(stagePage);
    stageLay->setContentsMargins(0, 0, 0, 0);
    stageLay->setSpacing(0);

    m_mangaCanvas = new SmoothMangaCanvas(stagePage);
    m_mangaCanvas->setObjectName(QStringLiteral("DuoMangaCanvas"));
    m_mangaCanvas->setCanvasBackground(canvasBackgroundColor(m_canvasTheme));
    connect(m_mangaCanvas, &SmoothMangaCanvas::scrolled, this, [this](double, double) {
        onCanvasScrolled();
    });
    connect(m_mangaCanvas, &SmoothMangaCanvas::overscrollEdge, this, &MangaStageWindow::onCanvasOverscrollEdge);
    connect(m_mangaCanvas, &SmoothMangaCanvas::singlePageTapRequested, this, [this](int visualDelta) {
        stepHorizontal(visualDelta);
    });
    connect(m_mangaCanvas, &SmoothMangaCanvas::canvasTapped, this, [this]() {
        if (m_hasChapter && !m_loadedPages.contains(m_currentPage) && m_client)
            requestWindowAround(m_currentPage);
    });
    connect(m_mangaCanvas, &SmoothMangaCanvas::autoScrollStateChanged,
            this, &MangaStageWindow::autoScrollChanged);
    connect(m_mangaCanvas, &SmoothMangaCanvas::panelStateChanged,
            this, &MangaStageWindow::panelStateChanged);

    stageLay->addWidget(m_mangaCanvas, 1);
    m_stack->addWidget(stagePage);

    m_bannerPill = new QLabel(stagePage);
    m_bannerPill->setStyleSheet(QStringLiteral(
        "background-color: rgba(16, 10, 26, 232);"
        "color: #F3E8FF;"
        "border: 1px solid #C084FC;"
        "border-radius: 12px;"
        "padding: 8px 18px;"
        "font-size: 14px;"
        "font-weight: 700;"));
    m_bannerPill->hide();

    // Page 2: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoManga, this);
    m_stack->addWidget(m_oskDockHost);

    // Narrow right-edge vertical swipe on DSI-1 for top-screen-only brightness without interfering with continuous scroll
    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);
    m_brightnessGesture = new duoshared::DuoStageGestureFilter(
        this, m_mangaCanvas, duoshared::DuoStageGestureFilter::Mode::RightEdgeOnly, this);
    m_brightnessGesture->setAccentColor(mangaAccent);
    m_brightnessGesture->setEnabledCallback([this]() {
        return m_stack && m_stack->currentIndex() == 1 && m_hasChapter;
    });
    connect(m_brightnessGesture, &duoshared::DuoStageGestureFilter::brightnessChanged,
            this, &MangaStageWindow::topBrightnessChanged);

    m_scrubOverlay = new duoshared::DuoScrubOverlay(this);
    m_scrubOverlay->setAccentColor(mangaAccent);

    m_stack->setCurrentIndex(0);
}

void MangaStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoManga));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
}

void MangaStageWindow::showSeriesIdle(const KavitaSeries &series, const QMap<QString, QString> &coverHeaders) {
    if (m_hasChapter)
        return;
    const QString title = series.displayTitle();
    if (title.isEmpty()) {
        m_expectedIdleCoverKey.clear();
        m_idleTitleLabel->setText(QStringLiteral("Ready to Read"));
        m_idleMetaLabel->clear();
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(128, duoshared::AppId::DuoManga));
        return;
    }
    m_idleTitleLabel->setText(title);
    QStringList meta;
    if (!series.externalSourceName.isEmpty())
        meta.append(series.externalSourceName);
    else if (!series.libraryName.isEmpty())
        meta.append(series.libraryName);
    if (!series.author.isEmpty())
        meta.append(QStringLiteral("Author: ") + series.author);
    if (!series.status.isEmpty())
        meta.append(QStringLiteral("Status: ") + series.status);
    if (series.pages > 0)
        meta.append(QStringLiteral("%1 / %2 pages read").arg(series.pagesRead).arg(series.pages));
    if (!series.summary.isEmpty())
        meta.append(series.summary);
    m_idleMetaLabel->setText(meta.join(QStringLiteral("\n")));

    if (!series.coverUrl.isEmpty() && m_client) {
        m_expectedIdleCoverKey = seriesCoverCacheKey(series);
        m_client->requestCover(m_expectedIdleCoverKey, series.coverUrl, coverHeaders);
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
    if (m_mangaCanvas)
        m_mangaCanvas->clearAllPages();
    m_chapter = chapter;
    if (m_chapter.isExternal() && m_chapter.pages <= 0 && !m_chapter.externalPageUrls.isEmpty())
        m_chapter.pages = m_chapter.externalPageUrls.size();
    m_hasChapter = true;
    m_loadedPages.clear();
    m_progressDirty = false;
    m_pageNotifyDirty = false;
    m_prefetchedNext = false;
    m_prefetchedPrev = false;
    m_edgeFlowCooldown.restart();

    const int maxPage = std::max(0, m_chapter.pages - 1);
    const int resumeIdx = (m_chapter.pages > 0 && m_chapter.pagesRead >= m_chapter.pages)
                              ? 0
                              : std::clamp(m_chapter.pagesRead, 0, maxPage);
    const bool startAtBottom = (startPage == -2);
    const int initial = startAtBottom ? maxPage : ((startPage >= 0) ? startPage : resumeIdx);
    m_currentPage = std::clamp(initial, 0, maxPage);

    m_stack->setCurrentIndex(1);
    rebuildCanvas();

    if (m_chapter.format == 3) {
        if (m_mangaCanvas) {
            m_mangaCanvas->setPageMessage(
                0, QStringLiteral("EPUB book — open in DuoRead"));
        }
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
        return;
    }

    if (m_viewMode == MangaViewMode::ContinuousScroll && m_mangaCanvas) {
        const int targetPage = m_currentPage;
        auto scrollInitial = [this, targetPage, startAtBottom]() {
            if (!m_hasChapter || !m_mangaCanvas || m_viewMode != MangaViewMode::ContinuousScroll)
                return;
            m_ignoreScrollUpdate = true;
            if (startAtBottom)
                m_mangaCanvas->scrollToBottom();
            else if (m_currentPage == targetPage)
                m_mangaCanvas->scrollToPage(targetPage);
            m_ignoreScrollUpdate = false;
        };
        scrollInitial();
        QTimer::singleShot(0, this, scrollInitial);
    }
    if (!m_chapter.isExternal() && !m_chapter.isDownloadedOffline && m_chapter.id > 0 && m_client &&
        m_client->config().authMode != QLatin1String("opds")) {
        m_client->fetchChapterInfo(m_chapter.id);
    }
    requestWindowAround(m_currentPage);
    checkPrefetchThresholds();
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::closeChapter() {
    if (!m_hasChapter)
        return;
    hidePageScrub();
    if (m_pageNotifyTimer)
        m_pageNotifyTimer->stop();
    m_pageNotifyDirty = false;
    m_progressDirty = true;
    flushProgressSync();
    m_hasChapter = false;
    m_loadedPages.clear();
    if (m_mangaCanvas)
        m_mangaCanvas->clearAllPages();
    if (m_bannerPill)
        m_bannerPill->hide();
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
    if (m_viewMode == MangaViewMode::ContinuousScroll && m_mangaCanvas) {
        const int targetPage = m_currentPage;
        m_ignoreScrollUpdate = true;
        m_mangaCanvas->scrollToPage(targetPage);
        m_ignoreScrollUpdate = false;
        QTimer::singleShot(0, this, [this, targetPage]() {
            if (m_hasChapter && m_mangaCanvas && m_viewMode == MangaViewMode::ContinuousScroll && m_currentPage == targetPage) {
                m_ignoreScrollUpdate = true;
                m_mangaCanvas->scrollToPage(targetPage);
                m_ignoreScrollUpdate = false;
            }
        });
    }
    requestWindowAround(m_currentPage);
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::setReadingDirection(ReadingDirection dir) {
    m_direction = dir;
    if (m_mangaCanvas)
        m_mangaCanvas->setReadingDirection(dir);
    if (m_hasChapter)
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::setZoomPercent(int zoomPercent) {
    const int clamped = std::clamp(zoomPercent, 100, 175);
    if (m_zoomPercent == clamped)
        return;
    m_zoomPercent = clamped;
    if (!m_hasChapter || !m_mangaCanvas)
        return;
    // Instant 60fps GPU scaling — zero CPU QPixmap::scaledToWidth stall!
    m_ignoreScrollUpdate = true;
    m_mangaCanvas->setChapterLayout(std::max(1, m_chapter.pages), m_viewMode, m_zoomPercent, m_currentPage);
    m_ignoreScrollUpdate = false;
}

void MangaStageWindow::setContinuousChapters(bool enabled) {
    m_continuousChapters = enabled;
    if (m_continuousChapters && m_hasChapter)
        checkPrefetchThresholds();
}

void MangaStageWindow::setCanvasTheme(const QString &canvasTheme) {
    m_canvasTheme = canvasTheme.trimmed().isEmpty() ? QStringLiteral("softdark") : canvasTheme;
    if (m_mangaCanvas)
        m_mangaCanvas->setCanvasBackground(canvasBackgroundColor(m_canvasTheme));
}

void MangaStageWindow::setAutoCropMargins(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAutoCropMargins(enabled);
}

void MangaStageWindow::setAntiMoireFilter(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAntiMoireFilter(enabled);
}

void MangaStageWindow::setWarmthPreset(MangaWarmthPreset preset) {
    if (m_mangaCanvas)
        m_mangaCanvas->setWarmthPreset(preset);
}

void MangaStageWindow::setCrispInkBoost(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setCrispInkBoost(enabled);
}

void MangaStageWindow::setSmartSpreadSplit(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setSmartSpreadSplit(enabled);
}

void MangaStageWindow::setGrayscaleFastPath(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setGrayscaleFastPath(enabled);
}

void MangaStageWindow::focusNormalizedPoint(const QPointF &normPt, int panelIdx) {
    if (m_mangaCanvas && m_hasChapter)
        m_mangaCanvas->focusNormalizedPoint(normPt, panelIdx);
}

QImage MangaStageWindow::currentPageImage() const {
    if (m_loadedPages.contains(m_currentPage))
        return m_loadedPages.value(m_currentPage);
    return m_mangaCanvas ? m_mangaCanvas->pageImageForLoupe(m_currentPage) : QImage();
}

QVector<QRectF> MangaStageWindow::currentPagePanels() const {
    return m_mangaCanvas ? m_mangaCanvas->panelsForPage(m_currentPage) : QVector<QRectF>{};
}

int MangaStageWindow::currentPanelIndex() const {
    return m_mangaCanvas ? m_mangaCanvas->currentPanelIndex() : 0;
}

int MangaStageWindow::currentPagePanelCount() const {
    return m_mangaCanvas ? m_mangaCanvas->currentPagePanelCount() : 0;
}

void MangaStageWindow::showBrightnessFeedback(int percent) {
    if (m_brightnessGesture)
        m_brightnessGesture->showBrightnessHud(percent);
}

void MangaStageWindow::setScrollConfig(int speed, int accel) {
    if (m_mangaCanvas)
        m_mangaCanvas->setScrollConfig(speed, accel);
}

void MangaStageWindow::setDpadScrollDirection(int dirY) {
    if (m_mangaCanvas)
        m_mangaCanvas->setDpadDirection(dirY);
}

void MangaStageWindow::setStickScrollAxes(double axisX, double axisY) {
    if (m_mangaCanvas)
        m_mangaCanvas->setStickAxes(axisX, axisY);
}

void MangaStageWindow::setAutoScrollEnabled(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAutoScrollEnabled(enabled);
}

bool MangaStageWindow::isAutoScrollEnabled() const {
    return m_mangaCanvas && m_mangaCanvas->isAutoScrollEnabled();
}

void MangaStageWindow::setAutoScrollSpeed(int speed) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAutoScrollSpeed(speed);
}

void MangaStageWindow::forwardWheelEvent(QWheelEvent *event) {
    if (m_mangaCanvas && event)
        m_mangaCanvas->handleWheelEvent(event);
}

void MangaStageWindow::stopScrollMotion() {
    if (m_mangaCanvas)
        m_mangaCanvas->stopMotion();
}

MangaScrollPerfStats MangaStageWindow::scrollPerfStats() const {
    return m_mangaCanvas ? m_mangaCanvas->perfStats() : MangaScrollPerfStats{};
}

void MangaStageWindow::resetScrollPerfStats() {
    if (m_mangaCanvas)
        m_mangaCanvas->resetPerfStats();
}

void MangaStageWindow::showTransientBanner(const QString &text, int durationMs) {
    if (!m_bannerPill || text.isEmpty())
        return;
    m_bannerPill->setText(text);
    m_bannerPill->adjustSize();
    m_bannerPill->move(std::max(16, (width() - m_bannerPill->width()) / 2), 18);
    m_bannerPill->show();
    m_bannerPill->raise();
    if (m_bannerTimer)
        m_bannerTimer->start(std::max(500, durationMs));
}

void MangaStageWindow::checkPrefetchThresholds() {
    if (!m_hasChapter || !m_continuousChapters || m_chapter.pages <= 0)
        return;
    if (!m_prefetchedNext && m_currentPage >= std::max(0, m_chapter.pages - 3)) {
        m_prefetchedNext = true;
        Q_EMIT prefetchChapterRequested(1);
    }
    if (!m_prefetchedPrev && m_currentPage <= 1) {
        m_prefetchedPrev = true;
        Q_EMIT prefetchChapterRequested(-1);
    }
}

void MangaStageWindow::rebuildCanvas() {
    if (!m_mangaCanvas)
        return;
    m_ignoreScrollUpdate = true;
    m_mangaCanvas->setChapterLayout(std::max(1, m_chapter.pages), m_viewMode, m_zoomPercent, m_currentPage);
    m_ignoreScrollUpdate = false;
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
    if (!m_hasChapter || chapterKey != m_chapter.uniqueKey() || !m_mangaCanvas)
        return;
    if (!ok || pixmap.isNull()) {
        const QString msg = QStringLiteral("Page %1 failed: %2")
                                .arg(pageIndex + 1)
                                .arg(error.isEmpty() ? QStringLiteral("Load error") : error);
        m_mangaCanvas->setPageMessage(pageIndex, msg);
        return;
    }

    const QImage img = pixmap.toImage();
    m_loadedPages.insert(pageIndex, img);
    for (auto it = m_loadedPages.begin(); it != m_loadedPages.end();) {
        if (std::abs(it.key() - m_currentPage) > 12)
            it = m_loadedPages.erase(it);
        else
            ++it;
    }
    m_mangaCanvas->setPageImageRaw(pageIndex, img);
    Q_EMIT pageContentUpdated(pageIndex);
}

void MangaStageWindow::onPageDecodedReady(const QString &chapterKey,
                                          int pageIndex,
                                          const DecodedMangaPage &decoded,
                                          bool ok,
                                          const QString &error) {
    if (!m_hasChapter || chapterKey != m_chapter.uniqueKey() || !m_mangaCanvas)
        return;
    if (!ok || !decoded.isValid()) {
        const QString msg = QStringLiteral("Page %1 failed: %2")
                                .arg(pageIndex + 1)
                                .arg(error.isEmpty() ? QStringLiteral("Load error") : error);
        m_mangaCanvas->setPageMessage(pageIndex, msg);
        return;
    }

    m_loadedPages.insert(pageIndex, decoded.image);
    for (auto it = m_loadedPages.begin(); it != m_loadedPages.end();) {
        if (std::abs(it.key() - m_currentPage) > 12)
            it = m_loadedPages.erase(it);
        else
            ++it;
    }
    m_mangaCanvas->setPageDecoded(pageIndex, decoded);
    Q_EMIT pageContentUpdated(pageIndex);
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

void MangaStageWindow::goToPage(int pageIndex, bool syncRemote, bool startAtLastPanel) {
    if (!m_hasChapter || m_chapter.pages <= 0 || !m_mangaCanvas)
        return;
    const int target = std::clamp(pageIndex, 0, m_chapter.pages - 1);
    const bool changed = (target != m_currentPage);
    m_currentPage = target;

    m_ignoreScrollUpdate = true;
    if (m_viewMode == MangaViewMode::ContinuousScroll)
        m_mangaCanvas->scrollToPage(m_currentPage);
    else
        m_mangaCanvas->setCurrentSinglePage(m_currentPage, startAtLastPanel);
    m_ignoreScrollUpdate = false;

    requestWindowAround(m_currentPage);
    if (syncRemote && m_client) {
        m_progressDirty = true;
        flushProgressSync();
    }
    if (changed)
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::onCanvasScrolled() {
    if (m_ignoreScrollUpdate || !m_hasChapter || !m_mangaCanvas ||
        m_viewMode != MangaViewMode::ContinuousScroll)
        return;

    const int bestIdx = m_mangaCanvas->pageIndexAtViewportCenter();
    if (bestIdx != m_currentPage && bestIdx >= 0 && bestIdx < std::max(1, m_chapter.pages)) {
        m_currentPage = bestIdx;
        requestWindowAround(m_currentPage);
        checkPrefetchThresholds();
        scheduleProgressSync();
        m_pageNotifyDirty = true;
    }
    // Debounce DP-1 page-label repaints until scroll pauses so DP-1 never stalls DSI-1 60 Hz vsync!
    if (m_pageNotifyDirty && m_pageNotifyTimer)
        m_pageNotifyTimer->start();
}

void MangaStageWindow::onCanvasOverscrollEdge(int deltaDir) {
    if (!m_hasChapter || !m_continuousChapters || m_viewMode != MangaViewMode::ContinuousScroll)
        return;
    if (m_edgeFlowCooldown.elapsed() <= 650)
        return;
    if (deltaDir > 0 && m_currentPage >= std::max(0, m_chapter.pages - 1)) {
        m_edgeFlowCooldown.restart();
        Q_EMIT autoChapterFlowRequested(+1);
    } else if (deltaDir < 0 && m_currentPage == 0) {
        m_edgeFlowCooldown.restart();
        Q_EMIT autoChapterFlowRequested(-1);
    }
}

void MangaStageWindow::stepPage(int logicalDelta) {
    if (!m_hasChapter)
        return;
    if (m_mangaCanvas && m_viewMode == MangaViewMode::PanelFlow &&
        m_mangaCanvas->stepPanel(logicalDelta)) {
        return;
    }
    if (m_mangaCanvas && m_viewMode != MangaViewMode::ContinuousScroll &&
        m_mangaCanvas->stepSpreadHalf(logicalDelta)) {
        return;
    }
    const int next = m_currentPage + logicalDelta;
    if (next < 0) {
        Q_EMIT chapterStepRequested(-1);
        return;
    }
    if (next >= m_chapter.pages) {
        Q_EMIT chapterStepRequested(1);
        return;
    }
    const bool startAtLastPanel = (m_viewMode == MangaViewMode::PanelFlow && logicalDelta < 0);
    goToPage(next, true, startAtLastPanel);
}

void MangaStageWindow::stepHorizontal(int visualDelta) {
    const int logical = (m_direction == ReadingDirection::Rtl) ? -visualDelta : visualDelta;
    stepPage(logical);
}

void MangaStageWindow::scrollVertical(int deltaPixels) {
    if (!m_hasChapter || !m_mangaCanvas || deltaPixels == 0)
        return;
    m_mangaCanvas->scrollByPixels(0.0, static_cast<double>(deltaPixels));
}

void MangaStageWindow::scrollHorizontal(int deltaPixels) {
    if (!m_hasChapter || !m_mangaCanvas || deltaPixels == 0)
        return;
    m_mangaCanvas->scrollByPixels(static_cast<double>(deltaPixels), 0.0);
}

bool MangaStageWindow::canPanVertically() const {
    return m_hasChapter && m_mangaCanvas && m_mangaCanvas->maxScrollY() > 4.0;
}

bool MangaStageWindow::canPanHorizontally() const {
    return m_hasChapter && m_mangaCanvas && m_mangaCanvas->maxScrollX() > 4.0;
}

bool MangaStageWindow::panOrStepHorizontal(int visualDelta, int pixels) {
    if (!m_hasChapter || !m_mangaCanvas)
        return false;
    if (canPanHorizontally()) {
        const double sx = m_mangaCanvas->scrollX();
        const double mx = m_mangaCanvas->maxScrollX();
        if (visualDelta < 0 && sx > 2.0) {
            m_mangaCanvas->scrollByPixels(-static_cast<double>(pixels), 0.0);
            return true;
        }
        if (visualDelta > 0 && sx < mx - 2.0) {
            m_mangaCanvas->scrollByPixels(static_cast<double>(pixels), 0.0);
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
    if (m_chapter.format == 3 && m_mangaCanvas) {
        m_mangaCanvas->setPageMessage(
            0, QStringLiteral("EPUB book — open in DuoRead"));
    } else {
        requestWindowAround(m_currentPage);
    }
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

void MangaStageWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
}

void MangaStageWindow::keyPressEvent(QKeyEvent *event) {
    if (m_hasChapter) {
        switch (event->key()) {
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
      m_suwayomi(new SuwayomiClient(this)),
      m_mangayomi(new MangayomiEngine(this)),
      m_stageWin(stageWin),
      m_gamepad(new duoshared::DuoGamepad(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoManga Deck"));

    m_cfg = m_client ? m_client->config() : KavitaConfigStore::load();
    m_horizRepeatClock.start();

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    syncReaderControlState();
    rebuildLibrarySwitcherBar();
    updateReaderTabVisibility();
    qApp->installEventFilter(this);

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
        connect(m_client, &KavitaClient::downloadQueueChanged, this, &MangaDeckWindow::refreshDownloadQueueUi);
    }

    // Suwayomi (Tachiyomi / Mihon .apk extensions)
    connect(m_suwayomi, &SuwayomiClient::extensionReposLoaded, this, &MangaDeckWindow::onSuwayomiReposLoaded);
    connect(m_suwayomi, &SuwayomiClient::extensionReposSaved, this, &MangaDeckWindow::onSuwayomiReposSaved);
    connect(m_suwayomi, &SuwayomiClient::extensionsLoaded, this, &MangaDeckWindow::onSuwayomiExtensionsLoaded);
    connect(m_suwayomi, &SuwayomiClient::extensionUpdated, this, &MangaDeckWindow::onSuwayomiExtensionUpdated);
    connect(m_suwayomi, &SuwayomiClient::sourcesLoaded, this, &MangaDeckWindow::onSuwayomiSourcesLoaded);
    connect(m_suwayomi, &SuwayomiClient::sourceMangaLoaded, this, &MangaDeckWindow::onSuwayomiSourceMangaLoaded);
    connect(m_suwayomi, &SuwayomiClient::libraryMangasLoaded, this, &MangaDeckWindow::onSuwayomiLibraryLoaded);
    connect(m_suwayomi, &SuwayomiClient::mangaDetailLoaded, this, &MangaDeckWindow::onSuwayomiMangaDetailLoaded);
    connect(m_suwayomi, &SuwayomiClient::mangaLibraryToggled, this, &MangaDeckWindow::onSuwayomiLibraryToggled);
    connect(m_suwayomi, &SuwayomiClient::chapterPagesLoaded, this, &MangaDeckWindow::onSuwayomiChapterPagesLoaded);

    // Mangayomi JS (embedded on-device QuickJS-NG engine)
    connect(m_mangayomi, &MangayomiEngine::repositoryLoaded, this, &MangaDeckWindow::onJsRepoLoaded);
    connect(m_mangayomi, &MangayomiEngine::extensionInstalled, this, &MangaDeckWindow::onJsExtensionInstalled);
    connect(m_mangayomi, &MangayomiEngine::extensionUninstalled, this, &MangaDeckWindow::onJsExtensionUninstalled);
    connect(m_mangayomi, &MangayomiEngine::mangaListLoaded, this, &MangaDeckWindow::onJsMangaListLoaded);
    connect(m_mangayomi, &MangayomiEngine::globalSearchChunk, this, &MangaDeckWindow::onJsGlobalSearchChunk);
    connect(m_mangayomi, &MangayomiEngine::globalSearchFinished, this, &MangaDeckWindow::onJsGlobalSearchFinished);
    connect(m_mangayomi, &MangayomiEngine::mangaDetailLoaded, this, &MangaDeckWindow::onJsMangaDetailLoaded);
    connect(m_mangayomi, &MangayomiEngine::chapterPagesLoaded, this, &MangaDeckWindow::onJsChapterPagesLoaded);

    if (m_stageWin) {
        m_stageWin->setContinuousChapters(m_cfg.continuousChapters);
        m_stageWin->setCanvasTheme(m_cfg.canvasTheme);
        m_stageWin->setReadingDirection(parseReadingDirection(m_cfg.readingDirection));
        m_stageWin->setAutoCropMargins(m_cfg.autoCropMargins);
        m_stageWin->setAntiMoireFilter(m_cfg.antiMoireFilter);
        m_stageWin->setWarmthPreset(parseMangaWarmthPreset(m_cfg.warmthPreset));
        m_stageWin->setCrispInkBoost(m_cfg.crispInkBoost);
        m_stageWin->setSmartSpreadSplit(m_cfg.smartSpreadSplit);
        m_stageWin->setGrayscaleFastPath(m_cfg.grayscaleFastPath);
        m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        m_stageWin->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
        connect(m_stageWin, &MangaStageWindow::chapterStateChanged, this, &MangaDeckWindow::onStageChapterStateChanged);
        connect(m_stageWin, &MangaStageWindow::pageContentUpdated, this, [this](int pageIndex) {
            if (m_stageWin && pageIndex == m_stageWin->currentPage())
                syncLoupeWidget();
        });
        connect(m_stageWin, &MangaStageWindow::panelStateChanged, this, [this](int, int panelIdx, int panelCount) {
            if (m_loupeWidget)
                m_loupeWidget->setActivePanelIndex(panelIdx);
            if (m_stageWin && m_stageWin->hasActiveChapter() &&
                m_stageWin->viewMode() == MangaViewMode::PanelFlow && m_readerSubtitleLabel) {
                m_readerSubtitleLabel->setText(
                    QStringLiteral("Panel Flow · Page %1/%2 · Panel %3/%4 (%5)")
                        .arg(m_stageWin->currentPage() + 1)
                        .arg(std::max(1, m_stageWin->totalPages()))
                        .arg(panelIdx + 1)
                        .arg(std::max(1, panelCount))
                        .arg((m_cfg.readingDirection == QLatin1String("ltr")) ? QStringLiteral("LTR") : QStringLiteral("RTL")));
            }
        });
        connect(m_stageWin, &MangaStageWindow::chapterStepRequested, this, &MangaDeckWindow::onStageChapterStepRequested);
        connect(m_stageWin, &MangaStageWindow::autoChapterFlowRequested, this, &MangaDeckWindow::onStageAutoChapterFlowRequested);
        connect(m_stageWin, &MangaStageWindow::prefetchChapterRequested, this, &MangaDeckWindow::onStagePrefetchChapterRequested);
        connect(m_stageWin, &MangaStageWindow::topBrightnessChanged, this, [this](int pct) {
            if (m_topBrightnessSlider) {
                QSignalBlocker b(m_topBrightnessSlider);
                m_topBrightnessSlider->setValue(std::clamp(pct, 5, 100));
            }
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(std::clamp(pct, 5, 100)));
        });
        connect(m_stageWin, &MangaStageWindow::autoScrollChanged, this, [this](bool running) {
            if (m_autoScrollToggleBtn) {
                QSignalBlocker b(m_autoScrollToggleBtn);
                m_autoScrollToggleBtn->setChecked(running);
                m_autoScrollToggleBtn->setText(running ? QStringLiteral("⏸  Pause Auto-Scroll")
                                                       : QStringLiteral("▶  Start Auto-Scroll"));
            }
        });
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
    for (QLineEdit *ed : {m_serverEdit, m_userEdit, m_passEdit, m_searchEdit,
                          m_extSourceSearchEdit, m_extGlobalSearchEdit, m_extRepoEdit,
                          m_newLibNameEdit, m_newLibUrlEdit, m_newLibUserEdit, m_newLibPassEdit}) {
        if (ed)
            connect(ed, &QLineEdit::textChanged, this, [this]() { syncOskMirror(); });
    }
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *) {
        if (m_oskWatcher && m_oskWatcher->isKeyboardOpen())
            syncOskMirror();
    });

    connect(m_gamepad, &duoshared::DuoGamepad::axesUpdated, this,
            [this](float, float, float, float, float, float) {
                syncSmoothScrollInputsToStage();
            });
    connect(m_gamepad, &duoshared::DuoGamepad::dpadChanged, this, [this](int, int dy) {
        if (!m_stageWin || !m_stageWin->hasActiveChapter()) {
            m_dpadHeldY = 0;
            syncSmoothScrollInputsToStage();
            return;
        }
        m_dpadHeldY = (parseDpadScrollMode(m_cfg.dpadScrollMode) == DpadScrollMode::Smooth) ? dy : 0;
        syncSmoothScrollInputsToStage();
    });
    connect(m_gamepad, &duoshared::DuoGamepad::buttonReleased, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if ((btn == B::DpadUp && m_dpadHeldY < 0) || (btn == B::DpadDown && m_dpadHeldY > 0)) {
            m_dpadHeldY = 0;
            syncSmoothScrollInputsToStage();
        }
    });

    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if (m_stageWin && m_stageWin->hasActiveChapter()) {
            const DpadScrollMode dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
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
                if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll && m_stageWin->zoomPercent() <= 100 &&
                    parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::LrOnly) {
                    break;
                }
                if (dpadMode == DpadScrollMode::Smooth) {
                    m_dpadHeldY = -1;
                    syncSmoothScrollInputsToStage();
                } else if (dpadMode == DpadScrollMode::PageStep) {
                    m_stageWin->panOrStepVertical(-1, 160);
                }
                break;
            case B::DpadDown:
                if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll && m_stageWin->zoomPercent() <= 100 &&
                    parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::LrOnly) {
                    break;
                }
                if (dpadMode == DpadScrollMode::Smooth) {
                    m_dpadHeldY = 1;
                    syncSmoothScrollInputsToStage();
                } else if (dpadMode == DpadScrollMode::PageStep) {
                    m_stageWin->panOrStepVertical(1, 160);
                }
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

        // Library navigation via controller when no active chapter
        if (m_rootStack->currentIndex() != 1 || m_modeStack->currentIndex() != 0)
            return;
        if (m_libBackendStack && m_libBackendStack->currentIndex() == 0) {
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
                activeList->setCurrentRow(std::max(0, activeList->currentRow() - 1));
            } else if (btn == B::DpadDown && activeList && activeList->count() > 0) {
                activeList->setCurrentRow(std::min(activeList->count() - 1, activeList->currentRow() + 1));
            } else if (btn == B::South) {
                if (activeList && activeList->currentRow() >= 0)
                    activeList->itemClicked(activeList->currentItem());
                else if (m_readSelectedBtn && m_readSelectedBtn->isEnabled())
                    m_readSelectedBtn->click();
            }
        } else if (m_libBackendStack && m_libBackendStack->currentIndex() == 1) {
            QListWidget *activeList = nullptr;
            switch (m_extLeftStack->currentIndex()) {
            case 0: activeList = m_extLibraryList; break;
            case 1: activeList = m_extBrowseList; break;
            case 2: activeList = m_extGlobalList; break;
            case 3: activeList = m_extCatalogList; break;
            default: break;
            }
            if (btn == B::L1) {
                switchExtSubTab(std::max(0, m_extLeftStack->currentIndex() - 1));
            } else if (btn == B::R1) {
                switchExtSubTab(std::min(3, m_extLeftStack->currentIndex() + 1));
            } else if (btn == B::DpadUp && activeList && activeList->count() > 0) {
                activeList->setCurrentRow(std::max(0, activeList->currentRow() - 1));
            } else if (btn == B::DpadDown && activeList && activeList->count() > 0) {
                activeList->setCurrentRow(std::min(activeList->count() - 1, activeList->currentRow() + 1));
            } else if (btn == B::South) {
                if (activeList && activeList->currentRow() >= 0)
                    activeList->itemClicked(activeList->currentItem());
                else if (m_extReadBtn && m_extReadBtn->isEnabled())
                    m_extReadBtn->click();
            }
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

    // Dark Trackpad First overlay (0/255 IPS backlight off, Tap/Swipe L/R turns page/panel with LRA haptic,
    // Vertical drag scrolls, Double-Tap wakes DP-1 UI cleanly!)
    m_darkTrackpad = new duoshared::DuoDarkTrackpad(this);
    m_darkTrackpad->setObjectName(QStringLiteral("DeckDarkTrackpad"));
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::pageStepRequested, this, [this](int visualDelta) {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->stepHorizontal(visualDelta);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::smoothScrollDelta, this, [this](double dyPx) {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->scrollVertical(static_cast<int>(std::lround(dyPx)));
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::wakeUiRequested, this, [this]() {
        setDeckSleep(false);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::activeChanged, this, [this](bool active) {
        m_deckAsleep = active;
        if (!active)
            resetReaderIdleTimer();
    });

    m_readerIdleTimer = new QTimer(this);
    m_readerIdleTimer->setSingleShot(true);
    m_readerIdleTimer->setInterval(12000);
    connect(m_readerIdleTimer, &QTimer::timeout, this, [this]() {
        const bool readingActive = (m_cfg.autoSleepBottomDeck &&
                                    m_rootStack && m_rootStack->currentIndex() == 1 &&
                                    m_modeStack && m_modeStack->currentIndex() == 1 &&
                                    m_stageWin && m_stageWin->hasActiveChapter());
        if (readingActive && !m_deckAsleep && (!m_dimOverlay || !m_dimOverlay->isVisible()))
            setDeckSleep(true);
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
    auto *title = new QLabel(QStringLiteral("DuoManga"), page);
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
    m_authRestBtn = new QPushButton(QStringLiteral("Kavita"), page);
    m_authOpdsBtn = new QPushButton(QStringLiteral("OPDS Feed"), page);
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
        m_serverEdit->setPlaceholderText(QStringLiteral("http://server:5000"));
        m_signInBtn->setText(QStringLiteral("Sign In"));
    });
    connect(m_authOpdsBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.authMode = QStringLiteral("opds");
        m_authRestBtn->setChecked(false);
        m_authOpdsBtn->setChecked(true);
        m_restCredWidget->setVisible(false);
        m_serverEdit->setPlaceholderText(QStringLiteral("http://server:5000/api/opds/..."));
        m_signInBtn->setText(QStringLiteral("Open OPDS Feed"));
    });
    modeRow->addWidget(m_authRestBtn, 1);
    modeRow->addWidget(m_authOpdsBtn, 1);
    lay->addLayout(modeRow);

    auto *srvRow = new QHBoxLayout();
    srvRow->setSpacing(8);
    m_serverEdit = new QLineEdit(page);
    m_serverEdit->setPlaceholderText(QStringLiteral("http://server:5000"));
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

    m_serverStatusLabel = new QLabel(QString(), page);
    m_serverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_serverStatusLabel->setWordWrap(true);
    lay->addWidget(m_serverStatusLabel);

    m_restCredWidget = new QWidget(page);
    auto *credLay = new QVBoxLayout(m_restCredWidget);
    credLay->setContentsMargins(0, 0, 0, 0);
    credLay->setSpacing(8);
    m_userEdit = new QLineEdit(m_restCredWidget);
    m_userEdit->setPlaceholderText(QStringLiteral("Username"));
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

    auto *extRow = new QHBoxLayout();
    extRow->setSpacing(10);
    auto *addSuwayomiBtn = new QPushButton(QStringLiteral("Add Suwayomi"), page);
    addSuwayomiBtn->setMinimumHeight(44);
    connect(addSuwayomiBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(1);
        switchModeTab(0);
        openLibraryManager(MangaLibraryType::Suwayomi);
    });
    auto *addJsBtn = new QPushButton(QStringLiteral("Add Extensions"), page);
    addJsBtn->setMinimumHeight(44);
    connect(addJsBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(1);
        switchModeTab(0);
        openLibraryManager(MangaLibraryType::MangayomiJs);
    });
    extRow->addWidget(addSuwayomiBtn, 1);
    extRow->addWidget(addJsBtn, 1);
    lay->addLayout(extRow);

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
    m_headerBar->setTabVisible(1, false);
    m_headerBar->setQuitButtonVisible(false);
    m_headerBar->setActiveTab(0);
    connect(m_headerBar, &duoshared::DuoHeaderBar::tabSelected, this, &MangaDeckWindow::switchModeTab);
    connect(m_headerBar, &duoshared::DuoHeaderBar::themeToggleClicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_cfg.themeMode);
        const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
        setThemeMode(next, true);
    });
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
    auto *outer = new QWidget(this);
    outer->setObjectName(QStringLiteral("PageContainer"));
    auto *outerLay = new QVBoxLayout(outer);
    outerLay->setContentsMargins(0, 0, 0, 0);
    outerLay->setSpacing(6);

    // Top horizontal Multi-Library Switcher Bar
    auto *swScroll = new QScrollArea(outer);
    swScroll->setObjectName(QStringLiteral("PageContainer"));
    swScroll->setFixedHeight(44);
    swScroll->setFrameShape(QFrame::NoFrame);
    swScroll->setWidgetResizable(true);
    swScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableHorizontalTouchScroll(swScroll);

    m_librarySwitcherBar = new QWidget(swScroll);
    m_librarySwitcherBar->setObjectName(QStringLiteral("ScrollContent"));
    m_librarySwitcherLay = new QHBoxLayout(m_librarySwitcherBar);
    m_librarySwitcherLay->setContentsMargins(0, 0, 0, 0);
    m_librarySwitcherLay->setSpacing(6);
    swScroll->setWidget(m_librarySwitcherBar);
    outerLay->addWidget(swScroll);

    m_libBackendStack = new QStackedWidget(outer);
    m_libBackendStack->addWidget(createKavitaBackendWidget());
    m_libBackendStack->addWidget(createExternalBackendWidget());
    m_libBackendStack->addWidget(createLibraryManagerWidget());
    outerLay->addWidget(m_libBackendStack, 1);

    return outer;
}

QWidget *MangaDeckWindow::createKavitaBackendWidget() {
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

    // Sub 2: Offline chapters & Active Download Queue
    auto *offPage = new QWidget(m_libListStack);
    auto *offLay = new QVBoxLayout(offPage);
    offLay->setContentsMargins(0, 0, 0, 0);
    offLay->setSpacing(5);

    auto *dlModeRow = new QHBoxLayout();
    dlModeRow->setSpacing(4);
    m_dlModeSafeBtn = new QPushButton(QStringLiteral("Safe 1×"), offPage);
    m_dlModeSmartBtn = new QPushButton(QStringLiteral("⚡ Smart 2×"), offPage);
    m_dlModeFastBtn = new QPushButton(QStringLiteral("Fast 3×"), offPage);
    for (QPushButton *b : {m_dlModeSafeBtn, m_dlModeSmartBtn, m_dlModeFastBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(30);
        dlModeRow->addWidget(b, 1);
    }
    auto applyDlMode = [this](DownloadConcurrencyMode mode) {
        m_cfg.downloadConcurrency = downloadConcurrencyModeKey(mode);
        if (m_client)
            m_client->setDownloadConcurrency(mode);
        saveConfig();
        syncReaderControlState();
    };
    connect(m_dlModeSafeBtn, &QPushButton::clicked, this, [applyDlMode]() { applyDlMode(DownloadConcurrencyMode::Safe1x); });
    connect(m_dlModeSmartBtn, &QPushButton::clicked, this, [applyDlMode]() { applyDlMode(DownloadConcurrencyMode::Smart2x); });
    connect(m_dlModeFastBtn, &QPushButton::clicked, this, [applyDlMode]() { applyDlMode(DownloadConcurrencyMode::Fast3x); });
    offLay->addLayout(dlModeRow);

    auto *dlCtrlRow = new QHBoxLayout();
    dlCtrlRow->setSpacing(4);
    m_dlPauseBtn = new QPushButton(QStringLiteral("⏸ Pause"), offPage);
    m_dlPauseBtn->setMinimumHeight(30);
    connect(m_dlPauseBtn, &QPushButton::clicked, this, [this]() {
        if (!m_client)
            return;
        if (m_client->isDownloadsPaused())
            m_client->resumeDownloads();
        else
            m_client->pauseDownloads();
        refreshDownloadQueueUi();
    });
    m_dlRetryBtn = new QPushButton(QStringLiteral("↻ Retry Failed"), offPage);
    m_dlRetryBtn->setMinimumHeight(30);
    connect(m_dlRetryBtn, &QPushButton::clicked, this, [this]() {
        if (m_client)
            m_client->retryFailedDownloads();
    });
    dlCtrlRow->addWidget(m_dlPauseBtn, 1);
    dlCtrlRow->addWidget(m_dlRetryBtn, 1);
    offLay->addLayout(dlCtrlRow);

    m_dlQueueList = new QListWidget(offPage);
    m_dlQueueList->setMaximumHeight(112);
    duoshared::enableTouchScroll(m_dlQueueList);
    m_dlQueueList->hide();
    offLay->addWidget(m_dlQueueList);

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
    m_seriesMetaLabel = new QLabel(QString(), rightCard);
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
            m_downloadSelectedBtn->setText(QStringLiteral("Queued..."));
            m_client->downloadChapterOffline(ch);
            updateChapterRowDisplay(row);
        }
    });

    m_downloadAllBtn = new QPushButton(QStringLiteral("⬇ All"), rightCard);
    m_downloadAllBtn->setEnabled(false);
    connect(m_downloadAllBtn, &QPushButton::clicked, this, [this]() {
        if (!m_client || m_seriesChapters.isEmpty())
            return;
        int queued = 0;
        for (int i = 0; i < m_seriesChapters.size(); ++i) {
            const auto &ch = m_seriesChapters[i];
            if (!ch.isDownloadedOffline && !m_client->isChapterQueuedOrActive(ch.uniqueKey())) {
                m_client->downloadChapterOffline(ch);
                updateChapterRowDisplay(i);
                ++queued;
            }
        }
        if (queued > 0 && m_seriesMetaLabel)
            m_seriesMetaLabel->setText(QStringLiteral("Queued %1 chapter(s) for offline download").arg(queued));
    });

    actRow->addWidget(m_readSelectedBtn, 2);
    actRow->addWidget(m_downloadSelectedBtn, 2);
    actRow->addWidget(m_downloadAllBtn, 1);

    metaCol->addWidget(m_seriesTitleLabel);
    metaCol->addWidget(m_seriesMetaLabel);
    metaCol->addStretch(1);
    metaCol->addLayout(actRow);
    headRow->addWidget(m_seriesCoverLabel);
    headRow->addLayout(metaCol, 1);
    rightLay->addLayout(headRow);

    auto *chHdr = new QLabel(QStringLiteral("Chapters"), rightCard);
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
        const bool inQueue = m_client && m_client->isChapterQueuedOrActive(ch.uniqueKey());
        if (inQueue) {
            m_downloadSelectedBtn->setEnabled(false);
            m_downloadSelectedBtn->setText(QStringLiteral("Queued..."));
        } else {
            m_downloadSelectedBtn->setEnabled(true);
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

QWidget *MangaDeckWindow::createExternalBackendWidget() {
    auto *pane = new QWidget(this);
    pane->setObjectName(QStringLiteral("PageContainer"));
    auto *split = new QHBoxLayout(pane);
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(10);

    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);

    // Left column: 2x2 sub-tabs + stacked lists
    auto *leftCol = new QVBoxLayout();
    leftCol->setSpacing(6);

    auto *subGrid = new QGridLayout();
    subGrid->setSpacing(6);
    m_extSubLibraryBtn = new QPushButton(QStringLiteral("Library"), pane);
    m_extSubBrowseBtn = new QPushButton(QStringLiteral("Browse"), pane);
    m_extSubGlobalBtn = new QPushButton(QStringLiteral("Global Search"), pane);
    m_extSubExtBtn = new QPushButton(QStringLiteral("Extensions && Repos"), pane);
    for (QPushButton *b : {m_extSubLibraryBtn, m_extSubBrowseBtn, m_extSubGlobalBtn, m_extSubExtBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(40);
    }
    connect(m_extSubLibraryBtn, &QPushButton::clicked, this, [this]() { switchExtSubTab(0); });
    connect(m_extSubBrowseBtn, &QPushButton::clicked, this, [this]() { switchExtSubTab(1); });
    connect(m_extSubGlobalBtn, &QPushButton::clicked, this, [this]() { switchExtSubTab(2); });
    connect(m_extSubExtBtn, &QPushButton::clicked, this, [this]() { switchExtSubTab(3); });

    subGrid->addWidget(m_extSubLibraryBtn, 0, 0);
    subGrid->addWidget(m_extSubBrowseBtn, 0, 1);
    subGrid->addWidget(m_extSubGlobalBtn, 1, 0);
    subGrid->addWidget(m_extSubExtBtn, 1, 1);
    leftCol->addLayout(subGrid);

    m_extLeftStack = new QStackedWidget(pane);

    // Sub 0: Saved Library
    m_extLibraryList = new QListWidget(m_extLeftStack);
    m_extLibraryList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_extLibraryList);
    duoshared::attachAlphabetFastScroll(m_extLibraryList, mangaAccent);
    connect(m_extLibraryList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_extLibraryList->row(it);
        if (idx >= 0 && idx < m_extLibraryMangas.size())
            selectExternalSeries(m_extLibraryMangas[idx]);
    });
    m_extLeftStack->addWidget(m_extLibraryList);

    // Sub 1: Source Browser
    auto *brPage = new QWidget(m_extLeftStack);
    auto *brLay = new QVBoxLayout(brPage);
    brLay->setContentsMargins(0, 0, 0, 0);
    brLay->setSpacing(6);

    m_extSourceCombo = new QComboBox(brPage);
    duoshared::enableTouchCombo(m_extSourceCombo);
    connect(m_extSourceCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (!m_syncingUi && m_extSourceCombo->currentIndex() >= 0)
            triggerExtBrowse(QStringLiteral("popular"));
    });
    brLay->addWidget(m_extSourceCombo);

    auto *brModeRow = new QHBoxLayout();
    brModeRow->setSpacing(6);
    m_extPopularBtn = new QPushButton(QStringLiteral("Popular"), brPage);
    m_extLatestBtn = new QPushButton(QStringLiteral("Latest"), brPage);
    m_extCheckReadableBtn = new QPushButton(QStringLiteral("🔍 Check"), brPage);
    m_extPopularBtn->setCheckable(true);
    m_extLatestBtn->setCheckable(true);
    m_extCheckReadableBtn->setCheckable(true);
    m_extPopularBtn->setChecked(true);
    m_extPopularBtn->setMinimumHeight(34);
    m_extLatestBtn->setMinimumHeight(34);
    m_extCheckReadableBtn->setMinimumHeight(34);
    connect(m_extPopularBtn, &QPushButton::clicked, this, [this]() {
        m_extPopularBtn->setChecked(true);
        m_extLatestBtn->setChecked(false);
        triggerExtBrowse(QStringLiteral("popular"));
    });
    connect(m_extLatestBtn, &QPushButton::clicked, this, [this]() {
        m_extPopularBtn->setChecked(false);
        m_extLatestBtn->setChecked(true);
        triggerExtBrowse(QStringLiteral("latest"));
    });
    connect(m_extCheckReadableBtn, &QPushButton::clicked, this, &MangaDeckWindow::toggleBrowseReadabilityCheck);
    brModeRow->addWidget(m_extPopularBtn, 1);
    brModeRow->addWidget(m_extLatestBtn, 1);
    brModeRow->addWidget(m_extCheckReadableBtn, 1);
    brLay->addLayout(brModeRow);

    auto *srcSrchRow = new QHBoxLayout();
    srcSrchRow->setSpacing(6);
    m_extSourceSearchEdit = new QLineEdit(brPage);
    m_extSourceSearchEdit->setPlaceholderText(QStringLiteral("Search source..."));
    auto *srcGoBtn = new QPushButton(QStringLiteral("Go"), brPage);
    srcGoBtn->setMinimumWidth(64);
    auto doSrcSearch = [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        m_extPopularBtn->setChecked(false);
        m_extLatestBtn->setChecked(false);
        triggerExtBrowse(QStringLiteral("search"));
    };
    connect(srcGoBtn, &QPushButton::clicked, this, doSrcSearch);
    connect(m_extSourceSearchEdit, &QLineEdit::returnPressed, this, doSrcSearch);
    srcSrchRow->addWidget(m_extSourceSearchEdit, 1);
    srcSrchRow->addWidget(srcGoBtn);
    brLay->addLayout(srcSrchRow);

    m_extBrowseList = new QListWidget(brPage);
    m_extBrowseList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_extBrowseList);
    connect(m_extBrowseList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_extBrowseList->row(it);
        if (idx >= 0 && idx < m_extBrowseMangas.size())
            selectExternalSeries(m_extBrowseMangas[idx]);
    });
    if (QScrollBar *vsb = m_extBrowseList->verticalScrollBar()) {
        connect(vsb, &QScrollBar::valueChanged, this, [this, vsb](int val) {
            if (m_extBrowseHasNext && !m_extBrowseLoadingMore && vsb->maximum() > 0 &&
                val >= vsb->maximum() - 2) {
                triggerExtBrowse(m_extBrowseMode, true);
            }
        });
    }
    brLay->addWidget(m_extBrowseList, 1);
    m_extLeftStack->addWidget(brPage);

    // Sub 2: Global Search across all installed sources/extensions
    auto *gsPage = new QWidget(m_extLeftStack);
    auto *gsLay = new QVBoxLayout(gsPage);
    gsLay->setContentsMargins(0, 0, 0, 0);
    gsLay->setSpacing(6);

    auto *gsBar = new QHBoxLayout();
    gsBar->setSpacing(6);
    m_extGlobalSearchEdit = new QLineEdit(gsPage);
    m_extGlobalSearchEdit->setPlaceholderText(QStringLiteral("Search all sources..."));
    auto *gsGoBtn = new QPushButton(QStringLiteral("Go"), gsPage);
    gsGoBtn->setObjectName(QStringLiteral("PrimaryButton"));
    gsGoBtn->setMinimumWidth(68);
    auto doGlobal = [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        const QString q = m_extGlobalSearchEdit->text().trimmed();
        if (q.isEmpty())
            return;
        m_extGlobalMangas.clear();
        m_extGlobalList->clear();
        setLoading(true);
        if (m_activeExtType == MangaLibraryType::MangayomiJs) {
            m_mangayomi->globalSearch(m_activeExtLibId, q);
        } else {
            if (m_extSources.isEmpty()) {
                setLoading(false);
                return;
            }
            for (const auto &src : std::as_const(m_extSources))
                m_suwayomi->fetchSourceManga(src.id, QStringLiteral("SEARCH"), 1, q);
        }
    };
    connect(gsGoBtn, &QPushButton::clicked, this, doGlobal);
    connect(m_extGlobalSearchEdit, &QLineEdit::returnPressed, this, doGlobal);
    gsBar->addWidget(m_extGlobalSearchEdit, 1);
    gsBar->addWidget(gsGoBtn);
    gsLay->addLayout(gsBar);

    m_extGlobalList = new QListWidget(gsPage);
    m_extGlobalList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_extGlobalList);
    connect(m_extGlobalList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int idx = m_extGlobalList->row(it);
        if (idx >= 0 && idx < m_extGlobalMangas.size())
            selectExternalSeries(m_extGlobalMangas[idx]);
    });
    gsLay->addWidget(m_extGlobalList, 1);
    m_extLeftStack->addWidget(gsPage);

    // Sub 3: Extensions & Repos (Zero plugins bundled; user pastes index.min.json or index.json)
    auto *extPage = new QWidget(m_extLeftStack);
    auto *extLay = new QVBoxLayout(extPage);
    extLay->setContentsMargins(0, 0, 0, 0);
    extLay->setSpacing(6);

    auto *repoRow = new QHBoxLayout();
    repoRow->setSpacing(6);
    m_extRepoEdit = new QLineEdit(extPage);
    m_extRepoEdit->setPlaceholderText(QStringLiteral("Repository URL..."));
    auto *addRepoBtn = new QPushButton(QStringLiteral("Add Repo"), extPage);
    addRepoBtn->setObjectName(QStringLiteral("PrimaryButton"));
    addRepoBtn->setMinimumWidth(96);
    connect(addRepoBtn, &QPushButton::clicked, this, &MangaDeckWindow::triggerExtAddRepo);
    connect(m_extRepoEdit, &QLineEdit::returnPressed, this, &MangaDeckWindow::triggerExtAddRepo);
    repoRow->addWidget(m_extRepoEdit, 1);
    repoRow->addWidget(addRepoBtn);
    extLay->addLayout(repoRow);

    m_extRepoStatusLabel = new QLabel(QStringLiteral("No extensions loaded"), extPage);
    m_extRepoStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_extRepoStatusLabel->setWordWrap(true);
    extLay->addWidget(m_extRepoStatusLabel);

    m_extCatalogList = new QListWidget(extPage);
    duoshared::enableTouchScroll(m_extCatalogList);
    extLay->addWidget(m_extCatalogList, 1);
    m_extLeftStack->addWidget(extPage);

    leftCol->addWidget(m_extLeftStack, 1);
    split->addLayout(leftCol, 5);

    // Right column: Selected External Manga Showcase + Chapter List
    auto *rightCard = new QFrame(pane);
    rightCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rightLay = new QVBoxLayout(rightCard);
    rightLay->setContentsMargins(10, 10, 10, 10);
    rightLay->setSpacing(8);

    auto *headRow = new QHBoxLayout();
    headRow->setSpacing(10);
    m_extCoverLabel = new QLabel(rightCard);
    m_extCoverLabel->setFixedSize(kDetailCoverW, kDetailCoverH);
    m_extCoverLabel->setAlignment(Qt::AlignCenter);
    m_extCoverLabel->setStyleSheet(QStringLiteral("background-color: #101018; border: 1px solid #232332; border-radius: 10px;"));
    m_extCoverLabel->setText(QStringLiteral("Cover"));

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(4);
    m_extTitleLabel = new QLabel(QStringLiteral("Select a Manga"), rightCard);
    m_extTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_extTitleLabel->setWordWrap(true);
    m_extMetaLabel = new QLabel(QString(), rightCard);
    m_extMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_extMetaLabel->setWordWrap(true);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_extReadBtn = new QPushButton(QStringLiteral(" Read"), rightCard);
    m_extReadBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_extReadBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 16));
    m_extReadBtn->setIconSize(QSize(16, 16));
    m_extReadBtn->setEnabled(false);
    connect(m_extReadBtn, &QPushButton::clicked, this, [this]() {
        const int row = (m_selectedExtChapterRow >= 0) ? m_selectedExtChapterRow : 0;
        openExternalChapterAtRow(row, -1);
    });

    m_extSaveLibBtn = new QPushButton(QStringLiteral("+ Library"), rightCard);
    m_extSaveLibBtn->setEnabled(false);
    connect(m_extSaveLibBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasSelectedExtSeries)
            return;
        const bool nextIn = !m_selectedExtSeries.inLibrary;
        bool deleteOffline = false;
        if (!nextIn) {
            if (!confirmRemoveWithOfflineCheck(m_selectedExtSeries.displayTitle(), deleteOffline))
                return;
        }
        if (deleteOffline) {
            KavitaConfigStore::removeOfflineChaptersForSeries(m_selectedExtSeries.displayTitle());
            if (m_client)
                m_client->refreshOfflineIndex();
            for (auto &ch : m_extChapters)
                ch.isDownloadedOffline = false;
            rebuildExtChaptersList();
            refreshOfflineList();
        }
        if (m_activeExtType == MangaLibraryType::Suwayomi) {
            m_suwayomi->setMangaInLibrary(m_selectedExtSeries.suwayomiMangaId, nextIn);
        } else {
            m_selectedExtSeries.inLibrary = nextIn;
            if (nextIn)
                KavitaConfigStore::saveJsManga(m_activeExtLibId, m_selectedExtSeries);
            else
                KavitaConfigStore::removeJsManga(m_activeExtLibId, m_selectedExtSeries.externalUniqueKey());
            m_extSaveLibBtn->setText(nextIn ? QStringLiteral("✓ In Library") : QStringLiteral("+ Library"));
            refreshJsSavedLibrary();
        }
    });

    m_extDownloadBtn = new QPushButton(QStringLiteral("⬇ Offline"), rightCard);
    m_extDownloadBtn->setEnabled(false);
    connect(m_extDownloadBtn, &QPushButton::clicked, this, [this]() {
        const int row = (m_selectedExtChapterRow >= 0) ? m_selectedExtChapterRow : 0;
        if (row < 0 || row >= m_extChapters.size())
            return;
        if (m_extChapters[row].externalPageUrls.isEmpty()) {
            requestExternalChapterPages(row, QStringLiteral("download"), 0);
        } else {
            m_downloadingChapterKey = m_extChapters[row].uniqueKey();
            m_extDownloadBtn->setText(QStringLiteral("Queued..."));
            m_client->downloadChapterOffline(m_extChapters[row]);
        }
    });

    m_extDownloadAllBtn = new QPushButton(QStringLiteral("⬇ All"), rightCard);
    m_extDownloadAllBtn->setEnabled(false);
    connect(m_extDownloadAllBtn, &QPushButton::clicked, this, [this]() {
        if (!m_client || m_extChapters.isEmpty())
            return;
        int directQueued = 0;
        m_pendingExtDownloadRows.clear();
        for (int i = 0; i < m_extChapters.size(); ++i) {
            const auto &ch = m_extChapters[i];
            if (ch.isDownloadedOffline || m_client->isChapterQueuedOrActive(ch.uniqueKey()))
                continue;
            if (!ch.externalPageUrls.isEmpty()) {
                m_client->downloadChapterOffline(ch);
                ++directQueued;
            } else {
                m_pendingExtDownloadRows.append(i);
            }
        }
        if (!m_pendingExtDownloadRows.isEmpty()) {
            const int firstRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(firstRow, QStringLiteral("download_all"), 0);
        }
        if (m_extMetaLabel)
            m_extMetaLabel->setText(QStringLiteral("Queued %1 chapter(s) for offline download")
                                        .arg(directQueued + m_pendingExtDownloadRows.size() + (m_pendingExternalAction == QLatin1String("download_all") ? 1 : 0)));
    });

    m_extMigrateBtn = new QPushButton(QStringLiteral("⇄ Migrate"), rightCard);
    m_extMigrateBtn->setEnabled(false);
    connect(m_extMigrateBtn, &QPushButton::clicked, this, &MangaDeckWindow::triggerCrossSourceMigration);

    actRow->addWidget(m_extReadBtn, 2);
    actRow->addWidget(m_extSaveLibBtn, 2);
    actRow->addWidget(m_extMigrateBtn, 2);

    auto *actRow2 = new QHBoxLayout();
    actRow2->setSpacing(6);
    actRow2->addWidget(m_extDownloadBtn, 2);
    actRow2->addWidget(m_extDownloadAllBtn, 1);

    metaCol->addWidget(m_extTitleLabel);
    metaCol->addWidget(m_extMetaLabel);
    metaCol->addStretch(1);
    metaCol->addLayout(actRow);
    metaCol->addLayout(actRow2);
    headRow->addWidget(m_extCoverLabel);
    headRow->addLayout(metaCol, 1);
    rightLay->addLayout(headRow);

    auto *chHdr = new QLabel(QStringLiteral("Chapters"), rightCard);
    chHdr->setObjectName(QStringLiteral("SectionHeading"));
    rightLay->addWidget(chHdr);

    m_extChaptersList = new QListWidget(rightCard);
    duoshared::enableTouchScroll(m_extChaptersList);
    connect(m_extChaptersList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_extChapters.size())
            m_selectedExtChapterRow = row;
    });
    connect(m_extChaptersList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int row = m_extChaptersList->row(it);
        if (row >= 0 && row < m_extChapters.size()) {
            m_selectedExtChapterRow = row;
            openExternalChapterAtRow(row, -1);
        }
    });
    rightLay->addWidget(m_extChaptersList, 1);

    split->addWidget(rightCard, 6);
    switchExtSubTab(0);
    return pane;
}

QWidget *MangaDeckWindow::createLibraryManagerWidget() {
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("PageContainer"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *split = new QHBoxLayout(page);
    split->setContentsMargins(2, 2, 2, 2);
    split->setSpacing(10);

    // Left: Configured Libraries
    auto *leftCard = new QFrame(page);
    leftCard->setObjectName(QStringLiteral("CardFrame"));
    auto *leftLay = new QVBoxLayout(leftCard);
    leftLay->setContentsMargins(10, 10, 10, 10);
    leftLay->setSpacing(8);
    auto *listHdr = new QLabel(QStringLiteral("Libraries"), leftCard);
    listHdr->setObjectName(QStringLiteral("SectionHeading"));
    m_libMgrList = new QListWidget(leftCard);
    duoshared::enableTouchScroll(m_libMgrList);
    connect(m_libMgrList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int row = m_libMgrList->row(it);
        if (row >= 0 && row < m_cfg.libraries.size())
            populateLibraryEditForm(m_cfg.libraries[row].id);
    });
    leftLay->addWidget(listHdr);
    leftLay->addWidget(m_libMgrList, 1);
    split->addWidget(leftCard, 5);

    // Right: Edit / Add Library Form
    auto *rightCard = new QFrame(page);
    rightCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rightLay = new QVBoxLayout(rightCard);
    rightLay->setContentsMargins(12, 10, 12, 10);
    rightLay->setSpacing(8);
    auto *formHdrRow = new QHBoxLayout();
    auto *addHdr = new QLabel(QStringLiteral("Library Profile"), rightCard);
    addHdr->setObjectName(QStringLiteral("SectionHeading"));
    m_libNewBtn = new QPushButton(QStringLiteral("+ New"), rightCard);
    m_libNewBtn->setMinimumHeight(32);
    connect(m_libNewBtn, &QPushButton::clicked, this, [this]() {
        m_editingLibId.clear();
        if (m_newLibNameEdit) m_newLibNameEdit->clear();
        if (m_newLibUrlEdit) m_newLibUrlEdit->clear();
        if (m_newLibUserEdit) m_newLibUserEdit->clear();
        if (m_newLibPassEdit) m_newLibPassEdit->clear();
        if (m_libSaveBtn) m_libSaveBtn->setText(QStringLiteral("Create && Open Library"));
        if (m_libMgrStatusLabel) m_libMgrStatusLabel->setText(QStringLiteral("New library"));
    });
    formHdrRow->addWidget(addHdr, 1);
    formHdrRow->addWidget(m_libNewBtn);
    rightLay->addLayout(formHdrRow);

    m_newLibNameEdit = new QLineEdit(rightCard);
    m_newLibNameEdit->setPlaceholderText(QStringLiteral("Library Name"));
    rightLay->addWidget(m_newLibNameEdit);

    m_newLibTypeCombo = new QComboBox(rightCard);
    m_newLibTypeCombo->addItem(QStringLiteral("Suwayomi Server"), QStringLiteral("suwayomi"));
    m_newLibTypeCombo->addItem(QStringLiteral("Local Extensions"), QStringLiteral("mangayomi_js"));
    m_newLibTypeCombo->addItem(QStringLiteral("Kavita Server"), QStringLiteral("kavita"));
    duoshared::enableTouchCombo(m_newLibTypeCombo);
    rightLay->addWidget(m_newLibTypeCombo);

    m_newLibUrlEdit = new QLineEdit(rightCard);
    m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Server or Repo URL"));
    rightLay->addWidget(m_newLibUrlEdit);

    m_newLibUserEdit = new QLineEdit(rightCard);
    m_newLibUserEdit->setPlaceholderText(QStringLiteral("Username"));
    rightLay->addWidget(m_newLibUserEdit);

    m_newLibPassEdit = new QLineEdit(rightCard);
    m_newLibPassEdit->setPlaceholderText(QStringLiteral("Password"));
    m_newLibPassEdit->setEchoMode(QLineEdit::Password);
    rightLay->addWidget(m_newLibPassEdit);

    connect(m_newLibTypeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const auto t = parseMangaLibraryType(m_newLibTypeCombo->currentData().toString());
        if (t == MangaLibraryType::MangayomiJs) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Repository URL (optional)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
        } else if (t == MangaLibraryType::Suwayomi) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://server:4567"));
            m_newLibUserEdit->show();
            m_newLibPassEdit->show();
        } else {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://server:5000"));
            m_newLibUserEdit->show();
            m_newLibPassEdit->show();
        }
    });

    m_libSaveBtn = new QPushButton(QStringLiteral("Create && Open Library"), rightCard);
    m_libSaveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_libSaveBtn->setMinimumHeight(46);
    connect(m_libSaveBtn, &QPushButton::clicked, this, &MangaDeckWindow::createNewLibraryProfile);
    rightLay->addWidget(m_libSaveBtn);

    m_libMgrStatusLabel = new QLabel(QString(), rightCard);
    m_libMgrStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_libMgrStatusLabel->setWordWrap(true);
    rightLay->addWidget(m_libMgrStatusLabel);
    rightLay->addStretch(1);

    split->addWidget(rightCard, 6);
    scroll->setWidget(page);
    return scroll;
}

QWidget *MangaDeckWindow::createReaderPane() {
    auto *pane = new QWidget(this);
    pane->setObjectName(QStringLiteral("PageContainer"));
    pane->setStyleSheet(QStringLiteral(
        "QPushButton { min-height: 24px; padding: 3px 8px; font-size: 13px; border-radius: 8px; }"
        "QPushButton#PrimaryButton { min-height: 28px; padding: 4px 10px; font-size: 14px; }"
        "QSlider { min-height: 28px; max-height: 30px; background: transparent; }"
        "QSlider::handle:horizontal { width: 24px; height: 24px; margin: -6px 0; border-radius: 12px; }"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(5);

    // Compact Chapter Header Card (no redundant Close or duplicate DeviceStatus!)
    auto *infoCard = new QFrame(pane);
    infoCard->setObjectName(QStringLiteral("CardFrame"));
    auto *iLay = new QVBoxLayout(infoCard);
    iLay->setContentsMargins(10, 5, 10, 5);
    iLay->setSpacing(2);

    auto *titleRow = new QHBoxLayout();
    titleRow->setSpacing(6);
    m_readerTitleLabel = new QLabel(QStringLiteral("No chapter open"), infoCard);
    m_readerTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_readerTitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_dimBtn = new QPushButton(QStringLiteral("🌙 Trackpad"), infoCard);
    m_dimBtn->setMinimumHeight(28);
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stageWin)
            return;
        setDeckSleep(true);
    });

    m_closeChapterBtn = new QPushButton(QStringLiteral("✕ Close"), infoCard);
    m_closeChapterBtn->setMinimumHeight(28);
    connect(m_closeChapterBtn, &QPushButton::clicked, this, [this]() {
        setDeckSleep(false);
        if (m_stageWin)
            m_stageWin->closeChapter();
        switchModeTab(0);
    });

    titleRow->addWidget(m_readerTitleLabel, 1);
    titleRow->addWidget(m_dimBtn);
    titleRow->addWidget(m_closeChapterBtn);

    m_readerSubtitleLabel = new QLabel(QString(), infoCard);
    m_readerSubtitleLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_readerSubtitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    iLay->addLayout(titleRow);
    iLay->addWidget(m_readerSubtitleLabel);
    lay->addWidget(infoCard);

    // Focused 3-Tab Live Reading Switcher (Display | Scroll | Live Loupe) — strictly inside 800x520 DP-1!
    auto *subTabRow = new QHBoxLayout();
    subTabRow->setSpacing(6);
    m_readerSubDisplayBtn = new QPushButton(QStringLiteral("🎨 Display"), pane);
    m_readerSubScrollBtn = new QPushButton(QStringLiteral("↕ Scroll"), pane);
    m_readerSubLoupeBtn = new QPushButton(QStringLiteral("🔍 Loupe"), pane);
    for (QPushButton *b : {m_readerSubDisplayBtn, m_readerSubScrollBtn, m_readerSubLoupeBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(30);
        subTabRow->addWidget(b, 1);
    }
    m_readerSubDisplayBtn->setChecked(true);
    lay->addLayout(subTabRow);

    m_readerSubStack = new QStackedWidget(pane);
    lay->addWidget(m_readerSubStack, 1);

    auto switchReaderSub = [this](int idx) {
        if (!m_readerSubStack)
            return;
        m_readerSubStack->setCurrentIndex(idx);
        m_readerSubDisplayBtn->setChecked(idx == 0);
        m_readerSubScrollBtn->setChecked(idx == 1);
        m_readerSubLoupeBtn->setChecked(idx == 2);
        if (idx == 2)
            syncLoupeWidget();
    };
    connect(m_readerSubDisplayBtn, &QPushButton::clicked, this, [switchReaderSub]() { switchReaderSub(0); });
    connect(m_readerSubScrollBtn, &QPushButton::clicked, this, [switchReaderSub]() { switchReaderSub(1); });
    connect(m_readerSubLoupeBtn, &QPushButton::clicked, this, [switchReaderSub]() { switchReaderSub(2); });

    // --- Sub 0: Display & Layout (Top-Screen Brightness, Layout, Order & Zoom, IPS LCD Canvas BG) ---
    {
        auto *card = new QFrame(m_readerSubStack);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *g = new QGridLayout(card);
        g->setContentsMargins(10, 6, 10, 6);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(6);

        // Row 0: Top Screen (DSI-1) Brightness Slider
        const int initBright = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
        m_topBrightnessSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_topBrightnessSlider->setRange(5, 100);
        m_topBrightnessSlider->setValue(initBright);
        m_topBrightnessSlider->setFixedHeight(30);
        m_topBrightnessLabel = new QLabel(QStringLiteral("%1%").arg(initBright), card);
        m_topBrightnessLabel->setMinimumWidth(48);
        m_topBrightnessLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_topBrightnessSlider, &QSlider::valueChanged, this, [this](int pct) {
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(pct));
            duoshared::DuoStageGestureFilter::writeTopScreenBrightnessPercent(pct);
            if (m_stageWin)
                m_stageWin->showBrightnessFeedback(pct);
        });
        g->addWidget(new QLabel(QStringLiteral("☀ Top Screen"), card), 0, 0);
        g->addWidget(m_topBrightnessSlider, 0, 1);
        g->addWidget(m_topBrightnessLabel, 0, 2);

        // Row 1: Layout Mode (Continuous | Fit Width | Fit Height | Panel Flow)
        auto *modeRow = new QHBoxLayout();
        modeRow->setSpacing(5);
        m_viewContBtn = new QPushButton(QStringLiteral("Continuous"), card);
        m_viewWidthBtn = new QPushButton(QStringLiteral("Fit Width"), card);
        m_viewHeightBtn = new QPushButton(QStringLiteral("Fit Height"), card);
        m_viewPanelBtn = new QPushButton(QStringLiteral("Panel Flow"), card);
        for (QPushButton *b : {m_viewContBtn, m_viewWidthBtn, m_viewHeightBtn, m_viewPanelBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(30);
            modeRow->addWidget(b, 1);
        }
        auto setMode = [this](MangaViewMode vm) {
            m_cfg.viewMode = mangaViewModeKey(vm);
            if (m_stageWin)
                m_stageWin->setViewMode(vm);
            saveConfig();
            syncReaderControlState();
            syncLoupeWidget();
        };
        connect(m_viewContBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::ContinuousScroll); });
        connect(m_viewWidthBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::FitWidth); });
        connect(m_viewHeightBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::FitHeight); });
        connect(m_viewPanelBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::PanelFlow); });
        g->addWidget(new QLabel(QStringLiteral("Layout"), card), 1, 0);
        g->addLayout(modeRow, 1, 1, 1, 2);

        // Row 2: Reading Order + Instant 60fps GPU Zoom
        auto *dirRow = new QHBoxLayout();
        dirRow->setSpacing(5);
        m_dirRtlBtn = new QPushButton(QStringLiteral("RTL (Manga)"), card);
        m_dirLtrBtn = new QPushButton(QStringLiteral("LTR (Comic)"), card);
        m_dirRtlBtn->setCheckable(true);
        m_dirLtrBtn->setCheckable(true);
        m_dirRtlBtn->setMinimumHeight(30);
        m_dirLtrBtn->setMinimumHeight(30);
        auto setDir = [this](ReadingDirection rd) {
            m_cfg.readingDirection = readingDirectionKey(rd);
            if (m_stageWin)
                m_stageWin->setReadingDirection(rd);
            saveConfig();
            syncReaderControlState();
        };
        connect(m_dirRtlBtn, &QPushButton::clicked, this, [setDir]() { setDir(ReadingDirection::Rtl); });
        connect(m_dirLtrBtn, &QPushButton::clicked, this, [setDir]() { setDir(ReadingDirection::Ltr); });

        auto *zoomOutBtn = new QPushButton(QStringLiteral("Zoom -"), card);
        zoomOutBtn->setMinimumHeight(30);
        m_zoomLabel = new QLabel(QStringLiteral("100%"), card);
        m_zoomLabel->setMinimumWidth(48);
        m_zoomLabel->setAlignment(Qt::AlignCenter);
        auto *zoomInBtn = new QPushButton(QStringLiteral("Zoom +"), card);
        zoomInBtn->setMinimumHeight(30);
        auto bumpZoom = [this](int delta) {
            m_cfg.zoomPercent = std::clamp(m_cfg.zoomPercent + delta, 100, 175);
            if (m_stageWin)
                m_stageWin->setZoomPercent(m_cfg.zoomPercent);
            saveConfig();
            syncReaderControlState();
        };
        connect(zoomOutBtn, &QPushButton::clicked, this, [bumpZoom]() { bumpZoom(-25); });
        connect(zoomInBtn, &QPushButton::clicked, this, [bumpZoom]() { bumpZoom(25); });

        dirRow->addWidget(m_dirRtlBtn, 2);
        dirRow->addWidget(m_dirLtrBtn, 2);
        dirRow->addWidget(zoomOutBtn, 1);
        dirRow->addWidget(m_zoomLabel);
        dirRow->addWidget(zoomInBtn, 1);
        g->addWidget(new QLabel(QStringLiteral("Order & Zoom"), card), 2, 0);
        g->addLayout(dirRow, 2, 1, 1, 2);

        // Row 3: IPS LCD Canvas Background (Soft Dark | Pure Black | Paper)
        auto *bgRow = new QHBoxLayout();
        bgRow->setSpacing(6);
        m_canvasSoftDarkBtn = new QPushButton(QStringLiteral("Soft Dark"), card);
        m_canvasBlackBtn = new QPushButton(QStringLiteral("Pure Black"), card);
        m_canvasPaperBtn = new QPushButton(QStringLiteral("Paper"), card);
        for (QPushButton *b : {m_canvasSoftDarkBtn, m_canvasBlackBtn, m_canvasPaperBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(30);
            bgRow->addWidget(b, 1);
        }
        auto setCanvasBg = [this](const QString &key) {
            m_cfg.canvasTheme = key;
            if (m_stageWin)
                m_stageWin->setCanvasTheme(key);
            saveConfig();
            syncReaderControlState();
        };
        connect(m_canvasSoftDarkBtn, &QPushButton::clicked, this, [setCanvasBg]() { setCanvasBg(QStringLiteral("softdark")); });
        connect(m_canvasBlackBtn, &QPushButton::clicked, this, [setCanvasBg]() { setCanvasBg(QStringLiteral("black")); });
        connect(m_canvasPaperBtn, &QPushButton::clicked, this, [setCanvasBg]() { setCanvasBg(QStringLiteral("paper")); });
        g->addWidget(new QLabel(QStringLiteral("Canvas BG"), card), 3, 0);
        g->addLayout(bgRow, 3, 1, 1, 2);

        // Row 4: Zero-Cost GPU Visual Enhancers (Auto-Crop | Anti-Moiré | Night Warmth | Crisp Ink | Spread Split)
        auto *enhRow = new QHBoxLayout();
        enhRow->setSpacing(4);
        m_autoCropBtn = new QPushButton(QStringLiteral("✂ Crop"), card);
        m_antiMoireBtn = new QPushButton(QStringLiteral("✨ Moiré"), card);
        m_warmthBtn = new QPushButton(QStringLiteral("🌅 Warmth: Off"), card);
        m_crispInkBtn = new QPushButton(QStringLiteral("◐ Ink"), card);
        m_spreadSplitBtn = new QPushButton(QStringLiteral("📖 Spread"), card);
        m_autoCropBtn->setCheckable(true);
        m_antiMoireBtn->setCheckable(true);
        m_crispInkBtn->setCheckable(true);
        m_spreadSplitBtn->setCheckable(true);
        for (QPushButton *b : {m_autoCropBtn, m_antiMoireBtn, m_warmthBtn, m_crispInkBtn, m_spreadSplitBtn}) {
            b->setMinimumHeight(28);
            enhRow->addWidget(b, 1);
        }
        connect(m_autoCropBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.autoCropMargins = on;
            if (m_stageWin)
                m_stageWin->setAutoCropMargins(on);
            saveConfig();
            syncReaderControlState();
        });
        connect(m_antiMoireBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.antiMoireFilter = on;
            if (m_stageWin)
                m_stageWin->setAntiMoireFilter(on);
            saveConfig();
            syncReaderControlState();
        });
        connect(m_warmthBtn, &QPushButton::clicked, this, [this]() {
            const MangaWarmthPreset cur = parseMangaWarmthPreset(m_cfg.warmthPreset);
            const MangaWarmthPreset next = (cur == MangaWarmthPreset::Neutral6500K)
                                               ? MangaWarmthPreset::Warm4500K
                                               : ((cur == MangaWarmthPreset::Warm4500K)
                                                      ? MangaWarmthPreset::Amber3200K
                                                      : MangaWarmthPreset::Neutral6500K);
            m_cfg.warmthPreset = mangaWarmthPresetKey(next);
            if (m_stageWin)
                m_stageWin->setWarmthPreset(next);
            saveConfig();
            syncReaderControlState();
        });
        connect(m_crispInkBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.crispInkBoost = on;
            if (m_stageWin)
                m_stageWin->setCrispInkBoost(on);
            saveConfig();
            syncReaderControlState();
        });
        connect(m_spreadSplitBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.smartSpreadSplit = on;
            if (m_stageWin)
                m_stageWin->setSmartSpreadSplit(on);
            saveConfig();
            syncReaderControlState();
        });
        g->addWidget(new QLabel(QStringLiteral("Enhancers"), card), 4, 0);
        g->addLayout(enhRow, 4, 1, 1, 2);

        m_readerSubStack->addWidget(card);
    }

    // --- Sub 1: 60fps Smooth Scroll & Teleprompter Auto-Read (Webtoon / Manhwa hands-free!) ---
    {
        auto *card = new QFrame(m_readerSubStack);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *g = new QGridLayout(card);
        g->setContentsMargins(10, 6, 10, 6);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(6);

        m_autoScrollToggleBtn = new QPushButton(QStringLiteral("▶  Start Auto-Scroll"), card);
        m_autoScrollToggleBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_autoScrollToggleBtn->setCheckable(true);
        m_autoScrollToggleBtn->setMinimumHeight(34);
        connect(m_autoScrollToggleBtn, &QPushButton::clicked, this, [this](bool on) {
            if (m_stageWin && m_stageWin->hasActiveChapter()) {
                m_stageWin->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
                m_stageWin->setAutoScrollEnabled(on);
            } else {
                m_autoScrollToggleBtn->setChecked(false);
            }
        });

        m_autoScrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_autoScrollSpeedSlider->setRange(1, 10);
        m_autoScrollSpeedSlider->setValue(std::clamp(m_cfg.autoScrollSpeed, 1, 10));
        m_autoScrollSpeedSlider->setFixedHeight(30);
        m_autoScrollSpeedLabel = new QLabel(QStringLiteral("%1 / 10").arg(m_cfg.autoScrollSpeed), card);
        m_autoScrollSpeedLabel->setMinimumWidth(58);
        m_autoScrollSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_autoScrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            m_cfg.autoScrollSpeed = std::clamp(val, 1, 10);
            if (m_stageWin) m_stageWin->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
            saveConfig();
            syncReaderControlState();
        });

        m_readerSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerSpeedSlider->setRange(1, 10);
        m_readerSpeedSlider->setValue(std::clamp(m_cfg.scrollSpeed, 1, 10));
        m_readerSpeedSlider->setFixedHeight(30);
        m_readerSpeedLabel = new QLabel(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed), card);
        m_readerSpeedLabel->setMinimumWidth(58);
        m_readerSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_readerSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            m_cfg.scrollSpeed = std::clamp(val, 1, 10);
            if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            saveConfig();
            syncReaderControlState();
        });

        m_readerAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerAccelSlider->setRange(0, 100);
        m_readerAccelSlider->setValue(std::clamp(m_cfg.stickAcceleration, 0, 100));
        m_readerAccelSlider->setFixedHeight(30);
        m_readerAccelLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.stickAcceleration), card);
        m_readerAccelLabel->setMinimumWidth(58);
        m_readerAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_readerAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            m_cfg.stickAcceleration = std::clamp(val, 0, 100);
            if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            saveConfig();
            syncReaderControlState();
        });

        g->addWidget(m_autoScrollToggleBtn, 0, 0, 1, 3);
        g->addWidget(new QLabel(QStringLiteral("Auto-Scroll Speed"), card), 1, 0);
        g->addWidget(m_autoScrollSpeedSlider, 1, 1);
        g->addWidget(m_autoScrollSpeedLabel, 1, 2);
        g->addWidget(new QLabel(QStringLiteral("D-Pad Scroll Speed"), card), 2, 0);
        g->addWidget(m_readerSpeedSlider, 2, 1);
        g->addWidget(m_readerSpeedLabel, 2, 2);
        g->addWidget(new QLabel(QStringLiteral("Smooth Ramp"), card), 3, 0);
        g->addWidget(m_readerAccelSlider, 3, 1);
        g->addWidget(m_readerAccelLabel, 3, 2);

        m_readerSubStack->addWidget(card);
    }

    // --- Sub 2: Live DP-1 Page Minimap + 2.5x Speech-Bubble Loupe ---
    {
        auto *card = new QFrame(m_readerSubStack);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *lLay = new QVBoxLayout(card);
        lLay->setContentsMargins(6, 4, 6, 4);
        lLay->setSpacing(4);

        m_loupeWidget = new MangaLoupeWidget(card);
        connect(m_loupeWidget, &MangaLoupeWidget::focusAreaRequested, this,
                [this](const QPointF &normPt, int panelIdx) {
                    if (m_stageWin && m_stageWin->hasActiveChapter())
                        m_stageWin->focusNormalizedPoint(normPt, panelIdx);
                });
        lLay->addWidget(m_loupeWidget, 1);

        m_readerSubStack->addWidget(card);
    }

    // Ultra-Slim Page Progress Scrubber anchored at the very bottom edge (24px)
    auto *slimRow = new QHBoxLayout();
    slimRow->setContentsMargins(6, 0, 6, 0);
    slimRow->setSpacing(6);
    m_pagePrevBtn = new QPushButton(QStringLiteral("◀"), pane);
    m_pagePrevBtn->setFixedSize(36, 24);
    connect(m_pagePrevBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->stepHorizontal(-1);
    });
    m_pageNextBtn = new QPushButton(QStringLiteral("▶"), pane);
    m_pageNextBtn->setFixedSize(36, 24);
    connect(m_pageNextBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->stepHorizontal(+1);
    });

    m_pageSlider = new duoshared::TouchSlider(Qt::Horizontal, pane);
    m_pageSlider->setRange(0, 0);
    m_pageSlider->setFixedHeight(18);
    m_pageSlider->setStyleSheet(QStringLiteral(
        "QSlider { min-height: 18px; max-height: 18px; background: transparent; }"
        "QSlider::groove:horizontal { height: 4px; border-radius: 2px; background: rgba(148,163,184,0.28); }"
        "QSlider::sub-page:horizontal { height: 4px; border-radius: 2px; background: #A855F7; }"
        "QSlider::handle:horizontal { width: 12px; height: 12px; margin: -4px 0; border-radius: 6px; background: #C084FC; border: 1px solid #4C1D95; }"));
    connect(m_pageSlider, &QSlider::sliderPressed, this, [this]() {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->showPageScrub(m_pageSlider->value(), m_stageWin->totalPages(), m_readerTitleLabel->text());
    });
    connect(m_pageSlider, &QSlider::sliderMoved, this, [this](int val) {
        if (m_pageScrubLabel && m_stageWin)
            m_pageScrubLabel->setText(QStringLiteral("P. %1/%2").arg(val + 1).arg(std::max(1, m_stageWin->totalPages())));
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
    m_pageScrubLabel = new QLabel(QStringLiteral("P. 0/0"), pane);
    m_pageScrubLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_pageScrubLabel->setMinimumWidth(68);
    m_pageScrubLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    slimRow->addWidget(m_pagePrevBtn);
    slimRow->addWidget(m_pageSlider, 1);
    slimRow->addWidget(m_pageNextBtn);
    slimRow->addWidget(m_pageScrubLabel);
    lay->addLayout(slimRow);

    return pane;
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
    m_settingsThemeCombo->addItem(QStringLiteral("AMOLED Black"), QStringLiteral("amoled"));
    m_settingsThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    duoshared::enableTouchCombo(m_settingsThemeCombo);
    connect(m_settingsThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        setThemeMode(duoshared::parseThemeMode(m_settingsThemeCombo->currentData().toString()), true);
    });

    m_settingsViewCombo = new QComboBox(inner);
    m_settingsViewCombo->addItem(QStringLiteral("Continuous Scroll"), QStringLiteral("continuous"));
    m_settingsViewCombo->addItem(QStringLiteral("Fit Width"), QStringLiteral("fit_width"));
    m_settingsViewCombo->addItem(QStringLiteral("Fit Height"), QStringLiteral("fit_height"));
    m_settingsViewCombo->addItem(QStringLiteral("Panel Flow"), QStringLiteral("panel_flow"));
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

    m_settingsStickCombo = new QComboBox(inner);
    m_settingsStickCombo->addItem(QStringLiteral("Right Stick"), QStringLiteral("right"));
    m_settingsStickCombo->addItem(QStringLiteral("Left Stick"), QStringLiteral("left"));
    m_settingsStickCombo->addItem(QStringLiteral("Both Sticks"), QStringLiteral("both"));
    m_settingsStickCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    duoshared::enableTouchCombo(m_settingsStickCombo);
    connect(m_settingsStickCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.scrollStick = m_settingsStickCombo->currentData().toString();
        saveConfig();
        syncReaderControlState();
    });

    m_settingsDpadCombo = new QComboBox(inner);
    m_settingsDpadCombo->addItem(QStringLiteral("Smooth Scroll"), QStringLiteral("smooth"));
    m_settingsDpadCombo->addItem(QStringLiteral("Page Step"), QStringLiteral("page"));
    m_settingsDpadCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    duoshared::enableTouchCombo(m_settingsDpadCombo);
    connect(m_settingsDpadCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.dpadScrollMode = m_settingsDpadCombo->currentData().toString();
        saveConfig();
        syncReaderControlState();
    });

    m_settingsPageDpadCombo = new QComboBox(inner);
    m_settingsPageDpadCombo->addItem(QStringLiteral("L/R Page Only"), QStringLiteral("lr_only"));
    m_settingsPageDpadCombo->addItem(QStringLiteral("L/R Page + U/D Pan"), QStringLiteral("lr_ud_pan"));
    m_settingsPageDpadCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    duoshared::enableTouchCombo(m_settingsPageDpadCombo);
    connect(m_settingsPageDpadCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.pageDpadMode = m_settingsPageDpadCombo->currentData().toString();
        saveConfig();
        syncReaderControlState();
    });

    m_settingsDlModeCombo = new QComboBox(inner);
    m_settingsDlModeCombo->addItem(QStringLiteral("Safe (1×)"), QStringLiteral("safe"));
    m_settingsDlModeCombo->addItem(QStringLiteral("Smart (2×)"), QStringLiteral("smart"));
    m_settingsDlModeCombo->addItem(QStringLiteral("Fast (3×)"), QStringLiteral("fast"));
    duoshared::enableTouchCombo(m_settingsDlModeCombo);
    connect(m_settingsDlModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.downloadConcurrency = m_settingsDlModeCombo->currentData().toString();
        if (m_client)
            m_client->setDownloadConcurrency(parseDownloadConcurrencyMode(m_cfg.downloadConcurrency));
        saveConfig();
        syncReaderControlState();
    });

    auto *speedWrap = new QWidget(inner);
    auto *speedWrapLay = new QHBoxLayout(speedWrap);
    speedWrapLay->setContentsMargins(0, 0, 0, 0);
    speedWrapLay->setSpacing(8);
    m_settingsSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, speedWrap);
    m_settingsSpeedSlider->setRange(1, 10);
    m_settingsSpeedSlider->setValue(std::clamp(m_cfg.scrollSpeed, 1, 10));
    m_settingsSpeedLabel = new QLabel(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed), speedWrap);
    m_settingsSpeedLabel->setMinimumWidth(58);
    m_settingsSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_settingsSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_syncingUi) return;
        m_cfg.scrollSpeed = std::clamp(val, 1, 10);
        if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        saveConfig();
        syncReaderControlState();
    });
    speedWrapLay->addWidget(m_settingsSpeedSlider, 1);
    speedWrapLay->addWidget(m_settingsSpeedLabel);

    auto *accelWrap = new QWidget(inner);
    auto *accelWrapLay = new QHBoxLayout(accelWrap);
    accelWrapLay->setContentsMargins(0, 0, 0, 0);
    accelWrapLay->setSpacing(8);
    m_settingsAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, accelWrap);
    m_settingsAccelSlider->setRange(0, 100);
    m_settingsAccelSlider->setValue(std::clamp(m_cfg.stickAcceleration, 0, 100));
    m_settingsAccelLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.stickAcceleration), accelWrap);
    m_settingsAccelLabel->setMinimumWidth(58);
    m_settingsAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_settingsAccelSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_syncingUi) return;
        m_cfg.stickAcceleration = std::clamp(val, 0, 100);
        if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        saveConfig();
        syncReaderControlState();
    });
    accelWrapLay->addWidget(m_settingsAccelSlider, 1);
    accelWrapLay->addWidget(m_settingsAccelLabel);

    auto addRow = [&](const QString &lbl, QWidget *w) {
        auto *r = new QHBoxLayout();
        auto *l = new QLabel(lbl, inner);
        l->setMinimumWidth(185);
        r->addWidget(l);
        r->addWidget(w, 1);
        lay->addLayout(r);
    };
    addRow(QStringLiteral("Theme"), m_settingsThemeCombo);
    addRow(QStringLiteral("Default Layout"), m_settingsViewCombo);
    addRow(QStringLiteral("Reading Order"), m_settingsDirCombo);
    addRow(QStringLiteral("Analog Stick Scroll"), m_settingsStickCombo);
    addRow(QStringLiteral("Scroll Mode D-Pad"), m_settingsDpadCombo);
    addRow(QStringLiteral("Page Mode D-Pad"), m_settingsPageDpadCombo);
    addRow(QStringLiteral("Download Speed"), m_settingsDlModeCombo);
    addRow(QStringLiteral("Scroll Speed"), speedWrap);
    addRow(QStringLiteral("Stick Acceleration"), accelWrap);

    m_continuousChaptersChk = new QCheckBox(QStringLiteral("Auto-advance chapters"), inner);
    m_continuousChaptersChk->setChecked(m_cfg.continuousChapters);
    connect(m_continuousChaptersChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.continuousChapters = on;
        if (m_stageWin)
            m_stageWin->setContinuousChapters(on);
        saveConfig();
    });
    lay->addWidget(m_continuousChaptersChk);

    m_autoSleepChk = new QCheckBox(QStringLiteral("Auto-dim bottom screen"), inner);
    m_autoSleepChk->setChecked(m_cfg.autoSleepBottomDeck);
    connect(m_autoSleepChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.autoSleepBottomDeck = on;
        if (!on)
            setDeckSleep(false);
        saveConfig();
    });
    lay->addWidget(m_autoSleepChk);

    m_grayscaleChk = new QCheckBox(QStringLiteral("Grayscale memory saver"), inner);
    m_grayscaleChk->setChecked(m_cfg.grayscaleFastPath);
    connect(m_grayscaleChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.grayscaleFastPath = on;
        if (m_stageWin)
            m_stageWin->setGrayscaleFastPath(on);
        saveConfig();
    });
    lay->addWidget(m_grayscaleChk);

    m_antiMoireChk = new QCheckBox(QStringLiteral("Anti-Moiré filter"), inner);
    m_antiMoireChk->setChecked(m_cfg.antiMoireFilter);
    connect(m_antiMoireChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.antiMoireFilter = on;
        if (m_stageWin)
            m_stageWin->setAntiMoireFilter(on);
        saveConfig();
        syncReaderControlState();
    });
    lay->addWidget(m_antiMoireChk);

    m_mirrorTopChk = new QCheckBox(QStringLiteral("Mirror typing to top screen"), inner);
    m_mirrorTopChk->setChecked(m_cfg.mirrorTopOnKeyboard);
    connect(m_mirrorTopChk, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorTopOnKeyboard = on;
        saveConfig();
        syncOskMirror();
    });
    lay->addWidget(m_mirrorTopChk);

    auto *saveRow = new QHBoxLayout();
    auto *saveSettingsBtn = new QPushButton(QStringLiteral("Save Settings"), inner);
    saveSettingsBtn->setObjectName(QStringLiteral("PrimaryButton"));
    saveSettingsBtn->setMinimumHeight(42);
    m_settingsSavedLabel = new QLabel(inner);
    m_settingsSavedLabel->setObjectName(QStringLiteral("AccentText"));
    connect(saveSettingsBtn, &QPushButton::clicked, this, [this]() {
        saveConfig();
        if (m_settingsSavedLabel)
            m_settingsSavedLabel->setText(QStringLiteral("Saved"));
    });
    auto *manageLibsBtn = new QPushButton(QStringLiteral("Manage Libraries"), inner);
    manageLibsBtn->setMinimumHeight(42);
    connect(manageLibsBtn, &QPushButton::clicked, this, [this]() {
        openLibraryManager(MangaLibraryType::Kavita);
    });
    saveRow->addWidget(saveSettingsBtn, 1);
    saveRow->addWidget(manageLibsBtn, 1);
    lay->addLayout(saveRow);
    lay->addWidget(m_settingsSavedLabel);

    const auto detectedScreens = duoshared::DuoScreenRouter::detectScreens();
    m_screenSummary = detectedScreens.summary;
    m_settingsScreenLabel = new QLabel(
        detectedScreens.dualScreen ? QStringLiteral("Display: Dual Screen") : QStringLiteral("Display: Single Screen"),
        inner);
    m_settingsScreenLabel->setObjectName(QStringLiteral("AccentText"));
    m_settingsScreenLabel->setWordWrap(true);
    lay->addWidget(m_settingsScreenLabel);

    m_settingsAcctLabel = new QLabel(QStringLiteral("Not signed in"), inner);
    m_settingsAcctLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_settingsAcctLabel);

    auto *btns = new QHBoxLayout();
    auto *clearBtn = new QPushButton(QStringLiteral("Clear Cache"), inner);
    connect(clearBtn, &QPushButton::clicked, this, [this]() {
        m_client->clearCaches();
        fetchOnlineHome();
    });
    auto *logoutBtn = new QPushButton(QStringLiteral("Sign Out"), inner);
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
        m_seriesMetaLabel->clear();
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

    m_aboutBtn = new QPushButton(QStringLiteral("About DuoManga"), inner);
    m_aboutBtn->setMinimumHeight(46);
    connect(m_aboutBtn, &QPushButton::clicked, this, &MangaDeckWindow::showAboutDialog);
    lay->addWidget(m_aboutBtn);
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
    if (m_viewPanelBtn) m_viewPanelBtn->setChecked(vm == MangaViewMode::PanelFlow);
    m_dirRtlBtn->setChecked(rd == ReadingDirection::Rtl);
    m_dirLtrBtn->setChecked(rd == ReadingDirection::Ltr);
    m_zoomLabel->setText(QStringLiteral("%1%").arg(m_cfg.zoomPercent));

    const QString ct = m_cfg.canvasTheme.trimmed().toLower();
    if (m_canvasSoftDarkBtn) m_canvasSoftDarkBtn->setChecked(ct != QLatin1String("black") && ct != QLatin1String("paper"));
    if (m_canvasBlackBtn) m_canvasBlackBtn->setChecked(ct == QLatin1String("black"));
    if (m_canvasPaperBtn) m_canvasPaperBtn->setChecked(ct == QLatin1String("paper"));

    if (m_autoCropBtn) m_autoCropBtn->setChecked(m_cfg.autoCropMargins);
    if (m_antiMoireBtn) m_antiMoireBtn->setChecked(m_cfg.antiMoireFilter);
    if (m_warmthBtn) {
        const auto wp = parseMangaWarmthPreset(m_cfg.warmthPreset);
        m_warmthBtn->setText(QStringLiteral("🌅 Warmth: %1").arg(mangaWarmthPresetLabel(wp)));
    }
    if (m_crispInkBtn) m_crispInkBtn->setChecked(m_cfg.crispInkBoost);
    if (m_spreadSplitBtn) m_spreadSplitBtn->setChecked(m_cfg.smartSpreadSplit);

    const auto dlMode = parseDownloadConcurrencyMode(m_cfg.downloadConcurrency);
    if (m_dlModeSafeBtn) m_dlModeSafeBtn->setChecked(dlMode == DownloadConcurrencyMode::Safe1x);
    if (m_dlModeSmartBtn) m_dlModeSmartBtn->setChecked(dlMode == DownloadConcurrencyMode::Smart2x);
    if (m_dlModeFastBtn) m_dlModeFastBtn->setChecked(dlMode == DownloadConcurrencyMode::Fast3x);
    if (m_client)
        m_client->setDownloadConcurrency(dlMode);

    const int spd = std::clamp(m_cfg.scrollSpeed, 1, 10);
    const int autoSpd = std::clamp(m_cfg.autoScrollSpeed, 1, 10);
    const int acc = std::clamp(m_cfg.stickAcceleration, 0, 100);
    if (m_autoScrollToggleBtn) {
        const bool running = (m_stageWin && m_stageWin->isAutoScrollEnabled());
        m_autoScrollToggleBtn->setChecked(running);
        m_autoScrollToggleBtn->setText(running ? QStringLiteral("⏸  Pause Auto-Scroll")
                                               : QStringLiteral("▶  Start Auto-Scroll"));
    }
    if (m_autoScrollSpeedSlider) m_autoScrollSpeedSlider->setValue(autoSpd);
    if (m_autoScrollSpeedLabel) m_autoScrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(autoSpd));
    if (m_readerSpeedSlider) m_readerSpeedSlider->setValue(spd);
    if (m_readerSpeedLabel) m_readerSpeedLabel->setText(QStringLiteral("%1 / 10").arg(spd));
    if (m_readerAccelSlider) m_readerAccelSlider->setValue(acc);
    if (m_readerAccelLabel) m_readerAccelLabel->setText(QStringLiteral("%1%").arg(acc));

    if (m_stageWin) {
        m_stageWin->setScrollConfig(spd, acc);
        m_stageWin->setAutoScrollSpeed(autoSpd);
        m_stageWin->setAutoCropMargins(m_cfg.autoCropMargins);
        m_stageWin->setAntiMoireFilter(m_cfg.antiMoireFilter);
        m_stageWin->setWarmthPreset(parseMangaWarmthPreset(m_cfg.warmthPreset));
        m_stageWin->setCrispInkBoost(m_cfg.crispInkBoost);
        m_stageWin->setSmartSpreadSplit(m_cfg.smartSpreadSplit);
        m_stageWin->setGrayscaleFastPath(m_cfg.grayscaleFastPath);
    }

    if (m_settingsViewCombo) {
        const int idx = m_settingsViewCombo->findData(m_cfg.viewMode);
        if (idx >= 0) m_settingsViewCombo->setCurrentIndex(idx);
    }
    if (m_settingsDirCombo) {
        const int idx = m_settingsDirCombo->findData(m_cfg.readingDirection);
        if (idx >= 0) m_settingsDirCombo->setCurrentIndex(idx);
    }
    if (m_settingsStickCombo) {
        const int idx = m_settingsStickCombo->findData(m_cfg.scrollStick);
        if (idx >= 0) m_settingsStickCombo->setCurrentIndex(idx);
    }
    if (m_settingsDpadCombo) {
        const int idx = m_settingsDpadCombo->findData(m_cfg.dpadScrollMode);
        if (idx >= 0) m_settingsDpadCombo->setCurrentIndex(idx);
    }
    if (m_settingsPageDpadCombo) {
        const int idx = m_settingsPageDpadCombo->findData(m_cfg.pageDpadMode);
        if (idx >= 0) m_settingsPageDpadCombo->setCurrentIndex(idx);
    }
    if (m_settingsDlModeCombo) {
        const int idx = m_settingsDlModeCombo->findData(m_cfg.downloadConcurrency);
        if (idx >= 0) m_settingsDlModeCombo->setCurrentIndex(idx);
    }
    if (m_settingsSpeedSlider) m_settingsSpeedSlider->setValue(spd);
    if (m_settingsSpeedLabel) m_settingsSpeedLabel->setText(QStringLiteral("%1 / 10").arg(spd));
    if (m_settingsAccelSlider) m_settingsAccelSlider->setValue(acc);
    if (m_settingsAccelLabel) m_settingsAccelLabel->setText(QStringLiteral("%1%").arg(acc));
    if (m_continuousChaptersChk) m_continuousChaptersChk->setChecked(m_cfg.continuousChapters);
    if (m_autoSleepChk) m_autoSleepChk->setChecked(m_cfg.autoSleepBottomDeck);
    if (m_grayscaleChk) m_grayscaleChk->setChecked(m_cfg.grayscaleFastPath);
    if (m_antiMoireChk) m_antiMoireChk->setChecked(m_cfg.antiMoireFilter);
    if (m_mirrorTopChk)
        m_mirrorTopChk->setChecked(m_cfg.mirrorTopOnKeyboard);
    m_syncingUi = false;
}

void MangaDeckWindow::updateReaderTabVisibility() {
    const bool hasCh = (m_stageWin && m_stageWin->hasActiveChapter());
    if (m_headerBar)
        m_headerBar->setTabVisible(1, hasCh);
}

void MangaDeckWindow::switchModeTab(int idx) {
    if (idx == 1 && (!m_stageWin || !m_stageWin->hasActiveChapter()))
        idx = 0;
    if (idx != 1) {
        setDeckSleep(false);
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
        m_keyScrollY = 0;
        m_dpadHeldY = 0;
        if (m_stageWin)
            m_stageWin->stopScrollMotion();
    } else {
        if (m_topBrightnessSlider) {
            const int pct = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
            QSignalBlocker b(m_topBrightnessSlider);
            m_topBrightnessSlider->setValue(pct);
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(pct));
        }
        resetReaderIdleTimer();
    }
    updateReaderTabVisibility();
    updateActiveLibraryHeaderLabel();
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
    m_screenSummary = summary;
    if (m_settingsScreenLabel) {
        const bool dual = summary.contains(QStringLiteral("Dual"), Qt::CaseInsensitive);
        m_settingsScreenLabel->setText(
            dual ? QStringLiteral("Display: Dual Screen") : QStringLiteral("Display: Single Screen"));
    }
}

void MangaDeckWindow::showAboutDialog() {
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("DuoRoot"));
    dlg.setWindowTitle(QStringLiteral("About DuoManga"));
    dlg.setModal(true);
    dlg.setStyleSheet(duoshared::duoAppStyleSheet(
        duoshared::parseThemeMode(m_cfg.themeMode), duoshared::AppId::DuoManga));
    dlg.resize(700, 440);

    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(20, 18, 20, 16);
    lay->setSpacing(12);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(12);
    auto *iconLbl = new QLabel(&dlg);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoManga));
    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto *nameLbl = new QLabel(QStringLiteral("DuoManga"), &dlg);
    nameLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *verLbl = new QLabel(QStringLiteral("Version %1").arg(QStringLiteral(DUOMANGA_VERSION)), &dlg);
    verLbl->setObjectName(QStringLiteral("AccentText"));
    titleCol->addWidget(nameLbl);
    titleCol->addWidget(verLbl);
    hdrRow->addWidget(iconLbl);
    hdrRow->addLayout(titleCol, 1);
    lay->addLayout(hdrRow);

    auto *summaryLbl = new QLabel(
        QStringLiteral("Dual-screen manga and comic reader for Kavita, Suwayomi, and local extensions."), &dlg);
    summaryLbl->setObjectName(QStringLiteral("SecondaryText"));
    summaryLbl->setWordWrap(true);
    lay->addWidget(summaryLbl);

    auto *scroll = new QScrollArea(&dlg);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *card = new QFrame(scroll);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(16, 14, 16, 14);
    cardLay->setSpacing(10);

    auto *techHdr = new QLabel(QStringLiteral("Technical Details"), card);
    techHdr->setObjectName(QStringLiteral("SectionHeading"));
    cardLay->addWidget(techHdr);

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setSpacing(8);
    auto addDetail = [&](const QString &k, const QString &v) {
        auto *val = new QLabel(v, card);
        val->setObjectName(QStringLiteral("SecondaryText"));
        val->setWordWrap(true);
        form->addRow(k, val);
    };
    addDetail(QStringLiteral("Architecture"), QStringLiteral("Native C++20 · Qt6 (Zero-Electron)"));
    addDetail(QStringLiteral("GPU Renderer"),
              QStringLiteral("OpenGL ES 3.0 PBO async upload · GL_R8 grayscale fast path · Adreno 610 trilinear mipmaps + 4-tap RGSS Anti-Moiré"));
    addDetail(QStringLiteral("Reading Engine"),
              QStringLiteral("60 fps continuous scroll · Connected-component Panel Flow · 2.5× Loupe · Continuous chapter pre-buffer"));
    addDetail(QStringLiteral("Extensions & Sources"),
              QStringLiteral("Kavita REST/OPDS-PSE · Suwayomi GraphQL · On-device QuickJS-NG + Native C++20 HTML5 DOM"));
    addDetail(QStringLiteral("Offline Storage"),
              QStringLiteral("Standard .cbz chapter archives · SQLite WAL index · 0600 credentials"));
    addDetail(QStringLiteral("Display Routing"),
              m_screenSummary.isEmpty() ? duoshared::DuoScreenRouter::detectScreens().summary : m_screenSummary);
    addDetail(QStringLiteral("Hardware"),
              QStringLiteral("Dark Trackpad (0/255 DP-1 backlight control) · aw86927 LRA haptics · Gamepad (/dev/input/js*)"));
    cardLay->addLayout(form);
    cardLay->addStretch(1);

    scroll->setWidget(card);
    lay->addWidget(scroll, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
    closeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    closeBtn->setMinimumSize(116, 46);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);

    dlg.exec();
}

void MangaDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assign) {
    setScreenSummary(assign.summary);
}

void MangaDeckWindow::autoConnectSavedSession() {
    refreshOfflineList();
    rebuildLibrarySwitcherBar();
    if (const auto *active = m_cfg.activeLibrary()) {
        if (active->type != MangaLibraryType::Kavita) {
            m_rootStack->setCurrentIndex(1);
            switchModeTab(0);
            activateLibraryProfile(active->id);
            return;
        }
    }
    if (!m_cfg.hasSession())
        return;
    if (m_cfg.authMode == QLatin1String("opds")) {
        m_headerBar->setUserText(QStringLiteral("OPDS Feed"));
        m_settingsAcctLabel->setText(QStringLiteral("OPDS: %1").arg(m_cfg.opdsUrl));
        m_opdsHistory.clear();
        m_currentOpdsUrl.clear();
        upsertKavitaLibraryProfile();
        navigateOpds(m_cfg.opdsUrl, false);
    } else {
        m_headerBar->setUserText(m_cfg.username.isEmpty() ? QStringLiteral("Connected") : m_cfg.username);
        m_settingsAcctLabel->setText(QStringLiteral("%1 @ %2").arg(m_cfg.username, m_cfg.serverUrl));
        m_rootStack->setCurrentIndex(1);
        m_libBackendStack->setCurrentIndex(0);
        upsertKavitaLibraryProfile();
        updateOpdsUiChrome();
        fetchOnlineHome();
        m_client->syncPendingOfflineProgress();
    }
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
        upsertKavitaLibraryProfile();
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
    upsertKavitaLibraryProfile();
    saveConfig();
    m_passEdit->clear();
    m_headerBar->setUserText(username);
    m_settingsAcctLabel->setText(QStringLiteral("%1 @ %2").arg(username, m_cfg.serverUrl));
    m_rootStack->setCurrentIndex(1);
    m_libBackendStack->setCurrentIndex(0);
    rebuildLibrarySwitcherBar();
    updateActiveLibraryHeaderLabel();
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

void MangaDeckWindow::populateSeriesList(QListWidget *list,
                                         const QVector<KavitaSeries> &series,
                                         const QMap<QString, QString> &coverHeaders) {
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
            const QString key = seriesCoverCacheKey(s);
            m_coverTargets[key].append(CoverTarget{list, i});
            m_client->requestCover(key, s.coverUrl, coverHeaders);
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
    if (cacheKey == m_expectedExtCoverKey && m_extCoverLabel) {
        m_extCoverLabel->setText(QString());
        m_extCoverLabel->setPixmap(duoshared::roundedCoverPixmap(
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
                m_downloadSelectedBtn->setText(QStringLiteral("Queued..."));
                m_client->downloadChapterOffline(targetCh);
                updateChapterRowDisplay(i);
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
        const bool busy = m_client && m_client->isChapterQueuedOrActive(ch.uniqueKey());
        dlBtn->setEnabled(!busy);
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
        if (m_downloadAllBtn)
            m_downloadAllBtn->setEnabled(!m_seriesChapters.isEmpty());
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
    if (m_downloadAllBtn)
        m_downloadAllBtn->setEnabled(false);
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
    if (m_downloadAllBtn)
        m_downloadAllBtn->setEnabled(!m_seriesChapters.isEmpty());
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
    m_readingExternal = false;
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
        m_dpadHeldY = 0;
        m_keyScrollY = 0;
        if (m_stageWin)
            m_stageWin->stopScrollMotion();
        if (m_loupeWidget)
            m_loupeWidget->clearPage();
        updateReaderTabVisibility();
        m_readerTitleLabel->setText(QStringLiteral("No chapter open"));
        m_readerSubtitleLabel->clear();
        if (m_pageScrubLabel)
            m_pageScrubLabel->setText(QStringLiteral("P. 0/0"));
        refreshOfflineList();
        if (m_readingExternal && m_hasSelectedExtSeries && m_stageWin)
            m_stageWin->showSeriesIdle(m_selectedExtSeries,
                                       m_activeExtType == MangaLibraryType::Suwayomi ? m_suwayomi->authHeaders()
                                                                                     : QMap<QString, QString>{});
        else if (m_hasSelectedSeries && m_stageWin)
            m_stageWin->showSeriesIdle(m_selectedSeries);
        return;
    }

    updateReaderTabVisibility();

    // Sync Suwayomi chapter reading progress back to server
    if (chapter.externalBackend == QLatin1String("suwayomi") && chapter.suwayomiChapterId > 0) {
        const bool isRead = (chapter.pages > 0 && currentPage + 1 >= chapter.pages);
        m_suwayomi->saveChapterProgress(chapter.suwayomiChapterId, currentPage, isRead);
    }
    if (m_readingExternal && m_selectedExtChapterRow >= 0 && m_selectedExtChapterRow < m_extChapters.size() &&
        m_extChapters[m_selectedExtChapterRow].uniqueKey() == chapter.uniqueKey()) {
        m_extChapters[m_selectedExtChapterRow].pagesRead =
            (chapter.pages > 0) ? std::min(chapter.pages, currentPage + 1) : (currentPage + 1);
    }

    const QString srcTag = chapter.isDownloadedOffline
                               ? QStringLiteral("Offline")
                               : (chapter.externalBackend == QLatin1String("suwayomi")
                                      ? QStringLiteral("Tachiyomi")
                                      : (chapter.externalBackend == QLatin1String("mangayomi_js")
                                             ? QStringLiteral("Manga JS")
                                             : QStringLiteral("Kavita")));
    m_readerTitleLabel->setText(QStringLiteral("%1 · %2")
                                    .arg(chapter.seriesTitle.isEmpty() ? QStringLiteral("Manga") : chapter.seriesTitle,
                                         chapter.displayTitle()));
    m_readerSubtitleLabel->setText(QStringLiteral("%1 · Page %2 of %3 · %4 (%5)")
                                       .arg(srcTag,
                                            QString::number(currentPage + 1),
                                            QString::number(std::max(1, chapter.pages)),
                                            mangaViewModeLabel(m_stageWin ? m_stageWin->viewMode() : MangaViewMode::ContinuousScroll),
                                            (m_cfg.readingDirection == QLatin1String("ltr")) ? QStringLiteral("LTR") : QStringLiteral("RTL")));

    {
        QSignalBlocker b(m_pageSlider);
        m_pageSlider->setRange(0, std::max(0, chapter.pages - 1));
        m_pageSlider->setValue(currentPage);
    }
    if (m_pageScrubLabel)
        m_pageScrubLabel->setText(QStringLiteral("P. %1/%2").arg(currentPage + 1).arg(std::max(1, chapter.pages)));
    syncLoupeWidget();
    updateTelemetry();
}

void MangaDeckWindow::onStageChapterStepRequested(int delta) {
    if (m_readingExternal) {
        if (m_extChapters.isEmpty())
            return;
        const int target = m_selectedExtChapterRow + delta;
        if (target < 0 || target >= m_extChapters.size())
            return;
        const int startPage = (delta > 0) ? 0 : -2;
        openExternalChapterAtRow(target, startPage);
        return;
    }
    if (m_seriesChapters.isEmpty())
        return;
    const int target = m_selectedChapterRow + delta;
    if (target < 0 || target >= m_seriesChapters.size())
        return;
    const int startPage = (delta > 0) ? 0 : std::max(0, m_seriesChapters[target].pages - 1);
    openChapterAtRow(target, startPage);
}

void MangaDeckWindow::onStageAutoChapterFlowRequested(int delta) {
    if (!m_cfg.continuousChapters || !m_stageWin)
        return;
    if (m_readingExternal) {
        const int target = m_selectedExtChapterRow + delta;
        if (target < 0 || target >= m_extChapters.size())
            return;
        const QString title = m_extChapters[target].displayTitle();
        m_stageWin->showTransientBanner(
            (delta > 0 ? QStringLiteral("Continuing to ") : QStringLiteral("Returning to ")) + title);
        openExternalChapterAtRow(target, delta > 0 ? 0 : -2);
    } else {
        const int target = m_selectedChapterRow + delta;
        if (target < 0 || target >= m_seriesChapters.size())
            return;
        const QString title = m_seriesChapters[target].displayTitle();
        m_stageWin->showTransientBanner(
            (delta > 0 ? QStringLiteral("Continuing to ") : QStringLiteral("Returning to ")) + title);
        openChapterAtRow(target, delta > 0 ? 0 : -2);
    }
}

void MangaDeckWindow::onStagePrefetchChapterRequested(int delta) {
    if (!m_cfg.continuousChapters || !m_client)
        return;
    if (m_readingExternal) {
        const int target = m_selectedExtChapterRow + delta;
        if (target < 0 || target >= m_extChapters.size())
            return;
        const auto &ch = m_extChapters[target];
        if (ch.externalPageUrls.isEmpty()) {
            requestExternalChapterPages(target, QStringLiteral("prefetch"), 0);
        } else {
            const int hi = std::min(static_cast<int>(ch.externalPageUrls.size()) - 1, 2);
            for (int i = 0; i <= hi; ++i)
                m_client->requestPageImage(ch, i);
        }
    } else {
        const int target = m_selectedChapterRow + delta;
        if (target < 0 || target >= m_seriesChapters.size())
            return;
        const auto &ch = m_seriesChapters[target];
        if (ch.pages > 0) {
            const int hi = std::min(ch.pages - 1, 2);
            for (int i = 0; i <= hi; ++i)
                m_client->requestPageImage(ch, i);
        }
    }
}

void MangaDeckWindow::onOfflineDownloadProgress(const QString &chapterKey, int donePages, int totalPages) {
    if (chapterKey == m_downloadingChapterKey) {
        const QString msg = QStringLiteral("Saving %1/%2").arg(donePages).arg(totalPages);
        if (m_downloadSelectedBtn)
            m_downloadSelectedBtn->setText(msg);
        if (m_extDownloadBtn && m_libBackendStack && m_libBackendStack->currentIndex() == 1)
            m_extDownloadBtn->setText(msg);
    }
}

void MangaDeckWindow::onOfflineDownloadFinished(const QString &chapterKey, bool ok, const QString &error) {
    if (chapterKey == m_downloadingChapterKey)
        m_downloadingChapterKey.clear();

    m_client->refreshOfflineIndex();
    const QString cbzPath = KavitaConfigStore::chapterCbzPath(chapterKey);
    const bool hasCbz = QFileInfo::exists(cbzPath);
    for (int i = 0; i < m_seriesChapters.size(); ++i) {
        if (m_seriesChapters[i].uniqueKey() == chapterKey && ok) {
            m_seriesChapters[i].isDownloadedOffline = true;
            m_seriesChapters[i].offlineCbzPath = hasCbz ? cbzPath : QString();
            m_seriesChapters[i].offlineDir = hasCbz ? QString() : KavitaConfigStore::chapterOfflineDir(chapterKey);
        }
        updateChapterRowDisplay(i);
    }
    bool extUpdated = false;
    for (int i = 0; i < m_extChapters.size(); ++i) {
        if (m_extChapters[i].uniqueKey() == chapterKey && ok) {
            m_extChapters[i].isDownloadedOffline = true;
            m_extChapters[i].offlineCbzPath = hasCbz ? cbzPath : QString();
            m_extChapters[i].offlineDir = hasCbz ? QString() : KavitaConfigStore::chapterOfflineDir(chapterKey);
            extUpdated = true;
        }
    }
    if (extUpdated)
        rebuildExtChaptersList();
    if (m_extDownloadBtn) {
        m_extDownloadBtn->setEnabled(!m_extChapters.isEmpty());
        m_extDownloadBtn->setText(QStringLiteral("⬇ Offline"));
    }
    m_downloadSelectedBtn->setEnabled(!m_seriesChapters.isEmpty());
    if (m_selectedChapterRow >= 0 && m_selectedChapterRow < m_seriesChapters.size()) {
        m_downloadSelectedBtn->setText(m_seriesChapters[m_selectedChapterRow].isDownloadedOffline
                                           ? QStringLiteral("Delete Offline")
                                           : QStringLiteral("⬇ Offline"));
    }
    refreshOfflineList();
    refreshDownloadQueueUi();
    if (!ok && !error.isEmpty()) {
        m_seriesMetaLabel->setText(QStringLiteral("Offline download failed: %1").arg(error));
        m_offlineStatusLabel->setText(QStringLiteral("Offline download failed: %1").arg(error));
        if (m_extMetaLabel && m_libBackendStack && m_libBackendStack->currentIndex() == 1)
            m_extMetaLabel->setText(QStringLiteral("Offline download failed: %1").arg(error));
    }
}

void MangaDeckWindow::syncSmoothScrollInputsToStage() {
    if (!m_stageWin)
        return;
    const bool readingActive = (m_stageWin->hasActiveChapter() &&
                                m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_modeStack && m_modeStack->currentIndex() == 1);
    if (!readingActive) {
        m_stageWin->setDpadScrollDirection(0);
        m_stageWin->setStickScrollAxes(0.0, 0.0);
        return;
    }

    const DpadScrollMode dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
    const int dpadDir = (dpadMode == DpadScrollMode::Smooth)
                            ? ((m_dpadHeldY != 0) ? m_dpadHeldY : m_keyScrollY)
                            : 0;
    const bool allowVert = (m_stageWin->viewMode() != MangaViewMode::FitHeight || m_stageWin->zoomPercent() > 100);
    m_stageWin->setDpadScrollDirection(allowVert ? dpadDir : 0);

    double xAxis = 0.0;
    double yAxis = 0.0;
    const ScrollStickMode stickMode = parseScrollStickMode(m_cfg.scrollStick);
    if (m_gamepad && m_gamepad->isConnected() && stickMode != ScrollStickMode::Off) {
        if (stickMode == ScrollStickMode::Right) {
            yAxis = m_gamepad->rightY();
            xAxis = m_gamepad->rightX();
        } else if (stickMode == ScrollStickMode::Left) {
            yAxis = m_gamepad->leftY();
            xAxis = m_gamepad->leftX();
        } else {
            const float ly = m_gamepad->leftY();
            const float ry = m_gamepad->rightY();
            yAxis = (std::abs(ly) >= std::abs(ry)) ? ly : ry;
            const float lx = m_gamepad->leftX();
            const float rx = m_gamepad->rightX();
            xAxis = (std::abs(lx) >= std::abs(rx)) ? lx : rx;
        }
    }
    if (!m_stageWin->canPanHorizontally() && std::fabs(xAxis) > 0.65 && m_horizRepeatClock.elapsed() > 320) {
        m_horizRepeatClock.restart();
        m_stageWin->stepHorizontal(xAxis > 0.0 ? 1 : -1);
        xAxis = 0.0;
    }
    m_stageWin->setStickScrollAxes(m_stageWin->canPanHorizontally() ? xAxis : 0.0,
                                   allowVert ? yAxis : 0.0);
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
    if (m_dimOverlay && m_dimOverlay->isVisible() && m_stageWin)
        updateDimDetails();
}

bool MangaDeckWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::ApplicationDeactivate || event->type() == QEvent::WindowDeactivate) {
        if (watched == this || watched == m_stageWin || watched == qApp) {
            m_keyScrollY = 0;
            syncSmoothScrollInputsToStage();
        }
        return QWidget::eventFilter(watched, event);
    }

    const bool readingActive = (m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_modeStack && m_modeStack->currentIndex() == 1 &&
                                m_stageWin && m_stageWin->hasActiveChapter());

    if (readingActive && !m_deckAsleep &&
        (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TouchBegin)) {
        if (auto *w = qobject_cast<QWidget *>(watched)) {
            if (w == this || isAncestorOf(w))
                resetReaderIdleTimer();
        }
    }

    // Forward Right-Stick / mouse-wheel events arriving on DP-1 straight to top-screen SmoothMangaCanvas!
    if (readingActive && event->type() == QEvent::Wheel) {
        if (auto *w = qobject_cast<QWidget *>(watched)) {
            if (w == this || isAncestorOf(w)) {
                m_stageWin->forwardWheelEvent(static_cast<QWheelEvent *>(event));
                event->accept();
                return true;
            }
        }
    }

    if (readingActive && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        if (qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            return QWidget::eventFilter(watched, event);

        auto *ke = static_cast<QKeyEvent *>(event);
        const int key = ke->key();

        // D-Pad Left / Right -> horizontal pan when zoomed, or RTL/LTR page step!
        if (key == Qt::Key_Left || key == Qt::Key_Right) {
            if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll &&
                parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::Off) {
                return QWidget::eventFilter(watched, event);
            }
            if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat())
                m_stageWin->panOrStepHorizontal(key == Qt::Key_Left ? -1 : +1, 140);
            ke->accept();
            return true;
        }

        // D-Pad Up / Down -> in single-page mode with LrOnly (default), disable U/D when unzoomed;
        // otherwise silky 60fps GPU smooth glide (swallowing key-repeat ticks!)
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll &&
                m_stageWin->zoomPercent() <= 100 &&
                parsePageDpadMode(m_cfg.pageDpadMode) != PageDpadMode::LrUdPan) {
                ke->accept();
                return true;
            }
            const auto dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
            if (dpadMode == DpadScrollMode::Off)
                return QWidget::eventFilter(watched, event);

            if (event->type() == QEvent::KeyPress) {
                if (dpadMode == DpadScrollMode::Smooth &&
                    (m_stageWin->viewMode() != MangaViewMode::FitHeight || m_stageWin->zoomPercent() > 100)) {
                    if (!ke->isAutoRepeat()) {
                        m_keyScrollY = (key == Qt::Key_Up) ? -1 : 1;
                        syncSmoothScrollInputsToStage();
                    }
                    ke->accept();
                    return true;
                } else {
                    if (!ke->isAutoRepeat())
                        m_stageWin->panOrStepVertical(key == Qt::Key_Up ? -1 : +1, 160);
                    ke->accept();
                    return true;
                }
            } else { // KeyRelease
                if (!ke->isAutoRepeat()) {
                    if ((key == Qt::Key_Up && m_keyScrollY < 0) ||
                        (key == Qt::Key_Down && m_keyScrollY > 0)) {
                        m_keyScrollY = 0;
                        syncSmoothScrollInputsToStage();
                    }
                }
                if (dpadMode == DpadScrollMode::Smooth) {
                    ke->accept();
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void MangaDeckWindow::closeEvent(QCloseEvent *event) {
    setDeckSleep(false);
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

void MangaDeckWindow::keyReleaseEvent(QKeyEvent *event) {
    if (!event->isAutoRepeat()) {
        if ((event->key() == Qt::Key_Up && m_keyScrollY < 0) ||
            (event->key() == Qt::Key_Down && m_keyScrollY > 0)) {
            m_keyScrollY = 0;
            syncSmoothScrollInputsToStage();
        }
    }
    QWidget::keyReleaseEvent(event);
}

// ---------------------------------------------------------------------------
// Multi-Library Profiles & Switcher Bar
// ---------------------------------------------------------------------------

void MangaDeckWindow::upsertKavitaLibraryProfile() {
    for (auto &lib : m_cfg.libraries) {
        if (lib.type == MangaLibraryType::Kavita &&
            (lib.id == m_cfg.activeLibraryId ||
             (!m_cfg.serverUrl.isEmpty() && lib.serverUrl == m_cfg.serverUrl) ||
             (!m_cfg.opdsUrl.isEmpty() && lib.opdsUrl == m_cfg.opdsUrl))) {
            lib.serverUrl = m_cfg.serverUrl;
            lib.authMode = m_cfg.authMode;
            lib.opdsUrl = m_cfg.opdsUrl;
            lib.username = m_cfg.username;
            lib.token = m_cfg.token;
            lib.apiKey = m_cfg.apiKey;
            m_cfg.activeLibraryId = lib.id;
            return;
        }
    }
    MangaLibraryProfile p;
    p.id = QStringLiteral("kavita_default");
    p.name = (m_cfg.authMode == QLatin1String("opds")) ? QStringLiteral("OPDS Catalog") : QStringLiteral("Kavita");
    p.type = MangaLibraryType::Kavita;
    p.serverUrl = m_cfg.serverUrl;
    p.authMode = m_cfg.authMode;
    p.opdsUrl = m_cfg.opdsUrl;
    p.username = m_cfg.username;
    p.token = m_cfg.token;
    p.apiKey = m_cfg.apiKey;
    m_cfg.libraries.prepend(p);
    m_cfg.activeLibraryId = p.id;
}

void MangaDeckWindow::rebuildLibrarySwitcherBar() {
    if (!m_librarySwitcherLay)
        return;
    while (m_librarySwitcherLay->count() > 0) {
        auto *it = m_librarySwitcherLay->takeAt(0);
        if (QWidget *w = it->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete it;
    }

    for (const auto &lib : std::as_const(m_cfg.libraries)) {
        const QString icon = (lib.type == MangaLibraryType::Suwayomi)
                                 ? QStringLiteral("⚡ ")
                                 : ((lib.type == MangaLibraryType::MangayomiJs) ? QStringLiteral("📜 ")
                                                                                : QStringLiteral("📚 "));
        QString safeName = lib.name;
        safeName.replace(QLatin1Char('&'), QStringLiteral("&&"));
        auto *btn = new QPushButton(icon + safeName, m_librarySwitcherBar);
        btn->setCheckable(true);
        btn->setMinimumHeight(36);
        btn->setChecked(!m_showingLibraryManager && lib.id == m_cfg.activeLibraryId);
        const QString id = lib.id;
        connect(btn, &QPushButton::clicked, this, [this, id]() {
            activateLibraryProfile(id);
        });
        m_librarySwitcherLay->addWidget(btn);
    }

    auto *mgrBtn = new QPushButton(QStringLiteral("+ Libraries"), m_librarySwitcherBar);
    mgrBtn->setCheckable(true);
    mgrBtn->setMinimumHeight(36);
    mgrBtn->setChecked(m_showingLibraryManager);
    connect(mgrBtn, &QPushButton::clicked, this, [this]() {
        openLibraryManager(MangaLibraryType::Suwayomi);
    });
    m_librarySwitcherLay->addWidget(mgrBtn);
    m_librarySwitcherLay->addStretch(1);
}

void MangaDeckWindow::rebuildLibraryManagerList() {
    if (!m_libMgrList)
        return;
    m_libMgrList->clear();
    for (int i = 0; i < m_cfg.libraries.size(); ++i) {
        const auto &lib = m_cfg.libraries[i];
        auto *it = new QListWidgetItem();
        it->setSizeHint(QSize(0, 62));
        m_libMgrList->addItem(it);

        auto *rowW = new QWidget(m_libMgrList);
        auto *rowLay = new QHBoxLayout(rowW);
        rowLay->setContentsMargins(8, 4, 8, 4);
        rowLay->setSpacing(6);

        QString detail = mangaLibraryTypeLabel(lib.type);
        if (!lib.serverUrl.isEmpty())
            detail += QStringLiteral(" · ") + lib.serverUrl;
        else if (!lib.repoUrls.isEmpty())
            detail += QStringLiteral(" · %1 repo(s)").arg(lib.repoUrls.size());

        auto *lbl = new QLabel(lib.name + QLatin1Char('\n') + detail, rowW);
        lbl->setWordWrap(false);

        auto *openBtn = new QPushButton(QStringLiteral("Open"), rowW);
        openBtn->setMinimumWidth(68);
        const QString id = lib.id;
        connect(openBtn, &QPushButton::clicked, this, [this, id]() {
            activateLibraryProfile(id);
        });

        auto *delBtn = new QPushButton(QStringLiteral("✕"), rowW);
        delBtn->setObjectName(QStringLiteral("DangerButton"));
        delBtn->setFixedSize(40, 38);
        connect(delBtn, &QPushButton::clicked, this, [this, id]() {
            for (int k = 0; k < m_cfg.libraries.size(); ++k) {
                if (m_cfg.libraries[k].id == id) {
                    m_cfg.libraries.removeAt(k);
                    break;
                }
            }
            if (m_cfg.activeLibraryId == id)
                m_cfg.activeLibraryId = m_cfg.libraries.isEmpty() ? QString() : m_cfg.libraries.first().id;
            saveConfig();
            rebuildLibrarySwitcherBar();
            rebuildLibraryManagerList();
        });

        rowLay->addWidget(lbl, 1);
        rowLay->addWidget(openBtn);
        rowLay->addWidget(delBtn);
        m_libMgrList->setItemWidget(it, rowW);
    }
}

void MangaDeckWindow::openLibraryManager(MangaLibraryType preselectType) {
    m_showingLibraryManager = true;
    rebuildLibrarySwitcherBar();
    rebuildLibraryManagerList();
    if (m_newLibTypeCombo) {
        const int idx = m_newLibTypeCombo->findData(mangaLibraryTypeKey(preselectType));
        if (idx >= 0)
            m_newLibTypeCombo->setCurrentIndex(idx);
    }
    if (m_libBackendStack)
        m_libBackendStack->setCurrentIndex(2);
    switchModeTab(0);
}

void MangaDeckWindow::createNewLibraryProfile() {
    duoshared::DuoOskWatcher::hideOsk();
    const MangaLibraryType type = parseMangaLibraryType(
        m_newLibTypeCombo ? m_newLibTypeCombo->currentData().toString() : QStringLiteral("suwayomi"));
    QString name = m_newLibNameEdit ? m_newLibNameEdit->text().trimmed() : QString();
    const QString url = m_newLibUrlEdit ? m_newLibUrlEdit->text().trimmed() : QString();
    const QString user = m_newLibUserEdit ? m_newLibUserEdit->text().trimmed() : QString();
    const QString pass = m_newLibPassEdit ? m_newLibPassEdit->text() : QString();

    if (name.isEmpty())
        name = mangaLibraryTypeLabel(type);

    if (type == MangaLibraryType::Suwayomi && url.isEmpty()) {
        if (m_libMgrStatusLabel)
            m_libMgrStatusLabel->setText(QStringLiteral("Please enter your Suwayomi-Server URL (e.g. http://127.0.0.1:4567)."));
        return;
    }

    // Edit-in-Place if editing an existing library profile!
    if (!m_editingLibId.isEmpty()) {
        if (auto *existing = m_cfg.findLibraryMut(m_editingLibId)) {
            existing->name = name;
            existing->type = type;
            if (type == MangaLibraryType::Suwayomi) {
                existing->serverUrl = SuwayomiClient::normalizeUrl(url);
                existing->username = user;
                if (!pass.isEmpty())
                    existing->password = pass;
            } else if (type == MangaLibraryType::Kavita) {
                existing->serverUrl = KavitaClient::normalizeUrl(url);
                existing->username = user;
            } else if (!url.isEmpty() && !existing->repoUrls.contains(url)) {
                existing->repoUrls.append(url);
            }
            const QString savedId = existing->id;
            m_editingLibId.clear();
            saveConfig();
            rebuildLibrarySwitcherBar();
            rebuildLibraryManagerList();
            updateActiveLibraryHeaderLabel();
            if (m_libSaveBtn)
                m_libSaveBtn->setText(QStringLiteral("Create && Open Library"));
            if (m_libMgrStatusLabel)
                m_libMgrStatusLabel->setText(QStringLiteral("✓ Saved changes to '%1'.").arg(name));
            activateLibraryProfile(savedId);
            return;
        }
        m_editingLibId.clear();
    }

    if (type == MangaLibraryType::Kavita) {
        m_cfg.serverUrl = KavitaClient::normalizeUrl(url);
        m_cfg.username = user;
        m_serverEdit->setText(m_cfg.serverUrl);
        m_userEdit->setText(user);
        m_passEdit->setText(pass);
        m_rootStack->setCurrentIndex(0);
        if (!url.isEmpty() && !user.isEmpty() && !pass.isEmpty())
            onLogin();
        return;
    }

    MangaLibraryProfile p;
    p.id = QStringLiteral("lib_") + QUuid::createUuid().toString(QUuid::Id128).left(10);
    p.name = name;
    p.type = type;
    if (type == MangaLibraryType::Suwayomi) {
        p.serverUrl = SuwayomiClient::normalizeUrl(url);
        p.username = user;
        p.password = pass;
    } else if (!url.isEmpty()) {
        p.repoUrls.append(url);
    }

    m_cfg.libraries.append(p);
    m_cfg.activeLibraryId = p.id;
    saveConfig();

    if (m_newLibNameEdit) m_newLibNameEdit->clear();
    if (m_newLibUrlEdit) m_newLibUrlEdit->clear();
    if (m_newLibUserEdit) m_newLibUserEdit->clear();
    if (m_newLibPassEdit) m_newLibPassEdit->clear();
    if (m_libMgrStatusLabel)
        m_libMgrStatusLabel->setText(QStringLiteral("Created library '%1'.").arg(p.name));

    activateLibraryProfile(p.id);
}

void MangaDeckWindow::activateLibraryProfile(const QString &libId) {
    const MangaLibraryProfile *lib = m_cfg.findLibrary(libId);
    if (!lib)
        return;

    m_showingLibraryManager = false;
    m_cfg.activeLibraryId = lib->id;
    saveConfig();
    rebuildLibrarySwitcherBar();
    updateActiveLibraryHeaderLabel();
    switchModeTab(0);

    if (lib->type == MangaLibraryType::Kavita) {
        m_cfg.serverUrl = lib->serverUrl;
        m_cfg.authMode = lib->authMode;
        m_cfg.opdsUrl = lib->opdsUrl;
        m_cfg.username = lib->username;
        m_cfg.token = lib->token;
        m_cfg.apiKey = lib->apiKey;
        m_client->setConfig(m_cfg);
        m_libBackendStack->setCurrentIndex(0);
        m_headerBar->setUserText(lib->name);
        m_settingsAcctLabel->setText(QStringLiteral("%1 (%2)").arg(lib->name, lib->serverUrl));
        updateOpdsUiChrome();
        fetchOnlineHome();
        return;
    }

    // External backend (Suwayomi / Tachiyomi OR Mangayomi JS)
    m_activeExtLibId = lib->id;
    m_activeExtType = lib->type;
    m_libBackendStack->setCurrentIndex(1);
    m_headerBar->setUserText(lib->name);
    m_settingsAcctLabel->setText(QStringLiteral("%1 · %2")
                                     .arg(lib->name,
                                          lib->type == MangaLibraryType::Suwayomi ? lib->serverUrl
                                                                                  : QStringLiteral("Local Extensions")));

    m_extLibraryMangas.clear();
    m_extBrowseMangas.clear();
    m_extGlobalMangas.clear();
    m_extCatalog.clear();
    m_extSources.clear();
    m_extChapters.clear();
    m_hasSelectedExtSeries = false;
    m_selectedExtChapterRow = -1;
    m_extLibraryList->clear();
    m_extBrowseList->clear();
    m_extGlobalList->clear();
    m_extCatalogList->clear();
    m_extChaptersList->clear();
    m_extSourceCombo->clear();
    m_extTitleLabel->setText(QStringLiteral("Select a Manga"));
    m_extCoverLabel->setPixmap(QPixmap());
    m_extCoverLabel->setText(QStringLiteral("Cover"));
    m_extReadBtn->setEnabled(false);
    m_extSaveLibBtn->setEnabled(false);
    if (m_extMigrateBtn)
        m_extMigrateBtn->setEnabled(false);
    m_extDownloadBtn->setEnabled(false);
    if (m_extDownloadAllBtn)
        m_extDownloadAllBtn->setEnabled(false);

    if (lib->type == MangaLibraryType::Suwayomi) {
        m_extRepoEdit->setPlaceholderText(QStringLiteral("Repository URL..."));
        m_extMetaLabel->setText(QStringLiteral("Connected: %1").arg(lib->serverUrl));
        m_suwayomi->setProfile(*lib);
        setLoading(true);
        m_suwayomi->fetchLibraryMangas();
        m_suwayomi->fetchSources();
        m_suwayomi->fetchExtensionRepos();
        m_suwayomi->fetchExtensions();
    } else {
        m_extRepoEdit->setPlaceholderText(QStringLiteral("Repository URL..."));
        m_extMetaLabel->setText(QStringLiteral("Local Extensions"));
        refreshJsSavedLibrary();
        refreshJsInstalledSources();
        if (!lib->repoUrls.isEmpty()) {
            m_extRepoStatusLabel->setText(QStringLiteral("%1 repo(s) syncing...").arg(lib->repoUrls.size()));
            setLoading(true);
            for (const QString &r : lib->repoUrls)
                m_mangayomi->fetchRepository(lib->id, r);
        } else {
            m_extRepoStatusLabel->setText(QStringLiteral("No repositories added"));
        }
    }
}

void MangaDeckWindow::switchExtSubTab(int idx) {
    if (!m_extLeftStack)
        return;
    m_extLeftStack->setCurrentIndex(idx);
    m_extSubLibraryBtn->setChecked(idx == 0);
    m_extSubBrowseBtn->setChecked(idx == 1);
    m_extSubGlobalBtn->setChecked(idx == 2);
    m_extSubExtBtn->setChecked(idx == 3);
}

void MangaDeckWindow::triggerExtBrowse(const QString &mode, bool appendNextPage) {
    if (!m_extSourceCombo || m_extSourceCombo->currentIndex() < 0)
        return;
    const QString srcId = m_extSourceCombo->currentData().toString();
    if (srcId.isEmpty())
        return;
    const QString q = m_extSourceSearchEdit ? m_extSourceSearchEdit->text().trimmed() : QString();
    if (appendNextPage) {
        if (m_extBrowseLoadingMore || !m_extBrowseHasNext)
            return;
        m_extBrowseLoadingMore = true;
        m_extBrowsePage += 1;
    } else {
        m_extBrowseMode = mode;
        m_extBrowseSourceId = srcId;
        m_extBrowseQuery = q;
        m_extBrowsePage = 1;
        m_extBrowseHasNext = false;
        m_extBrowseLoadingMore = true;
        m_probingReadable = false;
        m_probeQueue.clear();
        if (m_extCheckReadableBtn) {
            m_extCheckReadableBtn->setChecked(false);
            m_extCheckReadableBtn->setText(QStringLiteral("🔍 Check"));
        }
        m_extBrowseMangas.clear();
        m_extBrowseList->clear();
    }
    setLoading(true);
    if (m_activeExtType == MangaLibraryType::Suwayomi)
        m_suwayomi->fetchSourceManga(srcId, mode.toUpper(), m_extBrowsePage, q);
    else
        m_mangayomi->fetchMangaList(m_activeExtLibId, srcId, mode.toLower(), m_extBrowsePage, q);
}

void MangaDeckWindow::triggerExtAddRepo() {
    duoshared::DuoOskWatcher::hideOsk();
    const QString repoUrl = m_extRepoEdit ? m_extRepoEdit->text().trimmed() : QString();
    if (repoUrl.isEmpty())
        return;

    if (m_activeExtType == MangaLibraryType::Suwayomi) {
        QStringList next = m_suwayomiRepos;
        if (!next.contains(repoUrl))
            next.append(repoUrl);
        m_extRepoStatusLabel->setText(QStringLiteral("Saving Tachiyomi repo to Suwayomi..."));
        setLoading(true);
        m_suwayomi->saveExtensionRepos(next);
    } else {
        if (auto *lib = m_cfg.findLibraryMut(m_activeExtLibId)) {
            if (!lib->repoUrls.contains(repoUrl)) {
                lib->repoUrls.append(repoUrl);
                saveConfig();
            }
        }
        m_extRepoStatusLabel->setText(QStringLiteral("Fetching Mangayomi JS repo..."));
        setLoading(true);
        m_mangayomi->fetchRepository(m_activeExtLibId, repoUrl);
    }
    m_extRepoEdit->clear();
}

void MangaDeckWindow::rebuildExtCatalogList() {
    if (!m_extCatalogList)
        return;
    m_extCatalogList->clear();
    for (int i = 0; i < m_extCatalog.size(); ++i) {
        const auto &ext = m_extCatalog[i];
        auto *it = new QListWidgetItem();
        it->setSizeHint(QSize(0, 62));
        m_extCatalogList->addItem(it);

        auto *rowW = new QWidget(m_extCatalogList);
        auto *rowLay = new QHBoxLayout(rowW);
        rowLay->setContentsMargins(8, 4, 8, 4);
        rowLay->setSpacing(6);

        QString meta = ext.lang.toUpper();
        if (!ext.version.isEmpty())
            meta += QStringLiteral(" · v") + ext.version;
        if (ext.installed)
            meta += ext.hasUpdate ? QStringLiteral(" · Update available") : QStringLiteral(" · Installed");

        auto *lbl = new QLabel(ext.name + QLatin1Char('\n') + meta, rowW);
        lbl->setWordWrap(false);

        auto *actBtn = new QPushButton(
            ext.installed ? (ext.hasUpdate ? QStringLiteral("Update") : QStringLiteral("Uninstall"))
                          : QStringLiteral("Install"),
            rowW);
        actBtn->setObjectName(ext.installed && !ext.hasUpdate ? QStringLiteral("DangerButton")
                                                              : QStringLiteral("PrimaryButton"));
        actBtn->setMinimumWidth(88);
        connect(actBtn, &QPushButton::clicked, this, [this, i, actBtn]() {
            if (i < 0 || i >= m_extCatalog.size())
                return;
            const auto extCopy = m_extCatalog[i];
            actBtn->setEnabled(false);
            setLoading(true);
            if (m_activeExtType == MangaLibraryType::Suwayomi) {
                if (extCopy.installed && extCopy.hasUpdate)
                    m_suwayomi->updateExtension(extCopy.id, false, true, false);
                else if (extCopy.installed)
                    m_suwayomi->updateExtension(extCopy.id, false, false, true);
                else
                    m_suwayomi->updateExtension(extCopy.id, true, false, false);
            } else {
                if (extCopy.installed && !extCopy.hasUpdate)
                    m_mangayomi->uninstallExtension(m_activeExtLibId, extCopy.id);
                else
                    m_mangayomi->installExtension(m_activeExtLibId, extCopy);
            }
        });

        rowLay->addWidget(lbl, 1);
        rowLay->addWidget(actBtn);
        m_extCatalogList->setItemWidget(it, rowW);
    }
}

void MangaDeckWindow::rebuildExtChaptersList() {
    if (!m_extChaptersList)
        return;
    m_extChaptersList->clear();
    for (const auto &ch : std::as_const(m_extChapters))
        m_extChaptersList->addItem(formatChapterRow(ch));
}

void MangaDeckWindow::selectExternalSeries(const KavitaSeries &series) {
    m_selectedExtSeries = series;
    m_hasSelectedExtSeries = true;
    m_selectedExtChapterRow = 0;

    m_extTitleLabel->setText(series.displayTitle());
    m_extMetaLabel->setText(QStringLiteral("Loading details & chapters..."));
    m_extCoverLabel->setPixmap(QPixmap());
    m_extCoverLabel->setText(QStringLiteral("..."));
    const QMap<QString, QString> hdrs = (m_activeExtType == MangaLibraryType::Suwayomi) ? m_suwayomi->authHeaders()
                                                                                         : QMap<QString, QString>{};
    if (!series.coverUrl.isEmpty()) {
        m_expectedExtCoverKey = seriesCoverCacheKey(series);
        m_client->requestCover(m_expectedExtCoverKey, series.coverUrl, hdrs);
    }
    if (m_stageWin)
        m_stageWin->showSeriesIdle(series, hdrs);

    m_extChapters.clear();
    m_extChaptersList->clear();
    m_extReadBtn->setEnabled(false);
    m_extSaveLibBtn->setEnabled(false);
    if (m_extMigrateBtn)
        m_extMigrateBtn->setEnabled(false);
    m_extDownloadBtn->setEnabled(false);
    if (m_extDownloadAllBtn)
        m_extDownloadAllBtn->setEnabled(false);
    setLoading(true);

    if (m_activeExtType == MangaLibraryType::Suwayomi)
        m_suwayomi->fetchMangaDetailAndChapters(series.suwayomiMangaId);
    else
        m_mangayomi->fetchMangaDetail(m_activeExtLibId, series.externalSourceId, series.externalUrl);
}

void MangaDeckWindow::openExternalChapterAtRow(int row, int startPage) {
    if (!m_stageWin || row < 0 || row >= m_extChapters.size())
        return;
    m_readingExternal = true;
    m_selectedExtChapterRow = row;
    if (m_extChaptersList && row < m_extChaptersList->count())
        m_extChaptersList->setCurrentRow(row);

    const KavitaChapter &ch = m_extChapters[row];
    if (!ch.externalPageUrls.isEmpty() || ch.isDownloadedOffline) {
        m_stageWin->openChapter(ch, startPage);
        switchModeTab(1);
        return;
    }
    requestExternalChapterPages(row, QStringLiteral("open"), startPage);
}

void MangaDeckWindow::requestExternalChapterPages(int row, const QString &action, int startPage) {
    if (row < 0 || row >= m_extChapters.size())
        return;
    const KavitaChapter &ch = m_extChapters[row];
    if (action == QLatin1String("prefetch")) {
        m_pendingExternalPrefetchRow = row;
    } else {
        m_pendingExternalOpenRow = row;
        m_pendingExternalStartPage = startPage;
        m_pendingExternalAction = action;
        setLoading(true);
    }
    const QString tag = QStringLiteral("%1:%2").arg(action).arg(row);
    if (ch.externalBackend == QLatin1String("suwayomi"))
        m_suwayomi->fetchChapterPages(ch.suwayomiChapterId, tag);
    else
        m_mangayomi->fetchChapterPages(ch.externalLibraryId, ch.externalSourceId, ch.externalChapterUrl, tag);
}

void MangaDeckWindow::refreshJsInstalledSources() {
    const QVector<MangaExtensionMeta> installed = KavitaConfigStore::loadInstalledJsPlugins(m_activeExtLibId);
    m_extSources.clear();
    m_syncingUi = true;
    m_extSourceCombo->clear();
    for (const auto &ext : installed) {
        MangaSourceMeta s;
        s.id = ext.id;
        s.name = ext.name;
        s.lang = ext.lang;
        s.iconUrl = ext.iconUrl;
        s.supportsLatest = true;
        s.isSuwayomi = false;
        m_extSources.append(s);
        m_extSourceCombo->addItem(QStringLiteral("%1 (%2)").arg(s.name, s.lang.toUpper()), s.id);
    }
    m_syncingUi = false;
}

void MangaDeckWindow::refreshJsSavedLibrary() {
    m_extLibraryMangas = KavitaConfigStore::loadSavedJsManga(m_activeExtLibId);
    populateSeriesList(m_extLibraryList, m_extLibraryMangas);
}

// --- Suwayomi / Tachiyomi Slots ---

void MangaDeckWindow::onSuwayomiReposLoaded(bool ok, const QStringList &repos, const QString &error) {
    if (!ok) {
        m_extRepoStatusLabel->setText(QStringLiteral("Suwayomi repo query failed: %1").arg(error));
        return;
    }
    m_suwayomiRepos = repos;
    m_extRepoStatusLabel->setText(repos.isEmpty()
                                      ? QStringLiteral("No repositories configured")
                                      : QStringLiteral("%1 repo(s) active").arg(repos.size()));
}

void MangaDeckWindow::onSuwayomiReposSaved(bool ok, const QStringList &repos, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_extRepoStatusLabel->setText(QStringLiteral("Failed to save repo: %1").arg(error));
        return;
    }
    m_suwayomiRepos = repos;
    m_extRepoStatusLabel->setText(QStringLiteral("Repo saved (%1 active) — fetching extensions...").arg(repos.size()));
    setLoading(true);
    m_suwayomi->fetchExtensions();
}

void MangaDeckWindow::onSuwayomiExtensionsLoaded(bool ok, const QVector<MangaExtensionMeta> &extensions, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_extRepoStatusLabel->setText(QStringLiteral("Extension fetch failed: %1").arg(error));
        return;
    }
    m_extCatalog = extensions;
    m_extRepoStatusLabel->setText(QStringLiteral("%1 Tachiyomi extension(s) available (%2 repo(s)).")
                                      .arg(extensions.size())
                                      .arg(m_suwayomiRepos.size()));
    rebuildExtCatalogList();
}

void MangaDeckWindow::onSuwayomiExtensionUpdated(bool ok, const MangaExtensionMeta &ext, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_extRepoStatusLabel->setText(QStringLiteral("Extension action failed: %1").arg(error));
        rebuildExtCatalogList();
        return;
    }
    for (auto &it : m_extCatalog) {
        if (it.id == ext.id) {
            it = ext;
            break;
        }
    }
    m_extRepoStatusLabel->setText(
        ext.installed ? QStringLiteral("Installed %1 (%2).").arg(ext.name, ext.version)
                      : QStringLiteral("Uninstalled %1.").arg(ext.name));
    rebuildExtCatalogList();
    m_suwayomi->fetchSources();
}

void MangaDeckWindow::onSuwayomiSourcesLoaded(bool ok, const QVector<MangaSourceMeta> &sources, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_extMetaLabel->setText(QStringLiteral("Sources error: %1").arg(error));
        return;
    }
    m_extSources = sources;
    m_syncingUi = true;
    m_extSourceCombo->clear();
    for (const auto &s : sources) {
        const QString label = (!s.lang.isEmpty() && !s.name.contains(QLatin1Char('(')))
                                  ? QStringLiteral("%1 (%2)").arg(s.name, s.lang.toUpper())
                                  : s.name;
        m_extSourceCombo->addItem(label, s.id);
    }
    m_syncingUi = false;
    if (!sources.isEmpty() && m_extBrowseMangas.isEmpty())
        triggerExtBrowse(QStringLiteral("popular"));
}

void MangaDeckWindow::onSuwayomiSourceMangaLoaded(const QString &sourceId,
                                                  const QString &mode,
                                                  int page,
                                                  bool ok,
                                                  const QVector<KavitaSeries> &mangas,
                                                  bool hasNextPage,
                                                  const QString &error) {
    if (m_migrateSearching && m_activeExtType == MangaLibraryType::Suwayomi && mode == QLatin1String("SEARCH")) {
        if (ok) {
            for (const auto &m : mangas) {
                if (m.externalSourceId != m_migrateSourceSeries.externalSourceId &&
                    sourceId != m_migrateSourceSeries.externalSourceId) {
                    m_migrateCandidates.append(m);
                }
            }
        }
        if (m_migratePendingSuwayomi > 0)
            --m_migratePendingSuwayomi;
        if (m_migratePendingSuwayomi <= 0) {
            m_migrateSearching = false;
            setLoading(false);
            presentMigrationCandidatesDialog();
        }
        return;
    }

    setLoading(false);
    m_extBrowseLoadingMore = false;
    if (!ok) {
        m_extMetaLabel->setText(QStringLiteral("Source browse failed: %1").arg(error));
        return;
    }
    const auto hdrs = m_suwayomi->authHeaders();
    if (mode == QLatin1String("SEARCH") && m_extLeftStack->currentIndex() == 2) {
        for (const auto &m : mangas)
            m_extGlobalMangas.append(m);
        populateSeriesList(m_extGlobalList, m_extGlobalMangas, hdrs);
    } else {
        m_extBrowseHasNext = hasNextPage;
        if (page <= 1) {
            m_extBrowseMangas = mangas;
        } else {
            QSet<QString> seen;
            for (const auto &ex : std::as_const(m_extBrowseMangas))
                seen.insert(ex.externalUniqueKey());
            for (const auto &m : mangas) {
                if (!seen.contains(m.externalUniqueKey())) {
                    m_extBrowseMangas.append(m);
                    seen.insert(m.externalUniqueKey());
                }
            }
        }
        const int savedScroll = m_extBrowseList->verticalScrollBar() ? m_extBrowseList->verticalScrollBar()->value() : 0;
        populateSeriesList(m_extBrowseList, m_extBrowseMangas, hdrs);
        for (int i = 0; i < m_extBrowseMangas.size() && i < m_extBrowseList->count(); ++i) {
            if (m_brokenMangaKeys.contains(m_extBrowseMangas[i].externalUniqueKey())) {
                if (auto *it = m_extBrowseList->item(i)) {
                    it->setText(QStringLiteral("✕ ") + it->text());
                    it->setForeground(QColor(QStringLiteral("#EF4444")));
                }
            }
        }
        if (page > 1 && m_extBrowseList->verticalScrollBar())
            m_extBrowseList->verticalScrollBar()->setValue(savedScroll);
    }
}

void MangaDeckWindow::onSuwayomiLibraryLoaded(bool ok, const QVector<KavitaSeries> &mangas, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_extMetaLabel->setText(QStringLiteral("Suwayomi library failed: %1").arg(error));
        return;
    }
    m_extLibraryMangas = mangas;
    populateSeriesList(m_extLibraryList, m_extLibraryMangas, m_suwayomi->authHeaders());
}

void MangaDeckWindow::onSuwayomiMangaDetailLoaded(int mangaId,
                                                  bool ok,
                                                  const KavitaSeries &series,
                                                  const QVector<KavitaChapter> &chapters,
                                                  const QString &error) {
    if (m_probingReadable && !m_probingActiveKey.isEmpty() &&
        m_probingActiveKey == QStringLiteral("suw_m_%1").arg(mangaId)) {
        const QString key = m_probingActiveKey;
        m_probingActiveKey.clear();
        if (!ok || chapters.isEmpty()) {
            m_brokenMangaKeys.insert(key);
            for (int i = 0; i < m_extBrowseMangas.size() && i < m_extBrowseList->count(); ++i) {
                if (m_extBrowseMangas[i].externalUniqueKey() == key) {
                    if (auto *it = m_extBrowseList->item(i)) {
                        if (!it->text().startsWith(QStringLiteral("✕ ")))
                            it->setText(QStringLiteral("✕ ") + it->text());
                        it->setForeground(QColor(QStringLiteral("#EF4444")));
                    }
                }
            }
        }
        QTimer::singleShot(120, this, &MangaDeckWindow::pumpReadabilityProbe);
        return;
    }

    setLoading(false);
    if (m_migrateAwaitingDetail && m_activeExtType == MangaLibraryType::Suwayomi &&
        m_migrateChosenTarget.suwayomiMangaId == mangaId) {
        m_migrateAwaitingDetail = false;
        if (!ok) {
            m_extMetaLabel->setText(QStringLiteral("Migration failed: %1").arg(error));
            return;
        }
        finalizeMigrationWithChapters(series, chapters);
        return;
    }
    if (!ok || !m_hasSelectedExtSeries || m_selectedExtSeries.suwayomiMangaId != mangaId) {
        if (!ok && !error.isEmpty()) {
            m_extMetaLabel->setText(QStringLiteral("Source error: %1 — tap ⇄ Migrate to switch source").arg(error));
            if (m_extMigrateBtn && m_hasSelectedExtSeries)
                m_extMigrateBtn->setEnabled(true);
        }
        return;
    }
    m_selectedExtSeries = series;
    m_extChapters = chapters;
    m_client->refreshOfflineIndex();
    rebuildExtChaptersList();

    QStringList meta;
    if (!series.author.isEmpty()) meta.append(series.author);
    if (!series.status.isEmpty()) meta.append(series.status);
    meta.append(QStringLiteral("%1 chapter(s)").arg(m_extChapters.size()));
    m_extMetaLabel->setText(meta.join(QStringLiteral(" · ")));
    m_extReadBtn->setEnabled(!m_extChapters.isEmpty());
    m_extSaveLibBtn->setEnabled(true);
    if (m_extMigrateBtn)
        m_extMigrateBtn->setEnabled(true);
    m_extSaveLibBtn->setText(series.inLibrary ? QStringLiteral("✓ In Library") : QStringLiteral("+ Library"));
    m_extDownloadBtn->setEnabled(!m_extChapters.isEmpty());
    if (m_extDownloadAllBtn)
        m_extDownloadAllBtn->setEnabled(!m_extChapters.isEmpty());
    if (!m_extChapters.isEmpty()) {
        m_selectedExtChapterRow = 0;
        m_extChaptersList->setCurrentRow(0);
    }
}

void MangaDeckWindow::onSuwayomiLibraryToggled(int mangaId, bool ok, bool inLibrary, const QString &error) {
    if (!ok) {
        m_extMetaLabel->setText(QStringLiteral("Library toggle failed: %1").arg(error));
        return;
    }
    if (m_hasSelectedExtSeries && m_selectedExtSeries.suwayomiMangaId == mangaId) {
        m_selectedExtSeries.inLibrary = inLibrary;
        m_extSaveLibBtn->setText(inLibrary ? QStringLiteral("✓ In Library") : QStringLiteral("+ Library"));
    }
    m_suwayomi->fetchLibraryMangas();
}

void MangaDeckWindow::onSuwayomiChapterPagesLoaded(int chapterId,
                                                   const QString &requestTag,
                                                   bool ok,
                                                   const QStringList &pageUrls,
                                                   const QString &error) {
    const bool isPrefetch = requestTag.startsWith(QLatin1String("prefetch:"));
    const bool isDownloadAll = requestTag.startsWith(QLatin1String("download_all:"));
    if (!isPrefetch && !isDownloadAll)
        setLoading(false);
    if (!ok || pageUrls.isEmpty()) {
        if (!isPrefetch && !error.isEmpty()) {
            m_extMetaLabel->setText(QStringLiteral("Page fetch failed: %1 — tap ⇄ Migrate to switch source").arg(error));
            if (m_extMigrateBtn && m_hasSelectedExtSeries)
                m_extMigrateBtn->setEnabled(true);
        }
        if (isDownloadAll && !m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(nextRow, QStringLiteral("download_all"), 0);
        } else if (isDownloadAll) {
            setLoading(false);
        }
        return;
    }

    int targetRow = -1;
    for (int i = 0; i < m_extChapters.size(); ++i) {
        if (m_extChapters[i].suwayomiChapterId == chapterId) {
            m_extChapters[i].externalPageUrls = pageUrls;
            m_extChapters[i].pages = pageUrls.size();
            m_extChapters[i].pageHeaders = m_suwayomi->authHeaders();
            targetRow = i;
            break;
        }
    }
    if (targetRow < 0)
        return;

    if (isPrefetch) {
        const int hi = std::min(static_cast<int>(pageUrls.size()) - 1, 2);
        for (int p = 0; p <= hi; ++p)
            m_client->requestPageImage(m_extChapters[targetRow], p);
        return;
    }

    if (isDownloadAll) {
        m_client->downloadChapterOffline(m_extChapters[targetRow]);
        if (!m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(nextRow, QStringLiteral("download_all"), 0);
        } else {
            setLoading(false);
        }
        return;
    }

    if (m_pendingExternalAction == QLatin1String("download") && targetRow == m_pendingExternalOpenRow) {
        m_pendingExternalAction.clear();
        m_downloadingChapterKey = m_extChapters[targetRow].uniqueKey();
        m_extDownloadBtn->setText(QStringLiteral("Queued..."));
        m_client->downloadChapterOffline(m_extChapters[targetRow]);
    } else if (targetRow == m_pendingExternalOpenRow) {
        m_pendingExternalAction.clear();
        m_readingExternal = true;
        m_selectedExtChapterRow = targetRow;
        m_stageWin->openChapter(m_extChapters[targetRow], m_pendingExternalStartPage);
        switchModeTab(1);
    }
}

// --- Mangayomi JS Slots ---

void MangaDeckWindow::onJsRepoLoaded(const QString &libraryId,
                                     const QString &repoUrl,
                                     bool ok,
                                     const QVector<MangaExtensionMeta> &extensions,
                                     const QString &error) {
    if (libraryId != m_activeExtLibId)
        return;
    setLoading(false);
    if (!ok) {
        m_extRepoStatusLabel->setText(QStringLiteral("Repo load failed (%1): %2").arg(repoUrl, error));
        return;
    }
    // Merge into catalog by id
    for (const auto &e : extensions) {
        bool found = false;
        for (auto &cur : m_extCatalog) {
            if (cur.id == e.id) {
                cur = e;
                found = true;
                break;
            }
        }
        if (!found)
            m_extCatalog.append(e);
    }
    m_extRepoStatusLabel->setText(QStringLiteral("%1 extension(s) available").arg(m_extCatalog.size()));
    rebuildExtCatalogList();
}

void MangaDeckWindow::onJsExtensionInstalled(const QString &libraryId,
                                             bool ok,
                                             const MangaExtensionMeta &ext,
                                             const QString &error) {
    if (libraryId != m_activeExtLibId)
        return;
    setLoading(false);
    if (!ok) {
        m_extRepoStatusLabel->setText(QStringLiteral("Install failed: %1").arg(error));
        rebuildExtCatalogList();
        return;
    }
    for (auto &cur : m_extCatalog) {
        if (cur.id == ext.id) {
            cur = ext;
            break;
        }
    }
    m_extRepoStatusLabel->setText(QStringLiteral("Installed %1").arg(ext.name));
    rebuildExtCatalogList();
    refreshJsInstalledSources();
}

void MangaDeckWindow::onJsExtensionUninstalled(const QString &libraryId, const QString &extId) {
    if (libraryId != m_activeExtLibId)
        return;
    setLoading(false);
    for (auto &cur : m_extCatalog) {
        if (cur.id == extId) {
            cur.installed = false;
            cur.hasUpdate = false;
            break;
        }
    }
    m_extRepoStatusLabel->setText(QStringLiteral("Uninstalled extension '%1'.").arg(extId));
    rebuildExtCatalogList();
    refreshJsInstalledSources();
}

void MangaDeckWindow::onJsMangaListLoaded(const QString &libraryId,
                                          const QString &,
                                          const QString &,
                                          int page,
                                          bool ok,
                                          const QVector<KavitaSeries> &mangas,
                                          bool hasNextPage,
                                          const QString &error) {
    if (libraryId != m_activeExtLibId)
        return;
    setLoading(false);
    m_extBrowseLoadingMore = false;
    if (!ok) {
        m_extMetaLabel->setText(QStringLiteral("Extension error: %1").arg(error));
        return;
    }
    m_extBrowseHasNext = hasNextPage;
    if (page <= 1) {
        m_extBrowseMangas = mangas;
    } else {
        QSet<QString> seen;
        for (const auto &ex : std::as_const(m_extBrowseMangas))
            seen.insert(ex.externalUniqueKey());
        for (const auto &m : mangas) {
            if (!seen.contains(m.externalUniqueKey())) {
                m_extBrowseMangas.append(m);
                seen.insert(m.externalUniqueKey());
            }
        }
    }
    const int savedScroll = m_extBrowseList->verticalScrollBar() ? m_extBrowseList->verticalScrollBar()->value() : 0;
    populateSeriesList(m_extBrowseList, m_extBrowseMangas);
    for (int i = 0; i < m_extBrowseMangas.size() && i < m_extBrowseList->count(); ++i) {
        if (m_brokenMangaKeys.contains(m_extBrowseMangas[i].externalUniqueKey())) {
            if (auto *it = m_extBrowseList->item(i)) {
                it->setText(QStringLiteral("✕ ") + it->text());
                it->setForeground(QColor(QStringLiteral("#EF4444")));
            }
        }
    }
    if (page > 1 && m_extBrowseList->verticalScrollBar())
        m_extBrowseList->verticalScrollBar()->setValue(savedScroll);
}

void MangaDeckWindow::onJsGlobalSearchChunk(const QString &libraryId,
                                            const QString &extId,
                                            const QString &,
                                            const QVector<KavitaSeries> &mangas) {
    if (libraryId != m_activeExtLibId)
        return;
    if (m_migrateSearching) {
        if (extId != m_migrateSourceSeries.externalSourceId) {
            for (const auto &m : mangas) {
                if (m.externalSourceId != m_migrateSourceSeries.externalSourceId)
                    m_migrateCandidates.append(m);
            }
        }
        return;
    }
    for (const auto &m : mangas)
        m_extGlobalMangas.append(m);
    populateSeriesList(m_extGlobalList, m_extGlobalMangas);
}

void MangaDeckWindow::onJsGlobalSearchFinished(const QString &libraryId, int totalMatches) {
    if (libraryId != m_activeExtLibId)
        return;
    setLoading(false);
    if (m_migrateSearching) {
        m_migrateSearching = false;
        presentMigrationCandidatesDialog();
        return;
    }
    m_extMetaLabel->setText(QStringLiteral("Global search finished: %1 match(es).").arg(totalMatches));
}

void MangaDeckWindow::onJsMangaDetailLoaded(const QString &libraryId,
                                            const QString &extId,
                                            bool ok,
                                            const KavitaSeries &series,
                                            const QVector<KavitaChapter> &chapters,
                                            const QString &error) {
    if (libraryId != m_activeExtLibId)
        return;
    if (m_probingReadable && !m_probingActiveKey.isEmpty()) {
        const QString key = m_probingActiveKey;
        m_probingActiveKey.clear();
        if (!ok || chapters.isEmpty()) {
            m_brokenMangaKeys.insert(key);
            for (int i = 0; i < m_extBrowseMangas.size() && i < m_extBrowseList->count(); ++i) {
                if (m_extBrowseMangas[i].externalUniqueKey() == key) {
                    if (auto *it = m_extBrowseList->item(i)) {
                        if (!it->text().startsWith(QStringLiteral("✕ ")))
                            it->setText(QStringLiteral("✕ ") + it->text());
                        it->setForeground(QColor(QStringLiteral("#EF4444")));
                    }
                }
            }
        }
        QTimer::singleShot(120, this, &MangaDeckWindow::pumpReadabilityProbe);
        return;
    }

    setLoading(false);
    if (m_migrateAwaitingDetail && m_migrateChosenTarget.externalSourceId == extId) {
        m_migrateAwaitingDetail = false;
        if (!ok) {
            m_extMetaLabel->setText(QStringLiteral("Migration target failed: %1").arg(error));
            return;
        }
        finalizeMigrationWithChapters(series, chapters);
        return;
    }
    if (!ok) {
        m_extMetaLabel->setText(QStringLiteral("Source error: %1 — tap ⇄ Migrate to switch extension").arg(error));
        if (m_extMigrateBtn && m_hasSelectedExtSeries)
            m_extMigrateBtn->setEnabled(true);
        return;
    }
    if (!m_hasSelectedExtSeries || m_selectedExtSeries.externalSourceId != extId)
        return;

    m_selectedExtSeries = series;
    m_extChapters = chapters;
    m_client->refreshOfflineIndex();
    rebuildExtChaptersList();

    QStringList meta;
    if (!series.author.isEmpty()) meta.append(series.author);
    if (!series.status.isEmpty()) meta.append(series.status);
    meta.append(QStringLiteral("%1 chapter(s)").arg(m_extChapters.size()));
    m_extMetaLabel->setText(meta.join(QStringLiteral(" · ")));
    m_extReadBtn->setEnabled(!m_extChapters.isEmpty());
    m_extSaveLibBtn->setEnabled(true);
    if (m_extMigrateBtn)
        m_extMigrateBtn->setEnabled(true);
    m_extSaveLibBtn->setText(series.inLibrary ? QStringLiteral("✓ In Library") : QStringLiteral("+ Library"));
    m_extDownloadBtn->setEnabled(!m_extChapters.isEmpty());
    if (m_extDownloadAllBtn)
        m_extDownloadAllBtn->setEnabled(!m_extChapters.isEmpty());
    if (!m_extChapters.isEmpty()) {
        m_selectedExtChapterRow = 0;
        m_extChaptersList->setCurrentRow(0);
    }
}

void MangaDeckWindow::onJsChapterPagesLoaded(const QString &libraryId,
                                             const QString &,
                                             const QString &chapterUrl,
                                             const QString &requestTag,
                                             bool ok,
                                             const QStringList &pageUrls,
                                             const QMap<QString, QString> &headers,
                                             const QString &error) {
    if (libraryId != m_activeExtLibId)
        return;
    const bool isPrefetch = requestTag.startsWith(QLatin1String("prefetch:"));
    const bool isDownloadAll = requestTag.startsWith(QLatin1String("download_all:"));
    if (!isPrefetch && !isDownloadAll)
        setLoading(false);
    if (!ok || pageUrls.isEmpty()) {
        if (!isPrefetch && !error.isEmpty()) {
            m_extMetaLabel->setText(QStringLiteral("Page list error: %1 — tap ⇄ Migrate to switch source").arg(error));
            if (m_extMigrateBtn && m_hasSelectedExtSeries)
                m_extMigrateBtn->setEnabled(true);
        }
        if (isDownloadAll && !m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(nextRow, QStringLiteral("download_all"), 0);
        } else if (isDownloadAll) {
            setLoading(false);
        }
        return;
    }

    int targetRow = -1;
    for (int i = 0; i < m_extChapters.size(); ++i) {
        if (m_extChapters[i].externalChapterUrl == chapterUrl) {
            m_extChapters[i].externalPageUrls = pageUrls;
            m_extChapters[i].pages = pageUrls.size();
            m_extChapters[i].pageHeaders = headers;
            targetRow = i;
            break;
        }
    }
    if (targetRow < 0)
        return;

    if (isPrefetch) {
        const int hi = std::min(static_cast<int>(pageUrls.size()) - 1, 2);
        for (int p = 0; p <= hi; ++p)
            m_client->requestPageImage(m_extChapters[targetRow], p);
        return;
    }

    if (isDownloadAll) {
        m_client->downloadChapterOffline(m_extChapters[targetRow]);
        if (!m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(nextRow, QStringLiteral("download_all"), 0);
        } else {
            setLoading(false);
        }
        return;
    }

    if (m_pendingExternalAction == QLatin1String("download") && targetRow == m_pendingExternalOpenRow) {
        m_pendingExternalAction.clear();
        m_downloadingChapterKey = m_extChapters[targetRow].uniqueKey();
        m_extDownloadBtn->setText(QStringLiteral("Queued..."));
        m_client->downloadChapterOffline(m_extChapters[targetRow]);
    } else if (targetRow == m_pendingExternalOpenRow) {
        m_pendingExternalAction.clear();
        m_readingExternal = true;
        m_selectedExtChapterRow = targetRow;
        m_stageWin->openChapter(m_extChapters[targetRow], m_pendingExternalStartPage);
        switchModeTab(1);
    }
}

// ---------------------------------------------------------------------------
// DuoManga v2 Direct-to-Library, Active Queue, Edit-in-Place, Sleep Shield, Probe
// ---------------------------------------------------------------------------

void MangaDeckWindow::ensureDefaultLibraryAndEnter() {
    if (!m_cfg.hasAnyLibrary()) {
        MangaLibraryProfile p;
        p.id = QStringLiteral("lib_manga_js_default");
        p.name = QStringLiteral("Manga Plugins");
        p.type = MangaLibraryType::MangayomiJs;
        m_cfg.libraries.append(p);
        m_cfg.activeLibraryId = p.id;
        saveConfig();
    }
    autoConnectSavedSession();
    if (m_rootStack && m_rootStack->currentIndex() == 0) {
        m_rootStack->setCurrentIndex(1);
        switchModeTab(0);
        if (const auto *active = m_cfg.activeLibrary())
            activateLibraryProfile(active->id);
    }
    updateActiveLibraryHeaderLabel();
}

void MangaDeckWindow::updateActiveLibraryHeaderLabel() {
    if (!m_headerBar)
        return;
    QPushButton *libTab = m_headerBar->tabButton(0);
    if (!libTab)
        return;
    QString name;
    if (const auto *active = m_cfg.activeLibrary())
        name = active->name.trimmed();
    if (name.isEmpty())
        libTab->setText(QStringLiteral("Library"));
    else {
        QString safe = name;
        safe.replace(QLatin1Char('&'), QStringLiteral("&&"));
        libTab->setText(QStringLiteral("Library · %1").arg(safe));
    }
}

void MangaDeckWindow::setDeckSleep(bool asleep) {
    if (asleep == m_deckAsleep)
        return;
    m_deckAsleep = asleep;
    if (m_darkTrackpad) {
        m_darkTrackpad->setActive(asleep);
    }
    if (asleep) {
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
    } else {
        resetReaderIdleTimer();
    }
}

void MangaDeckWindow::resetReaderIdleTimer() {
    if (!m_readerIdleTimer)
        return;
    const bool readingActive = (m_cfg.autoSleepBottomDeck &&
                                m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_modeStack && m_modeStack->currentIndex() == 1 &&
                                m_stageWin && m_stageWin->hasActiveChapter());
    if (readingActive && !m_deckAsleep)
        m_readerIdleTimer->start();
    else
        m_readerIdleTimer->stop();
}

void MangaDeckWindow::refreshDownloadQueueUi() {
    if (!m_client || !m_dlQueueList)
        return;
    const QVector<MangaDownloadJob> jobs = m_client->downloadQueue();
    m_dlQueueList->clear();
    bool anyActive = false;
    bool anyFailed = false;
    for (const auto &job : jobs) {
        if (job.status == QLatin1String("Done") || job.status == QLatin1String("Cancelled"))
            continue;
        if (job.status == QLatin1String("Queued") || job.status == QLatin1String("Downloading") ||
            job.status == QLatin1String("Paused")) {
            anyActive = true;
        }
        if (job.status == QLatin1String("Failed"))
            anyFailed = true;
        const QString throt = job.throttled ? QStringLiteral(" [Auto-1×]") : QString();
        const QString workers = (job.activeWorkers > 0) ? QStringLiteral(" · %1×").arg(job.activeWorkers) : QString();
        const QString line = QStringLiteral("[%1%2%3] %4 — %5 (%6/%7)")
                                 .arg(job.status, workers, throt,
                                      job.seriesTitle.isEmpty() ? QStringLiteral("Manga") : job.seriesTitle,
                                      job.chapterTitle)
                                 .arg(job.donePages)
                                 .arg(std::max(1, job.totalPages));
        m_dlQueueList->addItem(line);
    }
    m_dlQueueList->setVisible(m_dlQueueList->count() > 0);
    if (m_dlPauseBtn) {
        m_dlPauseBtn->setText(m_client->isDownloadsPaused() ? QStringLiteral("▶ Resume") : QStringLiteral("⏸ Pause"));
        m_dlPauseBtn->setEnabled(anyActive || m_client->isDownloadsPaused());
    }
    if (m_dlRetryBtn)
        m_dlRetryBtn->setEnabled(anyFailed);
    if (m_subDownloadsBtn) {
        const int pending = m_client->pendingDownloadCount();
        m_subDownloadsBtn->setText(pending > 0 ? QStringLiteral("Offline (%1⬇)").arg(pending)
                                               : QStringLiteral("Offline"));
    }
}

void MangaDeckWindow::populateLibraryEditForm(const QString &libId) {
    const MangaLibraryProfile *lib = m_cfg.findLibrary(libId);
    if (!lib)
        return;
    m_editingLibId = lib->id;
    if (m_newLibNameEdit)
        m_newLibNameEdit->setText(lib->name);
    if (m_newLibTypeCombo) {
        const int idx = m_newLibTypeCombo->findData(mangaLibraryTypeKey(lib->type));
        if (idx >= 0)
            m_newLibTypeCombo->setCurrentIndex(idx);
    }
    if (m_newLibUrlEdit) {
        if (lib->type == MangaLibraryType::MangayomiJs)
            m_newLibUrlEdit->setText(lib->repoUrls.isEmpty() ? QString() : lib->repoUrls.first());
        else
            m_newLibUrlEdit->setText(lib->serverUrl);
    }
    if (m_newLibUserEdit)
        m_newLibUserEdit->setText(lib->username);
    if (m_newLibPassEdit)
        m_newLibPassEdit->clear();
    if (m_libSaveBtn)
        m_libSaveBtn->setText(QStringLiteral("Save Changes"));
    if (m_libMgrStatusLabel)
        m_libMgrStatusLabel->setText(QStringLiteral("Editing %1").arg(lib->name));
}

bool MangaDeckWindow::confirmRemoveWithOfflineCheck(const QString &seriesTitle, bool &deleteOfflineOut) {
    deleteOfflineOut = false;
    const auto stats = KavitaConfigStore::offlineStorageForSeries(seriesTitle);
    const int dlCount = stats.first;
    const qint64 dlBytes = stats.second;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Remove from Library"));
    dlg.setModal(true);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    auto *titleLbl = new QLabel(QStringLiteral("Remove \"%1\" from your library?").arg(seriesTitle), &dlg);
    titleLbl->setObjectName(QStringLiteral("SectionHeading"));
    titleLbl->setWordWrap(true);
    lay->addWidget(titleLbl);

    const QString infoText = (dlCount > 0)
                                 ? QStringLiteral("%1 downloaded chapter(s) (%2)")
                                       .arg(dlCount)
                                       .arg(formatByteSize(dlBytes))
                                 : QStringLiteral("No local downloads");
    auto *infoLbl = new QLabel(infoText, &dlg);
    infoLbl->setObjectName(QStringLiteral("SecondaryText"));
    infoLbl->setWordWrap(true);
    lay->addWidget(infoLbl);

    int choice = 0; // 0=cancel, 1=keep, 2=delete
    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setMinimumHeight(42);
    connect(cancelBtn, &QPushButton::clicked, &dlg, [&]() { choice = 0; dlg.reject(); });

    auto *keepBtn = new QPushButton(dlCount > 0 ? QStringLiteral("Remove (Keep Downloads)") : QStringLiteral("Remove"), &dlg);
    keepBtn->setObjectName(QStringLiteral("PrimaryButton"));
    keepBtn->setMinimumHeight(42);
    connect(keepBtn, &QPushButton::clicked, &dlg, [&]() { choice = 1; dlg.accept(); });

    btnRow->addWidget(cancelBtn, 1);
    btnRow->addWidget(keepBtn, 1);
    if (dlCount > 0) {
        auto *delBtn = new QPushButton(QStringLiteral("Remove && Delete Downloads"), &dlg);
        delBtn->setObjectName(QStringLiteral("DangerButton"));
        delBtn->setMinimumHeight(42);
        connect(delBtn, &QPushButton::clicked, &dlg, [&]() { choice = 2; dlg.accept(); });
        btnRow->addWidget(delBtn, 1);
    }
    lay->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted || choice == 0)
        return false;
    deleteOfflineOut = (choice == 2);
    return true;
}

void MangaDeckWindow::toggleBrowseReadabilityCheck() {
    if (m_probingReadable) {
        m_probingReadable = false;
        m_probeQueue.clear();
        m_probingActiveKey.clear();
        if (m_extCheckReadableBtn) {
            m_extCheckReadableBtn->setChecked(false);
            m_extCheckReadableBtn->setText(QStringLiteral("🔍 Check"));
        }
        if (m_extMetaLabel)
            m_extMetaLabel->setText(QStringLiteral("Readability check stopped."));
        return;
    }
    if (m_extBrowseMangas.isEmpty()) {
        if (m_extCheckReadableBtn)
            m_extCheckReadableBtn->setChecked(false);
        return;
    }
    m_probeQueue = m_extBrowseMangas;
    m_probingReadable = true;
    m_probingActiveKey.clear();
    if (m_extCheckReadableBtn) {
        m_extCheckReadableBtn->setChecked(true);
        m_extCheckReadableBtn->setText(QStringLiteral("⏹ Checking..."));
    }
    pumpReadabilityProbe();
}

void MangaDeckWindow::pumpReadabilityProbe() {
    if (!m_probingReadable)
        return;
    if (m_probeQueue.isEmpty()) {
        m_probingReadable = false;
        m_probingActiveKey.clear();
        if (m_extCheckReadableBtn) {
            m_extCheckReadableBtn->setChecked(false);
            m_extCheckReadableBtn->setText(QStringLiteral("🔍 Check"));
        }
        int broken = 0;
        for (const auto &m : std::as_const(m_extBrowseMangas)) {
            if (m_brokenMangaKeys.contains(m.externalUniqueKey()))
                ++broken;
        }
        if (m_extMetaLabel) {
            m_extMetaLabel->setText(QStringLiteral("Checked %1 manga: %2 readable, %3 broken (marked red ✕).")
                                        .arg(m_extBrowseMangas.size())
                                        .arg(m_extBrowseMangas.size() - broken)
                                        .arg(broken));
        }
        return;
    }

    const KavitaSeries s = m_probeQueue.takeFirst();
    m_probingActiveKey = s.externalUniqueKey();
    if (m_extMetaLabel) {
        m_extMetaLabel->setText(QStringLiteral("Checking readable chapters (%1 remaining): %2")
                                    .arg(m_probeQueue.size() + 1)
                                    .arg(s.displayTitle()));
    }
    if (m_activeExtType == MangaLibraryType::Suwayomi)
        m_suwayomi->fetchMangaDetailAndChapters(s.suwayomiMangaId);
    else
        m_mangayomi->fetchMangaDetail(m_activeExtLibId, s.externalSourceId, s.externalUrl);
}

// ---------------------------------------------------------------------------
// DuoManga v3 Live DP-1 Panel Loupe & 1-Tap Cross-Source Migration
// ---------------------------------------------------------------------------

void MangaDeckWindow::syncLoupeWidget() {
    if (!m_loupeWidget || !m_stageWin || !m_stageWin->hasActiveChapter()) {
        if (m_loupeWidget)
            m_loupeWidget->clearPage();
        return;
    }
    const QImage img = m_stageWin->currentPageImage();
    if (img.isNull())
        return;
    const QVector<QRectF> panels = m_stageWin->currentPagePanels();
    m_loupeWidget->setPageData(m_stageWin->currentPage(), img, panels, m_stageWin->currentPanelIndex());
}

namespace {

double parseChapterNumberForMigration(const KavitaChapter &ch) {
    bool ok = false;
    const double direct = ch.number.trimmed().toDouble(&ok);
    if (ok && direct >= 0.0)
        return direct;
    static const QRegularExpression re(QStringLiteral("(?:ch(?:apter|\\.)?\\s*|#)(\\d+(?:\\.\\d+)?)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(ch.title);
    if (m.hasMatch())
        return m.captured(1).toDouble();
    static const QRegularExpression anyNum(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    const auto m2 = anyNum.match(ch.title);
    if (m2.hasMatch())
        return m2.captured(1).toDouble();
    return -1.0;
}

} // namespace

void MangaDeckWindow::triggerCrossSourceMigration() {
    if (!m_hasSelectedExtSeries)
        return;
    const QString title = m_selectedExtSeries.displayTitle().trimmed();
    if (title.isEmpty())
        return;

    m_migrateSourceSeries = m_selectedExtSeries;
    m_migrateCandidates.clear();
    m_migrateTargetChapterNum = -1.0;
    m_migrateTargetPageRead = 0;

    // Preserve highest read chapter progress (or currently selected chapter)
    int bestRow = -1;
    for (int i = 0; i < m_extChapters.size(); ++i) {
        if (m_extChapters[i].pagesRead > 0)
            bestRow = i;
    }
    if (bestRow < 0 && m_selectedExtChapterRow >= 0 && m_selectedExtChapterRow < m_extChapters.size())
        bestRow = m_selectedExtChapterRow;
    if (bestRow >= 0 && bestRow < m_extChapters.size()) {
        m_migrateTargetChapterNum = parseChapterNumberForMigration(m_extChapters[bestRow]);
        m_migrateTargetPageRead = m_extChapters[bestRow].pagesRead;
    }

    m_migrateSearching = true;
    m_migrateAwaitingDetail = false;
    setLoading(true);
    if (m_extMetaLabel)
        m_extMetaLabel->setText(QStringLiteral("Searching other installed extensions for \"%1\"…").arg(title));

    if (m_activeExtType == MangaLibraryType::MangayomiJs) {
        m_mangayomi->globalSearch(m_activeExtLibId, title);
    } else {
        m_migratePendingSuwayomi = 0;
        for (const auto &src : std::as_const(m_extSources)) {
            if (src.id != m_migrateSourceSeries.externalSourceId) {
                ++m_migratePendingSuwayomi;
                m_suwayomi->fetchSourceManga(src.id, QStringLiteral("SEARCH"), 1, title);
            }
        }
        if (m_migratePendingSuwayomi == 0) {
            m_migrateSearching = false;
            setLoading(false);
            presentMigrationCandidatesDialog();
        }
    }
}

void MangaDeckWindow::presentMigrationCandidatesDialog() {
    if (m_migrateCandidates.isEmpty()) {
        if (m_extMetaLabel) {
            m_extMetaLabel->setText(
                QStringLiteral("No alternate extension matches found for \"%1\". Install another extension first.")
                    .arg(m_migrateSourceSeries.displayTitle()));
        }
        return;
    }

    if (m_migrateSuppressDialog) {
        applyMigrationToTarget(m_migrateCandidates.first());
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Migrate Source"));
    dlg.setModal(true);
    dlg.resize(520, 360);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(14, 12, 14, 12);
    lay->setSpacing(8);

    auto *hdr = new QLabel(
        QStringLiteral("Migrate \"%1\" from %2 to:")
            .arg(m_migrateSourceSeries.displayTitle(),
                 m_migrateSourceSeries.externalSourceName.isEmpty()
                     ? m_migrateSourceSeries.externalSourceId
                     : m_migrateSourceSeries.externalSourceName),
        &dlg);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    hdr->setWordWrap(true);
    lay->addWidget(hdr);

    auto *list = new QListWidget(&dlg);
    duoshared::enableTouchScroll(list);
    for (const auto &cand : std::as_const(m_migrateCandidates)) {
        const QString srcName = cand.externalSourceName.isEmpty() ? cand.externalSourceId : cand.externalSourceName;
        list->addItem(QStringLiteral("%1  [%2]").arg(cand.displayTitle(), srcName));
    }
    list->setCurrentRow(0);
    lay->addWidget(list, 1);

    int pickedRow = -1;
    auto *btnRow = new QHBoxLayout();
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setMinimumHeight(40);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    auto *migBtn = new QPushButton(QStringLiteral("⇄ Migrate && Transfer Progress"), &dlg);
    migBtn->setObjectName(QStringLiteral("PrimaryButton"));
    migBtn->setMinimumHeight(40);
    connect(migBtn, &QPushButton::clicked, &dlg, [&]() {
        pickedRow = list->currentRow();
        dlg.accept();
    });
    btnRow->addWidget(cancelBtn, 1);
    btnRow->addWidget(migBtn, 2);
    lay->addLayout(btnRow);

    if (dlg.exec() == QDialog::Accepted && pickedRow >= 0 && pickedRow < m_migrateCandidates.size()) {
        applyMigrationToTarget(m_migrateCandidates.at(pickedRow));
    }
}

void MangaDeckWindow::applyMigrationToTarget(const KavitaSeries &target) {
    m_migrateChosenTarget = target;
    m_migrateAwaitingDetail = true;
    setLoading(true);
    if (m_extMetaLabel) {
        m_extMetaLabel->setText(QStringLiteral("Migrating to %1…")
                                    .arg(target.externalSourceName.isEmpty() ? target.externalSourceId
                                                                             : target.externalSourceName));
    }
    if (m_activeExtType == MangaLibraryType::Suwayomi)
        m_suwayomi->fetchMangaDetailAndChapters(target.suwayomiMangaId);
    else
        m_mangayomi->fetchMangaDetail(m_activeExtLibId, target.externalSourceId, target.externalUrl);
}

void MangaDeckWindow::finalizeMigrationWithChapters(const KavitaSeries &series, QVector<KavitaChapter> chapters) {
    KavitaSeries migrated = series;
    if (migrated.externalSourceName.isEmpty())
        migrated.externalSourceName = m_migrateChosenTarget.externalSourceName;
    if (migrated.name.isEmpty())
        migrated.name = m_migrateChosenTarget.displayTitle();

    // Fuzzy-match chapter number & transfer reading progress cleanly
    int matchedRow = 0;
    double bestDiff = 1e9;
    if (m_migrateTargetChapterNum >= 0.0 && !chapters.isEmpty()) {
        for (int i = 0; i < chapters.size(); ++i) {
            const double num = parseChapterNumberForMigration(chapters[i]);
            if (num >= 0.0) {
                const double diff = std::fabs(num - m_migrateTargetChapterNum);
                if (diff < bestDiff) {
                    bestDiff = diff;
                    matchedRow = i;
                }
            }
        }
        // Mark preceding chapters as read and transfer page progress onto matched chapter
        for (int i = 0; i < matchedRow; ++i) {
            chapters[i].pagesRead = std::max(1, chapters[i].pages);
            if (m_activeExtType == MangaLibraryType::Suwayomi && chapters[i].suwayomiChapterId > 0)
                m_suwayomi->saveChapterProgress(chapters[i].suwayomiChapterId, chapters[i].pagesRead, true);
        }
        if (matchedRow >= 0 && matchedRow < chapters.size()) {
            chapters[matchedRow].pagesRead = std::max(chapters[matchedRow].pagesRead, m_migrateTargetPageRead);
            if (m_activeExtType == MangaLibraryType::Suwayomi && chapters[matchedRow].suwayomiChapterId > 0) {
                m_suwayomi->saveChapterProgress(chapters[matchedRow].suwayomiChapterId,
                                                chapters[matchedRow].pagesRead,
                                                false);
            }
        }
    }

    // Transfer library membership from old source to new source
    const bool wasInLibrary = m_migrateSourceSeries.inLibrary;
    migrated.inLibrary = true;
    if (m_activeExtType == MangaLibraryType::MangayomiJs) {
        if (wasInLibrary)
            KavitaConfigStore::removeJsManga(m_activeExtLibId, m_migrateSourceSeries.externalUniqueKey());
        KavitaConfigStore::saveJsManga(m_activeExtLibId, migrated);
        refreshJsSavedLibrary();
    } else if (m_activeExtType == MangaLibraryType::Suwayomi) {
        if (wasInLibrary && m_migrateSourceSeries.suwayomiMangaId > 0)
            m_suwayomi->setMangaInLibrary(m_migrateSourceSeries.suwayomiMangaId, false);
        if (migrated.suwayomiMangaId > 0)
            m_suwayomi->setMangaInLibrary(migrated.suwayomiMangaId, true);
    }

    m_selectedExtSeries = migrated;
    m_hasSelectedExtSeries = true;
    m_extChapters = chapters;
    m_selectedExtChapterRow = std::clamp(matchedRow, 0, std::max(0, static_cast<int>(m_extChapters.size()) - 1));
    rebuildExtChaptersList();
    if (!m_extChapters.isEmpty() && m_extChaptersList)
        m_extChaptersList->setCurrentRow(m_selectedExtChapterRow);

    m_extTitleLabel->setText(migrated.displayTitle());
    const QString matchedLabel = (!m_extChapters.isEmpty() && m_selectedExtChapterRow < m_extChapters.size())
                                     ? m_extChapters[m_selectedExtChapterRow].displayTitle()
                                     : QStringLiteral("Ch. 1");
    m_extMetaLabel->setText(QStringLiteral("✓ Migrated to %1 · matched %2 (%3 chapters)")
                                .arg(migrated.externalSourceName.isEmpty() ? migrated.externalSourceId
                                                                           : migrated.externalSourceName,
                                     matchedLabel)
                                .arg(m_extChapters.size()));
    m_extReadBtn->setEnabled(!m_extChapters.isEmpty());
    m_extSaveLibBtn->setEnabled(true);
    m_extSaveLibBtn->setText(QStringLiteral("✓ In Library"));
    if (m_extMigrateBtn)
        m_extMigrateBtn->setEnabled(true);
    m_extDownloadBtn->setEnabled(!m_extChapters.isEmpty());
    if (m_extDownloadAllBtn)
        m_extDownloadAllBtn->setEnabled(!m_extChapters.isEmpty());
}

} // namespace duomanga
