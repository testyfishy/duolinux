#include "duoread_app.h"
#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duoread {

namespace {

constexpr int kListCoverW = 44;
constexpr int kListCoverH = 64;
constexpr int kStageCoverW = 196;
constexpr int kStageCoverH = 280;

QString formatBookListLine(const CalibreBook &b) {
    if (b.isSubsection) {
        return b.displayTitle() + QLatin1Char('\n') +
               (b.summary.isEmpty() ? QStringLiteral("OPDS Shelf / Sub-Catalog →") : b.summary.left(90));
    }
    QStringList meta;
    if (!b.author.isEmpty())
        meta.append(b.author);
    if (b.isDownloadedOffline)
        meta.append(QStringLiteral("[Offline]"));
    if (b.isRead)
        meta.append(QStringLiteral("[Read]"));
    else if (b.lastChapter > 0)
        meta.append(QStringLiteral("Ch %1").arg(b.lastChapter + 1));
    return meta.isEmpty() ? b.displayTitle() : (b.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

} // namespace

// ---------------------------------------------------------------------------
// ReadStageWindow (Top Screen DSI-1 1200x675)
// ---------------------------------------------------------------------------

ReadStageWindow::ReadStageWindow(CalibreClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoRead Reader"));

    const CalibreConfig cfg = m_client ? m_client->config() : CalibreConfigStore::loadConfig();
    m_readerTheme = parseReaderTheme(cfg.readerTheme);
    m_fontSizePx = cfg.fontSizePx;
    m_lineHeightPct = cfg.lineHeightPct;

    buildUi();
    applyAppTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client)
        connect(m_client, &CalibreClient::coverReady, this, &ReadStageWindow::onCoverReady);
}

void ReadStageWindow::buildUi() {
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_stack = new QStackedWidget(this);
    rootLay->addWidget(m_stack);

    // Page 0: Welcome / Book Preview
    auto *idlePage = new QWidget(this);
    idlePage->setObjectName(QStringLiteral("DuoRoot"));
    auto *idleLay = new QHBoxLayout(idlePage);
    idleLay->setContentsMargins(56, 48, 56, 48);
    idleLay->setSpacing(34);

    m_idleCoverLabel = new QLabel(idlePage);
    m_idleCoverLabel->setFixedSize(kStageCoverW, kStageCoverH);
    m_idleCoverLabel->setAlignment(Qt::AlignCenter);
    m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    idleLay->addWidget(m_idleCoverLabel, 0, Qt::AlignVCenter);

    auto *infoCol = new QVBoxLayout();
    infoCol->setSpacing(12);
    auto *kicker = new QLabel(QStringLiteral("DUOREAD  ·  CALIBRE-WEB & EPUB"), idlePage);
    kicker->setObjectName(QStringLiteral("AccentText"));

    m_idleTitleLabel = new QLabel(QStringLiteral("Ready for Reading"), idlePage);
    m_idleTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleAuthorLabel = new QLabel(QStringLiteral("Connect to Calibre-Web OPDS or open an offline EPUB on the bottom screen."), idlePage);
    m_idleAuthorLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleAuthorLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(QStringLiteral("Scroll: Single selectable analog stick · Chapters: L1/R1/L2/R2 or large bottom buttons"), idlePage);
    m_idleMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleMetaLabel->setWordWrap(true);

    infoCol->addStretch(1);
    infoCol->addWidget(kicker);
    infoCol->addWidget(m_idleTitleLabel);
    infoCol->addWidget(m_idleAuthorLabel);
    infoCol->addWidget(m_idleMetaLabel);
    infoCol->addStretch(1);
    idleLay->addLayout(infoCol, 1);
    m_stack->addWidget(idlePage);

    // Page 1: Clean Book Reader Canvas
    auto *readerPage = new QWidget(this);
    auto *rLay = new QVBoxLayout(readerPage);
    rLay->setContentsMargins(0, 0, 0, 0);
    rLay->setSpacing(0);

    m_textBrowser = new QTextBrowser(readerPage);
    m_textBrowser->setObjectName(QStringLiteral("DuoReaderCanvas"));
    m_textBrowser->setOpenLinks(false);
    m_textBrowser->setReadOnly(true);
    m_textBrowser->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
    m_textBrowser->setFrameShape(QFrame::NoFrame);
    m_textBrowser->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(m_textBrowser->viewport(), QScroller::LeftMouseButtonGesture);
    if (QScroller *sc = QScroller::scroller(m_textBrowser->viewport())) {
        QScrollerProperties props = sc->scrollerProperties();
        props.setScrollMetric(QScrollerProperties::AxisLockThreshold, 0.85);
        props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                              QVariant::fromValue(QScrollerProperties::OvershootAlwaysOff));
        props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy,
                              QVariant::fromValue(QScrollerProperties::OvershootAlwaysOff));
        props.setScrollMetric(QScrollerProperties::DecelerationFactor, 0.22);
        sc->setScrollerProperties(props);
    }
    rLay->addWidget(m_textBrowser, 1);

    m_hudPill = new QLabel(readerPage);
    m_hudPill->setObjectName(QStringLiteral("UserPill"));
    m_hudPill->setAlignment(Qt::AlignCenter);
    m_hudPill->setFixedHeight(36);
    rLay->addWidget(m_hudPill);

    m_stack->addWidget(readerPage);

    // Page 2: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoRead, this);
    m_stack->addWidget(m_oskDockHost);

    // Right-edge DSI-1-only brightness swipe without interfering with vertical text reading
    const QColor readAccent(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex);
    m_brightnessGesture = new duoshared::DuoStageGestureFilter(
        this, m_textBrowser->viewport(), duoshared::DuoStageGestureFilter::Mode::RightEdgeOnly, this);
    m_brightnessGesture->setAccentColor(readAccent);
    m_brightnessGesture->setEnabledCallback([this]() {
        return m_stack && m_stack->currentIndex() == 1 && hasOpenDocument();
    });

    m_scrubOverlay = new duoshared::DuoScrubOverlay(this);
    m_scrubOverlay->setAccentColor(readAccent);

    m_scrollEmitTimer = new QTimer(this);
    m_scrollEmitTimer->setSingleShot(true);
    m_scrollEmitTimer->setInterval(120);
    connect(m_scrollEmitTimer, &QTimer::timeout, this, [this]() {
        if (hasOpenDocument())
            Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, currentScrollRatio());
    });
    connect(m_textBrowser->verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        updateHudPill();
        if (hasOpenDocument())
            m_scrollEmitTimer->start();
    });

    m_stack->setCurrentIndex(0);
}

void ReadStageWindow::applyAppTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRead));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
    if (hasOpenDocument())
        renderCurrentChapter();
}

void ReadStageWindow::showBookIdle(const CalibreBook &book) {
    m_book = book;
    m_preMirrorPage = 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(0);

    m_idleTitleLabel->setText(book.displayTitle());
    m_idleAuthorLabel->setText(book.author.isEmpty() ? QStringLiteral("Calibre-Web Ebook") : book.author);
    QStringList flags;
    if (book.isDownloadedOffline) flags.append(QStringLiteral("Offline Ready"));
    if (book.isRead) flags.append(QStringLiteral("Marked Read"));
    if (book.lastChapter > 0) flags.append(QStringLiteral("Resume Ch %1").arg(book.lastChapter + 1));
    m_idleMetaLabel->setText(flags.isEmpty() ? QStringLiteral("Tap Open & Read on the bottom deck") : flags.join(QStringLiteral(" · ")));

    m_expectedCoverKey = book.uniqueKey();
    if (m_client && !book.coverUrl.isEmpty()) {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
        m_client->requestCover(book.uniqueKey(), book.coverUrl);
    } else {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    }
}

void ReadStageWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedCoverKey && !pixmap.isNull())
        m_idleCoverLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, QSize(kStageCoverW, kStageCoverH), 14));
}

void ReadStageWindow::openDocument(const CalibreBook &book, const EpubDocument &doc, int chapterIdx, double scrollRatio) {
    m_book = book;
    m_doc = doc;
    m_chapterIdx = std::clamp(chapterIdx, 0, std::max(0, static_cast<int>(m_doc.chapters.size()) - 1));
    m_pendingScrollRatio = std::clamp(scrollRatio, 0.0, 1.0);
    m_preMirrorPage = 1;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(1);
    renderCurrentChapter();
}

void ReadStageWindow::closeDocument() {
    hideChapterScrub();
    if (hasOpenDocument()) {
        if (m_scrollEmitTimer)
            m_scrollEmitTimer->stop();
        Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, currentScrollRatio());
    }
    m_doc = EpubDocument{};
    m_chapterIdx = 0;
    m_preMirrorPage = 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(0);
}

void ReadStageWindow::goToChapter(int chapterIdx, double scrollRatio) {
    if (!hasOpenDocument())
        return;
    m_chapterIdx = std::clamp(chapterIdx, 0, static_cast<int>(m_doc.chapters.size()) - 1);
    m_pendingScrollRatio = std::clamp(scrollRatio, 0.0, 1.0);
    renderCurrentChapter();
    Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, m_pendingScrollRatio);
}

void ReadStageWindow::stepChapter(int delta) {
    if (!hasOpenDocument() || delta == 0)
        return;
    const int next = std::clamp(m_chapterIdx + delta, 0, static_cast<int>(m_doc.chapters.size()) - 1);
    if (next != m_chapterIdx)
        goToChapter(next, 0.0);
}

void ReadStageWindow::scrollVertical(int deltaPixels) {
    if (!hasOpenDocument() || deltaPixels == 0)
        return;
    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    vb->setValue(std::clamp(vb->value() + deltaPixels, vb->minimum(), vb->maximum()));
}

double ReadStageWindow::currentScrollRatio() const {
    if (!m_textBrowser)
        return 0.0;
    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    if (vb->maximum() <= 0)
        return 0.0;
    return static_cast<double>(vb->value()) / static_cast<double>(vb->maximum());
}

QString ReadStageWindow::currentChapterTitle() const {
    if (!hasOpenDocument())
        return {};
    return m_doc.chapters.at(m_chapterIdx).title;
}

QString ReadStageWindow::chapterTitleAt(int chapterIdx) const {
    if (!hasOpenDocument() || chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return {};
    return m_doc.chapters.at(chapterIdx).title;
}

void ReadStageWindow::showChapterScrub(int chapterIdx) {
    if (!m_scrubOverlay || !hasOpenDocument())
        return;
    const int tot = std::max(1, static_cast<int>(m_doc.chapters.size()));
    const int idx = std::clamp(chapterIdx, 0, tot - 1);
    const double ratio = (tot > 1) ? static_cast<double>(idx) / static_cast<double>(tot - 1) : 1.0;
    const QString chTitle = chapterTitleAt(idx);
    m_scrubOverlay->showLabel(
        QStringLiteral("Ch %1 / %2").arg(idx + 1).arg(tot),
        chTitle.isEmpty() ? m_doc.title : chTitle,
        ratio);
}

void ReadStageWindow::hideChapterScrub() {
    if (m_scrubOverlay)
        m_scrubOverlay->hideOverlay();
}

void ReadStageWindow::setReaderAppearance(ReaderTheme theme, int fontSizePx, int lineHeightPct) {
    const double ratio = currentScrollRatio();
    m_readerTheme = theme;
    m_fontSizePx = std::clamp(fontSizePx, 16, 36);
    m_lineHeightPct = std::clamp(lineHeightPct, 125, 200);
    if (hasOpenDocument()) {
        m_pendingScrollRatio = ratio;
        renderCurrentChapter();
    }
}

void ReadStageWindow::renderCurrentChapter() {
    if (!hasOpenDocument())
        return;
    const EpubChapter &ch = m_doc.chapters.at(m_chapterIdx);
    const QString html = EpubReader::renderChapterHtml(ch, m_doc, m_readerTheme, m_fontSizePx, m_lineHeightPct);
    const QString bg = (m_readerTheme == ReaderTheme::Sepia)
                           ? QStringLiteral("#F4ECD8")
                           : ((m_readerTheme == ReaderTheme::Paper)
                                  ? QStringLiteral("#FAF9F6")
                                  : ((m_readerTheme == ReaderTheme::Midnight)
                                         ? QStringLiteral("#0D1117")
                                         : QStringLiteral("#000000")));
    m_textBrowser->setStyleSheet(QStringLiteral("QTextBrowser { background-color: %1; border: none; }").arg(bg));
    m_textBrowser->setHtml(html);
    QTimer::singleShot(0, this, &ReadStageWindow::applyPendingScroll);
    updateHudPill();
}

void ReadStageWindow::applyPendingScroll() {
    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    const int target = qRound(std::clamp(m_pendingScrollRatio, 0.0, 1.0) * std::max(0, vb->maximum()));
    vb->setValue(target);
    updateHudPill();
}

void ReadStageWindow::updateHudPill() {
    if (!hasOpenDocument()) {
        m_hudPill->clear();
        return;
    }
    const int pct = qRound(currentScrollRatio() * 100.0);
    m_hudPill->setText(QStringLiteral("%1  ·  Ch %2 / %3 (%4)  ·  %5%")
                           .arg(m_doc.title)
                           .arg(m_chapterIdx + 1)
                           .arg(m_doc.chapters.size())
                           .arg(currentChapterTitle())
                           .arg(pct));
}

void ReadStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !m_stack || !deckContent)
        return;
    if (m_stack->currentIndex() != 2)
        m_preMirrorPage = m_stack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_stack->setCurrentIndex(2);
}

void ReadStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost || !m_stack)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_stack->currentIndex() == 2)
        m_stack->setCurrentIndex(hasOpenDocument() ? 1 : m_preMirrorPage);
}

bool ReadStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

// ---------------------------------------------------------------------------
// ReadDeckWindow (Bottom Screen DP-1 800x600)
// ---------------------------------------------------------------------------

ReadDeckWindow::ReadDeckWindow(CalibreClient *client, ReadStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoRead Deck"));

    m_cfg = m_client ? m_client->config() : CalibreConfigStore::loadConfig();
    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));

    m_oskWatcher = new duoshared::DuoOskWatcher(this);
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskUiState();
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (auto *le = qobject_cast<QLineEdit *>(now)) {
            if (isAncestorOf(le))
                m_activeInput = le;
        }
        if (m_oskWatcher && m_oskWatcher->isKeyboardOpen())
            syncOskUiState();
    });
    for (QLineEdit *le : {m_serverEdit, m_userEdit, m_passEdit, m_searchEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable()) {
        for (QPushButton *b : {m_step0OskBtn, m_step1OskBtn, m_searchOskBtn}) {
            if (b)
                b->hide();
        }
    }

    m_gamepad = new duoshared::DuoGamepad(this);
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button b) {
        onGamepadButton(static_cast<int>(b));
    });
    connect(m_gamepad, &duoshared::DuoGamepad::axesUpdated, this,
            [this](float lx, float ly, float rx, float ry, float, float) {
                m_lx = lx;
                m_ly = ly;
                m_rx = rx;
                m_ry = ry;
            });

    m_stickTimer = new QTimer(this);
    m_stickTimer->setInterval(20);
    connect(m_stickTimer, &QTimer::timeout, this, &ReadDeckWindow::onStickTick);
    m_stickTimer->start();

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(15000);
    connect(m_telemetryTimer, &QTimer::timeout, this, [this]() {
        if (m_headerBar) {
            m_headerBar->setUserText(duoshared::readDeviceTelemetry(
                {m_cfg.username.isEmpty() ? QStringLiteral("DuoRead") : m_cfg.username,
                 m_lastDualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
        }
        if (m_dimOverlay && m_dimOverlay->isVisible())
            updateDimDetails();
    });
    m_telemetryTimer->start();

    if (m_client) {
        connect(m_client, &CalibreClient::serverProbed, this, &ReadDeckWindow::onServerProbed);
        connect(m_client, &CalibreClient::authenticated, this, &ReadDeckWindow::onAuthenticated);
        connect(m_client, &CalibreClient::feedLoaded, this, &ReadDeckWindow::onFeedLoaded);
        connect(m_client, &CalibreClient::bookDownloadFinished, this, &ReadDeckWindow::onBookDownloadFinished);
        connect(m_client, &CalibreClient::coverReady, this, &ReadDeckWindow::onCoverReady);
        connect(m_client, &CalibreClient::readStatusSynced, this, &ReadDeckWindow::onReadStatusSynced);
    }
    if (m_stage) {
        connect(m_stage, &ReadStageWindow::readingPositionChanged, this, &ReadDeckWindow::onStagePositionChanged);
    }

    updateSettingsLabels();
}

void ReadDeckWindow::buildUi() {
    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(0, 0, 0, 0);
    m_outerLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoRead"), this);
    m_oskPlaceholder->hide();
    m_outerLayout->addWidget(m_oskPlaceholder);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createMainPage());
    m_outerLayout->addWidget(m_rootStack, 1);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, m_dimOverlay, &QWidget::hide);
}

QWidget *ReadDeckWindow::createLoginPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 18, 24, 18);
    lay->setSpacing(12);

    auto *hdrRow = new QHBoxLayout();
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoRead));
    auto *titleLbl = new QLabel(QStringLiteral("DuoRead  ·  Calibre-Web"), page);
    titleLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumHeight(46);
    connect(quitBtn, &QPushButton::clicked, this, &ReadDeckWindow::quitRequested);
    hdrRow->addWidget(iconLbl);
    hdrRow->addWidget(titleLbl, 1);
    hdrRow->addWidget(quitBtn);
    lay->addLayout(hdrRow);

    m_loginStepStack = new QStackedWidget(page);
    lay->addWidget(m_loginStepStack, 1);

    // Step 0: Server URL ONLY (auto HTTP/HTTPS probe)
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 18, 20, 18);
    s0Lay->setSpacing(12);

    auto *s0Title = new QLabel(QStringLiteral("Step 1 of 2  ·  Enter Calibre-Web Server Address"), step0);
    s0Title->setObjectName(QStringLiteral("SectionHeading"));
    auto *s0Hint = new QLabel(QStringLiteral("Enter host:port or domain (HTTP and HTTPS are probed automatically)."), step0);
    s0Hint->setObjectName(QStringLiteral("SecondaryText"));
    s0Hint->setWordWrap(true);

    m_serverEdit = new QLineEdit(step0);
    m_serverEdit->setPlaceholderText(QStringLiteral("calibre.local:8083 or books.example.com"));
    m_serverEdit->setText(m_cfg.serverUrl);
    m_serverEdit->setMinimumHeight(48);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &ReadDeckWindow::onProbeClicked);

    m_selfSignedCheck = new QCheckBox(QStringLiteral("Allow self-signed HTTPS certificates"), step0);
    m_selfSignedCheck->setChecked(m_cfg.allowSelfSignedSsl);
    connect(m_selfSignedCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.allowSelfSignedSsl = on;
        if (m_settingsSslCheck && m_settingsSslCheck->isChecked() != on) {
            QSignalBlocker b(m_settingsSslCheck);
            m_settingsSslCheck->setChecked(on);
        }
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_client)
            m_client->setConfig(m_cfg);
    });

    m_probeStatusLabel = new QLabel(step0);
    m_probeStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_probeStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Check Server →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_probeBtn->setMinimumHeight(50);
    connect(m_probeBtn, &QPushButton::clicked, this, &ReadDeckWindow::onProbeClicked);

    auto *offlineEnterBtn = new QPushButton(QStringLiteral("Offline Library"), step0);
    offlineEnterBtn->setMinimumHeight(50);
    connect(offlineEnterBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
        m_catOfflineBtn->click();
    });

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), step0);
    m_step0OskBtn->setMinimumSize(54, 50);
    connect(m_step0OskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_serverEdit;
        m_serverEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    s0Btns->addWidget(m_probeBtn, 1);
    s0Btns->addWidget(offlineEnterBtn);
    s0Btns->addWidget(m_step0OskBtn);

    s0Lay->addWidget(s0Title);
    s0Lay->addWidget(s0Hint);
    s0Lay->addWidget(m_serverEdit);
    s0Lay->addWidget(m_selfSignedCheck);
    s0Lay->addWidget(m_probeStatusLabel);
    s0Lay->addStretch(1);
    s0Lay->addLayout(s0Btns);
    m_loginStepStack->addWidget(step0);

    // Step 1: Username & Password
    auto *step1 = new QFrame(page);
    step1->setObjectName(QStringLiteral("CardFrame"));
    auto *s1Lay = new QVBoxLayout(step1);
    s1Lay->setContentsMargins(20, 16, 20, 16);
    s1Lay->setSpacing(10);

    auto *s1Top = new QHBoxLayout();
    auto *backBtn = new QPushButton(QStringLiteral("← Back"), step1);
    backBtn->setMinimumHeight(44);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        m_loginStepStack->setCurrentIndex(0);
        syncOskUiState();
    });
    m_step1ServerLabel = new QLabel(step1);
    m_step1ServerLabel->setObjectName(QStringLiteral("AccentText"));
    s1Top->addWidget(backBtn);
    s1Top->addWidget(m_step1ServerLabel, 1);

    m_userEdit = new QLineEdit(step1);
    m_userEdit->setPlaceholderText(QStringLiteral("Username (leave blank for anonymous OPDS)"));
    m_userEdit->setText(m_cfg.username);
    m_userEdit->setMinimumHeight(46);

    m_passEdit = new QLineEdit(step1);
    m_passEdit->setPlaceholderText(QStringLiteral("Password"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    m_passEdit->setText(m_cfg.password);
    m_passEdit->setMinimumHeight(46);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &ReadDeckWindow::onSignInClicked);

    auto *s1Btns = new QHBoxLayout();
    m_signInBtn = new QPushButton(QStringLiteral("Sign In / Open Library"), step1);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_signInBtn->setMinimumHeight(50);
    connect(m_signInBtn, &QPushButton::clicked, this, &ReadDeckWindow::onSignInClicked);

    m_step1OskBtn = new QPushButton(QStringLiteral("⌨"), step1);
    m_step1OskBtn->setMinimumSize(54, 50);
    connect(m_step1OskBtn, &QPushButton::clicked, this, [this]() {
        if (!m_activeInput || (m_activeInput != m_userEdit && m_activeInput != m_passEdit))
            m_activeInput = m_userEdit;
        m_activeInput->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    s1Btns->addWidget(m_signInBtn, 1);
    s1Btns->addWidget(m_step1OskBtn);

    s1Lay->addLayout(s1Top);
    s1Lay->addWidget(m_userEdit);
    s1Lay->addWidget(m_passEdit);
    s1Lay->addStretch(1);
    s1Lay->addLayout(s1Btns);
    m_loginStepStack->addWidget(step1);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);

    m_loginStepStack->setCurrentIndex(0);
    return page;
}

QWidget *ReadDeckWindow::createMainPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(12, 8, 12, 10);
    lay->setSpacing(8);

    m_headerBar = new duoshared::DuoHeaderBar(page);
    m_headerBar->addTab(TabReader, QStringLiteral("Reader"));
    m_headerBar->addTab(TabLibrary, QStringLiteral("Library"));
    m_headerBar->addTab(TabSettings, QStringLiteral("Settings"));
    m_headerBar->setActiveTab(TabLibrary);

    connect(m_headerBar, &duoshared::DuoHeaderBar::tabSelected, this, &ReadDeckWindow::switchTab);
    connect(m_headerBar, &duoshared::DuoHeaderBar::themeToggleClicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_cfg.themeMode);
        const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
        m_cfg.themeMode = duoshared::themeModeKey(next);
        CalibreConfigStore::saveConfig(m_cfg);
        applyTheme(next);
    });
    connect(m_headerBar, &duoshared::DuoHeaderBar::quitClicked, this, &ReadDeckWindow::quitRequested);
    lay->addWidget(m_headerBar);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    m_tabStack = new QStackedWidget(page);
    m_tabStack->addWidget(createReaderTab());
    m_tabStack->addWidget(createLibraryTab());
    m_tabStack->addWidget(createSettingsTab());
    lay->addWidget(m_tabStack, 1);
    m_tabStack->setCurrentIndex(TabLibrary);
    return page;
}

QWidget *ReadDeckWindow::createReaderTab() {
    auto *tab = new QWidget(this);
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(10);

    // Header Info + Quick Actions
    auto *infoCard = new QFrame(tab);
    infoCard->setObjectName(QStringLiteral("CardFrame"));
    auto *iLay = new QVBoxLayout(infoCard);
    iLay->setContentsMargins(14, 10, 14, 10);
    iLay->setSpacing(6);

    m_readerBookTitle = new QLabel(QStringLiteral("No Book Opened"), infoCard);
    m_readerBookTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_readerChapterMeta = new QLabel(QStringLiteral("Select a book from Library to begin reading."), infoCard);
    m_readerChapterMeta->setObjectName(QStringLiteral("SecondaryText"));

    auto *toolsRow = new QHBoxLayout();
    toolsRow->setSpacing(8);

    m_addBookmarkBtn = new QPushButton(QStringLiteral("+ Bookmark"), infoCard);
    m_addBookmarkBtn->setMinimumHeight(46);
    connect(m_addBookmarkBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage || !m_stage->hasOpenDocument())
            return;
        ReadBookmark bm;
        bm.id = QStringLiteral("bm_%1_%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(m_stage->currentChapterIndex());
        bm.bookKey = m_currentBook.uniqueKey();
        bm.chapterIndex = m_stage->currentChapterIndex();
        bm.chapterTitle = m_stage->currentChapterTitle();
        bm.scrollRatio = m_stage->currentScrollRatio();
        bm.note = QStringLiteral("Ch %1 · %2%").arg(bm.chapterIndex + 1).arg(qRound(bm.scrollRatio * 100.0));
        bm.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
        CalibreConfigStore::addBookmark(bm);
        refreshBookmarksList();
    });

    m_markReadBtn = new QPushButton(QStringLiteral("Mark Read"), infoCard);
    m_markReadBtn->setCheckable(true);
    m_markReadBtn->setMinimumHeight(46);
    connect(m_markReadBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage || !m_stage->hasOpenDocument())
            return;
        m_currentBook.isRead = !m_currentBook.isRead;
        m_client->toggleReadStatus(m_currentBook, m_currentBook.isRead);
        syncLocalBookEntry(m_currentBook);
        updateReaderDeckLabels();
    });

    m_fontDecBtn = new QPushButton(QStringLiteral("A-"), infoCard);
    m_fontDecBtn->setMinimumHeight(46);
    m_fontDecBtn->setMaximumWidth(64);
    connect(m_fontDecBtn, &QPushButton::clicked, this, [this]() {
        m_fontSizeSlider->setValue(std::max(16, m_cfg.fontSizePx - 2));
    });

    m_fontIncBtn = new QPushButton(QStringLiteral("A+"), infoCard);
    m_fontIncBtn->setMinimumHeight(46);
    m_fontIncBtn->setMaximumWidth(64);
    connect(m_fontIncBtn, &QPushButton::clicked, this, [this]() {
        m_fontSizeSlider->setValue(std::min(36, m_cfg.fontSizePx + 2));
    });

    m_offlineBtn = new QPushButton(QStringLiteral("Save Offline"), infoCard);
    m_offlineBtn->setMinimumHeight(46);
    connect(m_offlineBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage || !m_stage->hasOpenDocument())
            return;
        if (m_currentBook.isDownloadedOffline) {
            if (!m_currentBook.downloadUrl.isEmpty() || !m_currentBook.offlineEpubPath.isEmpty()) {
                CalibreConfigStore::removeOfflineBook(m_currentBook.uniqueKey());
                m_client->refreshOfflineIndex();
                m_currentBook.isDownloadedOffline = false;
                updateReaderDeckLabels();
            }
        } else if (!m_currentBook.downloadUrl.isEmpty()) {
            m_client->downloadBook(m_currentBook, false);
        }
    });

    m_dimBtn = new QPushButton(QStringLiteral("Dim"), infoCard);
    m_dimBtn->setMinimumHeight(46);
    m_dimBtn->setMaximumWidth(74);
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        updateDimDetails();
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
    });

    auto *closeBookBtn = new QPushButton(QStringLiteral("Close"), infoCard);
    closeBookBtn->setObjectName(QStringLiteral("DangerButton"));
    closeBookBtn->setMinimumHeight(46);
    connect(closeBookBtn, &QPushButton::clicked, this, [this]() {
        if (m_dimOverlay && m_dimOverlay->isVisible())
            m_dimOverlay->hide();
        if (m_stage)
            m_stage->closeDocument();
        syncLocalBookEntry(m_currentBook);
        if (m_stage && !m_selectedBook.title.isEmpty() && !m_selectedBook.isSubsection)
            m_stage->showBookIdle(m_selectedBook);
        updateReaderDeckLabels();
        switchTab(TabLibrary);
    });

    toolsRow->addWidget(m_addBookmarkBtn);
    toolsRow->addWidget(m_markReadBtn);
    toolsRow->addWidget(m_offlineBtn);
    toolsRow->addWidget(m_fontDecBtn);
    toolsRow->addWidget(m_fontIncBtn);
    toolsRow->addWidget(m_dimBtn);
    toolsRow->addWidget(closeBookBtn);

    iLay->addWidget(m_readerBookTitle);
    iLay->addWidget(m_readerChapterMeta);
    iLay->addLayout(toolsRow);
    lay->addWidget(infoCard);

    // Extra-Large Touch Chapter Skip Buttons
    auto *bigNavRow = new QHBoxLayout();
    bigNavRow->setSpacing(12);

    QFont bigNavFont;
    bigNavFont.setPixelSize(17);
    bigNavFont.setBold(true);

    m_prevChapterBigBtn = new QPushButton(QStringLiteral("◀   PREVIOUS CHAPTER\n(L1 / L2)"), tab);
    m_prevChapterBigBtn->setMinimumHeight(96);
    m_prevChapterBigBtn->setFont(bigNavFont);
    connect(m_prevChapterBigBtn, &QPushButton::clicked, this, [this]() {
        if (m_stage) m_stage->stepChapter(-1);
        updateReaderDeckLabels();
    });

    m_nextChapterBigBtn = new QPushButton(QStringLiteral("NEXT CHAPTER   ▶\n(R1 / R2)"), tab);
    m_nextChapterBigBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_nextChapterBigBtn->setMinimumHeight(96);
    m_nextChapterBigBtn->setFont(bigNavFont);
    connect(m_nextChapterBigBtn, &QPushButton::clicked, this, [this]() {
        if (m_stage) m_stage->stepChapter(+1);
        updateReaderDeckLabels();
    });

    bigNavRow->addWidget(m_prevChapterBigBtn, 1);
    bigNavRow->addWidget(m_nextChapterBigBtn, 1);
    lay->addLayout(bigNavRow);

    // Chapter Scrub Slider with live preview
    m_chapterSlider = new duoshared::TouchSlider(Qt::Horizontal, tab);
    m_chapterSlider->setRange(0, 0);
    connect(m_chapterSlider, &QSlider::sliderPressed, this, [this]() {
        if (m_stage && m_stage->hasOpenDocument())
            m_stage->showChapterScrub(m_chapterSlider->value());
    });
    connect(m_chapterSlider, &QSlider::sliderMoved, this, [this](int val) {
        if (m_stage && m_stage->chapterCount() > 0) {
            m_readerChapterMeta->setText(
                QStringLiteral("Chapter %1 / %2 (release to jump)")
                    .arg(val + 1)
                    .arg(m_stage->chapterCount()));
            m_stage->showChapterScrub(val);
        }
    });
    connect(m_chapterSlider, &QSlider::sliderReleased, this, [this]() {
        if (m_stage) {
            m_stage->hideChapterScrub();
            m_stage->goToChapter(m_chapterSlider->value(), 0.0);
        }
        updateReaderDeckLabels();
    });
    lay->addWidget(m_chapterSlider);

    // Bookmarks List
    auto *bmRow = new QHBoxLayout();
    auto *bmHdr = new QLabel(QStringLiteral("Bookmarks (tap to jump)"), tab);
    bmHdr->setObjectName(QStringLiteral("SecondaryText"));
    m_removeBookmarkBtn = new QPushButton(QStringLiteral("Delete Bookmark"), tab);
    m_removeBookmarkBtn->setMinimumHeight(44);
    connect(m_removeBookmarkBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_bookmarksList->currentRow();
        if (row >= 0 && row < m_bookmarks.size()) {
            CalibreConfigStore::removeBookmark(m_bookmarks.at(row).id);
            refreshBookmarksList();
        }
    });
    bmRow->addWidget(bmHdr, 1);
    bmRow->addWidget(m_removeBookmarkBtn);
    lay->addLayout(bmRow);

    m_bookmarksList = new QListWidget(tab);
    duoshared::enableTouchScroll(m_bookmarksList);
    auto jumpToBookmark = [this](QListWidgetItem *item) {
        const int idx = m_bookmarksList->row(item);
        if (idx >= 0 && idx < m_bookmarks.size() && m_stage && m_stage->hasOpenDocument()) {
            const ReadBookmark &bm = m_bookmarks.at(idx);
            m_stage->goToChapter(bm.chapterIndex, bm.scrollRatio);
            updateReaderDeckLabels();
        }
    };
    connect(m_bookmarksList, &QListWidget::itemActivated, this, jumpToBookmark);
    connect(m_bookmarksList, &QListWidget::itemClicked, this, jumpToBookmark);
    lay->addWidget(m_bookmarksList, 1);

    return tab;
}

QWidget *ReadDeckWindow::createLibraryTab() {
    auto *tab = new QWidget(this);
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(8);

    // Row 1: Catalog sub-tabs (generous width, never crushed by Search)
    auto *catRow = new QHBoxLayout();
    catRow->setSpacing(8);

    m_catAllBtn = new QPushButton(QStringLiteral("Catalog"), tab);
    m_catNewBtn = new QPushButton(QStringLiteral("New"), tab);
    m_catOfflineBtn = new QPushButton(QStringLiteral("Offline Copies"), tab);
    for (QPushButton *b : {m_catAllBtn, m_catNewBtn, m_catOfflineBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(44);
        catRow->addWidget(b, 1);
    }
    m_catAllBtn->setChecked(true);
    lay->addLayout(catRow);

    connect(m_catAllBtn, &QPushButton::clicked, this, [this]() {
        m_activeCatalogMode = QStringLiteral("all");
        m_catAllBtn->setChecked(true); m_catNewBtn->setChecked(false); m_catOfflineBtn->setChecked(false);
        m_opdsHistory.clear();
        m_nextOpdsUrl.clear();
        navigateOpds(QStringLiteral("/opds"), false);
    });
    connect(m_catNewBtn, &QPushButton::clicked, this, [this]() {
        m_activeCatalogMode = QStringLiteral("new");
        m_catAllBtn->setChecked(false); m_catNewBtn->setChecked(true); m_catOfflineBtn->setChecked(false);
        m_opdsHistory.clear();
        m_nextOpdsUrl.clear();
        navigateOpds(QStringLiteral("/opds/new"), false);
    });
    connect(m_catOfflineBtn, &QPushButton::clicked, this, [this]() {
        m_activeCatalogMode = QStringLiteral("offline");
        m_catAllBtn->setChecked(false); m_catNewBtn->setChecked(false); m_catOfflineBtn->setChecked(true);
        setLoading(false);
        m_opdsBackBtn->hide();
        m_nextPageBtn->hide();
        populateBooksList(m_client->offlineBooks());
    });

    // Row 2: Full-width search bar
    auto *searchRow = new QHBoxLayout();
    searchRow->setSpacing(6);
    m_searchEdit = new QLineEdit(tab);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search Calibre library..."));
    m_searchEdit->setMinimumHeight(44);
    auto runSearch = [this]() {
        const QString q = m_searchEdit->text().trimmed();
        if (q.isEmpty())
            return;
        duoshared::DuoOskWatcher::hideOsk();
        m_activeCatalogMode = QStringLiteral("search");
        m_catAllBtn->setChecked(false); m_catNewBtn->setChecked(false); m_catOfflineBtn->setChecked(false);
        m_opdsHistory.clear();
        m_nextOpdsUrl.clear();
        m_books.clear();
        m_booksList->clear();
        m_openSelectedBtn->setEnabled(false);
        m_downloadSelectedBtn->setEnabled(false);
        setLoading(true);
        m_client->searchOpds(q);
    };
    connect(m_searchEdit, &QLineEdit::returnPressed, this, runSearch);

    m_searchOskBtn = new QPushButton(QStringLiteral("⌨"), tab);
    m_searchOskBtn->setMinimumSize(48, 44);
    connect(m_searchOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_searchBtn = new QPushButton(QStringLiteral("Go"), tab);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_searchBtn->setMinimumSize(72, 44);
    connect(m_searchBtn, &QPushButton::clicked, this, runSearch);

    searchRow->addWidget(m_searchEdit, 1);
    searchRow->addWidget(m_searchOskBtn);
    searchRow->addWidget(m_searchBtn);
    lay->addLayout(searchRow);

    m_booksList = new QListWidget(tab);
    m_booksList->setIconSize(QSize(kListCoverW, kListCoverH));
    duoshared::enableTouchScroll(m_booksList);
    duoshared::attachAlphabetFastScroll(
        m_booksList,
        QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex),
        8,
        [this]() { return m_activeCatalogMode != QLatin1String("new"); });
    connect(m_booksList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_books.size()) {
            m_selectedBook = m_books.at(row);
            if (m_stage && !m_stage->hasOpenDocument() && !m_selectedBook.isSubsection)
                m_stage->showBookIdle(m_selectedBook);
            m_bookSummaryLabel->setText(m_selectedBook.summary.isEmpty()
                                            ? m_selectedBook.displayTitle()
                                            : m_selectedBook.summary.left(180));
            m_openSelectedBtn->setEnabled(true);
            updateOpenSelectedButtonLabel();
            m_downloadSelectedBtn->setEnabled(!m_selectedBook.isSubsection &&
                                              (!m_selectedBook.downloadUrl.isEmpty() || m_selectedBook.isDownloadedOffline));
            m_downloadSelectedBtn->setText(m_selectedBook.isDownloadedOffline ? QStringLiteral("Delete Offline")
                                                                              : QStringLiteral("Save Offline"));
        } else {
            m_openSelectedBtn->setEnabled(false);
            m_downloadSelectedBtn->setEnabled(false);
        }
    });
    connect(m_booksList, &QListWidget::itemDoubleClicked, this, [this]() {
        m_openSelectedBtn->click();
    });
    lay->addWidget(m_booksList, 1);

    auto *footRow = new QHBoxLayout();
    m_opdsBackBtn = new QPushButton(QStringLiteral("← Back"), tab);
    m_opdsBackBtn->setMinimumHeight(48);
    m_opdsBackBtn->hide();
    connect(m_opdsBackBtn, &QPushButton::clicked, this, [this]() {
        if (m_opdsHistory.isEmpty())
            return;
        const QString prev = m_opdsHistory.takeLast();
        navigateOpds(prev, false);
    });

    m_nextPageBtn = new QPushButton(QStringLiteral("Next →"), tab);
    m_nextPageBtn->setMinimumHeight(48);
    m_nextPageBtn->hide();
    connect(m_nextPageBtn, &QPushButton::clicked, this, [this]() {
        if (!m_nextOpdsUrl.isEmpty())
            navigateOpds(m_nextOpdsUrl, true);
    });

    m_bookSummaryLabel = new QLabel(QStringLiteral("Pick a book to preview or read."), tab);
    m_bookSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_bookSummaryLabel->setWordWrap(true);

    m_downloadSelectedBtn = new QPushButton(QStringLiteral("Save Offline"), tab);
    m_downloadSelectedBtn->setMinimumHeight(48);
    m_downloadSelectedBtn->setEnabled(false);
    connect(m_downloadSelectedBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedBook.isSubsection)
            return;
        if (m_selectedBook.isDownloadedOffline) {
            CalibreConfigStore::removeOfflineBook(m_selectedBook.uniqueKey());
            m_client->refreshOfflineIndex();
            m_selectedBook.isDownloadedOffline = false;
            m_selectedBook.offlineEpubPath.clear();
            if (m_currentBook.uniqueKey() == m_selectedBook.uniqueKey()) {
                m_currentBook.isDownloadedOffline = false;
                updateReaderDeckLabels();
            }
            if (m_activeCatalogMode == QLatin1String("offline")) {
                populateBooksList(m_client->offlineBooks());
            } else {
                const int row = m_booksList->currentRow();
                if (row >= 0 && row < m_books.size()) {
                    m_books[row].isDownloadedOffline = false;
                    m_books[row].offlineEpubPath.clear();
                    m_booksList->item(row)->setText(formatBookListLine(m_books[row]));
                }
                m_downloadSelectedBtn->setText(QStringLiteral("Save Offline"));
                m_downloadSelectedBtn->setEnabled(!m_selectedBook.downloadUrl.isEmpty());
            }
        } else if (!m_selectedBook.downloadUrl.isEmpty()) {
            m_client->downloadBook(m_selectedBook, false);
        }
    });

    m_openSelectedBtn = new QPushButton(QStringLiteral("Open Book"), tab);
    m_openSelectedBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_openSelectedBtn->setMinimumHeight(48);
    m_openSelectedBtn->setEnabled(false);
    connect(m_openSelectedBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedBook.isSubsection && !m_selectedBook.subsectionUrl.isEmpty()) {
            navigateOpds(m_selectedBook.subsectionUrl, true);
            return;
        }
        if (!m_selectedBook.downloadUrl.isEmpty() ||
            (m_selectedBook.isDownloadedOffline && QFileInfo::exists(m_selectedBook.offlineEpubPath))) {
            openBookInReader(m_selectedBook);
        }
    });

    footRow->addWidget(m_opdsBackBtn);
    footRow->addWidget(m_nextPageBtn);
    footRow->addWidget(m_bookSummaryLabel, 1);
    footRow->addWidget(m_downloadSelectedBtn);
    footRow->addWidget(m_openSelectedBtn);
    lay->addLayout(footRow);

    return tab;
}

QWidget *ReadDeckWindow::createSettingsTab() {
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("PageContainer"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *tab = new QWidget(scroll);
    tab->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(10, 8, 10, 8);
    lay->setSpacing(10);

    auto *card = new QFrame(tab);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(card);
    grid->setContentsMargins(16, 14, 16, 14);
    grid->setSpacing(10);

    m_stickCombo = new QComboBox(card);
    m_stickCombo->addItem(QStringLiteral("Right Stick scrolls (Left Stick disabled)"), QStringLiteral("right"));
    m_stickCombo->addItem(QStringLiteral("Left Stick scrolls (Right Stick disabled)"), QStringLiteral("left"));
    duoshared::enableTouchCombo(m_stickCombo);
    m_stickCombo->setCurrentIndex(parseScrollStick(m_cfg.scrollStick) == ScrollStick::Left ? 1 : 0);
    connect(m_stickCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.scrollStick = m_stickCombo->currentData().toString();
        CalibreConfigStore::saveConfig(m_cfg);
        updateSettingsLabels();
    });

    m_scrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_scrollSpeedSlider->setRange(1, 5);
    m_scrollSpeedSlider->setValue(m_cfg.scrollSpeed);
    m_scrollSpeedLabel = new QLabel(card);
    connect(m_scrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.scrollSpeed = val;
        CalibreConfigStore::saveConfig(m_cfg);
        updateSettingsLabels();
    });

    m_fontSizeSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_fontSizeSlider->setRange(16, 36);
    m_fontSizeSlider->setValue(m_cfg.fontSizePx);
    m_fontSizeLabel = new QLabel(card);
    connect(m_fontSizeSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.fontSizePx = val;
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->setReaderAppearance(parseReaderTheme(m_cfg.readerTheme), m_cfg.fontSizePx, m_cfg.lineHeightPct);
        updateSettingsLabels();
    });

    m_lineHeightSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_lineHeightSlider->setRange(125, 200);
    m_lineHeightSlider->setValue(m_cfg.lineHeightPct);
    m_lineHeightLabel = new QLabel(card);
    connect(m_lineHeightSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.lineHeightPct = val;
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->setReaderAppearance(parseReaderTheme(m_cfg.readerTheme), m_cfg.fontSizePx, m_cfg.lineHeightPct);
        updateSettingsLabels();
    });

    m_readerThemeCombo = new QComboBox(card);
    m_readerThemeCombo->addItem(QStringLiteral("AMOLED Black"), QStringLiteral("amoled"));
    m_readerThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    m_readerThemeCombo->addItem(QStringLiteral("Warm Sepia"), QStringLiteral("sepia"));
    m_readerThemeCombo->addItem(QStringLiteral("Crisp Paper"), QStringLiteral("paper"));
    duoshared::enableTouchCombo(m_readerThemeCombo);
    {
        const int idx = m_readerThemeCombo->findData(m_cfg.readerTheme);
        if (idx >= 0) m_readerThemeCombo->setCurrentIndex(idx);
    }
    connect(m_readerThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.readerTheme = m_readerThemeCombo->currentData().toString();
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->setReaderAppearance(parseReaderTheme(m_cfg.readerTheme), m_cfg.fontSizePx, m_cfg.lineHeightPct);
    });

    m_appThemeCombo = new QComboBox(card);
    m_appThemeCombo->addItem(QStringLiteral("AMOLED Black"), QStringLiteral("amoled"));
    m_appThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    duoshared::enableTouchCombo(m_appThemeCombo);
    m_appThemeCombo->setCurrentIndex(duoshared::parseThemeMode(m_cfg.themeMode) == duoshared::ThemeMode::Midnight ? 1 : 0);
    connect(m_appThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.themeMode = m_appThemeCombo->currentData().toString();
        CalibreConfigStore::saveConfig(m_cfg);
        applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    });

    m_mirrorOskCheck = new QCheckBox(QStringLiteral("Mirror bottom on-screen keyboard to top display"), card);
    m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
    connect(m_mirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorOskToTop = on;
        CalibreConfigStore::saveConfig(m_cfg);
        syncOskUiState();
    });

    m_autoSyncCheck = new QCheckBox(QStringLiteral("Sync read status & progress with Calibre-Web"), card);
    m_autoSyncCheck->setChecked(m_cfg.autoSyncReadState);
    connect(m_autoSyncCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.autoSyncReadState = on;
        CalibreConfigStore::saveConfig(m_cfg);
    });

    m_settingsSslCheck = new QCheckBox(QStringLiteral("Allow self-signed HTTPS certificates"), card);
    m_settingsSslCheck->setChecked(m_cfg.allowSelfSignedSsl);
    connect(m_settingsSslCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.allowSelfSignedSsl = on;
        if (m_selfSignedCheck && m_selfSignedCheck->isChecked() != on) {
            QSignalBlocker b(m_selfSignedCheck);
            m_selfSignedCheck->setChecked(on);
        }
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    });

    grid->addWidget(new QLabel(QStringLiteral("Analog Stick Scroll"), card), 0, 0);
    grid->addWidget(m_stickCombo, 0, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Scroll Speed"), card), 1, 0);
    grid->addWidget(m_scrollSpeedSlider, 1, 1);
    grid->addWidget(m_scrollSpeedLabel, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Font Size"), card), 2, 0);
    grid->addWidget(m_fontSizeSlider, 2, 1);
    grid->addWidget(m_fontSizeLabel, 2, 2);
    grid->addWidget(new QLabel(QStringLiteral("Line Height"), card), 3, 0);
    grid->addWidget(m_lineHeightSlider, 3, 1);
    grid->addWidget(m_lineHeightLabel, 3, 2);
    grid->addWidget(new QLabel(QStringLiteral("Reader Theme"), card), 4, 0);
    grid->addWidget(m_readerThemeCombo, 4, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Deck UI Theme"), card), 5, 0);
    grid->addWidget(m_appThemeCombo, 5, 1, 1, 2);
    grid->addWidget(m_mirrorOskCheck, 6, 0, 1, 3);
    grid->addWidget(m_autoSyncCheck, 7, 0, 1, 3);
    grid->addWidget(m_settingsSslCheck, 8, 0, 1, 3);
    lay->addWidget(card);

    auto *footRow = new QHBoxLayout();
    m_settingsStatusLabel = new QLabel(tab);
    m_settingsStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    auto *signOutBtn = new QPushButton(QStringLiteral("Switch Server / Account"), tab);
    signOutBtn->setMinimumHeight(46);
    connect(signOutBtn, &QPushButton::clicked, this, [this]() {
        if (m_dimOverlay && m_dimOverlay->isVisible())
            m_dimOverlay->hide();
        if (m_stage)
            m_stage->closeDocument();
        m_rootStack->setCurrentIndex(0);
        m_loginStepStack->setCurrentIndex(0);
    });
    footRow->addWidget(m_settingsStatusLabel, 1);
    footRow->addWidget(signOutBtn);
    lay->addLayout(footRow);
    lay->addStretch(1);

    scroll->setWidget(tab);
    return scroll;
}

void ReadDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRead));
    if (m_headerBar) m_headerBar->setThemeMode(mode);
    if (m_stage) m_stage->applyAppTheme(mode);
}

void ReadDeckWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_headerBar->setActiveTab(tabIdx);
}

void ReadDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_lastDualScreen = assignment.dualScreen;
    m_headerBar->setUserText(duoshared::readDeviceTelemetry(
        {m_cfg.username.isEmpty() ? QStringLiteral("DuoRead") : m_cfg.username,
         assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
}

void ReadDeckWindow::setLoading(bool loading) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
}

void ReadDeckWindow::updateOpenSelectedButtonLabel() {
    if (!m_openSelectedBtn)
        return;
    if (m_selectedBook.isSubsection)
        m_openSelectedBtn->setText(QStringLiteral("Open Shelf"));
    else if (!m_selectedBook.isRead && m_selectedBook.lastChapter > 0)
        m_openSelectedBtn->setText(QStringLiteral("Resume Ch %1").arg(m_selectedBook.lastChapter + 1));
    else
        m_openSelectedBtn->setText(QStringLiteral("Open Book"));
}

void ReadDeckWindow::syncLocalBookEntry(const CalibreBook &book) {
    const QString key = book.uniqueKey();
    if (key.isEmpty())
        return;
    for (int i = 0; i < m_books.size(); ++i) {
        if (m_books.at(i).uniqueKey() == key) {
            m_books[i].lastChapter = book.lastChapter;
            m_books[i].lastScrollRatio = book.lastScrollRatio;
            m_books[i].isRead = book.isRead;
            m_books[i].isDownloadedOffline = book.isDownloadedOffline;
            if (!book.offlineEpubPath.isEmpty())
                m_books[i].offlineEpubPath = book.offlineEpubPath;
            if (i < m_booksList->count())
                m_booksList->item(i)->setText(formatBookListLine(m_books[i]));
        }
    }
    if (m_selectedBook.uniqueKey() == key) {
        m_selectedBook.lastChapter = book.lastChapter;
        m_selectedBook.lastScrollRatio = book.lastScrollRatio;
        m_selectedBook.isRead = book.isRead;
        m_selectedBook.isDownloadedOffline = book.isDownloadedOffline;
        if (!book.offlineEpubPath.isEmpty())
            m_selectedBook.offlineEpubPath = book.offlineEpubPath;
        updateOpenSelectedButtonLabel();
    }
}

void ReadDeckWindow::navigateOpds(const QString &pathOrUrl, bool pushHistory) {
    if (pushHistory && !m_currentOpdsPath.isEmpty() && m_currentOpdsPath != pathOrUrl)
        m_opdsHistory.append(m_currentOpdsPath);
    m_currentOpdsPath = pathOrUrl;
    m_books.clear();
    m_booksList->clear();
    m_openSelectedBtn->setEnabled(false);
    m_downloadSelectedBtn->setEnabled(false);
    setLoading(true);
    m_client->fetchOpdsFeed(pathOrUrl);
}

void ReadDeckWindow::autoConnectSavedSession() {
    if (m_cfg.hasSession() && m_client) {
        m_client->setConfig(m_cfg);
        m_rootStack->setCurrentIndex(1);
        m_opdsHistory.clear();
        navigateOpds(QStringLiteral("/opds"), false);
    }
}

void ReadDeckWindow::onProbeClicked() {
    m_loginErrorLabel->hide();
    m_probeStatusLabel->setText(QStringLiteral("Probing HTTP & HTTPS..."));
    m_probeBtn->setEnabled(false);
    m_client->probeServer(m_serverEdit->text());
}

void ReadDeckWindow::onServerProbed(bool ok, const QString &resolvedUrl, const QString &message) {
    m_probeBtn->setEnabled(true);
    if (!ok) {
        m_probeStatusLabel->clear();
        m_loginErrorLabel->setText(message);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_cfg.serverUrl = resolvedUrl;
    m_serverEdit->setText(resolvedUrl);
    m_step1ServerLabel->setText(QStringLiteral("Server: %1 (%2)").arg(resolvedUrl, message));
    m_probeStatusLabel->setText(message);
    m_loginStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void ReadDeckWindow::onSignInClicked() {
    m_loginErrorLabel->hide();
    m_signInBtn->setEnabled(false);
    m_client->verifyAuth(m_serverEdit->text(), m_userEdit->text(), m_passEdit->text());
}

void ReadDeckWindow::onAuthenticated(bool ok, const QString &username, const QString &message) {
    m_signInBtn->setEnabled(true);
    if (!ok) {
        m_loginErrorLabel->setText(message);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_cfg = m_client->config();
    m_headerBar->setUserText(duoshared::readDeviceTelemetry({username}));
    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    switchTab(TabLibrary);
    m_opdsHistory.clear();
    navigateOpds(QStringLiteral("/opds"), false);
    syncOskUiState();
}

void ReadDeckWindow::onFeedLoaded(const QString &feedTitle,
                                  bool ok,
                                  const QVector<CalibreBook> &books,
                                  const QString &nextPageUrl,
                                  const QString &error) {
    setLoading(false);
    if (!ok) {
        m_bookSummaryLabel->setText(QStringLiteral("OPDS error: %1").arg(error));
        m_nextPageBtn->hide();
        return;
    }
    if (m_activeCatalogMode != QLatin1String("offline")) {
        m_nextOpdsUrl = nextPageUrl;
        m_opdsBackBtn->setVisible(!m_opdsHistory.isEmpty());
        m_nextPageBtn->setVisible(!m_nextOpdsUrl.isEmpty());
        populateBooksList(books);
        if (!feedTitle.isEmpty())
            m_bookSummaryLabel->setText(QStringLiteral("%1 (%2 items)").arg(feedTitle).arg(books.size()));
    }
}

void ReadDeckWindow::populateBooksList(const QVector<CalibreBook> &books) {
    m_books = books;
    m_booksList->clear();
    for (const auto &b : m_books) {
        auto *item = new QListWidgetItem(duoshared::placeholderCoverIcon(kListCoverW, 6), formatBookListLine(b), m_booksList);
        item->setSizeHint(QSize(0, 74));
        if (!b.coverUrl.isEmpty())
            m_client->requestCover(b.uniqueKey(), b.coverUrl);
    }
    if (!m_books.isEmpty()) {
        m_booksList->setCurrentRow(0);
    } else {
        m_openSelectedBtn->setEnabled(false);
        m_downloadSelectedBtn->setEnabled(false);
    }
}

void ReadDeckWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    const QIcon icon(duoshared::roundedCoverPixmap(pixmap, QSize(kListCoverW, kListCoverH), 6));
    for (int i = 0; i < m_books.size() && i < m_booksList->count(); ++i) {
        if (m_books.at(i).uniqueKey() == cacheKey)
            m_booksList->item(i)->setIcon(icon);
    }
}

void ReadDeckWindow::openBookInReader(const CalibreBook &book) {
    m_currentBook = book;
    if (book.isDownloadedOffline && QFileInfo::exists(book.offlineEpubPath)) {
        openLocalEpubPath(book.offlineEpubPath, book.displayTitle(), false);
        return;
    }
    m_bookSummaryLabel->setText(QStringLiteral("Downloading EPUB for reading..."));
    setLoading(true);
    m_client->downloadBook(book, true);
}

void ReadDeckWindow::openLocalEpubPath(const QString &path, const QString &title, bool standalone) {
    m_rootStack->setCurrentIndex(1);
    const EpubDocument doc = EpubReader::loadFromFile(path);
    if (!doc.valid) {
        const QString errMsg = QStringLiteral("EPUB error: %1").arg(doc.error);
        m_bookSummaryLabel->setText(errMsg);
        m_readerChapterMeta->setText(errMsg);
        switchTab(TabLibrary);
        return;
    }
    if (standalone || m_currentBook.offlineEpubPath != path) {
        m_currentBook = CalibreBook{};
        m_currentBook.title = title.isEmpty() ? doc.title : title;
        m_currentBook.author = doc.author;
        m_currentBook.offlineEpubPath = path;
        m_currentBook.isDownloadedOffline = true;
    }
    int ch = 0;
    double ratio = 0.0;
    bool isRead = m_currentBook.isRead;
    CalibreConfigStore::loadReadingProgress(m_currentBook.uniqueKey(), &ch, &ratio, &isRead);
    m_currentBook.lastChapter = ch;
    m_currentBook.lastScrollRatio = ratio;
    m_currentBook.isRead = isRead;

    m_cfg.lastBookKey = m_currentBook.uniqueKey();
    CalibreConfigStore::saveConfig(m_cfg);

    if (m_stage) {
        m_stage->setReaderAppearance(parseReaderTheme(m_cfg.readerTheme), m_cfg.fontSizePx, m_cfg.lineHeightPct);
        m_stage->openDocument(m_currentBook, doc, ch, ratio);
    }
    switchTab(TabReader);
    refreshBookmarksList();
    updateReaderDeckLabels();
}

void ReadDeckWindow::onBookDownloadFinished(const CalibreBook &book, bool openAfterDownload, bool ok, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_bookSummaryLabel->setText(QStringLiteral("Download failed: %1").arg(error));
        return;
    }
    for (int i = 0; i < m_books.size(); ++i) {
        if (m_books.at(i).uniqueKey() == book.uniqueKey()) {
            m_books[i] = book;
            if (i < m_booksList->count())
                m_booksList->item(i)->setText(formatBookListLine(book));
        }
    }
    if (m_selectedBook.uniqueKey() == book.uniqueKey()) {
        m_selectedBook = book;
        m_downloadSelectedBtn->setText(book.isDownloadedOffline ? QStringLiteral("Delete Offline")
                                                                : QStringLiteral("Save Offline"));
    }
    if (m_currentBook.uniqueKey() == book.uniqueKey())
        m_currentBook = book;
    if (openAfterDownload)
        openBookInReader(book);
    else
        updateReaderDeckLabels();
}

void ReadDeckWindow::onReadStatusSynced(const QString &bookKey, bool isRead, bool, const QString &message) {
    if (m_currentBook.uniqueKey() == bookKey) {
        m_currentBook.isRead = isRead;
        syncLocalBookEntry(m_currentBook);
        updateReaderDeckLabels();
        m_readerChapterMeta->setText(m_readerChapterMeta->text() + QStringLiteral("  ·  ") + message);
    }
}

void ReadDeckWindow::onStagePositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio) {
    if (m_currentBook.uniqueKey() != bookKey)
        return;
    m_currentBook.lastChapter = chapterIdx;
    m_currentBook.lastScrollRatio = scrollRatio;
    const bool reachedEnd = (m_stage && chapterIdx >= std::max(0, m_stage->chapterCount() - 1) && scrollRatio >= 0.85);
    if (reachedEnd && m_cfg.autoSyncReadState && !m_currentBook.isRead) {
        m_currentBook.isRead = true;
        m_client->toggleReadStatus(m_currentBook, true);
    } else {
        CalibreConfigStore::saveReadingProgress(bookKey, chapterIdx, scrollRatio, m_currentBook.isRead);
    }
    syncLocalBookEntry(m_currentBook);
    updateReaderDeckLabels();
}

void ReadDeckWindow::refreshBookmarksList() {
    m_bookmarks = CalibreConfigStore::loadBookmarks(m_currentBook.uniqueKey());
    m_bookmarksList->clear();
    for (const auto &bm : m_bookmarks) {
        m_bookmarksList->addItem(QStringLiteral("Ch %1 (%2%) — %3")
                                     .arg(bm.chapterIndex + 1)
                                     .arg(qRound(bm.scrollRatio * 100.0))
                                     .arg(bm.chapterTitle.isEmpty() ? bm.note : bm.chapterTitle));
    }
}

void ReadDeckWindow::updateReaderDeckLabels() {
    if (!m_stage || !m_stage->hasOpenDocument()) {
        m_readerBookTitle->setText(QStringLiteral("No Book Opened"));
        m_readerChapterMeta->setText(QStringLiteral("Open a book from Library."));
        m_prevChapterBigBtn->setEnabled(false);
        m_nextChapterBigBtn->setEnabled(false);
        return;
    }
    const int ch = m_stage->currentChapterIndex();
    const int total = m_stage->chapterCount();
    m_readerBookTitle->setText(m_currentBook.displayTitle());
    m_readerChapterMeta->setText(QStringLiteral("Chapter %1 of %2: %3  ·  %4")
                                     .arg(ch + 1)
                                     .arg(total)
                                     .arg(m_stage->currentChapterTitle())
                                     .arg(m_currentBook.isDownloadedOffline ? QStringLiteral("Offline EPUB") : QStringLiteral("Streamed")));
    m_prevChapterBigBtn->setEnabled(ch > 0);
    m_nextChapterBigBtn->setEnabled(ch + 1 < total);
    m_markReadBtn->setChecked(m_currentBook.isRead);
    m_markReadBtn->setText(m_currentBook.isRead ? QStringLiteral("Read ✓") : QStringLiteral("Mark Read"));
    m_offlineBtn->setText(m_currentBook.isDownloadedOffline ? QStringLiteral("Delete Offline")
                                                            : QStringLiteral("Save Offline"));

    QSignalBlocker block(m_chapterSlider);
    m_chapterSlider->setRange(0, std::max(0, total - 1));
    m_chapterSlider->setValue(ch);
    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateDimDetails();
}

void ReadDeckWindow::updateSettingsLabels() {
    m_scrollSpeedLabel->setText(QStringLiteral("%1x").arg(m_cfg.scrollSpeed));
    m_fontSizeLabel->setText(QStringLiteral("%1 px").arg(m_cfg.fontSizePx));
    if (m_lineHeightLabel)
        m_lineHeightLabel->setText(QStringLiteral("%1%").arg(m_cfg.lineHeightPct));
    const ScrollStick stick = parseScrollStick(m_cfg.scrollStick);
    m_settingsStatusLabel->setText(
        QStringLiteral("Stick: %1 active (other disabled) · Server: %2")
            .arg(stick == ScrollStick::Left ? QStringLiteral("Left") : QStringLiteral("Right"),
                 m_cfg.serverUrl.isEmpty() ? QStringLiteral("Offline") : m_cfg.serverUrl));
}

void ReadDeckWindow::updateDimDetails() {
    if (!m_dimOverlay || !m_stage)
        return;
    const int chIdx = m_stage->currentChapterIndex();
    const int chCnt = std::max(1, m_stage->chapterCount());
    const double ratio = m_stage->currentScrollRatio();
    const double bookFrac = (static_cast<double>(chIdx) + ratio) / static_cast<double>(chCnt);
    const int scrollPct = std::clamp(static_cast<int>(std::lround(ratio * 100.0)), 0, 100);
    const QString primary = m_currentBook.displayTitle();
    const QString secondary = m_currentBook.author;
    const QString tertiary = m_stage->currentChapterTitle();
    m_dimOverlay->setMediaDetails(primary, secondary, tertiary, true);
    m_dimOverlay->updateCustomProgress(
        bookFrac,
        QStringLiteral("Chapter %1 / %2  ·  %3%").arg(chIdx + 1).arg(chCnt).arg(scrollPct));
}

void ReadDeckWindow::syncOskUiState() {
    if (!m_stage || !m_rootStack || !m_outerLayout)
        return;
    const bool open = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    if (open) {
        if (!m_stage->isDeckDocked()) {
            m_stage->dockInteractiveDeck(m_rootStack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_stage->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    }
}

void ReadDeckWindow::resizeEvent(QResizeEvent *event) {
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->setGeometry(rect());
    QWidget::resizeEvent(event);
}

void ReadDeckWindow::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape && m_dimOverlay && m_dimOverlay->isVisible()) {
        m_dimOverlay->hide();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void ReadDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    QWidget::closeEvent(event);
}

void ReadDeckWindow::handleStickSample(float lx, float ly, float rx, float ry) {
    Q_UNUSED(lx);
    Q_UNUSED(rx);
    if (!m_stage || !m_stage->hasOpenDocument())
        return;
    if (m_rootStack && m_rootStack->currentIndex() != 1)
        return;
    if (m_tabStack && m_tabStack->currentIndex() != TabReader)
        return;
    const ScrollStick active = parseScrollStick(m_cfg.scrollStick);
    const float yAxis = (active == ScrollStick::Left) ? ly : ry;
    constexpr float kDeadzone = 0.16f;
    if (std::fabs(yAxis) < kDeadzone)
        return;
    const double scaled = (yAxis > 0.0f ? (yAxis - kDeadzone) : (yAxis + kDeadzone)) / (1.0 - kDeadzone);
    const int px = static_cast<int>(std::lround(scaled * (4.0 + m_cfg.scrollSpeed * 4.5)));
    if (px != 0)
        m_stage->scrollVertical(px);
}

void ReadDeckWindow::onStickTick() {
    handleStickSample(m_lx, m_ly, m_rx, m_ry);
}

void ReadDeckWindow::onGamepadButton(int button) {
    using B = duoshared::DuoGamepad::Button;
    const auto b = static_cast<B>(button);
    if (m_rootStack->currentIndex() != 1)
        return;

    if (m_tabStack->currentIndex() == TabLibrary) {
        if (b == B::DpadUp && m_booksList && m_booksList->count() > 0) {
            m_booksList->setCurrentRow(std::max(0, m_booksList->currentRow() - 1));
        } else if (b == B::DpadDown && m_booksList && m_booksList->count() > 0) {
            m_booksList->setCurrentRow(std::min(m_booksList->count() - 1, m_booksList->currentRow() + 1));
        } else if (b == B::South && m_openSelectedBtn && m_openSelectedBtn->isEnabled()) {
            m_openSelectedBtn->click();
        } else if (b == B::East && m_opdsBackBtn && m_opdsBackBtn->isVisible()) {
            m_opdsBackBtn->click();
        }
        return;
    }

    if (m_tabStack->currentIndex() != TabReader)
        return;

    if (b == B::L1 || b == B::L2 || b == B::DpadLeft) {
        if (m_stage) m_stage->stepChapter(-1);
        updateReaderDeckLabels();
    } else if (b == B::R1 || b == B::R2 || b == B::DpadRight) {
        if (m_stage) m_stage->stepChapter(+1);
        updateReaderDeckLabels();
    } else if (b == B::DpadUp && m_stage && m_stage->hasOpenDocument()) {
        m_stage->scrollVertical(-140);
    } else if (b == B::DpadDown && m_stage && m_stage->hasOpenDocument()) {
        m_stage->scrollVertical(+140);
    }
}

} // namespace duoread
