#pragma once

#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include <cstdint>

class QElapsedTimer;
class QMouseEvent;
class QPaintEvent;
class QPushButton;

namespace duosteam {

struct InputDispatchRecord {
    QString kind;   // "mouse_move", "mouse_btn", "mouse_wheel", "key_macro"
    QString detail; // e.g. "dx=12,dy=-4", "left:click", "shift+tab"
    bool usedUinput = false;
};

// Native Linux /dev/uinput virtual PC Mouse + Keyboard Macro Bridge for zero-alt-tab
// DP-1 control of Windows games running on DSI-1. Gracefully falls back to Qt/in-memory
// dispatch when /dev/uinput is unavailable (e.g., restricted sandbox or test harness).
class PcInputBridge : public QObject {
    Q_OBJECT
public:
    enum class MouseButton {
        Left = 0,
        Right = 1,
        Middle = 2,
    };

    explicit PcInputBridge(QObject *parent = nullptr);
    ~PcInputBridge() override;

    bool initUinput();
    void shutdownUinput();
    bool isUinputActive() const { return m_uinputFd >= 0; }
    QString backendStatusText() const;

    void moveMouseRelative(int dx, int dy);
    void setMouseButton(MouseButton btn, bool pressed);
    void clickMouseButton(MouseButton btn);
    void scrollWheel(int notches);

    // Send a named hotkey macro chord:
    // "esc", "tab", "enter", "space", "f5", "f9", "shift+tab", "alt+f4", or custom "+" chord.
    bool sendMacro(const QString &macroId);

    const QVector<InputDispatchRecord> &recentEvents() const { return m_recentEvents; }
    void clearRecentEvents() { m_recentEvents.clear(); }

Q_SIGNALS:
    void inputDispatched(const QString &kind, const QString &detail, bool usedUinput);

private:
    bool emitEv(uint16_t type, uint16_t code, int32_t value);
    bool emitSync();
    void recordEvent(const QString &kind, const QString &detail, bool usedUinput);
    static int linuxKeyCodeForToken(const QString &token);

    int m_uinputFd = -1;
    QVector<InputDispatchRecord> m_recentEvents;
};

// Capacitive DP-1 PC Mouse Trackpad surface with acceleration, tap-to-click,
// vertical scroll strip on right edge, and dedicated L-Click / R-Click buttons.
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
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QRect trackpadRect() const;
    QRect scrollStripRect() const;

    PcInputBridge *m_bridge = nullptr;
    double m_sensitivity = 1.55;
    bool m_hapticsEnabled = true;

    bool m_touchActive = false;
    bool m_inScrollStrip = false;
    bool m_movedBeyondTap = false;
    QPointF m_pressPos;
    QPointF m_lastPos;
    double m_accumX = 0.0;
    double m_accumY = 0.0;
    double m_scrollAccum = 0.0;
    qint64 m_pressTimeMs = 0;
};

} // namespace duosteam
