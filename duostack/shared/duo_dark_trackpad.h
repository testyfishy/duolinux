#pragma once

#include <QElapsedTimer>
#include <QPointF>
#include <QPointer>
#include <QWidget>

class QCloseEvent;
class QEvent;
class QHideEvent;
class QMouseEvent;
class QPaintEvent;
class QTimer;
class QWheelEvent;

namespace duoshared {

// Full-window solid-black capacitive trackpad overlay for the DP-1 bottom screen.
// Turns the DP-1 backlight completely off (0/255) via setBottomBacklight(0) while
// keeping ft5x06 touch live across the entire dark glass surface.
//
// Gesture grammar:
//   - Tap Left / Swipe Right   -> pageStepRequested(-1) + aw86927 micro-tick haptic
//   - Tap Right / Swipe Left   -> pageStepRequested(+1) + aw86927 micro-tick haptic
//   - Vertical Drag            -> smoothScrollDelta(dyPx) (positive = finger up / scroll down)
//   - Double-Tap (<= 320 ms)   -> restores saved backlight, hides overlay cleanly without
//                                 firing underlying widgets, emits wakeUiRequested() + confirm haptic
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

    int doubleTapWindowMs() const { return m_doubleTapWindowMs; }
    void setDoubleTapWindowMs(int ms);

    bool hapticsEnabled() const { return m_hapticsEnabled; }
    void setHapticsEnabled(bool enabled) { m_hapticsEnabled = enabled; }

Q_SIGNALS:
    void pageStepRequested(int visualDelta);
    void smoothScrollDelta(double dyPx);
    void wakeUiRequested();
    void activeChanged(bool active);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    enum class GestureMode {
        Idle,
        Undecided,
        VerticalDrag,
        HorizontalSwipe,
        WakePending,
    };

    void handlePress(const QPointF &pos, Qt::MouseButton button);
    void syncGeometryToParent();
    void restoreBacklightIfDimmed();
    void resetGestureState();
    void firePendingSingleTap();

    QPointer<QWidget> m_deckWindow;
    QTimer *m_singleTapTimer = nullptr;

    bool m_active = false;
    bool m_backlightDimmed = false;
    bool m_hapticsEnabled = true;
    int m_savedBacklight = 180;
    int m_doubleTapWindowMs = 320;

    bool m_pressed = false;
    GestureMode m_mode = GestureMode::Idle;
    QPointF m_pressPos;
    QPointF m_lastPos;

    bool m_pendingTapActive = false;
    int m_pendingTapDelta = 0;
    QPointF m_lastTapPos;
    QElapsedTimer m_lastTapElapsed;
};

using DuoDarkTrackpad = DuoDarkTrackpadOverlay;

} // namespace duoshared
