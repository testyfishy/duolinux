#include "stage_window.h"
#include "duo_osk.h"
#include "duo_theme.h"
#include "jellyfin_client.h"
#include "mpv_widget.h"

#include <QAbstractItemView>
#include <QCloseEvent>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusVariant>
#include <QEvent>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QSignalBlocker>
#include <QSlider>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duofin {

namespace {

class StageTouchSlider : public QSlider {
public:
    explicit StageTouchSlider(Qt::Orientation orientation, QWidget *parent = nullptr)
        : QSlider(orientation, parent) {
        setMinimumHeight(34);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            setSliderDown(true);
            const int v = valueFromPos(event->position());
            setSliderPosition(v);
            setValue(v);
            Q_EMIT sliderMoved(v);
            event->accept();
            return;
        }
        QSlider::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if (isSliderDown()) {
            const int v = valueFromPos(event->position());
            setSliderPosition(v);
            setValue(v);
            Q_EMIT sliderMoved(v);
            event->accept();
            return;
        }
        QSlider::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && isSliderDown()) {
            const int v = valueFromPos(event->position());
            setSliderPosition(v);
            setValue(v);
            setSliderDown(false);
            Q_EMIT sliderReleased();
            event->accept();
            return;
        }
        QSlider::mouseReleaseEvent(event);
    }

private:
    int valueFromPos(const QPointF &pos) const {
        QStyleOptionSlider opt;
        initStyleOption(&opt);
        const QRect handleRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
        const int handleW = std::max(1, handleRect.width());
        const int span = std::max(1, width() - handleW);
        const int x = std::clamp(static_cast<int>(pos.x()) - handleW / 2, 0, span);
        return QStyle::sliderValueFromPosition(minimum(), maximum(), x, span, invertedAppearance());
    }
};

class GestureOverlayWidget : public QWidget {
public:
    explicit GestureOverlayWidget(QWidget *parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setFixedSize(84, 248);
    }

    void setState(const QString &iconText, const QString &labelText, int pct, bool muted) {
        m_icon = iconText;
        m_label = labelText;
        m_pct = std::clamp(pct, 0, 100);
        m_muted = muted;
        setProperty("hudText", QStringLiteral("%1 %2%").arg(labelText).arg(m_pct));
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);

        // Subtle translucent dark glass pill (video stays live and clearly visible behind it)
        const QRectF pill = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
        p.setBrush(QColor(8, 12, 20, 178));
        p.setPen(QPen(QColor(255, 255, 255, 42), 1.2));
        p.drawRoundedRect(pill, 18.0, 18.0);

        // Top icon
        QFont iconFont = font();
        iconFont.setPixelSize(22);
        p.setFont(iconFont);
        p.setPen(m_muted ? QColor(248, 113, 113) : QColor(226, 232, 240));
        p.drawText(QRectF(0, 10, width(), 30), Qt::AlignCenter, m_icon);

        // Vertical filling line / bar in center
        const qreal barW = 10.0;
        const qreal barH = 136.0;
        const qreal barX = (width() - barW) * 0.5;
        const qreal barY = 48.0;
        const QRectF track(barX, barY, barW, barH);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 38));
        p.drawRoundedRect(track, barW * 0.5, barW * 0.5);

        if (m_pct > 0) {
            const qreal fillH = std::max(barW, barH * (static_cast<qreal>(m_pct) / 100.0));
            const QRectF fillRect(barX, barY + (barH - fillH), barW, fillH);
            QLinearGradient grad(fillRect.left(), fillRect.bottom(), fillRect.left(), fillRect.top());
            grad.setColorAt(0.0, QColor(14, 165, 233));
            grad.setColorAt(1.0, QColor(125, 211, 252));
            p.setBrush(grad);
            p.drawRoundedRect(fillRect, barW * 0.5, barW * 0.5);
        }

        // Bold percentage readout at bottom
        QFont pctFont = font();
        pctFont.setPixelSize(16);
        pctFont.setWeight(QFont::Bold);
        p.setFont(pctFont);
        p.setPen(m_muted ? QColor(248, 113, 113) : QColor(241, 245, 249));
        p.drawText(QRectF(4, barY + barH + 10, width() - 8, 24),
                   Qt::AlignCenter,
                   QStringLiteral("%1%").arg(m_pct));

        // Tiny subtle caption ("Mute" / "Vol" / "Bright")
        QFont capFont = font();
        capFont.setPixelSize(11);
        capFont.setWeight(QFont::DemiBold);
        p.setFont(capFont);
        p.setPen(QColor(148, 163, 184, 210));
        p.drawText(QRectF(4, barY + barH + 32, width() - 8, 18),
                   Qt::AlignCenter,
                   m_muted ? QStringLiteral("Muted") : m_label);
    }

private:
    QString m_icon;
    QString m_label;
    int m_pct = 0;
    bool m_muted = false;
};

class ScrubPreviewOverlay : public QWidget {
public:
    explicit ScrubPreviewOverlay(QWidget *parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_NoSystemBackground, true);
        setFixedSize(376, 82);
    }

    void setPreview(double targetSec, double curSec, double durSec, const QPixmap &thumb = QPixmap()) {
        m_targetSec = std::max(0.0, targetSec);
        m_curSec = std::max(0.0, curSec);
        m_durSec = std::max(0.0, durSec);
        m_thumb = thumb;
        const int wantH = m_thumb.isNull() ? 82 : 228;
        if (height() != wantH)
            setFixedSize(376, wantH);
        const double delta = m_targetSec - m_curSec;
        const QString sign = (delta >= 0.0) ? QStringLiteral("+") : QStringLiteral("-");
        m_mainText = formatDuration(m_targetSec);
        m_deltaText = QStringLiteral("(%1%2)").arg(sign, formatDuration(std::abs(delta)));
        m_durText = (m_durSec > 0.0) ? QStringLiteral("/ %1").arg(formatDuration(m_durSec)) : QString();
        setProperty("scrubText", QStringLiteral("%1 %2 %3").arg(m_mainText, m_deltaText, m_durText).trimmed());
        setProperty("hasTrickplayThumb", !m_thumb.isNull());
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);

        const QRectF pill = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
        p.setBrush(QColor(8, 12, 22, 232));
        p.setPen(QPen(QColor(56, 189, 248, 205), 1.8));
        p.drawRoundedRect(pill, 18.0, 18.0);

        qreal textTop = 12.0;
        if (!m_thumb.isNull()) {
            const QRectF imgRect((width() - 240.0) / 2.0, 12.0, 240.0, 135.0);
            QPainterPath clip;
            clip.addRoundedRect(imgRect, 10.0, 10.0);
            p.save();
            p.setClipPath(clip);
            p.drawPixmap(imgRect.toRect(), m_thumb);
            p.restore();
            p.setPen(QPen(QColor(56, 189, 248, 120), 1.2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(imgRect, 10.0, 10.0);
            textTop = 156.0;
        }

        // Timestamp + delta + duration row
        QFont mainFont = font();
        mainFont.setPixelSize(26);
        mainFont.setWeight(QFont::Bold);
        QFontMetrics mainFm(mainFont);

        QFont subFont = font();
        subFont.setPixelSize(16);
        subFont.setWeight(QFont::DemiBold);
        QFontMetrics subFm(subFont);

        const int gap = 10;
        const int wMain = mainFm.horizontalAdvance(m_mainText);
        const int wDelta = subFm.horizontalAdvance(m_deltaText);
        const int wDur = m_durText.isEmpty() ? 0 : subFm.horizontalAdvance(m_durText);
        const int totalW = wMain + gap + wDelta + (wDur > 0 ? (gap + wDur) : 0);
        int x = std::max(16, (width() - totalW) / 2);

        p.setFont(mainFont);
        p.setPen(QColor(248, 250, 252));
        p.drawText(QRectF(x, textTop, wMain + 4, 34.0), Qt::AlignLeft | Qt::AlignVCenter, m_mainText);
        x += wMain + gap;

        p.setFont(subFont);
        p.setPen((m_targetSec >= m_curSec) ? QColor(56, 189, 248) : QColor(251, 191, 36));
        p.drawText(QRectF(x, textTop + 4.0, wDelta + 4, 28.0), Qt::AlignLeft | Qt::AlignVCenter, m_deltaText);
        x += wDelta + gap;

        if (!m_durText.isEmpty()) {
            p.setPen(QColor(148, 163, 184));
            p.drawText(QRectF(x, textTop + 4.0, wDur + 4, 28.0), Qt::AlignLeft | Qt::AlignVCenter, m_durText);
        }

        // Sleek horizontal seek progress bar at bottom of pill
        const QRectF track(22.0, textTop + 46.0, width() - 44.0, 7.0);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 36));
        p.drawRoundedRect(track, 3.5, 3.5);

        if (m_durSec > 0.0) {
            const qreal ratio = std::clamp(m_targetSec / m_durSec, 0.0, 1.0);
            const qreal fillW = std::max(7.0, track.width() * ratio);
            const QRectF fill(track.left(), track.top(), fillW, track.height());
            QLinearGradient grad(fill.left(), 0, fill.right(), 0);
            grad.setColorAt(0.0, QColor(14, 165, 233));
            grad.setColorAt(1.0, QColor(125, 211, 252));
            p.setBrush(grad);
            p.drawRoundedRect(fill, 3.5, 3.5);
        }
    }

private:
    double m_targetSec = 0.0;
    double m_curSec = 0.0;
    double m_durSec = 0.0;
    QPixmap m_thumb;
    QString m_mainText;
    QString m_deltaText;
    QString m_durText;
};

void configureStageTouchList(QListWidget *list) {
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setAutoScroll(false);
    list->setDragEnabled(false);
    list->setTextElideMode(Qt::ElideRight);
    if (auto *vsb = list->verticalScrollBar())
        vsb->setSingleStep(28);
    QScroller::grabGesture(list->viewport(), QScroller::LeftMouseButtonGesture);
    auto *sc = QScroller::scroller(list->viewport());
    QScrollerProperties sp = sc->scrollerProperties();
    sp.setScrollMetric(QScrollerProperties::DragStartDistance, 0.002);
    sp.setScrollMetric(QScrollerProperties::MousePressEventDelay, 0.15);
    sp.setScrollMetric(QScrollerProperties::AxisLockThreshold, 0.85);
    sp.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    sp.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    sp.setScrollMetric(QScrollerProperties::OvershootDragDistanceFactor, 0.0);
    sp.setScrollMetric(QScrollerProperties::OvershootScrollDistanceFactor, 0.0);
    sp.setScrollMetric(QScrollerProperties::DecelerationFactor, 0.22);
    sp.setScrollMetric(QScrollerProperties::FrameRate, QScrollerProperties::Fps60);
    sc->setScrollerProperties(sp);
}

} // namespace

ShowcaseWidget::ShowcaseWidget(QWidget *parent) : QWidget(parent) {}

void ShowcaseWidget::setBackdrop(const QPixmap &backdrop) {
    m_backdrop = backdrop;
    update();
}

void ShowcaseWidget::clearBackdrop() {
    m_backdrop = QPixmap();
    update();
}

void ShowcaseWidget::setAmoled(bool amoled) {
    m_amoled = amoled;
    update();
}

void ShowcaseWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QColor base = m_amoled ? QColor(0, 0, 0) : QColor(9, 12, 18);
    p.fillRect(rect(), base);

    if (!m_backdrop.isNull()) {
        const QPixmap scaled = m_backdrop.scaled(size(),
                                                 Qt::KeepAspectRatioByExpanding,
                                                 Qt::SmoothTransformation);
        const int x = (width() - scaled.width()) / 2;
        const int y = (height() - scaled.height()) / 2;
        p.drawPixmap(x, y, scaled);
    }

    QLinearGradient hGrad(0, 0, width(), 0);
    hGrad.setColorAt(0.0, QColor(base.red(), base.green(), base.blue(), 248));
    hGrad.setColorAt(0.45, QColor(base.red(), base.green(), base.blue(), 215));
    hGrad.setColorAt(1.0, QColor(base.red(), base.green(), base.blue(), 130));
    p.fillRect(rect(), hGrad);

    QLinearGradient vGrad(0, 0, 0, height());
    vGrad.setColorAt(0.0, QColor(base.red(), base.green(), base.blue(), 115));
    vGrad.setColorAt(0.6, QColor(base.red(), base.green(), base.blue(), 45));
    vGrad.setColorAt(1.0, QColor(base.red(), base.green(), base.blue(), 240));
    p.fillRect(rect(), vGrad);
}

StageWindow::StageWindow(JellyfinClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setWindowTitle(QStringLiteral("DuoFin Stage"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    m_stack = new QStackedWidget(this);
    root->addWidget(m_stack);

    // Page 0: Welcome / Ambient Stage
    m_welcomePage = new QWidget(this);
    m_welcomePage->setObjectName(QStringLiteral("WelcomePage"));
    auto *wLay = new QVBoxLayout(m_welcomePage);
    wLay->setAlignment(Qt::AlignCenter);
    wLay->setSpacing(14);

    auto *emblem = new QLabel(m_welcomePage);
    emblem->setAlignment(Qt::AlignCenter);
    emblem->setPixmap(renderAppIconPixmap(96));

    auto *brand = new QLabel(QStringLiteral("DUOFIN"), m_welcomePage);
    brand->setObjectName(QStringLiteral("WelcomeBrand"));
    brand->setAlignment(Qt::AlignCenter);

    auto *tag = new QLabel(QStringLiteral("Dual-Screen Cinema for Retroid Pocket Duo Lite"), m_welcomePage);
    tag->setObjectName(QStringLiteral("WelcomeTag"));
    tag->setAlignment(Qt::AlignCenter);

    m_welcomeStatus = new QLabel(QStringLiteral("Sign in or start Quick Connect on the bottom screen"), m_welcomePage);
    m_welcomeStatus->setObjectName(QStringLiteral("WelcomeStatus"));
    m_welcomeStatus->setAlignment(Qt::AlignCenter);

    wLay->addWidget(emblem);
    wLay->addWidget(brand);
    wLay->addWidget(tag);
    wLay->addWidget(m_welcomeStatus);
    m_stack->addWidget(m_welcomePage);

    // Page 1: Media Showcase Stage
    m_showcasePage = new ShowcaseWidget(this);
    auto *sLay = new QHBoxLayout(m_showcasePage);
    sLay->setContentsMargins(52, 36, 52, 36);
    sLay->setSpacing(44);

    m_posterLabel = new QLabel(m_showcasePage);
    m_posterLabel->setObjectName(QStringLiteral("PosterFrame"));
    m_posterLabel->setFixedSize(260, 390);
    m_posterLabel->setAlignment(Qt::AlignCenter);
    m_posterLabel->setWordWrap(true);
    sLay->addWidget(m_posterLabel, 0, Qt::AlignVCenter);

    // Wrap the right-side text column in an Expanding QWidget with explicit top/bottom stretches.
    // Avoid QVBoxLayout::setAlignment(AlignVCenter) directly inside QHBoxLayout, which collapses
    // horizontal expansion on short titles and crushes wrapped text into a narrow column.
    m_infoWrap = new QWidget(m_showcasePage);
    m_infoWrap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_infoWrap->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *infoCol = new QVBoxLayout(m_infoWrap);
    infoCol->setContentsMargins(0, 0, 0, 0);
    infoCol->setSpacing(10);

    m_subtitleLabel = new QLabel(m_infoWrap);
    m_subtitleLabel->setObjectName(QStringLiteral("ShowcaseSubtitle"));
    m_subtitleLabel->setWordWrap(true);
    m_subtitleLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_subtitleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_titleLabel = new QLabel(m_infoWrap);
    m_titleLabel->setObjectName(QStringLiteral("ShowcaseTitle"));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_titleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_metaLabel = new QLabel(m_infoWrap);
    m_metaLabel->setObjectName(QStringLiteral("ShowcaseMeta"));
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_metaLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_genresLabel = new QLabel(m_infoWrap);
    m_genresLabel->setObjectName(QStringLiteral("ShowcaseGenres"));
    m_genresLabel->setWordWrap(true);
    m_genresLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_genresLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_overviewLabel = new QLabel(m_infoWrap);
    m_overviewLabel->setObjectName(QStringLiteral("ShowcaseOverview"));
    m_overviewLabel->setWordWrap(true);
    m_overviewLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_overviewLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_overviewLabel->setMaximumHeight(360);

    auto *progRow = new QHBoxLayout();
    progRow->setSpacing(12);
    m_resumeBar = new QProgressBar(m_infoWrap);
    m_resumeBar->setObjectName(QStringLiteral("ShowcaseResumeBar"));
    m_resumeBar->setRange(0, 1000);
    m_resumeBar->setTextVisible(false);
    m_resumeBar->setFixedHeight(8);
    m_resumeBar->setMaximumWidth(460);
    m_resumeText = new QLabel(m_infoWrap);
    m_resumeText->setObjectName(QStringLiteral("ShowcaseResumeText"));
    progRow->addWidget(m_resumeBar, 1);
    progRow->addWidget(m_resumeText);
    progRow->addStretch(1);

    infoCol->addStretch(1);
    infoCol->addWidget(m_subtitleLabel);
    infoCol->addWidget(m_titleLabel);
    infoCol->addWidget(m_metaLabel);
    infoCol->addWidget(m_genresLabel);
    infoCol->addWidget(m_overviewLabel);
    infoCol->addLayout(progRow);
    infoCol->addStretch(1);
    sLay->addWidget(m_infoWrap, 1);
    m_stack->addWidget(m_showcasePage);

    // Page 2: Edge-to-Edge libmpv Playback Stage
    m_mpv = new MpvWidget(this);
    m_mpv->installEventFilter(this);
    m_stack->addWidget(m_mpv);

    // Subtle translucent vertical gesture overlay parented to StageWindow (composites cleanly over live video!)
    m_gestureHud = new GestureOverlayWidget(this);
    m_gestureHud->hide();

    m_gestureHideTimer = new QTimer(this);
    m_gestureHideTimer->setSingleShot(true);
    connect(m_gestureHideTimer, &QTimer::timeout, this, [this]() {
        if (m_gestureHud)
            m_gestureHud->hide();
    });

    // Top-screen live scrub timestamp HUD while dragging bottom seekbar
    m_scrubHud = new ScrubPreviewOverlay(this);
    m_scrubHud->hide();

    // Floating bottom-right Skip Intro / Skip Credits touch button over live video
    m_skipSegmentBtn = new QPushButton(QStringLiteral("⏭ Skip Intro"), this);
    m_skipSegmentBtn->setObjectName(QStringLiteral("StageSkipButton"));
    m_skipSegmentBtn->setMinimumSize(172, 50);
    m_skipSegmentBtn->setStyleSheet(QStringLiteral(
        "QPushButton#StageSkipButton {"
        "  background-color: rgba(8, 12, 22, 224);"
        "  border: 2px solid #38BDF8;"
        "  border-radius: 14px;"
        "  color: #F8FAFC;"
        "  font-size: 16px;"
        "  font-weight: 800;"
        "  padding: 8px 20px;"
        "}"
        "QPushButton#StageSkipButton:hover { background-color: rgba(14, 165, 233, 210); }"
        "QPushButton#StageSkipButton:pressed { background-color: #0284C7; }"));
    connect(m_skipSegmentBtn, &QPushButton::clicked, this, &StageWindow::skipSegmentRequested);
    m_skipSegmentBtn->hide();

    // Floating bottom-right Auto-Play Next Episode countdown card
    m_nextUpCard = new QFrame(this);
    m_nextUpCard->setObjectName(QStringLiteral("StageNextUpCard"));
    m_nextUpCard->setFixedWidth(430);
    m_nextUpCard->setStyleSheet(QStringLiteral(
        "QFrame#StageNextUpCard {"
        "  background-color: rgba(8, 12, 22, 236);"
        "  border: 2px solid #38BDF8;"
        "  border-radius: 16px;"
        "}"));
    auto *nuLay = new QVBoxLayout(m_nextUpCard);
    nuLay->setContentsMargins(18, 14, 18, 14);
    nuLay->setSpacing(8);

    m_nextUpCountdownLabel = new QLabel(QStringLiteral("NEXT UP · STARTING IN 5s"), m_nextUpCard);
    m_nextUpCountdownLabel->setStyleSheet(QStringLiteral(
        "font-size: 13px; font-weight: 800; letter-spacing: 1px; color: #38BDF8; background: transparent;"));
    m_nextUpTitleLabel = new QLabel(QStringLiteral("Next Episode"), m_nextUpCard);
    m_nextUpTitleLabel->setWordWrap(true);
    m_nextUpTitleLabel->setStyleSheet(QStringLiteral(
        "font-size: 18px; font-weight: 800; color: #F8FAFC; background: transparent;"));

    m_nextUpProgressBar = new QProgressBar(m_nextUpCard);
    m_nextUpProgressBar->setRange(0, 100);
    m_nextUpProgressBar->setValue(100);
    m_nextUpProgressBar->setTextVisible(false);
    m_nextUpProgressBar->setFixedHeight(6);
    m_nextUpProgressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: rgba(255,255,255,34); border: none; border-radius: 3px; }"
        "QProgressBar::chunk { background-color: #38BDF8; border-radius: 3px; }"));

    auto *nuBtns = new QHBoxLayout();
    nuBtns->setSpacing(10);
    m_nextUpPlayNowBtn = new QPushButton(QStringLiteral(" Play Now"), m_nextUpCard);
    m_nextUpPlayNowBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 16, QColor(240, 249, 255)));
    m_nextUpPlayNowBtn->setIconSize(QSize(16, 16));
    m_nextUpPlayNowBtn->setMinimumHeight(44);
    m_nextUpPlayNowBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: #0284C7; border: 1px solid #38BDF8; border-radius: 10px;"
        "  color: #FFFFFF; font-size: 15px; font-weight: 800; padding: 6px 16px; }"
        "QPushButton:hover { background-color: #0369A1; }"));
    connect(m_nextUpPlayNowBtn, &QPushButton::clicked, this, &StageWindow::nextUpPlayNowRequested);

    m_nextUpCancelBtn = new QPushButton(QStringLiteral("✕ Cancel"), m_nextUpCard);
    m_nextUpCancelBtn->setMinimumHeight(44);
    m_nextUpCancelBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: #161C2A; border: 1px solid #334155; border-radius: 10px;"
        "  color: #E2E8F0; font-size: 15px; font-weight: 700; padding: 6px 14px; }"
        "QPushButton:hover { background-color: #232D42; }"));
    connect(m_nextUpCancelBtn, &QPushButton::clicked, this, &StageWindow::nextUpCancelRequested);

    nuBtns->addWidget(m_nextUpPlayNowBtn, 1);
    nuBtns->addWidget(m_nextUpCancelBtn);
    nuLay->addWidget(m_nextUpCountdownLabel);
    nuLay->addWidget(m_nextUpTitleLabel);
    nuLay->addWidget(m_nextUpProgressBar);
    nuLay->addLayout(nuBtns);
    m_nextUpCard->hide();

    // Page 3: Interactive Full-Deck Host while Bottom-Screen OSK is Open
    m_deckHostPage = new QWidget(this);
    m_deckHostPage->setObjectName(QStringLiteral("DeckRoot"));
    auto *hostLay = new QVBoxLayout(m_deckHostPage);
    hostLay->setContentsMargins(16, 10, 16, 10);
    hostLay->setSpacing(8);

    auto *dockBanner = new QFrame(m_deckHostPage);
    dockBanner->setObjectName(QStringLiteral("StickyMiniBar"));
    auto *banLay = new QHBoxLayout(dockBanner);
    banLay->setContentsMargins(12, 5, 12, 5);
    banLay->setSpacing(10);
    auto *banLbl = new QLabel(
        QStringLiteral("⌨ Keyboard active on bottom screen — tap any input box or button directly here"),
        dockBanner);
    banLbl->setObjectName(QStringLiteral("AccentText"));
    auto *hideKbdBtn = new QPushButton(QStringLiteral("Hide ⌨"), dockBanner);
    hideKbdBtn->setObjectName(QStringLiteral("CompactPill"));
    hideKbdBtn->setMinimumWidth(96);
    connect(hideKbdBtn, &QPushButton::clicked, this, []() {
        duoshared::DuoOskWatcher::hideOsk();
    });
    banLay->addWidget(banLbl, 1);
    banLay->addWidget(hideKbdBtn);
    hostLay->addWidget(dockBanner);

    m_deckHostSlot = new QVBoxLayout();
    m_deckHostSlot->setContentsMargins(0, 0, 0, 0);
    hostLay->addLayout(m_deckHostSlot, 1);
    m_stack->addWidget(m_deckHostPage);

    // Page 4: Dedicated Top-Screen Music Stage (Album Art Left | Tracklist Right | Player Bar Bottom)
    m_musicPage = new QWidget(this);
    m_musicPage->setObjectName(QStringLiteral("DeckRoot"));
    auto *musicRoot = new QVBoxLayout(m_musicPage);
    musicRoot->setContentsMargins(20, 12, 20, 12);
    musicRoot->setSpacing(10);

    auto *musicUpper = new QHBoxLayout();
    musicUpper->setSpacing(18);

    // Left Column: Square Album Art + Metadata + Play All / Shuffle / Background Play
    auto *leftColWrap = new QWidget(m_musicPage);
    leftColWrap->setFixedWidth(336);
    auto *leftCol = new QVBoxLayout(leftColWrap);
    leftCol->setContentsMargins(0, 0, 0, 0);
    leftCol->setSpacing(8);

    m_musicArtLabel = new QLabel(QStringLiteral("♪"), leftColWrap);
    m_musicArtLabel->setObjectName(QStringLiteral("PosterFrame"));
    m_musicArtLabel->setFixedSize(200, 200);
    m_musicArtLabel->setAlignment(Qt::AlignCenter);
    m_musicArtLabel->setWordWrap(true);
    m_musicArtLabel->setStyleSheet(QStringLiteral(
        "background-color: #0B0B10; border: 1px solid #232332; border-radius: 14px; font-size: 26px; color: #7DD3FC;"));

    m_musicAlbumTitleLabel = new QLabel(QStringLiteral("Select an Album"), leftColWrap);
    m_musicAlbumTitleLabel->setObjectName(QStringLiteral("MusicAlbumTitle"));
    m_musicAlbumTitleLabel->setWordWrap(true);
    m_musicAlbumTitleLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);

    m_musicAlbumMetaLabel = new QLabel(QStringLiteral("Choose an album or playlist on the bottom screen"), leftColWrap);
    m_musicAlbumMetaLabel->setObjectName(QStringLiteral("MusicAlbumMeta"));
    m_musicAlbumMetaLabel->setWordWrap(true);
    m_musicAlbumMetaLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);

    auto *albumBtns = new QHBoxLayout();
    albumBtns->setSpacing(8);
    m_musicPlayAllBtn = new QPushButton(QStringLiteral(" Play All"), leftColWrap);
    m_musicPlayAllBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 14, QColor(224, 242, 254)));
    m_musicPlayAllBtn->setIconSize(QSize(14, 14));
    m_musicPlayAllBtn->setObjectName(QStringLiteral("MusicPrimaryBtn"));
    m_musicPlayAllBtn->setMinimumHeight(36);
    connect(m_musicPlayAllBtn, &QPushButton::clicked, this, [this]() {
        Q_EMIT musicPlayAllRequested(m_musicShuffleBtn && m_musicShuffleBtn->isChecked());
    });

    m_musicShuffleBtn = new QPushButton(QStringLiteral("🔀 Shuffle"), leftColWrap);
    m_musicShuffleBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicShuffleBtn->setCheckable(true);
    m_musicShuffleBtn->setMinimumHeight(36);

    m_musicMixBtn = new QPushButton(QStringLiteral("✨ Mix"), leftColWrap);
    m_musicMixBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicMixBtn->setToolTip(QStringLiteral("Start Jellyfin Instant Mix radio"));
    m_musicMixBtn->setMinimumHeight(36);
    connect(m_musicMixBtn, &QPushButton::clicked, this, &StageWindow::musicInstantMixRequested);

    albumBtns->addWidget(m_musicPlayAllBtn, 1);
    albumBtns->addWidget(m_musicShuffleBtn);
    albumBtns->addWidget(m_musicMixBtn);

    auto *modeBtns = new QHBoxLayout();
    modeBtns->setSpacing(8);
    m_musicBgPlayBtn = new QPushButton(QStringLiteral("🌙 Background Play"), leftColWrap);
    m_musicBgPlayBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicBgPlayBtn->setMinimumHeight(36);
    connect(m_musicBgPlayBtn, &QPushButton::clicked, this, &StageWindow::musicBackgroundPlayRequested);

    m_musicFavBtn = new QPushButton(QStringLiteral("♡"), leftColWrap);
    m_musicFavBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicFavBtn->setCheckable(true);
    m_musicFavBtn->setMinimumSize(44, 36);
    m_musicFavBtn->setToolTip(QStringLiteral("Toggle Favorite"));
    connect(m_musicFavBtn, &QPushButton::clicked, this, [this](bool checked) {
        m_musicFavBtn->setText(checked ? QStringLiteral("♥") : QStringLiteral("♡"));
        Q_EMIT musicFavoriteToggled(checked);
    });

    m_musicDimBtn = new QPushButton(QStringLiteral("☾ Dim"), leftColWrap);
    m_musicDimBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicDimBtn->setMinimumHeight(36);
    connect(m_musicDimBtn, &QPushButton::clicked, this, &StageWindow::musicCinemaDimRequested);

    modeBtns->addWidget(m_musicBgPlayBtn, 1);
    modeBtns->addWidget(m_musicFavBtn);
    modeBtns->addWidget(m_musicDimBtn);

    leftCol->addWidget(m_musicArtLabel, 0, Qt::AlignHCenter);
    leftCol->addSpacing(2);
    leftCol->addWidget(m_musicAlbumTitleLabel);
    leftCol->addWidget(m_musicAlbumMetaLabel);
    leftCol->addSpacing(2);
    leftCol->addLayout(albumBtns);
    leftCol->addLayout(modeBtns);
    leftCol->addStretch(1);
    musicUpper->addWidget(leftColWrap, 0);

    // Right Column: Interactive Album/Playlist Tracklist + Synced Lyrics Toggle
    auto *rightCol = new QVBoxLayout();
    rightCol->setContentsMargins(0, 0, 0, 0);
    rightCol->setSpacing(6);

    auto *trackHdrRow = new QHBoxLayout();
    trackHdrRow->setSpacing(8);
    m_musicTrackHeaderLabel = new QLabel(QStringLiteral("Tracklist"), m_musicPage);
    m_musicTrackHeaderLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_musicLyricsBtn = new QPushButton(QStringLiteral("♪ Lyrics"), m_musicPage);
    m_musicLyricsBtn->setObjectName(QStringLiteral("CompactPill"));
    m_musicLyricsBtn->setCheckable(true);
    m_musicLyricsBtn->setEnabled(false);
    m_musicLyricsBtn->setToolTip(QStringLiteral("Toggle synced song lyrics"));
    connect(m_musicLyricsBtn, &QPushButton::clicked, this, [this](bool checked) {
        if (m_musicRightStack)
            m_musicRightStack->setCurrentIndex((checked && !m_musicLyrics.isEmpty()) ? 1 : 0);
    });
    auto *tapHint = new QLabel(QStringLiteral("Tap any song to play"), m_musicPage);
    tapHint->setObjectName(QStringLiteral("MusicAlbumMeta"));
    trackHdrRow->addWidget(m_musicTrackHeaderLabel, 1);
    trackHdrRow->addWidget(m_musicLyricsBtn);
    trackHdrRow->addWidget(tapHint);

    m_musicRightStack = new QStackedWidget(m_musicPage);

    m_musicTrackList = new QListWidget(m_musicRightStack);
    m_musicTrackList->setObjectName(QStringLiteral("MusicTrackList"));
    m_musicTrackList->setWordWrap(true);
    m_musicTrackList->setUniformItemSizes(false);
    m_musicTrackList->setSpacing(3);
    configureStageTouchList(m_musicTrackList);
    connect(m_musicTrackList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int row = m_musicTrackList->row(it);
        if (row >= 0 && row < m_musicTracks.size())
            Q_EMIT musicTrackSelected(row);
    });

    m_musicLyricsList = new QListWidget(m_musicRightStack);
    m_musicLyricsList->setObjectName(QStringLiteral("MusicLyricsList"));
    m_musicLyricsList->setWordWrap(true);
    m_musicLyricsList->setUniformItemSizes(false);
    m_musicLyricsList->setSpacing(4);
    configureStageTouchList(m_musicLyricsList);
    connect(m_musicLyricsList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int row = m_musicLyricsList->row(it);
        if (row >= 0 && row < m_musicLyrics.size() && m_musicLyrics[row].startSeconds >= 0.0)
            Q_EMIT musicSeekRequested(m_musicLyrics[row].startSeconds);
    });

    m_musicRightStack->addWidget(m_musicTrackList);
    m_musicRightStack->addWidget(m_musicLyricsList);

    rightCol->addLayout(trackHdrRow);
    rightCol->addWidget(m_musicRightStack, 1);
    musicUpper->addLayout(rightCol, 1);
    musicRoot->addLayout(musicUpper, 1);

    // Horizontal Bottom Music Player Controller Bar
    auto *musicBar = new QFrame(m_musicPage);
    musicBar->setObjectName(QStringLiteral("ActionBar"));
    auto *barLay = new QVBoxLayout(musicBar);
    barLay->setContentsMargins(14, 8, 14, 8);
    barLay->setSpacing(6);

    auto *nowRow = new QHBoxLayout();
    nowRow->setSpacing(12);
    auto *nowTextCol = new QVBoxLayout();
    nowTextCol->setContentsMargins(0, 0, 0, 0);
    nowTextCol->setSpacing(2);
    m_musicNowTitleLabel = new QLabel(QStringLiteral("Not playing — tap a song above"), musicBar);
    m_musicNowTitleLabel->setObjectName(QStringLiteral("MusicNowTitle"));
    m_musicNowTitleLabel->setWordWrap(true);
    m_musicNowTitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    m_musicNowSubLabel = new QLabel(QString(), musicBar);
    m_musicNowSubLabel->setObjectName(QStringLiteral("MusicNowSub"));
    m_musicNowSubLabel->setWordWrap(true);
    m_musicNowSubLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    nowTextCol->addWidget(m_musicNowTitleLabel);
    nowTextCol->addWidget(m_musicNowSubLabel);
    m_musicStatePill = new QLabel(QStringLiteral("Ready"), musicBar);
    m_musicStatePill->setObjectName(QStringLiteral("MusicStatePill"));
    nowRow->addLayout(nowTextCol, 1);
    nowRow->addWidget(m_musicStatePill, 0, Qt::AlignVCenter);
    barLay->addLayout(nowRow);

    auto *seekRow = new QHBoxLayout();
    seekRow->setSpacing(10);
    m_musicElapsedLabel = new QLabel(QStringLiteral("00:00"), musicBar);
    m_musicElapsedLabel->setObjectName(QStringLiteral("MusicAlbumMeta"));
    m_musicElapsedLabel->setFixedWidth(52);
    m_musicElapsedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_musicSeekSlider = new StageTouchSlider(Qt::Horizontal, musicBar);
    m_musicSeekSlider->setRange(0, 0);
    connect(m_musicSeekSlider, &QSlider::sliderMoved, this, [this](int sec) {
        m_musicElapsedLabel->setText(formatDuration(sec));
    });
    connect(m_musicSeekSlider, &QSlider::sliderReleased, this, [this]() {
        Q_EMIT musicSeekRequested(static_cast<double>(m_musicSeekSlider->value()));
    });
    m_musicDurationLabel = new QLabel(QStringLiteral("00:00"), musicBar);
    m_musicDurationLabel->setObjectName(QStringLiteral("MusicAlbumMeta"));
    m_musicDurationLabel->setFixedWidth(52);
    seekRow->addWidget(m_musicElapsedLabel);
    seekRow->addWidget(m_musicSeekSlider, 1);
    seekRow->addWidget(m_musicDurationLabel);
    barLay->addLayout(seekRow);

    auto *ctrlRow = new QHBoxLayout();
    ctrlRow->setSpacing(8);
    m_musicPrevBtn = new QPushButton(QStringLiteral("⏮ Prev"), musicBar);
    m_musicPrevBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicPrevBtn->setMinimumHeight(36);
    connect(m_musicPrevBtn, &QPushButton::clicked, this, &StageWindow::musicPrevRequested);

    m_musicPlayPauseBtn = new QPushButton(QStringLiteral(" Play"), musicBar);
    m_musicPlayPauseBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 16, QColor(224, 242, 254)));
    m_musicPlayPauseBtn->setIconSize(QSize(16, 16));
    m_musicPlayPauseBtn->setObjectName(QStringLiteral("MusicPrimaryBtn"));
    m_musicPlayPauseBtn->setMinimumSize(102, 36);
    connect(m_musicPlayPauseBtn, &QPushButton::clicked, this, &StageWindow::musicPlayPauseRequested);

    m_musicNextBtn = new QPushButton(QStringLiteral("⏭ Next"), musicBar);
    m_musicNextBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicNextBtn->setMinimumHeight(36);
    connect(m_musicNextBtn, &QPushButton::clicked, this, &StageWindow::musicNextRequested);

    m_musicStopBtn = new QPushButton(QStringLiteral(" Stop"), musicBar);
    m_musicStopBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicStopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 14, QColor(220, 227, 238)));
    m_musicStopBtn->setIconSize(QSize(14, 14));
    m_musicStopBtn->setMinimumHeight(36);
    connect(m_musicStopBtn, &QPushButton::clicked, this, &StageWindow::musicStopRequested);

    m_musicRepeatBtn = new QPushButton(QStringLiteral("🔁 Repeat"), musicBar);
    m_musicRepeatBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicRepeatBtn->setCheckable(true);
    m_musicRepeatBtn->setMinimumHeight(36);

    m_musicMuteBtn = new QPushButton(QStringLiteral("🔊"), musicBar);
    m_musicMuteBtn->setObjectName(QStringLiteral("MusicActionBtn"));
    m_musicMuteBtn->setMinimumSize(46, 36);
    connect(m_musicMuteBtn, &QPushButton::clicked, this, &StageWindow::musicMuteToggled);

    m_musicVolSlider = new StageTouchSlider(Qt::Horizontal, musicBar);
    m_musicVolSlider->setRange(0, 100);
    m_musicVolSlider->setValue(100);
    m_musicVolSlider->setFixedWidth(156);
    connect(m_musicVolSlider, &QSlider::valueChanged, this, [this](int v) {
        m_musicVolLabel->setText(QStringLiteral("%1%").arg(v));
        if (!m_syncingMusicUi)
            Q_EMIT musicVolumeRequested(v);
    });
    m_musicVolLabel = new QLabel(QStringLiteral("100%"), musicBar);
    m_musicVolLabel->setObjectName(QStringLiteral("MusicAlbumMeta"));
    m_musicVolLabel->setFixedWidth(44);
    m_musicVolLabel->setAlignment(Qt::AlignCenter);

    ctrlRow->addWidget(m_musicPrevBtn);
    ctrlRow->addWidget(m_musicPlayPauseBtn);
    ctrlRow->addWidget(m_musicNextBtn);
    ctrlRow->addWidget(m_musicStopBtn);
    ctrlRow->addWidget(m_musicRepeatBtn);
    ctrlRow->addStretch(1);
    ctrlRow->addWidget(m_musicMuteBtn);
    ctrlRow->addWidget(m_musicVolSlider);
    ctrlRow->addWidget(m_musicVolLabel);
    barLay->addLayout(ctrlRow);
    musicRoot->addWidget(musicBar, 0);

    m_stack->addWidget(m_musicPage);

    m_stack->setCurrentIndex(0);
    applyTheme(ThemeMode::Amoled);

    if (m_client) {
        connect(m_client, &JellyfinClient::imageReady, this, &StageWindow::onImageReady);
        connect(m_client, &JellyfinClient::trickplayTileReady, this, &StageWindow::onTrickplayTileReady);
    }
}

StageWindow::~StageWindow() {
    setScreenInhibited(false);
}

void StageWindow::applyTheme(ThemeMode mode) {
    m_themeMode = mode;
    setStyleSheet(stageStyleSheet(mode));
    if (m_showcasePage)
        m_showcasePage->setAmoled(mode == ThemeMode::Amoled);
    if (m_deckHostPage)
        m_deckHostPage->setStyleSheet(deckStyleSheet(mode));
    if (m_musicPage)
        m_musicPage->setStyleSheet(deckStyleSheet(mode));
}

void StageWindow::showWelcome(const QString &statusText) {
    setScreenInhibited(false);
    if (!statusText.isEmpty())
        m_welcomeStatus->setText(statusText);
    m_preMirrorIndex = 0;
    if (m_stack->currentIndex() != 3)
        m_stack->setCurrentIndex(0);
}

void StageWindow::showShowcaseItem(const MediaItem &item) {
    if (m_stack->currentIndex() == 2)
        return;

    m_currentItem = item;
    m_preMirrorIndex = 1;
    if (m_stack->currentIndex() != 3)
        m_stack->setCurrentIndex(1);

    if (item.type == QLatin1String("Episode") && !item.seriesName.isEmpty()) {
        m_subtitleLabel->setText(QStringLiteral("%1 · Season %2 · Episode %3")
                                     .arg(item.seriesName)
                                     .arg(item.seasonNumber)
                                     .arg(item.episodeNumber));
        m_subtitleLabel->show();
    } else if (!item.type.isEmpty()) {
        m_subtitleLabel->setText(item.type);
        m_subtitleLabel->show();
    } else {
        m_subtitleLabel->hide();
    }

    m_titleLabel->setText(item.name.isEmpty() ? QStringLiteral("DuoFin") : item.name);

    QStringList meta;
    if (item.productionYear > 0)
        meta.append(QString::number(item.productionYear));
    if (item.runtimeTicks > 0)
        meta.append(QStringLiteral("%1 min").arg(std::max(1, static_cast<int>(item.runtimeSeconds() / 60.0))));
    if (!item.officialRating.isEmpty())
        meta.append(item.officialRating);
    if (item.communityRating > 0.0)
        meta.append(QStringLiteral("★ %1").arg(item.communityRating, 0, 'f', 1));
    if (item.isFavorite)
        meta.append(QStringLiteral("♥ Favorite"));
    if (item.played)
        meta.append(QStringLiteral("✓ Watched"));
    if (!item.mediaSummary.isEmpty())
        meta.append(item.mediaSummary);
    m_metaLabel->setText(meta.join(QStringLiteral("   ·   ")));
    m_metaLabel->setVisible(!meta.isEmpty());

    if (!item.genres.isEmpty()) {
        m_genresLabel->setText(item.genres.join(QStringLiteral(", ")));
        m_genresLabel->show();
    } else {
        m_genresLabel->hide();
    }

    QStringList ovParts;
    if (!item.tagline.isEmpty())
        ovParts.append(QStringLiteral("“%1”").arg(item.tagline));
    if (!item.overview.isEmpty())
        ovParts.append(item.overview);
    if (!item.topPeople.isEmpty())
        ovParts.append(QStringLiteral("Cast: %1").arg(item.topPeople.join(QStringLiteral(", "))));
    m_overviewLabel->setText(ovParts.isEmpty() ? QStringLiteral("No synopsis provided.")
                                               : ovParts.join(QStringLiteral("\n\n")));

    if (item.playbackPositionTicks > 0 && item.runtimeTicks > 0) {
        const int pct = std::clamp(static_cast<int>(
            (item.playbackPositionTicks * 1000LL) / item.runtimeTicks), 1, 1000);
        m_resumeBar->setValue(pct);
        m_resumeText->setText(QStringLiteral("Resume at %1 / %2")
                                  .arg(formatDuration(item.resumeSeconds()),
                                       formatDuration(item.runtimeSeconds())));
        m_resumeBar->show();
        m_resumeText->show();
    } else if (item.played) {
        m_resumeBar->setValue(1000);
        m_resumeText->setText(QStringLiteral("Watched"));
        m_resumeBar->show();
        m_resumeText->show();
    } else {
        m_resumeBar->hide();
        m_resumeText->hide();
    }

    if (item.isSquareArtworkType())
        m_posterLabel->setFixedSize(300, 300);
    else
        m_posterLabel->setFixedSize(260, 390);

    m_posterLabel->setPixmap(QPixmap());
    m_posterLabel->setText(item.name);
    m_showcasePage->clearBackdrop();
    m_expectedPosterKey.clear();
    m_fallbackPosterKey.clear();
    m_expectedBackdropKey.clear();
    m_fallbackBackdropKey.clear();
    m_gotPoster = false;
    m_gotBackdrop = false;

    if (m_client && !item.id.isEmpty()) {
        const QString posterId = item.posterTargetId();
        m_expectedPosterKey = QStringLiteral("%1_Primary_360").arg(posterId);
        m_client->requestImage(posterId, QStringLiteral("Primary"), 360);
        if (posterId != item.id && !item.primaryImageTag.isEmpty()) {
            m_fallbackPosterKey = QStringLiteral("%1_Primary_360").arg(item.id);
            m_client->requestImage(item.id, QStringLiteral("Primary"), 360);
        }

        const QString backdropId = item.backdropTargetId();
        m_expectedBackdropKey = QStringLiteral("%1_Backdrop_1280").arg(backdropId);
        m_client->requestImage(backdropId, QStringLiteral("Backdrop"), 1280);
        if (backdropId != item.id && item.type == QLatin1String("Episode") && !item.primaryImageTag.isEmpty()) {
            m_fallbackBackdropKey = QStringLiteral("%1_Primary_1280").arg(item.id);
            m_client->requestImage(item.id, QStringLiteral("Primary"), 1280);
        }
    }
}

void StageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!deckContent || !m_deckHostPage || !m_deckHostSlot)
        return;
    if (m_stack->currentIndex() == 2)
        return;
    if (m_stack->currentIndex() != 3)
        m_preMirrorIndex = m_stack->currentIndex();
    if (m_dockedDeck != deckContent) {
        m_dockedDeck = deckContent;
        deckContent->setParent(m_deckHostPage);
        m_deckHostSlot->addWidget(deckContent, 1);
        deckContent->show();
    }
    m_stack->setCurrentIndex(3);
    raise();
    activateWindow();
}

void StageWindow::undockInteractiveDeck(QWidget *deckContent, QVBoxLayout *returnLayout) {
    if (m_dockedDeck && m_deckHostSlot) {
        m_deckHostSlot->removeWidget(m_dockedDeck);
        if (returnLayout && returnLayout->parentWidget()) {
            m_dockedDeck->setParent(returnLayout->parentWidget());
            returnLayout->addWidget(m_dockedDeck, 1);
            m_dockedDeck->show();
        }
        m_dockedDeck = nullptr;
    } else if (deckContent && returnLayout && returnLayout->parentWidget() && deckContent->parentWidget() != returnLayout->parentWidget()) {
        deckContent->setParent(returnLayout->parentWidget());
        returnLayout->addWidget(deckContent, 1);
        deckContent->show();
    }
    if (m_stack->currentIndex() == 3) {
        int restore = 0;
        if (m_preMirrorIndex == 4 && !m_musicCollection.id.isEmpty())
            restore = 4;
        else if (m_preMirrorIndex == 1 && !m_currentItem.id.isEmpty())
            restore = 1;
        m_stack->setCurrentIndex(restore);
    }
}

bool StageWindow::isDeckDocked() const {
    return m_dockedDeck != nullptr && m_stack && m_stack->currentIndex() == 3;
}

bool StageWindow::isMusicStageVisible() const {
    return m_stack && m_stack->currentIndex() == 4;
}

bool StageWindow::isMusicRepeatEnabled() const {
    return m_musicRepeatBtn && m_musicRepeatBtn->isChecked();
}

bool StageWindow::isMusicShuffleEnabled() const {
    return m_musicShuffleBtn && m_musicShuffleBtn->isChecked();
}

void StageWindow::showMusicAlbum(const MediaItem &collection, const QVector<MediaItem> &tracks, bool loading) {
    if (m_stack->currentIndex() == 2)
        return;

    m_musicCollection = collection;
    m_musicTracks = tracks;
    updateMusicCollectionFavorite(collection.isFavorite);
    m_preMirrorIndex = 4;
    if (m_stack->currentIndex() != 3)
        m_stack->setCurrentIndex(4);

    m_musicAlbumTitleLabel->setText(collection.name.isEmpty() ? QStringLiteral("Music") : collection.name);

    QStringList meta;
    if (!collection.albumArtist.isEmpty())
        meta.append(collection.albumArtist);
    if (collection.productionYear > 0)
        meta.append(QString::number(collection.productionYear));
    if (!tracks.isEmpty()) {
        double totalSec = 0.0;
        for (const auto &t : tracks)
            totalSec += t.runtimeSeconds();
        meta.append(QStringLiteral("%1 tracks").arg(tracks.size()));
        if (totalSec > 0.0)
            meta.append(QStringLiteral("%1 min").arg(std::max(1, static_cast<int>(totalSec / 60.0))));
    } else if (loading) {
        meta.append(QStringLiteral("Loading tracks..."));
    } else if (collection.childCount > 0) {
        meta.append(QStringLiteral("%1 tracks").arg(collection.childCount));
    }
    m_musicAlbumMetaLabel->setText(meta.join(QStringLiteral(" · ")));

    m_musicArtLabel->setPixmap(QPixmap());
    m_musicArtLabel->setText(collection.name.isEmpty() ? QStringLiteral("♪") : collection.name);
    m_expectedMusicArtKey.clear();
    m_fallbackMusicArtKey.clear();
    m_gotMusicArt = false;

    if (m_client && !collection.id.isEmpty()) {
        const QString artId = collection.posterTargetId();
        m_expectedMusicArtKey = QStringLiteral("%1_Primary_360").arg(artId);
        m_client->requestImage(artId, QStringLiteral("Primary"), 360);
        if (artId != collection.id) {
            m_fallbackMusicArtKey = QStringLiteral("%1_Primary_360").arg(collection.id);
            m_client->requestImage(collection.id, QStringLiteral("Primary"), 360);
        }
    }

    if (loading && tracks.isEmpty()) {
        m_musicTrackHeaderLabel->setText(QStringLiteral("Tracklist · Loading..."));
        m_musicTrackList->clear();
    } else {
        refreshMusicTrackListRows();
    }
}

void StageWindow::setMusicTracks(const QString &collectionId, const QVector<MediaItem> &tracks) {
    if (!collectionId.isEmpty() && !m_musicCollection.id.isEmpty() && collectionId != m_musicCollection.id)
        return;
    m_musicTracks = tracks;

    QStringList meta;
    if (!m_musicCollection.albumArtist.isEmpty())
        meta.append(m_musicCollection.albumArtist);
    else if (!tracks.isEmpty() && !tracks.first().albumArtist.isEmpty())
        meta.append(tracks.first().albumArtist);
    if (m_musicCollection.productionYear > 0)
        meta.append(QString::number(m_musicCollection.productionYear));
    double totalSec = 0.0;
    for (const auto &t : tracks)
        totalSec += t.runtimeSeconds();
    meta.append(QStringLiteral("%1 %2").arg(tracks.size()).arg(tracks.size() == 1 ? QStringLiteral("song") : QStringLiteral("songs")));
    if (totalSec > 0.0)
        meta.append(QStringLiteral("%1 min").arg(std::max(1, static_cast<int>(totalSec / 60.0))));
    m_musicAlbumMetaLabel->setText(meta.join(QStringLiteral(" · ")));

    if (!m_gotMusicArt && m_client && !tracks.isEmpty()) {
        const QString altId = tracks.first().posterTargetId();
        if (!altId.isEmpty()) {
            m_fallbackMusicArtKey = QStringLiteral("%1_Primary_360").arg(altId);
            m_client->requestImage(altId, QStringLiteral("Primary"), 360);
        }
    }

    refreshMusicTrackListRows();
}

void StageWindow::refreshMusicTrackListRows() {
    if (!m_musicTrackList)
        return;
    m_musicTrackList->clear();
    m_musicTrackHeaderLabel->setText(
        m_musicTracks.isEmpty()
            ? QStringLiteral("Tracklist · Empty")
            : QStringLiteral("Tracklist · %1 %2")
                  .arg(m_musicTracks.size())
                  .arg(m_musicTracks.size() == 1 ? QStringLiteral("song") : QStringLiteral("songs")));

    bool multiDisc = false;
    int firstDisc = 0;
    for (const auto &t : m_musicTracks) {
        if (t.seasonNumber > 0) {
            if (firstDisc == 0)
                firstDisc = t.seasonNumber;
            else if (t.seasonNumber != firstDisc)
                multiDisc = true;
        }
    }

    int playingRow = -1;
    for (int i = 0; i < m_musicTracks.size(); ++i) {
        const auto &t = m_musicTracks[i];
        const bool isPlaying = (!m_playingTrackId.isEmpty() && t.id == m_playingTrackId);
        if (isPlaying)
            playingRow = i;

        const int num = (t.episodeNumber > 0) ? t.episodeNumber : (i + 1);
        QString prefix = isPlaying ? QStringLiteral("▶  ") : QStringLiteral("    ");
        if (multiDisc && t.seasonNumber > 0)
            prefix += QStringLiteral("D%1 · %2.  ").arg(t.seasonNumber).arg(num, 2, 10, QLatin1Char('0'));
        else
            prefix += QStringLiteral("%1.  ").arg(num, 2, 10, QLatin1Char('0'));

        QString label = prefix + t.name;
        if (!t.albumArtist.isEmpty() && t.albumArtist != m_musicCollection.albumArtist)
            label += QStringLiteral("  —  ") + t.albumArtist;
        if (t.runtimeTicks > 0)
            label += QStringLiteral("   ·   ") + formatDuration(t.runtimeSeconds());

        auto *rowItem = new QListWidgetItem(label);
        m_musicTrackList->addItem(rowItem);
    }

    if (playingRow >= 0) {
        const QSignalBlocker blocker(m_musicTrackList);
        m_musicTrackList->setCurrentRow(playingRow);
    }
}

void StageWindow::startMusicPlayback(const PlaybackSession &session, int volume) {
    m_playingTrackId = session.item.id;
    m_preMirrorIndex = 4;
    if (m_stack->currentIndex() != 3)
        m_stack->setCurrentIndex(4);

    updateMusicNowPlaying(session.item, QStringLiteral("Playing"));
    updateMusicVolume(volume, volume == 0);
    updateMusicProgress(0.0, session.item.runtimeSeconds());
    refreshMusicTrackListRows();

    m_mpv->setHttpAuthHeader(session.isLocalTest ? QString() : session.authHeader);
    m_mpv->setAudioOnly(true);
    m_mpv->setVolume(volume);
    m_mpv->loadMedia(session.streamUrl, session.startPositionSec, QVector<StreamTrack>{});
    setScreenInhibited(false);
}

void StageWindow::updateMusicNowPlaying(const MediaItem &track, const QString &statusText) {
    m_playingTrackId = track.id;
    m_musicNowTitleLabel->setText(track.name.isEmpty() ? QStringLiteral("Audio Track") : track.name);
    QStringList sub;
    if (!track.albumArtist.isEmpty())
        sub.append(track.albumArtist);
    if (!track.albumName.isEmpty())
        sub.append(track.albumName);
    else if (!m_musicCollection.name.isEmpty())
        sub.append(m_musicCollection.name);
    if (!track.mediaSummary.isEmpty())
        sub.append(track.mediaSummary);
    m_musicNowSubLabel->setText(sub.join(QStringLiteral(" · ")));
    m_musicStatePill->setText(statusText.isEmpty() ? QStringLiteral("Playing") : statusText);
    const bool isPaused = (statusText == QLatin1String("Paused"));
    m_musicPlayPauseBtn->setText(isPaused ? QStringLiteral(" Play") : QStringLiteral(" Pause"));
    m_musicPlayPauseBtn->setIcon(duoshared::transportIcon(isPaused ? QStringLiteral("play") : QStringLiteral("pause"),
                                                          18, QColor(224, 242, 254)));
}

void StageWindow::updateMusicProgress(double posSec, double durSec) {
    if (!m_musicSeekSlider)
        return;
    const int dur = std::max(0, static_cast<int>(durSec));
    if (m_musicSeekSlider->maximum() != dur)
        m_musicSeekSlider->setRange(0, dur);
    m_musicDurationLabel->setText(formatDuration(durSec));
    if (!m_musicSeekSlider->isSliderDown()) {
        m_musicSeekSlider->setValue(std::clamp(static_cast<int>(posSec), 0, dur));
        m_musicElapsedLabel->setText(formatDuration(posSec));
    }

    // Auto-highlight & scroll active synced lyric line
    if (!m_musicLyrics.isEmpty() && m_musicLyricsList && m_musicLyricsList->count() == m_musicLyrics.size()) {
        int active = -1;
        for (int i = 0; i < m_musicLyrics.size(); ++i) {
            if (m_musicLyrics[i].startSeconds >= 0.0 && m_musicLyrics[i].startSeconds <= posSec + 0.15)
                active = i;
        }
        if (active >= 0 && active != m_activeLyricRow) {
            m_activeLyricRow = active;
            const QSignalBlocker blocker(m_musicLyricsList);
            m_musicLyricsList->setCurrentRow(active);
            if (QListWidgetItem *it = m_musicLyricsList->item(active))
                m_musicLyricsList->scrollToItem(it, QAbstractItemView::PositionAtCenter);
        }
    }
}

void StageWindow::setMusicLyrics(const QString &trackId, const QVector<LyricLine> &lines) {
    if (!m_playingTrackId.isEmpty() && trackId != m_playingTrackId)
        return;
    m_lyricsTrackId = trackId;
    m_musicLyrics = lines;
    m_activeLyricRow = -1;
    if (m_musicLyricsList) {
        m_musicLyricsList->clear();
        for (const auto &ln : lines) {
            auto *it = new QListWidgetItem(ln.text);
            it->setTextAlignment(Qt::AlignHCenter | Qt::AlignVCenter);
            m_musicLyricsList->addItem(it);
        }
    }
    const bool hasLyrics = !lines.isEmpty();
    if (m_musicLyricsBtn) {
        m_musicLyricsBtn->setEnabled(hasLyrics);
        m_musicLyricsBtn->setText(hasLyrics ? QStringLiteral("♪ Lyrics (%1)").arg(lines.size())
                                            : QStringLiteral("♪ Lyrics"));
        if (!hasLyrics) {
            m_musicLyricsBtn->setChecked(false);
            if (m_musicRightStack)
                m_musicRightStack->setCurrentIndex(0);
        }
    }
}

void StageWindow::updateMusicCollectionFavorite(bool isFavorite) {
    m_musicCollection.isFavorite = isFavorite;
    if (m_musicFavBtn) {
        const QSignalBlocker blocker(m_musicFavBtn);
        m_musicFavBtn->setChecked(isFavorite);
        m_musicFavBtn->setText(isFavorite ? QStringLiteral("♥") : QStringLiteral("♡"));
    }
}

void StageWindow::updateMusicPaused(bool paused) {
    if (m_playingTrackId.isEmpty())
        return;
    m_musicPlayPauseBtn->setText(paused ? QStringLiteral(" Play") : QStringLiteral(" Pause"));
    m_musicPlayPauseBtn->setIcon(duoshared::transportIcon(paused ? QStringLiteral("play") : QStringLiteral("pause"),
                                                          18, QColor(224, 242, 254)));
    m_musicStatePill->setText(paused ? QStringLiteral("Paused") : QStringLiteral("Playing"));
}

void StageWindow::updateMusicVolume(int volume, bool muted) {
    m_syncingMusicUi = true;
    const int v = std::clamp(volume, 0, 100);
    m_musicVolSlider->setValue(v);
    m_musicVolLabel->setText(QStringLiteral("%1%").arg(v));
    m_musicMuteBtn->setText(muted || v == 0 ? QStringLiteral("🔇") : QStringLiteral("🔊"));
    m_syncingMusicUi = false;
}

void StageWindow::setMusicStopped() {
    m_playingTrackId.clear();
    m_musicNowTitleLabel->setText(QStringLiteral("Not playing — tap a song above"));
    m_musicNowSubLabel->clear();
    m_musicStatePill->setText(QStringLiteral("Stopped"));
    m_musicPlayPauseBtn->setText(QStringLiteral(" Play"));
    m_musicPlayPauseBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 18, QColor(224, 242, 254)));
    m_musicElapsedLabel->setText(QStringLiteral("00:00"));
    m_musicDurationLabel->setText(QStringLiteral("00:00"));
    m_musicSeekSlider->setRange(0, 0);
    m_musicSeekSlider->setValue(0);
    refreshMusicTrackListRows();
}

void StageWindow::startPlayback(const PlaybackSession &session,
                                const QString &hwdecMode,
                                int volume,
                                double subScale) {
    if (!session.item.id.isEmpty())
        m_currentItem = session.item;
    m_activePlaybackItemId = session.item.id;
    m_activeTrickplay = session.trickplay;
    if (!m_activeTrickplay.isValid())
        m_activeTrickplay = session.item.trickplay;
    m_trickplayTiles.clear();
    hideScrubPreview();
    setSkipSegment(QString());
    hideNextUpCountdown();
    m_stack->setCurrentIndex(2);
    m_mpv->setHttpAuthHeader(session.isLocalTest ? QString() : session.authHeader);
    m_mpv->setAudioOnly(false);
    m_mpv->setHwdec(hwdecMode);
    m_mpv->setVolume(volume);
    m_mpv->setSubScale(subScale);

    QVector<StreamTrack> extSubs;
    for (const auto &st : session.subtitleTracks) {
        if (st.isExternal && !st.deliveryUrl.isEmpty())
            extSubs.append(st);
    }

    m_mpv->loadMedia(session.streamUrl, session.startPositionSec, extSubs);
    setScreenInhibited(true);
}

void StageWindow::stopPlayback() {
    hideScrubPreview();
    setSkipSegment(QString());
    hideNextUpCountdown();
    m_mpv->stop();
    setScreenInhibited(false);
    if (m_stack && m_stack->currentIndex() == 2)
        m_stack->setCurrentIndex(0);
    if (!m_currentItem.id.isEmpty() && m_currentItem.id != QLatin1String("local-test"))
        showShowcaseItem(m_currentItem);
    else
        showWelcome(QStringLiteral("Playback stopped"));
}

void StageWindow::repositionVideoOverlays() {
    const int w = std::max(1, width());
    const int h = std::max(1, height());
    if (m_scrubHud && m_scrubHud->isVisible()) {
        const int x = std::max(16, (w - m_scrubHud->width()) / 2);
        const int y = std::max(24, h - m_scrubHud->height() - 68);
        m_scrubHud->move(x, y);
        m_scrubHud->raise();
    }
    if (m_skipSegmentBtn && m_skipSegmentBtn->isVisible()) {
        m_skipSegmentBtn->adjustSize();
        const int bw = std::max(176, m_skipSegmentBtn->width());
        const int bh = std::max(50, m_skipSegmentBtn->height());
        m_skipSegmentBtn->resize(bw, bh);
        m_skipSegmentBtn->move(std::max(16, w - bw - 34), std::max(24, h - bh - 34));
        m_skipSegmentBtn->raise();
    }
    if (m_nextUpCard && m_nextUpCard->isVisible()) {
        m_nextUpCard->adjustSize();
        const int cw = m_nextUpCard->width();
        const int ch = m_nextUpCard->height();
        m_nextUpCard->move(std::max(16, w - cw - 34), std::max(24, h - ch - 34));
        m_nextUpCard->raise();
    }
}

QPixmap StageWindow::extractTrickplayFrame(double targetSec) {
    if (!m_activeTrickplay.isValid() || m_activePlaybackItemId.isEmpty())
        return {};
    const int idx = std::clamp(
        static_cast<int>(std::floor(std::max(0.0, targetSec) * 1000.0 / m_activeTrickplay.intervalMs)),
        0, std::max(0, m_activeTrickplay.thumbnailCount - 1));
    const int perTile = std::max(1, m_activeTrickplay.tileWidth * m_activeTrickplay.tileHeight);
    const int tileIdx = idx / perTile;
    const int local = idx % perTile;
    const int col = local % m_activeTrickplay.tileWidth;
    const int row = local / m_activeTrickplay.tileWidth;
    const QString key = QStringLiteral("tp_%1_%2_%3")
                            .arg(m_activePlaybackItemId)
                            .arg(m_activeTrickplay.width)
                            .arg(tileIdx);
    const auto it = m_trickplayTiles.constFind(key);
    if (it == m_trickplayTiles.constEnd() || it->isNull()) {
        if (m_client) {
            m_client->requestTrickplayTile(m_activePlaybackItemId,
                                           m_activeTrickplay.mediaSourceId,
                                           m_activeTrickplay.width,
                                           tileIdx);
        }
        return {};
    }
    const int x = col * m_activeTrickplay.width;
    const int y = row * m_activeTrickplay.height;
    if (x + m_activeTrickplay.width > it->width() || y + m_activeTrickplay.height > it->height())
        return {};
    return it->copy(x, y, m_activeTrickplay.width, m_activeTrickplay.height);
}

void StageWindow::onTrickplayTileReady(const QString &cacheKey, const QPixmap &tile) {
    if (tile.isNull() || m_activePlaybackItemId.isEmpty())
        return;
    const QString expectedPrefix = QStringLiteral("tp_%1_").arg(m_activePlaybackItemId);
    if (!cacheKey.startsWith(expectedPrefix))
        return;
    m_trickplayTiles.insert(cacheKey, tile);
    if (m_scrubHud && m_scrubHud->isVisible()) {
        auto *hud = static_cast<ScrubPreviewOverlay *>(m_scrubHud);
        hud->setPreview(m_lastScrubTargetSec, m_lastScrubCurSec, m_lastScrubDurSec,
                        extractTrickplayFrame(m_lastScrubTargetSec));
        repositionVideoOverlays();
    }
}

void StageWindow::showScrubPreview(double targetSec, double curSec, double durSec) {
    auto *hud = static_cast<ScrubPreviewOverlay *>(m_scrubHud);
    if (!hud || !m_stack || m_stack->currentIndex() != 2)
        return;
    m_lastScrubTargetSec = targetSec;
    m_lastScrubCurSec = curSec;
    m_lastScrubDurSec = durSec;
    hud->setPreview(targetSec, curSec, durSec, extractTrickplayFrame(targetSec));
    hud->show();
    repositionVideoOverlays();
}

void StageWindow::hideScrubPreview() {
    if (m_scrubHud)
        m_scrubHud->hide();
}

void StageWindow::setSkipSegment(const QString &label) {
    if (!m_skipSegmentBtn)
        return;
    if (label.isEmpty() || !m_stack || m_stack->currentIndex() != 2) {
        m_skipSegmentBtn->hide();
        return;
    }
    m_skipSegmentBtn->setText(label);
    m_skipSegmentBtn->show();
    repositionVideoOverlays();
}

void StageWindow::showNextUpCountdown(const QString &title, int secondsRemaining, int totalSeconds) {
    if (!m_nextUpCard || !m_stack || m_stack->currentIndex() != 2)
        return;
    if (m_skipSegmentBtn)
        m_skipSegmentBtn->hide();
    const int rem = std::max(0, secondsRemaining);
    const int tot = std::max(1, totalSeconds);
    if (m_nextUpCountdownLabel)
        m_nextUpCountdownLabel->setText(QStringLiteral("NEXT UP  ·  STARTING IN %1s").arg(rem));
    if (m_nextUpTitleLabel)
        m_nextUpTitleLabel->setText(title.isEmpty() ? QStringLiteral("Next Episode") : title);
    if (m_nextUpProgressBar) {
        m_nextUpProgressBar->setRange(0, tot * 10);
        m_nextUpProgressBar->setValue(std::clamp(rem * 10, 0, tot * 10));
    }
    m_nextUpCard->show();
    repositionVideoOverlays();
}

void StageWindow::hideNextUpCountdown() {
    if (m_nextUpCard)
        m_nextUpCard->hide();
}

void StageWindow::onImageReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedPosterKey) {
        m_gotPoster = true;
        m_posterLabel->setText(QString());
        m_posterLabel->setPixmap(roundedPoster(pixmap, m_posterLabel->size(), 12));
    } else if (!m_gotPoster && !m_fallbackPosterKey.isEmpty() && cacheKey == m_fallbackPosterKey) {
        m_posterLabel->setText(QString());
        m_posterLabel->setPixmap(roundedPoster(pixmap, m_posterLabel->size(), 12));
    } else if (cacheKey == m_expectedBackdropKey) {
        m_gotBackdrop = true;
        m_showcasePage->setBackdrop(pixmap);
    } else if (!m_gotBackdrop && !m_fallbackBackdropKey.isEmpty() && cacheKey == m_fallbackBackdropKey) {
        m_showcasePage->setBackdrop(pixmap);
    }

    if (m_musicArtLabel) {
        if (cacheKey == m_expectedMusicArtKey) {
            m_gotMusicArt = true;
            m_musicArtLabel->setText(QString());
            m_musicArtLabel->setPixmap(roundedPoster(pixmap, m_musicArtLabel->size(), 14));
        } else if (!m_gotMusicArt && !m_fallbackMusicArtKey.isEmpty() && cacheKey == m_fallbackMusicArtKey) {
            m_musicArtLabel->setText(QString());
            m_musicArtLabel->setPixmap(roundedPoster(pixmap, m_musicArtLabel->size(), 14));
        }
    }
}

QPixmap StageWindow::roundedPoster(const QPixmap &src, const QSize &targetSize, int radius) {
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

void StageWindow::setScreenInhibited(bool inhibit) {
    if (inhibit == m_inhibited)
        return;
    QDBusInterface iface(QStringLiteral("org.freedesktop.ScreenSaver"),
                         QStringLiteral("/ScreenSaver"),
                         QStringLiteral("org.freedesktop.ScreenSaver"),
                         QDBusConnection::sessionBus());
    if (!iface.isValid())
        return;

    if (inhibit) {
        QDBusReply<unsigned int> reply = iface.call(QStringLiteral("Inhibit"),
                                                    QStringLiteral("DuoFin"),
                                                    QStringLiteral("Video playback"));
        if (reply.isValid()) {
            m_inhibitCookie = reply.value();
            m_inhibited = true;
        }
    } else {
        if (m_inhibitCookie != 0)
            iface.asyncCall(QStringLiteral("UnInhibit"), m_inhibitCookie);
        m_inhibitCookie = 0;
        m_inhibited = false;
    }
}

bool StageWindow::ensureTopDisplayBrightnessBus() {
    if (!m_topDisplayDbusPath.isEmpty())
        return true;

    QDBusInterface rootProps(QStringLiteral("org.kde.Solid.PowerManagement"),
                             QStringLiteral("/org/kde/ScreenBrightness"),
                             QStringLiteral("org.freedesktop.DBus.Properties"),
                             QDBusConnection::sessionBus());
    if (!rootProps.isValid())
        return false;

    QDBusReply<QDBusVariant> namesReply =
        rootProps.call(QStringLiteral("Get"),
                       QStringLiteral("org.kde.ScreenBrightness"),
                       QStringLiteral("DisplaysDBusNames"));
    if (!namesReply.isValid())
        return false;

    const QStringList names = namesReply.value().variant().toStringList();
    for (const QString &name : names) {
        const QString path = QStringLiteral("/org/kde/ScreenBrightness/%1").arg(name);
        QDBusInterface dispProps(QStringLiteral("org.kde.Solid.PowerManagement"),
                                 path,
                                 QStringLiteral("org.freedesktop.DBus.Properties"),
                                 QDBusConnection::sessionBus());
        if (!dispProps.isValid())
            continue;
        QDBusReply<QDBusVariant> internalRep =
            dispProps.call(QStringLiteral("Get"),
                           QStringLiteral("org.kde.ScreenBrightness.Display"),
                           QStringLiteral("IsInternal"));
        QDBusReply<QDBusVariant> labelRep =
            dispProps.call(QStringLiteral("Get"),
                           QStringLiteral("org.kde.ScreenBrightness.Display"),
                           QStringLiteral("Label"));
        const bool isInternal = internalRep.isValid() && internalRep.value().variant().toBool();
        const QString label = labelRep.isValid() ? labelRep.value().variant().toString() : QString();
        // Strictly target ONLY the built-in top panel (DSI-1), never DP-1 ("Bottom Screen")!
        if (isInternal && label != QLatin1String("Bottom Screen")) {
            QDBusReply<QDBusVariant> maxRep =
                dispProps.call(QStringLiteral("Get"),
                               QStringLiteral("org.kde.ScreenBrightness.Display"),
                               QStringLiteral("MaxBrightness"));
            const int maxB = maxRep.isValid() ? maxRep.value().variant().toInt() : 10000;
            m_topDisplayDbusPath = path;
            m_topDisplayMaxBright = (maxB > 0) ? maxB : 10000;
            return true;
        }
    }
    return false;
}

int StageWindow::readTopScreenBrightnessPct() {
    if (ensureTopDisplayBrightnessBus()) {
        QDBusInterface dispProps(QStringLiteral("org.kde.Solid.PowerManagement"),
                                 m_topDisplayDbusPath,
                                 QStringLiteral("org.freedesktop.DBus.Properties"),
                                 QDBusConnection::sessionBus());
        QDBusReply<QDBusVariant> curRep =
            dispProps.call(QStringLiteral("Get"),
                           QStringLiteral("org.kde.ScreenBrightness.Display"),
                           QStringLiteral("Brightness"));
        if (curRep.isValid() && m_topDisplayMaxBright > 0) {
            const int cur = curRep.value().variant().toInt();
            return std::clamp(static_cast<int>(std::lround(cur * 100.0 / m_topDisplayMaxBright)), 0, 100);
        }
    }
    QFile curF(QStringLiteral("/sys/class/backlight/backlight/brightness"));
    QFile maxF(QStringLiteral("/sys/class/backlight/backlight/max_brightness"));
    if (curF.open(QIODevice::ReadOnly) && maxF.open(QIODevice::ReadOnly)) {
        const int cur = QString::fromUtf8(curF.readAll()).trimmed().toInt();
        const int maxB = QString::fromUtf8(maxF.readAll()).trimmed().toInt();
        if (maxB > 0)
            return std::clamp(static_cast<int>(std::lround(cur * 100.0 / maxB)), 0, 100);
    }
    return 70;
}

void StageWindow::setTopScreenBrightnessPct(int pct) {
    const int clamped = std::clamp(pct, 5, 100);
    if (clamped == m_lastAppliedBrightPct)
        return;
    m_lastAppliedBrightPct = clamped;
    if (!ensureTopDisplayBrightnessBus())
        return;
    const int target = std::clamp(static_cast<int>(std::lround(clamped * m_topDisplayMaxBright / 100.0)),
                                  std::max(1, m_topDisplayMaxBright / 20),
                                  m_topDisplayMaxBright);
    QDBusInterface disp(QStringLiteral("org.kde.Solid.PowerManagement"),
                        m_topDisplayDbusPath,
                        QStringLiteral("org.kde.ScreenBrightness.Display"),
                        QDBusConnection::sessionBus());
    if (disp.isValid()) {
        // flags = 1u (SuppressIndicator) so Plasma's center OSD does not fight our sleek side HUD
        disp.asyncCall(QStringLiteral("SetBrightness"), static_cast<int>(target), static_cast<uint>(1u));
    }
}

void StageWindow::showGestureHud(const QString &iconText, const QString &labelText, int pct, bool leftSide, bool muted) {
    auto *hud = static_cast<GestureOverlayWidget *>(m_gestureHud);
    if (!hud)
        return;
    hud->setState(iconText, labelText, pct, muted);
    const int w = std::max(1, width());
    const int h = std::max(1, height());
    const int x = leftSide ? 42 : (w - hud->width() - 42);
    const int y = std::max(24, (h - hud->height()) / 2);
    hud->move(x, y);
    hud->show();
    hud->raise();
    if (m_gestureHideTimer)
        m_gestureHideTimer->start(950);
}

bool StageWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_mpv && m_stack && m_stack->currentIndex() == 2) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                m_gestureTracking = true;
                m_gestureMode = GestureMode::None;
                m_gestureStartPos = me->position();
                m_lastAppliedBrightPct = -1;
                return true;
            }
        } else if (event->type() == QEvent::MouseMove && m_gestureTracking) {
            auto *me = static_cast<QMouseEvent *>(event);
            const qreal dx = me->position().x() - m_gestureStartPos.x();
            const qreal dy = m_gestureStartPos.y() - me->position().y(); // positive = swipe UP
            if (m_gestureMode == GestureMode::None) {
                if (std::abs(dy) >= 14.0 && std::abs(dy) > std::abs(dx) * 1.25) {
                    const qreal ratioX = m_mpv->width() > 0 ? (m_gestureStartPos.x() / m_mpv->width()) : 0.5;
                    if (ratioX < 0.45) {
                        m_gestureMode = GestureMode::Volume;
                        m_gestureStartVol = m_mpv->volume();
                    } else if (ratioX > 0.55) {
                        m_gestureMode = GestureMode::Brightness;
                        m_gestureStartBrightPct = readTopScreenBrightnessPct();
                    }
                }
            }

            if (m_gestureMode == GestureMode::Volume) {
                const qreal span = std::max<qreal>(160.0, m_mpv->height() * 0.55);
                const int nextVol = std::clamp(
                    m_gestureStartVol + static_cast<int>(std::lround((dy / span) * 100.0)),
                    0, 100);
                m_mpv->setVolume(nextVol);
                Q_EMIT musicVolumeRequested(nextVol);
                showGestureHud(nextVol == 0 ? QStringLiteral("🔇") : QStringLiteral("🔊"),
                               QStringLiteral("Volume"),
                               nextVol,
                               true,
                               nextVol == 0);
                return true;
            } else if (m_gestureMode == GestureMode::Brightness) {
                const qreal span = std::max<qreal>(160.0, m_mpv->height() * 0.55);
                const int nextPct = std::clamp(
                    m_gestureStartBrightPct + static_cast<int>(std::lround((dy / span) * 100.0)),
                    5, 100);
                setTopScreenBrightnessPct(nextPct);
                showGestureHud(QStringLiteral("☀"), QStringLiteral("Bright"), nextPct, false, false);
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease && m_gestureTracking) {
            m_gestureTracking = false;
            m_gestureMode = GestureMode::None;
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void StageWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    repositionVideoOverlays();
}

void StageWindow::closeEvent(QCloseEvent *event) {
    setScreenInhibited(false);
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

} // namespace duofin
