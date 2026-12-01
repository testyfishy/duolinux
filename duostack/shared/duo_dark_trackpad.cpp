#include "duo_dark_trackpad.h"

#include "duo_haptics.h"
#include "duo_power.h"

#include <QCloseEvent>
#include <QEvent>
#include <QHideEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace duoshared {

namespace {

constexpr double kTapSlopPx = 22.0;
constexpr double kDoubleTapSlopPx = 96.0;
constexpr double kHorizontalSwipeMinPx = 56.0;
constexpr double kVerticalDragStartPx = 14.0;

double pointDistance(const QPointF &a, const QPointF &b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

} // namespace

DuoDarkTrackpadOverlay::DuoDarkTrackpadOverlay(QWidget *deckWindow)
    : QWidget(deckWindow), m_deckWindow(deckWindow) {
    setObjectName(QStringLiteral("DuoDarkTrackpadOverlay"));
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    setAttribute(Qt::WA_NoSystemBackground, false);
    setAutoFillBackground(true);
    setFocusPolicy(Qt::StrongFocus);

    QPalette pal = palette();
    pal.setColor(QPalette::Window, Qt::black);
    setPalette(pal);

    m_singleTapTimer = new QTimer(this);
    m_singleTapTimer->setSingleShot(true);
    connect(m_singleTapTimer, &QTimer::timeout, this, &DuoDarkTrackpadOverlay::firePendingSingleTap);

    if (m_deckWindow)
        m_deckWindow->installEventFilter(this);

    hide();
}

DuoDarkTrackpadOverlay::~DuoDarkTrackpadOverlay() {
    restoreBacklightIfDimmed();
}

void DuoDarkTrackpadOverlay::setSavedBacklight(int brightness) {
    m_savedBacklight = std::clamp(brightness, 1, 255);
}

void DuoDarkTrackpadOverlay::setDoubleTapWindowMs(int ms) {
    m_doubleTapWindowMs = std::clamp(ms, 150, 600);
}

void DuoDarkTrackpadOverlay::activate() {
    if (m_active) {
        syncGeometryToParent();
        show();
        raise();
        return;
    }

    const int currentBl = readBottomBacklight();
    if (currentBl > 0)
        m_savedBacklight = std::clamp(currentBl, 1, 255);

    resetGestureState();
    m_active = true;

    syncGeometryToParent();
    show();
    raise();
    setFocus(Qt::OtherFocusReason);

    m_backlightDimmed = true;
    setBottomBacklight(0);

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
    if (m_singleTapTimer)
        m_singleTapTimer->stop();
    m_pressed = false;
    m_mode = GestureMode::Idle;
    m_pendingTapActive = false;
    m_pendingTapDelta = 0;
}

void DuoDarkTrackpadOverlay::firePendingSingleTap() {
    if (!m_pendingTapActive)
        return;
    const int delta = m_pendingTapDelta;
    m_pendingTapActive = false;
    m_pendingTapDelta = 0;

    if (!m_active || delta == 0)
        return;

    if (m_hapticsEnabled)
        DuoHaptics::instance().playTick();
    Q_EMIT pageStepRequested(delta);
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
            if (m_active || m_backlightDimmed)
                deactivate(true);
            break;
        default:
            break;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void DuoDarkTrackpadOverlay::paintEvent(QPaintEvent *event) {
    QPainter p(this);
    p.fillRect(event ? event->rect() : rect(), Qt::black);
}

void DuoDarkTrackpadOverlay::handlePress(const QPointF &pos, Qt::MouseButton button) {
    if (!m_active)
        return;
    if (button != Qt::LeftButton && button != Qt::NoButton)
        return;

    if (m_pendingTapActive &&
        m_lastTapElapsed.isValid() &&
        m_lastTapElapsed.elapsed() <= m_doubleTapWindowMs &&
        pointDistance(pos, m_lastTapPos) <= kDoubleTapSlopPx) {
        // Second tap within double-tap window: cancel pending page turn and wake on release.
        m_singleTapTimer->stop();
        m_pendingTapActive = false;
        m_pendingTapDelta = 0;
        m_pressed = true;
        m_mode = GestureMode::WakePending;
        m_pressPos = pos;
        m_lastPos = pos;
        return;
    }

    m_pressed = true;
    m_mode = GestureMode::Undecided;
    m_pressPos = pos;
    m_lastPos = pos;
}

void DuoDarkTrackpadOverlay::mousePressEvent(QMouseEvent *event) {
    event->accept();
    handlePress(event->position(), event->button());
}

void DuoDarkTrackpadOverlay::mouseDoubleClickEvent(QMouseEvent *event) {
    event->accept();
    handlePress(event->position(), event->button());
}

void DuoDarkTrackpadOverlay::mouseMoveEvent(QMouseEvent *event) {
    event->accept();
    if (!m_active || !m_pressed || m_mode == GestureMode::WakePending)
        return;

    const QPointF pos = event->position();
    const double dx = pos.x() - m_pressPos.x();
    const double dy = pos.y() - m_pressPos.y();

    if (m_mode == GestureMode::Undecided) {
        if (std::abs(dy) >= kVerticalDragStartPx && std::abs(dy) > std::abs(dx) * 1.15) {
            m_mode = GestureMode::VerticalDrag;
            m_singleTapTimer->stop();
            m_pendingTapActive = false;
            const double stepDy = m_lastPos.y() - pos.y();
            if (std::abs(stepDy) > 0.01)
                Q_EMIT smoothScrollDelta(stepDy);
        } else if (std::abs(dx) >= kTapSlopPx && std::abs(dx) >= std::abs(dy) * 1.15) {
            m_mode = GestureMode::HorizontalSwipe;
            m_singleTapTimer->stop();
            m_pendingTapActive = false;
        }
    } else if (m_mode == GestureMode::VerticalDrag) {
        const double stepDy = m_lastPos.y() - pos.y();
        if (std::abs(stepDy) > 0.01)
            Q_EMIT smoothScrollDelta(stepDy);
    }

    m_lastPos = pos;
}

void DuoDarkTrackpadOverlay::mouseReleaseEvent(QMouseEvent *event) {
    event->accept();
    if (!m_active || !m_pressed)
        return;

    const GestureMode finishedMode = m_mode;
    const QPointF pos = event->position();
    m_pressed = false;
    m_mode = GestureMode::Idle;

    if (finishedMode == GestureMode::WakePending) {
        if (m_hapticsEnabled)
            DuoHaptics::instance().playConfirm();
        // Event is already accepted on this overlay; deactivating here ensures the
        // wake release never propagates to widgets underneath.
        deactivate(true);
        Q_EMIT wakeUiRequested();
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

    if (finishedMode == GestureMode::VerticalDrag)
        return;

    if (finishedMode == GestureMode::Undecided && pointDistance(pos, m_pressPos) <= kTapSlopPx) {
        const double midX = std::max(1.0, static_cast<double>(width())) * 0.5;
        m_pendingTapDelta = (pos.x() < midX) ? -1 : 1;
        m_pendingTapActive = true;
        m_lastTapPos = pos;
        m_lastTapElapsed.start();
        m_singleTapTimer->start(m_doubleTapWindowMs);
    }
}

void DuoDarkTrackpadOverlay::wheelEvent(QWheelEvent *event) {
    event->accept();
    if (!m_active)
        return;
    const double dy = -static_cast<double>(event->angleDelta().y()) * 0.5;
    if (std::abs(dy) > 0.01)
        Q_EMIT smoothScrollDelta(dy);
}

void DuoDarkTrackpadOverlay::hideEvent(QHideEvent *event) {
    QWidget::hideEvent(event);
    if (m_active || m_backlightDimmed) {
        resetGestureState();
        restoreBacklightIfDimmed();
        if (m_active) {
            m_active = false;
            Q_EMIT activeChanged(false);
        }
    }
}

void DuoDarkTrackpadOverlay::closeEvent(QCloseEvent *event) {
    deactivate(true);
    QWidget::closeEvent(event);
}

} // namespace duoshared
