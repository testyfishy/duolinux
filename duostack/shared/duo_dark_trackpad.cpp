#include "duo_dark_trackpad.h"

#include "duo_haptics.h"
#include "duo_power.h"

#include <QApplication>
#include <QCloseEvent>
#include <QEvent>
#include <QFont>
#include <QHideEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace duoshared {

namespace {

constexpr double kTapSlopPx = 22.0;
constexpr double kHorizontalSwipeMinPx = 54.0;
constexpr double kVerticalDragStartPx = 14.0;
constexpr int kWakeCircleDiameterPx = 88;
constexpr int kWakeCircleTopMarginPx = 12;

double pointDistance(const QPointF &a, const QPointF &b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

double computeAcceleratedScrollDelta(double rawDy, double dtSec, int accel0To100) {
    if (std::abs(rawDy) < 0.01)
        return 0.0;
    const double accelNorm = static_cast<double>(std::clamp(accel0To100, 0, 100)) / 100.0;
    if (accelNorm <= 0.001)
        return rawDy; // Pure 1:1 gentle tracking at 0%
    const double clampedDt = std::clamp(dtSec, 0.008, 0.080);
    const double rawSpeed = std::abs(rawDy) / clampedDt; // px/s
    // Slow careful reading drags (<= 90 px/s) remain accurate; quick thumb strokes ramp smoothly!
    const double baseScale = 1.0 + 0.85 * accelNorm;
    const double speedNorm = std::clamp((rawSpeed - 90.0) / 900.0, 0.0, 2.5);
    const double speedFactor = std::pow(speedNorm, 1.15 + 0.35 * accelNorm);
    const double accelBoost = 1.90 * accelNorm * (0.40 + 0.60 * accelNorm);
    const double scale = std::clamp(baseScale * (1.0 + speedFactor * accelBoost), 1.0, 6.5);
    return rawDy * scale;
}

double computeKineticFlingVelocity(double smoothedVelPxPerSec, qint64 sinceLastMoveMs, int accel0To100) {
    if (sinceLastMoveMs > 90)
        return 0.0;
    const double accelNorm = static_cast<double>(std::clamp(accel0To100, 0, 100)) / 100.0;
    const double flingMult = 0.55 + 0.90 * accelNorm;
    const double maxFling = 1400.0 + 2600.0 * accelNorm;
    const double vel = std::clamp(smoothedVelPxPerSec * flingMult, -maxFling, maxFling);
    return (std::abs(vel) >= 45.0) ? vel : 0.0;
}

bool isPointerOrTouchEvent(QEvent::Type t) {
    switch (t) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
    case QEvent::HoverEnter:
    case QEvent::HoverMove:
    case QEvent::HoverLeave:
    case QEvent::ContextMenu:
    case QEvent::Gesture:
    case QEvent::GestureOverride:
    case QEvent::TabletPress:
    case QEvent::TabletMove:
    case QEvent::TabletRelease:
        return true;
    default:
        return false;
    }
}

bool isPostWakeTrailingReleaseEvent(QEvent::Type t) {
    switch (t) {
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease:
        return true;
    default:
        return false;
    }
}

} // namespace

// =============================================================================
// DuoDarkTrackpadOverlay
// =============================================================================

DuoDarkTrackpadOverlay::DuoDarkTrackpadOverlay(QWidget *deckWindow)
    : QWidget(deckWindow), m_deckWindow(deckWindow) {
    setObjectName(QStringLiteral("DuoDarkTrackpadOverlay"));
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setAttribute(Qt::WA_NoMousePropagation, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
    setAutoFillBackground(false);
    setFocusPolicy(Qt::StrongFocus);

    m_holdTimer = new QTimer(this);
    m_holdTimer->setInterval(16);
    connect(m_holdTimer, &QTimer::timeout, this, &DuoDarkTrackpadOverlay::onHoldTick);

    m_postWakeSwallowTimer = new QTimer(this);
    m_postWakeSwallowTimer->setSingleShot(true);
    connect(m_postWakeSwallowTimer, &QTimer::timeout, this, [this]() {
        m_swallowUntilRelease = false;
        removeAppEventFilterIfIdle();
    });

    if (m_deckWindow)
        m_deckWindow->installEventFilter(this);

    hide();
}

DuoDarkTrackpadOverlay::~DuoDarkTrackpadOverlay() {
    if (m_appFilterInstalled && qApp) {
        qApp->removeEventFilter(this);
        m_appFilterInstalled = false;
    }
    restoreBacklightIfDimmed();
}

void DuoDarkTrackpadOverlay::setSavedBacklight(int brightness) {
    m_savedBacklight = std::clamp(brightness, 1, 255);
}

void DuoDarkTrackpadOverlay::setDimBacklight(int brightness) {
    m_dimBacklight = std::clamp(brightness, 0, 30);
    if (m_active && m_backlightDimmed)
        setBottomBacklight(m_dimBacklight);
}

void DuoDarkTrackpadOverlay::setHoldWakeMs(int ms) {
    m_holdWakeMs = std::clamp(ms, 100, 3000);
}

void DuoDarkTrackpadOverlay::setDoubleTapWindowMs(int ms) {
    m_doubleTapWindowMs = std::clamp(ms, 150, 600);
}

void DuoDarkTrackpadOverlay::setScrollAcceleration(int accel0To100) {
    m_scrollAccel = std::clamp(accel0To100, 0, 100);
}

void DuoDarkTrackpadOverlay::setAccentColor(const QColor &color) {
    if (color.isValid()) {
        m_accentColor = color;
        if (isVisible())
            update();
    }
}

QRect DuoDarkTrackpadOverlay::wakeCircleRect() const {
    const int w = std::max(width(), kWakeCircleDiameterPx + 16);
    const int h = std::max(height(), kWakeCircleDiameterPx + kWakeCircleTopMarginPx + 8);
    const int d = std::min(kWakeCircleDiameterPx, std::min(w - 16, h - 16));
    const int x = (w - d) / 2;
    const int y = std::clamp(kWakeCircleTopMarginPx, 4, std::max(4, h - d - 4));
    return QRect(x, y, d, d);
}

QPointF DuoDarkTrackpadOverlay::wakeCircleCenter() const {
    return QRectF(wakeCircleRect()).center();
}

qreal DuoDarkTrackpadOverlay::overlayOpacity() const {
    if (!m_active)
        return 0.0;
    return std::clamp(1.0 - 0.85 * m_holdProgress, 0.12, 1.0);
}

bool DuoDarkTrackpadOverlay::isInsideWakeCircle(const QPointF &pos, double extraMarginPx) const {
    const QRect r = wakeCircleRect();
    const double radius = static_cast<double>(r.width()) * 0.5 + extraMarginPx;
    return pointDistance(pos, QRectF(r).center()) <= radius;
}

void DuoDarkTrackpadOverlay::installAppEventFilter() {
    if (!m_appFilterInstalled && qApp) {
        qApp->installEventFilter(this);
        m_appFilterInstalled = true;
    }
}

void DuoDarkTrackpadOverlay::removeAppEventFilterIfIdle() {
    if (m_appFilterInstalled && !m_active && !m_swallowUntilRelease && qApp) {
        qApp->removeEventFilter(this);
        m_appFilterInstalled = false;
    }
}

void DuoDarkTrackpadOverlay::activate() {
    m_swallowUntilRelease = false;
    if (m_postWakeSwallowTimer)
        m_postWakeSwallowTimer->stop();

    if (m_active) {
        syncGeometryToParent();
        installAppEventFilter();
        show();
        raise();
        update();
        return;
    }

    const int currentBl = readBottomBacklight();
    if (currentBl > m_dimBacklight)
        m_savedBacklight = std::clamp(currentBl, 1, 255);
    else if (currentBl > 0 && m_savedBacklight <= 0)
        m_savedBacklight = std::clamp(currentBl, 1, 255);

    resetGestureState();
    m_active = true;
    installAppEventFilter();

    syncGeometryToParent();
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
    update();

    m_backlightDimmed = true;
    setBottomBacklight(m_dimBacklight);

    Q_EMIT activeChanged(true);
}

void DuoDarkTrackpadOverlay::deactivate(bool restoreBacklight) {
    resetGestureState();

    if (restoreBacklight) {
        restoreBacklightIfDimmed();
    } else {
        m_backlightDimmed = false;
    }

    const bool wasActive = m_active;
    m_active = false;
    if (isVisible())
        hide();

    removeAppEventFilterIfIdle();

    if (wasActive)
        Q_EMIT activeChanged(false);
}

void DuoDarkTrackpadOverlay::setActive(bool active) {
    if (active)
        activate();
    else
        deactivate(true);
}

void DuoDarkTrackpadOverlay::syncGeometryToParent() {
    if (m_deckWindow)
        setGeometry(m_deckWindow->rect());
}

void DuoDarkTrackpadOverlay::restoreBacklightIfDimmed() {
    if (!m_backlightDimmed)
        return;
    m_backlightDimmed = false;
    setBottomBacklight(std::clamp(m_savedBacklight, 1, 255));
}

void DuoDarkTrackpadOverlay::resetGestureState() {
    if (m_holdTimer)
        m_holdTimer->stop();
    m_pressed = false;
    m_activeTouchId = -1;
    m_mode = GestureMode::Idle;
    m_dragVelPxPerSec = 0.0;
    m_hasDragVel = false;
    if (m_holdProgress > 0.0) {
        m_holdProgress = 0.0;
        if (isVisible())
            update();
    }
}

void DuoDarkTrackpadOverlay::onHoldTick() {
    if (!m_active || !m_pressed || m_mode != GestureMode::HoldWake) {
        if (m_holdTimer)
            m_holdTimer->stop();
        return;
    }
    const qint64 elapsed = m_holdElapsed.isValid() ? m_holdElapsed.elapsed() : 0;
    const qreal progress = std::clamp(static_cast<qreal>(elapsed) / static_cast<qreal>(std::max(1, m_holdWakeMs)),
                                      qreal(0.0), qreal(1.0));
    m_holdProgress = progress;
    update();

    if (elapsed >= m_holdWakeMs) {
        completeWakeFromHold();
    }
}

void DuoDarkTrackpadOverlay::completeWakeFromHold() {
    if (m_holdTimer)
        m_holdTimer->stop();
    m_holdProgress = 1.0;

    if (m_hapticsEnabled)
        DuoHaptics::instance().playConfirm();

    // Keep swallowing the trailing finger-up / mouse-release so lifting off the
    // wake ring after deactivation can NEVER click an underlying widget!
    m_swallowUntilRelease = true;
    installAppEventFilter();
    if (m_postWakeSwallowTimer)
        m_postWakeSwallowTimer->start(450);

    deactivate(true);
    Q_EMIT wakeUiRequested();
}

bool DuoDarkTrackpadOverlay::event(QEvent *event) {
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        event->accept();
        if (!m_active)
            return true;

        auto *te = static_cast<QTouchEvent *>(event);
        const auto &pts = te->points();
        if (event->type() == QEvent::TouchCancel || pts.isEmpty()) {
            handlePointerCancel();
            return true;
        }

        const QEventPoint *pt = nullptr;
        if (m_activeTouchId != -1) {
            for (const auto &p : pts) {
                if (p.id() == m_activeTouchId) {
                    pt = &p;
                    break;
                }
            }
        }
        if (!pt)
            pt = &pts.first();

        if (event->type() == QEvent::TouchBegin) {
            m_activeTouchId = pt->id();
            handlePointerPress(pt->position());
        } else if (event->type() == QEvent::TouchUpdate) {
            if (m_activeTouchId == -1) {
                m_activeTouchId = pt->id();
                handlePointerPress(pt->position());
            } else if (pt->state() == QEventPoint::Released) {
                handlePointerRelease(pt->position());
                m_activeTouchId = -1;
            } else {
                handlePointerMove(pt->position());
            }
        } else if (event->type() == QEvent::TouchEnd) {
            handlePointerRelease(pt->position());
            m_activeTouchId = -1;
        }
        return true;
    }
    case QEvent::Gesture:
    case QEvent::GestureOverride:
        event->accept();
        return true;
    default:
        break;
    }
    return QWidget::event(event);
}

bool DuoDarkTrackpadOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_deckWindow && m_deckWindow) {
        switch (event->type()) {
        case QEvent::Resize:
            if (m_active)
                syncGeometryToParent();
            break;
        case QEvent::Hide:
        case QEvent::Close:
            if (m_active || m_backlightDimmed) {
                m_swallowUntilRelease = false;
                deactivate(true);
            }
            break;
        default:
            break;
        }
    }

    // Strict zero-bleed-through barrier: while active, block ANY mouse/touch/wheel/gesture
    // event targeted at sibling or child widgets underneath this overlay inside m_deckWindow.
    if ((m_active || m_swallowUntilRelease) && watched != this && m_deckWindow) {
        if (auto *w = qobject_cast<QWidget *>(watched)) {
            if ((w == m_deckWindow || m_deckWindow->isAncestorOf(w)) && !isAncestorOf(w)) {
                const QEvent::Type et = event->type();
                if (m_active && isPointerOrTouchEvent(et)) {
                    event->accept();
                    return true;
                }
                if (!m_active && m_swallowUntilRelease && isPostWakeTrailingReleaseEvent(et)) {
                    event->accept();
                    if (et == QEvent::TouchEnd || et == QEvent::TouchCancel || et == QEvent::MouseButtonRelease) {
                        m_swallowUntilRelease = false;
                        if (m_postWakeSwallowTimer)
                            m_postWakeSwallowTimer->stop();
                        removeAppEventFilterIfIdle();
                    }
                    return true;
                }
            }
        }
    }

    return QWidget::eventFilter(watched, event);
}

void DuoDarkTrackpadOverlay::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const qreal fade = std::clamp(1.0 - 0.85 * m_holdProgress, qreal(0.12), qreal(1.0));
    const int bgAlpha = std::clamp(static_cast<int>(std::lround(255.0 * fade)), 30, 255);

    // Pure solid opaque black when idle (bgAlpha == 255), fading smoothly translucent during hold!
    p.fillRect(rect(), QColor(0, 0, 0, bgAlpha));

    const QRect ringRect = wakeCircleRect();
    const QRectF ringF(ringRect);
    const QPointF center = ringF.center();

    // Very subtle trackpad zone hints in the lower 75% (fades cleanly with overlay)
    const int hintAlpha = static_cast<int>(std::lround(52.0 * fade));
    if (hintAlpha > 4 && height() > ringRect.bottom() + 60) {
        const int zoneTop = ringRect.bottom() + 34;
        const int zoneBot = height() - 36;
        const int midX = width() / 2;

        QPen divPen(QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(),
                           static_cast<int>(std::lround(26.0 * fade))),
                    1.0, Qt::DashLine);
        p.setPen(divPen);
        p.drawLine(midX, zoneTop, midX, zoneBot);

        QFont hintFont = font();
        hintFont.setPixelSize(14);
        hintFont.setWeight(QFont::Medium);
        p.setFont(hintFont);
        p.setPen(QColor(148, 163, 184, hintAlpha));

        const QRect leftZone(20, zoneTop, std::max(40, midX - 40), std::max(30, zoneBot - zoneTop - 28));
        const QRect rightZone(midX + 20, zoneTop, std::max(40, width() - midX - 40), std::max(30, zoneBot - zoneTop - 28));
        p.drawText(leftZone, Qt::AlignCenter, QStringLiteral("‹  Prev"));
        p.drawText(rightZone, Qt::AlignCenter, QStringLiteral("Next  ›"));

        QFont footFont = font();
        footFont.setPixelSize(12);
        p.setFont(footFont);
        p.setPen(QColor(100, 116, 139, static_cast<int>(std::lround(60.0 * fade))));
        p.drawText(QRect(20, height() - 32, std::max(40, width() - 40), 22),
                   Qt::AlignCenter,
                   QStringLiteral("Tap or Swipe L/R to turn  ·  Drag ↕ to scroll"));
    }

    // Top-Center Circular Hold-to-Wake Target (clear of left/right thumbs!)
    const bool holding = (m_mode == GestureMode::HoldWake && m_holdProgress > 0.001);

    // Subtle dark-emerald disc background
    const QColor discFill(8, 26, 20, holding ? 205 : 155);
    p.setPen(Qt::NoPen);
    p.setBrush(discFill);
    p.drawEllipse(ringF.adjusted(2.0, 2.0, -2.0, -2.0));

    // Base ring track
    const QColor trackCol(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(),
                          holding ? 120 : 88);
    QPen trackPen(trackCol, 3.0, Qt::SolidLine, Qt::RoundCap);
    p.setPen(trackPen);
    p.setBrush(Qt::NoBrush);
    const QRectF arcRect = ringF.adjusted(5.0, 5.0, -5.0, -5.0);
    p.drawEllipse(arcRect);

    // Glowing progress arc while holding
    if (holding) {
        const int startAngle = 90 * 16;
        const int spanAngle = -static_cast<int>(std::lround(m_holdProgress * 360.0 * 16.0));

        QPen glowPen(QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(), 95),
                     9.0, Qt::SolidLine, Qt::RoundCap);
        p.setPen(glowPen);
        p.drawArc(arcRect, startAngle, spanAngle);

        QPen arcPen(QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(), 245),
                    4.5, Qt::SolidLine, Qt::RoundCap);
        p.setPen(arcPen);
        p.drawArc(arcRect, startAngle, spanAngle);
    }

    // Center wake ring glyph & label
    QFont ringFont = font();
    ringFont.setPixelSize(holding ? 14 : 12);
    ringFont.setWeight(QFont::Bold);
    p.setFont(ringFont);
    p.setPen(QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(),
                    holding ? 250 : 175));
    const QString ringLabel = holding
                                  ? QStringLiteral("%1%").arg(static_cast<int>(std::lround(m_holdProgress * 100.0)))
                                  : QStringLiteral("HOLD\nWAKE");
    p.drawText(ringRect, Qt::AlignCenter, ringLabel);

    // Subtle caption directly under the circle
    QFont capFont = font();
    capFont.setPixelSize(11);
    capFont.setWeight(QFont::Medium);
    p.setFont(capFont);
    p.setPen(QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(),
                    holding ? 210 : 115));
    const QRect capRect(static_cast<int>(center.x()) - 96, ringRect.bottom() + 3, 192, 18);
    p.drawText(capRect, Qt::AlignCenter,
               holding ? QStringLiteral("Waking controls…") : QStringLiteral("Hold circle to wake"));
}

void DuoDarkTrackpadOverlay::handlePointerPress(const QPointF &pos) {
    if (!m_active)
        return;

    m_pressed = true;
    m_pressPos = pos;
    m_lastPos = pos;
    m_moveClock.restart();
    m_dragVelPxPerSec = 0.0;
    m_hasDragVel = false;

    if (isInsideWakeCircle(pos)) {
        m_mode = GestureMode::HoldWake;
        m_holdProgress = 0.01;
        m_holdElapsed.start();
        if (m_holdTimer)
            m_holdTimer->start();
        update();
        return;
    }

    m_mode = GestureMode::Undecided;
}

void DuoDarkTrackpadOverlay::handlePointerMove(const QPointF &pos) {
    if (!m_active || !m_pressed)
        return;

    if (m_mode == GestureMode::HoldWake) {
        // Sliding far off the top-center circle cancels wake cleanly
        if (!isInsideWakeCircle(pos, 26.0)) {
            if (m_holdTimer)
                m_holdTimer->stop();
            m_mode = GestureMode::Idle;
            m_holdProgress = 0.0;
            update();
        }
        m_lastPos = pos;
        return;
    }

    const double dtSec = m_moveClock.isValid()
                             ? (static_cast<double>(m_moveClock.nsecsElapsed()) / 1e9)
                             : 0.016;
    const double dx = pos.x() - m_pressPos.x();
    const double dy = pos.y() - m_pressPos.y();
    const bool movedMeaningfully = pointDistance(pos, m_lastPos) >= 0.25;

    auto emitAcceleratedDragStep = [&](double rawStepDy) {
        if (std::abs(rawStepDy) <= 0.01)
            return;
        const double scaledDy = computeAcceleratedScrollDelta(rawStepDy, dtSec, m_scrollAccel);
        const double clampedDt = std::clamp(dtSec, 0.008, 0.080);
        const double instVel = std::clamp(scaledDy / clampedDt, -4200.0, 4200.0);
        m_dragVelPxPerSec = m_hasDragVel ? (m_dragVelPxPerSec * 0.40 + instVel * 0.60) : instVel;
        m_hasDragVel = true;
        Q_EMIT smoothScrollDelta(scaledDy);
    };

    if (m_mode == GestureMode::Undecided) {
        if (std::abs(dy) >= kVerticalDragStartPx && std::abs(dy) > std::abs(dx) * 1.15) {
            m_mode = GestureMode::VerticalDrag;
            emitAcceleratedDragStep(m_lastPos.y() - pos.y());
        } else if (std::abs(dx) >= kTapSlopPx && std::abs(dx) >= std::abs(dy) * 1.15) {
            m_mode = GestureMode::HorizontalSwipe;
        }
    } else if (m_mode == GestureMode::VerticalDrag) {
        emitAcceleratedDragStep(m_lastPos.y() - pos.y());
    }

    m_lastPos = pos;
    if (movedMeaningfully)
        m_moveClock.restart();
}

void DuoDarkTrackpadOverlay::handlePointerRelease(const QPointF &pos) {
    if (!m_active || !m_pressed)
        return;

    const GestureMode finishedMode = m_mode;
    const double dragVel = m_dragVelPxPerSec;
    const bool hadDragVel = m_hasDragVel;
    const qint64 sinceMoveMs = m_moveClock.isValid() ? m_moveClock.elapsed() : 0;
    m_pressed = false;
    m_mode = GestureMode::Idle;
    m_dragVelPxPerSec = 0.0;
    m_hasDragVel = false;

    if (finishedMode == GestureMode::HoldWake) {
        const qint64 elapsed = m_holdElapsed.isValid() ? m_holdElapsed.elapsed() : 0;
        if (m_holdTimer)
            m_holdTimer->stop();
        if (elapsed >= m_holdWakeMs && isInsideWakeCircle(pos, 26.0)) {
            completeWakeFromHold();
        } else {
            // Released early -> cancel cleanly without waking or turning page
            m_holdProgress = 0.0;
            update();
        }
        return;
    }

    if (finishedMode == GestureMode::Idle) {
        // Cancelled hold — do not fire a page turn on release
        return;
    }

    if (finishedMode == GestureMode::HorizontalSwipe) {
        const double dx = pos.x() - m_pressPos.x();
        if (std::abs(dx) >= kHorizontalSwipeMinPx) {
            const int visualDelta = (dx < 0.0) ? 1 : -1;
            if (m_hapticsEnabled)
                DuoHaptics::instance().playTick();
            Q_EMIT pageStepRequested(visualDelta);
        }
        return;
    }

    if (finishedMode == GestureMode::VerticalDrag) {
        if (hadDragVel) {
            const double flingVel = computeKineticFlingVelocity(dragVel, sinceMoveMs, m_scrollAccel);
            if (std::abs(flingVel) >= 45.0)
                Q_EMIT smoothScrollFling(flingVel);
        }
        return;
    }

    if (finishedMode == GestureMode::Undecided && pointDistance(pos, m_pressPos) <= kTapSlopPx) {
        const double midX = std::max(1.0, static_cast<double>(width())) * 0.5;
        const int visualDelta = (pos.x() < midX) ? -1 : 1;
        if (m_hapticsEnabled)
            DuoHaptics::instance().playTick();
        Q_EMIT pageStepRequested(visualDelta);
    }
}

void DuoDarkTrackpadOverlay::handlePointerCancel() {
    resetGestureState();
    if (isVisible())
        update();
}

void DuoDarkTrackpadOverlay::mousePressEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    if (event->button() != Qt::LeftButton && event->button() != Qt::NoButton)
        return;
    handlePointerPress(event->position());
}

void DuoDarkTrackpadOverlay::mouseDoubleClickEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    if (event->button() != Qt::LeftButton && event->button() != Qt::NoButton)
        return;
    handlePointerPress(event->position());
}

void DuoDarkTrackpadOverlay::mouseMoveEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    handlePointerMove(event->position());
}

void DuoDarkTrackpadOverlay::mouseReleaseEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    handlePointerRelease(event->position());
}

void DuoDarkTrackpadOverlay::wheelEvent(QWheelEvent *event) {
    event->accept();
    if (!m_active)
        return;
    const double dy = -static_cast<double>(event->angleDelta().y()) * 0.5;
    if (std::abs(dy) > 0.01)
        Q_EMIT smoothScrollDelta(dy);
}

void DuoDarkTrackpadOverlay::keyPressEvent(QKeyEvent *event) {
    if (m_active && event->key() == Qt::Key_Escape) {
        event->accept();
        if (m_hapticsEnabled)
            DuoHaptics::instance().playConfirm();
        deactivate(true);
        Q_EMIT wakeUiRequested();
        return;
    }
    QWidget::keyPressEvent(event);
}

void DuoDarkTrackpadOverlay::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    if (m_active || m_backlightDimmed) {
        resetGestureState();
        restoreBacklightIfDimmed();
        if (m_active) {
            m_active = false;
            removeAppEventFilterIfIdle();
            Q_EMIT activeChanged(false);
        }
    }
}

void DuoDarkTrackpadOverlay::closeEvent(QCloseEvent *event) {
    m_swallowUntilRelease = false;
    deactivate(true);
    QWidget::closeEvent(event);
}

// =============================================================================
// DuoInlineTrackpadWidget
// =============================================================================

DuoInlineTrackpadWidget::DuoInlineTrackpadWidget(QWidget *parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("DuoInlineTrackpadWidget"));
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setAttribute(Qt::WA_NoMousePropagation, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, false);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setMinimumSize(180, 140);

    m_flashTimer = new QTimer(this);
    m_flashTimer->setSingleShot(true);
    connect(m_flashTimer, &QTimer::timeout, this, [this]() {
        m_flashSide = 0;
        update();
    });
}

void DuoInlineTrackpadWidget::setScrollAcceleration(int accel0To100) {
    m_scrollAccel = std::clamp(accel0To100, 0, 100);
}

void DuoInlineTrackpadWidget::setAccentColor(const QColor &color) {
    if (color.isValid()) {
        m_accentColor = color;
        update();
    }
}

void DuoInlineTrackpadWidget::triggerFlash(int side) {
    m_flashSide = side;
    if (m_flashTimer)
        m_flashTimer->start(160);
    update();
}

bool DuoInlineTrackpadWidget::event(QEvent *event) {
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        event->accept();
        auto *te = static_cast<QTouchEvent *>(event);
        const auto &pts = te->points();
        if (event->type() == QEvent::TouchCancel || pts.isEmpty()) {
            handlePointerCancel();
            return true;
        }
        const QEventPoint *pt = nullptr;
        if (m_activeTouchId != -1) {
            for (const auto &p : pts) {
                if (p.id() == m_activeTouchId) {
                    pt = &p;
                    break;
                }
            }
        }
        if (!pt)
            pt = &pts.first();

        if (event->type() == QEvent::TouchBegin) {
            m_activeTouchId = pt->id();
            handlePointerPress(pt->position());
        } else if (event->type() == QEvent::TouchUpdate) {
            if (m_activeTouchId == -1) {
                m_activeTouchId = pt->id();
                handlePointerPress(pt->position());
            } else if (pt->state() == QEventPoint::Released) {
                handlePointerRelease(pt->position());
                m_activeTouchId = -1;
            } else {
                handlePointerMove(pt->position());
            }
        } else if (event->type() == QEvent::TouchEnd) {
            handlePointerRelease(pt->position());
            m_activeTouchId = -1;
        }
        return true;
    }
    case QEvent::Gesture:
    case QEvent::GestureOverride:
        event->accept();
        return true;
    default:
        break;
    }
    return QWidget::event(event);
}

void DuoInlineTrackpadWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF bounds = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    constexpr qreal radius = 14.0;

    // Dark tactile matte surface
    QPainterPath clipPath;
    clipPath.addRoundedRect(bounds, radius, radius);
    p.save();
    p.setClipPath(clipPath);
    p.fillRect(bounds, m_pressed ? QColor(11, 18, 24) : QColor(7, 11, 15));

    // Subtle tap/turn flash feedback on left or right half
    const qreal midX = bounds.center().x();
    if (m_flashSide != 0) {
        const QRectF halfRect = (m_flashSide < 0)
                                    ? QRectF(bounds.left(), bounds.top(), bounds.width() * 0.5, bounds.height())
                                    : QRectF(midX, bounds.top(), bounds.width() * 0.5, bounds.height());
        p.fillRect(halfRect, QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(), 34));
    }

    // Subtle vertical center divider
    p.setPen(QPen(QColor(148, 163, 184, 34), 1.0, Qt::DashLine));
    p.drawLine(QPointF(midX, bounds.top() + 18.0), QPointF(midX, bounds.bottom() - 36.0));

    // Directional hints: ‹ Prev  |  Next ›
    QFont mainFont = font();
    mainFont.setPixelSize(16);
    mainFont.setWeight(QFont::DemiBold);
    p.setFont(mainFont);

    const QRectF leftRect(bounds.left() + 8.0, bounds.top() + 16.0,
                          bounds.width() * 0.5 - 12.0, bounds.height() - 48.0);
    const QRectF rightRect(midX + 4.0, bounds.top() + 16.0,
                           bounds.width() * 0.5 - 12.0, bounds.height() - 48.0);

    const QColor idleText(148, 163, 184, 145);
    const QColor activeText(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(), 240);

    p.setPen((m_flashSide < 0) ? activeText : idleText);
    p.drawText(leftRect, Qt::AlignCenter, QStringLiteral("‹  Prev"));

    p.setPen((m_flashSide > 0) ? activeText : idleText);
    p.drawText(rightRect, Qt::AlignCenter, QStringLiteral("Next  ›"));

    // Bottom drag hint
    QFont subFont = font();
    subFont.setPixelSize(12);
    subFont.setWeight(QFont::Medium);
    p.setFont(subFont);
    p.setPen(QColor(100, 116, 139, 170));
    const QRectF footRect(bounds.left() + 10.0, bounds.bottom() - 30.0,
                          bounds.width() - 20.0, 22.0);
    p.drawText(footRect, Qt::AlignCenter, QStringLiteral("↕ Drag to Scroll  ·  Tap / Swipe"));
    p.restore();

    // Crisp outer border (glows emerald while touched)
    const QColor borderCol = m_pressed
                                 ? QColor(m_accentColor.red(), m_accentColor.green(), m_accentColor.blue(), 190)
                                 : QColor(30, 41, 59, 220);
    p.setPen(QPen(borderCol, m_pressed ? 2.0 : 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(bounds, radius, radius);
}

void DuoInlineTrackpadWidget::handlePointerPress(const QPointF &pos) {
    m_pressed = true;
    m_mode = GestureMode::Undecided;
    m_pressPos = pos;
    m_lastPos = pos;
    m_moveClock.restart();
    m_dragVelPxPerSec = 0.0;
    m_hasDragVel = false;
    update();
}

void DuoInlineTrackpadWidget::handlePointerMove(const QPointF &pos) {
    if (!m_pressed)
        return;

    const double dtSec = m_moveClock.isValid()
                             ? (static_cast<double>(m_moveClock.nsecsElapsed()) / 1e9)
                             : 0.016;
    const double dx = pos.x() - m_pressPos.x();
    const double dy = pos.y() - m_pressPos.y();
    const bool movedMeaningfully = pointDistance(pos, m_lastPos) >= 0.25;

    auto emitAcceleratedDragStep = [&](double rawStepDy) {
        if (std::abs(rawStepDy) <= 0.01)
            return;
        const double scaledDy = computeAcceleratedScrollDelta(rawStepDy, dtSec, m_scrollAccel);
        const double clampedDt = std::clamp(dtSec, 0.008, 0.080);
        const double instVel = std::clamp(scaledDy / clampedDt, -4200.0, 4200.0);
        m_dragVelPxPerSec = m_hasDragVel ? (m_dragVelPxPerSec * 0.40 + instVel * 0.60) : instVel;
        m_hasDragVel = true;
        Q_EMIT smoothScrollDelta(scaledDy);
    };

    if (m_mode == GestureMode::Undecided) {
        if (std::abs(dy) >= kVerticalDragStartPx && std::abs(dy) > std::abs(dx) * 1.15) {
            m_mode = GestureMode::VerticalDrag;
            emitAcceleratedDragStep(m_lastPos.y() - pos.y());
        } else if (std::abs(dx) >= kTapSlopPx && std::abs(dx) >= std::abs(dy) * 1.15) {
            m_mode = GestureMode::HorizontalSwipe;
        }
    } else if (m_mode == GestureMode::VerticalDrag) {
        emitAcceleratedDragStep(m_lastPos.y() - pos.y());
    }

    m_lastPos = pos;
    if (movedMeaningfully)
        m_moveClock.restart();
}

void DuoInlineTrackpadWidget::handlePointerRelease(const QPointF &pos) {
    if (!m_pressed)
        return;

    const GestureMode finishedMode = m_mode;
    const double dragVel = m_dragVelPxPerSec;
    const bool hadDragVel = m_hasDragVel;
    const qint64 sinceMoveMs = m_moveClock.isValid() ? m_moveClock.elapsed() : 0;
    m_pressed = false;
    m_mode = GestureMode::Idle;
    m_dragVelPxPerSec = 0.0;
    m_hasDragVel = false;
    update();

    if (finishedMode == GestureMode::HorizontalSwipe) {
        const double dx = pos.x() - m_pressPos.x();
        if (std::abs(dx) >= kHorizontalSwipeMinPx) {
            const int visualDelta = (dx < 0.0) ? 1 : -1;
            triggerFlash(visualDelta);
            if (m_hapticsEnabled)
                DuoHaptics::instance().playTick();
            Q_EMIT pageStepRequested(visualDelta);
        }
        return;
    }

    if (finishedMode == GestureMode::VerticalDrag) {
        if (hadDragVel) {
            const double flingVel = computeKineticFlingVelocity(dragVel, sinceMoveMs, m_scrollAccel);
            if (std::abs(flingVel) >= 45.0)
                Q_EMIT smoothScrollFling(flingVel);
        }
        return;
    }

    if (finishedMode == GestureMode::Undecided && pointDistance(pos, m_pressPos) <= kTapSlopPx) {
        const double midX = std::max(1.0, static_cast<double>(width())) * 0.5;
        const int visualDelta = (pos.x() < midX) ? -1 : 1;
        triggerFlash(visualDelta);
        if (m_hapticsEnabled)
            DuoHaptics::instance().playTick();
        Q_EMIT pageStepRequested(visualDelta);
    }
}

void DuoInlineTrackpadWidget::handlePointerCancel() {
    m_pressed = false;
    m_activeTouchId = -1;
    m_mode = GestureMode::Idle;
    m_dragVelPxPerSec = 0.0;
    m_hasDragVel = false;
    update();
}

void DuoInlineTrackpadWidget::mousePressEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    if (event->button() != Qt::LeftButton && event->button() != Qt::NoButton)
        return;
    handlePointerPress(event->position());
}

void DuoInlineTrackpadWidget::mouseDoubleClickEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    if (event->button() != Qt::LeftButton && event->button() != Qt::NoButton)
        return;
    handlePointerPress(event->position());
}

void DuoInlineTrackpadWidget::mouseMoveEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    handlePointerMove(event->position());
}

void DuoInlineTrackpadWidget::mouseReleaseEvent(QMouseEvent *event) {
    event->accept();
    if (m_activeTouchId != -1 && event->source() != Qt::MouseEventNotSynthesized)
        return;
    handlePointerRelease(event->position());
}

void DuoInlineTrackpadWidget::wheelEvent(QWheelEvent *event) {
    event->accept();
    const double dy = -static_cast<double>(event->angleDelta().y()) * 0.5;
    if (std::abs(dy) > 0.01)
        Q_EMIT smoothScrollDelta(dy);
}

} // namespace duoshared
