#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <QWidget>

#include <bitset>
#include <cstdint>
#include <deque>

class QEvent;
class QMouseEvent;
class QPaintEvent;
class QTouchEvent;

namespace duosteam {

struct InputDispatchRecord {
    QString kind;   // "mouse_move", "mouse_btn", "mouse_wheel", "key_macro", "release_all"
    QString detail; // e.g. "dx=12,dy=-4", "left:down", "shift+tab"
    bool usedUinput = false;
};

// Native Linux /dev/uinput virtual PC Mouse + Keyboard Macro Bridge (P8A + P8B):
// - Atomic single-write() batched input_event submission (REL_X + REL_Y + SYN_REPORT in 1 syscall)
// - Non-blocking QTimer macro & click sequencer (zero QThread::msleep on GUI thread!)
// - Stuck-key / stuck-button bitmask watchdog with releaseAllKeys()
// - Full A-Z / 0-9 / F1-F12 / modifiers / nav / middle-click keymap
class PcInputBridge : public QObject {
    Q_OBJECT
public:
    enum class MouseButton {
        Left = 0,
        Right = 1,
        Middle = 2,
    };

    explicit PcInputBridge(QObject *parent = nullptr, bool eagerInit = false);
    ~PcInputBridge() override;

    bool initUinput();
    void shutdownUinput();
    bool isUinputActive() const { return m_uinputFd >= 0; }
    QString backendStatusText() const;

    void moveMouseRelative(int dx, int dy);
    void setMouseButton(MouseButton btn, bool pressed);
    void clickMouseButton(MouseButton btn);
    void scrollWheel(int notches);

    // Non-blocking hotkey macro chord ("esc", "shift+tab", "ctrl+alt+f4", "w", "0"-"9", etc.).
    bool sendMacro(const QString &macroId);

    // Stuck-key watchdog: atomically releases every currently pressed key & mouse button.
    // Call on focus loss, tab switch, Dark Trackpad activation, or game exit.
    void releaseAllKeys();
    void releaseAllInputs() { releaseAllKeys(); }
    int heldKeyCount() const { return static_cast<int>(m_pressedKeys.count()); }

    const QVector<InputDispatchRecord> &recentEvents() const { return m_recentEvents; }
    void clearRecentEvents() { m_recentEvents.clear(); }

    static int linuxKeyCodeForToken(const QString &token);

Q_SIGNALS:
    void inputDispatched(const QString &kind, const QString &detail, bool usedUinput);

private:
    struct PendingMacro {
        QString cleaned;
        QVector<int> codes;
    };

    void ensureInitializedOnce();
    bool emitKeyEventsAtomic(const QVector<int> &codes, bool pressed);
    void pumpMacroQueue();
    void finishActiveMacro();
    void recordEvent(const QString &kind, const QString &detail, bool usedUinput);

    int m_uinputFd = -1;
    bool m_initAttempted = false;
    std::bitset<768> m_pressedKeys;
    QVector<InputDispatchRecord> m_recentEvents;

    std::deque<PendingMacro> m_macroQueue;
    PendingMacro m_activeMacro;
    bool m_macroHeld = false;
    QTimer *m_macroTimer = nullptr;
};

// Capacitive DP-1 PC Mouse Trackpad surface with dt-normalized acceleration,
// tap-to-click, 2-finger right-click/scroll, 3-finger middle-click, and right-edge scroll strip.
class PcTrackpadWidget : public QWidget {
    Q_OBJECT
public:
    explicit PcTrackpadWidget(PcInputBridge *bridge, QWidget *parent = nullptr);

    void setSensitivity(double sens) { m_sensitivity = sens; }
    double sensitivity() const { return m_sensitivity; }
    void setHapticsEnabled(bool enabled) { m_hapticsEnabled = enabled; }

Q_SIGNALS:
    void userActivity();

protected:
    bool event(QEvent *ev) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    QRect trackpadRect() const;
    QRect scrollStripRect() const;
    bool handleTouchEvent(QTouchEvent *tev);

    PcInputBridge *m_bridge = nullptr;
    double m_sensitivity = 1.55;
    bool m_hapticsEnabled = true;

    bool m_touchActive = false;
    bool m_inScrollStrip = false;
    bool m_movedBeyondTap = false;
    int m_maxTouchPoints = 0;
    QPointF m_pressPos;
    QPointF m_lastPos;
    double m_accumX = 0.0;
    double m_accumY = 0.0;
    double m_scrollAccum = 0.0;
    qint64 m_pressTimeMs = 0;
    QElapsedTimer m_moveTimer;
};

} // namespace duosteam
