#include "deck_window.h"
#include "config.h"
#include "duo_osk.h"
#include "jellyfin_client.h"
#include "mpv_widget.h"
#include "stage_window.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duofin {

namespace {

constexpr int kListThumbW = 46;
constexpr int kListThumbH = 66;
constexpr int kCompactThumbW = 32;
constexpr int kCompactThumbH = 44;
constexpr int kCardThumbW = 148;
constexpr int kCardThumbH = 178;

QString normalizeViewMode(const QString &mode) {
    if (mode == QLatin1String("cards") || mode == QLatin1String("list") || mode == QLatin1String("compact"))
        return mode;
    return QStringLiteral("compact");
}

QString viewModeButtonText(const QString &mode) {
    if (mode == QLatin1String("cards"))
        return QStringLiteral("⊞ Cards");
    if (mode == QLatin1String("list"))
        return QStringLiteral("▤ List");
    return QStringLiteral("☰ Compact");
}

QSize thumbSizeForMode(const QString &mode) {
    if (mode == QLatin1String("cards"))
        return QSize(kCardThumbW, kCardThumbH);
    if (mode == QLatin1String("list"))
        return QSize(kListThumbW, kListThumbH);
    return QSize(kCompactThumbW, kCompactThumbH);
}

int requestWidthForMode(const QString &mode) {
    return (mode == QLatin1String("cards")) ? 240 : 160;
}

void enableTouchScroll(QAbstractItemView *view) {
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setTextElideMode(Qt::ElideRight);
    QScroller::grabGesture(view->viewport(), QScroller::LeftMouseButtonGesture);
}

void enableTouchScroll(QScrollArea *area) {
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
}

void enableTouchCombo(QComboBox *cb) {
    if (!cb || !cb->view())
        return;
    cb->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    cb->view()->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(cb->view()->viewport(), QScroller::LeftMouseButtonGesture);
}

QPixmap roundedThumbPixmap(const QPixmap &src, const QSize &targetSize, int radius) {
    if (src.isNull())
        return {};
    const QPixmap scaled = src.scaled(targetSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QPixmap dst(targetSize);
    dst.fill(Qt::transparent);
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, targetSize.width(), targetSize.height()), radius, radius);
    p.setClipPath(path);
    const int sx = (scaled.width() - targetSize.width()) / 2;
    const int sy = (scaled.height() - targetSize.height()) / 2;
    p.drawPixmap(-sx, -sy, scaled);
    return dst;
}

QIcon placeholderThumbIcon(const QSize &sz) {
    QPixmap px(sz);
    px.fill(QColor(16, 20, 29));
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QColor(42, 54, 74));
    p.drawRoundedRect(QRectF(0.5, 0.5, sz.width() - 1.0, sz.height() - 1.0), 6.0, 6.0);
    return QIcon(px);
}

QString formatCompactLabel(const MediaItem &item) {
    QString title = item.displayTitle();
    QStringList badges;
    if (item.runtimeTicks > 0)
        badges.append(QStringLiteral("%1m").arg(std::max(1, static_cast<int>(item.runtimeSeconds() / 60.0))));
    if (item.playbackPositionTicks > 0)
        badges.append(QStringLiteral("▶ %1").arg(formatDuration(item.resumeSeconds())));
    else if (item.played)
        badges.append(QStringLiteral("✓"));
    else if (item.childCount > 0 && item.canBrowseChildren())
        badges.append(QStringLiteral("%1").arg(item.childCount));
    if (badges.isEmpty())
        return title;
    return title + QStringLiteral("  ·  ") + badges.join(QStringLiteral(" · "));
}

QString formatCardLabel(const MediaItem &item) {
    if (item.type == QLatin1String("Episode") && item.episodeNumber > 0) {
        const QString se = QStringLiteral("S%1E%2")
                               .arg(item.seasonNumber, 2, 10, QLatin1Char('0'))
                               .arg(item.episodeNumber, 2, 10, QLatin1Char('0'));
        return item.seriesName.isEmpty() ? QStringLiteral("%1 · %2").arg(se, item.name)
                                         : QStringLiteral("%1\n%2 · %3").arg(item.seriesName, se, item.name);
    }
    if (item.productionYear > 0 && item.type == QLatin1String("Movie"))
        return QStringLiteral("%1 (%2)").arg(item.name).arg(item.productionYear);
    return item.name;
}

QString formatListSubtitle(const MediaItem &item) {
    QStringList parts;
    if (item.type == QLatin1String("Episode") && !item.seriesName.isEmpty()) {
        parts.append(item.seriesName);
        parts.append(QStringLiteral("S%1E%2")
                         .arg(item.seasonNumber, 2, 10, QLatin1Char('0'))
                         .arg(item.episodeNumber, 2, 10, QLatin1Char('0')));
    } else if (!item.type.isEmpty()) {
        parts.append(item.type);
    }
    if (item.productionYear > 0)
        parts.append(QString::number(item.productionYear));
    if (item.runtimeTicks > 0)
        parts.append(QStringLiteral("%1m").arg(std::max(1, static_cast<int>(item.runtimeSeconds() / 60.0))));
    if (item.playbackPositionTicks > 0)
        parts.append(QStringLiteral("Resume %1").arg(formatDuration(item.resumeSeconds())));
    else if (item.played)
        parts.append(QStringLiteral("Watched"));
    if (!item.mediaSummary.isEmpty())
        parts.append(item.mediaSummary);
    return parts.join(QStringLiteral(" · "));
}

} // namespace

TouchSlider::TouchSlider(Qt::Orientation orientation, QWidget *parent)
    : QSlider(orientation, parent) {
    setMinimumHeight(40);
}

int TouchSlider::valueFromPos(const QPointF &pos) const {
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect handleRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
    const int handleW = std::max(1, handleRect.width());
    const int span = std::max(1, width() - handleW);
    const int px = static_cast<int>(std::lround(pos.x())) - (handleW / 2);
    return QStyle::sliderValueFromPosition(minimum(), maximum(), std::clamp(px, 0, span), span, opt.upsideDown);
}

void TouchSlider::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        setSliderDown(true);
        const int val = valueFromPos(event->position());
        setValue(val);
        Q_EMIT sliderPressed();
        Q_EMIT sliderMoved(val);
        event->accept();
        return;
    }
    QSlider::mousePressEvent(event);
}

void TouchSlider::mouseMoveEvent(QMouseEvent *event) {
    if ((event->buttons() & Qt::LeftButton) && isSliderDown()) {
        const int val = valueFromPos(event->position());
        setValue(val);
        Q_EMIT sliderMoved(val);
        event->accept();
        return;
    }
    QSlider::mouseMoveEvent(event);
}

void TouchSlider::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && isSliderDown()) {
        const int val = valueFromPos(event->position());
        setValue(val);
        setSliderDown(false);
        Q_EMIT sliderReleased();
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

CinemaDimOverlay::CinemaDimOverlay(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("CinemaDimOverlay"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral("#CinemaDimOverlay { background-color: #000000; }"));
    setFocusPolicy(Qt::StrongFocus);
    if (parent) {
        parent->installEventFilter(this);
        setGeometry(parent->rect());
    }
    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(15000);
    connect(m_clockTimer, &QTimer::timeout, this, [this]() {
        if (m_clockLabel && isVisible())
            m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    });

    auto *lay = new QVBoxLayout(this);
    lay->setAlignment(Qt::AlignCenter);
    lay->setSpacing(14);
    lay->setContentsMargins(60, 40, 60, 40);

    m_clockLabel = new QLabel(QStringLiteral("--:--"), this);
    m_clockLabel->setAlignment(Qt::AlignCenter);
    m_clockLabel->setStyleSheet(QStringLiteral("font-size: 52px; font-weight: 700; color: #364152; background: transparent;"));

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 1000);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedSize(400, 8);
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #10141C; border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: #1D4E6E; border-radius: 4px; }"));

    m_progressText = new QLabel(QStringLiteral("00:00 / 00:00"), this);
    m_progressText->setAlignment(Qt::AlignCenter);
    m_progressText->setStyleSheet(QStringLiteral("font-size: 16px; color: #364152; background: transparent;"));

    auto *hint = new QLabel(QStringLiteral("Tap anywhere to wake controls"), this);
    hint->setAlignment(Qt::AlignCenter);
    hint->setStyleSheet(QStringLiteral("font-size: 14px; color: #242C38; margin-top: 16px; background: transparent;"));

    lay->addWidget(m_clockLabel);
    lay->addWidget(m_progressBar, 0, Qt::AlignCenter);
    lay->addWidget(m_progressText);
    lay->addWidget(hint);
    hide();
}

void CinemaDimOverlay::updateStatus(double posSec, double durSec) {
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    if (durSec > 0.0) {
        const int val = std::clamp(static_cast<int>((posSec / durSec) * 1000.0), 0, 1000);
        m_progressBar->setValue(val);
        m_progressText->setText(QStringLiteral("%1 / %2 · -%3")
                                    .arg(formatDuration(posSec),
                                         formatDuration(durSec),
                                         formatDuration(std::max(0.0, durSec - posSec))));
    } else {
        m_progressBar->setValue(0);
        m_progressText->setText(formatDuration(posSec));
    }
}

bool CinemaDimOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

void CinemaDimOverlay::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
}

void CinemaDimOverlay::showEvent(QShowEvent *event) {
    if (parentWidget())
        setGeometry(parentWidget()->rect());
    raise();
    if (m_clockLabel)
        m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    if (m_clockTimer)
        m_clockTimer->start();
    QWidget::showEvent(event);
}

void CinemaDimOverlay::hideEvent(QHideEvent *event) {
    if (m_clockTimer)
        m_clockTimer->stop();
    QWidget::hideEvent(event);
}

void CinemaDimOverlay::mousePressEvent(QMouseEvent *event) {
    event->accept();
    Q_EMIT wakeRequested();
}

void CinemaDimOverlay::keyPressEvent(QKeyEvent *event) {
    event->accept();
    Q_EMIT wakeRequested();
}

DeckWindow::DeckWindow(JellyfinClient *client, StageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DeckRoot"));
    setWindowTitle(QStringLiteral("DuoFin Deck"));
    m_cfg = m_client ? m_client->config() : ConfigStore::load();
    m_curSubScale = m_cfg.subtitleScale;

    buildUi();
    setThemeMode(parseThemeMode(m_cfg.themeMode), false);
    qApp->installEventFilter(this);

    m_qcPollTimer = new QTimer(this);
    m_qcPollTimer->setInterval(2000);
    connect(m_qcPollTimer, &QTimer::timeout, this, &DeckWindow::onQuickConnectPollTick);

    m_progressReportTimer = new QTimer(this);
    m_progressReportTimer->setInterval(10000);
    connect(m_progressReportTimer, &QTimer::timeout, this, [this]() {
        if (m_hasActiveSession && m_stage && m_stage->mpvWidget()) {
            m_client->reportPlaybackProgress(m_activeSession,
                                             m_stage->mpvWidget()->position(),
                                             m_stage->mpvWidget()->isPaused());
        }
    });

    m_deviceStatusTimer = new QTimer(this);
    m_deviceStatusTimer->setInterval(5000);
    connect(m_deviceStatusTimer, &QTimer::timeout, this, &DeckWindow::updateDeviceTelemetry);
    m_deviceStatusTimer->start();
    updateDeviceTelemetry();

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
    for (QLineEdit *le : {m_serverEdit, m_userEdit, m_passEdit, m_libSearchEdit, m_settingsTestFileEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable()) {
        for (QPushButton *b : {m_step0OskBtn, m_step1OskBtn, m_libSearchOskBtn, m_settingsTestOskBtn}) {
            if (b)
                b->hide();
        }
    }

    if (m_client) {
        connect(m_client, &JellyfinClient::serverProbed, this, &DeckWindow::onServerProbed);
        connect(m_client, &JellyfinClient::quickConnectStarted, this, &DeckWindow::onQuickConnectStarted);
        connect(m_client, &JellyfinClient::quickConnectPolled, this, &DeckWindow::onQuickConnectPolled);
        connect(m_client, &JellyfinClient::authenticated, this, &DeckWindow::onAuthenticated);
        connect(m_client, &JellyfinClient::viewsLoaded, this, &DeckWindow::onViewsLoaded);
        connect(m_client, &JellyfinClient::resumeLoaded, this, &DeckWindow::onResumeLoaded);
        connect(m_client, &JellyfinClient::nextUpLoaded, this, &DeckWindow::onNextUpLoaded);
        connect(m_client, &JellyfinClient::latestLoaded, this, &DeckWindow::onLatestLoaded);
        connect(m_client, &JellyfinClient::itemsLoaded, this, &DeckWindow::onItemsLoaded);
        connect(m_client, &JellyfinClient::itemDetailsLoaded, this, &DeckWindow::onItemDetailsLoaded);
        connect(m_client, &JellyfinClient::playbackReady, this, &DeckWindow::onPlaybackReady);
        connect(m_client, &JellyfinClient::imageReady, this, &DeckWindow::onImageReady);
    }

    if (m_stage && m_stage->mpvWidget()) {
        MpvWidget *mpv = m_stage->mpvWidget();
        connect(mpv, &MpvWidget::positionChanged, this, &DeckWindow::onMpvPositionChanged);
        connect(mpv, &MpvWidget::durationChanged, this, &DeckWindow::onMpvDurationChanged);
        connect(mpv, &MpvWidget::pauseChanged, this, &DeckWindow::onMpvPauseChanged);
        connect(mpv, &MpvWidget::bufferingChanged, this, &DeckWindow::onMpvBufferingChanged);
        connect(mpv, &MpvWidget::volumeChanged, this, &DeckWindow::onMpvVolumeChanged);
        connect(mpv, &MpvWidget::speedChanged, this, &DeckWindow::onMpvSpeedChanged);
        connect(mpv, &MpvWidget::tracksChanged, this, &DeckWindow::onMpvTracksChanged);
        connect(mpv, &MpvWidget::chaptersChanged, this, &DeckWindow::onMpvChaptersChanged);
        connect(mpv, &MpvWidget::mediaStatsChanged, this, &DeckWindow::onMpvMediaStatsChanged);
        connect(mpv, &MpvWidget::delaysChanged, this, &DeckWindow::onMpvDelaysChanged);
        connect(mpv, &MpvWidget::playbackEnded, this, &DeckWindow::onMpvPlaybackEnded);
        connect(mpv, &MpvWidget::playbackError, this, &DeckWindow::onMpvPlaybackError);
    }
}

void DeckWindow::buildUi() {
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);

    m_rootStack = new QStackedWidget(this);
    rootLay->addWidget(m_rootStack);

    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createBrowsePage());
    m_rootStack->addWidget(createPlaybackPage());

    m_dimOverlay = new CinemaDimOverlay(this);
    connect(m_dimOverlay, &CinemaDimOverlay::wakeRequested, this, [this]() {
        m_dimOverlay->hide();
    });

    m_rootStack->setCurrentIndex(0);
}

QWidget *DeckWindow::createLoginPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(8);

    m_loginStepStack = new QStackedWidget(page);
    lay->addWidget(m_loginStepStack, 1);

    // Step 0: Server Setup ONLY (auto-detects HTTP/HTTPS)
    auto *step0 = new QWidget(m_loginStepStack);
    step0->setObjectName(QStringLiteral("PageContainer"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(0, 0, 0, 0);
    s0Lay->setSpacing(10);

    m_loginStep0Header = new QWidget(step0);
    auto *h0Lay = new QHBoxLayout(m_loginStep0Header);
    h0Lay->setContentsMargins(0, 0, 0, 0);
    h0Lay->setSpacing(10);
    auto *title0 = new QLabel(QStringLiteral("Connect to Jellyfin"), m_loginStep0Header);
    title0->setObjectName(QStringLiteral("PageTitle"));

    m_loginThemeBtn = new QPushButton(themeModeDisplayName(parseThemeMode(m_cfg.themeMode)), m_loginStep0Header);
    m_loginThemeBtn->setMinimumSize(142, 46);
    connect(m_loginThemeBtn, &QPushButton::clicked, this, [this]() {
        const ThemeMode next = (parseThemeMode(m_cfg.themeMode) == ThemeMode::Amoled)
                                   ? ThemeMode::Midnight
                                   : ThemeMode::Amoled;
        setThemeMode(next, true);
    });

    auto *quitBtn0 = new QPushButton(QStringLiteral("Quit"), m_loginStep0Header);
    quitBtn0->setMinimumSize(92, 46);
    connect(quitBtn0, &QPushButton::clicked, this, [this]() { close(); });
    h0Lay->addWidget(title0, 1);
    h0Lay->addWidget(m_loginThemeBtn);
    h0Lay->addWidget(quitBtn0);
    s0Lay->addWidget(m_loginStep0Header);

    m_step0TopSpacer = new QWidget(step0);
    m_step0TopSpacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    s0Lay->addWidget(m_step0TopSpacer, 1);

    auto *srvCard = new QFrame(step0);
    srvCard->setObjectName(QStringLiteral("CardFrame"));
    auto *srvCardLay = new QVBoxLayout(srvCard);
    srvCardLay->setContentsMargins(16, 12, 16, 12);
    srvCardLay->setSpacing(8);

    m_step0TitleLabel = new QLabel(QStringLiteral("Step 1 of 2 · Enter Your Jellyfin Server"), srvCard);
    m_step0TitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    srvCardLay->addWidget(m_step0TitleLabel);

    auto *srvRow = new QHBoxLayout();
    srvRow->setSpacing(8);
    m_serverEdit = new QLineEdit(srvCard);
    m_serverEdit->setPlaceholderText(QStringLiteral("your-server:8096 or jellyfin.example.com"));
    m_serverEdit->setText(m_cfg.serverUrl);
    auto *probeBtn = new QPushButton(QStringLiteral("Connect →"), srvCard);
    probeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    probeBtn->setMinimumWidth(148);
    connect(probeBtn, &QPushButton::clicked, this, &DeckWindow::onProbeServer);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &DeckWindow::onProbeServer);

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), srvCard);
    m_step0OskBtn->setMinimumWidth(56);
    connect(m_step0OskBtn, &QPushButton::clicked, this, [this]() {
        if (m_serverEdit)
            m_serverEdit->setFocus();
        m_activeInput = m_serverEdit;
        duoshared::DuoOskWatcher::toggleOsk();
    });

    srvRow->addWidget(m_serverEdit, 1);
    srvRow->addWidget(probeBtn);
    srvRow->addWidget(m_step0OskBtn);
    srvCardLay->addLayout(srvRow);

    m_serverStatusLabel = new QLabel(
        QStringLiteral("Enter host and port (HTTP / HTTPS is detected automatically)."), srvCard);
    m_serverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_serverStatusLabel->setWordWrap(true);
    srvCardLay->addWidget(m_serverStatusLabel);

    s0Lay->addWidget(srvCard);

    m_step0BottomSpacer = new QWidget(step0);
    m_step0BottomSpacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    s0Lay->addWidget(m_step0BottomSpacer, 1);

    m_loginStepStack->addWidget(step0);

    // Step 1: Authenticate to Connected Server (Quick Connect or Username & Password)
    auto *step1 = new QWidget(m_loginStepStack);
    step1->setObjectName(QStringLiteral("PageContainer"));
    auto *s1Lay = new QVBoxLayout(step1);
    s1Lay->setContentsMargins(0, 0, 0, 0);
    s1Lay->setSpacing(10);

    m_loginStep1Header = new QWidget(step1);
    auto *h1Lay = new QHBoxLayout(m_loginStep1Header);
    h1Lay->setContentsMargins(0, 0, 0, 0);
    h1Lay->setSpacing(8);

    m_changeServerBtn = new QPushButton(QStringLiteral("← Change Server"), m_loginStep1Header);
    m_changeServerBtn->setMinimumSize(148, 46);
    connect(m_changeServerBtn, &QPushButton::clicked, this, [this]() {
        stopQuickConnect();
        m_loginErrorLabel->hide();
        m_loginStepStack->setCurrentIndex(0);
        m_stage->showWelcome(QStringLiteral("Enter your Jellyfin server on the bottom screen"));
        syncOskUiState();
    });

    m_connectedServerPill = new QLabel(QStringLiteral("Server Connected"), m_loginStep1Header);
    m_connectedServerPill->setObjectName(QStringLiteral("UserPill"));

    m_loginStep1ThemeBtn = new QPushButton(themeModeDisplayName(parseThemeMode(m_cfg.themeMode)), m_loginStep1Header);
    m_loginStep1ThemeBtn->setMinimumSize(134, 46);
    connect(m_loginStep1ThemeBtn, &QPushButton::clicked, this, [this]() {
        const ThemeMode next = (parseThemeMode(m_cfg.themeMode) == ThemeMode::Amoled)
                                   ? ThemeMode::Midnight
                                   : ThemeMode::Amoled;
        setThemeMode(next, true);
    });

    auto *quitBtn1 = new QPushButton(QStringLiteral("Quit"), m_loginStep1Header);
    quitBtn1->setMinimumSize(84, 46);
    connect(quitBtn1, &QPushButton::clicked, this, [this]() { close(); });

    h1Lay->addWidget(m_changeServerBtn);
    h1Lay->addWidget(m_connectedServerPill, 1);
    h1Lay->addWidget(m_loginStep1ThemeBtn);
    h1Lay->addWidget(quitBtn1);
    s1Lay->addWidget(m_loginStep1Header);

    auto *cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(12);

    // Quick Connect Card (hidden automatically when bottom OSK opens)
    auto *qcBox = new QGroupBox(QStringLiteral("Quick Connect (No Typing Needed)"), step1);
    m_qcCard = qcBox;
    auto *qcLay = new QVBoxLayout(qcBox);
    qcLay->setSpacing(10);

    m_qcCodeLabel = new QLabel(QStringLiteral("--- ---"), qcBox);
    m_qcCodeLabel->setObjectName(QStringLiteral("QuickConnectCode"));
    m_qcCodeLabel->setAlignment(Qt::AlignCenter);

    m_qcStatusLabel = new QLabel(QStringLiteral("Tap below to generate a 6-digit login code"), qcBox);
    m_qcStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_qcStatusLabel->setAlignment(Qt::AlignCenter);
    m_qcStatusLabel->setWordWrap(true);

    m_qcBtn = new QPushButton(QStringLiteral("Start Quick Connect"), qcBox);
    m_qcBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_qcBtn->setMinimumHeight(54);
    connect(m_qcBtn, &QPushButton::clicked, this, &DeckWindow::onStartQuickConnect);

    qcLay->addWidget(m_qcCodeLabel);
    qcLay->addWidget(m_qcStatusLabel, 1);
    qcLay->addWidget(m_qcBtn);
    cardsRow->addWidget(qcBox, 1);

    // Password Card
    auto *pwBox = new QGroupBox(QStringLiteral("Username && Password"), step1);
    m_pwCard = pwBox;
    auto *pwLay = new QVBoxLayout(pwBox);
    pwLay->setSpacing(8);

    m_userEdit = new QLineEdit(pwBox);
    m_userEdit->setPlaceholderText(QStringLiteral("Username"));
    m_userEdit->setText(m_cfg.userName);

    m_passEdit = new QLineEdit(pwBox);
    m_passEdit->setPlaceholderText(QStringLiteral("Password (leave blank if none)"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &DeckWindow::onPasswordLogin);

    auto *pwBtns = new QHBoxLayout();
    pwBtns->setSpacing(8);
    auto *signBtn = new QPushButton(QStringLiteral("Sign In"), pwBox);
    signBtn->setObjectName(QStringLiteral("PrimaryButton"));
    signBtn->setMinimumHeight(48);
    connect(signBtn, &QPushButton::clicked, this, &DeckWindow::onPasswordLogin);

    m_step1OskBtn = new QPushButton(QStringLiteral("⌨"), pwBox);
    m_step1OskBtn->setMinimumSize(56, 48);
    connect(m_step1OskBtn, &QPushButton::clicked, this, [this]() {
        if (!m_activeInput || (m_activeInput != m_userEdit && m_activeInput != m_passEdit))
            m_activeInput = m_userEdit;
        if (m_activeInput)
            m_activeInput->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    pwBtns->addWidget(signBtn, 1);
    pwBtns->addWidget(m_step1OskBtn);

    m_pwSpacer = new QWidget(pwBox);
    m_pwSpacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    pwLay->addWidget(m_userEdit);
    pwLay->addWidget(m_passEdit);
    pwLay->addWidget(m_pwSpacer, 1);
    pwLay->addLayout(pwBtns);
    cardsRow->addWidget(pwBox, 1);

    s1Lay->addLayout(cardsRow, 1);
    m_step1BottomSpacer = new QWidget(step1);
    m_step1BottomSpacer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    m_step1BottomSpacer->hide();
    s1Lay->addWidget(m_step1BottomSpacer, 1);
    m_loginStepStack->addWidget(step1);
    m_loginStepStack->setCurrentIndex(0);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);

    return page;
}

QWidget *DeckWindow::createBrowsePage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(10, 6, 10, 6);
    lay->setSpacing(6);

    // Top Navigation Bar (Home | Libraries | Settings; collapses automatically while scrolled down)
    m_browseNavWidget = new QWidget(page);
    auto *navRow = new QHBoxLayout(m_browseNavWidget);
    navRow->setContentsMargins(0, 0, 0, 0);
    navRow->setSpacing(8);

    m_navHomeBtn = new QPushButton(QStringLiteral("Home"), m_browseNavWidget);
    m_navLibBtn = new QPushButton(QStringLiteral("Libraries"), m_browseNavWidget);
    m_navSettingsBtn = new QPushButton(QStringLiteral("Settings"), m_browseNavWidget);
    for (QPushButton *b : {m_navHomeBtn, m_navLibBtn, m_navSettingsBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(40);
    }

    connect(m_navHomeBtn, &QPushButton::clicked, this, [this]() { switchBrowseTab(0); });
    connect(m_navLibBtn, &QPushButton::clicked, this, [this]() { switchBrowseTab(1); });
    connect(m_navSettingsBtn, &QPushButton::clicked, this, [this]() { switchBrowseTab(2); });

    m_userPillLabel = new QLabel(QStringLiteral("Ready"), m_browseNavWidget);
    m_userPillLabel->setObjectName(QStringLiteral("UserPill"));
    m_userPillLabel->setMaximumWidth(160);

    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), m_browseNavWidget);
    quitBtn->setMinimumSize(76, 40);
    connect(quitBtn, &QPushButton::clicked, this, [this]() { close(); });

    navRow->addWidget(m_navHomeBtn);
    navRow->addWidget(m_navLibBtn);
    navRow->addWidget(m_navSettingsBtn);
    navRow->addStretch(1);
    navRow->addWidget(m_userPillLabel);
    navRow->addWidget(quitBtn);
    lay->addWidget(m_browseNavWidget);

    // Consolidated Sticky Mini-Bar (shown automatically when scrolling down to maximize viewport)
    auto *stickyFrame = new QFrame(page);
    stickyFrame->setObjectName(QStringLiteral("StickyMiniBar"));
    m_stickyBar = stickyFrame;
    auto *stickyLay = new QHBoxLayout(m_stickyBar);
    stickyLay->setContentsMargins(8, 3, 8, 3);
    stickyLay->setSpacing(6);

    m_stickyTopBtn = new QPushButton(QStringLiteral("↑ Menu"), m_stickyBar);
    m_stickyTopBtn->setObjectName(QStringLiteral("CompactPill"));
    connect(m_stickyTopBtn, &QPushButton::clicked, this, [this]() {
        if (m_browseStack->currentIndex() == 0 && m_homeList)
            m_homeList->verticalScrollBar()->setValue(0);
        else if (m_browseStack->currentIndex() == 1 && m_libList)
            m_libList->verticalScrollBar()->setValue(0);
        setHeadersCollapsed(false);
    });

    m_stickyBackBtn = new QPushButton(QStringLiteral("← Back"), m_stickyBar);
    m_stickyBackBtn->setObjectName(QStringLiteral("CompactPill"));
    connect(m_stickyBackBtn, &QPushButton::clicked, this, [this]() {
        if (m_libBackBtn && m_libBackBtn->isEnabled())
            m_libBackBtn->click();
    });

    m_stickyTitleLabel = new QLabel(QStringLiteral("Home"), m_stickyBar);
    m_stickyTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_stickyTitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_stickySearchBtn = new QPushButton(QStringLiteral("🔍"), m_stickyBar);
    m_stickySearchBtn->setObjectName(QStringLiteral("CompactPill"));
    m_stickySearchBtn->setMinimumWidth(42);
    connect(m_stickySearchBtn, &QPushButton::clicked, this, [this]() {
        setHeadersCollapsed(false);
        if (m_libSearchToggleBtn && !m_libSearchToggleBtn->isChecked())
            m_libSearchToggleBtn->click();
        else if (m_libSearchEdit)
            m_libSearchEdit->setFocus();
    });

    m_stickyViewBtn = new QPushButton(viewModeButtonText(normalizeViewMode(m_cfg.libraryViewMode)), m_stickyBar);
    m_stickyViewBtn->setObjectName(QStringLiteral("CompactPill"));
    connect(m_stickyViewBtn, &QPushButton::clicked, this, &DeckWindow::cycleLibraryViewMode);

    stickyLay->addWidget(m_stickyTopBtn);
    stickyLay->addWidget(m_stickyBackBtn);
    stickyLay->addWidget(m_stickyTitleLabel, 1);
    stickyLay->addWidget(m_stickySearchBtn);
    stickyLay->addWidget(m_stickyViewBtn);
    m_stickyBar->hide();
    lay->addWidget(m_stickyBar);

    m_browseStack = new QStackedWidget(page);
    lay->addWidget(m_browseStack, 1);

    // Subpage 0: Home
    auto *homePage = new QWidget(page);
    homePage->setObjectName(QStringLiteral("PageContainer"));
    auto *homeLay = new QVBoxLayout(homePage);
    homeLay->setContentsMargins(0, 0, 0, 0);
    homeLay->setSpacing(6);

    m_homeHeaderWidget = new QWidget(homePage);
    auto *hFilterRow = new QHBoxLayout(m_homeHeaderWidget);
    hFilterRow->setContentsMargins(0, 0, 0, 0);
    hFilterRow->setSpacing(6);
    m_homeResumeBtn = new QPushButton(QStringLiteral("Continue Watching"), m_homeHeaderWidget);
    m_homeNextBtn = new QPushButton(QStringLiteral("Next Up"), m_homeHeaderWidget);
    m_homeLatestBtn = new QPushButton(QStringLiteral("Recently Added"), m_homeHeaderWidget);
    m_homeViewModeBtn = new QPushButton(viewModeButtonText(normalizeViewMode(m_cfg.libraryViewMode)), m_homeHeaderWidget);
    m_homeViewModeBtn->setObjectName(QStringLiteral("CompactPill"));
    auto *refreshBtn = new QPushButton(QStringLiteral("↻"), m_homeHeaderWidget);
    refreshBtn->setObjectName(QStringLiteral("CompactPill"));
    refreshBtn->setMinimumWidth(42);
    for (QPushButton *b : {m_homeResumeBtn, m_homeNextBtn, m_homeLatestBtn}) {
        b->setCheckable(true);
        b->setObjectName(QStringLiteral("CompactPill"));
    }
    connect(m_homeResumeBtn, &QPushButton::clicked, this, [this]() { switchHomeSection(0); });
    connect(m_homeNextBtn, &QPushButton::clicked, this, [this]() { switchHomeSection(1); });
    connect(m_homeLatestBtn, &QPushButton::clicked, this, [this]() { switchHomeSection(2); });
    connect(m_homeViewModeBtn, &QPushButton::clicked, this, &DeckWindow::cycleLibraryViewMode);
    connect(refreshBtn, &QPushButton::clicked, this, [this]() { m_client->fetchHomeData(); });
    hFilterRow->addWidget(m_homeResumeBtn);
    hFilterRow->addWidget(m_homeNextBtn);
    hFilterRow->addWidget(m_homeLatestBtn);
    hFilterRow->addStretch(1);
    hFilterRow->addWidget(m_homeViewModeBtn);
    hFilterRow->addWidget(refreshBtn);
    homeLay->addWidget(m_homeHeaderWidget);

    m_homeList = new QListWidget(homePage);
    enableTouchScroll(m_homeList);
    applyViewModeToList(m_homeList);
    connect(m_homeList->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int val) {
        if (m_updatingCollapse || m_browseStack->currentIndex() != 0)
            return;
        if (!m_headersCollapsed && val > 36)
            setHeadersCollapsed(true);
        else if (m_headersCollapsed && val <= 4)
            setHeadersCollapsed(false);
    });
    connect(m_homeList, &QListWidget::currentRowChanged, this, [this](int row) {
        const auto &vec = (m_homeSection == 0) ? m_resumeItems : (m_homeSection == 1 ? m_nextUpItems : m_latestItems);
        if (row >= 0 && row < vec.size())
            updateActionBar(vec[row]);
    });
    connect(m_homeList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        const int row = m_homeList->currentRow();
        const auto &vec = (m_homeSection == 0) ? m_resumeItems : (m_homeSection == 1 ? m_nextUpItems : m_latestItems);
        if (row >= 0 && row < vec.size()) {
            if (vec[row].canBrowseChildren())
                openBrowseItem(vec[row]);
            else
                playBrowseItem(vec[row]);
        }
    });
    homeLay->addWidget(m_homeList, 1);
    m_browseStack->addWidget(homePage);

    // Subpage 1: Libraries (zero horizontal scroll, Music sub-tabs, per-library inline search)
    auto *libPage = new QWidget(page);
    libPage->setObjectName(QStringLiteral("PageContainer"));
    auto *libLay = new QVBoxLayout(libPage);
    libLay->setContentsMargins(0, 0, 0, 0);
    libLay->setSpacing(5);

    m_libHeaderWidget = new QWidget(libPage);
    auto *libHdrLay = new QVBoxLayout(m_libHeaderWidget);
    libHdrLay->setContentsMargins(0, 0, 0, 0);
    libHdrLay->setSpacing(5);

    // Non-scrolling wrapping grid for library pills (zero horizontal scroll ever)
    m_libBarWidget = new QWidget(m_libHeaderWidget);
    m_libBarWidget->setObjectName(QStringLiteral("PageContainer"));
    auto *libPillsGrid = new QGridLayout(m_libBarWidget);
    libPillsGrid->setContentsMargins(0, 0, 0, 0);
    libPillsGrid->setHorizontalSpacing(6);
    libPillsGrid->setVerticalSpacing(5);
    libHdrLay->addWidget(m_libBarWidget);

    // Music sub-function bar (Artists/Folders | Albums | Playlists) — visible only inside Music library
    m_musicSubBar = new QWidget(m_libHeaderWidget);
    auto *musicSubLay = new QHBoxLayout(m_musicSubBar);
    musicSubLay->setContentsMargins(0, 0, 0, 0);
    musicSubLay->setSpacing(6);
    m_musicLibraryBtn = new QPushButton(QStringLiteral("Artists && Library"), m_musicSubBar);
    m_musicAlbumsBtn = new QPushButton(QStringLiteral("Albums"), m_musicSubBar);
    m_musicPlaylistsBtn = new QPushButton(QStringLiteral("Playlists"), m_musicSubBar);
    for (QPushButton *b : {m_musicLibraryBtn, m_musicAlbumsBtn, m_musicPlaylistsBtn}) {
        b->setCheckable(true);
        b->setObjectName(QStringLiteral("SubTabPill"));
    }
    connect(m_musicLibraryBtn, &QPushButton::clicked, this, [this]() { switchMusicSubSection(0); });
    connect(m_musicAlbumsBtn, &QPushButton::clicked, this, [this]() { switchMusicSubSection(1); });
    connect(m_musicPlaylistsBtn, &QPushButton::clicked, this, [this]() { switchMusicSubSection(2); });
    musicSubLay->addWidget(m_musicLibraryBtn);
    musicSubLay->addWidget(m_musicAlbumsBtn);
    musicSubLay->addWidget(m_musicPlaylistsBtn);
    musicSubLay->addStretch(1);
    m_musicSubBar->hide();
    libHdrLay->addWidget(m_musicSubBar);

    // Breadcrumb + Per-Library Search Toggle + View Mode Toggle
    auto *crumbRow = new QHBoxLayout();
    crumbRow->setSpacing(6);
    m_libBackBtn = new QPushButton(QStringLiteral("← Back"), m_libHeaderWidget);
    m_libBackBtn->setObjectName(QStringLiteral("CompactPill"));
    m_libBackBtn->setMinimumWidth(84);
    m_libBackBtn->setEnabled(false);
    connect(m_libBackBtn, &QPushButton::clicked, this, [this]() {
        if (!m_activeLibSearchTerm.isEmpty()) {
            clearLibrarySearch(true);
            return;
        }
        if (m_browsePath.size() > 1) {
            m_browsePath.removeLast();
            const auto &top = m_browsePath.last();
            QStringList crumbs;
            for (const auto &lvl : std::as_const(m_browsePath))
                crumbs.append(lvl.title);
            m_libBreadcrumbLabel->setText(crumbs.join(QStringLiteral(" > ")));
            m_libBackBtn->setEnabled(m_browsePath.size() > 1);
            updateStickyBar();
            m_client->fetchItems(QStringLiteral("lib"), top.parentId, top.includeTypes);
        }
    });

    m_libBreadcrumbLabel = new QLabel(QStringLiteral("Select a library"), m_libHeaderWidget);
    m_libBreadcrumbLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_libBreadcrumbLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_libSearchToggleBtn = new QPushButton(QStringLiteral("🔍 Search"), m_libHeaderWidget);
    m_libSearchToggleBtn->setCheckable(true);
    m_libSearchToggleBtn->setObjectName(QStringLiteral("CompactPill"));
    connect(m_libSearchToggleBtn, &QPushButton::clicked, this, [this](bool checked) {
        if (m_libSearchBar)
            m_libSearchBar->setVisible(checked);
        if (checked) {
            setHeadersCollapsed(false);
            if (m_libSearchEdit) {
                m_libSearchEdit->setFocus();
                m_activeInput = m_libSearchEdit;
            }
        } else {
            duoshared::DuoOskWatcher::hideOsk();
            if (!m_activeLibSearchTerm.isEmpty())
                clearLibrarySearch(true);
        }
        syncOskUiState();
    });

    m_libViewModeBtn = new QPushButton(viewModeButtonText(normalizeViewMode(m_cfg.libraryViewMode)), m_libHeaderWidget);
    m_libViewModeBtn->setObjectName(QStringLiteral("CompactPill"));
    connect(m_libViewModeBtn, &QPushButton::clicked, this, &DeckWindow::cycleLibraryViewMode);

    crumbRow->addWidget(m_libBackBtn);
    crumbRow->addWidget(m_libBreadcrumbLabel, 1);
    crumbRow->addWidget(m_libSearchToggleBtn);
    crumbRow->addWidget(m_libViewModeBtn);
    libHdrLay->addLayout(crumbRow);

    // Inline Per-Library Search Bar (scoped strictly to the active library's ParentId)
    m_libSearchBar = new QWidget(m_libHeaderWidget);
    auto *sRow = new QHBoxLayout(m_libSearchBar);
    sRow->setContentsMargins(0, 0, 0, 0);
    sRow->setSpacing(6);
    m_libSearchEdit = new QLineEdit(m_libSearchBar);
    m_libSearchEdit->setPlaceholderText(QStringLiteral("Search inside library..."));
    auto *goBtn = new QPushButton(QStringLiteral("Search"), m_libSearchBar);
    goBtn->setObjectName(QStringLiteral("PrimaryButton"));
    goBtn->setMinimumWidth(88);
    m_libSearchOskBtn = new QPushButton(QStringLiteral("⌨"), m_libSearchBar);
    m_libSearchOskBtn->setMinimumSize(50, 38);
    connect(m_libSearchOskBtn, &QPushButton::clicked, this, [this]() {
        m_libSearchEdit->setFocus();
        m_activeInput = m_libSearchEdit;
        duoshared::DuoOskWatcher::toggleOsk();
    });
    m_libSearchClearBtn = new QPushButton(QStringLiteral("✕"), m_libSearchBar);
    m_libSearchClearBtn->setMinimumSize(44, 38);
    connect(m_libSearchClearBtn, &QPushButton::clicked, this, [this]() {
        clearLibrarySearch(true);
    });
    connect(goBtn, &QPushButton::clicked, this, &DeckWindow::runLibrarySearch);
    connect(m_libSearchEdit, &QLineEdit::returnPressed, this, &DeckWindow::runLibrarySearch);
    sRow->addWidget(m_libSearchEdit, 1);
    sRow->addWidget(goBtn);
    sRow->addWidget(m_libSearchOskBtn);
    sRow->addWidget(m_libSearchClearBtn);
    m_libSearchBar->hide();
    libHdrLay->addWidget(m_libSearchBar);

    libLay->addWidget(m_libHeaderWidget);

    m_libList = new QListWidget(libPage);
    enableTouchScroll(m_libList);
    applyViewModeToList(m_libList);
    connect(m_libList->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int val) {
        if (m_updatingCollapse || m_browseStack->currentIndex() != 1)
            return;
        if (m_libSearchBar && m_libSearchBar->isVisible())
            return;
        if (!m_headersCollapsed && val > 36)
            setHeadersCollapsed(true);
        else if (m_headersCollapsed && val <= 4)
            setHeadersCollapsed(false);
    });
    connect(m_libList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_libItems.size())
            updateActionBar(m_libItems[row]);
    });
    connect(m_libList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        const int row = m_libList->currentRow();
        if (row >= 0 && row < m_libItems.size()) {
            if (m_libItems[row].canBrowseChildren())
                openBrowseItem(m_libItems[row]);
            else
                playBrowseItem(m_libItems[row]);
        }
    });
    libLay->addWidget(m_libList, 1);
    m_browseStack->addWidget(libPage);

    // Subpage 2: Settings
    auto *settingsScroll = new QScrollArea(page);
    settingsScroll->setFrameShape(QFrame::NoFrame);
    settingsScroll->setWidgetResizable(true);
    enableTouchScroll(settingsScroll);
    auto *settingsInner = new QWidget(settingsScroll);
    settingsInner->setObjectName(QStringLiteral("ScrollContent"));
    auto *form = new QFormLayout(settingsInner);
    form->setContentsMargins(12, 10, 12, 10);
    form->setSpacing(12);

    m_settingsThemeCombo = new QComboBox(settingsInner);
    m_settingsThemeCombo->addItem(QStringLiteral("AMOLED Black (True #000 — Best for Night)"), QStringLiteral("amoled"));
    m_settingsThemeCombo->addItem(QStringLiteral("Midnight Slate (Soft Dark Blue-Grey)"), QStringLiteral("midnight"));
    enableTouchCombo(m_settingsThemeCombo);
    connect(m_settingsThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls)
            return;
        setThemeMode(parseThemeMode(m_settingsThemeCombo->currentData().toString()), true);
    });

    m_settingsViewModeCombo = new QComboBox(settingsInner);
    m_settingsViewModeCombo->addItem(QStringLiteral("Compact List (More Items Per Screen)"), QStringLiteral("compact"));
    m_settingsViewModeCombo->addItem(QStringLiteral("Card Grid (Poster Cards)"), QStringLiteral("cards"));
    m_settingsViewModeCombo->addItem(QStringLiteral("Detailed List (Large Thumbnails)"), QStringLiteral("list"));
    enableTouchCombo(m_settingsViewModeCombo);
    if (const int vIdx = m_settingsViewModeCombo->findData(normalizeViewMode(m_cfg.libraryViewMode)); vIdx >= 0)
        m_settingsViewModeCombo->setCurrentIndex(vIdx);
    connect(m_settingsViewModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls)
            return;
        setLibraryViewMode(m_settingsViewModeCombo->currentData().toString(), true);
    });

    m_settingsOskMirrorCombo = new QComboBox(settingsInner);
    m_settingsOskMirrorCombo->addItem(QStringLiteral("Mirror Active Input to Top Screen (Recommended)"), true);
    m_settingsOskMirrorCombo->addItem(QStringLiteral("Compact Bottom Screen Only"), false);
    enableTouchCombo(m_settingsOskMirrorCombo);
    m_settingsOskMirrorCombo->setCurrentIndex(m_cfg.mirrorTopOnKeyboard ? 0 : 1);
    connect(m_settingsOskMirrorCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls)
            return;
        m_cfg.mirrorTopOnKeyboard = m_settingsOskMirrorCombo->currentData().toBool();
        saveConfig();
        syncOskUiState();
    });

    m_settingsHwdecCombo = new QComboBox(settingsInner);
    m_settingsHwdecCombo->addItem(QStringLiteral("Auto Safe (Recommended)"), QStringLiteral("auto-safe"));
    m_settingsHwdecCombo->addItem(QStringLiteral("Qualcomm Venus V4L2-M2M (Copy)"), QStringLiteral("v4l2m2m-copy"));
    m_settingsHwdecCombo->addItem(QStringLiteral("Software CPU Decode"), QStringLiteral("no"));
    enableTouchCombo(m_settingsHwdecCombo);
    if (const int idx = m_settingsHwdecCombo->findData(m_cfg.hwdecMode); idx >= 0)
        m_settingsHwdecCombo->setCurrentIndex(idx);
    connect(m_settingsHwdecCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.hwdecMode = m_settingsHwdecCombo->currentData().toString();
        saveConfig();
    });

    m_settingsBitrateCombo = new QComboBox(settingsInner);
    m_settingsBitrateCombo->addItem(QStringLiteral("Direct Play (Original)"), 0);
    m_settingsBitrateCombo->addItem(QStringLiteral("20 Mbps (1080p High)"), 20);
    m_settingsBitrateCombo->addItem(QStringLiteral("10 Mbps (1080p)"), 10);
    m_settingsBitrateCombo->addItem(QStringLiteral("8 Mbps (720p/1080p)"), 8);
    m_settingsBitrateCombo->addItem(QStringLiteral("4 Mbps (720p)"), 4);
    m_settingsBitrateCombo->addItem(QStringLiteral("2 Mbps (Mobile)"), 2);
    enableTouchCombo(m_settingsBitrateCombo);
    if (const int idx = m_settingsBitrateCombo->findData(m_cfg.maxBitrateMbps); idx >= 0)
        m_settingsBitrateCombo->setCurrentIndex(idx);
    connect(m_settingsBitrateCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.maxBitrateMbps = m_settingsBitrateCombo->currentData().toInt();
        saveConfig();
    });

    m_settingsSubScaleCombo = new QComboBox(settingsInner);
    for (double sc : {0.7, 0.85, 1.0, 1.2, 1.4, 1.6}) {
        m_settingsSubScaleCombo->addItem(QStringLiteral("%1x").arg(sc, 0, 'f', 2), sc);
    }
    enableTouchCombo(m_settingsSubScaleCombo);
    if (const int idx = m_settingsSubScaleCombo->findData(m_cfg.subtitleScale); idx >= 0)
        m_settingsSubScaleCombo->setCurrentIndex(idx);
    else
        m_settingsSubScaleCombo->setCurrentIndex(2);
    connect(m_settingsSubScaleCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.subtitleScale = m_settingsSubScaleCombo->currentData().toDouble();
        m_curSubScale = m_cfg.subtitleScale;
        saveConfig();
    });

    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(10);
    m_settingsVolSlider = new TouchSlider(Qt::Horizontal, settingsInner);
    m_settingsVolSlider->setRange(0, 100);
    m_settingsVolSlider->setValue(m_cfg.defaultVolume);
    m_settingsVolLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.defaultVolume), settingsInner);
    m_settingsVolLabel->setMinimumWidth(52);
    m_settingsVolLabel->setAlignment(Qt::AlignCenter);
    connect(m_settingsVolSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.defaultVolume = val;
        m_settingsVolLabel->setText(QStringLiteral("%1%").arg(val));
        saveConfig();
    });
    volRow->addWidget(m_settingsVolSlider, 1);
    volRow->addWidget(m_settingsVolLabel);

    m_settingsScreenLabel = new QLabel(ScreenRouter::detectScreens().summary, settingsInner);
    m_settingsScreenLabel->setObjectName(QStringLiteral("AccentText"));
    m_settingsScreenLabel->setWordWrap(true);

    auto *testRow = new QHBoxLayout();
    testRow->setSpacing(8);
    m_settingsTestFileEdit = new QLineEdit(settingsInner);
    m_settingsTestFileEdit->setPlaceholderText(QStringLiteral("/path/to/video.mp4 or stream URL"));
    m_settingsTestOskBtn = new QPushButton(QStringLiteral("⌨"), settingsInner);
    m_settingsTestOskBtn->setMinimumSize(54, 48);
    connect(m_settingsTestOskBtn, &QPushButton::clicked, this, [this]() {
        m_settingsTestFileEdit->setFocus();
        m_activeInput = m_settingsTestFileEdit;
        duoshared::DuoOskWatcher::toggleOsk();
    });
    auto *pickBtn = new QPushButton(QStringLiteral("Browse"), settingsInner);
    pickBtn->setMinimumWidth(104);
    auto *playTestBtn = new QPushButton(QStringLiteral("Play"), settingsInner);
    playTestBtn->setObjectName(QStringLiteral("PrimaryButton"));
    playTestBtn->setMinimumWidth(94);
    connect(pickBtn, &QPushButton::clicked, this, [this]() {
        const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Select Video File"));
        if (!f.isEmpty())
            m_settingsTestFileEdit->setText(f);
    });
    connect(playTestBtn, &QPushButton::clicked, this, [this]() {
        const QString p = m_settingsTestFileEdit->text().trimmed();
        if (!p.isEmpty())
            startLocalTestPlayback(p);
    });
    testRow->addWidget(m_settingsTestFileEdit, 1);
    testRow->addWidget(m_settingsTestOskBtn);
    testRow->addWidget(pickBtn);
    testRow->addWidget(playTestBtn);

    auto *acctCol = new QVBoxLayout();
    acctCol->setSpacing(8);
    m_settingsAccountLabel = new QLabel(QStringLiteral("Not signed in"), settingsInner);
    m_settingsAccountLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_settingsAccountLabel->setWordWrap(true);
    auto *acctBtns = new QHBoxLayout();
    acctBtns->setSpacing(10);
    auto *clearCacheBtn = new QPushButton(QStringLiteral("Clear Image Cache"), settingsInner);
    auto *logoutBtn = new QPushButton(QStringLiteral("Sign Out / Switch Server"), settingsInner);
    logoutBtn->setObjectName(QStringLiteral("DangerButton"));
    connect(clearCacheBtn, &QPushButton::clicked, this, [this]() {
        m_client->clearImageCache();
        m_client->fetchHomeData();
    });
    connect(logoutBtn, &QPushButton::clicked, this, [this]() {
        stopQuickConnect();
        m_cfg.accessToken.clear();
        m_cfg.userId.clear();
        saveConfig();

        m_views.clear();
        m_visibleViews.clear();
        m_playlistsView = LibraryView{};
        m_activeLibrary = LibraryView{};
        m_browsePath.clear();
        m_activeLibSearchTerm.clear();
        m_libViewButtons.clear();
        if (auto *libLay = m_libBarWidget->layout()) {
            while (libLay->count() > 0) {
                auto *it = libLay->takeAt(0);
                if (it->widget())
                    it->widget()->deleteLater();
                delete it;
            }
        }
        if (m_musicSubBar)
            m_musicSubBar->hide();
        if (m_libSearchEdit)
            m_libSearchEdit->clear();
        if (m_libSearchToggleBtn)
            m_libSearchToggleBtn->setChecked(false);
        if (m_libSearchBar)
            m_libSearchBar->hide();

        m_resumeItems.clear();
        m_nextUpItems.clear();
        m_latestItems.clear();
        m_libItems.clear();
        m_episodeQueue.clear();
        m_thumbTargets.clear();

        m_homeList->clear();
        m_libList->clear();
        m_chaptersList->clear();
        m_queueList->clear();

        m_hasSelectedItem = false;
        m_selectedItem = MediaItem{};
        m_selectedSummaryLabel->setText(QStringLiteral("Select an item to preview on top screen"));
        m_openItemBtn->hide();
        m_playItemBtn->setText(QStringLiteral("▶ Play"));
        m_playItemBtn->setEnabled(false);
        m_libBreadcrumbLabel->setText(QStringLiteral("Select a library"));
        m_libBackBtn->setEnabled(false);
        setHeadersCollapsed(false);

        m_userPillLabel->setText(QStringLiteral("Ready"));
        m_settingsAccountLabel->setText(QStringLiteral("Not signed in"));

        switchBrowseTab(0);
        m_rootStack->setCurrentIndex(0);
        if (m_loginStepStack)
            m_loginStepStack->setCurrentIndex(0);
        m_serverStatusLabel->setText(QStringLiteral("Enter host and port (HTTP / HTTPS is detected automatically)."));
        m_stage->showWelcome(QStringLiteral("Signed out — enter your server on the bottom screen"));
        syncOskUiState();
    });
    acctBtns->addWidget(clearCacheBtn);
    acctBtns->addWidget(logoutBtn);
    acctCol->addWidget(m_settingsAccountLabel);
    acctCol->addLayout(acctBtns);

    form->addRow(QStringLiteral("Appearance"), m_settingsThemeCombo);
    form->addRow(QStringLiteral("Library View Mode"), m_settingsViewModeCombo);
    form->addRow(QStringLiteral("On-Screen Keyboard"), m_settingsOskMirrorCombo);
    form->addRow(QStringLiteral("Hardware Decode"), m_settingsHwdecCombo);
    form->addRow(QStringLiteral("Max Streaming Quality"), m_settingsBitrateCombo);
    form->addRow(QStringLiteral("Subtitle Scale"), m_settingsSubScaleCombo);
    form->addRow(QStringLiteral("Default Volume"), volRow);
    form->addRow(QStringLiteral("Display Routing"), m_settingsScreenLabel);
    form->addRow(QStringLiteral("Local Video Test"), testRow);
    form->addRow(QStringLiteral("Account && Cache"), acctCol);

    settingsScroll->setWidget(settingsInner);
    m_browseStack->addWidget(settingsScroll);

    // Shared Bottom Action Bar (compact height so browse lists get maximum rows)
    auto *actionFrame = new QFrame(page);
    actionFrame->setObjectName(QStringLiteral("ActionBar"));
    m_actionBar = actionFrame;
    auto *actLay = new QHBoxLayout(m_actionBar);
    actLay->setContentsMargins(10, 5, 10, 5);
    actLay->setSpacing(8);

    m_selectedSummaryLabel = new QLabel(QStringLiteral("Select an item to preview on top screen"), m_actionBar);
    m_selectedSummaryLabel->setObjectName(QStringLiteral("ActionSummary"));
    m_selectedSummaryLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_openItemBtn = new QPushButton(QStringLiteral("Open"), m_actionBar);
    m_openItemBtn->setMinimumSize(98, 40);
    m_openItemBtn->hide();
    connect(m_openItemBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasSelectedItem)
            return;
        if (m_selectedItem.canBrowseChildren())
            openBrowseItem(m_selectedItem);
        else
            playBrowseItem(m_selectedItem, -1, 0.0);
    });

    m_playItemBtn = new QPushButton(QStringLiteral("▶ Play"), m_actionBar);
    m_playItemBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_playItemBtn->setMinimumSize(150, 42);
    m_playItemBtn->setEnabled(false);
    connect(m_playItemBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasSelectedItem) {
            if (m_selectedItem.canBrowseChildren())
                openBrowseItem(m_selectedItem);
            else
                playBrowseItem(m_selectedItem);
        }
    });

    actLay->addWidget(m_selectedSummaryLabel, 1);
    actLay->addWidget(m_openItemBtn);
    actLay->addWidget(m_playItemBtn);
    lay->addWidget(m_actionBar);

    switchBrowseTab(0);
    switchHomeSection(0);
    return page;
}

QWidget *DeckWindow::createPlaybackPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(12, 8, 12, 8);
    lay->setSpacing(8);

    // Header Row
    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(10);

    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    m_playTitleLabel = new QLabel(QStringLiteral("Now Playing"), page);
    m_playTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_playTitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_playStatsLabel = new QLabel(QStringLiteral("Initializing player..."), page);
    m_playStatsLabel->setObjectName(QStringLiteral("PlayStats"));
    m_playStatsLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titleCol->addWidget(m_playTitleLabel);
    titleCol->addWidget(m_playStatsLabel);

    m_playDeviceStatusLabel = new QLabel(page);
    m_playDeviceStatusLabel->setObjectName(QStringLiteral("DeviceStatus"));

    auto *dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    dimBtn->setMinimumSize(124, 48);
    connect(dimBtn, &QPushButton::clicked, this, [this]() {
        if (m_stage && m_stage->mpvWidget())
            m_dimOverlay->updateStatus(m_stage->mpvWidget()->position(), m_stage->mpvWidget()->duration());
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
        m_dimOverlay->setFocus();
    });

    auto *stopBtn = new QPushButton(QStringLiteral("■ Stop"), page);
    stopBtn->setObjectName(QStringLiteral("DangerButton"));
    stopBtn->setMinimumSize(98, 48);
    connect(stopBtn, &QPushButton::clicked, this, &DeckWindow::shutdownPlayback);

    hdrRow->addLayout(titleCol, 1);
    hdrRow->addWidget(m_playDeviceStatusLabel);
    hdrRow->addWidget(dimBtn);
    hdrRow->addWidget(stopBtn);
    lay->addLayout(hdrRow);

    // Seekbar Row
    auto *seekRow = new QHBoxLayout();
    seekRow->setSpacing(10);
    m_elapsedLabel = new QLabel(QStringLiteral("00:00"), page);
    m_elapsedLabel->setFixedWidth(66);
    m_elapsedLabel->setAlignment(Qt::AlignCenter);

    m_seekSlider = new TouchSlider(Qt::Horizontal, page);
    m_seekSlider->setRange(0, 0);
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_elapsedLabel->setText(formatDuration(static_cast<double>(val)));
    });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        if (m_stage && m_stage->mpvWidget())
            m_stage->mpvWidget()->seekAbsolute(static_cast<double>(m_seekSlider->value()));
    });

    m_durationLabel = new QLabel(QStringLiteral("00:00"), page);
    m_durationLabel->setFixedWidth(72);
    m_durationLabel->setAlignment(Qt::AlignCenter);

    seekRow->addWidget(m_elapsedLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durationLabel);
    lay->addLayout(seekRow);

    // Primary Transport Bar
    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(8);

    m_prevEpBtn = new QPushButton(QStringLiteral("⏮ Ep"), page);
    auto *back30Btn = new QPushButton(QStringLiteral("-30s"), page);
    auto *back10Btn = new QPushButton(QStringLiteral("-10s"), page);
    m_playPauseBtn = new QPushButton(QStringLiteral("⏸ Pause"), page);
    m_playPauseBtn->setObjectName(QStringLiteral("TransportPlayButton"));
    m_playPauseBtn->setMinimumWidth(148);
    auto *fwd10Btn = new QPushButton(QStringLiteral("+10s"), page);
    auto *fwd30Btn = new QPushButton(QStringLiteral("+30s"), page);
    m_nextEpBtn = new QPushButton(QStringLiteral("Ep ⏭"), page);

    for (QPushButton *b : {m_prevEpBtn, back30Btn, back10Btn, fwd10Btn, fwd30Btn, m_nextEpBtn}) {
        b->setObjectName(QStringLiteral("TransportButton"));
        b->setMinimumWidth(68);
    }

    connect(m_prevEpBtn, &QPushButton::clicked, this, [this]() { playEpisodeOffset(-1); });
    connect(back30Btn, &QPushButton::clicked, this, [this]() { m_stage->mpvWidget()->seekRelative(-30.0); });
    connect(back10Btn, &QPushButton::clicked, this, [this]() { m_stage->mpvWidget()->seekRelative(-10.0); });
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() { m_stage->mpvWidget()->togglePause(); });
    connect(fwd10Btn, &QPushButton::clicked, this, [this]() { m_stage->mpvWidget()->seekRelative(10.0); });
    connect(fwd30Btn, &QPushButton::clicked, this, [this]() { m_stage->mpvWidget()->seekRelative(30.0); });
    connect(m_nextEpBtn, &QPushButton::clicked, this, [this]() { playEpisodeOffset(1); });

    transRow->addWidget(m_prevEpBtn);
    transRow->addWidget(back30Btn);
    transRow->addWidget(back10Btn);
    transRow->addWidget(m_playPauseBtn, 1);
    transRow->addWidget(fwd10Btn);
    transRow->addWidget(fwd30Btn);
    transRow->addWidget(m_nextEpBtn);
    lay->addLayout(transRow);

    // Nuanced Controls Tabs
    auto *tabs = new QTabWidget(page);
    tabs->tabBar()->setExpanding(true);
    lay->addWidget(tabs, 1);

    // Tab 1: Tracks & Sync (scrollable)
    auto *tracksScroll = new QScrollArea(tabs);
    tracksScroll->setFrameShape(QFrame::NoFrame);
    tracksScroll->setWidgetResizable(true);
    enableTouchScroll(tracksScroll);
    auto *tracksTab = new QWidget(tracksScroll);
    tracksTab->setObjectName(QStringLiteral("ScrollContent"));
    auto *tForm = new QFormLayout(tracksTab);
    tForm->setContentsMargins(10, 6, 10, 6);
    tForm->setSpacing(6);

    m_audioCombo = new QComboBox(tracksTab);
    enableTouchCombo(m_audioCombo);
    connect(m_audioCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncingControls || idx < 0)
            return;
        const int id = m_audioCombo->currentData().toInt();
        if (!m_activeSession.isDirectPlay && m_hasActiveSession && !m_activeSession.isLocalTest &&
            m_activeSession.audioTracks.size() > 1 && id >= 0) {
            const double pos = m_stage->mpvWidget()->position();
            playBrowseItem(m_activeSession.item, m_activeSession.maxBitrateMbps, pos, id);
        } else if (id > 0) {
            m_stage->mpvWidget()->setAudioTrack(id);
        }
    });

    m_subCombo = new QComboBox(tracksTab);
    enableTouchCombo(m_subCombo);
    connect(m_subCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (m_syncingControls || idx < 0)
            return;
        m_stage->mpvWidget()->setSubtitleTrack(m_subCombo->currentData().toInt());
    });

    auto *subDelayRow = new QHBoxLayout();
    subDelayRow->setSpacing(6);
    auto *sdM5 = new QPushButton(QStringLiteral("-0.5s"), tracksTab);
    auto *sdM1 = new QPushButton(QStringLiteral("-0.1s"), tracksTab);
    auto *sd0 = new QPushButton(QStringLiteral("0.0s"), tracksTab);
    auto *sdP1 = new QPushButton(QStringLiteral("+0.1s"), tracksTab);
    auto *sdP5 = new QPushButton(QStringLiteral("+0.5s"), tracksTab);
    m_subDelayLabel = new QLabel(QStringLiteral("0.0s"), tracksTab);
    m_subDelayLabel->setFixedWidth(60);
    m_subDelayLabel->setAlignment(Qt::AlignCenter);
    connect(sdM5, &QPushButton::clicked, this, [this]() {
        m_curSubDelay -= 0.5;
        m_stage->mpvWidget()->setSubDelay(m_curSubDelay);
    });
    connect(sdM1, &QPushButton::clicked, this, [this]() {
        m_curSubDelay -= 0.1;
        m_stage->mpvWidget()->setSubDelay(m_curSubDelay);
    });
    connect(sd0, &QPushButton::clicked, this, [this]() {
        m_curSubDelay = 0.0;
        m_stage->mpvWidget()->setSubDelay(0.0);
    });
    connect(sdP1, &QPushButton::clicked, this, [this]() {
        m_curSubDelay += 0.1;
        m_stage->mpvWidget()->setSubDelay(m_curSubDelay);
    });
    connect(sdP5, &QPushButton::clicked, this, [this]() {
        m_curSubDelay += 0.5;
        m_stage->mpvWidget()->setSubDelay(m_curSubDelay);
    });
    subDelayRow->addWidget(m_subDelayLabel);
    for (QPushButton *b : {sdM5, sdM1, sd0, sdP1, sdP5})
        subDelayRow->addWidget(b);

    auto *audDelayRow = new QHBoxLayout();
    audDelayRow->setSpacing(6);
    auto *adM50 = new QPushButton(QStringLiteral("-50ms"), tracksTab);
    auto *ad0 = new QPushButton(QStringLiteral("0ms"), tracksTab);
    auto *adP50 = new QPushButton(QStringLiteral("+50ms"), tracksTab);
    m_audioDelayLabel = new QLabel(QStringLiteral("0 ms"), tracksTab);
    m_audioDelayLabel->setFixedWidth(64);
    m_audioDelayLabel->setAlignment(Qt::AlignCenter);
    connect(adM50, &QPushButton::clicked, this, [this]() {
        m_curAudioDelay -= 0.05;
        m_stage->mpvWidget()->setAudioDelay(m_curAudioDelay);
    });
    connect(ad0, &QPushButton::clicked, this, [this]() {
        m_curAudioDelay = 0.0;
        m_stage->mpvWidget()->setAudioDelay(0.0);
    });
    connect(adP50, &QPushButton::clicked, this, [this]() {
        m_curAudioDelay += 0.05;
        m_stage->mpvWidget()->setAudioDelay(m_curAudioDelay);
    });
    audDelayRow->addWidget(m_audioDelayLabel);
    audDelayRow->addWidget(adM50);
    audDelayRow->addWidget(ad0);
    audDelayRow->addWidget(adP50);

    auto *subScaleRow = new QHBoxLayout();
    subScaleRow->setSpacing(6);
    auto *ssDown = new QPushButton(QStringLiteral("Smaller"), tracksTab);
    auto *ssReset = new QPushButton(QStringLiteral("1.0x"), tracksTab);
    auto *ssUp = new QPushButton(QStringLiteral("Larger"), tracksTab);
    m_subScaleLabel = new QLabel(QStringLiteral("1.00x"), tracksTab);
    m_subScaleLabel->setFixedWidth(60);
    m_subScaleLabel->setAlignment(Qt::AlignCenter);
    connect(ssDown, &QPushButton::clicked, this, [this]() {
        m_curSubScale = std::clamp(m_curSubScale - 0.15, 0.3, 3.0);
        m_stage->mpvWidget()->setSubScale(m_curSubScale);
    });
    connect(ssReset, &QPushButton::clicked, this, [this]() {
        m_curSubScale = 1.0;
        m_stage->mpvWidget()->setSubScale(1.0);
    });
    connect(ssUp, &QPushButton::clicked, this, [this]() {
        m_curSubScale = std::clamp(m_curSubScale + 0.15, 0.3, 3.0);
        m_stage->mpvWidget()->setSubScale(m_curSubScale);
    });
    subScaleRow->addWidget(m_subScaleLabel);
    subScaleRow->addWidget(ssDown);
    subScaleRow->addWidget(ssReset);
    subScaleRow->addWidget(ssUp);

    tForm->addRow(QStringLiteral("Audio Track"), m_audioCombo);
    tForm->addRow(QStringLiteral("Subtitles"), m_subCombo);
    tForm->addRow(QStringLiteral("Sub Delay"), subDelayRow);
    tForm->addRow(QStringLiteral("Audio Sync"), audDelayRow);
    tForm->addRow(QStringLiteral("Sub Size"), subScaleRow);
    tracksScroll->setWidget(tracksTab);
    tabs->addTab(tracksScroll, QStringLiteral("Tracks && Sync"));

    // Tab 2: Video & Quality (scrollable)
    auto *vidScroll = new QScrollArea(tabs);
    vidScroll->setFrameShape(QFrame::NoFrame);
    vidScroll->setWidgetResizable(true);
    enableTouchScroll(vidScroll);
    auto *vidTab = new QWidget(vidScroll);
    vidTab->setObjectName(QStringLiteral("ScrollContent"));
    auto *vForm = new QFormLayout(vidTab);
    vForm->setContentsMargins(10, 6, 10, 6);
    vForm->setSpacing(6);

    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(10);
    m_volSlider = new TouchSlider(Qt::Horizontal, vidTab);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cfg.defaultVolume);
    m_volValueLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.defaultVolume), vidTab);
    m_volValueLabel->setFixedWidth(50);
    m_volValueLabel->setAlignment(Qt::AlignCenter);
    m_muteBtn = new QPushButton(QStringLiteral("Mute"), vidTab);
    m_muteBtn->setCheckable(true);
    m_muteBtn->setMinimumWidth(92);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int val) {
        if (!m_syncingControls)
            m_stage->mpvWidget()->setVolume(val);
        m_volValueLabel->setText(QStringLiteral("%1%").arg(val));
    });
    connect(m_muteBtn, &QPushButton::clicked, this, [this](bool checked) {
        m_muted = checked;
        if (checked) {
            m_preMuteVol = m_volSlider->value();
            m_stage->mpvWidget()->setVolume(0);
        } else {
            m_stage->mpvWidget()->setVolume(m_preMuteVol > 0 ? m_preMuteVol : 80);
        }
    });
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(m_volValueLabel);
    volRow->addWidget(m_muteBtn);

    auto *speedRow = new QHBoxLayout();
    speedRow->setSpacing(6);
    m_speedBtns.clear();
    for (double spd : {0.75, 1.0, 1.25, 1.5, 2.0}) {
        auto *sb = new QPushButton(QStringLiteral("%1x").arg(spd), vidTab);
        sb->setCheckable(true);
        sb->setChecked(std::abs(spd - 1.0) < 0.01);
        connect(sb, &QPushButton::clicked, this, [this, spd]() {
            for (const auto &pair : std::as_const(m_speedBtns))
                pair.second->setChecked(std::abs(pair.first - spd) < 0.01);
            m_stage->mpvWidget()->setSpeed(spd);
        });
        m_speedBtns.append(qMakePair(spd, sb));
        speedRow->addWidget(sb);
    }

    auto *aspectRow = new QHBoxLayout();
    aspectRow->setSpacing(6);
    m_aspectBtns.clear();
    for (const QPair<QString, QString> &ap : QList<QPair<QString, QString>>{
             {QStringLiteral("Fit"), QStringLiteral("fit")},
             {QStringLiteral("Fill Crop"), QStringLiteral("fill")},
             {QStringLiteral("16:9"), QStringLiteral("16:9")},
             {QStringLiteral("4:3"), QStringLiteral("4:3")}}) {
        auto *ab = new QPushButton(ap.first, vidTab);
        ab->setCheckable(true);
        ab->setChecked(ap.second == QLatin1String("fit"));
        connect(ab, &QPushButton::clicked, this, [this, mode = ap.second]() {
            for (const auto &pair : std::as_const(m_aspectBtns))
                pair.second->setChecked(pair.first == mode);
            m_stage->mpvWidget()->setAspectMode(mode);
        });
        m_aspectBtns.append(qMakePair(ap.second, ab));
        aspectRow->addWidget(ab);
    }

    m_liveHwdecCombo = new QComboBox(vidTab);
    m_liveHwdecCombo->addItem(QStringLiteral("Auto Safe"), QStringLiteral("auto-safe"));
    m_liveHwdecCombo->addItem(QStringLiteral("Venus V4L2-M2M Copy"), QStringLiteral("v4l2m2m-copy"));
    m_liveHwdecCombo->addItem(QStringLiteral("Software CPU"), QStringLiteral("no"));
    enableTouchCombo(m_liveHwdecCombo);
    connect(m_liveHwdecCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls)
            return;
        m_cfg.hwdecMode = m_liveHwdecCombo->currentData().toString();
        if (m_settingsHwdecCombo) {
            const QSignalBlocker b(m_settingsHwdecCombo);
            if (const int idx = m_settingsHwdecCombo->findData(m_cfg.hwdecMode); idx >= 0)
                m_settingsHwdecCombo->setCurrentIndex(idx);
        }
        saveConfig();
        m_stage->mpvWidget()->setHwdec(m_cfg.hwdecMode);
    });

    m_liveQualityCombo = new QComboBox(vidTab);
    m_liveQualityCombo->addItem(QStringLiteral("Direct Play (Original)"), 0);
    m_liveQualityCombo->addItem(QStringLiteral("20 Mbps"), 20);
    m_liveQualityCombo->addItem(QStringLiteral("10 Mbps"), 10);
    m_liveQualityCombo->addItem(QStringLiteral("8 Mbps"), 8);
    m_liveQualityCombo->addItem(QStringLiteral("4 Mbps"), 4);
    m_liveQualityCombo->addItem(QStringLiteral("2 Mbps"), 2);
    enableTouchCombo(m_liveQualityCombo);
    connect(m_liveQualityCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls || !m_hasActiveSession || m_activeSession.isLocalTest)
            return;
        const int newMbps = m_liveQualityCombo->currentData().toInt();
        const double pos = m_stage->mpvWidget()->position();
        playBrowseItem(m_activeSession.item, newMbps, pos, m_activeSession.audioStreamIndex);
    });

    auto *themeRow = new QHBoxLayout();
    themeRow->setSpacing(8);
    m_playAmoledBtn = new QPushButton(QStringLiteral("AMOLED Black"), vidTab);
    m_playMidnightBtn = new QPushButton(QStringLiteral("Midnight Slate"), vidTab);
    m_playAmoledBtn->setCheckable(true);
    m_playMidnightBtn->setCheckable(true);
    connect(m_playAmoledBtn, &QPushButton::clicked, this, [this]() {
        setThemeMode(ThemeMode::Amoled, true);
    });
    connect(m_playMidnightBtn, &QPushButton::clicked, this, [this]() {
        setThemeMode(ThemeMode::Midnight, true);
    });
    themeRow->addWidget(m_playAmoledBtn, 1);
    themeRow->addWidget(m_playMidnightBtn, 1);

    vForm->addRow(QStringLiteral("Volume"), volRow);
    vForm->addRow(QStringLiteral("Speed"), speedRow);
    vForm->addRow(QStringLiteral("Aspect"), aspectRow);
    vForm->addRow(QStringLiteral("HW Decode"), m_liveHwdecCombo);
    vForm->addRow(QStringLiteral("Stream Bitrate"), m_liveQualityCombo);
    vForm->addRow(QStringLiteral("Theme"), themeRow);
    vidScroll->setWidget(vidTab);
    tabs->addTab(vidScroll, QStringLiteral("Video && Quality"));

    // Tab 3: Chapters & Episode Queue
    auto *chapTab = new QWidget(tabs);
    chapTab->setObjectName(QStringLiteral("ScrollContent"));
    auto *chapLay = new QHBoxLayout(chapTab);
    chapLay->setContentsMargins(10, 8, 10, 8);
    chapLay->setSpacing(10);

    auto *chCol = new QVBoxLayout();
    auto *chLbl = new QLabel(QStringLiteral("Chapters"), chapTab);
    chLbl->setObjectName(QStringLiteral("SectionHeading"));
    m_chaptersList = new QListWidget(chapTab);
    enableTouchScroll(m_chaptersList);
    auto seekChapterOnce = [this](QListWidgetItem *it) {
        if (!it)
            return;
        static qint64 lastMs = 0;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastMs < 150)
            return;
        lastMs = now;
        m_stage->mpvWidget()->seekAbsolute(it->data(Qt::UserRole).toDouble());
    };
    connect(m_chaptersList, &QListWidget::itemActivated, this, seekChapterOnce);
    connect(m_chaptersList, &QListWidget::itemClicked, this, seekChapterOnce);
    chCol->addWidget(chLbl);
    chCol->addWidget(m_chaptersList, 1);

    auto *qCol = new QVBoxLayout();
    auto *qLbl = new QLabel(QStringLiteral("Season Queue"), chapTab);
    qLbl->setObjectName(QStringLiteral("SectionHeading"));
    m_queueList = new QListWidget(chapTab);
    enableTouchScroll(m_queueList);
    auto openQueueRow = [this](QListWidgetItem *it) {
        const int r = it ? m_queueList->row(it) : m_queueList->currentRow();
        if (r < 0 || r >= m_episodeQueue.size())
            return;
        static qint64 lastMs = 0;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - lastMs < 150)
            return;
        lastMs = now;
        playBrowseItem(m_episodeQueue[r]);
    };
    connect(m_queueList, &QListWidget::itemClicked, this, openQueueRow);
    connect(m_queueList, &QListWidget::itemActivated, this, openQueueRow);
    qCol->addWidget(qLbl);
    qCol->addWidget(m_queueList, 1);

    chapLay->addLayout(chCol, 1);
    chapLay->addLayout(qCol, 1);
    tabs->addTab(chapTab, QStringLiteral("Chapters && Queue"));

    return page;
}

void DeckWindow::applyTheme() {
    const ThemeMode mode = parseThemeMode(m_cfg.themeMode);
    setStyleSheet(deckStyleSheet(mode));
    if (m_stage)
        m_stage->applyTheme(mode);
}

void DeckWindow::setThemeMode(ThemeMode mode, bool persist) {
    m_cfg.themeMode = themeModeKey(mode);
    if (m_loginThemeBtn)
        m_loginThemeBtn->setText(themeModeDisplayName(mode));
    if (m_loginStep1ThemeBtn)
        m_loginStep1ThemeBtn->setText(themeModeDisplayName(mode));
    if (m_settingsThemeCombo) {
        const QSignalBlocker blocker(m_settingsThemeCombo);
        const int idx = m_settingsThemeCombo->findData(m_cfg.themeMode);
        if (idx >= 0)
            m_settingsThemeCombo->setCurrentIndex(idx);
    }
    if (m_playAmoledBtn && m_playMidnightBtn) {
        m_playAmoledBtn->setChecked(mode == ThemeMode::Amoled);
        m_playMidnightBtn->setChecked(mode == ThemeMode::Midnight);
    }
    applyTheme();
    if (persist)
        saveConfig();
}

void DeckWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;

    m_validatedServerUrl = m_cfg.serverUrl;
    m_userPillLabel->setText(m_cfg.userName.isEmpty() ? QStringLiteral("Connected") : m_cfg.userName);
    m_settingsAccountLabel->setText(QStringLiteral("%1 @ %2").arg(m_cfg.userName, m_cfg.serverUrl));
    m_rootStack->setCurrentIndex(1);
    m_stage->showWelcome(QStringLiteral("Loading libraries from %1...").arg(m_cfg.serverUrl));
    m_client->fetchHomeData();
}

void DeckWindow::startLocalTestPlayback(const QString &pathOrUrl) {
    PlaybackSession sess;
    sess.item.id = QStringLiteral("local-test");
    sess.item.name = QFileInfo(pathOrUrl).fileName();
    if (sess.item.name.isEmpty())
        sess.item.name = pathOrUrl;
    sess.item.type = QStringLiteral("Video");
    sess.streamUrl = pathOrUrl;
    sess.isDirectPlay = true;
    sess.isLocalTest = true;

    m_hasActiveSession = true;
    m_activeSession = sess;
    m_episodeQueue.clear();
    m_queueList->clear();
    m_chaptersList->clear();

    m_syncingControls = true;
    m_playTitleLabel->setText(sess.item.name);
    m_lastStatsText = QStringLiteral("Local / Direct Test Stream");
    m_playStatsLabel->setText(m_lastStatsText);
    if (const int idx = m_liveHwdecCombo->findData(m_cfg.hwdecMode); idx >= 0)
        m_liveHwdecCombo->setCurrentIndex(idx);
    m_liveQualityCombo->setEnabled(false);
    m_volSlider->setValue(m_cfg.defaultVolume);
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(std::abs(pair.first - 1.0) < 0.01);
    for (const auto &pair : std::as_const(m_aspectBtns))
        pair.second->setChecked(pair.first == QLatin1String("fit"));
    m_syncingControls = false;

    updateEpisodeQueueButtons();
    m_rootStack->setCurrentIndex(2);
    m_stage->startPlayback(sess, m_cfg.hwdecMode, m_cfg.defaultVolume, m_cfg.subtitleScale);
    m_stage->mpvWidget()->setSpeed(1.0);
    m_stage->mpvWidget()->setAspectMode(QStringLiteral("fit"));
}

void DeckWindow::onScreensChanged(const ScreenAssignment &assignment) {
    if (m_settingsScreenLabel)
        m_settingsScreenLabel->setText(assignment.summary);
}

void DeckWindow::onProbeServer() {
    m_loginErrorLabel->hide();
    m_serverStatusLabel->setText(QStringLiteral("Detecting HTTP / HTTPS and checking Jellyfin..."));
    syncOskUiState();
    m_client->probeServer(m_serverEdit->text());
}

void DeckWindow::onServerProbed(bool ok, const ServerInfo &info, const QString &normalizedUrl, const QString &error) {
    if (!ok) {
        const QString msg = QStringLiteral("Could not reach server: %1").arg(error);
        m_serverStatusLabel->setText(msg);
        m_loginErrorLabel->setText(msg);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_loginErrorLabel->hide();
    m_validatedServerUrl = normalizedUrl;
    m_validatedServerInfo = info;
    m_serverEdit->setText(normalizedUrl);
    m_serverStatusLabel->setText(QStringLiteral("Connected to %1 (Jellyfin %2)")
                                     .arg(info.serverName, info.version));
    if (m_connectedServerPill) {
        m_connectedServerPill->setText(QStringLiteral("%1 · %2").arg(info.serverName, normalizedUrl));
    }
    if (m_loginStepStack)
        m_loginStepStack->setCurrentIndex(1);
    m_stage->showWelcome(QStringLiteral("Connected to %1 — sign in on the bottom screen").arg(info.serverName));
    duoshared::DuoOskWatcher::hideOsk();
    syncOskUiState();
}

void DeckWindow::onStartQuickConnect() {
    if (m_qcPollTimer->isActive()) {
        stopQuickConnect();
        return;
    }
    m_loginErrorLabel->hide();
    const QString url = !m_validatedServerUrl.isEmpty()
                            ? m_validatedServerUrl
                            : JellyfinClient::normalizeUrl(m_serverEdit->text());
    if (url.isEmpty()) {
        m_loginErrorLabel->setText(QStringLiteral("Enter a Jellyfin server URL first."));
        m_loginErrorLabel->show();
        return;
    }
    m_validatedServerUrl = url;
    m_qcStatusLabel->setText(QStringLiteral("Requesting code from server..."));
    m_client->startQuickConnect(url);
}

void DeckWindow::onQuickConnectStarted(bool ok, const QuickConnectState &state, const QString &error) {
    if (!ok) {
        m_qcStatusLabel->setText(QStringLiteral("Quick Connect unavailable"));
        m_loginErrorLabel->setText(error);
        m_loginErrorLabel->show();
        return;
    }
    m_qcSecret = state.secret;
    QString formatted = state.code;
    if (formatted.size() == 6)
        formatted.insert(3, QLatin1Char(' '));
    m_qcCodeLabel->setText(formatted);
    m_qcStatusLabel->setText(QStringLiteral("In Jellyfin web/app -> Quick Connect, enter this code"));
    m_qcBtn->setText(QStringLiteral("Cancel Quick Connect"));
    m_qcPollTimer->start();
    syncOskUiState();
}

void DeckWindow::onQuickConnectPollTick() {
    if (!m_qcSecret.isEmpty() && !m_validatedServerUrl.isEmpty())
        m_client->pollQuickConnect(m_validatedServerUrl, m_qcSecret);
}

void DeckWindow::onQuickConnectPolled(bool ok, const QuickConnectState &state, const QString &error) {
    if (!ok) {
        m_qcStatusLabel->setText(QStringLiteral("Waiting (%1)").arg(error));
        if (error.contains(QLatin1String("401")) || error.contains(QLatin1String("403")) ||
            error.contains(QLatin1String("404"))) {
            stopQuickConnect();
            m_loginErrorLabel->setText(QStringLiteral("Quick Connect expired or unavailable: %1").arg(error));
            m_loginErrorLabel->show();
        }
        return;
    }
    if (state.authenticated && !m_qcAuthenticating) {
        m_qcAuthenticating = true;
        m_qcPollTimer->stop();
        m_qcStatusLabel->setText(QStringLiteral("Approved! Signing in..."));
        m_client->authenticateWithQuickConnect(m_validatedServerUrl, m_qcSecret);
    }
}

void DeckWindow::stopQuickConnect() {
    m_qcPollTimer->stop();
    m_qcSecret.clear();
    m_qcAuthenticating = false;
    m_qcCodeLabel->setText(QStringLiteral("--- ---"));
    m_qcStatusLabel->setText(QStringLiteral("Tap below to generate a 6-digit login code"));
    m_qcBtn->setText(QStringLiteral("Start Quick Connect"));
}

void DeckWindow::onPasswordLogin() {
    m_loginErrorLabel->hide();
    const QString url = !m_validatedServerUrl.isEmpty()
                            ? m_validatedServerUrl
                            : JellyfinClient::normalizeUrl(m_serverEdit->text());
    const QString user = m_userEdit->text().trimmed();
    if (url.isEmpty() || user.isEmpty()) {
        m_loginErrorLabel->setText(QStringLiteral("Server URL and username are required."));
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_validatedServerUrl = url;
    m_client->authenticateByName(url, user, m_passEdit->text());
}

void DeckWindow::onAuthenticated(bool ok,
                                 const QString &userId,
                                 const QString &userName,
                                 const QString &token,
                                 const QString &error) {
    stopQuickConnect();
    if (!ok) {
        m_loginErrorLabel->setText(QStringLiteral("Authentication failed: %1").arg(error));
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_loginErrorLabel->hide();
    m_cfg.serverUrl = m_validatedServerUrl;
    m_cfg.userId = userId;
    m_cfg.userName = userName;
    m_cfg.accessToken = token;
    saveConfig();

    m_passEdit->clear();
    m_userPillLabel->setText(userName);
    m_settingsAccountLabel->setText(QStringLiteral("%1 @ %2").arg(userName, m_cfg.serverUrl));
    m_rootStack->setCurrentIndex(1);
    duoshared::DuoOskWatcher::hideOsk();
    m_stage->showWelcome(QStringLiteral("Loading libraries..."));
    syncOskUiState();
    m_client->fetchHomeData();
}

bool DeckWindow::isMusicView(const LibraryView &v) {
    return v.collectionType.compare(QLatin1String("music"), Qt::CaseInsensitive) == 0 ||
           v.name.contains(QLatin1String("music"), Qt::CaseInsensitive);
}

bool DeckWindow::isPlaylistsView(const LibraryView &v) {
    return v.collectionType.compare(QLatin1String("playlists"), Qt::CaseInsensitive) == 0 ||
           v.name.compare(QLatin1String("Playlists"), Qt::CaseInsensitive) == 0;
}

void DeckWindow::applyViewModeToList(QListWidget *list) {
    if (!list)
        return;
    const QString mode = normalizeViewMode(m_cfg.libraryViewMode);
    list->setProperty("viewDensity", mode);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setResizeMode(QListView::Adjust);
    list->setMovement(QListView::Static);

    if (mode == QLatin1String("cards")) {
        list->setViewMode(QListView::IconMode);
        list->setFlow(QListView::LeftToRight);
        list->setWrapping(true);
        list->setWordWrap(true);
        list->setUniformItemSizes(true);
        list->setSpacing(6);
        list->setIconSize(QSize(kCardThumbW, kCardThumbH));
        list->setGridSize(QSize(176, 232));
        list->setTextElideMode(Qt::ElideRight);
    } else if (mode == QLatin1String("list")) {
        list->setViewMode(QListView::ListMode);
        list->setFlow(QListView::TopToBottom);
        list->setWrapping(false);
        list->setWordWrap(false);
        list->setUniformItemSizes(true);
        list->setSpacing(3);
        list->setIconSize(QSize(kListThumbW, kListThumbH));
        list->setGridSize(QSize());
        list->setTextElideMode(Qt::ElideRight);
    } else {
        list->setViewMode(QListView::ListMode);
        list->setFlow(QListView::TopToBottom);
        list->setWrapping(false);
        list->setWordWrap(false);
        list->setUniformItemSizes(true);
        list->setSpacing(2);
        list->setIconSize(QSize(kCompactThumbW, kCompactThumbH));
        list->setGridSize(QSize());
        list->setTextElideMode(Qt::ElideRight);
    }

    list->style()->unpolish(list);
    list->style()->polish(list);
    list->updateGeometry();
}

void DeckWindow::setLibraryViewMode(const QString &modeKey, bool persist) {
    const QString norm = normalizeViewMode(modeKey);
    m_cfg.libraryViewMode = norm;
    const QString btnTxt = viewModeButtonText(norm);
    for (QPushButton *b : {m_homeViewModeBtn, m_libViewModeBtn, m_stickyViewBtn}) {
        if (b)
            b->setText(btnTxt);
    }
    if (m_settingsViewModeCombo) {
        const QSignalBlocker blocker(m_settingsViewModeCombo);
        if (const int idx = m_settingsViewModeCombo->findData(norm); idx >= 0)
            m_settingsViewModeCombo->setCurrentIndex(idx);
    }
    applyViewModeToList(m_homeList);
    applyViewModeToList(m_libList);
    const auto &homeVec = (m_homeSection == 0) ? m_resumeItems : (m_homeSection == 1 ? m_nextUpItems : m_latestItems);
    if (!homeVec.isEmpty())
        populateItemList(m_homeList, homeVec);
    if (!m_libItems.isEmpty())
        populateItemList(m_libList, m_libItems);
    if (persist)
        saveConfig();
}

void DeckWindow::cycleLibraryViewMode() {
    const QString cur = normalizeViewMode(m_cfg.libraryViewMode);
    if (cur == QLatin1String("compact"))
        setLibraryViewMode(QStringLiteral("cards"), true);
    else if (cur == QLatin1String("cards"))
        setLibraryViewMode(QStringLiteral("list"), true);
    else
        setLibraryViewMode(QStringLiteral("compact"), true);
}

void DeckWindow::setHeadersCollapsed(bool collapsed) {
    const int bIdx = m_browseStack ? m_browseStack->currentIndex() : 0;
    const bool allowCollapse = (bIdx == 0 || bIdx == 1) &&
                               !(m_oskWatcher && m_oskWatcher->isKeyboardOpen()) &&
                               !(bIdx == 1 && m_libSearchBar && m_libSearchBar->isVisible());
    const bool next = collapsed && allowCollapse;
    if (next == m_headersCollapsed && m_stickyBar && m_stickyBar->isVisible() == next)
        return;
    m_updatingCollapse = true;
    m_headersCollapsed = next;
    if (m_browseNavWidget)
        m_browseNavWidget->setVisible(!next);
    if (m_homeHeaderWidget)
        m_homeHeaderWidget->setVisible(!next);
    if (m_libHeaderWidget)
        m_libHeaderWidget->setVisible(!next);
    if (m_stickyBar)
        m_stickyBar->setVisible(next);
    updateStickyBar();
    m_updatingCollapse = false;
}

void DeckWindow::updateStickyBar() {
    if (!m_stickyBar || !m_browseStack)
        return;
    const int bIdx = m_browseStack->currentIndex();
    if (bIdx == 0) {
        const QString sec = (m_homeSection == 0)
                                ? QStringLiteral("Home · Continue Watching")
                                : (m_homeSection == 1 ? QStringLiteral("Home · Next Up")
                                                      : QStringLiteral("Home · Recently Added"));
        m_stickyTitleLabel->setText(sec);
        m_stickyBackBtn->hide();
        m_stickySearchBtn->hide();
    } else if (bIdx == 1) {
        m_stickyTitleLabel->setText(m_libBreadcrumbLabel ? m_libBreadcrumbLabel->text() : QStringLiteral("Libraries"));
        const bool canBack = m_libBackBtn && m_libBackBtn->isEnabled();
        m_stickyBackBtn->setVisible(canBack);
        m_stickySearchBtn->show();
    }
    if (m_stickyViewBtn)
        m_stickyViewBtn->setText(viewModeButtonText(normalizeViewMode(m_cfg.libraryViewMode)));
}

void DeckWindow::selectLibraryView(const LibraryView &v) {
    m_activeLibrary = v;
    m_activeLibSearchTerm.clear();
    m_musicSubSection = 0;
    if (m_libSearchEdit) {
        m_libSearchEdit->clear();
        m_libSearchEdit->setPlaceholderText(QStringLiteral("Search inside %1...").arg(v.name));
    }
    if (m_libSearchToggleBtn)
        m_libSearchToggleBtn->setChecked(false);
    if (m_libSearchBar)
        m_libSearchBar->hide();
    setHeadersCollapsed(false);

    const bool music = isMusicView(v);
    if (m_musicSubBar)
        m_musicSubBar->setVisible(music);
    if (music) {
        m_musicLibraryBtn->setChecked(true);
        m_musicAlbumsBtn->setChecked(false);
        m_musicPlaylistsBtn->setChecked(false);
    }

    m_browsePath = {{v.name, v.id, QString()}};
    m_libBreadcrumbLabel->setText(v.name);
    m_libBackBtn->setEnabled(false);
    updateStickyBar();
    m_client->fetchItems(QStringLiteral("lib"), v.id);
}

void DeckWindow::switchMusicSubSection(int idx) {
    if (!isMusicView(m_activeLibrary))
        return;
    m_musicSubSection = idx;
    m_musicLibraryBtn->setChecked(idx == 0);
    m_musicAlbumsBtn->setChecked(idx == 1);
    m_musicPlaylistsBtn->setChecked(idx == 2);
    m_activeLibSearchTerm.clear();
    if (m_libSearchEdit)
        m_libSearchEdit->clear();
    setHeadersCollapsed(false);

    if (idx == 0) {
        m_browsePath = {{m_activeLibrary.name, m_activeLibrary.id, QString()}};
        m_libBreadcrumbLabel->setText(m_activeLibrary.name);
        m_libBackBtn->setEnabled(false);
        m_client->fetchItems(QStringLiteral("lib"), m_activeLibrary.id);
    } else if (idx == 1) {
        const QString title = QStringLiteral("%1 > Albums").arg(m_activeLibrary.name);
        m_browsePath = {{title, m_activeLibrary.id, QStringLiteral("MusicAlbum")}};
        m_libBreadcrumbLabel->setText(title);
        m_libBackBtn->setEnabled(false);
        m_client->fetchItems(QStringLiteral("lib"), m_activeLibrary.id, QStringLiteral("MusicAlbum"));
    } else {
        const QString title = QStringLiteral("%1 > Playlists").arg(m_activeLibrary.name);
        if (!m_playlistsView.id.isEmpty()) {
            m_browsePath = {{title, m_playlistsView.id, QString()}};
            m_libBreadcrumbLabel->setText(title);
            m_libBackBtn->setEnabled(false);
            m_client->fetchItems(QStringLiteral("lib"), m_playlistsView.id);
        } else {
            m_browsePath = {{title, QString(), QStringLiteral("Playlist")}};
            m_libBreadcrumbLabel->setText(title);
            m_libBackBtn->setEnabled(false);
            m_client->fetchItems(QStringLiteral("lib"), QString(), QStringLiteral("Playlist"));
        }
    }
    updateStickyBar();
}

void DeckWindow::runLibrarySearch() {
    if (!m_libSearchEdit)
        return;
    const QString term = m_libSearchEdit->text().trimmed();
    if (term.isEmpty()) {
        clearLibrarySearch(true);
        return;
    }
    duoshared::DuoOskWatcher::hideOsk();
    m_activeLibSearchTerm = term;
    const QString scopeId = m_activeLibrary.id.isEmpty()
                                ? (m_browsePath.isEmpty() ? QString() : m_browsePath.first().parentId)
                                : m_activeLibrary.id;
    const QString scopeName = m_activeLibrary.name.isEmpty() ? QStringLiteral("Library") : m_activeLibrary.name;
    const QString types = isMusicView(m_activeLibrary)
                              ? QStringLiteral("MusicArtist,MusicAlbum,Audio,Playlist")
                              : QString();
    m_libBreadcrumbLabel->setText(QStringLiteral("%1 · Search: \"%2\"").arg(scopeName, term));
    m_libBackBtn->setEnabled(true);
    updateStickyBar();
    m_client->fetchItems(QStringLiteral("lib"), scopeId, types, term, 0, 100);
}

void DeckWindow::clearLibrarySearch(bool refetch) {
    const bool hadSearch = !m_activeLibSearchTerm.isEmpty();
    m_activeLibSearchTerm.clear();
    if (m_libSearchEdit)
        m_libSearchEdit->clear();
    duoshared::DuoOskWatcher::hideOsk();
    if (!m_browsePath.isEmpty()) {
        QStringList crumbs;
        for (const auto &lvl : std::as_const(m_browsePath))
            crumbs.append(lvl.title);
        m_libBreadcrumbLabel->setText(crumbs.join(QStringLiteral(" > ")));
        m_libBackBtn->setEnabled(m_browsePath.size() > 1);
        updateStickyBar();
        if (refetch && hadSearch) {
            const auto &top = m_browsePath.last();
            m_client->fetchItems(QStringLiteral("lib"), top.parentId, top.includeTypes);
        }
    }
    syncOskUiState();
}

void DeckWindow::onViewsLoaded(bool ok, const QVector<LibraryView> &views, const QString &error) {
    if (!ok) {
        if (error.contains(QLatin1String("401")) || error.contains(QLatin1String("Unauthorized"), Qt::CaseInsensitive)) {
            m_cfg.accessToken.clear();
            m_cfg.userId.clear();
            saveConfig();
            m_rootStack->setCurrentIndex(0);
            if (m_loginStepStack)
                m_loginStepStack->setCurrentIndex(!m_cfg.serverUrl.isEmpty() ? 1 : 0);
            if (m_connectedServerPill && !m_cfg.serverUrl.isEmpty())
                m_connectedServerPill->setText(m_cfg.serverUrl);
            m_loginErrorLabel->setText(QStringLiteral("Session expired — please sign in again (%1)").arg(error));
            m_loginErrorLabel->show();
            m_stage->showWelcome(QStringLiteral("Session expired — sign in on the bottom screen"));
            return;
        }
        m_selectedSummaryLabel->setText(QStringLiteral("Library load failed: %1").arg(error));
        m_stage->showWelcome(QStringLiteral("Failed to load libraries: %1").arg(error));
        return;
    }
    m_views = views;
    m_visibleViews.clear();
    m_playlistsView = LibraryView{};
    m_libViewButtons.clear();

    // Nest Playlists under Music rather than cluttering the top-level library bar
    for (const auto &v : m_views) {
        if (isPlaylistsView(v)) {
            m_playlistsView = v;
        } else {
            m_visibleViews.append(v);
        }
    }
    if (m_visibleViews.isEmpty())
        m_visibleViews = m_views;

    const QString activeRootId = !m_activeLibrary.id.isEmpty()
                                     ? m_activeLibrary.id
                                     : (m_browsePath.isEmpty() ? QString() : m_browsePath.first().parentId);

    auto *grid = qobject_cast<QGridLayout *>(m_libBarWidget->layout());
    while (grid && grid->count() > 0) {
        auto *item = grid->takeAt(0);
        if (item->widget())
            item->widget()->deleteLater();
        delete item;
    }

    const int cols = (m_visibleViews.size() <= 5) ? std::max(1, static_cast<int>(m_visibleViews.size())) : 4;
    for (int i = 0; i < m_visibleViews.size(); ++i) {
        const auto &v = m_visibleViews[i];
        auto *btn = new QPushButton(v.name, m_libBarWidget);
        btn->setCheckable(true);
        btn->setObjectName(QStringLiteral("CompactPill"));
        const bool isCurrentRoot = !activeRootId.isEmpty() ? (v.id == activeRootId) : (i == 0);
        btn->setChecked(isCurrentRoot);
        connect(btn, &QPushButton::clicked, this, [this, btn, v]() {
            for (QPushButton *other : std::as_const(m_libViewButtons))
                other->setChecked(other == btn);
            selectLibraryView(v);
        });
        m_libViewButtons.append(btn);
        if (grid)
            grid->addWidget(btn, i / cols, i % cols);
    }

    if (!m_visibleViews.isEmpty() && m_browsePath.isEmpty()) {
        selectLibraryView(m_visibleViews.first());
    }
}

void DeckWindow::onResumeLoaded(bool ok, const QVector<MediaItem> &items, const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    m_resumeItems = items;
    if (m_homeSection == 0)
        populateItemList(m_homeList, m_resumeItems);
    if (!items.isEmpty() && !m_hasSelectedItem)
        m_stage->showShowcaseItem(items.first());
}

void DeckWindow::onNextUpLoaded(bool ok, const QVector<MediaItem> &items, const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    m_nextUpItems = items;
    if (m_homeSection == 1)
        populateItemList(m_homeList, m_nextUpItems);
}

void DeckWindow::onLatestLoaded(bool ok, const QVector<MediaItem> &items, const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    m_latestItems = items;
    if (m_homeSection == 2)
        populateItemList(m_homeList, m_latestItems);
    if (!items.isEmpty() && m_resumeItems.isEmpty() && !m_hasSelectedItem)
        m_stage->showShowcaseItem(items.first());
}

void DeckWindow::onItemsLoaded(const QString &contextKey,
                               bool ok,
                               const QVector<MediaItem> &items,
                               int totalCount,
                               const QString &error) {
    Q_UNUSED(totalCount);
    Q_UNUSED(error);
    if (!ok)
        return;

    if (contextKey == QLatin1String("lib")) {
        m_libItems = items;
        populateItemList(m_libList, m_libItems);
        syncOskUiState();
    } else if (contextKey == QLatin1String("queue")) {
        m_episodeQueue = items;
        m_queueList->clear();
        for (int i = 0; i < m_episodeQueue.size(); ++i) {
            const auto &ep = m_episodeQueue[i];
            auto *it = new QListWidgetItem(
                QStringLiteral("E%1 · %2 (%3)")
                    .arg(ep.episodeNumber, 2, 10, QLatin1Char('0'))
                    .arg(ep.name, formatDuration(ep.runtimeSeconds())));
            m_queueList->addItem(it);
            if (ep.id == m_activeSession.item.id)
                m_queueList->setCurrentRow(i);
        }
        updateEpisodeQueueButtons();
    }
}

void DeckWindow::onItemDetailsLoaded(const QString &contextKey,
                                     bool ok,
                                     const MediaItem &item,
                                     const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    if (contextKey == QLatin1String("preview") && item.id == m_selectedItem.id) {
        m_selectedItem = item;
        m_stage->showShowcaseItem(item);
    }
}

void DeckWindow::populateItemList(QListWidget *list, const QVector<MediaItem> &items) {
    for (auto it = m_thumbTargets.begin(); it != m_thumbTargets.end();) {
        auto &vec = it.value();
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [list](const ThumbTarget &t) { return t.list == list; }),
                  vec.end());
        if (vec.isEmpty())
            it = m_thumbTargets.erase(it);
        else
            ++it;
    }

    applyViewModeToList(list);
    list->clear();
    const QString mode = normalizeViewMode(m_cfg.libraryViewMode);
    const QSize thumbSz = thumbSizeForMode(mode);
    const int reqW = requestWidthForMode(mode);
    const QIcon fallback = placeholderThumbIcon(thumbSz);

    for (int row = 0; row < items.size(); ++row) {
        const auto &item = items[row];
        QString label;
        if (mode == QLatin1String("cards")) {
            label = formatCardLabel(item);
        } else if (mode == QLatin1String("compact")) {
            label = formatCompactLabel(item);
        } else {
            const QString line1 = item.displayTitle();
            const QString line2 = formatListSubtitle(item);
            label = line2.isEmpty() ? line1 : (line1 + QLatin1Char('\n') + line2);
        }
        auto *rowItem = new QListWidgetItem(fallback, label);
        if (mode == QLatin1String("cards"))
            rowItem->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
        list->addItem(rowItem);

        const QString posterId = item.posterTargetId();
        if (!posterId.isEmpty()) {
            const QString key = QStringLiteral("%1_Primary_%2").arg(posterId).arg(reqW);
            m_thumbTargets[key].append(ThumbTarget{list, row});
            m_client->requestImage(posterId, QStringLiteral("Primary"), reqW);
        }
    }
}

void DeckWindow::onImageReady(const QString &cacheKey, const QPixmap &pixmap) {
    const auto it = m_thumbTargets.constFind(cacheKey);
    if (it == m_thumbTargets.constEnd() || pixmap.isNull())
        return;
    const QString mode = normalizeViewMode(m_cfg.libraryViewMode);
    const QSize thumbSz = thumbSizeForMode(mode);
    const int radius = (mode == QLatin1String("cards")) ? 8 : 5;
    const QIcon icon(roundedThumbPixmap(pixmap, thumbSz, radius));
    for (const auto &target : it.value()) {
        if (target.list && target.row >= 0 && target.row < target.list->count()) {
            if (auto *rowItem = target.list->item(target.row))
                rowItem->setIcon(icon);
        }
    }
}

void DeckWindow::switchHomeSection(int idx) {
    m_homeSection = idx;
    m_homeResumeBtn->setChecked(idx == 0);
    m_homeNextBtn->setChecked(idx == 1);
    m_homeLatestBtn->setChecked(idx == 2);
    setHeadersCollapsed(false);
    const auto &vec = (idx == 0) ? m_resumeItems : (idx == 1 ? m_nextUpItems : m_latestItems);
    populateItemList(m_homeList, vec);
    updateStickyBar();
}

void DeckWindow::switchBrowseTab(int idx) {
    const int clamped = std::clamp(idx, 0, 2);
    setHeadersCollapsed(false);
    m_browseStack->setCurrentIndex(clamped);
    m_navHomeBtn->setChecked(clamped == 0);
    m_navLibBtn->setChecked(clamped == 1);
    m_navSettingsBtn->setChecked(clamped == 2);
    const bool oskOpen = m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    m_actionBar->setVisible(clamped < 2 && !oskOpen);
    updateStickyBar();
    syncOskUiState();
}

void DeckWindow::updateActionBar(const MediaItem &item) {
    m_selectedItem = item;
    m_hasSelectedItem = true;
    m_selectedSummaryLabel->setText(item.displayTitle());
    m_stage->showShowcaseItem(item);

    if (item.overview.isEmpty() && !item.id.isEmpty())
        m_client->fetchItemDetails(QStringLiteral("preview"), item.id);

    if (item.canBrowseChildren()) {
        m_openItemBtn->hide();
        m_playItemBtn->setText(QStringLiteral("Open %1").arg(item.type));
        m_playItemBtn->setEnabled(true);
    } else if (item.playbackPositionTicks > 0) {
        m_openItemBtn->setText(QStringLiteral("↺ Restart"));
        m_openItemBtn->show();
        m_playItemBtn->setText(QStringLiteral("▶ Resume %1").arg(formatDuration(item.resumeSeconds())));
        m_playItemBtn->setEnabled(true);
    } else {
        m_openItemBtn->hide();
        m_playItemBtn->setText(QStringLiteral("▶ Play"));
        m_playItemBtn->setEnabled(true);
    }
}

void DeckWindow::openBrowseItem(const MediaItem &item) {
    if (!item.canBrowseChildren())
        return;

    switchBrowseTab(1);
    m_activeLibSearchTerm.clear();
    if (m_libSearchEdit)
        m_libSearchEdit->clear();
    if (m_libSearchToggleBtn)
        m_libSearchToggleBtn->setChecked(false);
    if (m_libSearchBar)
        m_libSearchBar->hide();
    m_browsePath.append(BrowseLevel{item.name, item.id, QString()});
    QStringList crumbs;
    for (const auto &lvl : std::as_const(m_browsePath))
        crumbs.append(lvl.title);
    m_libBreadcrumbLabel->setText(crumbs.join(QStringLiteral(" > ")));
    m_libBackBtn->setEnabled(m_browsePath.size() > 1);
    updateStickyBar();
    m_client->fetchItems(QStringLiteral("lib"), item.id);
}

void DeckWindow::playBrowseItem(const MediaItem &item, int overrideBitrateMbps, double overridePosSec, int audioStreamIndex) {
    const int bitrate = (overrideBitrateMbps >= 0) ? overrideBitrateMbps : m_cfg.maxBitrateMbps;
    m_playTitleLabel->setText(item.displayTitle());
    m_lastStatsText = QStringLiteral("Requesting stream from Jellyfin...");
    m_playStatsLabel->setText(m_lastStatsText);
    m_client->requestPlayback(item, bitrate, overridePosSec, audioStreamIndex);
}

void DeckWindow::onPlaybackReady(bool ok, const PlaybackSession &session, const QString &error) {
    if (!ok) {
        const QString msg = QStringLiteral("Playback error: %1").arg(error);
        m_progressReportTimer->stop();
        if (m_hasActiveSession && m_stage && m_stage->mpvWidget())
            m_stage->mpvWidget()->stop();
        m_hasActiveSession = false;
        if (m_rootStack->currentIndex() == 2)
            m_playStatsLabel->setText(msg);
        else
            m_selectedSummaryLabel->setText(msg);
        m_stage->showWelcome(msg);
        return;
    }

    if (m_hasActiveSession && !m_activeSession.isLocalTest && m_stage && m_stage->mpvWidget()) {
        m_client->reportPlaybackStopped(m_activeSession, m_stage->mpvWidget()->position());
    }

    m_hasActiveSession = true;
    m_activeSession = session;
    m_curSubDelay = 0.0;
    m_curAudioDelay = 0.0;
    onMpvChaptersChanged(session.chapters);

    m_syncingControls = true;
    m_playTitleLabel->setText(session.item.displayTitle());
    m_lastStatsText = session.isDirectPlay
                          ? QStringLiteral("Direct Play · Connecting...")
                          : (session.maxBitrateMbps > 0
                                 ? QStringLiteral("Transcode (%1 Mbps) · Connecting...").arg(session.maxBitrateMbps)
                                 : QStringLiteral("Transcode (Auto) · Connecting..."));
    m_playStatsLabel->setText(m_lastStatsText);
    if (const int idx = m_liveHwdecCombo->findData(m_cfg.hwdecMode); idx >= 0)
        m_liveHwdecCombo->setCurrentIndex(idx);
    if (const int idx = m_liveQualityCombo->findData(session.maxBitrateMbps); idx >= 0)
        m_liveQualityCombo->setCurrentIndex(idx);
    m_liveQualityCombo->setEnabled(true);
    m_volSlider->setValue(m_cfg.defaultVolume);
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(std::abs(pair.first - 1.0) < 0.01);
    for (const auto &pair : std::as_const(m_aspectBtns))
        pair.second->setChecked(pair.first == QLatin1String("fit"));
    m_syncingControls = false;

    if (session.item.type == QLatin1String("Episode") && !session.item.seasonId.isEmpty()) {
        m_client->fetchItems(QStringLiteral("queue"), session.item.seasonId, QStringLiteral("Episode"));
    } else {
        m_episodeQueue.clear();
        m_queueList->clear();
        updateEpisodeQueueButtons();
    }

    m_rootStack->setCurrentIndex(2);
    m_stage->startPlayback(session, m_cfg.hwdecMode, m_cfg.defaultVolume, m_cfg.subtitleScale);
    m_stage->mpvWidget()->setSpeed(1.0);
    m_stage->mpvWidget()->setAspectMode(QStringLiteral("fit"));
    m_client->reportPlaybackStart(session);
    m_progressReportTimer->start();
}

void DeckWindow::shutdownPlayback() {
    m_progressReportTimer->stop();
    m_dimOverlay->hide();
    if (m_hasActiveSession && m_stage && m_stage->mpvWidget()) {
        if (!m_activeSession.isLocalTest)
            m_client->reportPlaybackStopped(m_activeSession, m_stage->mpvWidget()->position());
        m_stage->stopPlayback();
    }
    const bool wasLocalTest = m_activeSession.isLocalTest;
    m_hasActiveSession = false;
    m_rootStack->setCurrentIndex(1);
    if (!m_cfg.hasSession())
        m_rootStack->setCurrentIndex(0);
    else if (!wasLocalTest && m_client)
        m_client->fetchHomeData();
}

void DeckWindow::playEpisodeOffset(int delta) {
    if (m_episodeQueue.isEmpty() || !m_hasActiveSession)
        return;
    for (int i = 0; i < m_episodeQueue.size(); ++i) {
        if (m_episodeQueue[i].id == m_activeSession.item.id) {
            const int target = i + delta;
            if (target >= 0 && target < m_episodeQueue.size())
                playBrowseItem(m_episodeQueue[target], -1, 0.0);
            break;
        }
    }
}

void DeckWindow::updateEpisodeQueueButtons() {
    int curIdx = -1;
    for (int i = 0; i < m_episodeQueue.size(); ++i) {
        if (m_episodeQueue[i].id == m_activeSession.item.id) {
            curIdx = i;
            break;
        }
    }
    m_prevEpBtn->setEnabled(curIdx > 0);
    m_nextEpBtn->setEnabled(curIdx >= 0 && curIdx + 1 < m_episodeQueue.size());
}

void DeckWindow::onMpvPositionChanged(double seconds) {
    m_elapsedLabel->setText(formatDuration(seconds));
    if (!m_seekSlider->isSliderDown()) {
        m_seekSlider->setValue(static_cast<int>(seconds));
    }
    if (m_dimOverlay->isVisible() && m_stage && m_stage->mpvWidget()) {
        m_dimOverlay->updateStatus(seconds, m_stage->mpvWidget()->duration());
    }
}

void DeckWindow::onMpvDurationChanged(double seconds) {
    m_seekSlider->setRange(0, std::max(0, static_cast<int>(seconds)));
    m_durationLabel->setText(formatDuration(seconds));
}

void DeckWindow::onMpvPauseChanged(bool paused) {
    m_playPauseBtn->setText(paused ? QStringLiteral("▶ Play") : QStringLiteral("⏸ Pause"));
    if (m_hasActiveSession && !m_activeSession.isLocalTest && m_stage && m_stage->mpvWidget())
        m_client->reportPlaybackProgress(m_activeSession, m_stage->mpvWidget()->position(), paused);
}

void DeckWindow::onMpvBufferingChanged(bool buffering, int percent) {
    if (!m_hasActiveSession)
        return;
    if (buffering) {
        m_playStatsLabel->setText(QStringLiteral("Buffering %1%...").arg(percent));
    } else if (!m_lastStatsText.isEmpty()) {
        m_playStatsLabel->setText(m_lastStatsText);
    }
}

void DeckWindow::onMpvVolumeChanged(int volume) {
    m_syncingControls = true;
    m_volSlider->setValue(volume);
    m_volValueLabel->setText(QStringLiteral("%1%").arg(volume));
    m_muteBtn->setChecked(volume == 0);
    m_syncingControls = false;
}

void DeckWindow::onMpvSpeedChanged(double speed) {
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(std::abs(pair.first - speed) < 0.05);
}

void DeckWindow::onMpvTracksChanged(const QVector<StreamTrack> &audio,
                                    const QVector<StreamTrack> &subs,
                                    int activeAid,
                                    int activeSid) {
    m_syncingControls = true;
    m_audioCombo->clear();
    if (!m_activeSession.isDirectPlay && m_activeSession.audioTracks.size() > 1) {
        int chosen = m_activeSession.audioStreamIndex;
        for (const auto &a : std::as_const(m_activeSession.audioTracks)) {
            QString lbl = a.title.isEmpty()
                              ? (a.language.isEmpty() ? QStringLiteral("Audio %1").arg(a.index) : a.language.toUpper())
                              : a.title;
            m_audioCombo->addItem(lbl, a.index);
            if (chosen < 0 && a.isDefault)
                chosen = a.index;
        }
        if (const int idx = m_audioCombo->findData(chosen); idx >= 0)
            m_audioCombo->setCurrentIndex(idx);
    } else {
        for (const auto &a : audio)
            m_audioCombo->addItem(a.title, a.id);
        if (const int idx = m_audioCombo->findData(activeAid); idx >= 0)
            m_audioCombo->setCurrentIndex(idx);
    }

    m_subCombo->clear();
    m_subCombo->addItem(QStringLiteral("Off"), 0);
    for (const auto &s : subs)
        m_subCombo->addItem(s.title, s.id);
    if (const int idx = m_subCombo->findData(activeSid); idx >= 0)
        m_subCombo->setCurrentIndex(idx);
    else
        m_subCombo->setCurrentIndex(0);
    m_syncingControls = false;
}

void DeckWindow::onMpvChaptersChanged(const QVector<ChapterInfo> &chapters) {
    if (chapters.isEmpty() && m_hasActiveSession && !m_activeSession.chapters.isEmpty())
        return;
    m_chaptersList->clear();
    for (const auto &ch : chapters) {
        auto *it = new QListWidgetItem(
            QStringLiteral("%1  —  %2").arg(formatDuration(ch.startSeconds), ch.name));
        it->setData(Qt::UserRole, ch.startSeconds);
        m_chaptersList->addItem(it);
    }
}

QString DeckWindow::buildStatsText(const QString &codec, const QString &hwdec, int w, int h) const {
    QStringList parts;
    parts.append(m_activeSession.isLocalTest
                     ? QStringLiteral("Local")
                     : (m_activeSession.isDirectPlay ? QStringLiteral("Direct Play")
                                                     : QStringLiteral("Transcode")));
    if (w > 0 && h > 0)
        parts.append(QStringLiteral("%1×%2").arg(w).arg(h));
    if (!codec.isEmpty()) {
        const QString shortCodec = codec.section(QLatin1Char('/'), 0, 0).trimmed();
        parts.append(shortCodec.toUpper());
    }
    parts.append(hwdec.isEmpty() ? QStringLiteral("swdec") : QStringLiteral("hw:%1").arg(hwdec));
    return parts.join(QStringLiteral(" · "));
}

void DeckWindow::onMpvMediaStatsChanged(const QString &codec, const QString &hwdec, int w, int h) {
    m_lastStatsText = buildStatsText(codec, hwdec, w, h);
    m_playStatsLabel->setText(m_lastStatsText);
}

void DeckWindow::onMpvDelaysChanged(double subDelay, double audioDelay, double subScale) {
    m_curSubDelay = subDelay;
    m_curAudioDelay = audioDelay;
    m_curSubScale = subScale;
    m_subDelayLabel->setText(QStringLiteral("%1s").arg(subDelay, 0, 'f', 1));
    m_audioDelayLabel->setText(QStringLiteral("%1 ms").arg(static_cast<int>(std::lround(audioDelay * 1000.0))));
    m_subScaleLabel->setText(QStringLiteral("%1x").arg(subScale, 0, 'f', 2));
}

void DeckWindow::onMpvPlaybackEnded() {
    if (m_hasActiveSession && m_nextEpBtn->isEnabled()) {
        playEpisodeOffset(1);
    } else {
        shutdownPlayback();
    }
}

void DeckWindow::onMpvPlaybackError(const QString &message) {
    m_playStatsLabel->setText(message);
}

void DeckWindow::updateDeviceTelemetry() {
    QString cap;
    QFile f(QStringLiteral("/sys/class/power_supply/battery/capacity"));
    if (f.open(QIODevice::ReadOnly))
        cap = QString::fromUtf8(f.readAll()).trimmed();
    const QString clock = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    if (!cap.isEmpty())
        m_playDeviceStatusLabel->setText(QStringLiteral("%1% · %2").arg(cap, clock));
    else
        m_playDeviceStatusLabel->setText(clock);

    if (m_dimOverlay->isVisible() && m_stage && m_stage->mpvWidget())
        m_dimOverlay->updateStatus(m_stage->mpvWidget()->position(), m_stage->mpvWidget()->duration());
}

void DeckWindow::saveConfig() {
    m_client->setConfig(m_cfg);
    ConfigStore::save(m_cfg);
}

void DeckWindow::syncOskUiState() {
    if (!m_oskWatcher)
        return;

    const bool open = m_oskWatcher->isKeyboardOpen();

    // Compact bottom-screen widgets whenever duo-kbd opens so active inputs sit cleanly above keyboard
    if (m_loginStep0Header)
        m_loginStep0Header->setVisible(!open);
    if (m_step0TopSpacer)
        m_step0TopSpacer->setVisible(!open);
    if (m_step0BottomSpacer)
        m_step0BottomSpacer->setVisible(true);
    if (m_step0TitleLabel)
        m_step0TitleLabel->setVisible(!open);
    if (m_loginStep1Header)
        m_loginStep1Header->setVisible(!open);
    if (m_qcCard)
        m_qcCard->setVisible(!open);
    if (m_pwSpacer)
        m_pwSpacer->setVisible(!open);
    if (m_step1BottomSpacer)
        m_step1BottomSpacer->setVisible(open);
    if (m_loginStepStack && m_loginStepStack->count() > 1) {
        if (auto *s1 = qobject_cast<QVBoxLayout *>(m_loginStepStack->widget(1)->layout()))
            s1->setStretch(1, open ? 0 : 1);
    }
    const int bIdxCur = m_browseStack ? m_browseStack->currentIndex() : 0;
    const bool libSearchActive = (bIdxCur == 1 && m_libSearchBar && m_libSearchBar->isVisible());
    const bool browseWantsOsk = (m_rootStack->currentIndex() == 1) &&
                                (libSearchActive ||
                                 (bIdxCur == 2 && m_settingsTestFileEdit && m_settingsTestFileEdit->hasFocus()));
    const bool compactBrowse = open && browseWantsOsk;
    if (m_browseNavWidget)
        m_browseNavWidget->setVisible(!compactBrowse && !m_headersCollapsed);
    if (m_libBarWidget && bIdxCur == 1)
        m_libBarWidget->setVisible(!compactBrowse);
    if (m_musicSubBar && bIdxCur == 1)
        m_musicSubBar->setVisible(!compactBrowse && isMusicView(m_activeLibrary));
    if (m_actionBar && m_browseStack)
        m_actionBar->setVisible(!compactBrowse && m_browseStack->currentIndex() < 2);

    const QString kbdBtnText = open ? QStringLiteral("Hide ⌨") : QStringLiteral("⌨");
    for (QPushButton *b : {m_step0OskBtn, m_step1OskBtn, m_libSearchOskBtn, m_settingsTestOskBtn}) {
        if (b) {
            b->setText(kbdBtnText);
            if (open)
                b->setMinimumWidth(92);
            else
                b->setMinimumWidth(50);
        }
    }

    if (!m_stage)
        return;

    if (!open || !m_cfg.mirrorTopOnKeyboard || m_rootStack->currentIndex() == 2 ||
        (m_rootStack->currentIndex() == 1 && !browseWantsOsk)) {
        m_stage->hideKeyboardMirror();
        return;
    }

    QString contextTitle = QStringLiteral("DuoFin");
    QString fieldLabel = QStringLiteral("Input");
    QString valueText;
    bool isPassword = false;
    QString statusText;
    QString errorText;
    QStringList contextLines;

    if (m_rootStack->currentIndex() == 0) {
        const int step = m_loginStepStack ? m_loginStepStack->currentIndex() : 0;
        errorText = (m_loginErrorLabel && m_loginErrorLabel->isVisible()) ? m_loginErrorLabel->text() : QString();
        if (step == 0) {
            contextTitle = QStringLiteral("DuoFin · Step 1 of 2 · Server Setup");
            fieldLabel = QStringLiteral("Jellyfin Server Address (HTTP / HTTPS auto-detected)");
            valueText = m_serverEdit ? m_serverEdit->text() : QString();
            statusText = m_serverStatusLabel ? m_serverStatusLabel->text() : QString();
            contextLines << QStringLiteral("Examples: 192.168.1.50:8096   |   jellyfin.example.com:8920")
                         << QStringLiteral("Press Connect → on the bottom screen to probe HTTP & HTTPS automatically.");
        } else {
            const QString srvName = m_validatedServerInfo.serverName.isEmpty()
                                        ? QStringLiteral("Jellyfin")
                                        : m_validatedServerInfo.serverName;
            contextTitle = QStringLiteral("DuoFin · Step 2 of 2 · Sign In to %1").arg(srvName);
            const bool editingPass = (m_activeInput == m_passEdit) ||
                                     (m_passEdit && m_passEdit->hasFocus()) ||
                                     (m_activeInput == nullptr && m_userEdit && !m_userEdit->text().isEmpty() && m_passEdit && m_passEdit->text().isEmpty());
            if (editingPass && m_passEdit) {
                fieldLabel = QStringLiteral("Password");
                valueText = m_passEdit->text();
                isPassword = true;
            } else if (m_userEdit) {
                fieldLabel = QStringLiteral("Username");
                valueText = m_userEdit->text();
            }
            statusText = QStringLiteral("Connected to %1").arg(m_validatedServerUrl);
            contextLines << QStringLiteral("Username: %1").arg(
                                (!m_userEdit || m_userEdit->text().isEmpty()) ? QStringLiteral("(not entered)") : m_userEdit->text())
                         << QStringLiteral("Password: %1").arg(
                                (!m_passEdit || m_passEdit->text().isEmpty()) ? QStringLiteral("(blank)") : QStringLiteral("%1 chars entered").arg(m_passEdit->text().size()));
            if (m_qcPollTimer && m_qcPollTimer->isActive() && m_qcCodeLabel)
                contextLines << QStringLiteral("Quick Connect Code: %1").arg(m_qcCodeLabel->text());
        }
    } else if (m_rootStack->currentIndex() == 1) {
        const int bIdx = m_browseStack ? m_browseStack->currentIndex() : 0;
        if (bIdx == 2) {
            contextTitle = QStringLiteral("DuoFin · Local Stream URL");
            fieldLabel = QStringLiteral("Video File Path or URL");
            valueText = m_settingsTestFileEdit ? m_settingsTestFileEdit->text() : QString();
            statusText = QStringLiteral("Tap Play in Settings to test stream on DSI-1.");
        } else {
            const QString scopeName = m_activeLibrary.name.isEmpty() ? QStringLiteral("Library") : m_activeLibrary.name;
            contextTitle = QStringLiteral("DuoFin · Search in %1").arg(scopeName);
            fieldLabel = QStringLiteral("Search inside %1").arg(scopeName);
            valueText = m_libSearchEdit ? m_libSearchEdit->text() : QString();
            statusText = QStringLiteral("%1 matching result(s)").arg(m_libItems.size());
            const int showN = std::min<int>(5, m_libItems.size());
            for (int i = 0; i < showN; ++i)
                contextLines << QStringLiteral("• %1").arg(m_libItems[i].displayTitle());
        }
    }

    m_stage->showKeyboardMirror(contextTitle, fieldLabel, valueText, isPassword, statusText, errorText, contextLines);
}

void DeckWindow::resizeEvent(QResizeEvent *event) {
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->setGeometry(rect());
    QWidget::resizeEvent(event);
}

bool DeckWindow::handlePlaybackKey(QKeyEvent *event) {
    if (m_rootStack->currentIndex() != 2 || !m_stage || !m_stage->mpvWidget())
        return false;
    switch (event->key()) {
    case Qt::Key_Space:
    case Qt::Key_K:
        m_stage->mpvWidget()->togglePause();
        event->accept();
        return true;
    case Qt::Key_Left:
        m_stage->mpvWidget()->seekRelative(-10.0);
        event->accept();
        return true;
    case Qt::Key_Right:
        m_stage->mpvWidget()->seekRelative(10.0);
        event->accept();
        return true;
    case Qt::Key_M:
        m_muteBtn->click();
        event->accept();
        return true;
    case Qt::Key_Escape:
        if (m_dimOverlay->isVisible())
            m_dimOverlay->hide();
        else
            shutdownPlayback();
        event->accept();
        return true;
    default:
        return false;
    }
}

bool DeckWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::KeyPress && m_rootStack && m_rootStack->currentIndex() == 2) {
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && isAncestorOf(w) && w != m_dimOverlay &&
            !qobject_cast<QLineEdit *>(w) && !qobject_cast<QComboBox *>(w)) {
            if (handlePlaybackKey(static_cast<QKeyEvent *>(event)))
                return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void DeckWindow::keyPressEvent(QKeyEvent *event) {
    if (handlePlaybackKey(event))
        return;
    QWidget::keyPressEvent(event);
}

void DeckWindow::closeEvent(QCloseEvent *event) {
    shutdownPlayback();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

} // namespace duofin
