#include "duoread_app.h"
#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "lnreader_engine.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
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
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duoread {

namespace {

constexpr int kListCoverW = 44;
constexpr int kListCoverH = 64;
constexpr int kStageCoverW = 196;
constexpr int kStageCoverH = 280;
constexpr int kMaxContinuousChapters = 5;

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

QString formatLnNovelLine(const LnNovel &n, bool showPlugin = true) {
    QStringList meta;
    if (showPlugin && !n.pluginName.isEmpty())
        meta.append(n.pluginName);
    if (!n.author.isEmpty())
        meta.append(n.author);
    if (!n.status.isEmpty() && n.status != QLatin1String("Unknown"))
        meta.append(n.status);
    if (!n.chapters.isEmpty()) {
        const int unread = n.unreadCount();
        meta.append(QStringLiteral("%1 ch (%2 unread)").arg(n.chapters.size()).arg(unread));
    }
    if (n.lastChapter > 0)
        meta.append(QStringLiteral("Resume Ch %1").arg(n.lastChapter + 1));
    if (n.inLibrary)
        meta.append(QStringLiteral("★ In Library"));
    return meta.isEmpty() ? n.displayTitle() : (n.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

QString formatLnPluginLine(const LnPluginMeta &p) {
    QStringList meta;
    if (!p.lang.isEmpty())
        meta.append(p.lang);
    if (!p.version.isEmpty())
        meta.append(QStringLiteral("v") + p.version);
    if (p.hasUpdate)
        meta.append(QStringLiteral("[Update Available]"));
    else if (p.installed)
        meta.append(QStringLiteral("[Installed ✓]"));
    if (!p.site.isEmpty())
        meta.append(p.site);
    return p.name + QLatin1Char('\n') + meta.join(QStringLiteral(" · "));
}

QString makeLibraryId(const QString &name) {
    QString slug;
    for (const QChar c : name.toLower()) {
        if (c.isLetterOrNumber())
            slug.append(c);
        else if (!slug.isEmpty() && slug.back() != QLatin1Char('-'))
            slug.append(QLatin1Char('-'));
    }
    if (slug.isEmpty())
        slug = QStringLiteral("lib");
    return QStringLiteral("%1-%2").arg(slug.left(20)).arg(QDateTime::currentMSecsSinceEpoch() % 100000);
}

QString formatCompactRepoName(const QString &url) {
    const QUrl u(url);
    if (!u.isValid() || u.host().isEmpty())
        return url.left(42);
    const QStringList segs = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (segs.size() >= 2 && (u.host().contains(QLatin1String("github")) || u.host().contains(QLatin1String("gitlab"))))
        return QStringLiteral("%1/%2 · %3").arg(segs.at(0), segs.at(1), segs.last());
    if (!segs.isEmpty())
        return QStringLiteral("%1 · %2").arg(u.host(), segs.last());
    return u.host();
}

void constrainComboBox(QComboBox *cb, int minChars = 8) {
    if (!cb)
        return;
    cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cb->setMinimumContentsLength(minChars);
    cb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    duoshared::enableTouchCombo(cb);
}

void constrainListWidget(QListWidget *lw) {
    if (!lw)
        return;
    lw->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lw->setTextElideMode(Qt::ElideRight);
    lw->setWordWrap(true);
    lw->setUniformItemSizes(false);
    duoshared::enableTouchScroll(lw);
}

void constrainLabel(QLabel *lbl) {
    if (!lbl)
        return;
    lbl->setWordWrap(true);
    lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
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
    m_continuousScroll = cfg.continuousScroll;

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

    // Page 0: Welcome / Book or Light Novel Showcase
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
    infoCol->setSpacing(10);
    m_idleKickerLabel = new QLabel(QStringLiteral("DUOREAD  ·  MULTI-LIBRARY EBOOK & LIGHT NOVEL READER"), idlePage);
    m_idleKickerLabel->setObjectName(QStringLiteral("AccentText"));

    m_idleTitleLabel = new QLabel(QStringLiteral("Ready for Reading"), idlePage);
    m_idleTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleAuthorLabel = new QLabel(
        QStringLiteral("Connect to Calibre-Web OPDS, add LNReader plugin libraries, or open offline EPUBs on the bottom screen."),
        idlePage);
    m_idleAuthorLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleAuthorLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(
        QStringLiteral("Continuous multi-chapter scroll · Smooth D-Pad & Stick scrolling · Configurable in Settings"),
        idlePage);
    m_idleMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleMetaLabel->setWordWrap(true);

    m_idleSummaryLabel = new QLabel(idlePage);
    m_idleSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleSummaryLabel->setWordWrap(true);
    m_idleSummaryLabel->setMaximumHeight(220);

    infoCol->addStretch(1);
    infoCol->addWidget(m_idleKickerLabel);
    infoCol->addWidget(m_idleTitleLabel);
    infoCol->addWidget(m_idleAuthorLabel);
    infoCol->addWidget(m_idleMetaLabel);
    infoCol->addWidget(m_idleSummaryLabel);
    infoCol->addStretch(1);
    idleLay->addLayout(infoCol, 1);
    m_stack->addWidget(idlePage);

    // Page 1: Continuous Multi-Chapter Book & Light Novel Reader Canvas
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

    // Page 3: Full-Height Dual-Screen Library & Sources Gallery (DSI-1 1200x675)
    auto *browserPage = new QWidget(this);
    browserPage->setObjectName(QStringLiteral("DuoRoot"));
    auto *bLay = new QVBoxLayout(browserPage);
    bLay->setContentsMargins(18, 12, 18, 12);
    bLay->setSpacing(8);

    auto *bHdr = new QHBoxLayout();
    bHdr->setSpacing(10);
    m_browserKickerLabel = new QLabel(QStringLiteral("LIBRARY"), browserPage);
    m_browserKickerLabel->setObjectName(QStringLiteral("AccentText"));
    m_browserTitleLabel = new QLabel(QStringLiteral("DuoRead"), browserPage);
    m_browserTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(m_browserTitleLabel);
    m_browserHintLabel = new QLabel(QStringLiteral("Tap to select  ·  Double-tap to open / install"), browserPage);
    m_browserHintLabel->setObjectName(QStringLiteral("SecondaryText"));
    bHdr->addWidget(m_browserKickerLabel);
    bHdr->addWidget(m_browserTitleLabel, 1);
    bHdr->addWidget(m_browserHintLabel);
    bLay->addLayout(bHdr);

    m_browserList = new QListWidget(browserPage);
    m_browserList->setIconSize(QSize(50, 72));
    constrainListWidget(m_browserList);
    duoshared::attachAlphabetFastScroll(
        m_browserList,
        QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex),
        8,
        [this]() { return m_browserAlphaEnabled; });
    connect(m_browserList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_suppressBrowserRowSignal && row >= 0)
            Q_EMIT browserRowSelected(row);
    });
    connect(m_browserList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (!item)
            return;
        const int row = m_browserList->row(item);
        if (row >= 0)
            Q_EMIT browserRowActivated(row);
    });
    bLay->addWidget(m_browserList, 1);
    m_stack->addWidget(browserPage);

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
        onCanvasScrolled();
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

    m_idleKickerLabel->setText(book.isLnNovel
                                   ? QStringLiteral("LNREADER  ·  %1").arg(book.pluginName.toUpper())
                                   : QStringLiteral("CALIBRE-WEB  ·  EPUB"));
    m_idleTitleLabel->setText(book.displayTitle());
    m_idleAuthorLabel->setText(book.author.isEmpty() ? QStringLiteral("Calibre-Web Ebook") : book.author);
    QStringList flags;
    if (book.isDownloadedOffline) flags.append(QStringLiteral("Offline Ready"));
    if (book.isRead) flags.append(QStringLiteral("Marked Read"));
    if (book.lastChapter > 0) flags.append(QStringLiteral("Resume Ch %1").arg(book.lastChapter + 1));
    m_idleMetaLabel->setText(flags.isEmpty() ? QStringLiteral("Tap Open Book on the bottom deck") : flags.join(QStringLiteral(" · ")));
    m_idleSummaryLabel->setText(book.summary.left(380));

    m_expectedCoverKey = book.uniqueKey();
    if (m_client && !book.coverUrl.isEmpty()) {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
        m_client->requestCover(book.uniqueKey(), book.coverUrl);
    } else {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    }
}

void ReadStageWindow::showLnNovelIdle(const LnNovel &novel) {
    m_book = novel.toReaderBook();
    m_preMirrorPage = 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(0);

    m_idleKickerLabel->setText(QStringLiteral("LNREADER  ·  %1").arg(novel.pluginName.isEmpty() ? novel.pluginId : novel.pluginName));
    m_idleTitleLabel->setText(novel.displayTitle());
    m_idleAuthorLabel->setText(novel.author.isEmpty() ? novel.pluginName : novel.author);
    QStringList meta;
    if (!novel.status.isEmpty() && novel.status != QLatin1String("Unknown"))
        meta.append(novel.status);
    if (!novel.genres.isEmpty())
        meta.append(novel.genres);
    if (!novel.chapters.isEmpty())
        meta.append(QStringLiteral("%1 chapters").arg(novel.chapters.size()));
    if (novel.inLibrary)
        meta.append(QStringLiteral("★ In Library"));
    m_idleMetaLabel->setText(meta.join(QStringLiteral(" · ")));
    m_idleSummaryLabel->setText(novel.summary.left(420));

    m_expectedCoverKey = novel.uniqueKey();
    if (m_client && !novel.cover.isEmpty()) {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
        m_client->requestCover(novel.uniqueKey(), novel.cover);
    } else {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    }
}

void ReadStageWindow::showLibraryBrowser(const QString &kicker,
                                         const QString &title,
                                         const QVector<StageListEntry> &entries,
                                         int selectedRow,
                                         bool enableAlphaIndex,
                                         bool showCovers) {
    if (!m_browserList)
        return;
    m_browserAlphaEnabled = enableAlphaIndex;
    m_browserKickerLabel->setText(kicker.toUpper());
    m_browserTitleLabel->setText(title);

    m_suppressBrowserRowSignal = true;
    m_browserList->clear();
    m_browserCoverKeys.clear();
    m_browserCoverKeys.reserve(entries.size());
    m_browserList->setIconSize(showCovers ? QSize(50, 72) : QSize(0, 0));

    for (const auto &e : entries) {
        const QString fullText = e.subtitle.isEmpty()
                                     ? e.title
                                     : (e.title + QLatin1Char('\n') + e.subtitle);
        QListWidgetItem *it = nullptr;
        if (showCovers) {
            it = new QListWidgetItem(duoshared::placeholderCoverIcon(50, 6), fullText, m_browserList);
            it->setSizeHint(QSize(0, 82));
        } else {
            it = new QListWidgetItem(fullText, m_browserList);
            it->setSizeHint(QSize(0, 62));
        }
        m_browserCoverKeys.append(e.coverKey);
        if (showCovers && m_client && !e.coverKey.isEmpty() && !e.coverUrl.isEmpty())
            m_client->requestCover(e.coverKey, e.coverUrl);
    }

    if (selectedRow >= 0 && selectedRow < m_browserList->count())
        m_browserList->setCurrentRow(selectedRow);
    m_suppressBrowserRowSignal = false;

    m_preMirrorPage = 3;
    if (!hasOpenDocument() && m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(3);
}

void ReadStageWindow::setBrowserSelectedRow(int row) {
    if (!m_browserList || row < 0 || row >= m_browserList->count())
        return;
    if (m_browserList->currentRow() == row)
        return;
    m_suppressBrowserRowSignal = true;
    m_browserList->setCurrentRow(row);
    m_suppressBrowserRowSignal = false;
}

void ReadStageWindow::updateBrowserItemText(int row, const QString &text) {
    if (!m_browserList || row < 0 || row >= m_browserList->count())
        return;
    m_browserList->item(row)->setText(text);
}

void ReadStageWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (cacheKey == m_expectedCoverKey)
        m_idleCoverLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, QSize(kStageCoverW, kStageCoverH), 14));
    if (m_browserList && !m_browserCoverKeys.isEmpty()) {
        const QIcon icon(duoshared::roundedCoverPixmap(pixmap, QSize(50, 72), 6));
        for (int i = 0; i < m_browserCoverKeys.size() && i < m_browserList->count(); ++i) {
            if (m_browserCoverKeys.at(i) == cacheKey)
                m_browserList->item(i)->setIcon(icon);
        }
    }
}

void ReadStageWindow::openDocument(const CalibreBook &book, const EpubDocument &doc, int chapterIdx, double scrollRatio) {
    m_book = book;
    m_doc = doc;
    m_requestedChapters.clear();
    m_chapterIdx = std::clamp(chapterIdx, 0, std::max(0, static_cast<int>(m_doc.chapters.size()) - 1));
    m_pendingScrollRatio = std::clamp(scrollRatio, 0.0, 1.0);
    m_preMirrorPage = 1;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(1);
    renderCurrentChapter();
}

void ReadStageWindow::openLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio) {
    EpubDocument doc;
    doc.valid = !novel.chapters.isEmpty();
    doc.title = novel.displayTitle();
    doc.author = novel.author.isEmpty() ? novel.pluginName : novel.author;
    const QString nKey = novel.uniqueKey();
    doc.chapters.reserve(novel.chapters.size());
    for (int i = 0; i < novel.chapters.size(); ++i) {
        const auto &src = novel.chapters.at(i);
        EpubChapter ch;
        ch.index = i;
        ch.href = src.path;
        ch.title = src.name.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : src.name;
        if (CalibreConfigStore::hasCachedChapterHtml(nKey, src.path))
            ch.htmlBody = CalibreConfigStore::loadCachedChapterHtml(nKey, src.path);
        doc.chapters.append(ch);
    }
    openDocument(novel.toReaderBook(), doc, chapterIdx, scrollRatio);
}

void ReadStageWindow::provideChapterHtml(const QString &bookKey, int chapterIdx, const QString &html, bool isPrefetch) {
    if (!hasOpenDocument() || m_book.uniqueKey() != bookKey)
        return;
    if (chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return;

    m_requestedChapters.remove(chapterIdx);
    const bool wasEmpty = m_doc.chapters[chapterIdx].htmlBody.trimmed().isEmpty();
    m_doc.chapters[chapterIdx].htmlBody = html;

    if (chapterIdx == m_chapterIdx && (wasEmpty || !isPrefetch)) {
        // Current chapter finished loading -> re-render cleanly at pending offset
        const double keepRatio = wasEmpty ? m_pendingScrollRatio : currentScrollRatio();
        m_pendingScrollRatio = keepRatio;
        renderCurrentChapter();
        return;
    }

    if (m_continuousScroll && !m_loadedSpans.isEmpty()) {
        if (chapterIdx == m_loadedSpans.last().chapterIdx + 1) {
            appendChapterToWindow(chapterIdx);
            updateHudPill();
        } else if (chapterIdx == m_loadedSpans.first().chapterIdx - 1) {
            QScrollBar *vb = m_textBrowser->verticalScrollBar();
            if (vb && vb->value() < 420)
                prependChapterToWindow(chapterIdx);
            updateHudPill();
        }
    }
}

void ReadStageWindow::closeDocument() {
    hideChapterScrub();
    if (hasOpenDocument()) {
        if (m_scrollEmitTimer)
            m_scrollEmitTimer->stop();
        Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, currentScrollRatio());
    }
    m_doc = EpubDocument{};
    m_loadedSpans.clear();
    m_requestedChapters.clear();
    m_chapterIdx = 0;
    m_preMirrorPage = (m_browserList && m_browserList->count() > 0) ? 3 : 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(m_preMirrorPage);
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

QPair<double, double> ReadStageWindow::chapterVerticalBounds(int chapterIdx) const {
    if (!m_textBrowser || m_loadedSpans.isEmpty())
        return {0.0, 1.0};
    QTextDocument *doc = m_textBrowser->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!layout)
        return {0.0, 1.0};

    for (int i = 0; i < m_loadedSpans.size(); ++i) {
        if (m_loadedSpans.at(i).chapterIdx == chapterIdx) {
            const double topY = layout->blockBoundingRect(m_loadedSpans.at(i).startAnchor.block()).top();
            double botY = layout->documentSize().height();
            if (i + 1 < m_loadedSpans.size())
                botY = layout->blockBoundingRect(m_loadedSpans.at(i + 1).startAnchor.block()).top();
            return {topY, std::max(topY + 1.0, botY)};
        }
    }
    return {0.0, std::max(1.0, layout->documentSize().height())};
}

int ReadStageWindow::chapterAtDocumentY(double docY) const {
    if (m_loadedSpans.isEmpty())
        return m_chapterIdx;
    QTextDocument *doc = m_textBrowser->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!layout)
        return m_chapterIdx;

    int active = m_loadedSpans.first().chapterIdx;
    for (const auto &span : m_loadedSpans) {
        const double topY = layout->blockBoundingRect(span.startAnchor.block()).top();
        if (docY >= topY - 12.0)
            active = span.chapterIdx;
        else
            break;
    }
    return active;
}

double ReadStageWindow::currentScrollRatio() const {
    if (!m_textBrowser || !hasOpenDocument())
        return 0.0;
    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    if (!m_continuousScroll || m_loadedSpans.size() <= 1) {
        if (vb->maximum() <= 0)
            return 0.0;
        return std::clamp(static_cast<double>(vb->value()) / static_cast<double>(vb->maximum()), 0.0, 1.0);
    }
    const auto [topY, botY] = chapterVerticalBounds(m_chapterIdx);
    const double spanH = std::max(1.0, (botY - topY) - static_cast<double>(m_textBrowser->viewport()->height()) * 0.35);
    return std::clamp((static_cast<double>(vb->value()) - topY) / spanH, 0.0, 1.0);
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

QVector<int> ReadStageWindow::loadedChapterIndices() const {
    QVector<int> out;
    out.reserve(m_loadedSpans.size());
    for (const auto &s : m_loadedSpans)
        out.append(s.chapterIdx);
    return out;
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

void ReadStageWindow::setContinuousScrollEnabled(bool enabled) {
    if (m_continuousScroll == enabled)
        return;
    const double ratio = currentScrollRatio();
    m_continuousScroll = enabled;
    if (hasOpenDocument()) {
        m_pendingScrollRatio = ratio;
        renderCurrentChapter();
    }
}

bool ReadStageWindow::isChapterLoadedInWindow(int chapterIdx) const {
    for (const auto &s : m_loadedSpans) {
        if (s.chapterIdx == chapterIdx)
            return true;
    }
    return false;
}

bool ReadStageWindow::hasChapterHtml(int chapterIdx) const {
    if (chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return false;
    return !m_doc.chapters.at(chapterIdx).htmlBody.trimmed().isEmpty();
}

bool ReadStageWindow::appendChapterToWindow(int chapterIdx) {
    if (!hasOpenDocument() || !hasChapterHtml(chapterIdx) || isChapterLoadedInWindow(chapterIdx))
        return false;

    m_suppressScrollTracking = true;
    QTextDocument *doc = m_textBrowser->document();
    QTextCursor cur(doc);
    cur.movePosition(QTextCursor::End);
    cur.insertBlock();
    QTextCursor startAnchor = cur;
    startAnchor.setKeepPositionOnInsert(true);
    cur.insertHtml(EpubReader::renderChapterFragment(
        m_doc.chapters.at(chapterIdx), m_doc, m_readerTheme, m_fontSizePx, m_lineHeightPct, true));
    startAnchor.setKeepPositionOnInsert(false);
    cur.movePosition(QTextCursor::End);
    QTextCursor endAnchor = cur;
    m_loadedSpans.append(LoadedChapterSpan{chapterIdx, startAnchor, endAnchor});
    m_suppressScrollTracking = false;
    return true;
}

bool ReadStageWindow::prependChapterToWindow(int chapterIdx) {
    if (!hasOpenDocument() || !hasChapterHtml(chapterIdx) || isChapterLoadedInWindow(chapterIdx))
        return false;

    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    QTextDocument *doc = m_textBrowser->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!vb || !doc || !layout)
        return false;

    m_suppressScrollTracking = true;
    const double oldDocH = layout->documentSize().height();
    const int oldScroll = vb->value();

    QTextCursor cur(doc);
    cur.movePosition(QTextCursor::Start);
    cur.insertHtml(EpubReader::renderChapterFragment(
        m_doc.chapters.at(chapterIdx), m_doc, m_readerTheme, m_fontSizePx, m_lineHeightPct, chapterIdx > 0));
    cur.insertBlock();

    QTextCursor startAnchor(doc);
    startAnchor.movePosition(QTextCursor::Start);
    QTextCursor endAnchor = cur;
    m_loadedSpans.prepend(LoadedChapterSpan{chapterIdx, startAnchor, endAnchor});

    // Compensate vertical scrollbar by the exact added pixel height so viewport never jumps!
    const double newDocH = layout->documentSize().height();
    const int delta = std::max(0, qRound(newDocH - oldDocH));
    vb->setValue(std::clamp(oldScroll + delta, vb->minimum(), vb->maximum()));
    m_suppressScrollTracking = false;
    return true;
}

void ReadStageWindow::trimDistantChapters() {
    if (!m_continuousScroll || m_loadedSpans.size() <= kMaxContinuousChapters)
        return;
    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    QTextDocument *doc = m_textBrowser->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!vb || !doc || !layout)
        return;

    // Trim chapters more than 2 behind current chapter to cap memory on 1000+ chapter web novels
    while (m_loadedSpans.size() > kMaxContinuousChapters &&
           m_loadedSpans.first().chapterIdx < m_chapterIdx - 2) {
        m_suppressScrollTracking = true;
        const double oldDocH = layout->documentSize().height();
        const int oldScroll = vb->value();

        const int cutEnd = m_loadedSpans.at(1).startAnchor.position();
        QTextCursor del(doc);
        del.setPosition(0);
        del.setPosition(std::max(0, cutEnd), QTextCursor::KeepAnchor);
        del.removeSelectedText();
        m_loadedSpans.removeFirst();

        const double newDocH = layout->documentSize().height();
        const int removed = std::max(0, qRound(oldDocH - newDocH));
        vb->setValue(std::clamp(oldScroll - removed, vb->minimum(), vb->maximum()));
        m_suppressScrollTracking = false;
    }
}

void ReadStageWindow::ensureContinuousBuffer() {
    if (!hasOpenDocument() || !m_continuousScroll || m_loadedSpans.isEmpty())
        return;

    const int total = m_doc.chapters.size();
    const int nextIdx = m_chapterIdx + 1;
    const int prevIdx = m_chapterIdx - 1;

    // Always pre-buffer next chapter (and append immediately once HTML is in memory!)
    if (nextIdx < total && !isChapterLoadedInWindow(nextIdx)) {
        if (hasChapterHtml(nextIdx)) {
            if (m_loadedSpans.last().chapterIdx + 1 == nextIdx)
                appendChapterToWindow(nextIdx);
        } else if (!m_requestedChapters.contains(nextIdx)) {
            m_requestedChapters.insert(nextIdx);
            Q_EMIT chapterContentRequested(m_book.uniqueKey(), nextIdx, true);
        }
    }

    // Always pre-buffer previous chapter in the background so scrolling upward is instantaneous!
    if (prevIdx >= 0 && !isChapterLoadedInWindow(prevIdx)) {
        if (!hasChapterHtml(prevIdx) && !m_requestedChapters.contains(prevIdx)) {
            m_requestedChapters.insert(prevIdx);
            Q_EMIT chapterContentRequested(m_book.uniqueKey(), prevIdx, true);
        } else if (hasChapterHtml(prevIdx)) {
            QScrollBar *vb = m_textBrowser->verticalScrollBar();
            if (vb && vb->value() < 360 && m_loadedSpans.first().chapterIdx - 1 == prevIdx)
                prependChapterToWindow(prevIdx);
        }
    }

    trimDistantChapters();
}

void ReadStageWindow::onCanvasScrolled() {
    if (m_suppressScrollTracking || !hasOpenDocument())
        return;

    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    if (!vb)
        return;

    if (m_continuousScroll && !m_loadedSpans.isEmpty()) {
        // Prepend previous chapter smoothly when user approaches top of first loaded chapter
        if (vb->value() < 320 && m_loadedSpans.first().chapterIdx > 0) {
            const int prevIdx = m_loadedSpans.first().chapterIdx - 1;
            if (hasChapterHtml(prevIdx)) {
                prependChapterToWindow(prevIdx);
            } else if (!m_requestedChapters.contains(prevIdx)) {
                m_requestedChapters.insert(prevIdx);
                Q_EMIT chapterContentRequested(m_book.uniqueKey(), prevIdx, true);
            }
        }

        // Detect crossing seamlessly into the next or previous chapter!
        const double vh = static_cast<double>(m_textBrowser->viewport()->height());
        const bool atBottom = (vb->maximum() > 0 && vb->value() >= vb->maximum() - 8);
        const double readY = static_cast<double>(vb->value()) + vh * (atBottom ? 0.55 : 0.28);
        const int activeCh = chapterAtDocumentY(readY);
        if (activeCh != m_chapterIdx && activeCh >= 0 && activeCh < m_doc.chapters.size()) {
            m_chapterIdx = activeCh;
            ensureContinuousBuffer();
            updateHudPill();
            Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, currentScrollRatio());
            return;
        }

        // Ensure next chapter is already appended when approaching bottom of last loaded chapter
        if (vb->maximum() > 0 && vb->value() > vb->maximum() - 600) {
            const int tailNext = m_loadedSpans.last().chapterIdx + 1;
            if (tailNext < m_doc.chapters.size()) {
                if (hasChapterHtml(tailNext))
                    appendChapterToWindow(tailNext);
                else if (!m_requestedChapters.contains(tailNext)) {
                    m_requestedChapters.insert(tailNext);
                    Q_EMIT chapterContentRequested(m_book.uniqueKey(), tailNext, true);
                }
            }
        }
    }

    updateHudPill();
    if (m_scrollEmitTimer)
        m_scrollEmitTimer->start();
}

void ReadStageWindow::renderCurrentChapter() {
    if (!hasOpenDocument())
        return;

    m_suppressScrollTracking = true;
    m_loadedSpans.clear();

    const EpubChapter &ch = m_doc.chapters.at(m_chapterIdx);
    const QString bg = EpubReader::readerBackgroundHex(m_readerTheme);
    m_textBrowser->setStyleSheet(QStringLiteral("QTextBrowser { background-color: %1; border: none; }").arg(bg));
    m_textBrowser->document()->setDefaultStyleSheet(
        EpubReader::readerStyleSheet(m_readerTheme, m_fontSizePx, m_lineHeightPct));
    m_textBrowser->setHtml(EpubReader::renderChapterHtml(ch, m_doc, m_readerTheme, m_fontSizePx, m_lineHeightPct));

    QTextDocument *doc = m_textBrowser->document();
    QTextCursor startAnchor(doc);
    startAnchor.movePosition(QTextCursor::Start);
    QTextCursor endAnchor(doc);
    endAnchor.movePosition(QTextCursor::End);
    m_loadedSpans.append(LoadedChapterSpan{m_chapterIdx, startAnchor, endAnchor});
    m_suppressScrollTracking = false;

    // Request current chapter content if this is an uncached LNReader chapter
    if (!hasChapterHtml(m_chapterIdx) && !m_requestedChapters.contains(m_chapterIdx)) {
        m_requestedChapters.insert(m_chapterIdx);
        Q_EMIT chapterContentRequested(m_book.uniqueKey(), m_chapterIdx, false);
    }

    // Pre-buffer next & previous chapters seamlessly!
    if (m_continuousScroll && hasChapterHtml(m_chapterIdx))
        ensureContinuousBuffer();

    QTimer::singleShot(0, this, &ReadStageWindow::applyPendingScroll);
    updateHudPill();
}

void ReadStageWindow::applyPendingScroll() {
    if (!hasOpenDocument() || !m_textBrowser)
        return;
    QScrollBar *vb = m_textBrowser->verticalScrollBar();
    if (!vb)
        return;
    m_suppressScrollTracking = true;
    if (!m_continuousScroll || m_loadedSpans.size() <= 1) {
        const int target = qRound(std::clamp(m_pendingScrollRatio, 0.0, 1.0) * std::max(0, vb->maximum()));
        vb->setValue(target);
    } else {
        const auto [topY, botY] = chapterVerticalBounds(m_chapterIdx);
        const double spanH = std::max(1.0, (botY - topY) - static_cast<double>(m_textBrowser->viewport()->height()) * 0.35);
        const int target = qRound(topY + std::clamp(m_pendingScrollRatio, 0.0, 1.0) * spanH);
        vb->setValue(std::clamp(target, vb->minimum(), vb->maximum()));
    }
    m_suppressScrollTracking = false;
    updateHudPill();
}

void ReadStageWindow::updateHudPill() {
    if (!hasOpenDocument()) {
        m_hudPill->clear();
        return;
    }
    const int pct = qRound(currentScrollRatio() * 100.0);
    QString bufNote;
    if (m_continuousScroll && m_loadedSpans.size() > 1) {
        bufNote = QStringLiteral("  ·  Continuous Ch %1–%2")
                      .arg(m_loadedSpans.first().chapterIdx + 1)
                      .arg(m_loadedSpans.last().chapterIdx + 1);
    }
    m_hudPill->setText(QStringLiteral("%1  ·  Ch %2 / %3 (%4)  ·  %5%%6")
                           .arg(m_doc.title)
                           .arg(m_chapterIdx + 1)
                           .arg(m_doc.chapters.size())
                           .arg(currentChapterTitle())
                           .arg(pct)
                           .arg(bufNote));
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
    m_lnEngine = new LnReaderEngine(this);
    m_lnEngine->setAllowSelfSignedSsl(m_cfg.allowSelfSignedSsl);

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
    for (QLineEdit *le : {m_serverEdit, m_userEdit, m_passEdit, m_searchEdit,
                          m_lnSourceSearchEdit, m_lnGlobalEdit, m_lnRepoUrlEdit,
                          m_lnPluginFilterEdit, m_newLibNameEdit, m_newLibUrlEdit,
                          m_newLibUserEdit, m_newLibPassEdit}) {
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
    connect(m_gamepad, &duoshared::DuoGamepad::dpadChanged, this, [this](int dx, int dy) {
        handleDpadState(dx, dy);
    });
    connect(m_gamepad, &duoshared::DuoGamepad::axesUpdated, this,
            [this](float lx, float ly, float rx, float ry, float, float) {
                m_lx = lx;
                m_ly = ly;
                m_rx = rx;
                m_ry = ry;
                ensureScrollLoopRunning();
            });

    // 60fps smooth scroll loop — automatically stops at 0.00% CPU when idle!
    m_stickTimer = new QTimer(this);
    m_stickTimer->setInterval(16);
    connect(m_stickTimer, &QTimer::timeout, this, &ReadDeckWindow::onStickTick);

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
        m_stage->setContinuousScrollEnabled(m_cfg.continuousScroll);
        connect(m_stage, &ReadStageWindow::readingPositionChanged, this, &ReadDeckWindow::onStagePositionChanged);
        connect(m_stage, &ReadStageWindow::chapterContentRequested, this, &ReadDeckWindow::onStageChapterContentRequested);
        connect(m_stage, &ReadStageWindow::browserRowSelected, this, &ReadDeckWindow::onStageBrowserRowSelected);
        connect(m_stage, &ReadStageWindow::browserRowActivated, this, &ReadDeckWindow::onStageBrowserRowActivated);
    }
    if (m_lnEngine) {
        connect(m_lnEngine, &LnReaderEngine::repositoryLoaded, this, &ReadDeckWindow::onLnRepositoryLoaded);
        connect(m_lnEngine, &LnReaderEngine::pluginInstalled, this, &ReadDeckWindow::onLnPluginInstalled);
        connect(m_lnEngine, &LnReaderEngine::pluginUninstalled, this, &ReadDeckWindow::onLnPluginUninstalled);
        connect(m_lnEngine, &LnReaderEngine::novelsListed, this, &ReadDeckWindow::onLnNovelsListed);
        connect(m_lnEngine, &LnReaderEngine::globalSearchChunk, this, &ReadDeckWindow::onLnGlobalSearchChunk);
        connect(m_lnEngine, &LnReaderEngine::globalSearchFinished, this, &ReadDeckWindow::onLnGlobalSearchFinished);
        connect(m_lnEngine, &LnReaderEngine::novelDetailsLoaded, this, &ReadDeckWindow::onLnNovelDetailsLoaded);
        connect(m_lnEngine, &LnReaderEngine::chapterContentLoaded, this, &ReadDeckWindow::onLnChapterContentLoaded);
        connect(m_lnEngine, &LnReaderEngine::chapterPrefetched, this, &ReadDeckWindow::onLnChapterPrefetched);
    }

    rebuildLibrarySwitcherBar();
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
    auto *titleLbl = new QLabel(QStringLiteral("DuoRead  ·  Calibre-Web & LNReader"), page);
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

    // Step 0: Calibre-Web Server URL OR quick-start LNReader / Offline library
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 18, 20, 18);
    s0Lay->setSpacing(12);

    auto *s0Title = new QLabel(QStringLiteral("Step 1 of 2  ·  Connect Calibre-Web or Create a Library"), step0);
    s0Title->setObjectName(QStringLiteral("SectionHeading"));
    auto *s0Hint = new QLabel(
        QStringLiteral("Enter a Calibre-Web host:port (HTTP/HTTPS probed automatically), or jump straight into an LNReader plugin library."),
        step0);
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
        if (m_client) m_client->setConfig(m_cfg);
        if (m_lnEngine) m_lnEngine->setAllowSelfSignedSsl(on);
    });

    m_probeStatusLabel = new QLabel(step0);
    m_probeStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_probeStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Check Server →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_probeBtn->setMinimumHeight(50);
    connect(m_probeBtn, &QPushButton::clicked, this, &ReadDeckWindow::onProbeClicked);

    auto *lnQuickBtn = new QPushButton(QStringLiteral("+ LNReader Library"), step0);
    lnQuickBtn->setMinimumHeight(50);
    connect(lnQuickBtn, &QPushButton::clicked, this, [this]() {
        LibraryProfile p;
        p.id = makeLibraryId(QStringLiteral("Light Novels"));
        p.name = QStringLiteral("Light Novels");
        p.type = LibraryType::LnReader;
        addLibraryProfile(p, true);
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
        switchLnSubPage(3); // Open Plugins & Repos tab ready for user repo URL
    });

    auto *offlineEnterBtn = new QPushButton(QStringLiteral("Offline Library"), step0);
    offlineEnterBtn->setMinimumHeight(50);
    connect(offlineEnterBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
        m_libraryModeStack->setCurrentIndex(0);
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
    s0Btns->addWidget(lnQuickBtn);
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
    m_readerChapterMeta = new QLabel(QStringLiteral("Select a book or light novel from Library to begin reading."), infoCard);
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
        if (m_currentBook.isLnNovel) {
            const int ch = m_stage->currentChapterIndex();
            if (ch >= 0 && ch < m_lnReadingNovel.chapters.size())
                m_lnReadingNovel.chapters[ch].read = m_currentBook.isRead;
            if (m_lnReadingNovel.inLibrary)
                CalibreConfigStore::saveLnNovel(m_lnReadingNovel);
            CalibreConfigStore::saveReadingProgress(m_currentBook.uniqueKey(), ch, m_stage->currentScrollRatio(), m_currentBook.isRead);
        } else if (m_client) {
            m_client->toggleReadStatus(m_currentBook, m_currentBook.isRead);
        }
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
        if (m_currentBook.isLnNovel) {
            // Prefetch next 10 chapters offline for current web novel!
            const int cur = m_stage->currentChapterIndex();
            const int end = std::min(static_cast<int>(m_lnReadingNovel.chapters.size()), cur + 10);
            for (int i = cur; i < end; ++i) {
                m_lnEngine->prefetchChapter(m_lnReadingNovel.libraryId,
                                            m_lnReadingNovel.pluginId,
                                            m_lnReadingNovel.uniqueKey(),
                                            m_lnReadingNovel.chapters.at(i).path,
                                            i);
            }
            m_readerChapterMeta->setText(QStringLiteral("Caching Ch %1–%2 for offline reading…").arg(cur + 1).arg(end));
            return;
        }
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
        if (m_currentBook.isLnNovel && m_lnReadingNovel.inLibrary)
            CalibreConfigStore::saveLnNovel(m_lnReadingNovel);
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
    lay->setContentsMargins(4, 2, 4, 4);
    lay->setSpacing(6);

    // Multi-Library Switcher Strip (arbitrary user-named libraries + Manage button)
    m_libraryBarWrap = new QWidget(tab);
    m_libraryBarLay = new QHBoxLayout(m_libraryBarWrap);
    m_libraryBarLay->setContentsMargins(0, 0, 0, 0);
    m_libraryBarLay->setSpacing(6);
    lay->addWidget(m_libraryBarWrap);

    // Stacked Library Mode Views: 0=Calibre OPDS, 1=LNReader, 2=Local EPUBs, 3=Library Manager
    m_libraryModeStack = new QStackedWidget(tab);
    m_libraryModeStack->addWidget(createCalibreLibraryPane(m_libraryModeStack));
    m_libraryModeStack->addWidget(createLnReaderLibraryPane(m_libraryModeStack));
    m_libraryModeStack->addWidget(createLocalEpubsPane(m_libraryModeStack));
    m_libraryModeStack->addWidget(createLibraryManagerPane(m_libraryModeStack));
    lay->addWidget(m_libraryModeStack, 1);

    return tab;
}

QWidget *ReadDeckWindow::createCalibreLibraryPane(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Row 1: Catalog sub-tabs
    auto *catRow = new QHBoxLayout();
    catRow->setSpacing(8);

    m_catAllBtn = new QPushButton(QStringLiteral("Catalog"), pane);
    m_catNewBtn = new QPushButton(QStringLiteral("New"), pane);
    m_catOfflineBtn = new QPushButton(QStringLiteral("Offline Copies"), pane);
    for (QPushButton *b : {m_catAllBtn, m_catNewBtn, m_catOfflineBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(40);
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
    m_searchEdit = new QLineEdit(pane);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search Calibre library..."));
    m_searchEdit->setMinimumHeight(42);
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

    m_searchOskBtn = new QPushButton(QStringLiteral("⌨"), pane);
    m_searchOskBtn->setMinimumSize(46, 42);
    connect(m_searchOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_searchBtn = new QPushButton(QStringLiteral("Go"), pane);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_searchBtn->setMinimumSize(68, 42);
    connect(m_searchBtn, &QPushButton::clicked, this, runSearch);

    searchRow->addWidget(m_searchEdit, 1);
    searchRow->addWidget(m_searchOskBtn);
    searchRow->addWidget(m_searchBtn);
    lay->addLayout(searchRow);

    m_booksList = new QListWidget(pane);
    m_booksList->setIconSize(QSize(kListCoverW, kListCoverH));
    constrainListWidget(m_booksList);
    duoshared::attachAlphabetFastScroll(
        m_booksList,
        QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex),
        8,
        [this]() { return m_activeCatalogMode != QLatin1String("new"); });
    connect(m_booksList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_books.size()) {
            m_selectedBook = m_books.at(row);
            if (m_stage && !m_stage->hasOpenDocument()) {
                if (m_lastDualScreen)
                    m_stage->setBrowserSelectedRow(row);
                else if (!m_selectedBook.isSubsection)
                    m_stage->showBookIdle(m_selectedBook);
            }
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
    m_opdsBackBtn = new QPushButton(QStringLiteral("← Back"), pane);
    m_opdsBackBtn->setMinimumHeight(46);
    m_opdsBackBtn->hide();
    connect(m_opdsBackBtn, &QPushButton::clicked, this, [this]() {
        if (m_opdsHistory.isEmpty())
            return;
        const QString prev = m_opdsHistory.takeLast();
        navigateOpds(prev, false);
    });

    m_nextPageBtn = new QPushButton(QStringLiteral("Next →"), pane);
    m_nextPageBtn->setMinimumHeight(46);
    m_nextPageBtn->hide();
    connect(m_nextPageBtn, &QPushButton::clicked, this, [this]() {
        if (!m_nextOpdsUrl.isEmpty())
            navigateOpds(m_nextOpdsUrl, true);
    });

    m_bookSummaryLabel = new QLabel(QStringLiteral("Pick a book to preview or read."), pane);
    m_bookSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_bookSummaryLabel);

    m_downloadSelectedBtn = new QPushButton(QStringLiteral("Save Offline"), pane);
    m_downloadSelectedBtn->setMinimumHeight(46);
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

    m_openSelectedBtn = new QPushButton(QStringLiteral("Open Book"), pane);
    m_openSelectedBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_openSelectedBtn->setMinimumHeight(46);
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

    return pane;
}

QWidget *ReadDeckWindow::createLnReaderLibraryPane(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // LNReader Sub-Navigation Pills
    auto *navRow = new QHBoxLayout();
    navRow->setSpacing(6);
    m_lnMyNovelsBtn = new QPushButton(QStringLiteral("My Novels"), pane);
    m_lnBrowseBtn = new QPushButton(QStringLiteral("Browse Sources"), pane);
    m_lnGlobalSearchBtn = new QPushButton(QStringLiteral("Global Search"), pane);
    m_lnPluginsBtn = new QPushButton(QStringLiteral("Plugins && Repos"), pane);
    for (QPushButton *b : {m_lnMyNovelsBtn, m_lnBrowseBtn, m_lnGlobalSearchBtn, m_lnPluginsBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(38);
        navRow->addWidget(b, 1);
    }
    lay->addLayout(navRow);

    connect(m_lnMyNovelsBtn, &QPushButton::clicked, this, [this]() { switchLnSubPage(0); });
    connect(m_lnBrowseBtn, &QPushButton::clicked, this, [this]() { switchLnSubPage(1); });
    connect(m_lnGlobalSearchBtn, &QPushButton::clicked, this, [this]() { switchLnSubPage(2); });
    connect(m_lnPluginsBtn, &QPushButton::clicked, this, [this]() { switchLnSubPage(3); });

    m_lnSubStack = new QStackedWidget(pane);
    lay->addWidget(m_lnSubStack, 1);

    // --- Sub 0: My Novels (Saved Light Novel Library) ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        m_lnSavedList = new QListWidget(sub);
        m_lnSavedList->setIconSize(QSize(kListCoverW, kListCoverH));
        constrainListWidget(m_lnSavedList);
        duoshared::attachAlphabetFastScroll(
            m_lnSavedList, QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex), 8);
        connect(m_lnSavedList, &QListWidget::currentRowChanged, this, [this](int row) {
            const bool valid = (row >= 0 && row < m_lnSavedNovels.size());
            m_lnOpenSavedBtn->setEnabled(valid);
            m_lnRemoveSavedBtn->setEnabled(valid);
            if (valid && m_stage && !m_stage->hasOpenDocument()) {
                if (m_lastDualScreen)
                    m_stage->setBrowserSelectedRow(row);
                else
                    m_stage->showLnNovelIdle(m_lnSavedNovels.at(row));
            }
        });
        connect(m_lnSavedList, &QListWidget::itemDoubleClicked, this, [this]() {
            m_lnOpenSavedBtn->click();
        });
        sl->addWidget(m_lnSavedList, 1);

        auto *foot = new QHBoxLayout();
        m_lnSavedStatusLabel = new QLabel(QStringLiteral("No saved novels yet. Add a plugin repo under Plugins & Repos."), sub);
        m_lnSavedStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnSavedStatusLabel);

        m_lnRefreshAllBtn = new QPushButton(QStringLiteral("↻ Updates"), sub);
        m_lnRefreshAllBtn->setMinimumHeight(44);
        connect(m_lnRefreshAllBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnSavedNovels.isEmpty())
                return;
            setLoading(true);
            m_lnSavedStatusLabel->setText(QStringLiteral("Checking %1 saved novels for new chapters…").arg(m_lnSavedNovels.size()));
            for (const auto &n : m_lnSavedNovels)
                m_lnEngine->fetchNovelDetails(n.libraryId, n.pluginId, n.path);
        });

        m_lnRemoveSavedBtn = new QPushButton(QStringLiteral("Remove"), sub);
        m_lnRemoveSavedBtn->setMinimumHeight(44);
        m_lnRemoveSavedBtn->setEnabled(false);
        connect(m_lnRemoveSavedBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnSavedList->currentRow();
            if (row < 0 || row >= m_lnSavedNovels.size())
                return;
            const auto n = m_lnSavedNovels.at(row);
            CalibreConfigStore::removeLnNovel(n.libraryId, n.uniqueKey());
            refreshLnSavedNovels();
        });

        m_lnOpenSavedBtn = new QPushButton(QStringLiteral("Open Novel"), sub);
        m_lnOpenSavedBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnOpenSavedBtn->setMinimumHeight(44);
        m_lnOpenSavedBtn->setEnabled(false);
        connect(m_lnOpenSavedBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnSavedList->currentRow();
            if (row >= 0 && row < m_lnSavedNovels.size())
                openLnNovelDetail(m_lnSavedNovels.at(row));
        });

        foot->addWidget(m_lnSavedStatusLabel, 1);
        foot->addWidget(m_lnRefreshAllBtn);
        foot->addWidget(m_lnRemoveSavedBtn);
        foot->addWidget(m_lnOpenSavedBtn);
        sl->addLayout(foot);
        m_lnSubStack->addWidget(sub);
    }

    // --- Sub 1: Browse Sources (Installed Plugin -> Popular / Latest / Search) ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        auto *topRow = new QHBoxLayout();
        topRow->setSpacing(6);
        m_lnPluginSelector = new QComboBox(sub);
        m_lnPluginSelector->setMinimumHeight(40);
        constrainComboBox(m_lnPluginSelector, 10);
        connect(m_lnPluginSelector, &QComboBox::currentIndexChanged, this, [this]() {
            m_lnBrowseSearchQuery.clear();
            m_lnSourceSearchEdit->clear();
            loadLnBrowsePage(1);
        });

        m_lnPopularBtn = new QPushButton(QStringLiteral("Popular"), sub);
        m_lnPopularBtn->setCheckable(true);
        m_lnPopularBtn->setChecked(true);
        m_lnPopularBtn->setMinimumHeight(40);
        connect(m_lnPopularBtn, &QPushButton::clicked, this, [this]() {
            m_lnBrowseLatest = false;
            m_lnBrowseSearchQuery.clear();
            m_lnPopularBtn->setChecked(true);
            m_lnLatestBtn->setChecked(false);
            loadLnBrowsePage(1);
        });

        m_lnLatestBtn = new QPushButton(QStringLiteral("Latest"), sub);
        m_lnLatestBtn->setCheckable(true);
        m_lnLatestBtn->setMinimumHeight(40);
        connect(m_lnLatestBtn, &QPushButton::clicked, this, [this]() {
            m_lnBrowseLatest = true;
            m_lnBrowseSearchQuery.clear();
            m_lnPopularBtn->setChecked(false);
            m_lnLatestBtn->setChecked(true);
            loadLnBrowsePage(1);
        });

        topRow->addWidget(m_lnPluginSelector, 1);
        topRow->addWidget(m_lnPopularBtn);
        topRow->addWidget(m_lnLatestBtn);
        sl->addLayout(topRow);

        auto *srchRow = new QHBoxLayout();
        srchRow->setSpacing(6);
        m_lnSourceSearchEdit = new QLineEdit(sub);
        m_lnSourceSearchEdit->setPlaceholderText(QStringLiteral("Search selected plugin source..."));
        m_lnSourceSearchEdit->setMinimumHeight(40);
        auto runPluginSearch = [this]() {
            m_lnBrowseSearchQuery = m_lnSourceSearchEdit->text().trimmed();
            duoshared::DuoOskWatcher::hideOsk();
            loadLnBrowsePage(1);
        };
        connect(m_lnSourceSearchEdit, &QLineEdit::returnPressed, this, runPluginSearch);
        m_lnSourceSearchBtn = new QPushButton(QStringLiteral("Search"), sub);
        m_lnSourceSearchBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnSourceSearchBtn->setMinimumHeight(40);
        connect(m_lnSourceSearchBtn, &QPushButton::clicked, this, runPluginSearch);
        srchRow->addWidget(m_lnSourceSearchEdit, 1);
        srchRow->addWidget(m_lnSourceSearchBtn);
        sl->addLayout(srchRow);

        m_lnBrowseList = new QListWidget(sub);
        m_lnBrowseList->setIconSize(QSize(kListCoverW, kListCoverH));
        constrainListWidget(m_lnBrowseList);
        connect(m_lnBrowseList, &QListWidget::currentRowChanged, this, [this](int row) {
            const bool valid = (row >= 0 && row < m_lnBrowseNovels.size());
            m_lnBrowseOpenBtn->setEnabled(valid);
            if (valid && m_stage && !m_stage->hasOpenDocument()) {
                if (m_lastDualScreen)
                    m_stage->setBrowserSelectedRow(row);
                else
                    m_stage->showLnNovelIdle(m_lnBrowseNovels.at(row));
            }
        });
        connect(m_lnBrowseList, &QListWidget::itemDoubleClicked, this, [this]() {
            m_lnBrowseOpenBtn->click();
        });
        sl->addWidget(m_lnBrowseList, 1);

        auto *foot = new QHBoxLayout();
        m_lnBrowsePrevBtn = new QPushButton(QStringLiteral("← Prev"), sub);
        m_lnBrowsePrevBtn->setMinimumHeight(44);
        m_lnBrowsePrevBtn->setEnabled(false);
        connect(m_lnBrowsePrevBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnBrowsePage > 1)
                loadLnBrowsePage(m_lnBrowsePage - 1);
        });
        m_lnBrowseNextBtn = new QPushButton(QStringLiteral("Next →"), sub);
        m_lnBrowseNextBtn->setMinimumHeight(44);
        connect(m_lnBrowseNextBtn, &QPushButton::clicked, this, [this]() {
            loadLnBrowsePage(m_lnBrowsePage + 1);
        });
        m_lnBrowseStatusLabel = new QLabel(QStringLiteral("Install a plugin in Plugins & Repos to browse sources."), sub);
        m_lnBrowseStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnBrowseStatusLabel);
        m_lnBrowseOpenBtn = new QPushButton(QStringLiteral("Open Novel"), sub);
        m_lnBrowseOpenBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnBrowseOpenBtn->setMinimumHeight(44);
        m_lnBrowseOpenBtn->setEnabled(false);
        connect(m_lnBrowseOpenBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnBrowseList->currentRow();
            if (row >= 0 && row < m_lnBrowseNovels.size())
                openLnNovelDetail(m_lnBrowseNovels.at(row));
        });
        foot->addWidget(m_lnBrowsePrevBtn);
        foot->addWidget(m_lnBrowseNextBtn);
        foot->addWidget(m_lnBrowseStatusLabel, 1);
        foot->addWidget(m_lnBrowseOpenBtn);
        sl->addLayout(foot);
        m_lnSubStack->addWidget(sub);
    }

    // --- Sub 2: Global Search Across All Installed Plugins ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        auto *top = new QHBoxLayout();
        m_lnGlobalEdit = new QLineEdit(sub);
        m_lnGlobalEdit->setPlaceholderText(QStringLiteral("Search across ALL installed plugins in this library..."));
        m_lnGlobalEdit->setMinimumHeight(42);
        auto runGlobal = [this]() {
            const QString q = m_lnGlobalEdit->text().trimmed();
            const QString libId = currentLnLibraryId();
            if (q.isEmpty() || libId.isEmpty())
                return;
            duoshared::DuoOskWatcher::hideOsk();
            m_lnGlobalNovels.clear();
            m_lnGlobalList->clear();
            m_lnGlobalOpenBtn->setEnabled(false);
            m_lnGlobalStatusLabel->setText(QStringLiteral("Searching all installed plugins for \"%1\"…").arg(q));
            setLoading(true);
            m_lnEngine->globalSearch(libId, q);
        };
        connect(m_lnGlobalEdit, &QLineEdit::returnPressed, this, runGlobal);
        m_lnGlobalGoBtn = new QPushButton(QStringLiteral("Search All"), sub);
        m_lnGlobalGoBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnGlobalGoBtn->setMinimumHeight(42);
        connect(m_lnGlobalGoBtn, &QPushButton::clicked, this, runGlobal);
        top->addWidget(m_lnGlobalEdit, 1);
        top->addWidget(m_lnGlobalGoBtn);
        sl->addLayout(top);

        m_lnGlobalList = new QListWidget(sub);
        m_lnGlobalList->setIconSize(QSize(kListCoverW, kListCoverH));
        constrainListWidget(m_lnGlobalList);
        connect(m_lnGlobalList, &QListWidget::currentRowChanged, this, [this](int row) {
            const bool valid = (row >= 0 && row < m_lnGlobalNovels.size());
            m_lnGlobalOpenBtn->setEnabled(valid);
            if (valid && m_stage && !m_stage->hasOpenDocument()) {
                if (m_lastDualScreen)
                    m_stage->setBrowserSelectedRow(row);
                else
                    m_stage->showLnNovelIdle(m_lnGlobalNovels.at(row));
            }
        });
        connect(m_lnGlobalList, &QListWidget::itemDoubleClicked, this, [this]() {
            m_lnGlobalOpenBtn->click();
        });
        sl->addWidget(m_lnGlobalList, 1);

        auto *foot = new QHBoxLayout();
        m_lnGlobalStatusLabel = new QLabel(QStringLiteral("Enter a title to search across every installed plugin."), sub);
        m_lnGlobalStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnGlobalStatusLabel);
        m_lnGlobalOpenBtn = new QPushButton(QStringLiteral("Open Novel"), sub);
        m_lnGlobalOpenBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnGlobalOpenBtn->setMinimumHeight(44);
        m_lnGlobalOpenBtn->setEnabled(false);
        connect(m_lnGlobalOpenBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnGlobalList->currentRow();
            if (row >= 0 && row < m_lnGlobalNovels.size())
                openLnNovelDetail(m_lnGlobalNovels.at(row));
        });
        foot->addWidget(m_lnGlobalStatusLabel, 1);
        foot->addWidget(m_lnGlobalOpenBtn);
        sl->addLayout(foot);
        m_lnSubStack->addWidget(sub);
    }

    // --- Sub 3: Plugins & Repositories (zero-overflow touch controls + full DSI-1 gallery) ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        // Row 1: Compact Filter + Language Filter + Alphabetical Sort + Collapsible Repos Toggle
        auto *filterRow = new QHBoxLayout();
        filterRow->setSpacing(6);

        m_lnPluginFilterEdit = new QLineEdit(sub);
        m_lnPluginFilterEdit->setPlaceholderText(QStringLiteral("Filter sources..."));
        m_lnPluginFilterEdit->setMinimumHeight(40);
        m_lnPluginFilterEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(m_lnPluginFilterEdit, &QLineEdit::textChanged, this, [this]() { applyLnPluginFilter(); });

        m_lnLangCombo = new QComboBox(sub);
        m_lnLangCombo->setMinimumHeight(40);
        m_lnLangCombo->setMaximumWidth(148);
        constrainComboBox(m_lnLangCombo, 6);
        m_lnLangCombo->addItem(QStringLiteral("All Langs"), QString());
        connect(m_lnLangCombo, &QComboBox::currentIndexChanged, this, [this]() { applyLnPluginFilter(); });

        m_lnSortBtn = new QPushButton(QStringLiteral("Sort: A–Z"), sub);
        m_lnSortBtn->setMinimumHeight(40);
        m_lnSortBtn->setMaximumWidth(116);
        connect(m_lnSortBtn, &QPushButton::clicked, this, [this]() {
            m_lnSortAlpha = !m_lnSortAlpha;
            m_lnSortBtn->setText(m_lnSortAlpha ? QStringLiteral("Sort: A–Z") : QStringLiteral("Installed ↑"));
            applyLnPluginFilter();
        });

        m_lnToggleReposBtn = new QPushButton(QStringLiteral("Repos ▾"), sub);
        m_lnToggleReposBtn->setCheckable(true);
        m_lnToggleReposBtn->setMinimumHeight(40);
        m_lnToggleReposBtn->setMaximumWidth(108);
        connect(m_lnToggleReposBtn, &QPushButton::toggled, this, [this](bool on) {
            if (m_lnReposCard)
                m_lnReposCard->setVisible(on);
        });

        filterRow->addWidget(m_lnPluginFilterEdit, 1);
        filterRow->addWidget(m_lnLangCombo);
        filterRow->addWidget(m_lnSortBtn);
        filterRow->addWidget(m_lnToggleReposBtn);
        sl->addLayout(filterRow);

        // Collapsible Repository URL Card (hidden once repos exist so screen stays spacious!)
        m_lnReposCard = new QFrame(sub);
        m_lnReposCard->setObjectName(QStringLiteral("CardFrame"));
        auto *rLay = new QVBoxLayout(m_lnReposCard);
        rLay->setContentsMargins(10, 8, 10, 8);
        rLay->setSpacing(6);

        auto *addRepoRow = new QHBoxLayout();
        addRepoRow->setSpacing(6);
        m_lnRepoUrlEdit = new QLineEdit(m_lnReposCard);
        m_lnRepoUrlEdit->setPlaceholderText(QStringLiteral("Paste LNReader plugins.min.json repository URL..."));
        m_lnRepoUrlEdit->setMinimumHeight(38);
        auto addRepoAction = [this]() {
            const QString url = m_lnRepoUrlEdit->text().trimmed();
            const QString libId = currentLnLibraryId();
            if (url.isEmpty() || libId.isEmpty())
                return;
            duoshared::DuoOskWatcher::hideOsk();
            if (auto *lib = m_cfg.findLibraryMut(libId)) {
                if (!lib->repoUrls.contains(url)) {
                    lib->repoUrls.append(url);
                    CalibreConfigStore::saveConfig(m_cfg);
                }
            }
            m_lnRepoUrlEdit->clear();
            refreshLnRepoCombo();
            m_lnPluginStatusLabel->setText(QStringLiteral("Syncing plugin repository…"));
            setLoading(true);
            m_lnEngine->fetchRepository(libId, url);
        };
        connect(m_lnRepoUrlEdit, &QLineEdit::returnPressed, this, addRepoAction);

        m_lnAddRepoBtn = new QPushButton(QStringLiteral("+ Add"), m_lnReposCard);
        m_lnAddRepoBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnAddRepoBtn->setMinimumHeight(38);
        connect(m_lnAddRepoBtn, &QPushButton::clicked, this, addRepoAction);
        addRepoRow->addWidget(m_lnRepoUrlEdit, 1);
        addRepoRow->addWidget(m_lnAddRepoBtn);
        rLay->addLayout(addRepoRow);

        auto *repoCtrlRow = new QHBoxLayout();
        repoCtrlRow->setSpacing(6);
        m_lnRepoCombo = new QComboBox(m_lnReposCard);
        m_lnRepoCombo->setMinimumHeight(38);
        constrainComboBox(m_lnRepoCombo, 10);

        m_lnRefreshRepoBtn = new QPushButton(QStringLiteral("↻ Sync"), m_lnReposCard);
        m_lnRefreshRepoBtn->setMinimumHeight(38);
        connect(m_lnRefreshRepoBtn, &QPushButton::clicked, this, [this]() {
            const QString libId = currentLnLibraryId();
            const QString url = m_lnRepoCombo->currentData().toString().trimmed();
            const QString effUrl = url.isEmpty() ? m_lnRepoCombo->currentText().trimmed() : url;
            if (libId.isEmpty() || effUrl.isEmpty())
                return;
            m_lnPluginStatusLabel->setText(QStringLiteral("Refreshing plugins.min.json…"));
            setLoading(true);
            m_lnEngine->fetchRepository(libId, effUrl);
        });

        m_lnRemoveRepoBtn = new QPushButton(QStringLiteral("Remove"), m_lnReposCard);
        m_lnRemoveRepoBtn->setObjectName(QStringLiteral("DangerButton"));
        m_lnRemoveRepoBtn->setMinimumHeight(38);
        connect(m_lnRemoveRepoBtn, &QPushButton::clicked, this, [this]() {
            const QString libId = currentLnLibraryId();
            const QString url = m_lnRepoCombo->currentData().toString().trimmed();
            const QString effUrl = url.isEmpty() ? m_lnRepoCombo->currentText().trimmed() : url;
            if (auto *lib = m_cfg.findLibraryMut(libId)) {
                lib->repoUrls.removeAll(effUrl);
                CalibreConfigStore::saveConfig(m_cfg);
                refreshLnRepoCombo();
            }
        });

        repoCtrlRow->addWidget(m_lnRepoCombo, 1);
        repoCtrlRow->addWidget(m_lnRefreshRepoBtn);
        repoCtrlRow->addWidget(m_lnRemoveRepoBtn);
        rLay->addLayout(repoCtrlRow);
        sl->addWidget(m_lnReposCard);

        // Selected Source Touch Action Card (prominent on DP-1 while DSI-1 shows full-screen list!)
        m_lnPluginDetailCard = new QFrame(sub);
        m_lnPluginDetailCard->setObjectName(QStringLiteral("CardFrame"));
        auto *dLay = new QVBoxLayout(m_lnPluginDetailCard);
        dLay->setContentsMargins(14, 12, 14, 12);
        dLay->setSpacing(8);

        m_lnPluginDetailTitle = new QLabel(QStringLiteral("Select a source on the top screen"), m_lnPluginDetailCard);
        m_lnPluginDetailTitle->setObjectName(QStringLiteral("SectionHeading"));
        constrainLabel(m_lnPluginDetailTitle);

        m_lnPluginDetailMeta = new QLabel(
            QStringLiteral("Tap a source on the top screen to inspect it, or double-tap any source to install / browse immediately."),
            m_lnPluginDetailCard);
        m_lnPluginDetailMeta->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnPluginDetailMeta);

        auto *actRow = new QHBoxLayout();
        actRow->setSpacing(8);

        m_lnInstallPluginBtn = new QPushButton(QStringLiteral("Install Source"), m_lnPluginDetailCard);
        m_lnInstallPluginBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnInstallPluginBtn->setMinimumHeight(50);
        m_lnInstallPluginBtn->setEnabled(false);
        connect(m_lnInstallPluginBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnPluginsList->currentRow();
            const QString libId = currentLnLibraryId();
            if (row < 0 || row >= m_lnFilteredRepoPlugins.size() || libId.isEmpty())
                return;
            const auto meta = m_lnFilteredRepoPlugins.at(row);
            m_lnPluginStatusLabel->setText(QStringLiteral("Downloading & verifying %1 in QuickJS…").arg(meta.name));
            setLoading(true);
            m_lnEngine->installPlugin(libId, meta);
        });

        m_lnBrowseThisPluginBtn = new QPushButton(QStringLiteral("Browse Source →"), m_lnPluginDetailCard);
        m_lnBrowseThisPluginBtn->setMinimumHeight(50);
        m_lnBrowseThisPluginBtn->setEnabled(false);
        connect(m_lnBrowseThisPluginBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnPluginsList->currentRow();
            if (row < 0 || row >= m_lnFilteredRepoPlugins.size())
                return;
            const auto &p = m_lnFilteredRepoPlugins.at(row);
            if (!p.installed)
                return;
            switchLnSubPage(1);
            const int selIdx = m_lnPluginSelector->findData(p.id);
            if (selIdx >= 0)
                m_lnPluginSelector->setCurrentIndex(selIdx);
        });

        m_lnUninstallPluginBtn = new QPushButton(QStringLiteral("Uninstall"), m_lnPluginDetailCard);
        m_lnUninstallPluginBtn->setObjectName(QStringLiteral("DangerButton"));
        m_lnUninstallPluginBtn->setMinimumHeight(50);
        m_lnUninstallPluginBtn->setEnabled(false);
        connect(m_lnUninstallPluginBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnPluginsList->currentRow();
            const QString libId = currentLnLibraryId();
            if (row < 0 || row >= m_lnFilteredRepoPlugins.size() || libId.isEmpty())
                return;
            m_lnEngine->uninstallPlugin(libId, m_lnFilteredRepoPlugins.at(row).id);
        });

        actRow->addWidget(m_lnInstallPluginBtn, 2);
        actRow->addWidget(m_lnBrowseThisPluginBtn, 2);
        actRow->addWidget(m_lnUninstallPluginBtn, 1);

        dLay->addWidget(m_lnPluginDetailTitle);
        dLay->addWidget(m_lnPluginDetailMeta);
        dLay->addLayout(actRow);
        sl->addWidget(m_lnPluginDetailCard);

        // Local list (hidden in dual-screen mode since DSI-1 shows full-screen gallery; shown in single-screen!)
        m_lnPluginsList = new QListWidget(sub);
        constrainListWidget(m_lnPluginsList);
        duoshared::attachAlphabetFastScroll(
            m_lnPluginsList, QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex), 8);
        connect(m_lnPluginsList, &QListWidget::currentRowChanged, this, [this](int row) {
            updateSelectedLnPluginCard(row);
            if (m_lastDualScreen && m_stage && !m_stage->hasOpenDocument() && row >= 0)
                m_stage->setBrowserSelectedRow(row);
        });
        connect(m_lnPluginsList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
            if (item)
                activateLnPluginRow(m_lnPluginsList->row(item));
        });
        sl->addWidget(m_lnPluginsList, 1);

        m_lnPluginStatusLabel = new QLabel(
            QStringLiteral("No plugins are pre-installed. Tap Repos above to add a plugins.min.json URL."), sub);
        m_lnPluginStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnPluginStatusLabel);
        sl->addWidget(m_lnPluginStatusLabel);
        m_lnSubStack->addWidget(sub);
    }

    // --- Sub 4: Novel Detail & Chapter List ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        auto *top = new QHBoxLayout();
        m_lnDetailBackBtn = new QPushButton(QStringLiteral("← Back"), sub);
        m_lnDetailBackBtn->setMinimumHeight(40);
        connect(m_lnDetailBackBtn, &QPushButton::clicked, this, [this]() {
            switchLnSubPage(m_lnPrevSubPage);
        });
        m_lnDetailTitleLabel = new QLabel(QStringLiteral("Novel"), sub);
        m_lnDetailTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
        constrainLabel(m_lnDetailTitleLabel);
        top->addWidget(m_lnDetailBackBtn);
        top->addWidget(m_lnDetailTitleLabel, 1);
        sl->addLayout(top);

        auto *metaRow = new QHBoxLayout();
        m_lnDetailMetaLabel = new QLabel(sub);
        m_lnDetailMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnDetailMetaLabel);

        m_lnToggleLibraryBtn = new QPushButton(QStringLiteral("+ Library"), sub);
        m_lnToggleLibraryBtn->setMinimumHeight(40);
        connect(m_lnToggleLibraryBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.path.isEmpty())
                return;
            m_lnActiveNovel.inLibrary = !m_lnActiveNovel.inLibrary;
            if (m_lnActiveNovel.inLibrary)
                CalibreConfigStore::saveLnNovel(m_lnActiveNovel);
            else
                CalibreConfigStore::removeLnNovel(m_lnActiveNovel.libraryId, m_lnActiveNovel.uniqueKey());
            refreshLnSavedNovels();
            populateLnNovelDetailUi();
        });

        m_lnDownloadChaptersBtn = new QPushButton(QStringLiteral("Download Unread"), sub);
        m_lnDownloadChaptersBtn->setMinimumHeight(40);
        connect(m_lnDownloadChaptersBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.chapters.isEmpty())
                return;
            int queued = 0;
            const QString key = m_lnActiveNovel.uniqueKey();
            for (int i = 0; i < m_lnActiveNovel.chapters.size() && queued < 25; ++i) {
                const auto &ch = m_lnActiveNovel.chapters.at(i);
                if (!ch.read && !ch.downloaded) {
                    m_lnEngine->prefetchChapter(m_lnActiveNovel.libraryId, m_lnActiveNovel.pluginId, key, ch.path, i);
                    ++queued;
                }
            }
            m_lnDetailMetaLabel->setText(QStringLiteral("Downloading %1 unread chapters to offline cache…").arg(queued));
        });

        m_lnRefreshNovelBtn = new QPushButton(QStringLiteral("↻"), sub);
        m_lnRefreshNovelBtn->setMinimumSize(42, 40);
        connect(m_lnRefreshNovelBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.path.isEmpty())
                return;
            setLoading(true);
            m_lnEngine->fetchNovelDetails(m_lnActiveNovel.libraryId, m_lnActiveNovel.pluginId, m_lnActiveNovel.path);
        });

        metaRow->addWidget(m_lnDetailMetaLabel, 1);
        metaRow->addWidget(m_lnToggleLibraryBtn);
        metaRow->addWidget(m_lnDownloadChaptersBtn);
        metaRow->addWidget(m_lnRefreshNovelBtn);
        sl->addLayout(metaRow);

        m_lnChaptersList = new QListWidget(sub);
        constrainListWidget(m_lnChaptersList);
        connect(m_lnChaptersList, &QListWidget::currentRowChanged, this, [this](int row) {
            if (m_lastDualScreen && m_stage && !m_stage->hasOpenDocument() && row >= 0)
                m_stage->setBrowserSelectedRow(row);
        });
        connect(m_lnChaptersList, &QListWidget::itemDoubleClicked, this, [this]() {
            m_lnReadChapterBtn->click();
        });
        sl->addWidget(m_lnChaptersList, 1);

        auto *foot = new QHBoxLayout();
        m_lnReadChapterBtn = new QPushButton(QStringLiteral("Read Selected Chapter"), sub);
        m_lnReadChapterBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnReadChapterBtn->setMinimumHeight(46);
        connect(m_lnReadChapterBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.chapters.isEmpty())
                return;
            const int row = std::max(0, m_lnChaptersList->currentRow());
            startReadingLnNovel(m_lnActiveNovel, row, (row == m_lnActiveNovel.lastChapter) ? m_lnActiveNovel.lastScrollRatio : 0.0);
        });
        foot->addWidget(m_lnReadChapterBtn, 1);
        sl->addLayout(foot);
        m_lnSubStack->addWidget(sub);
    }

    switchLnSubPage(0);
    return pane;
}

QWidget *ReadDeckWindow::createLocalEpubsPane(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    m_localEpubsList = new QListWidget(pane);
    constrainListWidget(m_localEpubsList);
    connect(m_localEpubsList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_lastDualScreen && m_stage && !m_stage->hasOpenDocument() && row >= 0)
            m_stage->setBrowserSelectedRow(row);
    });
    connect(m_localEpubsList, &QListWidget::itemDoubleClicked, this, [this]() {
        m_localOpenBtn->click();
    });
    lay->addWidget(m_localEpubsList, 1);

    auto *foot = new QHBoxLayout();
    m_localRefreshBtn = new QPushButton(QStringLiteral("↻ Rescan Folder"), pane);
    m_localRefreshBtn->setMinimumHeight(46);
    connect(m_localRefreshBtn, &QPushButton::clicked, this, [this]() { refreshLocalEpubsList(); });
    m_localOpenBtn = new QPushButton(QStringLiteral("Open EPUB"), pane);
    m_localOpenBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_localOpenBtn->setMinimumHeight(46);
    connect(m_localOpenBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_localEpubsList->currentRow();
        if (row >= 0 && row < m_localEpubBooks.size())
            openLocalEpubPath(m_localEpubBooks.at(row).offlineEpubPath, m_localEpubBooks.at(row).title, false);
    });
    foot->addWidget(m_localRefreshBtn);
    foot->addWidget(m_localOpenBtn, 1);
    lay->addLayout(foot);
    return pane;
}

QWidget *ReadDeckWindow::createLibraryManagerPane(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *pane = new QWidget(scroll);
    pane->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(4, 4, 4, 4);
    lay->setSpacing(8);

    auto *hdrRow = new QHBoxLayout();
    m_libManagerBackBtn = new QPushButton(QStringLiteral("← Back to Library"), pane);
    m_libManagerBackBtn->setMinimumHeight(42);
    connect(m_libManagerBackBtn, &QPushButton::clicked, this, [this]() { activateCurrentLibraryView(); });
    auto *hdr = new QLabel(QStringLiteral("Manage Libraries (Unlimited Profiles)"), pane);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    hdrRow->addWidget(m_libManagerBackBtn);
    hdrRow->addWidget(hdr, 1);
    lay->addLayout(hdrRow);

    m_libManagerList = new QListWidget(pane);
    m_libManagerList->setMaximumHeight(130);
    duoshared::enableTouchScroll(m_libManagerList);
    lay->addWidget(m_libManagerList);

    auto *delRow = new QHBoxLayout();
    m_libManagerStatusLabel = new QLabel(QStringLiteral("Create as many Calibre-Web, LNReader, or Local EPUB libraries as you want."), pane);
    m_libManagerStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_libManagerStatusLabel->setWordWrap(true);
    m_deleteLibBtn = new QPushButton(QStringLiteral("Delete Selected"), pane);
    m_deleteLibBtn->setObjectName(QStringLiteral("DangerButton"));
    m_deleteLibBtn->setMinimumHeight(40);
    connect(m_deleteLibBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_libManagerList->currentRow();
        if (row >= 0 && row < m_cfg.libraries.size()) {
            removeLibraryProfile(m_cfg.libraries.at(row).id);
            refreshLibraryManagerList();
        }
    });
    delRow->addWidget(m_libManagerStatusLabel, 1);
    delRow->addWidget(m_deleteLibBtn);
    lay->addLayout(delRow);

    auto *formCard = new QFrame(pane);
    formCard->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(formCard);
    grid->setContentsMargins(12, 10, 12, 10);
    grid->setSpacing(8);

    m_newLibNameEdit = new QLineEdit(formCard);
    m_newLibNameEdit->setPlaceholderText(QStringLiteral("Library Name (e.g. Home Calibre, Light Novels)"));
    m_newLibNameEdit->setMinimumHeight(40);

    m_newLibTypeCombo = new QComboBox(formCard);
    m_newLibTypeCombo->addItem(QStringLiteral("LNReader Plugins (plugins.min.json)"), QStringLiteral("lnreader"));
    m_newLibTypeCombo->addItem(QStringLiteral("Calibre-Web OPDS Server"), QStringLiteral("calibre"));
    m_newLibTypeCombo->addItem(QStringLiteral("Local EPUB Folder"), QStringLiteral("local"));
    constrainComboBox(m_newLibTypeCombo, 10);

    m_newLibUrlEdit = new QLineEdit(formCard);
    m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Optional plugins.min.json URL (or add later)"));
    m_newLibUrlEdit->setMinimumHeight(40);

    m_newLibUserEdit = new QLineEdit(formCard);
    m_newLibUserEdit->setPlaceholderText(QStringLiteral("Calibre Username (optional)"));
    m_newLibUserEdit->setMinimumHeight(40);
    m_newLibUserEdit->hide();

    m_newLibPassEdit = new QLineEdit(formCard);
    m_newLibPassEdit->setPlaceholderText(QStringLiteral("Calibre Password (optional)"));
    m_newLibPassEdit->setEchoMode(QLineEdit::Password);
    m_newLibPassEdit->setMinimumHeight(40);
    m_newLibPassEdit->hide();

    connect(m_newLibTypeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const auto t = parseLibraryType(m_newLibTypeCombo->currentData().toString());
        if (t == LibraryType::CalibreOpds) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://calibre.local:8083"));
            m_newLibUserEdit->show();
            m_newLibPassEdit->show();
        } else if (t == LibraryType::LnReader) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Optional plugins.min.json URL (or add later)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
        } else {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Folder path (default: ~/.local/share/duoread/books)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
        }
    });

    m_addLibConfirmBtn = new QPushButton(QStringLiteral("+ Create Library"), formCard);
    m_addLibConfirmBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_addLibConfirmBtn->setMinimumHeight(44);
    connect(m_addLibConfirmBtn, &QPushButton::clicked, this, [this]() {
        const QString name = m_newLibNameEdit->text().trimmed();
        const auto type = parseLibraryType(m_newLibTypeCombo->currentData().toString());
        LibraryProfile p;
        p.name = name.isEmpty() ? libraryTypeLabel(type) : name;
        p.id = makeLibraryId(p.name);
        p.type = type;
        const QString urlOrDir = m_newLibUrlEdit->text().trimmed();
        if (type == LibraryType::CalibreOpds) {
            if (urlOrDir.isEmpty()) {
                m_libManagerStatusLabel->setText(QStringLiteral("Please enter a Calibre-Web URL."));
                return;
            }
            p.serverUrl = urlOrDir;
            p.username = m_newLibUserEdit->text().trimmed();
            p.password = m_newLibPassEdit->text();
            p.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        } else if (type == LibraryType::LnReader) {
            if (!urlOrDir.isEmpty())
                p.repoUrls.append(urlOrDir);
        } else {
            p.localDir = urlOrDir;
        }
        m_newLibNameEdit->clear();
        m_newLibUrlEdit->clear();
        m_newLibUserEdit->clear();
        m_newLibPassEdit->clear();
        addLibraryProfile(p, true);
        refreshLibraryManagerList();
        activateCurrentLibraryView();
    });

    grid->addWidget(new QLabel(QStringLiteral("Name"), formCard), 0, 0);
    grid->addWidget(m_newLibNameEdit, 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("Type"), formCard), 1, 0);
    grid->addWidget(m_newLibTypeCombo, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("URL / Path"), formCard), 2, 0);
    grid->addWidget(m_newLibUrlEdit, 2, 1);
    grid->addWidget(m_newLibUserEdit, 3, 0, 1, 2);
    grid->addWidget(m_newLibPassEdit, 4, 0, 1, 2);
    grid->addWidget(m_addLibConfirmBtn, 5, 0, 1, 2);
    lay->addWidget(formCard);
    lay->addStretch(1);

    scroll->setWidget(pane);
    return scroll;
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
    m_stickCombo->addItem(QStringLiteral("Off (Joystick scroll disabled)"), QStringLiteral("off"));
    duoshared::enableTouchCombo(m_stickCombo);
    {
        const int idx = m_stickCombo->findData(scrollStickKey(parseScrollStick(m_cfg.scrollStick)));
        if (idx >= 0) m_stickCombo->setCurrentIndex(idx);
    }
    connect(m_stickCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.scrollStick = m_stickCombo->currentData().toString();
        CalibreConfigStore::saveConfig(m_cfg);
        updateSettingsLabels();
    });

    m_dpadModeCombo = new QComboBox(card);
    m_dpadModeCombo->addItem(QStringLiteral("Smooth Scroll (Hold Up/Down — Default)"), QStringLiteral("smooth"));
    m_dpadModeCombo->addItem(QStringLiteral("Page Step (Jump on Tap)"), QStringLiteral("page"));
    m_dpadModeCombo->addItem(QStringLiteral("Off (D-Pad Up/Down disabled)"), QStringLiteral("off"));
    duoshared::enableTouchCombo(m_dpadModeCombo);
    {
        const int idx = m_dpadModeCombo->findData(dpadScrollModeKey(parseDpadScrollMode(m_cfg.dpadScrollMode)));
        if (idx >= 0) m_dpadModeCombo->setCurrentIndex(idx);
    }
    connect(m_dpadModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.dpadScrollMode = m_dpadModeCombo->currentData().toString();
        CalibreConfigStore::saveConfig(m_cfg);
        updateSettingsLabels();
    });

    m_continuousScrollCheck = new QCheckBox(
        QStringLiteral("Continuous multi-chapter scroll (pre-buffer prev && next chapters seamlessly)"), card);
    m_continuousScrollCheck->setChecked(m_cfg.continuousScroll);
    connect(m_continuousScrollCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.continuousScroll = on;
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->setContinuousScrollEnabled(on);
        updateSettingsLabels();
    });

    m_scrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_scrollSpeedSlider->setRange(1, 10);
    m_scrollSpeedSlider->setValue(m_cfg.scrollSpeed);
    m_scrollSpeedLabel = new QLabel(card);
    connect(m_scrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.scrollSpeed = val;
        CalibreConfigStore::saveConfig(m_cfg);
        updateSettingsLabels();
    });

    m_stickAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_stickAccelSlider->setRange(0, 100);
    m_stickAccelSlider->setValue(m_cfg.stickAcceleration);
    m_stickAccelLabel = new QLabel(card);
    connect(m_stickAccelSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.stickAcceleration = val;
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

    m_autoSyncCheck = new QCheckBox(QStringLiteral("Sync read status & progress automatically"), card);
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
        if (m_lnEngine) m_lnEngine->setAllowSelfSignedSsl(on);
    });

    int r = 0;
    grid->addWidget(new QLabel(QStringLiteral("Analog Stick Scroll"), card), r, 0);
    grid->addWidget(m_stickCombo, r++, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("D-Pad Up / Down"), card), r, 0);
    grid->addWidget(m_dpadModeCombo, r++, 1, 1, 2);
    grid->addWidget(m_continuousScrollCheck, r++, 0, 1, 3);
    grid->addWidget(new QLabel(QStringLiteral("Scroll Speed"), card), r, 0);
    grid->addWidget(m_scrollSpeedSlider, r, 1);
    grid->addWidget(m_scrollSpeedLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Stick Acceleration"), card), r, 0);
    grid->addWidget(m_stickAccelSlider, r, 1);
    grid->addWidget(m_stickAccelLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Font Size"), card), r, 0);
    grid->addWidget(m_fontSizeSlider, r, 1);
    grid->addWidget(m_fontSizeLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Line Height"), card), r, 0);
    grid->addWidget(m_lineHeightSlider, r, 1);
    grid->addWidget(m_lineHeightLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Reader Theme"), card), r, 0);
    grid->addWidget(m_readerThemeCombo, r++, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Deck UI Theme"), card), r, 0);
    grid->addWidget(m_appThemeCombo, r++, 1, 1, 2);
    grid->addWidget(m_mirrorOskCheck, r++, 0, 1, 3);
    grid->addWidget(m_autoSyncCheck, r++, 0, 1, 3);
    grid->addWidget(m_settingsSslCheck, r++, 0, 1, 3);
    lay->addWidget(card);

    auto *footRow = new QHBoxLayout();
    m_settingsStatusLabel = new QLabel(tab);
    m_settingsStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_settingsStatusLabel->setWordWrap(true);
    auto *mgrBtn = new QPushButton(QStringLiteral("Manage Libraries"), tab);
    mgrBtn->setMinimumHeight(46);
    connect(mgrBtn, &QPushButton::clicked, this, [this]() {
        switchTab(TabLibrary);
        refreshLibraryManagerList();
        m_libraryModeStack->setCurrentIndex(3);
    });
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
    footRow->addWidget(mgrBtn);
    footRow->addWidget(signOutBtn);
    lay->addLayout(footRow);
    lay->addStretch(1);

    scroll->setWidget(tab);
    return scroll;
}

// ---------------------------------------------------------------------------
// Multi-Library Profile Management
// ---------------------------------------------------------------------------

QString ReadDeckWindow::addLibraryProfile(const LibraryProfile &profile, bool activate) {
    LibraryProfile p = profile;
    if (p.id.isEmpty())
        p.id = makeLibraryId(p.name.isEmpty() ? libraryTypeLabel(p.type) : p.name);
    if (p.name.isEmpty())
        p.name = libraryTypeLabel(p.type);
    m_cfg.libraries.append(p);
    if (activate || m_cfg.activeLibraryId.isEmpty())
        m_cfg.activeLibraryId = p.id;
    if (p.type == LibraryType::CalibreOpds && m_cfg.serverUrl.isEmpty()) {
        m_cfg.serverUrl = p.serverUrl;
        m_cfg.username = p.username;
        m_cfg.password = p.password;
        m_cfg.allowSelfSignedSsl = p.allowSelfSignedSsl;
    }
    CalibreConfigStore::saveConfig(m_cfg);
    rebuildLibrarySwitcherBar();
    updateSettingsLabels();
    if (activate)
        activateCurrentLibraryView();
    return p.id;
}

bool ReadDeckWindow::removeLibraryProfile(const QString &libraryId) {
    for (int i = 0; i < m_cfg.libraries.size(); ++i) {
        if (m_cfg.libraries.at(i).id == libraryId) {
            m_cfg.libraries.removeAt(i);
            if (m_cfg.activeLibraryId == libraryId)
                m_cfg.activeLibraryId = m_cfg.libraries.isEmpty() ? QString() : m_cfg.libraries.first().id;
            CalibreConfigStore::saveConfig(m_cfg);
            rebuildLibrarySwitcherBar();
            updateSettingsLabels();
            return true;
        }
    }
    return false;
}

void ReadDeckWindow::selectLibraryProfile(const QString &libraryId) {
    if (!m_cfg.findLibrary(libraryId))
        return;
    m_cfg.activeLibraryId = libraryId;
    CalibreConfigStore::saveConfig(m_cfg);
    rebuildLibrarySwitcherBar();
    activateCurrentLibraryView();
}

void ReadDeckWindow::rebuildLibrarySwitcherBar() {
    if (!m_libraryBarLay)
        return;
    while (QLayoutItem *item = m_libraryBarLay->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }
    m_libraryTabButtons.clear();

    for (const auto &lib : m_cfg.libraries) {
        const QString badge = (lib.type == LibraryType::LnReader)
                                  ? QStringLiteral("📖 ")
                                  : ((lib.type == LibraryType::LocalEpubs) ? QStringLiteral("📁 ") : QStringLiteral("📚 "));
        auto *btn = new QPushButton(badge + lib.name, m_libraryBarWrap);
        btn->setCheckable(true);
        btn->setMinimumHeight(38);
        btn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        btn->setChecked(lib.id == m_cfg.activeLibraryId);
        const QString libId = lib.id;
        connect(btn, &QPushButton::clicked, this, [this, libId]() {
            selectLibraryProfile(libId);
        });
        m_libraryBarLay->addWidget(btn, 1);
        m_libraryTabButtons.append(btn);
    }

    m_manageLibrariesBtn = new QPushButton(QStringLiteral("+ Libraries"), m_libraryBarWrap);
    m_manageLibrariesBtn->setMinimumHeight(38);
    connect(m_manageLibrariesBtn, &QPushButton::clicked, this, [this]() {
        refreshLibraryManagerList();
        m_libraryModeStack->setCurrentIndex(3);
    });
    m_libraryBarLay->addWidget(m_manageLibrariesBtn);
}

void ReadDeckWindow::refreshLibraryManagerList() {
    if (!m_libManagerList)
        return;
    m_libManagerList->clear();
    for (const auto &lib : m_cfg.libraries) {
        QString desc = libraryTypeLabel(lib.type);
        if (lib.type == LibraryType::CalibreOpds)
            desc += QStringLiteral(" · ") + lib.serverUrl;
        else if (lib.type == LibraryType::LnReader)
            desc += QStringLiteral(" · %1 repos · %2 plugins")
                        .arg(lib.repoUrls.size())
                        .arg(CalibreConfigStore::loadInstalledPlugins(lib.id).size());
        else
            desc += QStringLiteral(" · ") + (lib.localDir.isEmpty() ? CalibreConfigStore::offlineBooksDir() : lib.localDir);
        m_libManagerList->addItem(QStringLiteral("%1 (%2)").arg(lib.name, desc));
    }
}

void ReadDeckWindow::activateCurrentLibraryView() {
    const LibraryProfile *lib = m_cfg.activeLibrary();
    if (!lib) {
        m_libraryModeStack->setCurrentIndex(0);
        return;
    }

    if (lib->type == LibraryType::CalibreOpds) {
        m_libraryModeStack->setCurrentIndex(0);
        if (!lib->serverUrl.isEmpty() && m_client) {
            m_cfg.serverUrl = lib->serverUrl;
            m_cfg.username = lib->username;
            m_cfg.password = lib->password;
            m_cfg.allowSelfSignedSsl = lib->allowSelfSignedSsl;
            m_client->setConfig(m_cfg);
            m_opdsHistory.clear();
            navigateOpds(QStringLiteral("/opds"), false);
        }
    } else if (lib->type == LibraryType::LnReader) {
        m_libraryModeStack->setCurrentIndex(1);
        refreshLnRepoCombo();
        refreshLnInstalledPluginsUi();
        refreshLnSavedNovels();
        if (m_lnInstalledPlugins.isEmpty() && m_lnSavedNovels.isEmpty())
            switchLnSubPage(3); // Guide user straight to Plugins & Repos when empty
        else
            switchLnSubPage(0);
    } else {
        m_libraryModeStack->setCurrentIndex(2);
        refreshLocalEpubsList();
    }
    updateSettingsLabels();
}

void ReadDeckWindow::refreshLocalEpubsList() {
    m_localEpubBooks.clear();
    m_localEpubsList->clear();
    const LibraryProfile *lib = m_cfg.activeLibrary();
    const QString dirPath = (lib && !lib->localDir.isEmpty()) ? lib->localDir : CalibreConfigStore::offlineBooksDir();
    const QDir dir(dirPath);
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.epub")}, QDir::Files, QDir::Name);
    for (const auto &fi : files) {
        CalibreBook b;
        b.title = fi.completeBaseName();
        b.offlineEpubPath = fi.absoluteFilePath();
        b.isDownloadedOffline = true;
        CalibreConfigStore::loadReadingProgress(b.uniqueKey(), &b.lastChapter, &b.lastScrollRatio, &b.isRead);
        m_localEpubBooks.append(b);
        m_localEpubsList->addItem(formatBookListLine(b));
    }
    if (!m_localEpubBooks.isEmpty())
        m_localEpubsList->setCurrentRow(0);
    syncStageLibraryBrowser();
}

// ---------------------------------------------------------------------------
// LNReader Library UI & Engine Wiring
// ---------------------------------------------------------------------------

QString ReadDeckWindow::currentLnLibraryId() const {
    const LibraryProfile *lib = m_cfg.activeLibrary();
    if (lib && lib->type == LibraryType::LnReader)
        return lib->id;
    for (const auto &l : m_cfg.libraries) {
        if (l.type == LibraryType::LnReader)
            return l.id;
    }
    return {};
}

void ReadDeckWindow::switchLnSubPage(int idx) {
    if (!m_lnSubStack)
        return;
    if (idx >= 0 && idx <= 3)
        m_lnPrevSubPage = idx;
    m_lnSubStack->setCurrentIndex(std::clamp(idx, 0, 4));
    m_lnMyNovelsBtn->setChecked(idx == 0);
    m_lnBrowseBtn->setChecked(idx == 1);
    m_lnGlobalSearchBtn->setChecked(idx == 2);
    m_lnPluginsBtn->setChecked(idx == 3);
    if (idx == 0) {
        refreshLnSavedNovels();
    } else if (idx == 1) {
        refreshLnInstalledPluginsUi();
        if (m_lnBrowseNovels.isEmpty() && !m_lnInstalledPlugins.isEmpty())
            loadLnBrowsePage(1);
    } else if (idx == 3) {
        refreshLnRepoCombo();
        // Auto-sync configured repo on first visit if plugin catalog isn't loaded yet!
        const QString libId = currentLnLibraryId();
        const LibraryProfile *lib = m_cfg.findLibrary(libId);
        if (m_lnRepoPlugins.isEmpty() && lib && !lib->repoUrls.isEmpty() && m_lnEngine) {
            m_lnPluginStatusLabel->setText(QStringLiteral("Syncing plugin repository…"));
            setLoading(true);
            m_lnEngine->fetchRepository(libId, lib->repoUrls.first());
        } else {
            applyLnPluginFilter();
        }
    }
    updateDualScreenListVisibility();
    syncStageLibraryBrowser();
}

void ReadDeckWindow::refreshLnSavedNovels() {
    const QString libId = currentLnLibraryId();
    m_lnSavedNovels = libId.isEmpty() ? QVector<LnNovel>{} : CalibreConfigStore::loadLnNovels(libId);
    m_lnSavedList->clear();
    for (const auto &n : m_lnSavedNovels) {
        auto *item = new QListWidgetItem(duoshared::placeholderCoverIcon(kListCoverW, 6),
                                         formatLnNovelLine(n, true), m_lnSavedList);
        item->setSizeHint(QSize(0, 74));
        if (m_client && !n.cover.isEmpty())
            m_client->requestCover(n.uniqueKey(), n.cover);
    }
    if (!m_lnSavedNovels.isEmpty()) {
        m_lnSavedList->setCurrentRow(0);
        m_lnSavedStatusLabel->setText(QStringLiteral("%1 saved novels in library").arg(m_lnSavedNovels.size()));
    } else {
        m_lnOpenSavedBtn->setEnabled(false);
        m_lnRemoveSavedBtn->setEnabled(false);
        m_lnSavedStatusLabel->setText(QStringLiteral("No saved novels yet. Browse installed plugins or add a repo under Plugins & Repos."));
    }
    syncStageLibraryBrowser();
}

void ReadDeckWindow::refreshLnInstalledPluginsUi() {
    const QString libId = currentLnLibraryId();
    m_lnInstalledPlugins = libId.isEmpty() ? QVector<LnPluginMeta>{} : CalibreConfigStore::loadInstalledPlugins(libId);

    if (m_lnPluginSelector) {
        const QString prevId = m_lnPluginSelector->currentData().toString();
        QSignalBlocker block(m_lnPluginSelector);
        m_lnPluginSelector->clear();
        for (const auto &p : m_lnInstalledPlugins)
            m_lnPluginSelector->addItem(QStringLiteral("%1 (%2)").arg(p.name, p.lang.isEmpty() ? QStringLiteral("Multi") : p.lang), p.id);
        const int idx = m_lnPluginSelector->findData(prevId);
        if (idx >= 0)
            m_lnPluginSelector->setCurrentIndex(idx);
    }

    if (m_lnRepoPlugins.isEmpty() && !m_lnInstalledPlugins.isEmpty())
        m_lnRepoPlugins = m_lnInstalledPlugins;
    rebuildLnLangCombo();
    applyLnPluginFilter();
}

void ReadDeckWindow::refreshLnRepoCombo() {
    if (!m_lnRepoCombo)
        return;
    const QString libId = currentLnLibraryId();
    const LibraryProfile *lib = m_cfg.findLibrary(libId);
    QSignalBlocker block(m_lnRepoCombo);
    m_lnRepoCombo->clear();
    int repoCount = 0;
    if (lib) {
        for (const QString &u : lib->repoUrls) {
            m_lnRepoCombo->addItem(formatCompactRepoName(u), u);
            ++repoCount;
        }
    }
    if (m_lnToggleReposBtn) {
        m_lnToggleReposBtn->setText(repoCount > 0 ? QStringLiteral("Repos (%1) ▾").arg(repoCount)
                                                  : QStringLiteral("+ Repo ▾"));
        const bool expand = (repoCount == 0);
        if (m_lnReposCard && expand && !m_lnReposCard->isVisible()) {
            m_lnToggleReposBtn->setChecked(true);
            m_lnReposCard->setVisible(true);
        } else if (m_lnReposCard && repoCount > 0 && !m_lnRepoPlugins.isEmpty()) {
            m_lnToggleReposBtn->setChecked(false);
            m_lnReposCard->setVisible(false);
        }
    }
}

void ReadDeckWindow::rebuildLnLangCombo() {
    if (!m_lnLangCombo)
        return;
    const QString prevLang = m_lnLangCombo->currentData().toString();
    QSet<QString> langSet;
    for (const auto &p : m_lnRepoPlugins) {
        const QString l = p.lang.trimmed();
        if (!l.isEmpty())
            langSet.insert(l);
    }
    QStringList langs = langSet.values();
    std::sort(langs.begin(), langs.end(), [](const QString &a, const QString &b) {
        if (a.compare(QLatin1String("English"), Qt::CaseInsensitive) == 0) return true;
        if (b.compare(QLatin1String("English"), Qt::CaseInsensitive) == 0) return false;
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    QSignalBlocker block(m_lnLangCombo);
    m_lnLangCombo->clear();
    m_lnLangCombo->addItem(QStringLiteral("All Langs"), QString());
    for (const QString &l : langs)
        m_lnLangCombo->addItem(l, l);
    const int idx = m_lnLangCombo->findData(prevLang);
    m_lnLangCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ReadDeckWindow::updateSelectedLnPluginCard(int row) {
    const bool valid = (row >= 0 && row < m_lnFilteredRepoPlugins.size());
    if (m_lnInstallPluginBtn)
        m_lnInstallPluginBtn->setEnabled(valid);
    if (m_lnUninstallPluginBtn)
        m_lnUninstallPluginBtn->setEnabled(valid && m_lnFilteredRepoPlugins.at(row).installed);
    if (m_lnBrowseThisPluginBtn)
        m_lnBrowseThisPluginBtn->setEnabled(valid && m_lnFilteredRepoPlugins.at(row).installed);

    if (!valid) {
        if (m_lnPluginDetailTitle)
            m_lnPluginDetailTitle->setText(m_lnRepoPlugins.isEmpty()
                                               ? QStringLiteral("No Plugin Repository Synced")
                                               : QStringLiteral("No matching sources"));
        if (m_lnPluginDetailMeta)
            m_lnPluginDetailMeta->setText(
                QStringLiteral("Tap Repos above to add a plugins.min.json URL, or clear your search/language filter."));
        if (m_lnInstallPluginBtn)
            m_lnInstallPluginBtn->setText(QStringLiteral("Install Source"));
        return;
    }

    const auto &p = m_lnFilteredRepoPlugins.at(row);
    if (m_lnPluginDetailTitle)
        m_lnPluginDetailTitle->setText(p.name + (p.installed ? QStringLiteral("  [Installed ✓]") : QString()));
    QStringList meta;
    if (!p.lang.isEmpty()) meta.append(p.lang);
    if (!p.version.isEmpty()) meta.append(QStringLiteral("v") + p.version);
    if (!p.site.isEmpty()) meta.append(p.site);
    if (p.hasUpdate) meta.append(QStringLiteral("Update Available"));
    if (m_lnPluginDetailMeta)
        m_lnPluginDetailMeta->setText(meta.join(QStringLiteral("  ·  ")));
    if (m_lnInstallPluginBtn) {
        m_lnInstallPluginBtn->setText(p.hasUpdate ? QStringLiteral("Update Source")
                                                  : (p.installed ? QStringLiteral("Reinstall") : QStringLiteral("Install Source")));
    }
}

void ReadDeckWindow::activateLnPluginRow(int row) {
    if (row < 0 || row >= m_lnFilteredRepoPlugins.size())
        return;
    m_lnPluginsList->setCurrentRow(row);
    const auto &p = m_lnFilteredRepoPlugins.at(row);
    if (p.installed && !p.hasUpdate) {
        // Double-tapping an installed source opens Browse Sources directly on that plugin!
        if (m_lnBrowseThisPluginBtn)
            m_lnBrowseThisPluginBtn->click();
    } else {
        // Double-tapping an uninstalled (or outdated) source installs/updates it immediately!
        if (m_lnInstallPluginBtn)
            m_lnInstallPluginBtn->click();
    }
}

void ReadDeckWindow::applyLnPluginFilter() {
    if (!m_lnPluginsList)
        return;
    const QString q = m_lnPluginFilterEdit ? m_lnPluginFilterEdit->text().trimmed().toLower() : QString();
    const QString langFilter = m_lnLangCombo ? m_lnLangCombo->currentData().toString().trimmed() : QString();
    const QString prevSelectedId = (m_lnPluginsList->currentRow() >= 0 &&
                                    m_lnPluginsList->currentRow() < m_lnFilteredRepoPlugins.size())
                                       ? m_lnFilteredRepoPlugins.at(m_lnPluginsList->currentRow()).id
                                       : QString();

    m_lnFilteredRepoPlugins.clear();
    m_lnPluginsList->clear();

    QSet<QString> installedIds;
    for (const auto &ip : m_lnInstalledPlugins)
        installedIds.insert(ip.id);

    for (auto p : m_lnRepoPlugins) {
        p.installed = installedIds.contains(p.id);
        if (!langFilter.isEmpty() && p.lang.compare(langFilter, Qt::CaseInsensitive) != 0)
            continue;
        if (!q.isEmpty()) {
            const bool match = p.name.toLower().contains(q) ||
                               p.id.toLower().contains(q) ||
                               p.lang.toLower().contains(q) ||
                               p.site.toLower().contains(q);
            if (!match)
                continue;
        }
        m_lnFilteredRepoPlugins.append(p);
    }

    // Alphabetical A-Z sort (default) or Installed-first + A-Z
    std::sort(m_lnFilteredRepoPlugins.begin(), m_lnFilteredRepoPlugins.end(),
              [this](const LnPluginMeta &a, const LnPluginMeta &b) {
                  if (!m_lnSortAlpha && a.installed != b.installed)
                      return a.installed;
                  const int cmp = a.name.compare(b.name, Qt::CaseInsensitive);
                  return (cmp != 0) ? (cmp < 0) : (a.lang.compare(b.lang, Qt::CaseInsensitive) < 0);
              });

    int restoreRow = 0;
    for (int i = 0; i < m_lnFilteredRepoPlugins.size(); ++i) {
        const auto &p = m_lnFilteredRepoPlugins.at(i);
        if (!prevSelectedId.isEmpty() && p.id == prevSelectedId)
            restoreRow = i;
        auto *it = new QListWidgetItem(formatLnPluginLine(p), m_lnPluginsList);
        it->setSizeHint(QSize(0, 58));
    }

    if (!m_lnFilteredRepoPlugins.isEmpty()) {
        m_lnPluginsList->setCurrentRow(restoreRow);
        updateSelectedLnPluginCard(restoreRow);
    } else {
        updateSelectedLnPluginCard(-1);
    }
    syncStageLibraryBrowser();
}

void ReadDeckWindow::loadLnBrowsePage(int pageNo) {
    const QString libId = currentLnLibraryId();
    const QString pluginId = m_lnPluginSelector ? m_lnPluginSelector->currentData().toString() : QString();
    if (libId.isEmpty() || pluginId.isEmpty()) {
        m_lnBrowseStatusLabel->setText(QStringLiteral("No plugin installed yet. Add a repository under Plugins & Repos."));
        return;
    }
    m_lnBrowsePage = std::max(1, pageNo);
    m_lnBrowsePrevBtn->setEnabled(m_lnBrowsePage > 1);
    m_lnBrowseNovels.clear();
    m_lnBrowseList->clear();
    m_lnBrowseOpenBtn->setEnabled(false);
    setLoading(true);
    if (!m_lnBrowseSearchQuery.isEmpty()) {
        m_lnBrowseStatusLabel->setText(QStringLiteral("Searching \"%1\" (page %2)…").arg(m_lnBrowseSearchQuery).arg(m_lnBrowsePage));
        m_lnEngine->searchNovels(libId, pluginId, m_lnBrowseSearchQuery, m_lnBrowsePage);
    } else {
        m_lnBrowseStatusLabel->setText(QStringLiteral("Loading %1 page %2…")
                                           .arg(m_lnBrowseLatest ? QStringLiteral("latest") : QStringLiteral("popular"))
                                           .arg(m_lnBrowsePage));
        m_lnEngine->fetchPopularNovels(libId, pluginId, m_lnBrowsePage, m_lnBrowseLatest);
    }
}

void ReadDeckWindow::openLnNovelDetail(const LnNovel &novel) {
    m_lnActiveNovel = novel;
    if (m_lnSubStack->currentIndex() != 4)
        m_lnPrevSubPage = m_lnSubStack->currentIndex();
    m_lnSubStack->setCurrentIndex(4);
    populateLnNovelDetailUi();
    if (m_stage && !m_stage->hasOpenDocument())
        m_stage->showLnNovelIdle(novel);
    setLoading(true);
    m_lnEngine->fetchNovelDetails(novel.libraryId, novel.pluginId, novel.path);
}

void ReadDeckWindow::populateLnNovelDetailUi() {
    m_lnDetailTitleLabel->setText(m_lnActiveNovel.displayTitle());
    QStringList meta;
    if (!m_lnActiveNovel.pluginName.isEmpty()) meta.append(m_lnActiveNovel.pluginName);
    if (!m_lnActiveNovel.author.isEmpty()) meta.append(m_lnActiveNovel.author);
    if (!m_lnActiveNovel.status.isEmpty()) meta.append(m_lnActiveNovel.status);
    meta.append(QStringLiteral("%1 chapters").arg(m_lnActiveNovel.chapters.size()));
    m_lnDetailMetaLabel->setText(meta.join(QStringLiteral(" · ")));
    m_lnToggleLibraryBtn->setText(m_lnActiveNovel.inLibrary ? QStringLiteral("★ In Library") : QStringLiteral("+ Library"));

    m_lnChaptersList->clear();
    for (int i = 0; i < m_lnActiveNovel.chapters.size(); ++i) {
        const auto &ch = m_lnActiveNovel.chapters.at(i);
        QString label = ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : ch.name;
        QStringList tags;
        if (ch.read) tags.append(QStringLiteral("✓ Read"));
        if (ch.downloaded) tags.append(QStringLiteral("[Cached]"));
        if (!ch.releaseTime.isEmpty()) tags.append(ch.releaseTime);
        if (!tags.isEmpty())
            label += QStringLiteral("  ·  ") + tags.join(QStringLiteral(" · "));
        auto *it = new QListWidgetItem(label, m_lnChaptersList);
        it->setSizeHint(QSize(0, 48));
    }
    if (!m_lnActiveNovel.chapters.isEmpty()) {
        const int row = std::clamp(m_lnActiveNovel.lastChapter, 0, static_cast<int>(m_lnActiveNovel.chapters.size()) - 1);
        m_lnChaptersList->setCurrentRow(row);
        m_lnReadChapterBtn->setEnabled(true);
    } else {
        m_lnReadChapterBtn->setEnabled(false);
    }
    syncStageLibraryBrowser();
}

void ReadDeckWindow::startReadingLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio) {
    if (novel.chapters.isEmpty())
        return;
    m_lnReadingNovel = novel;
    m_lnReadingNovel.lastReadEpochMs = QDateTime::currentMSecsSinceEpoch();
    m_currentBook = novel.toReaderBook();

    int savedCh = chapterIdx;
    double savedRatio = scrollRatio;
    bool isRead = false;
    if (CalibreConfigStore::loadReadingProgress(m_currentBook.uniqueKey(), &savedCh, &savedRatio, &isRead) &&
        chapterIdx == novel.lastChapter && scrollRatio == novel.lastScrollRatio) {
        m_currentBook.isRead = isRead;
    }
    const int targetCh = std::clamp(chapterIdx, 0, static_cast<int>(novel.chapters.size()) - 1);
    m_currentBook.lastChapter = targetCh;
    m_currentBook.lastScrollRatio = scrollRatio;

    m_cfg.lastBookKey = m_currentBook.uniqueKey();
    CalibreConfigStore::saveConfig(m_cfg);

    if (m_stage) {
        m_stage->setReaderAppearance(parseReaderTheme(m_cfg.readerTheme), m_cfg.fontSizePx, m_cfg.lineHeightPct);
        m_stage->setContinuousScrollEnabled(m_cfg.continuousScroll);
        m_stage->openLnNovel(m_lnReadingNovel, targetCh, scrollRatio);
    }
    switchTab(TabReader);
    refreshBookmarksList();
    updateReaderDeckLabels();
}

// --- LNReader Engine Signal Handlers ---

void ReadDeckWindow::onLnRepositoryLoaded(const QString &libraryId,
                                          const QString &repoUrl,
                                          bool ok,
                                          const QVector<LnPluginMeta> &plugins,
                                          const QString &error) {
    Q_UNUSED(repoUrl);
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        m_lnPluginStatusLabel->setText(QStringLiteral("Repo sync failed: ") + error);
        return;
    }
    m_lnRepoPlugins = plugins;
    m_lnPluginStatusLabel->setText(QStringLiteral("Synced %1 available sources from repository.").arg(plugins.size()));
    rebuildLnLangCombo();
    refreshLnRepoCombo();
    applyLnPluginFilter();
}

void ReadDeckWindow::onLnPluginInstalled(const QString &libraryId,
                                         bool ok,
                                         const LnPluginMeta &plugin,
                                         const QString &error) {
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        m_lnPluginStatusLabel->setText(QStringLiteral("Install failed: ") + error);
        return;
    }
    m_lnPluginStatusLabel->setText(QStringLiteral("Installed %1 (v%2) cleanly!").arg(plugin.name, plugin.version));
    refreshLnInstalledPluginsUi();
}

void ReadDeckWindow::onLnPluginUninstalled(const QString &libraryId, const QString &pluginId) {
    if (libraryId != currentLnLibraryId())
        return;
    m_lnPluginStatusLabel->setText(QStringLiteral("Uninstalled plugin %1.").arg(pluginId));
    refreshLnInstalledPluginsUi();
}

void ReadDeckWindow::onLnNovelsListed(const QString &libraryId,
                                      const QString &pluginId,
                                      const QString &mode,
                                      int pageNo,
                                      bool ok,
                                      const QVector<LnNovel> &novels,
                                      const QString &error) {
    Q_UNUSED(pluginId);
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        m_lnBrowseStatusLabel->setText(QStringLiteral("Source error: ") + error);
        return;
    }
    m_lnBrowseNovels = novels;
    m_lnBrowseList->clear();
    for (const auto &n : m_lnBrowseNovels) {
        auto *item = new QListWidgetItem(duoshared::placeholderCoverIcon(kListCoverW, 6),
                                         formatLnNovelLine(n, false), m_lnBrowseList);
        item->setSizeHint(QSize(0, 74));
        if (m_client && !n.cover.isEmpty())
            m_client->requestCover(n.uniqueKey(), n.cover);
    }
    if (!m_lnBrowseNovels.isEmpty())
        m_lnBrowseList->setCurrentRow(0);
    m_lnBrowseStatusLabel->setText(QStringLiteral("%1 · Page %2 (%3 novels)").arg(mode).arg(pageNo).arg(novels.size()));
    syncStageLibraryBrowser();
}

void ReadDeckWindow::onLnGlobalSearchChunk(const QString &libraryId,
                                           const QString &pluginId,
                                           const QString &pluginName,
                                           const QVector<LnNovel> &novels) {
    Q_UNUSED(pluginId);
    Q_UNUSED(pluginName);
    if (libraryId != currentLnLibraryId())
        return;
    for (const auto &n : novels) {
        m_lnGlobalNovels.append(n);
        auto *item = new QListWidgetItem(duoshared::placeholderCoverIcon(kListCoverW, 6),
                                         formatLnNovelLine(n, true), m_lnGlobalList);
        item->setSizeHint(QSize(0, 74));
        if (m_client && !n.cover.isEmpty())
            m_client->requestCover(n.uniqueKey(), n.cover);
    }
    if (m_lnGlobalList->currentRow() < 0 && !m_lnGlobalNovels.isEmpty())
        m_lnGlobalList->setCurrentRow(0);
    syncStageLibraryBrowser();
}

void ReadDeckWindow::onLnGlobalSearchFinished(const QString &libraryId, int totalMatches) {
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    m_lnGlobalStatusLabel->setText(QStringLiteral("Found %1 matches across installed plugins.").arg(totalMatches));
}

void ReadDeckWindow::onLnNovelDetailsLoaded(const QString &libraryId,
                                            const QString &pluginId,
                                            bool ok,
                                            const LnNovel &novel,
                                            const QString &error) {
    Q_UNUSED(pluginId);
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        m_lnDetailMetaLabel->setText(QStringLiteral("Failed to load novel: ") + error);
        return;
    }
    if (m_lnActiveNovel.uniqueKey() == novel.uniqueKey()) {
        m_lnActiveNovel = novel;
        populateLnNovelDetailUi();
        if (m_stage && !m_stage->hasOpenDocument())
            m_stage->showLnNovelIdle(novel);
    }
    if (novel.inLibrary)
        refreshLnSavedNovels();
}

void ReadDeckWindow::onLnChapterContentLoaded(const QString &novelKey,
                                              int chapterIndex,
                                              const QString &chapterPath,
                                              const QString &requestTag,
                                              bool ok,
                                              const QString &html,
                                              const QString &error) {
    Q_UNUSED(chapterPath);
    Q_UNUSED(requestTag);
    setLoading(false);
    if (!ok) {
        m_readerChapterMeta->setText(QStringLiteral("Chapter %1 load failed: %2").arg(chapterIndex + 1).arg(error));
        return;
    }
    if (m_lnReadingNovel.uniqueKey() == novelKey && chapterIndex >= 0 && chapterIndex < m_lnReadingNovel.chapters.size())
        m_lnReadingNovel.chapters[chapterIndex].downloaded = true;
    if (m_stage)
        m_stage->provideChapterHtml(novelKey, chapterIndex, html, false);
    updateReaderDeckLabels();
}

void ReadDeckWindow::onLnChapterPrefetched(const QString &novelKey,
                                           int chapterIndex,
                                           const QString &chapterPath,
                                           bool ok,
                                           const QString &html) {
    Q_UNUSED(chapterPath);
    if (!ok)
        return;
    if (m_lnReadingNovel.uniqueKey() == novelKey && chapterIndex >= 0 && chapterIndex < m_lnReadingNovel.chapters.size())
        m_lnReadingNovel.chapters[chapterIndex].downloaded = true;
    if (m_lnActiveNovel.uniqueKey() == novelKey && chapterIndex >= 0 && chapterIndex < m_lnActiveNovel.chapters.size()) {
        m_lnActiveNovel.chapters[chapterIndex].downloaded = true;
        if (chapterIndex < m_lnChaptersList->count()) {
            const auto &ch = m_lnActiveNovel.chapters.at(chapterIndex);
            QString lbl = ch.name;
            if (!lbl.contains(QLatin1String("[Cached]")))
                m_lnChaptersList->item(chapterIndex)->setText(lbl + QStringLiteral("  ·  [Cached]"));
        }
    }
    if (m_stage)
        m_stage->provideChapterHtml(novelKey, chapterIndex, html, true);
}

void ReadDeckWindow::onStageChapterContentRequested(const QString &bookKey, int chapterIdx, bool isPrefetch) {
    if (!m_currentBook.isLnNovel || m_lnReadingNovel.uniqueKey() != bookKey)
        return;
    if (chapterIdx < 0 || chapterIdx >= m_lnReadingNovel.chapters.size())
        return;
    const QString chPath = m_lnReadingNovel.chapters.at(chapterIdx).path;
    if (isPrefetch) {
        m_lnEngine->prefetchChapter(m_lnReadingNovel.libraryId, m_lnReadingNovel.pluginId, bookKey, chPath, chapterIdx);
    } else {
        setLoading(true);
        m_lnEngine->fetchChapterContent(m_lnReadingNovel.libraryId, m_lnReadingNovel.pluginId,
                                        bookKey, chPath, chapterIdx, QStringLiteral("active"));
    }
}

// ---------------------------------------------------------------------------
// Theme, Calibre-Web OPDS, EPUB & Reader Deck Controls
// ---------------------------------------------------------------------------

void ReadDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRead));
    if (m_headerBar) m_headerBar->setThemeMode(mode);
    if (m_stage) m_stage->applyAppTheme(mode);
}

void ReadDeckWindow::updateDualScreenListVisibility() {
    // In dual-screen mode, DSI-1 displays the giant full-height Plugins & Sources gallery,
    // so hiding the cramped bottom duplicate list gives DP-1 spacious touch controls & action cards!
    if (m_lnPluginsList)
        m_lnPluginsList->setVisible(!m_lastDualScreen);
}

void ReadDeckWindow::syncStageLibraryBrowser() {
    if (!m_stage || !m_lastDualScreen || m_stage->hasOpenDocument())
        return;
    if (!m_rootStack || m_rootStack->currentIndex() != 1)
        return;
    if (!m_tabStack || m_tabStack->currentIndex() != TabLibrary)
        return;

    const LibraryProfile *lib = m_cfg.activeLibrary();
    const QString libName = lib ? lib->name : QStringLiteral("Library");
    const int mode = m_libraryModeStack ? m_libraryModeStack->currentIndex() : 0;

    QVector<StageListEntry> entries;
    QString kicker = libName;
    QString title;
    int selRow = -1;
    bool alpha = true;
    bool covers = true;

    if (mode == 0) {
        // Calibre-Web OPDS
        kicker = QStringLiteral("CALIBRE-WEB  ·  %1").arg(libName);
        title = QStringLiteral("Catalog (%1 items)").arg(m_books.size());
        alpha = (m_activeCatalogMode != QLatin1String("new"));
        selRow = m_booksList ? m_booksList->currentRow() : 0;
        entries.reserve(m_books.size());
        for (const auto &b : m_books) {
            const QString line = formatBookListLine(b);
            const int nl = line.indexOf(QLatin1Char('\n'));
            entries.append(StageListEntry{
                nl >= 0 ? line.left(nl) : line,
                nl >= 0 ? line.mid(nl + 1) : QString(),
                b.uniqueKey(),
                b.coverUrl,
            });
        }
    } else if (mode == 1) {
        const int sub = m_lnSubStack ? m_lnSubStack->currentIndex() : 0;
        kicker = QStringLiteral("LNREADER  ·  %1").arg(libName);
        if (sub == 0) {
            title = QStringLiteral("My Novels (%1)").arg(m_lnSavedNovels.size());
            selRow = m_lnSavedList ? m_lnSavedList->currentRow() : 0;
            for (const auto &n : m_lnSavedNovels) {
                const QString line = formatLnNovelLine(n, true);
                const int nl = line.indexOf(QLatin1Char('\n'));
                entries.append(StageListEntry{
                    nl >= 0 ? line.left(nl) : line,
                    nl >= 0 ? line.mid(nl + 1) : QString(),
                    n.uniqueKey(), n.cover});
            }
        } else if (sub == 1) {
            const QString srcName = m_lnPluginSelector ? m_lnPluginSelector->currentText() : QStringLiteral("Source");
            title = QStringLiteral("%1 · Page %2 (%3)").arg(srcName).arg(m_lnBrowsePage).arg(m_lnBrowseNovels.size());
            alpha = false;
            selRow = m_lnBrowseList ? m_lnBrowseList->currentRow() : 0;
            for (const auto &n : m_lnBrowseNovels) {
                const QString line = formatLnNovelLine(n, false);
                const int nl = line.indexOf(QLatin1Char('\n'));
                entries.append(StageListEntry{
                    nl >= 0 ? line.left(nl) : line,
                    nl >= 0 ? line.mid(nl + 1) : QString(),
                    n.uniqueKey(), n.cover});
            }
        } else if (sub == 2) {
            title = QStringLiteral("Global Search (%1 results)").arg(m_lnGlobalNovels.size());
            alpha = false;
            selRow = m_lnGlobalList ? m_lnGlobalList->currentRow() : 0;
            for (const auto &n : m_lnGlobalNovels) {
                const QString line = formatLnNovelLine(n, true);
                const int nl = line.indexOf(QLatin1Char('\n'));
                entries.append(StageListEntry{
                    nl >= 0 ? line.left(nl) : line,
                    nl >= 0 ? line.mid(nl + 1) : QString(),
                    n.uniqueKey(), n.cover});
            }
        } else if (sub == 3) {
            title = QStringLiteral("Sources & Plugins (%1 shown · %2 installed)")
                        .arg(m_lnFilteredRepoPlugins.size())
                        .arg(m_lnInstalledPlugins.size());
            alpha = m_lnSortAlpha;
            covers = false;
            selRow = m_lnPluginsList ? m_lnPluginsList->currentRow() : 0;
            entries.reserve(m_lnFilteredRepoPlugins.size());
            for (const auto &p : m_lnFilteredRepoPlugins) {
                const QString line = formatLnPluginLine(p);
                const int nl = line.indexOf(QLatin1Char('\n'));
                entries.append(StageListEntry{
                    nl >= 0 ? line.left(nl) : line,
                    nl >= 0 ? line.mid(nl + 1) : QString(),
                    QString(), QString()});
            }
        } else if (sub == 4) {
            title = QStringLiteral("%1 (%2 chapters)").arg(m_lnActiveNovel.displayTitle()).arg(m_lnActiveNovel.chapters.size());
            alpha = false;
            covers = false;
            selRow = m_lnChaptersList ? m_lnChaptersList->currentRow() : 0;
            for (int i = 0; i < m_lnActiveNovel.chapters.size(); ++i) {
                const auto &ch = m_lnActiveNovel.chapters.at(i);
                QStringList tags;
                if (ch.read) tags.append(QStringLiteral("✓ Read"));
                if (ch.downloaded) tags.append(QStringLiteral("[Cached]"));
                if (!ch.releaseTime.isEmpty()) tags.append(ch.releaseTime);
                entries.append(StageListEntry{
                    ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : ch.name,
                    tags.join(QStringLiteral(" · ")),
                    QString(), QString()});
            }
        }
    } else if (mode == 2) {
        kicker = QStringLiteral("LOCAL EPUBS  ·  %1").arg(libName);
        title = QStringLiteral("Local EPUBs (%1)").arg(m_localEpubBooks.size());
        covers = false;
        selRow = m_localEpubsList ? m_localEpubsList->currentRow() : 0;
        for (const auto &b : m_localEpubBooks) {
            const QString line = formatBookListLine(b);
            const int nl = line.indexOf(QLatin1Char('\n'));
            entries.append(StageListEntry{
                nl >= 0 ? line.left(nl) : line,
                nl >= 0 ? line.mid(nl + 1) : QString(),
                QString(), QString()});
        }
    } else {
        return; // Library Manager keeps current top preview
    }

    m_stage->showLibraryBrowser(kicker, title, entries, selRow, alpha, covers);
}

void ReadDeckWindow::onStageBrowserRowSelected(int row) {
    if (row < 0 || !m_libraryModeStack)
        return;
    const int mode = m_libraryModeStack->currentIndex();
    if (mode == 0 && m_booksList && row < m_booksList->count()) {
        m_booksList->setCurrentRow(row);
    } else if (mode == 1 && m_lnSubStack) {
        const int sub = m_lnSubStack->currentIndex();
        if (sub == 0 && m_lnSavedList && row < m_lnSavedList->count())
            m_lnSavedList->setCurrentRow(row);
        else if (sub == 1 && m_lnBrowseList && row < m_lnBrowseList->count())
            m_lnBrowseList->setCurrentRow(row);
        else if (sub == 2 && m_lnGlobalList && row < m_lnGlobalList->count())
            m_lnGlobalList->setCurrentRow(row);
        else if (sub == 3 && m_lnPluginsList && row < m_lnPluginsList->count())
            m_lnPluginsList->setCurrentRow(row);
        else if (sub == 4 && m_lnChaptersList && row < m_lnChaptersList->count())
            m_lnChaptersList->setCurrentRow(row);
    } else if (mode == 2 && m_localEpubsList && row < m_localEpubsList->count()) {
        m_localEpubsList->setCurrentRow(row);
    }
}

void ReadDeckWindow::onStageBrowserRowActivated(int row) {
    onStageBrowserRowSelected(row);
    if (!m_libraryModeStack)
        return;
    const int mode = m_libraryModeStack->currentIndex();
    if (mode == 0 && m_openSelectedBtn && m_openSelectedBtn->isEnabled()) {
        m_openSelectedBtn->click();
    } else if (mode == 1 && m_lnSubStack) {
        const int sub = m_lnSubStack->currentIndex();
        if (sub == 0 && m_lnOpenSavedBtn && m_lnOpenSavedBtn->isEnabled())
            m_lnOpenSavedBtn->click();
        else if (sub == 1 && m_lnBrowseOpenBtn && m_lnBrowseOpenBtn->isEnabled())
            m_lnBrowseOpenBtn->click();
        else if (sub == 2 && m_lnGlobalOpenBtn && m_lnGlobalOpenBtn->isEnabled())
            m_lnGlobalOpenBtn->click();
        else if (sub == 3)
            activateLnPluginRow(row);
        else if (sub == 4 && m_lnReadChapterBtn && m_lnReadChapterBtn->isEnabled())
            m_lnReadChapterBtn->click();
    } else if (mode == 2 && m_localOpenBtn && m_localOpenBtn->isEnabled()) {
        m_localOpenBtn->click();
    }
}

void ReadDeckWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_headerBar->setActiveTab(tabIdx);
    if (tabIdx == TabLibrary) {
        updateDualScreenListVisibility();
        syncStageLibraryBrowser();
    }
}

void ReadDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_lastDualScreen = assignment.dualScreen;
    m_headerBar->setUserText(duoshared::readDeviceTelemetry(
        {m_cfg.username.isEmpty() ? QStringLiteral("DuoRead") : m_cfg.username,
         assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    updateDualScreenListVisibility();
    syncStageLibraryBrowser();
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
    if (m_cfg.hasAnyLibrary()) {
        m_rootStack->setCurrentIndex(1);
        rebuildLibrarySwitcherBar();
        activateCurrentLibraryView();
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
    const CalibreConfig clientCfg = m_client->config();
    m_cfg.serverUrl = clientCfg.serverUrl;
    m_cfg.username = clientCfg.username;
    m_cfg.password = clientCfg.password;
    m_cfg.allowSelfSignedSsl = clientCfg.allowSelfSignedSsl;

    // Ensure a Calibre-Web library profile exists & stays updated
    bool foundCal = false;
    for (auto &lib : m_cfg.libraries) {
        if (lib.type == LibraryType::CalibreOpds && lib.serverUrl == m_cfg.serverUrl) {
            lib.username = m_cfg.username;
            lib.password = m_cfg.password;
            lib.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
            m_cfg.activeLibraryId = lib.id;
            foundCal = true;
            break;
        }
    }
    if (!foundCal) {
        LibraryProfile cal;
        cal.id = makeLibraryId(QStringLiteral("Calibre-Web"));
        cal.name = QStringLiteral("Calibre-Web");
        cal.type = LibraryType::CalibreOpds;
        cal.serverUrl = m_cfg.serverUrl;
        cal.username = m_cfg.username;
        cal.password = m_cfg.password;
        cal.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        m_cfg.libraries.prepend(cal);
        m_cfg.activeLibraryId = cal.id;
    }
    CalibreConfigStore::saveConfig(m_cfg);
    rebuildLibrarySwitcherBar();

    m_headerBar->setUserText(duoshared::readDeviceTelemetry({username}));
    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    switchTab(TabLibrary);
    m_libraryModeStack->setCurrentIndex(0);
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
    syncStageLibraryBrowser();
}

void ReadDeckWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    const QIcon icon(duoshared::roundedCoverPixmap(pixmap, QSize(kListCoverW, kListCoverH), 6));
    for (int i = 0; i < m_books.size() && i < m_booksList->count(); ++i) {
        if (m_books.at(i).uniqueKey() == cacheKey)
            m_booksList->item(i)->setIcon(icon);
    }
    for (int i = 0; i < m_lnSavedNovels.size() && i < m_lnSavedList->count(); ++i) {
        if (m_lnSavedNovels.at(i).uniqueKey() == cacheKey)
            m_lnSavedList->item(i)->setIcon(icon);
    }
    for (int i = 0; i < m_lnBrowseNovels.size() && i < m_lnBrowseList->count(); ++i) {
        if (m_lnBrowseNovels.at(i).uniqueKey() == cacheKey)
            m_lnBrowseList->item(i)->setIcon(icon);
    }
    for (int i = 0; i < m_lnGlobalNovels.size() && i < m_lnGlobalList->count(); ++i) {
        if (m_lnGlobalNovels.at(i).uniqueKey() == cacheKey)
            m_lnGlobalList->item(i)->setIcon(icon);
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
        m_stage->setContinuousScrollEnabled(m_cfg.continuousScroll);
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
    const int prevCh = m_currentBook.lastChapter;
    m_currentBook.lastChapter = chapterIdx;
    m_currentBook.lastScrollRatio = scrollRatio;

    if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bookKey) {
        // Automatically mark previous chapter read when continuously scrolling forward into the next chapter!
        if (chapterIdx > prevCh && prevCh >= 0 && prevCh < m_lnReadingNovel.chapters.size())
            m_lnReadingNovel.chapters[prevCh].read = true;
        if (chapterIdx >= 0 && chapterIdx < m_lnReadingNovel.chapters.size() && scrollRatio >= 0.85)
            m_lnReadingNovel.chapters[chapterIdx].read = true;
        m_lnReadingNovel.lastChapter = chapterIdx;
        m_lnReadingNovel.lastScrollRatio = scrollRatio;
        m_lnReadingNovel.lastReadEpochMs = QDateTime::currentMSecsSinceEpoch();
        if (m_lnReadingNovel.inLibrary)
            CalibreConfigStore::saveLnNovel(m_lnReadingNovel);
        CalibreConfigStore::saveReadingProgress(bookKey, chapterIdx, scrollRatio, m_currentBook.isRead);
    } else {
        const bool reachedEnd = (m_stage && chapterIdx >= std::max(0, m_stage->chapterCount() - 1) && scrollRatio >= 0.85);
        if (reachedEnd && m_cfg.autoSyncReadState && !m_currentBook.isRead) {
            m_currentBook.isRead = true;
            m_client->toggleReadStatus(m_currentBook, true);
        } else {
            CalibreConfigStore::saveReadingProgress(bookKey, chapterIdx, scrollRatio, m_currentBook.isRead);
        }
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
        m_readerChapterMeta->setText(QStringLiteral("Open a book or light novel from Library."));
        m_prevChapterBigBtn->setEnabled(false);
        m_nextChapterBigBtn->setEnabled(false);
        return;
    }
    const int ch = m_stage->currentChapterIndex();
    const int total = m_stage->chapterCount();
    m_readerBookTitle->setText(m_currentBook.displayTitle());
    const QString srcTag = m_currentBook.isLnNovel
                               ? QStringLiteral("LNReader · %1").arg(m_currentBook.pluginName)
                               : (m_currentBook.isDownloadedOffline ? QStringLiteral("Offline EPUB") : QStringLiteral("Streamed"));
    m_readerChapterMeta->setText(QStringLiteral("Chapter %1 of %2: %3  ·  %4%5")
                                     .arg(ch + 1)
                                     .arg(total)
                                     .arg(m_stage->currentChapterTitle(), srcTag,
                                          m_cfg.continuousScroll ? QStringLiteral(" · Continuous") : QString()));
    m_prevChapterBigBtn->setEnabled(ch > 0);
    m_nextChapterBigBtn->setEnabled(ch + 1 < total);
    m_markReadBtn->setChecked(m_currentBook.isRead);
    m_markReadBtn->setText(m_currentBook.isRead ? QStringLiteral("Read ✓") : QStringLiteral("Mark Read"));
    m_offlineBtn->setText(m_currentBook.isLnNovel
                              ? QStringLiteral("Cache +10 Ch")
                              : (m_currentBook.isDownloadedOffline ? QStringLiteral("Delete Offline")
                                                                   : QStringLiteral("Save Offline")));

    QSignalBlocker block(m_chapterSlider);
    m_chapterSlider->setRange(0, std::max(0, total - 1));
    m_chapterSlider->setValue(ch);
    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateDimDetails();
}

void ReadDeckWindow::updateSettingsLabels() {
    m_scrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed));
    if (m_stickAccelLabel)
        m_stickAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.stickAcceleration));
    m_fontSizeLabel->setText(QStringLiteral("%1 px").arg(m_cfg.fontSizePx));
    if (m_lineHeightLabel)
        m_lineHeightLabel->setText(QStringLiteral("%1%").arg(m_cfg.lineHeightPct));
    const ScrollStick stick = parseScrollStick(m_cfg.scrollStick);
    const DpadScrollMode dpad = parseDpadScrollMode(m_cfg.dpadScrollMode);
    const QString stickStr = (stick == ScrollStick::Left) ? QStringLiteral("Left")
                                                          : ((stick == ScrollStick::Off) ? QStringLiteral("Off") : QStringLiteral("Right"));
    const QString dpadStr = (dpad == DpadScrollMode::Smooth) ? QStringLiteral("Smooth")
                                                             : ((dpad == DpadScrollMode::PageStep) ? QStringLiteral("Page") : QStringLiteral("Off"));
    m_settingsStatusLabel->setText(
        QStringLiteral("Stick: %1 · D-Pad: %2 · Continuous: %3 · %4 libraries")
            .arg(stickStr, dpadStr, m_cfg.continuousScroll ? QStringLiteral("ON") : QStringLiteral("OFF"))
            .arg(m_cfg.libraries.size()));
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
    if (!event->isAutoRepeat() && m_rootStack->currentIndex() == 1 &&
        m_tabStack->currentIndex() == TabReader && m_stage && m_stage->hasOpenDocument()) {
        const auto dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
        if (event->key() == Qt::Key_Up) {
            if (dpadMode == DpadScrollMode::Smooth) {
                m_keyScrollY = -1;
                ensureScrollLoopRunning();
                event->accept();
                return;
            } else if (dpadMode == DpadScrollMode::PageStep) {
                m_stage->scrollVertical(-140);
                event->accept();
                return;
            }
        } else if (event->key() == Qt::Key_Down) {
            if (dpadMode == DpadScrollMode::Smooth) {
                m_keyScrollY = 1;
                ensureScrollLoopRunning();
                event->accept();
                return;
            } else if (dpadMode == DpadScrollMode::PageStep) {
                m_stage->scrollVertical(+140);
                event->accept();
                return;
            }
        }
    }
    QWidget::keyPressEvent(event);
}

void ReadDeckWindow::keyReleaseEvent(QKeyEvent *event) {
    if (!event->isAutoRepeat()) {
        if ((event->key() == Qt::Key_Up && m_keyScrollY < 0) ||
            (event->key() == Qt::Key_Down && m_keyScrollY > 0)) {
            m_keyScrollY = 0;
        }
    }
    QWidget::keyReleaseEvent(event);
}

void ReadDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    QWidget::closeEvent(event);
}

// ---------------------------------------------------------------------------
// Smooth 60fps Joystick + D-Pad Scrolling Engine
// ---------------------------------------------------------------------------

void ReadDeckWindow::ensureScrollLoopRunning() {
    if (!m_stickTimer)
        return;
    const bool anyInput = (std::fabs(m_lx) > 0.01f || std::fabs(m_ly) > 0.01f ||
                           std::fabs(m_rx) > 0.01f || std::fabs(m_ry) > 0.01f ||
                           m_dpadY != 0 || m_keyScrollY != 0 ||
                           std::fabs(m_scrollVelocity) > 0.2);
    if (anyInput && !m_stickTimer->isActive())
        m_stickTimer->start();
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
    if (active == ScrollStick::Off)
        return;
    const float yAxis = (active == ScrollStick::Left) ? ly : ry;
    constexpr float kDeadzone = 0.16f;
    if (std::fabs(yAxis) < kDeadzone)
        return;
    const double scaled = (yAxis > 0.0f ? (yAxis - kDeadzone) : (yAxis + kDeadzone)) / (1.0 - kDeadzone);
    const int px = static_cast<int>(std::lround(scaled * (3.5 + m_cfg.scrollSpeed * 4.2)));
    if (px != 0)
        m_stage->scrollVertical(px);
}

void ReadDeckWindow::handleDpadState(int dx, int dy) {
    m_dpadX = dx;
    m_dpadY = dy;
    ensureScrollLoopRunning();
}

void ReadDeckWindow::onStickTick() {
    if (!m_stage || !m_stage->hasOpenDocument() ||
        !m_rootStack || m_rootStack->currentIndex() != 1 ||
        !m_tabStack || m_tabStack->currentIndex() != TabReader) {
        m_scrollVelocity = 0.0;
        m_scrollFrac = 0.0;
        if (m_stickTimer)
            m_stickTimer->stop();
        return;
    }

    const double maxSpeedPxPerFrame = 2.0 + static_cast<double>(std::clamp(m_cfg.scrollSpeed, 1, 10)) * 2.4;
    const double accel = static_cast<double>(std::clamp(m_cfg.stickAcceleration, 0, 100)) / 100.0;
    const double curveExp = 1.0 + 2.0 * accel; // 0%=linear(1.0), 50%=quadratic(2.0), 100%=cubic(3.0)
    const double rampAlpha = 0.62 - 0.44 * accel;
    const double coastDamp = 0.56 + 0.28 * accel;
    double targetVel = 0.0;

    // 1. Analog stick contribution (when enabled)
    const ScrollStick stick = parseScrollStick(m_cfg.scrollStick);
    if (stick != ScrollStick::Off) {
        const float yAxis = (stick == ScrollStick::Left) ? m_ly : m_ry;
        constexpr float kDeadzone = 0.16f;
        if (std::fabs(yAxis) >= kDeadzone) {
            const double norm = (yAxis > 0.0f ? (yAxis - kDeadzone) : (yAxis + kDeadzone)) / (1.0 - kDeadzone);
            const double curved = (norm >= 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(norm), curveExp);
            targetVel = curved * maxSpeedPxPerFrame;
        }
    }

    // 2. Held D-Pad Up/Down (or Arrow Up/Down) smooth scroll contribution
    const DpadScrollMode dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
    if (dpadMode == DpadScrollMode::Smooth) {
        const int dir = (m_dpadY != 0) ? m_dpadY : m_keyScrollY;
        if (dir != 0)
            targetVel = static_cast<double>(dir) * (maxSpeedPxPerFrame * 0.85);
    }

    // Configurable acceleration ramp when held, silky momentum deceleration when released
    if (std::fabs(targetVel) > 0.05) {
        m_scrollVelocity += (targetVel - m_scrollVelocity) * rampAlpha;
    } else {
        m_scrollVelocity *= coastDamp;
        if (std::fabs(m_scrollVelocity) < 0.22) {
            m_scrollVelocity = 0.0;
            m_scrollFrac = 0.0;
            if (m_stickTimer)
                m_stickTimer->stop();
            return;
        }
    }

    m_scrollFrac += m_scrollVelocity;
    const int deltaPx = static_cast<int>(std::trunc(m_scrollFrac));
    if (deltaPx != 0) {
        m_scrollFrac -= static_cast<double>(deltaPx);
        m_stage->scrollVertical(deltaPx);
    }
}

void ReadDeckWindow::onGamepadButton(int button) {
    using B = duoshared::DuoGamepad::Button;
    const auto b = static_cast<B>(button);
    if (m_rootStack->currentIndex() != 1)
        return;

    if (m_tabStack->currentIndex() == TabLibrary) {
        const int mode = m_libraryModeStack->currentIndex();
        if (mode == 0) {
            if (b == B::DpadUp && m_booksList && m_booksList->count() > 0) {
                m_booksList->setCurrentRow(std::max(0, m_booksList->currentRow() - 1));
            } else if (b == B::DpadDown && m_booksList && m_booksList->count() > 0) {
                m_booksList->setCurrentRow(std::min(m_booksList->count() - 1, m_booksList->currentRow() + 1));
            } else if (b == B::South && m_openSelectedBtn && m_openSelectedBtn->isEnabled()) {
                m_openSelectedBtn->click();
            } else if (b == B::East && m_opdsBackBtn && m_opdsBackBtn->isVisible()) {
                m_opdsBackBtn->click();
            }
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
    } else if (parseDpadScrollMode(m_cfg.dpadScrollMode) == DpadScrollMode::PageStep &&
               m_stage && m_stage->hasOpenDocument()) {
        if (b == B::DpadUp)
            m_stage->scrollVertical(-140);
        else if (b == B::DpadDown)
            m_stage->scrollVertical(+140);
    }
}

} // namespace duoread
