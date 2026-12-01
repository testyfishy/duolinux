#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QWidget>

class QCloseEvent;
class QEvent;
class QHideEvent;
class QKeyEvent;
class QMouseEvent;
class QPaintEvent;
class QTimer;
class QWheelEvent;

namespace duoshared {

// Full-window dim capacitive trackpad overlay for the DP-1 bottom screen.
// Dims DP-1 hardware backlight to whisper-dim (default 2/255) via setBottomBacklight()
// while keeping ft5x06 touch live across the entire dark glass surface with ZERO
// touch/mouse bleed-through to underlying widgets.
//
// Gesture grammar:
//   - Tap Left / Swipe Right     -> pageStepRequested(-1) + aw86927 micro-tick haptic
//   - Tap Right / Swipe Left     -> pageStepRequested(+1) + aw86927 micro-tick haptic
//   - Vertical Drag              -> smoothScrollDelta(dyPx) (positive = finger up / scroll down)
//   - Hold Top-Center Ring (~0.9s) -> smoothly fills glowing progress ring & fades overlay
//                                     opacity down 0% -> 100%, plays confirm haptic, restores
//                                     saved backlight, hides cleanly & swallows release!
//   - Pressing outside ring or releasing early cancels cleanly without waking.
//   - Escape key                 -> wakes cleanly (for keyboard / selftest accessibility).
class DuoDarkTrackpadOverlay : public QWidget {
    Q_OBJECT
public:
    explicit DuoDarkTrackpadOverlay(QWidget *deckWindow);
    ~DuoDarkTrackpadOverlay() override;

    void activate();
    void deactivate(bool restoreBacklight = true);
    void setActive(bool active);
    bool isActive() const { return m_active; }

    int savedBacklight() const { return m_savedBacklight; }
    void setSavedBacklight(int brightness);

    int dimBacklight() const { return m_dimBacklight; }
    void setDimBacklight(int brightness);

    int holdWakeMs() const { return m_holdWakeMs; }
    void setHoldWakeMs(int ms);

    // Backwards-compatible accessors (no-op for wake; double-tap wake is replaced by hold ring)
    int doubleTapWindowMs() const { return m_doubleTapWindowMs; }
    void setDoubleTapWindowMs(int ms);

    bool hapticsEnabled() const { return m_hapticsEnabled; }
    void setHapticsEnabled(bool enabled) { m_hapticsEnabled = enabled; }

    int scrollAcceleration() const { return m_scrollAccel; }
    void setScrollAcceleration(int accel0To100);

    void setAccentColor(const QColor &color);
    QColor accentColor() const { return m_accentColor; }

    QRect wakeCircleRect() const;
    QPointF wakeCircleCenter() const;
    qreal holdProgress() const { return m_holdProgress; }
    qreal overlayOpacity() const;

Q_SIGNALS:
    void pageStepRequested(int visualDelta);
    void smoothScrollDelta(double dyPx);
    void smoothScrollFling(double velPxPerSec);
    void wakeUiRequested();
    void activeChanged(bool active);

protected:
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    enum class GestureMode {
        Idle,
        Undecided,
        VerticalDrag,
        HorizontalSwipe,
        HoldWake,
    };

    bool isInsideWakeCircle(const QPointF &pos, double extraMarginPx = 10.0) const;
    void handlePointerPress(const QPointF &pos);
    void handlePointerMove(const QPointF &pos);
    void handlePointerRelease(const QPointF &pos);
    void handlePointerCancel();
    void onHoldTick();
    void completeWakeFromHold();
    void syncGeometryToParent();
    void restoreBacklightIfDimmed();
    void resetGestureState();
    void installAppEventFilter();
    void removeAppEventFilterIfIdle();

    QPointer<QWidget> m_deckWindow;
    QTimer *m_holdTimer = nullptr;
    QTimer *m_postWakeSwallowTimer = nullptr;
    QElapsedTimer m_holdElapsed;

    bool m_active = false;
    bool m_backlightDimmed = false;
    bool m_hapticsEnabled = true;
    bool m_appFilterInstalled = false;
    bool m_swallowUntilRelease = false;
    int m_savedBacklight = 180;
    int m_dimBacklight = 2;
    int m_holdWakeMs = 900;
    int m_doubleTapWindowMs = 320;
    int m_scrollAccel = 65;
    QColor m_accentColor{52, 211, 153};

    bool m_pressed = false;
    int m_activeTouchId = -1;
    GestureMode m_mode = GestureMode::Idle;
    QPointF m_pressPos;
    QPointF m_lastPos;
    QElapsedTimer m_moveClock;
    double m_dragVelPxPerSec = 0.0;
    bool m_hasDragVel = false;
    qreal m_holdProgress = 0.0;
};

using DuoDarkTrackpad = DuoDarkTrackpadOverlay;

// Always-visible tactile thumb trackpad widget for inline deck use (e.g. DuoRead 2-col Read Deck).
// Shares the same zero-bleed-through touch + mouse gesture engine:
//   - Tap Left / Swipe Right   -> pageStepRequested(-1) + aw86927 micro-tick haptic
//   - Tap Right / Swipe Left   -> pageStepRequested(+1) + aw86927 micro-tick haptic
//   - Vertical Drag / Wheel    -> smoothScrollDelta(dyPx) + kinetic smoothScrollFling(velPxPerSec)
class DuoInlineTrackpadWidget : public QWidget {
    Q_OBJECT
public:
    explicit DuoInlineTrackpadWidget(QWidget *parent = nullptr);
    ~DuoInlineTrackpadWidget() override = default;

    bool hapticsEnabled() const { return m_hapticsEnabled; }
    void setHapticsEnabled(bool enabled) { m_hapticsEnabled = enabled; }

    int scrollAcceleration() const { return m_scrollAccel; }
    void setScrollAcceleration(int accel0To100);

    void setAccentColor(const QColor &color);
    QColor accentColor() const { return m_accentColor; }

Q_SIGNALS:
    void pageStepRequested(int visualDelta);
    void smoothScrollDelta(double dyPx);
    void smoothScrollFling(double velPxPerSec);

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    enum class GestureMode {
        Idle,
        Undecided,
        VerticalDrag,
        HorizontalSwipe,
    };

    void handlePointerPress(const QPointF &pos);
    void handlePointerMove(const QPointF &pos);
    void handlePointerRelease(const QPointF &pos);
    void handlePointerCancel();
    void triggerFlash(int side);

    QTimer *m_flashTimer = nullptr;
    QColor m_accentColor{52, 211, 153};
    bool m_hapticsEnabled = true;
    int m_scrollAccel = 65;

    bool m_pressed = false;
    int m_activeTouchId = -1;
    GestureMode m_mode = GestureMode::Idle;
    QPointF m_pressPos;
    QPointF m_lastPos;
    QElapsedTimer m_moveClock;
    double m_dragVelPxPerSec = 0.0;
    bool m_hasDragVel = false;
    int m_flashSide = 0; // -1 = left, +1 = right, 0 = none
};

} // namespace duoshared
