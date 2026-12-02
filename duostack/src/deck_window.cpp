#include "deck_window.h"
#include "config.h"
#include "duo_haptics.h"
#include "duo_osk.h"
#include "duo_theme.h"
#include "jellyfin_client.h"
#include "mpv_widget.h"
#include "stage_window.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QEasingCurve>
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
#include <QMessageBox>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRandomGenerator>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <unistd.h>

namespace duofin {

namespace {

constexpr int kListThumbW = 46;
constexpr int kListThumbH = 66;
constexpr int kCompactThumbW = 32;
constexpr int kCompactThumbH = 44;
constexpr int kCardThumbW = 104;
constexpr int kCardThumbH = 130;
constexpr int kCardGridW = 142;
constexpr int kCardGridH = 186;

QString normalizeViewMode(const QString &mode) {
    if (mode == QLatin1String("cards") || mode == QLatin1String("list") || mode == QLatin1String("compact"))
        return mode;
    return QStringLiteral("compact");
}

int musicSubTabIndex(const QString &key) {
    if (key == QLatin1String("albums"))
        return 1;
    if (key == QLatin1String("playlists"))
        return 2;
    return 0;
}

QString musicSubTabKey(int idx) {
    if (idx == 1)
        return QStringLiteral("albums");
    if (idx == 2)
        return QStringLiteral("playlists");
    return QStringLiteral("library");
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
    return (mode == QLatin1String("cards")) ? 200 : 160;
}

void configureTouchScroller(QWidget *viewport) {
    if (!viewport)
        return;
    QScroller::grabGesture(viewport, QScroller::LeftMouseButtonGesture);
    QScroller *scroller = QScroller::scroller(viewport);
    QScrollerProperties sp = scroller->scrollerProperties();
    sp.setScrollMetric(QScrollerProperties::DragStartDistance, 0.002);
    sp.setScrollMetric(QScrollerProperties::MousePressEventDelay, 0.15);
    sp.setScrollMetric(QScrollerProperties::AxisLockThreshold, 0.85);
    sp.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    sp.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    sp.setScrollMetric(QScrollerProperties::OvershootDragDistanceFactor, 0.0);
    sp.setScrollMetric(QScrollerProperties::OvershootScrollDistanceFactor, 0.0);
    sp.setScrollMetric(QScrollerProperties::DecelerationFactor, 0.22);
    sp.setScrollMetric(QScrollerProperties::MaximumVelocity, 0.85);
    sp.setScrollMetric(QScrollerProperties::FrameRate, QScrollerProperties::Fps60);
    scroller->setScrollerProperties(sp);
}

class TouchScrollBarFilter final : public QObject {
public:
    explicit TouchScrollBarFilter(QScrollBar *bar, QWidget *viewport = nullptr)
        : QObject(bar), m_bar(bar), m_viewport(viewport) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched != m_bar || !m_bar || m_bar->maximum() <= m_bar->minimum())
            return QObject::eventFilter(watched, event);

        auto valueFromY = [this](double y) -> int {
            const int h = std::max(1, m_bar->height());
            const int pad = 18;
            const double span = std::max(1.0, static_cast<double>(h - pad * 2));
            const double ratio = std::clamp((y - pad) / span, 0.0, 1.0);
            return m_bar->minimum() +
                   static_cast<int>(std::lround(ratio * (m_bar->maximum() - m_bar->minimum())));
        };

        auto beginScrub = [this, &valueFromY](double y) {
            if (m_viewport) {
                if (QScroller *sc = QScroller::scroller(m_viewport))
                    sc->stop();
            }
            const int val = valueFromY(y);
            m_scrubbing = true;
            m_bar->setSliderDown(true);
            Q_EMIT m_bar->sliderPressed();
            m_bar->setValue(val);
            Q_EMIT m_bar->sliderMoved(val);
        };

        auto moveScrub = [this, &valueFromY](double y) {
            const int val = valueFromY(y);
            m_bar->setValue(val);
            Q_EMIT m_bar->sliderMoved(val);
        };

        auto endScrub = [this, &valueFromY](double y, bool updateVal) {
            if (updateVal)
                m_bar->setValue(valueFromY(y));
            m_scrubbing = false;
            m_bar->setSliderDown(false);
            Q_EMIT m_bar->sliderReleased();
        };

        // Rely on Qt Wayland's synthesized mouse events (matching TouchSlider and
        // QScroller::LeftMouseButtonGesture) instead of WA_AcceptTouchEvents, which
        // interferes with sibling viewport touch scrolling on Qt6 Wayland.
        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                beginScrub(me->position().y());
                return true;
            }
            break;
        }
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (m_scrubbing && (me->buttons() & Qt::LeftButton)) {
                moveScrub(me->position().y());
                return true;
            }
            break;
        }
        case QEvent::MouseButtonRelease: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (m_scrubbing && me->button() == Qt::LeftButton) {
                endScrub(me->position().y(), true);
                return true;
            }
            break;
        }
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QScrollBar *m_bar = nullptr;
    QWidget *m_viewport = nullptr;
    bool m_scrubbing = false;
};

void enableTouchScroll(QAbstractItemView *view) {
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setAutoScroll(false);
    view->setDragEnabled(false);
    view->setTextElideMode(Qt::ElideRight);
    if (auto *vsb = view->verticalScrollBar()) {
        vsb->setSingleStep(28);
        vsb->installEventFilter(new TouchScrollBarFilter(vsb, view->viewport()));
    }
    configureTouchScroller(view->viewport());
}

void enableTouchScroll(QScrollArea *area) {
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (auto *vsb = area->verticalScrollBar()) {
        vsb->setSingleStep(28);
        vsb->installEventFilter(new TouchScrollBarFilter(vsb, area->viewport()));
    }
    configureTouchScroller(area->viewport());
}

void enableTouchCombo(QComboBox *cb) {
    if (!cb || !cb->view())
        return;
    cb->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    cb->view()->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    cb->view()->setAutoScroll(false);
    cb->view()->setDragEnabled(false);
    configureTouchScroller(cb->view()->viewport());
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
    if (item.isFavorite)
        badges.append(QStringLiteral("♥"));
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
    if (item.isFavorite)
        parts.append(QStringLiteral("♥"));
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

AlphabetScrollOverlay::AlphabetScrollOverlay(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFixedSize(96, 98);
    hide();

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(1000);

    m_fadeAnim = new QPropertyAnimation(this, "overlayOpacity", this);
    m_fadeAnim->setDuration(220);
    m_fadeAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_fadeAnim, &QPropertyAnimation::finished, this, [this]() {
        if (m_opacity <= 0.01)
            hide();
    });
    connect(m_hideTimer, &QTimer::timeout, this, [this]() {
        m_fadeAnim->stop();
        m_fadeAnim->setStartValue(m_opacity);
        m_fadeAnim->setEndValue(0.0);
        m_fadeAnim->start();
    });
}

void AlphabetScrollOverlay::setOverlayOpacity(qreal opacity) {
    m_opacity = std::clamp(opacity, 0.0, 1.0);
    update();
}

void AlphabetScrollOverlay::showLetter(const QString &letter,
                                       const QString &posText,
                                       double scrollRatio,
                                       bool keepVisible) {
    if (letter.isEmpty() || !parentWidget())
        return;
    const bool letterChanged = (letter != m_letter);
    m_letter = letter;
    m_posText = posText;
    if (letterChanged)
        duoshared::DuoHaptics::instance().playTick();

    const QWidget *pw = parentWidget();
    int sbW = 0;
    if (auto *area = qobject_cast<const QAbstractScrollArea *>(pw)) {
        if (const QScrollBar *vsb = area->verticalScrollBar(); vsb && vsb->isVisible())
            sbW = vsb->width() + 6;
    }
    // Offset well clear of a right-hand thumb dragging the vertical scrollbar
    const int marginX = 36;
    const int marginY = 12;
    const int x = std::max(14, pw->width() - sbW - width() - marginX);
    const int usableH = std::max(0, pw->height() - height() - marginY * 2);
    const int y = marginY + static_cast<int>(std::lround(std::clamp(scrollRatio, 0.0, 1.0) * usableH));
    move(x, y);

    m_fadeAnim->stop();
    m_opacity = 1.0;
    if (!isVisible())
        show();
    raise();
    update();
    if (keepVisible)
        m_hideTimer->stop();
    else
        m_hideTimer->start();
}

void AlphabetScrollOverlay::scheduleHide() {
    if (isVisible() && m_hideTimer)
        m_hideTimer->start();
}

void AlphabetScrollOverlay::hideImmediate() {
    if (m_hideTimer)
        m_hideTimer->stop();
    if (m_fadeAnim)
        m_fadeAnim->stop();
    m_opacity = 0.0;
    m_letter.clear();
    hide();
}

void AlphabetScrollOverlay::paintEvent(QPaintEvent *) {
    if (m_opacity <= 0.01 || m_letter.isEmpty())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setOpacity(m_opacity);

    const QRectF card(2.0, 2.0, width() - 4.0, height() - 4.0);
    QPainterPath path;
    path.addRoundedRect(card, 18.0, 18.0);

    // High-contrast frosted AMOLED card with bright cyan accent ring
    p.fillPath(path, QColor(8, 12, 22, 240));
    p.setPen(QPen(QColor(56, 189, 248, 240), 2.5));
    p.drawPath(path);

    // Prominent uppercase letter / CJK character
    QFont lf = font();
    lf.setPixelSize(42);
    lf.setBold(true);
    p.setFont(lf);
    p.setPen(QColor(248, 250, 252));
    p.drawText(QRectF(4.0, 8.0, width() - 8.0, 58.0), Qt::AlignCenter, m_letter);

    // Subtle collection index readout underneath
    if (!m_posText.isEmpty()) {
        QFont pf = font();
        pf.setPixelSize(12);
        pf.setBold(true);
        p.setFont(pf);
        p.setPen(QColor(148, 163, 184));
        p.drawText(QRectF(4.0, 66.0, width() - 8.0, 22.0), Qt::AlignCenter, m_posText);
    }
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

    m_holdTimer = new QTimer(this);
    m_holdTimer->setInterval(25);
    connect(m_holdTimer, &QTimer::timeout, this, [this]() {
        if (!m_holding) {
            m_holdTimer->stop();
            return;
        }
        const qint64 ms = m_holdElapsed.elapsed();
        const int pct = std::clamp(static_cast<int>((ms * 1000LL) / 2000LL), 0, 1000);
        if (m_unlockBar) {
            m_unlockBar->setValue(pct);
            m_unlockBar->show();
        }
        const double rem = std::max(0.0, (2000.0 - static_cast<double>(ms)) / 1000.0);
        if (m_hintLabel)
            m_hintLabel->setText(QStringLiteral("Holding… %1s").arg(rem, 0, 'f', 1));
        if (ms >= 2000) {
            cancelHold();
            duoshared::DuoHaptics::instance().playConfirm();
            Q_EMIT wakeRequested();
        }
    });

    auto *lay = new QVBoxLayout(this);
    lay->setAlignment(Qt::AlignCenter);
    lay->setSpacing(10);
    lay->setContentsMargins(48, 28, 48, 28);

    m_clockLabel = new QLabel(QStringLiteral("--:--"), this);
    m_clockLabel->setAlignment(Qt::AlignCenter);
    m_clockLabel->setStyleSheet(QStringLiteral("font-size: 46px; font-weight: 700; color: #364152; background: transparent;"));

    m_mediaPrimaryLabel = new QLabel(this);
    m_mediaPrimaryLabel->setAlignment(Qt::AlignCenter);
    m_mediaPrimaryLabel->setWordWrap(true);
    m_mediaPrimaryLabel->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700; color: #475569; background: transparent;"));
    m_mediaPrimaryLabel->hide();

    m_mediaSecondaryLabel = new QLabel(this);
    m_mediaSecondaryLabel->setAlignment(Qt::AlignCenter);
    m_mediaSecondaryLabel->setWordWrap(true);
    m_mediaSecondaryLabel->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600; color: #3B4758; background: transparent;"));
    m_mediaSecondaryLabel->hide();

    m_mediaTertiaryLabel = new QLabel(this);
    m_mediaTertiaryLabel->setAlignment(Qt::AlignCenter);
    m_mediaTertiaryLabel->setWordWrap(true);
    m_mediaTertiaryLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #2E3949; background: transparent;"));
    m_mediaTertiaryLabel->hide();

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 1000);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedSize(420, 8);
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #10141C; border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: #1D4E6E; border-radius: 4px; }"));

    m_progressText = new QLabel(QStringLiteral("00:00 / 00:00"), this);
    m_progressText->setAlignment(Qt::AlignCenter);
    m_progressText->setStyleSheet(QStringLiteral("font-size: 15px; color: #364152; background: transparent;"));

    m_unlockBar = new QProgressBar(this);
    m_unlockBar->setRange(0, 1000);
    m_unlockBar->setValue(0);
    m_unlockBar->setTextVisible(false);
    m_unlockBar->setFixedSize(240, 6);
    m_unlockBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #0D1117; border-radius: 3px; border: none; }"
        "QProgressBar::chunk { background-color: #38BDF8; border-radius: 3px; }"));
    m_unlockBar->hide();

    m_hintLabel = new QLabel(QStringLiteral("Hold to wake"), this);
    m_hintLabel->setAlignment(Qt::AlignCenter);
    m_hintLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #263040; margin-top: 8px; background: transparent;"));

    lay->addWidget(m_clockLabel);
    lay->addWidget(m_mediaPrimaryLabel);
    lay->addWidget(m_mediaSecondaryLabel);
    lay->addWidget(m_mediaTertiaryLabel);
    lay->addWidget(m_progressBar, 0, Qt::AlignCenter);
    lay->addWidget(m_progressText);
    lay->addWidget(m_unlockBar, 0, Qt::AlignCenter);
    lay->addWidget(m_hintLabel);
    hide();
}

void CinemaDimOverlay::setHoldToUnlock(bool enabled) {
    m_holdToUnlock = enabled;
    cancelHold();
    if (m_hintLabel) {
        m_hintLabel->setText(enabled ? QStringLiteral("Hold to wake")
                                     : QStringLiteral("Tap to wake"));
    }
}

void CinemaDimOverlay::setMediaDetails(const QString &primaryLine,
                                       const QString &secondaryLine,
                                       const QString &tertiaryLine,
                                       bool showDetails) {
    m_showDetails = showDetails;
    if (m_mediaPrimaryLabel) {
        m_mediaPrimaryLabel->setText(primaryLine);
        m_mediaPrimaryLabel->setVisible(showDetails && !primaryLine.isEmpty());
    }
    if (m_mediaSecondaryLabel) {
        m_mediaSecondaryLabel->setText(secondaryLine);
        m_mediaSecondaryLabel->setVisible(showDetails && !secondaryLine.isEmpty());
    }
    if (m_mediaTertiaryLabel) {
        m_mediaTertiaryLabel->setText(tertiaryLine);
        m_mediaTertiaryLabel->setVisible(showDetails && !tertiaryLine.isEmpty());
    }
}

void CinemaDimOverlay::cancelHold() {
    m_holding = false;
    if (m_holdTimer)
        m_holdTimer->stop();
    if (m_unlockBar) {
        m_unlockBar->setValue(0);
        m_unlockBar->hide();
    }
    if (m_hintLabel) {
        m_hintLabel->setText(m_holdToUnlock ? QStringLiteral("Hold to wake")
                                            : QStringLiteral("Tap to wake"));
    }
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
    cancelHold();
    if (m_clockLabel)
        m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    if (m_clockTimer)
        m_clockTimer->start();
    QWidget::showEvent(event);
}

void CinemaDimOverlay::hideEvent(QHideEvent *event) {
    cancelHold();
    if (m_clockTimer)
        m_clockTimer->stop();
    QWidget::hideEvent(event);
}

void CinemaDimOverlay::mousePressEvent(QMouseEvent *event) {
    event->accept();
    if (!m_holdToUnlock) {
        Q_EMIT wakeRequested();
        return;
    }
    m_holding = true;
    m_holdElapsed.restart();
    if (m_unlockBar) {
        m_unlockBar->setValue(0);
        m_unlockBar->show();
    }
    if (m_hintLabel)
        m_hintLabel->setText(QStringLiteral("Holding… 2.0s"));
    if (m_holdTimer)
        m_holdTimer->start();
}

void CinemaDimOverlay::mouseReleaseEvent(QMouseEvent *event) {
    event->accept();
    if (m_holding)
        cancelHold();
}

void CinemaDimOverlay::keyPressEvent(QKeyEvent *event) {
    event->accept();
    cancelHold();
    Q_EMIT wakeRequested();
}

DeckWindow::~DeckWindow() {
    restoreBottomBacklight();
    const QString keepPath = audioKeepAwakePidPath();
    if (!keepPath.isEmpty())
        QFile::remove(keepPath);
}

DeckWindow::DeckWindow(JellyfinClient *client, StageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DeckRoot"));
    setWindowTitle(QStringLiteral("DuoFin Deck"));
    m_cfg = m_client ? m_client->config() : ConfigStore::load();
    m_curSubScale = m_cfg.subtitleScale;
    m_musicSubSection = musicSubTabIndex(m_cfg.musicSubTab);
    duoshared::DuoHaptics::instance().setEnabled(m_cfg.hapticsEnabled);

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

    m_nextUpTimer = new QTimer(this);
    m_nextUpTimer->setInterval(1000);
    connect(m_nextUpTimer, &QTimer::timeout, this, [this]() {
        if (m_nextUpTargetItem.id.isEmpty()) {
            cancelNextUpCountdown();
            return;
        }
        --m_nextUpCountdownSec;
        if (m_nextUpCountdownSec <= 0) {
            const MediaItem nextEp = m_nextUpTargetItem;
            cancelNextUpCountdown();
            playBrowseItem(nextEp, -1, 0.0);
        } else if (m_stage) {
            m_stage->showNextUpCountdown(m_nextUpTargetItem.displayTitle(), m_nextUpCountdownSec, 5);
        }
    });

    m_oskWatcher = new duoshared::DuoOskWatcher(this);
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskUiState();
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (auto *le = qobject_cast<QLineEdit *>(now)) {
            if (m_rootStack && m_rootStack->isAncestorOf(le))
                m_activeInput = le;
        }
    });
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
        connect(m_client, &JellyfinClient::playbackStoppedReported, this, &DeckWindow::onPlaybackStoppedReported);
        connect(m_client, &JellyfinClient::mediaSegmentsLoaded, this, &DeckWindow::onMediaSegmentsLoaded);
        connect(m_client, &JellyfinClient::lyricsLoaded, this, &DeckWindow::onLyricsLoaded);
        connect(m_client, &JellyfinClient::instantMixLoaded, this, &DeckWindow::onInstantMixLoaded);
        connect(m_client, &JellyfinClient::similarItemsLoaded, this, &DeckWindow::onSimilarItemsLoaded);
        connect(m_client, &JellyfinClient::itemUserDataUpdated, this, &DeckWindow::onItemUserDataUpdated);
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

    if (m_stage) {
        connect(m_stage, &StageWindow::musicTrackSelected, this, [this](int idx) {
            if (idx >= 0 && idx < m_viewedMusicTracks.size())
                playMusicTrackFromQueue(m_viewedMusicTracks, idx);
        });
        connect(m_stage, &StageWindow::musicPlayAllRequested, this, [this](bool shuffle) {
            if (m_viewedMusicTracks.isEmpty())
                return;
            QVector<MediaItem> q = m_viewedMusicTracks;
            if (shuffle && q.size() > 1) {
                for (int i = q.size() - 1; i > 0; --i) {
                    const int j = QRandomGenerator::global()->bounded(i + 1);
                    std::swap(q[i], q[j]);
                }
            }
            playMusicTrackFromQueue(q, 0);
        });
        connect(m_stage, &StageWindow::musicPrevRequested, this, [this]() { playMusicOffset(-1); });
        connect(m_stage, &StageWindow::musicPlayPauseRequested, this, [this]() {
            if (m_isMusicPlayback && m_hasActiveSession && m_stage && m_stage->mpvWidget()) {
                m_stage->mpvWidget()->togglePause();
            } else if (!m_viewedMusicTracks.isEmpty()) {
                playMusicTrackFromQueue(m_viewedMusicTracks, 0);
            }
        });
        connect(m_stage, &StageWindow::musicNextRequested, this, [this]() { playMusicOffset(1); });
        connect(m_stage, &StageWindow::musicStopRequested, this, &DeckWindow::stopMusicPlayback);
        connect(m_stage, &StageWindow::musicSeekRequested, this, [this](double sec) {
            if (m_isMusicPlayback && m_stage && m_stage->mpvWidget())
                m_stage->mpvWidget()->seekAbsolute(sec);
        });
        connect(m_stage, &StageWindow::musicVolumeRequested, this, [this](int vol) {
            m_cfg.defaultVolume = std::clamp(vol, 0, 100);
            if (m_stage && m_stage->mpvWidget())
                m_stage->mpvWidget()->setVolume(m_cfg.defaultVolume);
        });
        connect(m_stage, &StageWindow::musicMuteToggled, this, [this]() {
            if (!m_stage || !m_stage->mpvWidget())
                return;
            if (!m_muted) {
                m_preMuteVol = std::max(10, m_cfg.defaultVolume);
                m_muted = true;
                m_stage->mpvWidget()->setVolume(0);
                m_stage->updateMusicVolume(0, true);
            } else {
                m_muted = false;
                m_stage->mpvWidget()->setVolume(m_preMuteVol);
                m_stage->updateMusicVolume(m_preMuteVol, false);
            }
        });
        connect(m_stage, &StageWindow::musicBackgroundPlayRequested, this, &DeckWindow::promptBackgroundMusicPlay);
        connect(m_stage, &StageWindow::musicCinemaDimRequested, this, &DeckWindow::activateCinemaDim);
        connect(m_stage, &StageWindow::musicInstantMixRequested, this, [this]() {
            QString seedId = m_viewedMusicCollection.id;
            QString seedName = m_viewedMusicCollection.name;
            if (m_isMusicPlayback && m_musicQueueIndex >= 0 && m_musicQueueIndex < m_musicQueue.size()) {
                seedId = m_musicQueue[m_musicQueueIndex].id;
                seedName = m_musicQueue[m_musicQueueIndex].name;
            }
            if (m_client && !seedId.isEmpty()) {
                m_pendingMixTitle = seedName;
                m_client->fetchInstantMix(seedId, 50);
            }
        });
        connect(m_stage, &StageWindow::musicFavoriteToggled, this, [this](bool fav) {
            if (m_client && !m_viewedMusicCollection.id.isEmpty()) {
                syncItemUserDataLocally(m_viewedMusicCollection.id, false, fav, false, true);
                m_client->setItemFavorite(m_viewedMusicCollection.id, fav);
            }
        });
        connect(m_stage, &StageWindow::skipSegmentRequested, this, &DeckWindow::skipActiveSegment);
        connect(m_stage, &StageWindow::nextUpPlayNowRequested, this, [this]() {
            if (m_nextUpTargetItem.id.isEmpty())
                return;
            const MediaItem nextEp = m_nextUpTargetItem;
            cancelNextUpCountdown();
            playBrowseItem(nextEp, -1, 0.0);
        });
        connect(m_stage, &StageWindow::nextUpCancelRequested, this, [this]() {
            cancelNextUpCountdown();
            shutdownPlayback();
        });
    }
}

void DeckWindow::buildUi() {
    m_rootLay = new QVBoxLayout(this);
    m_rootLay->setContentsMargins(0, 0, 0, 0);

    m_rootStack = new QStackedWidget(this);
    m_rootLay->addWidget(m_rootStack, 1);

    // Lightweight AMOLED backdrop shown on DP-1 while the interactive Deck is docked on DSI-1 for OSK typing
    m_oskPlaceholder = new QWidget(this);
    m_oskPlaceholder->setObjectName(QStringLiteral("PageContainer"));
    auto *phLay = new QVBoxLayout(m_oskPlaceholder);
    phLay->setContentsMargins(20, 14, 20, 14);
    phLay->setSpacing(10);
    auto *phTopRow = new QHBoxLayout();
    auto *phLbl = new QLabel(QStringLiteral("⌨ DuoFin"), m_oskPlaceholder);
    phLbl->setObjectName(QStringLiteral("AccentText"));
    phLbl->setWordWrap(true);
    auto *phHideBtn = new QPushButton(QStringLiteral("Hide ⌨"), m_oskPlaceholder);
    phHideBtn->setObjectName(QStringLiteral("PrimaryButton"));
    phHideBtn->setMinimumSize(112, 42);
    connect(phHideBtn, &QPushButton::clicked, this, []() {
        duoshared::DuoOskWatcher::hideOsk();
    });
    phTopRow->addWidget(phLbl, 1);
    phTopRow->addWidget(phHideBtn);
    phLay->addLayout(phTopRow);
    phLay->addStretch(1);
    m_oskPlaceholder->hide();
    m_rootLay->addWidget(m_oskPlaceholder, 1);

    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createBrowsePage());
    m_rootStack->addWidget(createPlaybackPage());

    m_dimOverlay = new CinemaDimOverlay(this);
    m_dimOverlay->setHoldToUnlock(m_cfg.cinemaDimHoldToUnlock);
    connect(m_dimOverlay, &CinemaDimOverlay::wakeRequested, this, &DeckWindow::deactivateCinemaDim);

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

    m_step0TitleLabel = new QLabel(QStringLiteral("Jellyfin Server"), srvCard);
    m_step0TitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    srvCardLay->addWidget(m_step0TitleLabel);

    auto *srvRow = new QHBoxLayout();
    srvRow->setSpacing(8);
    m_serverEdit = new QLineEdit(srvCard);
    m_serverEdit->setPlaceholderText(QStringLiteral("server:8096"));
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

    m_serverStatusLabel = new QLabel(QStringLiteral("Enter server address"), srvCard);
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
        m_stage->showWelcome(QStringLiteral("Enter server address"));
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
    auto *qcBox = new QGroupBox(QStringLiteral("Quick Connect"), step1);
    m_qcCard = qcBox;
    auto *qcLay = new QVBoxLayout(qcBox);
    qcLay->setSpacing(10);

    m_qcCodeLabel = new QLabel(QStringLiteral("--- ---"), qcBox);
    m_qcCodeLabel->setObjectName(QStringLiteral("QuickConnectCode"));
    m_qcCodeLabel->setAlignment(Qt::AlignCenter);

    m_qcStatusLabel = new QLabel(QStringLiteral("6-digit sign-in code"), qcBox);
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
    m_passEdit->setPlaceholderText(QStringLiteral("Password"));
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

    m_stickySortBtn = new QPushButton(sortModeButtonText(m_libSortMode), m_stickyBar);
    m_stickySortBtn->setObjectName(QStringLiteral("CompactPill"));
    m_stickySortBtn->setToolTip(QStringLiteral("Cycle sort order: A–Z, Newest, Year"));
    connect(m_stickySortBtn, &QPushButton::clicked, this, &DeckWindow::cycleLibrarySortMode);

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
    stickyLay->addWidget(m_stickySortBtn);
    stickyLay->addWidget(m_stickySearchBtn);
    stickyLay->addWidget(m_stickyViewBtn);
    m_stickyBar->hide();
    lay->addWidget(m_stickyBar);

    m_headerCollapseTimer = new QTimer(this);
    m_headerCollapseTimer->setSingleShot(true);
    connect(m_headerCollapseTimer, &QTimer::timeout, this, [this]() {
        if (!m_browseStack)
            return;
        const int idx = m_browseStack->currentIndex();
        if (idx == 0)
            evaluateBrowseHeaderCollapse(m_homeList);
        else if (idx == 1)
            evaluateBrowseHeaderCollapse(m_libList);
    });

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
    wireScrollHeaderCollapse(m_homeList, 0);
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

    // Group library pills + animated Music sub-bar in a zero-spacing box so collapsing
    // m_musicSubBar animates smoothly all the way to 0 px with zero final-frame gap snap.
    auto *libPillsWrap = new QWidget(m_libHeaderWidget);
    auto *libPillsWrapLay = new QVBoxLayout(libPillsWrap);
    libPillsWrapLay->setContentsMargins(0, 0, 0, 0);
    libPillsWrapLay->setSpacing(0);

    // Non-scrolling wrapping grid for library pills (zero horizontal scroll ever)
    m_libBarWidget = new QWidget(libPillsWrap);
    m_libBarWidget->setObjectName(QStringLiteral("PageContainer"));
    auto *libPillsGrid = new QGridLayout(m_libBarWidget);
    libPillsGrid->setContentsMargins(0, 0, 0, 0);
    libPillsGrid->setHorizontalSpacing(6);
    libPillsGrid->setVerticalSpacing(5);
    libPillsWrapLay->addWidget(m_libBarWidget);

    // Music sub-function bar (Artists/Folders | Albums | Playlists) — smoothly animates open/closed
    m_musicSubBar = new QWidget(libPillsWrap);
    m_musicSubBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_musicSubBar->setMinimumHeight(0);
    m_musicSubBar->setMaximumHeight(0);
    auto *musicSubOuter = new QVBoxLayout(m_musicSubBar);
    musicSubOuter->setContentsMargins(0, 0, 0, 0);
    musicSubOuter->setSpacing(0);
    musicSubOuter->setSizeConstraint(QLayout::SetNoConstraint);
    auto *musicSubInner = new QWidget(m_musicSubBar);
    musicSubInner->setFixedHeight(45);
    auto *musicSubLay = new QHBoxLayout(musicSubInner);
    musicSubLay->setContentsMargins(0, 5, 0, 0);
    musicSubLay->setSpacing(6);
    m_musicLibraryBtn = new QPushButton(QStringLiteral("Artists && Library"), musicSubInner);
    m_musicAlbumsBtn = new QPushButton(QStringLiteral("Albums"), musicSubInner);
    m_musicPlaylistsBtn = new QPushButton(QStringLiteral("Playlists"), musicSubInner);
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
    musicSubOuter->addWidget(musicSubInner, 0, Qt::AlignTop);
    m_musicSubBar->hide();
    libPillsWrapLay->addWidget(m_musicSubBar);

    m_musicSubAnim = new QPropertyAnimation(m_musicSubBar, "maximumHeight", this);
    m_musicSubAnim->setDuration(180);
    m_musicSubAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_musicSubAnim, &QPropertyAnimation::finished, this, [this]() {
        if (!m_musicSubExpanded && m_musicSubBar)
            m_musicSubBar->hide();
    });

    libHdrLay->addWidget(libPillsWrap);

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
            QStringList crumbs;
            for (const auto &lvl : std::as_const(m_browsePath))
                crumbs.append(lvl.title);
            m_libBreadcrumbLabel->setText(crumbs.join(QStringLiteral(" > ")));
            m_libBackBtn->setEnabled(m_browsePath.size() > 1);
            updateStickyBar();
            fetchCurrentLibraryLevel();
        }
    });

    m_libBreadcrumbLabel = new QLabel(QStringLiteral("Select a library"), m_libHeaderWidget);
    m_libBreadcrumbLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_libBreadcrumbLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_libFilterBtn = new QPushButton(QStringLiteral("All"), m_libHeaderWidget);
    m_libFilterBtn->setCheckable(true);
    m_libFilterBtn->setObjectName(QStringLiteral("CompactPill"));
    m_libFilterBtn->setToolTip(QStringLiteral("Cycle filter: All, Unwatched, Favorites"));
    connect(m_libFilterBtn, &QPushButton::clicked, this, [this]() {
        m_libFilterMode = (m_libFilterMode + 1) % 3;
        m_libUnwatchedOnly = (m_libFilterMode == 1);
        updateLibraryFilterButtons();
        fetchCurrentLibraryLevel();
    });

    m_libSortBtn = new QPushButton(sortModeButtonText(m_libSortMode), m_libHeaderWidget);
    m_libSortBtn->setObjectName(QStringLiteral("CompactPill"));
    m_libSortBtn->setMinimumWidth(92);
    m_libSortBtn->setToolTip(QStringLiteral("Cycle sort order: A–Z, Newest, Year"));
    connect(m_libSortBtn, &QPushButton::clicked, this, &DeckWindow::cycleLibrarySortMode);

    m_libSearchToggleBtn = new QPushButton(QStringLiteral("🔍"), m_libHeaderWidget);
    m_libSearchToggleBtn->setCheckable(true);
    m_libSearchToggleBtn->setObjectName(QStringLiteral("CompactPill"));
    m_libSearchToggleBtn->setMinimumWidth(44);
    m_libSearchToggleBtn->setToolTip(QStringLiteral("Search inside current library"));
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
    crumbRow->addWidget(m_libFilterBtn);
    crumbRow->addWidget(m_libSortBtn);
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

    m_libLoadingBar = new QProgressBar(libPage);
    m_libLoadingBar->setObjectName(QStringLiteral("LibraryLoadingBar"));
    m_libLoadingBar->setRange(0, 0);
    m_libLoadingBar->setTextVisible(false);
    m_libLoadingBar->setFixedHeight(4);
    m_libLoadingBar->hide();
    libLay->addWidget(m_libLoadingBar);

    m_libList = new QListWidget(libPage);
    enableTouchScroll(m_libList);
    applyViewModeToList(m_libList);
    wireScrollHeaderCollapse(m_libList, 1);
    // Parent directly to m_libList (NOT viewport()) so viewport()->scroll() never
    // translates or clips the badge while actively dragging the scrollbar.
    m_alphaOverlay = new AlphabetScrollOverlay(m_libList);
    if (QScrollBar *libVsb = m_libList->verticalScrollBar()) {
        connect(libVsb, &QScrollBar::valueChanged, this, [this, libVsb]() {
            const int fetched = std::max(m_libNextStartIndex, static_cast<int>(m_libItems.size()));
            if (!m_libLoading && !m_libLoadingMore && fetched < m_libTotalCount &&
                libVsb->maximum() > 0 && libVsb->value() >= static_cast<int>(libVsb->maximum() * 0.85)) {
                fetchNextLibraryPage();
            }
        });
        connect(libVsb, &QScrollBar::sliderPressed, this, [this]() {
            updateLibraryAlphabetBadge();
        });
        connect(libVsb, &QScrollBar::sliderMoved, this, [this]() {
            updateLibraryAlphabetBadge();
        });
        connect(libVsb, &QScrollBar::sliderReleased, this, [this]() {
            if (m_alphaOverlay)
                m_alphaOverlay->scheduleHide();
        });
    }
    connect(m_libList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_libLoading)
            return;
        if (row >= 0 && row < m_libItems.size())
            updateActionBar(m_libItems[row]);
    });
    connect(m_libList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        if (m_libLoading)
            return;
        const int row = m_libList->currentRow();
        if (row >= 0 && row < m_libItems.size()) {
            const auto &it = m_libItems[row];
            if (it.type == QLatin1String("MusicAlbum") || it.type == QLatin1String("Playlist"))
                openMusicCollectionOnStage(it, true, m_stage && m_stage->isMusicShuffleEnabled());
            else if (it.canBrowseChildren())
                openBrowseItem(it);
            else
                playBrowseItem(it);
        }
    });
    libLay->addWidget(m_libList, 1);
    m_browseStack->addWidget(libPage);

    // Subpage 2: Two-Column Grouped Settings (Category Sidebar Left | Spacious Settings Pane Right)
    auto *settingsPage = new QWidget(page);
    settingsPage->setObjectName(QStringLiteral("PageContainer"));
    auto *settingsSplit = new QHBoxLayout(settingsPage);
    settingsSplit->setContentsMargins(0, 2, 0, 2);
    settingsSplit->setSpacing(10);

    m_settingsCatList = new QListWidget(settingsPage);
    m_settingsCatList->setObjectName(QStringLiteral("SettingsCategoryList"));
    m_settingsCatList->setFixedWidth(196);
    m_settingsCatList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_settingsCatList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_settingsCatList->setFocusPolicy(Qt::NoFocus);
    m_settingsCatList->addItems({
        QStringLiteral("Display && UI"),
        QStringLiteral("Playback"),
        QStringLiteral("Audio && Subs"),
        QStringLiteral("Dim && Power"),
        QStringLiteral("Account && Tools"),
    });
    // Replace Qt ampersands (QListWidget items are literal text, not mnemonics)
    m_settingsCatList->item(0)->setText(QStringLiteral("🎨  Display & UI"));
    m_settingsCatList->item(1)->setText(QStringLiteral("▶  Playback"));
    m_settingsCatList->item(2)->setText(QStringLiteral("🔊  Audio & Subs"));
    m_settingsCatList->item(3)->setText(QStringLiteral("☾  Dim & Power"));
    m_settingsCatList->item(4)->setText(QStringLiteral("👤  Account & Tools"));

    m_settingsCatStack = new QStackedWidget(settingsPage);
    connect(m_settingsCatList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (m_settingsCatStack && row >= 0 && row < m_settingsCatStack->count())
            m_settingsCatStack->setCurrentIndex(row);
    });

    auto makeCategoryPane = [this](const QString &title, const QString &subtitle, QFormLayout **outForm) -> QScrollArea * {
        auto *sa = new QScrollArea(m_settingsCatStack);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setWidgetResizable(true);
        enableTouchScroll(sa);
        auto *inner = new QWidget(sa);
        inner->setObjectName(QStringLiteral("ScrollContent"));
        auto *vLay = new QVBoxLayout(inner);
        vLay->setContentsMargins(6, 4, 10, 8);
        vLay->setSpacing(10);

        auto *hdrTitle = new QLabel(title, inner);
        hdrTitle->setObjectName(QStringLiteral("SettingsCategoryTitle"));
        auto *hdrSub = new QLabel(subtitle, inner);
        hdrSub->setObjectName(QStringLiteral("SettingsCategorySubtitle"));
        hdrSub->setWordWrap(true);
        vLay->addWidget(hdrTitle);
        vLay->addWidget(hdrSub);

        auto *card = new QFrame(inner);
        card->setObjectName(QStringLiteral("SettingsCard"));
        auto *f = new QFormLayout(card);
        f->setContentsMargins(14, 12, 14, 12);
        f->setSpacing(12);
        f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        vLay->addWidget(card);
        vLay->addStretch(1);
        sa->setWidget(inner);
        *outForm = f;
        return sa;
    };

    QFormLayout *displayForm = nullptr;
    QFormLayout *playbackForm = nullptr;
    QFormLayout *audioForm = nullptr;
    QFormLayout *dimForm = nullptr;
    QFormLayout *acctForm = nullptr;

    m_settingsCatStack->addWidget(makeCategoryPane(
        QStringLiteral("Display & UI"),
        QStringLiteral("Theme, layout, and haptics"),
        &displayForm));
    m_settingsCatStack->addWidget(makeCategoryPane(
        QStringLiteral("Playback & Quality"),
        QStringLiteral("Video quality, auto-play, and volume"),
        &playbackForm));
    m_settingsCatStack->addWidget(makeCategoryPane(
        QStringLiteral("Audio & Subtitles"),
        QStringLiteral("Language and subtitle defaults"),
        &audioForm));
    m_settingsCatStack->addWidget(makeCategoryPane(
        QStringLiteral("Cinema Dim & Power"),
        QStringLiteral("Screen dimming and power"),
        &dimForm));
    m_settingsCatStack->addWidget(makeCategoryPane(
        QStringLiteral("Account & Tools"),
        QStringLiteral("Account, displays, and app info"),
        &acctForm));

    // --- Category 0: Display & UI ---
    m_settingsThemeCombo = new QComboBox(settingsPage);
    m_settingsThemeCombo->addItem(QStringLiteral("AMOLED Black"), QStringLiteral("amoled"));
    m_settingsThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    enableTouchCombo(m_settingsThemeCombo);
    connect(m_settingsThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls)
            return;
        setThemeMode(parseThemeMode(m_settingsThemeCombo->currentData().toString()), true);
    });

    m_settingsViewModeCombo = new QComboBox(settingsPage);
    m_settingsViewModeCombo->addItem(QStringLiteral("Compact List"), QStringLiteral("compact"));
    m_settingsViewModeCombo->addItem(QStringLiteral("Card Grid"), QStringLiteral("cards"));
    m_settingsViewModeCombo->addItem(QStringLiteral("Detailed List"), QStringLiteral("list"));
    enableTouchCombo(m_settingsViewModeCombo);
    if (const int vIdx = m_settingsViewModeCombo->findData(normalizeViewMode(m_cfg.libraryViewMode)); vIdx >= 0)
        m_settingsViewModeCombo->setCurrentIndex(vIdx);
    connect(m_settingsViewModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingControls)
            return;
        setLibraryViewMode(m_settingsViewModeCombo->currentData().toString(), true);
    });

    m_settingsHapticsCombo = new QComboBox(settingsPage);
    m_settingsHapticsCombo->addItem(QStringLiteral("On"), true);
    m_settingsHapticsCombo->addItem(QStringLiteral("Off"), false);
    enableTouchCombo(m_settingsHapticsCombo);
    if (const int hIdx = m_settingsHapticsCombo->findData(m_cfg.hapticsEnabled); hIdx >= 0)
        m_settingsHapticsCombo->setCurrentIndex(hIdx);
    connect(m_settingsHapticsCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.hapticsEnabled = m_settingsHapticsCombo->currentData().toBool();
        duoshared::DuoHaptics::instance().setEnabled(m_cfg.hapticsEnabled);
        saveConfig();
    });

    displayForm->addRow(QStringLiteral("Appearance"), m_settingsThemeCombo);
    displayForm->addRow(QStringLiteral("Library View"), m_settingsViewModeCombo);
    displayForm->addRow(QStringLiteral("Haptics"), m_settingsHapticsCombo);

    // --- Category 1: Playback & Quality ---
    m_settingsHwdecCombo = new QComboBox(settingsPage);
    m_settingsHwdecCombo->addItem(QStringLiteral("Auto (Recommended)"), QStringLiteral("auto-safe"));
    m_settingsHwdecCombo->addItem(QStringLiteral("Hardware Video"), QStringLiteral("v4l2m2m-copy"));
    m_settingsHwdecCombo->addItem(QStringLiteral("Software"), QStringLiteral("no"));
    enableTouchCombo(m_settingsHwdecCombo);
    if (const int idx = m_settingsHwdecCombo->findData(m_cfg.hwdecMode); idx >= 0)
        m_settingsHwdecCombo->setCurrentIndex(idx);
    connect(m_settingsHwdecCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.hwdecMode = m_settingsHwdecCombo->currentData().toString();
        saveConfig();
    });

    m_settingsBitrateCombo = new QComboBox(settingsPage);
    m_settingsBitrateCombo->addItem(QStringLiteral("10 Mbps (1080p)"), 10);
    m_settingsBitrateCombo->addItem(QStringLiteral("15 Mbps (1080p High)"), 15);
    m_settingsBitrateCombo->addItem(QStringLiteral("8 Mbps (1080p)"), 8);
    m_settingsBitrateCombo->addItem(QStringLiteral("4 Mbps (720p)"), 4);
    m_settingsBitrateCombo->addItem(QStringLiteral("2 Mbps (Mobile)"), 2);
    m_settingsBitrateCombo->addItem(QStringLiteral("Original Quality"), 0);
    enableTouchCombo(m_settingsBitrateCombo);
    if (const int idx = m_settingsBitrateCombo->findData(m_cfg.maxBitrateMbps); idx >= 0)
        m_settingsBitrateCombo->setCurrentIndex(idx);
    else
        m_settingsBitrateCombo->setCurrentIndex(0);
    connect(m_settingsBitrateCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.maxBitrateMbps = m_settingsBitrateCombo->currentData().toInt();
        saveConfig();
    });

    m_settingsAutoNextCombo = new QComboBox(settingsPage);
    m_settingsAutoNextCombo->addItem(QStringLiteral("5s Countdown"), QStringLiteral("countdown"));
    m_settingsAutoNextCombo->addItem(QStringLiteral("Play Immediately"), QStringLiteral("immediate"));
    m_settingsAutoNextCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    enableTouchCombo(m_settingsAutoNextCombo);
    if (const int idx = m_settingsAutoNextCombo->findData(m_cfg.autoPlayNextMode); idx >= 0)
        m_settingsAutoNextCombo->setCurrentIndex(idx);
    connect(m_settingsAutoNextCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.autoPlayNextMode = m_settingsAutoNextCombo->currentData().toString();
        saveConfig();
    });

    m_settingsStopReturnCombo = new QComboBox(settingsPage);
    m_settingsStopReturnCombo->addItem(QStringLiteral("Return to Last Spot"), true);
    m_settingsStopReturnCombo->addItem(QStringLiteral("Return to Home"), false);
    enableTouchCombo(m_settingsStopReturnCombo);
    if (const int idx = m_settingsStopReturnCombo->findData(m_cfg.stopReturnsToLastSpot); idx >= 0)
        m_settingsStopReturnCombo->setCurrentIndex(idx);
    connect(m_settingsStopReturnCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.stopReturnsToLastSpot = m_settingsStopReturnCombo->currentData().toBool();
        saveConfig();
    });

    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(10);
    m_settingsVolSlider = new TouchSlider(Qt::Horizontal, settingsPage);
    m_settingsVolSlider->setRange(0, 100);
    m_settingsVolSlider->setValue(m_cfg.defaultVolume);
    m_settingsVolLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.defaultVolume), settingsPage);
    m_settingsVolLabel->setMinimumWidth(52);
    m_settingsVolLabel->setAlignment(Qt::AlignCenter);
    connect(m_settingsVolSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.defaultVolume = val;
        m_settingsVolLabel->setText(QStringLiteral("%1%").arg(val));
        saveConfig();
    });
    volRow->addWidget(m_settingsVolSlider, 1);
    volRow->addWidget(m_settingsVolLabel);

    playbackForm->addRow(QStringLiteral("Video Decode"), m_settingsHwdecCombo);
    playbackForm->addRow(QStringLiteral("Max Bitrate"), m_settingsBitrateCombo);
    playbackForm->addRow(QStringLiteral("Next Episode"), m_settingsAutoNextCombo);
    playbackForm->addRow(QStringLiteral("On Stop"), m_settingsStopReturnCombo);
    playbackForm->addRow(QStringLiteral("Default Volume"), volRow);

    // --- Category 2: Audio & Subtitles ---
    const QVector<QPair<QString, QString>> kLangChoices = {
        {QStringLiteral("eng"), QStringLiteral("English")},
        {QStringLiteral("jpn"), QStringLiteral("Japanese")},
        {QStringLiteral("spa"), QStringLiteral("Spanish")},
        {QStringLiteral("fra"), QStringLiteral("French")},
        {QStringLiteral("deu"), QStringLiteral("German")},
        {QStringLiteral("kor"), QStringLiteral("Korean")},
        {QStringLiteral("zho"), QStringLiteral("Chinese")},
        {QStringLiteral("ita"), QStringLiteral("Italian")},
        {QStringLiteral("por"), QStringLiteral("Portuguese")},
        {QStringLiteral("rus"), QStringLiteral("Russian")},
        {QStringLiteral("hin"), QStringLiteral("Hindi")},
        {QStringLiteral("ara"), QStringLiteral("Arabic")},
    };

    m_settingsPrefAudioCombo = new QComboBox(settingsPage);
    m_settingsPrefAudioCombo->addItem(QStringLiteral("Default"), QString());
    for (const auto &lp : kLangChoices)
        m_settingsPrefAudioCombo->addItem(lp.second, lp.first);
    enableTouchCombo(m_settingsPrefAudioCombo);
    if (const int idx = m_settingsPrefAudioCombo->findData(m_cfg.preferredAudioLang); idx >= 0)
        m_settingsPrefAudioCombo->setCurrentIndex(idx);
    connect(m_settingsPrefAudioCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.preferredAudioLang = m_settingsPrefAudioCombo->currentData().toString();
        saveConfig();
    });

    m_settingsSecAudioCombo = new QComboBox(settingsPage);
    m_settingsSecAudioCombo->addItem(QStringLiteral("None"), QString());
    for (const auto &lp : kLangChoices)
        m_settingsSecAudioCombo->addItem(lp.second, lp.first);
    enableTouchCombo(m_settingsSecAudioCombo);
    if (const int idx = m_settingsSecAudioCombo->findData(m_cfg.secondaryAudioLang); idx >= 0)
        m_settingsSecAudioCombo->setCurrentIndex(idx);
    connect(m_settingsSecAudioCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.secondaryAudioLang = m_settingsSecAudioCombo->currentData().toString();
        saveConfig();
    });

    m_settingsPrefSubCombo = new QComboBox(settingsPage);
    m_settingsPrefSubCombo->addItem(QStringLiteral("Off"), QStringLiteral("none"));
    for (const auto &lp : kLangChoices)
        m_settingsPrefSubCombo->addItem(lp.second, lp.first);
    enableTouchCombo(m_settingsPrefSubCombo);
    if (const int idx = m_settingsPrefSubCombo->findData(m_cfg.preferredSubtitleLang); idx >= 0)
        m_settingsPrefSubCombo->setCurrentIndex(idx);
    connect(m_settingsPrefSubCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.preferredSubtitleLang = m_settingsPrefSubCombo->currentData().toString();
        saveConfig();
    });

    m_settingsSubModeCombo = new QComboBox(settingsPage);
    m_settingsSubModeCombo->addItem(QStringLiteral("Smart"), QStringLiteral("smart"));
    m_settingsSubModeCombo->addItem(QStringLiteral("Always On"), QStringLiteral("always"));
    m_settingsSubModeCombo->addItem(QStringLiteral("Always Off"), QStringLiteral("off"));
    m_settingsSubModeCombo->addItem(QStringLiteral("Default"), QStringLiteral("default"));
    enableTouchCombo(m_settingsSubModeCombo);
    if (const int idx = m_settingsSubModeCombo->findData(m_cfg.subtitleMode); idx >= 0)
        m_settingsSubModeCombo->setCurrentIndex(idx);
    connect(m_settingsSubModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.subtitleMode = m_settingsSubModeCombo->currentData().toString();
        saveConfig();
    });

    m_settingsSubScaleCombo = new QComboBox(settingsPage);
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

    audioForm->addRow(QStringLiteral("Primary Audio"), m_settingsPrefAudioCombo);
    audioForm->addRow(QStringLiteral("Secondary Audio"), m_settingsSecAudioCombo);
    audioForm->addRow(QStringLiteral("Preferred Subs"), m_settingsPrefSubCombo);
    audioForm->addRow(QStringLiteral("Sub Auto-Select"), m_settingsSubModeCombo);
    audioForm->addRow(QStringLiteral("Subtitle Scale"), m_settingsSubScaleCombo);

    // --- Category 3: Cinema Dim & Power ---
    m_settingsDimBacklightCombo = new QComboBox(settingsPage);
    m_settingsDimBacklightCombo->addItem(QStringLiteral("Dim Backlight"), true);
    m_settingsDimBacklightCombo->addItem(QStringLiteral("Black Overlay"), false);
    enableTouchCombo(m_settingsDimBacklightCombo);
    if (const int idx = m_settingsDimBacklightCombo->findData(m_cfg.cinemaDimHardwareBacklight); idx >= 0)
        m_settingsDimBacklightCombo->setCurrentIndex(idx);
    connect(m_settingsDimBacklightCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.cinemaDimHardwareBacklight = m_settingsDimBacklightCombo->currentData().toBool();
        saveConfig();
    });

    m_settingsDimUnlockCombo = new QComboBox(settingsPage);
    m_settingsDimUnlockCombo->addItem(QStringLiteral("Hold to Wake"), true);
    m_settingsDimUnlockCombo->addItem(QStringLiteral("Tap to Wake"), false);
    enableTouchCombo(m_settingsDimUnlockCombo);
    if (const int idx = m_settingsDimUnlockCombo->findData(m_cfg.cinemaDimHoldToUnlock); idx >= 0)
        m_settingsDimUnlockCombo->setCurrentIndex(idx);
    connect(m_settingsDimUnlockCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.cinemaDimHoldToUnlock = m_settingsDimUnlockCombo->currentData().toBool();
        if (m_dimOverlay)
            m_dimOverlay->setHoldToUnlock(m_cfg.cinemaDimHoldToUnlock);
        saveConfig();
    });

    m_settingsDimDetailsCombo = new QComboBox(settingsPage);
    m_settingsDimDetailsCombo->addItem(QStringLiteral("Show Track Info"), true);
    m_settingsDimDetailsCombo->addItem(QStringLiteral("Minimal"), false);
    enableTouchCombo(m_settingsDimDetailsCombo);
    if (const int idx = m_settingsDimDetailsCombo->findData(m_cfg.cinemaDimShowDetails); idx >= 0)
        m_settingsDimDetailsCombo->setCurrentIndex(idx);
    connect(m_settingsDimDetailsCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.cinemaDimShowDetails = m_settingsDimDetailsCombo->currentData().toBool();
        saveConfig();
        updateCinemaDimDetails();
    });

    m_settingsBgLidCombo = new QComboBox(settingsPage);
    m_settingsBgLidCombo->addItem(QStringLiteral("Keep Playing"), true);
    m_settingsBgLidCombo->addItem(QStringLiteral("Suspend on Lid Close"), false);
    enableTouchCombo(m_settingsBgLidCombo);
    if (const int idx = m_settingsBgLidCombo->findData(m_cfg.backgroundMusicLidClosed); idx >= 0)
        m_settingsBgLidCombo->setCurrentIndex(idx);
    connect(m_settingsBgLidCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.backgroundMusicLidClosed = m_settingsBgLidCombo->currentData().toBool();
        saveConfig();
        syncAudioKeepAwakeFlag();
    });

    dimForm->addRow(QStringLiteral("Dim Backlight"), m_settingsDimBacklightCombo);
    dimForm->addRow(QStringLiteral("Unlock Gesture"), m_settingsDimUnlockCombo);
    dimForm->addRow(QStringLiteral("Overlay Info"), m_settingsDimDetailsCombo);
    dimForm->addRow(QStringLiteral("Lid-Closed Music"), m_settingsBgLidCombo);

    // --- Category 4: Account & Tools ---
    const ScreenAssignment initialScreens = ScreenRouter::detectScreens();
    m_settingsScreenLabel = new QLabel(
        initialScreens.dualScreen ? QStringLiteral("Top Screen + Bottom Screen")
                                  : QStringLiteral("Single Screen"),
        settingsPage);
    m_settingsScreenLabel->setObjectName(QStringLiteral("AccentText"));
    m_settingsScreenLabel->setWordWrap(true);

    auto *testRow = new QHBoxLayout();
    testRow->setSpacing(8);
    m_settingsTestFileEdit = new QLineEdit(settingsPage);
    m_settingsTestFileEdit->setPlaceholderText(QStringLiteral("/path/to/video.mp4 or stream URL"));
    m_settingsTestOskBtn = new QPushButton(QStringLiteral("⌨"), settingsPage);
    m_settingsTestOskBtn->setMinimumSize(50, 44);
    connect(m_settingsTestOskBtn, &QPushButton::clicked, this, [this]() {
        m_settingsTestFileEdit->setFocus();
        m_activeInput = m_settingsTestFileEdit;
        duoshared::DuoOskWatcher::toggleOsk();
    });
    auto *pickBtn = new QPushButton(QStringLiteral("Browse"), settingsPage);
    pickBtn->setMinimumWidth(92);
    auto *playTestBtn = new QPushButton(QStringLiteral("Play"), settingsPage);
    playTestBtn->setObjectName(QStringLiteral("PrimaryButton"));
    playTestBtn->setMinimumWidth(84);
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
    m_settingsAccountLabel = new QLabel(QStringLiteral("Not signed in"), settingsPage);
    m_settingsAccountLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_settingsAccountLabel->setWordWrap(true);
    auto *acctBtns = new QHBoxLayout();
    acctBtns->setSpacing(10);
    auto *clearCacheBtn = new QPushButton(QStringLiteral("Clear Image Cache"), settingsPage);
    auto *logoutBtn = new QPushButton(QStringLiteral("Sign Out / Switch Server"), settingsPage);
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
        m_localResumeTicks.clear();
        m_libViewButtons.clear();
        if (auto *libLay = m_libBarWidget->layout()) {
            while (libLay->count() > 0) {
                auto *it = libLay->takeAt(0);
                if (it->widget())
                    it->widget()->deleteLater();
                delete it;
            }
        }
        setMusicSubBarExpanded(false, false);
        setLibraryLoading(false);
        if (m_alphaOverlay)
            m_alphaOverlay->hideImmediate();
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
        m_libItemIds.clear();
        m_libNextStartIndex = 0;
        m_libTotalCount = 0;
        m_libLoadingMore = false;
        ++m_libraryRequestGen;
        m_pendingSimilarGen = 0;
        m_episodeQueue.clear();
        m_thumbTargets.clear();

        m_homeList->clear();
        m_libList->clear();
        m_chaptersList->clear();
        m_queueList->clear();

        m_hasSelectedItem = false;
        m_selectedItem = MediaItem{};
        m_selectedSummaryLabel->setText(QStringLiteral("No item selected"));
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
        m_serverStatusLabel->setText(QStringLiteral("Enter server address"));
        m_stage->showWelcome(QStringLiteral("Signed out"));
        syncOskUiState();
    });
    acctBtns->addWidget(clearCacheBtn);
    acctBtns->addWidget(logoutBtn);
    acctCol->addWidget(m_settingsAccountLabel);
    acctCol->addLayout(acctBtns);

    auto *aboutBtn = new QPushButton(QStringLiteral("About DuoFin"), settingsPage);
    aboutBtn->setMinimumHeight(44);
    connect(aboutBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("About DuoFin"));
        dlg.setModal(true);
        dlg.resize(680, 440);
        dlg.setStyleSheet(deckStyleSheet(parseThemeMode(m_cfg.themeMode)));
        auto *dLay = new QVBoxLayout(&dlg);
        dLay->setContentsMargins(18, 16, 18, 14);
        dLay->setSpacing(10);

        auto *hdr = new QLabel(QStringLiteral("DuoFin v%1").arg(QStringLiteral(DUOFIN_VERSION)), &dlg);
        hdr->setObjectName(QStringLiteral("PageTitle"));
        auto *summary = new QLabel(
            QStringLiteral("Dual-screen media player for Jellyfin libraries and local video."), &dlg);
        summary->setObjectName(QStringLiteral("SecondaryText"));
        summary->setWordWrap(true);
        dLay->addWidget(hdr);
        dLay->addWidget(summary);

        auto *sa = new QScrollArea(&dlg);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        enableTouchScroll(sa);
        auto *card = new QFrame(sa);
        card->setObjectName(QStringLiteral("SettingsCard"));
        auto *cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(14, 12, 14, 12);
        cLay->setSpacing(8);

        auto *techHdr = new QLabel(QStringLiteral("Technical Details"), card);
        techHdr->setObjectName(QStringLiteral("SectionHeading"));
        const QString screenSummary = ScreenRouter::detectScreens().summary;
        auto *techBody = new QLabel(
            QStringLiteral(
                "• Runtime: Native Qt6 / C++20 (Zero-Electron)\n"
                "• Video Engine: libmpv OpenGL with Qualcomm Venus V4L2-M2M hardware decode\n"
                "• Audio Output: PipeWire / PulseAudio / ALSA\n"
                "• Server Protocol: Jellyfin REST API with Quick Connect, Trickplay, Media Segments & Lyrics\n"
                "• Display Routing: Wayland / KWin dual-screen (%1)\n"
                "• Haptics & Controls: LRA haptics (aw86927), bottom-screen OSK docking, Cinema Dim")
                .arg(screenSummary),
            card);
        techBody->setObjectName(QStringLiteral("SecondaryText"));
        techBody->setWordWrap(true);
        cLay->addWidget(techHdr);
        cLay->addWidget(techBody);
        cLay->addStretch(1);
        sa->setWidget(card);
        dLay->addWidget(sa, 1);

        auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
        closeBtn->setObjectName(QStringLiteral("PrimaryButton"));
        closeBtn->setMinimumHeight(44);
        connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        dLay->addWidget(closeBtn);
        dlg.exec();
    });

    acctForm->addRow(QStringLiteral("Account"), acctCol);
    acctForm->addRow(QStringLiteral("Displays"), m_settingsScreenLabel);
    acctForm->addRow(QStringLiteral("Local Test"), testRow);
    acctForm->addRow(QStringLiteral("About"), aboutBtn);

    m_settingsCatList->setCurrentRow(0);
    settingsSplit->addWidget(m_settingsCatList, 0);
    settingsSplit->addWidget(m_settingsCatStack, 1);
    m_browseStack->addWidget(settingsPage);

    // Shared Bottom Action Bar (compact height so browse lists get maximum rows)
    auto *actionFrame = new QFrame(page);
    actionFrame->setObjectName(QStringLiteral("ActionBar"));
    m_actionBar = actionFrame;
    auto *actLay = new QHBoxLayout(m_actionBar);
    actLay->setContentsMargins(10, 5, 10, 5);
    actLay->setSpacing(8);

    m_selectedSummaryLabel = new QLabel(QStringLiteral("No item selected"), m_actionBar);
    m_selectedSummaryLabel->setObjectName(QStringLiteral("ActionSummary"));
    m_selectedSummaryLabel->setWordWrap(true);
    m_selectedSummaryLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);

    m_favItemBtn = new QPushButton(QStringLiteral("♡"), m_actionBar);
    m_favItemBtn->setObjectName(QStringLiteral("CompactPill"));
    m_favItemBtn->setCheckable(true);
    m_favItemBtn->setMinimumSize(42, 40);
    m_favItemBtn->setToolTip(QStringLiteral("Toggle Favorite"));
    m_favItemBtn->hide();
    connect(m_favItemBtn, &QPushButton::clicked, this, [this](bool checked) {
        if (!m_hasSelectedItem || !m_client || m_selectedItem.id.isEmpty())
            return;
        m_favItemBtn->setText(checked ? QStringLiteral("♥") : QStringLiteral("♡"));
        syncItemUserDataLocally(m_selectedItem.id, false, checked, false, true);
        m_client->setItemFavorite(m_selectedItem.id, checked);
    });

    m_playedItemBtn = new QPushButton(QStringLiteral("○"), m_actionBar);
    m_playedItemBtn->setObjectName(QStringLiteral("CompactPill"));
    m_playedItemBtn->setCheckable(true);
    m_playedItemBtn->setMinimumSize(42, 40);
    m_playedItemBtn->setToolTip(QStringLiteral("Mark Watched / Unwatched"));
    m_playedItemBtn->hide();
    connect(m_playedItemBtn, &QPushButton::clicked, this, [this](bool checked) {
        if (!m_hasSelectedItem || !m_client || m_selectedItem.id.isEmpty())
            return;
        m_playedItemBtn->setText(checked ? QStringLiteral("✓") : QStringLiteral("○"));
        syncItemUserDataLocally(m_selectedItem.id, checked, false, true, false);
        m_client->setItemPlayed(m_selectedItem.id, checked);
    });

    m_similarItemBtn = new QPushButton(QStringLiteral("Similar"), m_actionBar);
    m_similarItemBtn->setObjectName(QStringLiteral("CompactPill"));
    m_similarItemBtn->setMinimumSize(74, 40);
    m_similarItemBtn->setToolTip(QStringLiteral("Show More Like This"));
    m_similarItemBtn->hide();
    connect(m_similarItemBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasSelectedItem || !m_client || m_selectedItem.id.isEmpty())
            return;
        m_pendingSimilarTitle = m_selectedItem.name;
        m_pendingSimilarGen = ++m_libraryRequestGen;
        switchBrowseTab(1);
        setLibraryLoading(true, QStringLiteral("Similar to %1").arg(m_selectedItem.name));
        m_client->fetchSimilar(m_selectedItem.id, 24);
    });

    m_openItemBtn = new QPushButton(QStringLiteral("Open"), m_actionBar);
    m_openItemBtn->setMinimumSize(94, 40);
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
    m_playItemBtn->setMinimumSize(134, 42);
    m_playItemBtn->setEnabled(false);
    connect(m_playItemBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasSelectedItem)
            return;
        if (m_selectedItem.type == QLatin1String("MusicAlbum") ||
            m_selectedItem.type == QLatin1String("Playlist")) {
            openMusicCollectionOnStage(m_selectedItem, true, m_stage && m_stage->isMusicShuffleEnabled());
        } else if (m_selectedItem.canBrowseChildren()) {
            openBrowseItem(m_selectedItem);
        } else {
            playBrowseItem(m_selectedItem);
        }
    });

    actLay->addWidget(m_selectedSummaryLabel, 1);
    actLay->addWidget(m_favItemBtn);
    actLay->addWidget(m_playedItemBtn);
    actLay->addWidget(m_similarItemBtn);
    actLay->addWidget(m_openItemBtn);
    actLay->addWidget(m_playItemBtn);
    lay->addWidget(m_actionBar);

    // Bottom-most Active Player Bar (replaces m_actionBar whenever media is actively playing!)
    auto *activeFrame = new QFrame(page);
    activeFrame->setObjectName(QStringLiteral("ActionBar"));
    m_activePlayerBanner = activeFrame;
    auto *actBannerLay = new QHBoxLayout(m_activePlayerBanner);
    actBannerLay->setContentsMargins(10, 5, 10, 5);
    actBannerLay->setSpacing(8);

    m_returnToPlayerBtn = new QPushButton(QStringLiteral("▶ Back to Active Player"), m_activePlayerBanner);
    m_returnToPlayerBtn->setObjectName(QStringLiteral("MusicPrimaryBtn"));
    m_returnToPlayerBtn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_returnToPlayerBtn->setMinimumHeight(42);
    connect(m_returnToPlayerBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasActiveSession)
            return;
        if (m_isMusicPlayback) {
            if (m_stage && !m_viewedMusicCollection.id.isEmpty())
                m_stage->showMusicAlbum(m_viewedMusicCollection, m_viewedMusicTracks, false);
        } else {
            duoshared::DuoOskWatcher::hideOsk();
            if (m_deckDockedOnStage && m_stage && m_rootLay) {
                m_oskPlaceholder->hide();
                m_stage->undockInteractiveDeck(m_rootStack, m_rootLay);
                m_deckDockedOnStage = false;
            }
            m_rootStack->setCurrentIndex(2);
            updateActivePlayerBanner();
        }
    });

    m_bannerPauseBtn = new QPushButton(m_activePlayerBanner);
    m_bannerPauseBtn->setIcon(duoshared::transportIcon(QStringLiteral("pause"), 20, QColor(220, 227, 238)));
    m_bannerPauseBtn->setIconSize(QSize(20, 20));
    m_bannerPauseBtn->setToolTip(QStringLiteral("Play / Pause"));
    m_bannerPauseBtn->setMinimumSize(52, 42);
    connect(m_bannerPauseBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasActiveSession && m_stage && m_stage->mpvWidget())
            m_stage->mpvWidget()->togglePause();
    });

    m_bannerStopBtn = new QPushButton(m_activePlayerBanner);
    m_bannerStopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 16, QColor(254, 202, 202)));
    m_bannerStopBtn->setIconSize(QSize(16, 16));
    m_bannerStopBtn->setToolTip(QStringLiteral("Stop playback"));
    m_bannerStopBtn->setObjectName(QStringLiteral("DangerButton"));
    m_bannerStopBtn->setMinimumSize(52, 42);
    connect(m_bannerStopBtn, &QPushButton::clicked, this, [this]() {
        if (m_isMusicPlayback)
            stopMusicPlayback();
        else
            shutdownPlayback();
    });

    actBannerLay->addWidget(m_returnToPlayerBtn, 1);
    actBannerLay->addWidget(m_bannerPauseBtn);
    actBannerLay->addWidget(m_bannerStopBtn);
    m_activePlayerBanner->hide();
    lay->addWidget(m_activePlayerBanner);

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
    hdrRow->setSpacing(8);

    m_backToLibraryBtn = new QPushButton(QStringLiteral("← Library"), page);
    m_backToLibraryBtn->setMinimumSize(108, 48);
    connect(m_backToLibraryBtn, &QPushButton::clicked, this, [this]() {
        deactivateCinemaDim();
        m_rootStack->setCurrentIndex(1);
        updateActivePlayerBanner();
    });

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

    m_playSkipSegBtn = new QPushButton(QStringLiteral("⏭ Skip Intro"), page);
    m_playSkipSegBtn->setObjectName(QStringLiteral("SkipSegmentPill"));
    m_playSkipSegBtn->setMinimumHeight(44);
    connect(m_playSkipSegBtn, &QPushButton::clicked, this, &DeckWindow::skipActiveSegment);
    m_playSkipSegBtn->hide();

    auto *dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    dimBtn->setMinimumSize(118, 48);
    connect(dimBtn, &QPushButton::clicked, this, &DeckWindow::activateCinemaDim);

    m_playStopBtn = new QPushButton(QStringLiteral(" Stop"), page);
    m_playStopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 15, QColor(254, 202, 202)));
    m_playStopBtn->setIconSize(QSize(15, 15));
    m_playStopBtn->setObjectName(QStringLiteral("DangerButton"));
    m_playStopBtn->setMinimumSize(94, 48);
    connect(m_playStopBtn, &QPushButton::clicked, this, &DeckWindow::shutdownPlayback);

    hdrRow->addWidget(m_backToLibraryBtn);
    hdrRow->addLayout(titleCol, 1);
    hdrRow->addWidget(m_playSkipSegBtn);
    hdrRow->addWidget(m_playDeviceStatusLabel);
    hdrRow->addWidget(dimBtn);
    hdrRow->addWidget(m_playStopBtn);
    lay->addLayout(hdrRow);

    // Seekbar Row
    auto *seekRow = new QHBoxLayout();
    seekRow->setSpacing(10);
    m_elapsedLabel = new QLabel(QStringLiteral("00:00"), page);
    m_elapsedLabel->setFixedWidth(66);
    m_elapsedLabel->setAlignment(Qt::AlignCenter);

    m_seekSlider = new TouchSlider(Qt::Horizontal, page);
    m_seekSlider->setRange(0, 0);
    connect(m_seekSlider, &QSlider::sliderPressed, this, [this]() {
        if (m_stage && m_stage->mpvWidget() && !m_isMusicPlayback) {
            m_stage->showScrubPreview(static_cast<double>(m_seekSlider->value()),
                                      m_stage->mpvWidget()->position(),
                                      m_stage->mpvWidget()->duration());
        }
    });
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_elapsedLabel->setText(formatDuration(static_cast<double>(val)));
        if (m_stage && m_stage->mpvWidget() && !m_isMusicPlayback) {
            m_stage->showScrubPreview(static_cast<double>(val),
                                      m_stage->mpvWidget()->position(),
                                      m_stage->mpvWidget()->duration());
        }
    });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        if (m_stage)
            m_stage->hideScrubPreview();
        if (m_stage && m_stage->mpvWidget()) {
            m_stage->mpvWidget()->seekAbsolute(static_cast<double>(m_seekSlider->value()));
            reportCurrentProgressNow();
        }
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
    m_playPauseBtn = new QPushButton(QStringLiteral(" Pause"), page);
    m_playPauseBtn->setIcon(duoshared::transportIcon(QStringLiteral("pause"), 20, QColor(224, 242, 254)));
    m_playPauseBtn->setIconSize(QSize(20, 20));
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
    connect(back30Btn, &QPushButton::clicked, this, [this]() {
        m_stage->mpvWidget()->seekRelative(-30.0);
        reportCurrentProgressNow();
    });
    connect(back10Btn, &QPushButton::clicked, this, [this]() {
        m_stage->mpvWidget()->seekRelative(-10.0);
        reportCurrentProgressNow();
    });
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() { m_stage->mpvWidget()->togglePause(); });
    connect(fwd10Btn, &QPushButton::clicked, this, [this]() {
        m_stage->mpvWidget()->seekRelative(10.0);
        reportCurrentProgressNow();
    });
    connect(fwd30Btn, &QPushButton::clicked, this, [this]() {
        m_stage->mpvWidget()->seekRelative(30.0);
        reportCurrentProgressNow();
    });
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
        m_userChangedAudio = true;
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
        m_userChangedSub = true;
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
    m_liveHwdecCombo->addItem(QStringLiteral("Auto"), QStringLiteral("auto-safe"));
    m_liveHwdecCombo->addItem(QStringLiteral("Hardware Video"), QStringLiteral("v4l2m2m-copy"));
    m_liveHwdecCombo->addItem(QStringLiteral("Software"), QStringLiteral("no"));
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
    m_liveQualityCombo->addItem(QStringLiteral("10 Mbps (1080p)"), 10);
    m_liveQualityCombo->addItem(QStringLiteral("15 Mbps (1080p High)"), 15);
    m_liveQualityCombo->addItem(QStringLiteral("8 Mbps (1080p)"), 8);
    m_liveQualityCombo->addItem(QStringLiteral("4 Mbps (720p)"), 4);
    m_liveQualityCombo->addItem(QStringLiteral("2 Mbps (Mobile)"), 2);
    m_liveQualityCombo->addItem(QStringLiteral("Original Quality"), 0);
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
    vForm->addRow(QStringLiteral("Video Decode"), m_liveHwdecCombo);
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
        reportCurrentProgressNow();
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
    if (!m_capabilitiesReported) {
        m_capabilitiesReported = true;
        m_client->reportCapabilities();
    }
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
    m_userChangedAudio = false;
    m_userChangedSub = false;
    m_autoAudioApplied = false;
    m_autoSubApplied = false;
    m_autoRetriedTranscodeAudio = false;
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
    m_playPauseBtn->setText(QStringLiteral(" Pause"));
    m_playPauseBtn->setIcon(duoshared::transportIcon(QStringLiteral("pause"), 20, QColor(224, 242, 254)));
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(std::abs(pair.first - 1.0) < 0.01);
    for (const auto &pair : std::as_const(m_aspectBtns))
        pair.second->setChecked(pair.first == QLatin1String("fit"));
    m_syncingControls = false;

    updateEpisodeQueueButtons();
    duoshared::DuoOskWatcher::hideOsk();
    if (m_deckDockedOnStage && m_stage && m_rootLay) {
        m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_rootStack, m_rootLay);
        m_deckDockedOnStage = false;
    }
    m_rootStack->setCurrentIndex(2);
    m_stage->startPlayback(sess, m_cfg.hwdecMode, m_cfg.defaultVolume, m_cfg.subtitleScale);
    m_stage->mpvWidget()->setSpeed(1.0);
    m_stage->mpvWidget()->setAspectMode(QStringLiteral("fit"));
}

void DeckWindow::onScreensChanged(const ScreenAssignment &assignment) {
    if (m_settingsScreenLabel) {
        m_settingsScreenLabel->setText(assignment.dualScreen
                                           ? QStringLiteral("Top Screen + Bottom Screen")
                                           : QStringLiteral("Single Screen"));
    }
}

void DeckWindow::onProbeServer() {
    m_loginErrorLabel->hide();
    m_serverStatusLabel->setText(QStringLiteral("Connecting…"));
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
    m_stage->showWelcome(QStringLiteral("Connected to %1").arg(info.serverName));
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
    m_qcStatusLabel->setText(QStringLiteral("Enter this code in Jellyfin"));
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
    m_qcStatusLabel->setText(QStringLiteral("6-digit sign-in code"));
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
    m_capabilitiesReported = true;
    m_client->reportCapabilities();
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
        list->setSpacing(4);
        list->setIconSize(QSize(kCardThumbW, kCardThumbH));
        list->setGridSize(QSize(kCardGridW, kCardGridH));
        list->setTextElideMode(Qt::ElideRight);
    } else if (mode == QLatin1String("list")) {
        list->setViewMode(QListView::ListMode);
        list->setFlow(QListView::TopToBottom);
        list->setWrapping(false);
        list->setWordWrap(true);
        list->setUniformItemSizes(false);
        list->setSpacing(4);
        list->setIconSize(QSize(kListThumbW, kListThumbH));
        list->setGridSize(QSize());
        list->setTextElideMode(Qt::ElideRight);
    } else {
        list->setViewMode(QListView::ListMode);
        list->setFlow(QListView::TopToBottom);
        list->setWrapping(false);
        list->setWordWrap(true);
        list->setUniformItemSizes(false);
        list->setSpacing(3);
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

void DeckWindow::wireScrollHeaderCollapse(QListWidget *list, int tabIndex) {
    if (!list)
        return;
    auto *sb = list->verticalScrollBar();
    auto *scroller = QScroller::scroller(list->viewport());
    connect(scroller, &QScroller::stateChanged, this, [this, list, tabIndex](QScroller::State st) {
        if (m_updatingCollapse || !m_browseStack || m_browseStack->currentIndex() != tabIndex)
            return;
        if (st == QScroller::Inactive)
            evaluateBrowseHeaderCollapse(list);
    });
    connect(sb, &QScrollBar::sliderReleased, this, [this, list, tabIndex]() {
        if (m_updatingCollapse || !m_browseStack || m_browseStack->currentIndex() != tabIndex)
            return;
        evaluateBrowseHeaderCollapse(list);
    });
    connect(sb, &QScrollBar::valueChanged, this, [this, sb, scroller, tabIndex](int) {
        if (m_updatingCollapse || !m_browseStack || m_browseStack->currentIndex() != tabIndex)
            return;
        // Never mutate header layout while finger is dragging/coasting or holding the scrollbar thumb.
        if ((scroller && scroller->state() != QScroller::Inactive) || sb->isSliderDown())
            return;
        if (m_headerCollapseTimer)
            m_headerCollapseTimer->start(180);
    });
}

void DeckWindow::evaluateBrowseHeaderCollapse(QListWidget *list) {
    if (!list || m_updatingCollapse || !m_browseStack)
        return;
    const int bIdx = m_browseStack->currentIndex();
    if ((bIdx == 0 && list != m_homeList) || (bIdx == 1 && list != m_libList) || (bIdx != 0 && bIdx != 1))
        return;
    if (bIdx == 1 && m_libSearchBar && m_libSearchBar->isVisible())
        return;
    auto *sb = list->verticalScrollBar();
    auto *scroller = QScroller::scroller(list->viewport());
    if (!sb || sb->isSliderDown() || (scroller && scroller->state() != QScroller::Inactive))
        return;
    if (m_collapseCooldown.isValid() && m_collapseCooldown.elapsed() < 400)
        return;

    const int val = sb->value();
    const int maxVal = sb->maximum();
    if (!m_headersCollapsed && val >= 56 && maxVal >= 180) {
        setHeadersCollapsed(true);
    } else if (m_headersCollapsed && val == 0) {
        setHeadersCollapsed(false);
    }
}

void DeckWindow::setHeadersCollapsed(bool collapsed) {
    if (m_headerCollapseTimer)
        m_headerCollapseTimer->stop();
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
    m_collapseCooldown.restart();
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
        if (m_stickySortBtn)
            m_stickySortBtn->hide();
        m_stickySearchBtn->hide();
    } else if (bIdx == 1) {
        m_stickyTitleLabel->setText(m_libBreadcrumbLabel ? m_libBreadcrumbLabel->text() : QStringLiteral("Libraries"));
        const bool canBack = m_libBackBtn && m_libBackBtn->isEnabled();
        m_stickyBackBtn->setVisible(canBack);
        if (m_stickySortBtn) {
            m_stickySortBtn->setText(sortModeButtonText(m_libSortMode));
            m_stickySortBtn->show();
        }
        m_stickySearchBtn->show();
    }
    if (m_stickyViewBtn)
        m_stickyViewBtn->setText(viewModeButtonText(normalizeViewMode(m_cfg.libraryViewMode)));
}

void DeckWindow::setMusicSubBarExpanded(bool expanded, bool animate) {
    if (!m_musicSubBar)
        return;
    const int targetH = expanded ? 45 : 0;
    const bool alreadyThere = (m_musicSubExpanded == expanded) &&
                              (expanded ? (m_musicSubBar->isVisible() && m_musicSubBar->maximumHeight() == targetH)
                                        : !m_musicSubBar->isVisible());
    m_musicSubExpanded = expanded;
    if (alreadyThere)
        return;

    if (m_musicSubAnim)
        m_musicSubAnim->stop();

    if (!animate || !m_musicSubAnim) {
        m_musicSubBar->setMaximumHeight(targetH);
        m_musicSubBar->setVisible(expanded);
        return;
    }

    const int curH = m_musicSubBar->isVisible() ? m_musicSubBar->maximumHeight() : 0;
    if (expanded)
        m_musicSubBar->show();
    if (curH == targetH) {
        if (!expanded)
            m_musicSubBar->hide();
        return;
    }
    m_musicSubAnim->setStartValue(curH);
    m_musicSubAnim->setEndValue(targetH);
    m_musicSubAnim->start();
}

QString DeckWindow::sortLetterForTitle(const QString &title) {
    QString s = title.trimmed();
    if (s.isEmpty())
        return QStringLiteral("#");
    // Match Jellyfin SortName order by ignoring leading English articles
    static const QStringList kArticles = {QStringLiteral("the "), QStringLiteral("an "), QStringLiteral("a ")};
    const QString lower = s.toLower();
    for (const QString &art : kArticles) {
        if (lower.startsWith(art) && s.size() > art.size()) {
            s = s.mid(art.size()).trimmed();
            break;
        }
    }
    for (const QChar &ch : s) {
        if (ch.isLetter())
            return QString(ch.toUpper());
        if (ch.isDigit())
            return QStringLiteral("#");
    }
    return QStringLiteral("#");
}

void DeckWindow::updateLibraryAlphabetBadge() {
    if (!m_alphaOverlay || !m_libList)
        return;
    // Alphabetical letter markers only apply when sorted A-Z
    if (m_libSortMode != 0) {
        m_alphaOverlay->hideImmediate();
        return;
    }
    QScrollBar *sb = m_libList->verticalScrollBar();
    if (!sb || sb->maximum() <= 0 || m_libItems.size() < 4) {
        m_alphaOverlay->hideImmediate();
        return;
    }
    // Only show the A-Z jump badge while actively scrubbing the side scrollbar
    // (never during manual center-screen touch scrolling).
    if (!sb->isSliderDown())
        return;
    // Determine the top-most visible item in the viewport
    int row = -1;
    if (QListWidgetItem *topIt = m_libList->itemAt(QPoint(24, 24))) {
        row = m_libList->row(topIt);
    } else {
        const double ratio = static_cast<double>(sb->value()) / static_cast<double>(sb->maximum());
        row = std::clamp(static_cast<int>(std::lround(ratio * (m_libItems.size() - 1))),
                         0, static_cast<int>(m_libItems.size() - 1));
    }
    if (row < 0 || row >= m_libItems.size())
        return;

    const double ratio = static_cast<double>(sb->value()) / static_cast<double>(sb->maximum());
    const QString letter = sortLetterForTitle(m_libItems[row].name);
    const QString posText = QStringLiteral("%1 / %2").arg(row + 1).arg(m_libItems.size());
    m_alphaOverlay->showLetter(letter, posText, ratio, sb->isSliderDown());
}

QString DeckWindow::sortModeButtonText(int sortMode) {
    if (sortMode == 1)
        return QStringLiteral("Sort: Newest");
    if (sortMode == 2)
        return QStringLiteral("Sort: Year");
    return QStringLiteral("Sort: A–Z");
}

QString DeckWindow::includeTypesForLibraryView(const LibraryView &v) {
    const QString ct = v.collectionType.trimmed().toLower();
    if (ct == QLatin1String("movies"))
        return QStringLiteral("Movie");
    if (ct == QLatin1String("tvshows"))
        return QStringLiteral("Series");
    if (ct == QLatin1String("musicvideos"))
        return QStringLiteral("MusicVideo");
    if (ct == QLatin1String("boxsets"))
        return QStringLiteral("BoxSet");
    if (ct == QLatin1String("playlists"))
        return QStringLiteral("Playlist");
    return QString();
}

QVector<MediaItem> DeckWindow::deduplicateItems(const QVector<MediaItem> &items, QSet<QString> *seenIds) {
    QSet<QString> localSeen;
    QSet<QString> &seen = seenIds ? *seenIds : localSeen;
    QVector<MediaItem> out;
    out.reserve(items.size());
    for (const auto &it : items) {
        if (!it.id.isEmpty()) {
            if (seen.contains(it.id))
                continue;
            seen.insert(it.id);
        }
        out.append(it);
    }
    return out;
}

void DeckWindow::cycleLibrarySortMode() {
    m_libSortMode = (m_libSortMode + 1) % 3;
    updateLibraryFilterButtons();
    if (m_libSortMode != 0 && m_alphaOverlay)
        m_alphaOverlay->hideImmediate();
    fetchCurrentLibraryLevel();
}

void DeckWindow::updateLibraryFilterButtons() {
    if (m_libFilterBtn) {
        m_libFilterBtn->setChecked(m_libFilterMode != 0);
        if (m_libFilterMode == 1)
            m_libFilterBtn->setText(QStringLiteral("Unwatched"));
        else if (m_libFilterMode == 2)
            m_libFilterBtn->setText(QStringLiteral("♥ Favorites"));
        else
            m_libFilterBtn->setText(QStringLiteral("All"));
    }
    const QString sortLabel = sortModeButtonText(m_libSortMode);
    if (m_libSortBtn)
        m_libSortBtn->setText(sortLabel);
    if (m_stickySortBtn)
        m_stickySortBtn->setText(sortLabel);
}

void DeckWindow::setLibraryLoading(bool loading, const QString &label) {
    m_libLoading = loading;
    if (m_libLoadingBar)
        m_libLoadingBar->setVisible(loading);
    if (loading && !label.isEmpty() && m_libBreadcrumbLabel)
        m_libBreadcrumbLabel->setText(QStringLiteral("Loading %1…").arg(label));
}

void DeckWindow::fetchCurrentLibraryLevel() {
    if (!m_client)
        return;
    const quint64 gen = ++m_libraryRequestGen;
    m_libTotalCount = 0;
    m_libNextStartIndex = 0;
    m_libLoadingMore = false;
    QString filters;
    if (m_libFilterMode == 1)
        filters = QStringLiteral("IsUnplayed");
    else if (m_libFilterMode == 2)
        filters = QStringLiteral("IsFavorite");
    QString sortBy = QStringLiteral("SortName");
    QString sortOrder = QStringLiteral("Ascending");
    if (m_libSortMode == 1) {
        sortBy = QStringLiteral("DateCreated");
        sortOrder = QStringLiteral("Descending");
    } else if (m_libSortMode == 2) {
        sortBy = QStringLiteral("ProductionYear,SortName");
        sortOrder = QStringLiteral("Descending");
    }

    if (!m_activeLibSearchTerm.isEmpty()) {
        const QString scopeId = m_activeLibrary.id.isEmpty()
                                    ? (m_browsePath.isEmpty() ? QString() : m_browsePath.first().parentId)
                                    : m_activeLibrary.id;
        const QString types = isMusicView(m_activeLibrary)
                                  ? QStringLiteral("MusicArtist,MusicAlbum,Audio,Playlist")
                                  : includeTypesForLibraryView(m_activeLibrary);
        setLibraryLoading(true);
        m_client->fetchItems(QStringLiteral("lib:%1").arg(gen), scopeId, types, m_activeLibSearchTerm, 0, 100,
                             sortBy, sortOrder, filters);
        return;
    }

    if (m_browsePath.isEmpty())
        return;
    const auto &top = m_browsePath.last();
    if (top.includeTypes == QLatin1String("__similar__")) {
        m_pendingSimilarGen = gen;
        setLibraryLoading(true, top.title);
        m_client->fetchSimilar(top.parentId, 24);
        return;
    }
    // Preserve natural season/episode order when browsing inside a Series/Season
    const bool insideDrilldown = (m_browsePath.size() > 1);
    setLibraryLoading(true, top.title);
    m_client->fetchItems(QStringLiteral("lib:%1").arg(gen),
                         top.parentId,
                         top.includeTypes,
                         QString(),
                         0,
                         250,
                         insideDrilldown ? QStringLiteral("SortName") : sortBy,
                         insideDrilldown ? QStringLiteral("Ascending") : sortOrder,
                         insideDrilldown ? QString() : filters);
}

void DeckWindow::fetchNextLibraryPage() {
    const int nextStart = std::max(m_libNextStartIndex, static_cast<int>(m_libItems.size()));
    if (!m_client || m_libLoading || m_libLoadingMore || nextStart >= m_libTotalCount)
        return;
    if (!m_activeLibSearchTerm.isEmpty() || m_browsePath.isEmpty())
        return;
    const auto &top = m_browsePath.last();
    if (top.includeTypes == QLatin1String("__similar__"))
        return;

    QString filters;
    if (m_libFilterMode == 1)
        filters = QStringLiteral("IsUnplayed");
    else if (m_libFilterMode == 2)
        filters = QStringLiteral("IsFavorite");
    QString sortBy = QStringLiteral("SortName");
    QString sortOrder = QStringLiteral("Ascending");
    if (m_libSortMode == 1) {
        sortBy = QStringLiteral("DateCreated");
        sortOrder = QStringLiteral("Descending");
    } else if (m_libSortMode == 2) {
        sortBy = QStringLiteral("ProductionYear,SortName");
        sortOrder = QStringLiteral("Descending");
    }
    const bool insideDrilldown = (m_browsePath.size() > 1);
    m_libLoadingMore = true;
    m_client->fetchItems(QStringLiteral("lib-more:%1").arg(m_libraryRequestGen),
                         top.parentId,
                         top.includeTypes,
                         QString(),
                         nextStart,
                         250,
                         insideDrilldown ? QStringLiteral("SortName") : sortBy,
                         insideDrilldown ? QStringLiteral("Ascending") : sortOrder,
                         insideDrilldown ? QString() : filters);
}

void DeckWindow::selectLibraryView(const LibraryView &v) {
    m_activeLibrary = v;
    m_activeLibSearchTerm.clear();
    if (m_alphaOverlay)
        m_alphaOverlay->hideImmediate();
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
    setMusicSubBarExpanded(music, true);
    if (music) {
        // Restore the user's remembered Music sorting/sub-tab (Artists & Library / Albums / Playlists)
        m_musicSubSection = musicSubTabIndex(m_cfg.musicSubTab);
        switchMusicSubSection(m_musicSubSection, false);
        return;
    }

    m_browsePath = {{v.name, v.id, includeTypesForLibraryView(v)}};
    m_libBreadcrumbLabel->setText(v.name);
    m_libBackBtn->setEnabled(false);
    updateStickyBar();
    fetchCurrentLibraryLevel();
}

void DeckWindow::switchMusicSubSection(int idx, bool persist) {
    if (!isMusicView(m_activeLibrary))
        return;
    m_musicSubSection = std::clamp(idx, 0, 2);
    if (persist) {
        m_cfg.musicSubTab = musicSubTabKey(m_musicSubSection);
        saveConfig();
    }
    m_musicLibraryBtn->setChecked(m_musicSubSection == 0);
    m_musicAlbumsBtn->setChecked(m_musicSubSection == 1);
    m_musicPlaylistsBtn->setChecked(m_musicSubSection == 2);
    m_activeLibSearchTerm.clear();
    if (m_libSearchEdit)
        m_libSearchEdit->clear();
    setHeadersCollapsed(false);

    if (m_musicSubSection == 0) {
        m_browsePath = {{m_activeLibrary.name, m_activeLibrary.id, QString()}};
        m_libBreadcrumbLabel->setText(m_activeLibrary.name);
        m_libBackBtn->setEnabled(false);
    } else if (m_musicSubSection == 1) {
        const QString title = QStringLiteral("%1 > Albums").arg(m_activeLibrary.name);
        m_browsePath = {{title, m_activeLibrary.id, QStringLiteral("MusicAlbum")}};
        m_libBreadcrumbLabel->setText(title);
        m_libBackBtn->setEnabled(false);
    } else {
        const QString title = QStringLiteral("%1 > Playlists").arg(m_activeLibrary.name);
        if (!m_playlistsView.id.isEmpty()) {
            m_browsePath = {{title, m_playlistsView.id, QString()}};
            m_libBreadcrumbLabel->setText(title);
            m_libBackBtn->setEnabled(false);
        } else {
            m_browsePath = {{title, QString(), QStringLiteral("Playlist")}};
            m_libBreadcrumbLabel->setText(title);
            m_libBackBtn->setEnabled(false);
        }
    }
    updateStickyBar();
    fetchCurrentLibraryLevel();
}

void DeckWindow::openMusicCollectionOnStage(const MediaItem &collection, bool autoPlay, bool shuffle) {
    m_viewedMusicCollection = collection;
    m_viewedMusicTracks.clear();
    m_pendingAutoPlayMusic = autoPlay;
    m_pendingMusicShuffle = shuffle;
    if (m_stage)
        m_stage->showMusicAlbum(collection, {}, true);
    if (m_client && !collection.id.isEmpty())
        m_client->fetchItems(QStringLiteral("music-stage"), collection.id, {}, {}, 0, 500);
}

void DeckWindow::playMusicTrackFromQueue(const QVector<MediaItem> &queue, int index) {
    if (queue.isEmpty() || index < 0 || index >= queue.size())
        return;
    m_musicQueue = queue;
    m_musicQueueIndex = index;
    const MediaItem &track = m_musicQueue[index];
    if (m_stage) {
        m_stage->setMusicLyrics(track.id, {});
        m_stage->updateMusicNowPlaying(track, QStringLiteral("Connecting..."));
    }
    if (m_client && !track.id.isEmpty())
        m_client->fetchLyrics(track.id);
    playBrowseItem(track, -1, 0.0);
}

void DeckWindow::playMusicOffset(int delta) {
    if (m_musicQueue.isEmpty() || m_musicQueueIndex < 0)
        return;
    int next = m_musicQueueIndex + delta;
    if (next < 0) {
        if (m_stage && m_stage->isMusicRepeatEnabled())
            next = m_musicQueue.size() - 1;
        else
            next = 0;
    } else if (next >= m_musicQueue.size()) {
        if (m_stage && m_stage->isMusicRepeatEnabled())
            next = 0;
        else {
            stopMusicPlayback();
            return;
        }
    }
    playMusicTrackFromQueue(m_musicQueue, next);
}

void DeckWindow::stopMusicPlayback() {
    m_progressReportTimer->stop();
    deactivateCinemaDim();
    if (m_hasActiveSession && m_isMusicPlayback && m_stage && m_stage->mpvWidget()) {
        if (!m_activeSession.isLocalTest)
            m_client->reportPlaybackStopped(m_activeSession, m_stage->mpvWidget()->position());
        m_stage->mpvWidget()->stop();
    }
    m_isMusicPlayback = false;
    m_hasActiveSession = false;
    m_musicQueueIndex = -1;
    if (m_stage)
        m_stage->setMusicStopped();
    updateActivePlayerBanner();
    syncAudioKeepAwakeFlag();
    if (!m_cfg.stopReturnsToLastSpot && !m_closing && m_rootStack && m_rootStack->currentIndex() == 1)
        switchBrowseTab(0);
}

QString DeckWindow::audioKeepAwakePidPath() {
    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty())
        runtimeDir = QStringLiteral("/run/user/%1").arg(static_cast<qulonglong>(::getuid()));
    return runtimeDir + QStringLiteral("/duo-audio-keepawake.pid");
}

void DeckWindow::syncAudioKeepAwakeFlag() {
    const QString path = audioKeepAwakePidPath();
    const bool paused = (m_stage && m_stage->mpvWidget()) ? m_stage->mpvWidget()->isPaused() : false;
    const bool shouldKeepAwake = m_isMusicPlayback && m_hasActiveSession && !paused &&
                                 m_cfg.backgroundMusicLidClosed && !m_closing;
    if (shouldKeepAwake) {
        QFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            f.write(QByteArray::number(static_cast<qint64>(::getpid())));
            f.write("\n");
        }
    } else {
        QFile::remove(path);
    }
}

void DeckWindow::promptBackgroundMusicPlay() {
    if (m_viewedMusicTracks.isEmpty() && !m_isMusicPlayback)
        return;

    QMessageBox box(m_stage ? static_cast<QWidget *>(m_stage) : static_cast<QWidget *>(this));
    box.setWindowTitle(QStringLiteral("Background Play"));
    box.setText(QStringLiteral("Do you want to do background play?"));
    const QString lidNote = m_cfg.backgroundMusicLidClosed
                                ? QStringLiteral("Lid-closed low-power mode is ON (screens turn off while music continues).")
                                : QStringLiteral("Lid-closed low-power mode is OFF (can be enabled in Settings).");
    box.setInformativeText(QStringLiteral(
                               "DuoFin will minimize both windows and keep playing your music queue in the background.\n\n%1")
                               .arg(lidNote));
    box.setStyleSheet(deckStyleSheet(parseThemeMode(m_cfg.themeMode)));
    auto *yesBtn = box.addButton(QStringLiteral("Yes — Background Play"), QMessageBox::AcceptRole);
    yesBtn->setObjectName(QStringLiteral("PrimaryButton"));
    box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == yesBtn)
        activateBackgroundMusicPlay();
}

void DeckWindow::activateBackgroundMusicPlay() {
    if (!m_isMusicPlayback && !m_viewedMusicTracks.isEmpty())
        playMusicTrackFromQueue(m_viewedMusicTracks, 0);
    deactivateCinemaDim();
    syncAudioKeepAwakeFlag();

    const QString title = m_isMusicPlayback && !m_activeSession.item.name.isEmpty()
                              ? m_activeSession.item.name
                              : (!m_viewedMusicCollection.name.isEmpty() ? m_viewedMusicCollection.name : QStringLiteral("Music"));
    QProcess::startDetached(QStringLiteral("notify-send"),
                            {QStringLiteral("-t"), QStringLiteral("2500"),
                             QStringLiteral("DuoFin Background Play"),
                             QStringLiteral("Playing %1 in the background").arg(title)});
    if (m_stage)
        m_stage->showMinimized();
    showMinimized();
}

void DeckWindow::restoreBottomBacklight() {
    if (!m_bottomBacklightDimmed)
        return;
    m_bottomBacklightDimmed = false;
    const int restoreLvl = std::clamp(m_savedBottomBacklight, 30, 255);
    if (QFileInfo::exists(QStringLiteral("/usr/local/bin/duo-bottom-backlight"))) {
        QProcess::startDetached(QStringLiteral("sudo"),
                                {QStringLiteral("-n"),
                                 QStringLiteral("/usr/local/bin/duo-bottom-backlight"),
                                 QStringLiteral("set"),
                                 QString::number(restoreLvl)});
    }
}

void DeckWindow::updateCinemaDimDetails() {
    if (!m_dimOverlay)
        return;
    if (!m_hasActiveSession) {
        m_dimOverlay->setMediaDetails(QString(), QString(), QString(), m_cfg.cinemaDimShowDetails);
        return;
    }

    if (m_isMusicPlayback) {
        const auto &tr = m_activeSession.item;
        const QString song = tr.name.isEmpty() ? QStringLiteral("Audio Track") : tr.name;
        QStringList artistAlbum;
        const QString artist = !tr.albumArtist.isEmpty() ? tr.albumArtist : m_viewedMusicCollection.albumArtist;
        const QString album = !tr.albumName.isEmpty() ? tr.albumName : m_viewedMusicCollection.name;
        if (!artist.isEmpty())
            artistAlbum.append(artist);
        if (!album.isEmpty())
            artistAlbum.append(album);

        QStringList playbackInfo;
        if (m_musicQueueIndex >= 0 && !m_musicQueue.isEmpty())
            playbackInfo.append(QStringLiteral("Track %1 of %2").arg(m_musicQueueIndex + 1).arg(m_musicQueue.size()));
        playbackInfo.append(m_activeSession.isDirectPlay ? QStringLiteral("Direct Play") : QStringLiteral("Transcode"));
        if (!tr.mediaSummary.isEmpty())
            playbackInfo.append(tr.mediaSummary);
        m_dimOverlay->setMediaDetails(song,
                                      artistAlbum.join(QStringLiteral(" · ")),
                                      playbackInfo.join(QStringLiteral(" · ")),
                                      m_cfg.cinemaDimShowDetails);
    } else {
        const QString title = m_activeSession.item.displayTitle();
        const QString audioName = (m_audioCombo && m_audioCombo->count() > 0)
                                      ? m_audioCombo->currentText()
                                      : QStringLiteral("Default");
        const QString subName = (m_subCombo && m_subCombo->count() > 0)
                                    ? m_subCombo->currentText()
                                    : QStringLiteral("Off");
        const QString tracksLine = QStringLiteral("Audio: %1   ·   Subtitles: %2").arg(audioName, subName);
        m_dimOverlay->setMediaDetails(title, tracksLine, m_lastStatsText, m_cfg.cinemaDimShowDetails);
    }
}

void DeckWindow::activateCinemaDim() {
    if (!m_dimOverlay)
        return;
    m_dimOverlay->setHoldToUnlock(m_cfg.cinemaDimHoldToUnlock);
    updateCinemaDimDetails();
    if (m_stage && m_stage->mpvWidget())
        m_dimOverlay->updateStatus(m_stage->mpvWidget()->position(), m_stage->mpvWidget()->duration());

    if (m_cfg.cinemaDimHardwareBacklight && !m_bottomBacklightDimmed &&
        QFileInfo::exists(QStringLiteral("/sys/class/backlight/serial0-0/brightness")) &&
        QFileInfo::exists(QStringLiteral("/usr/local/bin/duo-bottom-backlight"))) {
        QFile bf(QStringLiteral("/sys/class/backlight/serial0-0/brightness"));
        if (bf.open(QIODevice::ReadOnly)) {
            bool ok = false;
            const int cur = QString::fromUtf8(bf.readAll()).trimmed().toInt(&ok);
            if (ok && cur > 0)
                m_savedBottomBacklight = cur;
        }
        m_bottomBacklightDimmed = true;
        QProcess::startDetached(QStringLiteral("sudo"),
                                {QStringLiteral("-n"),
                                 QStringLiteral("/usr/local/bin/duo-bottom-backlight"),
                                 QStringLiteral("set"),
                                 QStringLiteral("1")});
    }

    m_dimOverlay->setGeometry(rect());
    m_dimOverlay->show();
    m_dimOverlay->raise();
    m_dimOverlay->setFocus();
}

void DeckWindow::deactivateCinemaDim() {
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->hide();
    restoreBottomBacklight();
}

void DeckWindow::updateActivePlayerBanner() {
    if (!m_activePlayerBanner || !m_returnToPlayerBtn)
        return;
    const bool oskOpen = m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    const bool showBanner = m_hasActiveSession && m_rootStack && m_rootStack->currentIndex() == 1 && !oskOpen;
    m_activePlayerBanner->setVisible(showBanner);
    if (m_actionBar && m_browseStack) {
        const bool showAction = !showBanner && (m_browseStack->currentIndex() < 2) && !oskOpen;
        m_actionBar->setVisible(showAction);
    }
    if (!showBanner)
        return;

    const bool paused = (m_stage && m_stage->mpvWidget()) ? m_stage->mpvWidget()->isPaused() : false;
    QString title = m_activeSession.item.displayTitle();
    if (title.size() > 38)
        title = title.left(35) + QStringLiteral("...");

    if (m_isMusicPlayback) {
        m_returnToPlayerBtn->setText(
            title.isEmpty() ? QStringLiteral("♪ Back to Music Player")
                            : QStringLiteral("♪ Back to Music Player  ·  %1").arg(title));
    } else {
        m_returnToPlayerBtn->setText(
            title.isEmpty() ? QStringLiteral("▶ Back to Active Player")
                            : QStringLiteral("▶ Back to Active Player  ·  %1").arg(title));
    }
    if (m_bannerPauseBtn) {
        m_bannerPauseBtn->setText(QString());
        m_bannerPauseBtn->setIcon(duoshared::transportIcon(paused ? QStringLiteral("play") : QStringLiteral("pause"),
                                                           20, QColor(220, 227, 238)));
    }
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
    const QString scopeName = m_activeLibrary.name.isEmpty() ? QStringLiteral("Library") : m_activeLibrary.name;
    m_libBreadcrumbLabel->setText(QStringLiteral("%1 · Search: \"%2\"").arg(scopeName, term));
    m_libBackBtn->setEnabled(true);
    updateStickyBar();
    fetchCurrentLibraryLevel();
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
            fetchCurrentLibraryLevel();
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
            m_stage->showWelcome(QStringLiteral("Session expired"));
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
    m_resumeItems = deduplicateItems(items);
    if (m_pendingHomeRefreshAfterStop)
        applyLocalResumeOverlay(m_resumeItems);
    if (m_homeSection == 0)
        populateItemList(m_homeList, m_resumeItems);
    if (!m_resumeItems.isEmpty() && !m_hasSelectedItem)
        m_stage->showShowcaseItem(m_resumeItems.first());
}

void DeckWindow::onNextUpLoaded(bool ok, const QVector<MediaItem> &items, const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    m_nextUpItems = deduplicateItems(items);
    if (m_pendingHomeRefreshAfterStop)
        applyLocalResumeOverlay(m_nextUpItems);
    if (m_homeSection == 1)
        populateItemList(m_homeList, m_nextUpItems);
}

void DeckWindow::onLatestLoaded(bool ok, const QVector<MediaItem> &items, const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    m_latestItems = deduplicateItems(items);
    if (m_pendingHomeRefreshAfterStop)
        applyLocalResumeOverlay(m_latestItems);
    if (m_homeSection == 2)
        populateItemList(m_homeList, m_latestItems);
    if (!m_latestItems.isEmpty() && m_resumeItems.isEmpty() && !m_hasSelectedItem)
        m_stage->showShowcaseItem(m_latestItems.first());
}

void DeckWindow::onItemsLoaded(const QString &contextKey,
                               bool ok,
                               const QVector<MediaItem> &items,
                               int totalCount,
                               const QString &error) {
    Q_UNUSED(error);
    const bool isLibInit = (contextKey == QLatin1String("lib")) ||
                           contextKey.startsWith(QLatin1String("lib:"));
    const bool isLibMore = (contextKey == QLatin1String("lib-more")) ||
                           contextKey.startsWith(QLatin1String("lib-more:"));

    if (isLibInit && contextKey.startsWith(QLatin1String("lib:"))) {
        bool genOk = false;
        const quint64 gen = contextKey.mid(4).toULongLong(&genOk);
        if (!genOk || gen != m_libraryRequestGen)
            return; // Drop stale in-flight library response
    }
    if (isLibMore && contextKey.startsWith(QLatin1String("lib-more:"))) {
        bool genOk = false;
        const quint64 gen = contextKey.mid(9).toULongLong(&genOk);
        if (!genOk || gen != m_libraryRequestGen)
            return; // Drop stale in-flight pagination response
    }

    if (isLibInit) {
        setLibraryLoading(false);
        if (!m_activeLibSearchTerm.isEmpty()) {
            const QString scopeName = m_activeLibrary.name.isEmpty() ? QStringLiteral("Library") : m_activeLibrary.name;
            m_libBreadcrumbLabel->setText(QStringLiteral("%1 · Search: \"%2\"").arg(scopeName, m_activeLibSearchTerm));
        } else if (!m_browsePath.isEmpty()) {
            QStringList crumbs;
            for (const auto &lvl : std::as_const(m_browsePath))
                crumbs.append(lvl.title);
            m_libBreadcrumbLabel->setText(crumbs.join(QStringLiteral(" > ")));
        }
        updateStickyBar();
    }
    if (!ok) {
        if (isLibMore)
            m_libLoadingMore = false;
        return;
    }

    if (isLibMore) {
        m_libLoadingMore = false;
        if (items.isEmpty())
            return;
        m_libNextStartIndex = std::max(m_libNextStartIndex, static_cast<int>(m_libItems.size())) + items.size();
        if (totalCount > m_libTotalCount)
            m_libTotalCount = totalCount;
        QVector<MediaItem> uniquePage = deduplicateItems(items, &m_libItemIds);
        if (uniquePage.isEmpty())
            return;
        const int startRow = m_libItems.size();
        applyLocalResumeOverlay(uniquePage);
        for (const auto &it : uniquePage)
            m_libItems.append(it);
        appendItemList(m_libList, uniquePage, startRow);
        return;
    }

    if (isLibInit) {
        m_libItemIds.clear();
        m_libItems = deduplicateItems(items, &m_libItemIds);
        m_libNextStartIndex = items.size();
        m_libTotalCount = std::max(totalCount, m_libNextStartIndex);
        m_libLoadingMore = false;
        applyLocalResumeOverlay(m_libItems);
        populateItemList(m_libList, m_libItems);
        syncOskUiState();
    } else if (contextKey == QLatin1String("music-stage")) {
        const QVector<MediaItem> dedup = deduplicateItems(items);
        QVector<MediaItem> tracks;
        tracks.reserve(dedup.size());
        for (const auto &it : dedup) {
            if (it.type == QLatin1String("Audio") || !it.canBrowseChildren())
                tracks.append(it);
        }
        m_viewedMusicTracks = tracks;
        if (m_stage)
            m_stage->setMusicTracks(m_viewedMusicCollection.id, m_viewedMusicTracks);
        if (m_pendingAutoPlayMusic) {
            m_pendingAutoPlayMusic = false;
            if (!m_viewedMusicTracks.isEmpty()) {
                QVector<MediaItem> q = m_viewedMusicTracks;
                if (m_pendingMusicShuffle && q.size() > 1) {
                    for (int i = q.size() - 1; i > 0; --i) {
                        const int j = QRandomGenerator::global()->bounded(i + 1);
                        std::swap(q[i], q[j]);
                    }
                }
                playMusicTrackFromQueue(q, 0);
            }
        }
    } else if (contextKey == QLatin1String("queue")) {
        m_episodeQueue = deduplicateItems(items);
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
        if (mode == QLatin1String("cards")) {
            rowItem->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            rowItem->setSizeHint(QSize(kCardGridW - 8, kCardGridH - 8));
        }
        list->addItem(rowItem);

        const QString posterId = item.posterTargetId();
        if (!posterId.isEmpty()) {
            const QString key = QStringLiteral("%1_Primary_%2").arg(posterId).arg(reqW);
            m_thumbTargets[key].append(ThumbTarget{list, row});
            m_client->requestImage(posterId, QStringLiteral("Primary"), reqW);
        }
    }
}

void DeckWindow::appendItemList(QListWidget *list, const QVector<MediaItem> &items, int startRow) {
    if (!list || items.isEmpty())
        return;
    const QString mode = normalizeViewMode(m_cfg.libraryViewMode);
    const QSize thumbSz = thumbSizeForMode(mode);
    const int reqW = requestWidthForMode(mode);
    const QIcon fallback = placeholderThumbIcon(thumbSz);

    for (int i = 0; i < items.size(); ++i) {
        const auto &item = items[i];
        const int row = startRow + i;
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
        if (mode == QLatin1String("cards")) {
            rowItem->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            rowItem->setSizeHint(QSize(kCardGridW - 8, kCardGridH - 8));
        }
        list->addItem(rowItem);

        const QString posterId = item.posterTargetId();
        if (!posterId.isEmpty() && m_client) {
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
    m_actionBar->setVisible(clamped < 2 && !oskOpen && !m_hasActiveSession);
    updateActivePlayerBanner();
    updateStickyBar();
    syncOskUiState();
}

void DeckWindow::updateActionBar(const MediaItem &item) {
    m_selectedItem = item;
    m_hasSelectedItem = true;
    m_selectedSummaryLabel->setText(item.displayTitle());

    const bool canRate = !item.id.isEmpty() && item.id != QLatin1String("local-test");
    if (m_favItemBtn) {
        const QSignalBlocker blocker(m_favItemBtn);
        m_favItemBtn->setVisible(canRate);
        m_favItemBtn->setChecked(item.isFavorite);
        m_favItemBtn->setText(item.isFavorite ? QStringLiteral("♥") : QStringLiteral("♡"));
    }
    if (m_playedItemBtn) {
        const bool showPlayed = canRate && item.type != QLatin1String("MusicArtist") &&
                                item.type != QLatin1String("Playlist");
        const QSignalBlocker blocker(m_playedItemBtn);
        m_playedItemBtn->setVisible(showPlayed);
        m_playedItemBtn->setChecked(item.played);
        m_playedItemBtn->setText(item.played ? QStringLiteral("✓") : QStringLiteral("○"));
    }
    if (m_similarItemBtn) {
        const bool showSim = canRate && (item.type == QLatin1String("Movie") ||
                                         item.type == QLatin1String("Series") ||
                                         item.type == QLatin1String("MusicAlbum") ||
                                         item.type == QLatin1String("MusicArtist"));
        m_similarItemBtn->setVisible(showSim);
    }

    if (item.type == QLatin1String("MusicAlbum") || item.type == QLatin1String("Playlist")) {
        openMusicCollectionOnStage(item, false, false);
        m_openItemBtn->hide();
        m_playItemBtn->setText(item.type == QLatin1String("Playlist")
                                   ? QStringLiteral("▶ Play Playlist")
                                   : QStringLiteral("▶ Play Album"));
        m_playItemBtn->setEnabled(true);
        return;
    }

    if (item.type == QLatin1String("Audio")) {
        if (m_viewedMusicCollection.id != item.albumId || m_viewedMusicTracks.isEmpty()) {
            MediaItem col;
            col.id = !item.albumId.isEmpty() ? item.albumId : item.id;
            col.name = !item.albumName.isEmpty() ? item.albumName : item.name;
            col.type = QStringLiteral("MusicAlbum");
            col.albumArtist = item.albumArtist;
            col.productionYear = item.productionYear;
            col.primaryImageTag = !item.albumPrimaryImageTag.isEmpty() ? item.albumPrimaryImageTag : item.primaryImageTag;
            QVector<MediaItem> tracks;
            for (const auto &cand : std::as_const(m_libItems)) {
                if (cand.type == QLatin1String("Audio"))
                    tracks.append(cand);
            }
            if (tracks.isEmpty())
                tracks.append(item);
            m_viewedMusicCollection = col;
            m_viewedMusicTracks = tracks;
            if (m_stage)
                m_stage->showMusicAlbum(col, tracks, false);
        }
        m_openItemBtn->hide();
        m_playItemBtn->setText(QStringLiteral("▶ Play Song"));
        m_playItemBtn->setEnabled(true);
        return;
    }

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
    fetchCurrentLibraryLevel();
}

void DeckWindow::playBrowseItem(const MediaItem &item, int overrideBitrateMbps, double overridePosSec, int audioStreamIndex) {
    cancelNextUpCountdown();
    if (m_rootStack && m_rootStack->currentIndex() == 1 && m_browseStack) {
        const int tab = m_browseStack->currentIndex();
        if (tab == 0 || tab == 1) {
            m_prePlayBrowseTab = tab;
            if (m_homeList) {
                m_prePlayHomeRow = m_homeList->currentRow();
                m_prePlayHomeScroll = m_homeList->verticalScrollBar() ? m_homeList->verticalScrollBar()->value() : 0;
            }
            if (m_libList) {
                m_prePlayLibRow = m_libList->currentRow();
                m_prePlayLibScroll = m_libList->verticalScrollBar() ? m_libList->verticalScrollBar()->value() : 0;
            }
        }
    }
    if (audioStreamIndex < 0)
        m_autoRetriedTranscodeAudio = false;
    double effectivePosSec = overridePosSec;
    if (effectivePosSec < 0.0 && !item.id.isEmpty() && m_localResumeTicks.contains(item.id)) {
        effectivePosSec = static_cast<double>(m_localResumeTicks.value(item.id)) / 10000000.0;
    }
    const int bitrate = (overrideBitrateMbps >= 0) ? overrideBitrateMbps : m_cfg.maxBitrateMbps;
    m_playTitleLabel->setText(item.displayTitle());
    m_lastStatsText = QStringLiteral("Requesting stream from Jellyfin...");
    m_playStatsLabel->setText(m_lastStatsText);
    m_client->requestPlayback(item, bitrate, effectivePosSec, audioStreamIndex);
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
        const double prevPos = m_stage->mpvWidget()->position();
        const double prevDur = m_stage->mpvWidget()->duration();
        if (m_activeSession.item.id != session.item.id)
            recordLocalPlaybackPosition(m_activeSession.item.id, prevPos, prevDur);
        m_client->reportPlaybackStopped(m_activeSession, prevPos);
    }

    const bool isAudio = (session.item.type == QLatin1String("Audio"));
    if (!isAudio && !session.isDirectPlay && !session.isLocalTest &&
        session.audioTracks.size() > 1 && session.audioStreamIndex < 0 && !m_autoRetriedTranscodeAudio) {
        int serverDefaultIdx = -1;
        for (const auto &a : session.audioTracks) {
            if (a.isDefault) {
                serverDefaultIdx = a.index;
                break;
            }
        }
        if (serverDefaultIdx < 0)
            serverDefaultIdx = session.audioTracks.first().index;
        const auto dec = choosePreferredTracks(session.audioTracks, session.subtitleTracks, serverDefaultIdx, m_cfg, true);
        if (dec.audioId >= 0 && dec.audioId != serverDefaultIdx) {
            m_autoRetriedTranscodeAudio = true;
            m_client->requestPlayback(session.item, session.maxBitrateMbps, session.startPositionSec, dec.audioId);
            return;
        }
    }

    m_hasActiveSession = true;
    m_isMusicPlayback = isAudio;
    m_userChangedAudio = false;
    m_userChangedSub = false;
    m_autoAudioApplied = false;
    m_autoSubApplied = false;
    m_activeSession = session;

    if (isAudio) {
        // Music plays exclusively on the top-screen Music Stage (DSI-1); bottom screen stays on Browse Deck!
        if (m_musicQueue.isEmpty()) {
            m_musicQueue = m_viewedMusicTracks.isEmpty() ? QVector<MediaItem>{session.item} : m_viewedMusicTracks;
        }
        m_musicQueueIndex = -1;
        for (int i = 0; i < m_musicQueue.size(); ++i) {
            if (m_musicQueue[i].id == session.item.id) {
                m_musicQueueIndex = i;
                break;
            }
        }
        if (m_musicQueueIndex < 0) {
            m_musicQueue = {session.item};
            m_musicQueueIndex = 0;
        }
        duoshared::DuoOskWatcher::hideOsk();
        if (m_deckDockedOnStage && m_stage && m_rootLay) {
            m_oskPlaceholder->hide();
            m_stage->undockInteractiveDeck(m_rootStack, m_rootLay);
            m_deckDockedOnStage = false;
        }
        if (m_rootStack->currentIndex() != 1)
            m_rootStack->setCurrentIndex(1);
        m_stage->startMusicPlayback(session, m_cfg.defaultVolume);
        updateActivePlayerBanner();
        updateCinemaDimDetails();
        syncAudioKeepAwakeFlag();
        m_client->reportPlaybackStart(session);
        m_progressReportTimer->start();
        return;
    }

    syncAudioKeepAwakeFlag();
    cancelNextUpCountdown();
    m_activeSegments.clear();
    m_activeSegmentIndex = -1;
    if (m_playSkipSegBtn)
        m_playSkipSegBtn->hide();
    if (m_stage)
        m_stage->setSkipSegment(QString());
    m_curSubDelay = 0.0;
    m_curAudioDelay = 0.0;
    onMpvChaptersChanged(session.chapters);
    rebuildFallbackSegmentsFromChapters(session.chapters);
    if (!session.isLocalTest && !session.item.id.isEmpty() && m_client)
        m_client->fetchMediaSegments(session.item.id);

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
    m_playPauseBtn->setText(QStringLiteral(" Pause"));
    m_playPauseBtn->setIcon(duoshared::transportIcon(QStringLiteral("pause"), 20, QColor(224, 242, 254)));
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

    duoshared::DuoOskWatcher::hideOsk();
    if (m_deckDockedOnStage && m_stage && m_rootLay) {
        m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_rootStack, m_rootLay);
        m_deckDockedOnStage = false;
    }
    m_rootStack->setCurrentIndex(2);
    updateActivePlayerBanner();
    m_stage->startPlayback(session, m_cfg.hwdecMode, m_cfg.defaultVolume, m_cfg.subtitleScale);
    m_stage->mpvWidget()->setSpeed(1.0);
    m_stage->mpvWidget()->setAspectMode(QStringLiteral("fit"));
    m_client->reportPlaybackStart(session);
    m_progressReportTimer->start();
}

void DeckWindow::recordLocalPlaybackPosition(const QString &itemId, double posSec, double durSec) {
    if (itemId.isEmpty() || itemId == QLatin1String("local-test"))
        return;
    const bool completed = (durSec > 5.0 && posSec >= durSec * 0.95);
    const qint64 ticks = completed
                             ? 0LL
                             : (posSec >= 1.0 ? static_cast<qint64>(std::llround(posSec * 10000000.0)) : 0LL);
    m_localResumeTicks.insert(itemId, ticks);

    auto patchVec = [&](QVector<MediaItem> &vec) {
        for (auto &it : vec) {
            if (it.id == itemId) {
                it.playbackPositionTicks = ticks;
                if (completed)
                    it.played = true;
            }
        }
    };
    patchVec(m_libItems);
    patchVec(m_resumeItems);
    patchVec(m_nextUpItems);
    patchVec(m_latestItems);
    patchVec(m_episodeQueue);
    if (m_selectedItem.id == itemId) {
        m_selectedItem.playbackPositionTicks = ticks;
        if (completed)
            m_selectedItem.played = true;
    }

    refreshItemRowLabel(m_libList, m_libItems, itemId);
    const auto &homeVec = (m_homeSection == 0) ? m_resumeItems : (m_homeSection == 1 ? m_nextUpItems : m_latestItems);
    refreshItemRowLabel(m_homeList, homeVec, itemId);
}

void DeckWindow::applyLocalResumeOverlay(QVector<MediaItem> &items) const {
    if (m_localResumeTicks.isEmpty())
        return;
    for (auto &it : items) {
        const auto found = m_localResumeTicks.constFind(it.id);
        if (found != m_localResumeTicks.constEnd())
            it.playbackPositionTicks = found.value();
    }
}

void DeckWindow::refreshItemRowLabel(QListWidget *list, const QVector<MediaItem> &items, const QString &itemId) {
    if (!list || itemId.isEmpty())
        return;
    const QString mode = normalizeViewMode(m_cfg.libraryViewMode);
    for (int row = 0; row < items.size() && row < list->count(); ++row) {
        if (items[row].id != itemId)
            continue;
        if (QListWidgetItem *rowItem = list->item(row)) {
            QString label;
            if (mode == QLatin1String("cards")) {
                label = formatCardLabel(items[row]);
            } else if (mode == QLatin1String("compact")) {
                label = formatCompactLabel(items[row]);
            } else {
                const QString line1 = items[row].displayTitle();
                const QString line2 = formatListSubtitle(items[row]);
                label = line2.isEmpty() ? line1 : (line1 + QLatin1Char('\n') + line2);
            }
            rowItem->setText(label);
        }
    }
}

void DeckWindow::reportCurrentProgressNow() {
    if (m_hasActiveSession && !m_activeSession.isLocalTest && m_client && m_stage && m_stage->mpvWidget()) {
        const double pos = m_stage->mpvWidget()->position();
        const double dur = m_stage->mpvWidget()->duration();
        recordLocalPlaybackPosition(m_activeSession.item.id, pos, dur);
        m_client->reportPlaybackProgress(m_activeSession, pos, m_stage->mpvWidget()->isPaused());
    }
}

void DeckWindow::onPlaybackStoppedReported(const QString &itemId) {
    Q_UNUSED(itemId);
    if (!m_pendingHomeRefreshAfterStop)
        return;
    m_pendingHomeRefreshAfterStop = false;
    if (!m_closing && m_client && m_cfg.hasSession())
        m_client->fetchHomeData();
}

void DeckWindow::onMediaSegmentsLoaded(const QString &itemId, const QVector<MediaSegment> &segments) {
    if (!m_hasActiveSession || m_activeSession.item.id != itemId || segments.isEmpty())
        return;
    m_activeSegments = segments;
    m_activeSegmentIndex = -1;
    if (m_stage && m_stage->mpvWidget())
        updateActiveSkipSegment(m_stage->mpvWidget()->position());
}

void DeckWindow::onLyricsLoaded(const QString &itemId, const QVector<LyricLine> &lines) {
    if (!m_stage || itemId.isEmpty())
        return;
    const bool matchesActive = (m_isMusicPlayback && m_hasActiveSession && m_activeSession.item.id == itemId);
    const bool matchesPending = (m_musicQueueIndex >= 0 && m_musicQueueIndex < m_musicQueue.size() &&
                                 m_musicQueue[m_musicQueueIndex].id == itemId);
    if (matchesActive || matchesPending)
        m_stage->setMusicLyrics(itemId, lines);
}

void DeckWindow::onInstantMixLoaded(const QString &seedItemId,
                                    bool ok,
                                    const QVector<MediaItem> &tracks,
                                    const QString &error) {
    Q_UNUSED(error);
    if (!ok || tracks.isEmpty())
        return;
    MediaItem mixCollection;
    mixCollection.id = QStringLiteral("mix-%1").arg(seedItemId);
    mixCollection.type = QStringLiteral("Playlist");
    const QString titleBase = !m_pendingMixTitle.isEmpty()
                                  ? m_pendingMixTitle
                                  : (!tracks.first().albumArtist.isEmpty() ? tracks.first().albumArtist : tracks.first().name);
    mixCollection.name = QStringLiteral("Instant Mix · %1").arg(titleBase);
    mixCollection.albumArtist = QStringLiteral("Jellyfin Radio · %1 tracks").arg(tracks.size());
    mixCollection.primaryImageTag = tracks.first().primaryImageTag;
    mixCollection.albumId = tracks.first().albumId;
    mixCollection.albumPrimaryImageTag = tracks.first().albumPrimaryImageTag;
    mixCollection.childCount = tracks.size();

    m_viewedMusicCollection = mixCollection;
    m_viewedMusicTracks = tracks;
    if (m_stage)
        m_stage->showMusicAlbum(mixCollection, tracks, false);
    playMusicTrackFromQueue(tracks, 0);
}

void DeckWindow::onSimilarItemsLoaded(const QString &seedItemId,
                                      bool ok,
                                      const QVector<MediaItem> &items,
                                      const QString &error) {
    Q_UNUSED(error);
    if (m_pendingSimilarGen != 0 && m_pendingSimilarGen != m_libraryRequestGen)
        return; // Drop stale similar items response
    setLibraryLoading(false);
    if (!ok)
        return;
    const QString title = m_pendingSimilarTitle.isEmpty()
                              ? QStringLiteral("More Like This")
                              : QStringLiteral("Similar to %1").arg(m_pendingSimilarTitle);
    const BrowseLevel level{title, seedItemId, QStringLiteral("__similar__")};
    if (m_browsePath.isEmpty() ||
        m_browsePath.last().includeTypes != QLatin1String("__similar__") ||
        m_browsePath.last().parentId != seedItemId) {
        m_browsePath.append(level);
    }
    m_libBreadcrumbLabel->setText(title);
    m_libBackBtn->setEnabled(m_browsePath.size() > 1);
    updateStickyBar();

    m_libItemIds.clear();
    m_libItems = deduplicateItems(items, &m_libItemIds);
    m_libNextStartIndex = items.size();
    m_libTotalCount = m_libItems.size();
    m_libLoadingMore = false;
    populateItemList(m_libList, m_libItems);
    if (!m_libItems.isEmpty())
        m_libList->setCurrentRow(0);
}

void DeckWindow::syncItemUserDataLocally(const QString &itemId,
                                         bool played,
                                         bool isFavorite,
                                         bool updatePlayed,
                                         bool updateFavorite) {
    if (itemId.isEmpty())
        return;

    auto applyToItem = [&](MediaItem &it) -> bool {
        if (it.id != itemId)
            return false;
        if (updatePlayed) {
            it.played = played;
            if (played) {
                it.playbackPositionTicks = 0;
                m_localResumeTicks.remove(itemId);
            }
        }
        if (updateFavorite)
            it.isFavorite = isFavorite;
        return true;
    };

    auto syncVecAndList = [&](QVector<MediaItem> &vec, QListWidget *list) {
        const QString mode = normalizeViewMode(m_cfg.libraryViewMode);
        for (int row = 0; row < vec.size(); ++row) {
            if (!applyToItem(vec[row]))
                continue;
            if (!list || row >= list->count())
                continue;
            if (QListWidgetItem *rowItem = list->item(row)) {
                QString label;
                if (mode == QLatin1String("cards")) {
                    label = formatCardLabel(vec[row]);
                } else if (mode == QLatin1String("compact")) {
                    label = formatCompactLabel(vec[row]);
                } else {
                    const QString line1 = vec[row].displayTitle();
                    const QString line2 = formatListSubtitle(vec[row]);
                    label = line2.isEmpty() ? line1 : (line1 + QLatin1Char('\n') + line2);
                }
                rowItem->setText(label);
            }
        }
    };

    syncVecAndList(m_resumeItems, (m_homeSection == 0) ? m_homeList : nullptr);
    syncVecAndList(m_nextUpItems, (m_homeSection == 1) ? m_homeList : nullptr);
    syncVecAndList(m_latestItems, (m_homeSection == 2) ? m_homeList : nullptr);
    syncVecAndList(m_libItems, m_libList);
    for (MediaItem &it : m_episodeQueue)
        applyToItem(it);
    for (MediaItem &it : m_viewedMusicTracks)
        applyToItem(it);
    for (MediaItem &it : m_musicQueue)
        applyToItem(it);

    if (applyToItem(m_viewedMusicCollection) && updateFavorite && m_stage)
        m_stage->updateMusicCollectionFavorite(m_viewedMusicCollection.isFavorite);

    if (m_hasSelectedItem && applyToItem(m_selectedItem)) {
        if (m_favItemBtn) {
            m_favItemBtn->setChecked(m_selectedItem.isFavorite);
            m_favItemBtn->setText(m_selectedItem.isFavorite ? QStringLiteral("♥") : QStringLiteral("♡"));
        }
        if (m_playedItemBtn) {
            m_playedItemBtn->setChecked(m_selectedItem.played);
            m_playedItemBtn->setText(m_selectedItem.played ? QStringLiteral("✓") : QStringLiteral("○"));
        }
        if (m_stage && !m_hasActiveSession &&
            m_selectedItem.type != QLatin1String("MusicAlbum") &&
            m_selectedItem.type != QLatin1String("Playlist")) {
            m_stage->showShowcaseItem(m_selectedItem);
        }
    }
}

void DeckWindow::onItemUserDataUpdated(const QString &itemId,
                                       bool ok,
                                       bool played,
                                       bool isFavorite,
                                       bool hasPlayed,
                                       bool hasFavorite,
                                       const QString &error) {
    Q_UNUSED(error);
    if (!ok)
        return;
    syncItemUserDataLocally(itemId, played, isFavorite, hasPlayed, hasFavorite);
}

void DeckWindow::rebuildFallbackSegmentsFromChapters(const QVector<ChapterInfo> &chapters) {
    if (!m_activeSegments.isEmpty() || chapters.isEmpty())
        return;
    const double totalDur = (m_stage && m_stage->mpvWidget() && m_stage->mpvWidget()->duration() > 0.0)
                                ? m_stage->mpvWidget()->duration()
                                : m_activeSession.item.runtimeSeconds();
    QVector<MediaSegment> derived;
    for (int i = 0; i < chapters.size(); ++i) {
        const QString nm = chapters[i].name.trimmed().toLower();
        QString type;
        if (nm == QLatin1String("op") || nm.startsWith(QLatin1String("op ")) ||
            nm.contains(QLatin1String("intro")) || nm.contains(QLatin1String("opening"))) {
            type = QStringLiteral("Intro");
        } else if (nm == QLatin1String("ed") || nm.startsWith(QLatin1String("ed ")) ||
                   nm.contains(QLatin1String("outro")) || nm.contains(QLatin1String("credits")) ||
                   nm.contains(QLatin1String("ending"))) {
            type = QStringLiteral("Outro");
        } else if (nm.contains(QLatin1String("recap"))) {
            type = QStringLiteral("Recap");
        }
        if (type.isEmpty())
            continue;
        const double startSec = std::max(0.0, chapters[i].startSeconds);
        double endSec = (i + 1 < chapters.size()) ? chapters[i + 1].startSeconds : totalDur;
        if (endSec <= startSec + 2.0)
            endSec = startSec + 90.0;
        derived.append(MediaSegment{type, startSec, endSec});
    }
    if (!derived.isEmpty()) {
        m_activeSegments = derived;
        m_activeSegmentIndex = -1;
    }
}

void DeckWindow::updateActiveSkipSegment(double seconds) {
    if (m_isMusicPlayback || !m_hasActiveSession || m_activeSegments.isEmpty() ||
        (m_nextUpTimer && m_nextUpTimer->isActive())) {
        if (m_activeSegmentIndex != -1) {
            m_activeSegmentIndex = -1;
            if (m_playSkipSegBtn)
                m_playSkipSegBtn->hide();
            if (m_stage)
                m_stage->setSkipSegment(QString());
        }
        return;
    }

    int foundIdx = -1;
    for (int i = 0; i < m_activeSegments.size(); ++i) {
        const auto &seg = m_activeSegments[i];
        if (seconds >= seg.startSeconds && seconds < seg.endSeconds - 0.5) {
            foundIdx = i;
            break;
        }
    }
    if (foundIdx == m_activeSegmentIndex)
        return;

    m_activeSegmentIndex = foundIdx;
    if (foundIdx < 0) {
        if (m_playSkipSegBtn)
            m_playSkipSegBtn->hide();
        if (m_stage)
            m_stage->setSkipSegment(QString());
        return;
    }

    const QString &t = m_activeSegments[foundIdx].type;
    QString label = QStringLiteral("⏭ Skip Intro");
    if (t.compare(QLatin1String("Outro"), Qt::CaseInsensitive) == 0 ||
        t.compare(QLatin1String("Credits"), Qt::CaseInsensitive) == 0) {
        label = QStringLiteral("⏭ Skip Credits");
    } else if (t.compare(QLatin1String("Recap"), Qt::CaseInsensitive) == 0) {
        label = QStringLiteral("⏭ Skip Recap");
    } else if (t.compare(QLatin1String("Preview"), Qt::CaseInsensitive) == 0) {
        label = QStringLiteral("⏭ Skip Preview");
    }

    if (m_playSkipSegBtn) {
        m_playSkipSegBtn->setText(label);
        m_playSkipSegBtn->show();
    }
    if (m_stage)
        m_stage->setSkipSegment(label);
}

void DeckWindow::skipActiveSegment() {
    if (m_activeSegmentIndex < 0 || m_activeSegmentIndex >= m_activeSegments.size())
        return;
    if (!m_stage || !m_stage->mpvWidget())
        return;
    const double target = m_activeSegments[m_activeSegmentIndex].endSeconds;
    m_activeSegmentIndex = -1;
    if (m_playSkipSegBtn)
        m_playSkipSegBtn->hide();
    m_stage->setSkipSegment(QString());
    m_stage->mpvWidget()->seekAbsolute(target);
    duoshared::DuoHaptics::instance().playTick();
    reportCurrentProgressNow();
}

void DeckWindow::startNextUpCountdown(const MediaItem &nextEp) {
    if (nextEp.id.isEmpty())
        return;
    m_nextUpTargetItem = nextEp;
    m_nextUpCountdownSec = 5;
    if (m_playSkipSegBtn)
        m_playSkipSegBtn->hide();
    if (m_stage)
        m_stage->showNextUpCountdown(nextEp.displayTitle(), m_nextUpCountdownSec, 5);
    if (m_nextUpTimer)
        m_nextUpTimer->start();
}

void DeckWindow::cancelNextUpCountdown() {
    if (m_nextUpTimer)
        m_nextUpTimer->stop();
    m_nextUpCountdownSec = 0;
    m_nextUpTargetItem = MediaItem{};
    if (m_stage)
        m_stage->hideNextUpCountdown();
}

void DeckWindow::shutdownPlayback() {
    m_progressReportTimer->stop();
    cancelNextUpCountdown();
    deactivateCinemaDim();
    m_activeSegments.clear();
    m_activeSegmentIndex = -1;
    if (m_playSkipSegBtn)
        m_playSkipSegBtn->hide();

    const bool wasActive = m_hasActiveSession;
    const bool wasLocalTest = m_activeSession.isLocalTest;
    const bool wasMusic = m_isMusicPlayback;
    const QString stoppedItemId = m_activeSession.item.id;
    double stopPos = 0.0;
    double stopDur = 0.0;

    if (wasActive && m_stage && m_stage->mpvWidget()) {
        stopPos = m_stage->mpvWidget()->position();
        stopDur = m_stage->mpvWidget()->duration();
        if (!wasLocalTest && !wasMusic) {
            recordLocalPlaybackPosition(stoppedItemId, stopPos, stopDur);
        }
        if (!wasLocalTest) {
            m_pendingHomeRefreshAfterStop = !wasMusic;
            m_client->reportPlaybackStopped(m_activeSession, stopPos);
        }
        if (wasMusic) {
            m_stage->mpvWidget()->stop();
            m_stage->setMusicStopped();
        } else {
            m_stage->stopPlayback();
        }
    }

    m_isMusicPlayback = false;
    m_hasActiveSession = false;
    m_musicQueueIndex = -1;
    updateActivePlayerBanner();
    syncAudioKeepAwakeFlag();
    if (!m_cfg.hasSession()) {
        m_rootStack->setCurrentIndex(0);
        return;
    }

    m_rootStack->setCurrentIndex(1);
    if (m_closing)
        return;

    if (!m_cfg.stopReturnsToLastSpot) {
        switchBrowseTab(0);
        if (m_homeList && m_homeList->verticalScrollBar())
            m_homeList->verticalScrollBar()->setValue(0);
        if (m_hasSelectedItem && m_selectedItem.id == stoppedItemId)
            updateActionBar(m_selectedItem);
        return;
    }

    // Default: return to the exact remembered spot (tab, list row, and scroll offset)
    const int targetTab = (m_prePlayBrowseTab == 1) ? 1 : 0;
    if (m_browseStack && m_browseStack->currentIndex() != targetTab)
        switchBrowseTab(targetTab);

    if (targetTab == 1 && m_libList) {
        int rowToSelect = m_prePlayLibRow;
        if (rowToSelect < 0 || rowToSelect >= m_libItems.size() || m_libItems[rowToSelect].id != stoppedItemId) {
            for (int i = 0; i < m_libItems.size(); ++i) {
                if (m_libItems[i].id == stoppedItemId) {
                    rowToSelect = i;
                    break;
                }
            }
        }
        if (rowToSelect >= 0 && rowToSelect < m_libList->count()) {
            m_libList->setCurrentRow(rowToSelect);
            if (rowToSelect < m_libItems.size())
                updateActionBar(m_libItems[rowToSelect]);
        } else if (m_hasSelectedItem && m_selectedItem.id == stoppedItemId) {
            updateActionBar(m_selectedItem);
        }
        if (m_libList->verticalScrollBar())
            m_libList->verticalScrollBar()->setValue(m_prePlayLibScroll);
    } else if (m_homeList) {
        const auto &vec = (m_homeSection == 0) ? m_resumeItems : (m_homeSection == 1 ? m_nextUpItems : m_latestItems);
        int rowToSelect = m_prePlayHomeRow;
        if (rowToSelect < 0 || rowToSelect >= vec.size() || vec[rowToSelect].id != stoppedItemId) {
            for (int i = 0; i < vec.size(); ++i) {
                if (vec[i].id == stoppedItemId) {
                    rowToSelect = i;
                    break;
                }
            }
        }
        if (rowToSelect >= 0 && rowToSelect < m_homeList->count()) {
            m_homeList->setCurrentRow(rowToSelect);
            if (rowToSelect < vec.size())
                updateActionBar(vec[rowToSelect]);
        } else if (m_hasSelectedItem && m_selectedItem.id == stoppedItemId) {
            updateActionBar(m_selectedItem);
        }
        if (m_homeList->verticalScrollBar())
            m_homeList->verticalScrollBar()->setValue(m_prePlayHomeScroll);
    }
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
    if (m_isMusicPlayback) {
        if (m_stage && m_stage->mpvWidget())
            m_stage->updateMusicProgress(seconds, m_stage->mpvWidget()->duration());
        if (m_dimOverlay->isVisible() && m_stage && m_stage->mpvWidget())
            m_dimOverlay->updateStatus(seconds, m_stage->mpvWidget()->duration());
        return;
    }
    m_elapsedLabel->setText(formatDuration(seconds));
    if (!m_seekSlider->isSliderDown()) {
        m_seekSlider->setValue(static_cast<int>(seconds));
    }
    if (m_dimOverlay->isVisible() && m_stage && m_stage->mpvWidget()) {
        m_dimOverlay->updateStatus(seconds, m_stage->mpvWidget()->duration());
    }
    updateActiveSkipSegment(seconds);
}

void DeckWindow::onMpvDurationChanged(double seconds) {
    if (m_isMusicPlayback) {
        if (m_stage && m_stage->mpvWidget())
            m_stage->updateMusicProgress(m_stage->mpvWidget()->position(), seconds);
        return;
    }
    m_seekSlider->setRange(0, std::max(0, static_cast<int>(seconds)));
    m_durationLabel->setText(formatDuration(seconds));
}

void DeckWindow::onMpvPauseChanged(bool paused) {
    if (m_isMusicPlayback) {
        if (m_stage)
            m_stage->updateMusicPaused(paused);
        syncAudioKeepAwakeFlag();
    } else {
        m_playPauseBtn->setText(paused ? QStringLiteral(" Play") : QStringLiteral(" Pause"));
        m_playPauseBtn->setIcon(duoshared::transportIcon(paused ? QStringLiteral("play") : QStringLiteral("pause"),
                                                         20, QColor(224, 242, 254)));
    }
    updateActivePlayerBanner();
    if (m_hasActiveSession && !m_activeSession.isLocalTest && m_stage && m_stage->mpvWidget())
        m_client->reportPlaybackProgress(m_activeSession, m_stage->mpvWidget()->position(), paused);
}

void DeckWindow::onMpvBufferingChanged(bool buffering, int percent) {
    if (!m_hasActiveSession)
        return;
    if (m_isMusicPlayback) {
        if (m_stage)
            m_stage->updateMusicNowPlaying(m_activeSession.item,
                                           buffering ? QStringLiteral("Buffering %1%").arg(percent)
                                                     : QStringLiteral("Playing"));
        return;
    }
    if (buffering) {
        m_playStatsLabel->setText(QStringLiteral("Buffering %1%...").arg(percent));
    } else if (!m_lastStatsText.isEmpty()) {
        m_playStatsLabel->setText(m_lastStatsText);
    }
}

void DeckWindow::onMpvVolumeChanged(int volume) {
    if (m_isMusicPlayback && m_stage)
        m_stage->updateMusicVolume(volume, volume == 0);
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

bool DeckWindow::trackMatchesLanguage(const StreamTrack &track, const QString &iso639_2) {
    const QString target = iso639_2.trimmed().toLower();
    if (target.isEmpty() || target == QLatin1String("none"))
        return false;

    static const QHash<QString, QStringList> kAliases = {
        {QStringLiteral("eng"), {QStringLiteral("eng"), QStringLiteral("en"), QStringLiteral("english")}},
        {QStringLiteral("jpn"), {QStringLiteral("jpn"), QStringLiteral("ja"), QStringLiteral("jp"), QStringLiteral("japanese")}},
        {QStringLiteral("spa"), {QStringLiteral("spa"), QStringLiteral("es"), QStringLiteral("spanish"), QStringLiteral("castilian"), QStringLiteral("latino")}},
        {QStringLiteral("fra"), {QStringLiteral("fra"), QStringLiteral("fre"), QStringLiteral("fr"), QStringLiteral("french")}},
        {QStringLiteral("deu"), {QStringLiteral("deu"), QStringLiteral("ger"), QStringLiteral("de"), QStringLiteral("german")}},
        {QStringLiteral("kor"), {QStringLiteral("kor"), QStringLiteral("ko"), QStringLiteral("korean")}},
        {QStringLiteral("zho"), {QStringLiteral("zho"), QStringLiteral("chi"), QStringLiteral("zh"), QStringLiteral("chinese"), QStringLiteral("mandarin"), QStringLiteral("cantonese")}},
        {QStringLiteral("ita"), {QStringLiteral("ita"), QStringLiteral("it"), QStringLiteral("italian")}},
        {QStringLiteral("por"), {QStringLiteral("por"), QStringLiteral("pt"), QStringLiteral("portuguese")}},
        {QStringLiteral("rus"), {QStringLiteral("rus"), QStringLiteral("ru"), QStringLiteral("russian")}},
        {QStringLiteral("hin"), {QStringLiteral("hin"), QStringLiteral("hi"), QStringLiteral("hindi")}},
        {QStringLiteral("ara"), {QStringLiteral("ara"), QStringLiteral("ar"), QStringLiteral("arabic")}},
    };

    const QStringList aliases = kAliases.value(target, QStringList{target});

    QString lang = track.language.trimmed().toLower();
    if (const int sep = lang.indexOf(QLatin1Char('-')); sep > 0)
        lang = lang.left(sep);
    if (const int sep = lang.indexOf(QLatin1Char('_')); sep > 0)
        lang = lang.left(sep);

    if (!lang.isEmpty() && lang != QLatin1String("und")) {
        for (const QString &al : aliases) {
            if (lang == al)
                return true;
        }
        return false;
    }

    // Fallback when container/stream left language empty or "und": match full language word in title
    const QString title = track.title.toLower();
    if (title.isEmpty())
        return false;
    for (const QString &al : aliases) {
        if (al.size() >= 4 && title.contains(al))
            return true;
    }
    return false;
}

DeckWindow::TrackSelectionDecision DeckWindow::choosePreferredTracks(const QVector<StreamTrack> &audioTracks,
                                                                     const QVector<StreamTrack> &subtitleTracks,
                                                                     int currentAid,
                                                                     const AppConfig &cfg,
                                                                     bool useServerIndex) {
    TrackSelectionDecision res;

    auto audioKey = [useServerIndex](const StreamTrack &t) {
        return useServerIndex ? t.index : t.id;
    };

    auto pickBestAudio = [&](const QString &langCode) -> const StreamTrack * {
        if (langCode.isEmpty())
            return nullptr;
        const StreamTrack *best = nullptr;
        int bestScore = -1000;
        for (const auto &a : audioTracks) {
            if (!trackMatchesLanguage(a, langCode))
                continue;
            const QString tl = a.title.toLower();
            int score = 0;
            if (!tl.contains(QLatin1String("commentary")) &&
                !tl.contains(QLatin1String("description")) &&
                !tl.contains(QLatin1String("descriptive"))) {
                score += 10;
            }
            if (a.isDefault)
                score += 2;
            if (score > bestScore) {
                bestScore = score;
                best = &a;
            }
        }
        return best;
    };

    auto pickBestSub = [&](const QString &langCode) -> const StreamTrack * {
        if (langCode.isEmpty() || langCode == QLatin1String("none"))
            return nullptr;
        const StreamTrack *best = nullptr;
        int bestScore = -1000;
        for (const auto &s : subtitleTracks) {
            if (!trackMatchesLanguage(s, langCode))
                continue;
            const QString tl = s.title.toLower();
            int score = 0;
            const bool looksForcedOrSigns =
                s.isForced ||
                tl.contains(QLatin1String("forced")) ||
                tl.contains(QLatin1String("signs")) ||
                tl.contains(QLatin1String("songs"));
            if (!looksForcedOrSigns)
                score += 10;
            if (!tl.contains(QLatin1String("sdh")) &&
                !tl.contains(QLatin1String("hearing impaired"))) {
                score += 2;
            }
            if (s.isDefault)
                score += 1;
            if (score > bestScore) {
                bestScore = score;
                best = &s;
            }
        }
        return best;
    };

    // 1. Choose preferred audio (primary -> secondary -> keep current/default)
    const StreamTrack *chosenAudio = nullptr;
    if (!cfg.preferredAudioLang.isEmpty()) {
        if (const StreamTrack *prim = pickBestAudio(cfg.preferredAudioLang)) {
            chosenAudio = prim;
            res.audioId = audioKey(*prim);
            res.audioMatchedPrimary = true;
        }
    }
    if (!chosenAudio && !cfg.secondaryAudioLang.isEmpty()) {
        if (const StreamTrack *sec = pickBestAudio(cfg.secondaryAudioLang)) {
            chosenAudio = sec;
            res.audioId = audioKey(*sec);
            res.audioMatchedPrimary = false;
        }
    }
    if (!chosenAudio) {
        for (const auto &a : audioTracks) {
            if (audioKey(a) == currentAid) {
                chosenAudio = &a;
                break;
            }
        }
        if (!chosenAudio) {
            for (const auto &a : audioTracks) {
                if (a.isDefault) {
                    chosenAudio = &a;
                    break;
                }
            }
        }
        if (!chosenAudio && !audioTracks.isEmpty())
            chosenAudio = &audioTracks.first();
        if (chosenAudio && !cfg.preferredAudioLang.isEmpty())
            res.audioMatchedPrimary = trackMatchesLanguage(*chosenAudio, cfg.preferredAudioLang);
    }

    // 2. Choose subtitles according to subtitleMode & preferredSubtitleLang
    const QString mode = cfg.subtitleMode.trimmed().toLower();
    if (mode == QLatin1String("default")) {
        res.subtitleId = -1;
    } else if (mode == QLatin1String("off") ||
               cfg.preferredSubtitleLang.isEmpty() ||
               cfg.preferredSubtitleLang == QLatin1String("none")) {
        res.subtitleId = 0;
    } else if (mode == QLatin1String("always")) {
        if (const StreamTrack *sub = pickBestSub(cfg.preferredSubtitleLang))
            res.subtitleId = sub->id;
    } else {
        // "smart" (default): Off when primary preferred audio plays; Preferred Subtitles otherwise
        if (!cfg.preferredAudioLang.isEmpty() && res.audioMatchedPrimary) {
            res.subtitleId = 0;
        } else {
            if (const StreamTrack *sub = pickBestSub(cfg.preferredSubtitleLang))
                res.subtitleId = sub->id;
        }
    }

    return res;
}

void DeckWindow::applyPreferredTracks(const QVector<StreamTrack> &mpvAudio,
                                      const QVector<StreamTrack> &mpvSubs,
                                      int activeAid,
                                      int activeSid) {
    if (!m_hasActiveSession || m_isMusicPlayback || !m_stage || !m_stage->mpvWidget())
        return;

    const bool transcodeAudioList = (!m_activeSession.isDirectPlay && !m_activeSession.audioTracks.isEmpty());
    const QVector<StreamTrack> &evalAudio = transcodeAudioList ? m_activeSession.audioTracks : mpvAudio;
    int evalAid = activeAid;
    if (transcodeAudioList) {
        evalAid = m_activeSession.audioStreamIndex;
        if (evalAid < 0) {
            for (const auto &a : m_activeSession.audioTracks) {
                if (a.isDefault) {
                    evalAid = a.index;
                    break;
                }
            }
            if (evalAid < 0)
                evalAid = m_activeSession.audioTracks.first().index;
        }
    }

    const auto dec = choosePreferredTracks(evalAudio, mpvSubs, evalAid, m_cfg, transcodeAudioList);

    if (!transcodeAudioList && !m_userChangedAudio && !m_autoAudioApplied && !mpvAudio.isEmpty()) {
        m_autoAudioApplied = true;
        if (dec.audioId > 0 && dec.audioId != activeAid) {
            m_stage->mpvWidget()->setAudioTrack(dec.audioId);
        }
    }

    if (!m_userChangedSub && (!evalAudio.isEmpty() || !mpvSubs.isEmpty())) {
        if (dec.subtitleId == 0) {
            m_autoSubApplied = true;
            if (activeSid != 0)
                m_stage->mpvWidget()->setSubtitleTrack(0);
        } else if (dec.subtitleId > 0 && !m_autoSubApplied) {
            m_autoSubApplied = true;
            if (activeSid != dec.subtitleId)
                m_stage->mpvWidget()->setSubtitleTrack(dec.subtitleId);
        }
    }
}

void DeckWindow::onMpvTracksChanged(const QVector<StreamTrack> &audio,
                                    const QVector<StreamTrack> &subs,
                                    int activeAid,
                                    int activeSid) {
    applyPreferredTracks(audio, subs, activeAid, activeSid);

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
    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateCinemaDimDetails();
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
    rebuildFallbackSegmentsFromChapters(chapters);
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
    parts.append(hwdec.isEmpty() ? QStringLiteral("Software") : QStringLiteral("Hardware"));
    return parts.join(QStringLiteral(" · "));
}

void DeckWindow::onMpvMediaStatsChanged(const QString &codec, const QString &hwdec, int w, int h) {
    m_lastStatsText = buildStatsText(codec, hwdec, w, h);
    m_playStatsLabel->setText(m_lastStatsText);
    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateCinemaDimDetails();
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
    if (m_isMusicPlayback && m_hasActiveSession) {
        playMusicOffset(1);
        return;
    }
    if (m_hasActiveSession && m_nextEpBtn->isEnabled()) {
        // Find next episode in season queue
        MediaItem nextEp;
        for (int i = 0; i + 1 < m_episodeQueue.size(); ++i) {
            if (m_episodeQueue[i].id == m_activeSession.item.id) {
                nextEp = m_episodeQueue[i + 1];
                break;
            }
        }
        const QString mode = m_cfg.autoPlayNextMode.trimmed().toLower();
        if (mode == QLatin1String("off") || nextEp.id.isEmpty()) {
            shutdownPlayback();
        } else if (mode == QLatin1String("immediate")) {
            playBrowseItem(nextEp, -1, 0.0);
        } else {
            startNextUpCountdown(nextEp);
        }
        return;
    }
    shutdownPlayback();
}

void DeckWindow::onMpvPlaybackError(const QString &message) {
    if (m_isMusicPlayback && m_stage)
        m_stage->updateMusicNowPlaying(m_activeSession.item, message);
    else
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

    const QString kbdBtnText = open ? QStringLiteral("Hide ⌨") : QStringLiteral("⌨");
    for (QPushButton *b : {m_step0OskBtn, m_step1OskBtn, m_libSearchOskBtn, m_settingsTestOskBtn}) {
        if (b) {
            b->setText(kbdBtnText);
            b->setMinimumWidth(open ? 92 : 50);
        }
    }

    updateActivePlayerBanner();

    if (!m_stage || !m_rootStack || !m_rootLay)
        return;

    // Always dock the entire interactive Deck onto the top screen (DSI-1) while duo-kbd is open
    // (except during full-screen video playback), so users can tap between input boxes & buttons
    // directly on the top screen without closing and reopening the keyboard.
    const bool shouldDock = open &&
                            (m_rootStack->currentIndex() != 2) &&
                            !(m_hasActiveSession && !m_isMusicPlayback);

    if (shouldDock) {
        if (!m_deckDockedOnStage) {
            QWidget *focused = QApplication::focusWidget();
            if (!focused || !m_rootStack->isAncestorOf(focused))
                focused = m_activeInput;
            setHeadersCollapsed(false);
            m_rootLay->removeWidget(m_rootStack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
            m_stage->dockInteractiveDeck(m_rootStack);
            m_deckDockedOnStage = true;
            if (focused && m_rootStack->isAncestorOf(focused)) {
                focused->setFocus();
                QTimer::singleShot(30, focused, [focused]() {
                    if (focused && focused->isVisible())
                        focused->setFocus();
                });
            }
        }
    } else if (m_deckDockedOnStage) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_rootStack, m_rootLay);
        m_deckDockedOnStage = false;
        raise();
        activateWindow();
    }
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
        reportCurrentProgressNow();
        event->accept();
        return true;
    case Qt::Key_Right:
        m_stage->mpvWidget()->seekRelative(10.0);
        reportCurrentProgressNow();
        event->accept();
        return true;
    case Qt::Key_M:
        m_muteBtn->click();
        event->accept();
        return true;
    case Qt::Key_Escape:
        if (m_dimOverlay->isVisible())
            deactivateCinemaDim();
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
    m_closing = true;
    deactivateCinemaDim();
    restoreBottomBacklight();
    if (m_deckDockedOnStage && m_stage && m_rootLay) {
        m_stage->undockInteractiveDeck(m_rootStack, m_rootLay);
        m_deckDockedOnStage = false;
    }
    shutdownPlayback();
    syncAudioKeepAwakeFlag();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

} // namespace duofin
