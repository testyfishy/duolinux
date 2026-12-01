#include "pc_input_bridge.h"
#include "duo_haptics.h"

#include <QDateTime>
#include <QMouseEvent>
#include <QPainter>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__linux__)
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace duosteam {

PcInputBridge::PcInputBridge(QObject *parent)
    : QObject(parent) {
    initUinput();
}

PcInputBridge::~PcInputBridge() {
    shutdownUinput();
}

bool PcInputBridge::initUinput() {
#if defined(__linux__)
    if (m_uinputFd >= 0)
        return true;

    int fd = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0)
        fd = ::open("/dev/input/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0)
        return false;

    auto setupFailed = [&fd]() {
        ::close(fd);
        fd = -1;
        return false;
    };

    if (::ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        ::ioctl(fd, UI_SET_EVBIT, EV_REL) < 0 ||
        ::ioctl(fd, UI_SET_EVBIT, EV_SYN) < 0) {
        return setupFailed();
    }

    // Relative mouse axes + scroll wheel
    ::ioctl(fd, UI_SET_RELBIT, REL_X);
    ::ioctl(fd, UI_SET_RELBIT, REL_Y);
    ::ioctl(fd, UI_SET_RELBIT, REL_WHEEL);

    // Mouse buttons
    ::ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ::ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ::ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);

    // Full standard keyboard keys (ESC..F12, modifiers, letters, numbers, arrows)
    for (int k = KEY_ESC; k <= KEY_F12; ++k)
        ::ioctl(fd, UI_SET_KEYBIT, k);
    for (int k : {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END,
                  KEY_PAGEUP, KEY_PAGEDOWN, KEY_DELETE, KEY_INSERT, KEY_RIGHTCTRL, KEY_RIGHTALT}) {
        ::ioctl(fd, UI_SET_KEYBIT, k);
    }

    struct uinput_setup usetup {};
    std::memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_USB;
    usetup.id.vendor = 0x1D6B;  // Linux Foundation virtual device
    usetup.id.product = 0xD057; // DuoSteam virtual PC deck
    usetup.id.version = 1;
    std::strncpy(usetup.name, "DuoSteam Virtual PC Trackpad & Macros", UINPUT_MAX_NAME_SIZE - 1);

    if (::ioctl(fd, UI_DEV_SETUP, &usetup) < 0 || ::ioctl(fd, UI_DEV_CREATE) < 0)
        return setupFailed();

    m_uinputFd = fd;
    return true;
#else
    return false;
#endif
}

void PcInputBridge::shutdownUinput() {
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        ::ioctl(m_uinputFd, UI_DEV_DESTROY);
        ::close(m_uinputFd);
        m_uinputFd = -1;
    }
#endif
}

QString PcInputBridge::backendStatusText() const {
    return isUinputActive()
               ? QStringLiteral("Kernel uinput Active")
               : QStringLiteral("Fallback Bridge (no /dev/uinput)");
}

bool PcInputBridge::emitEv(uint16_t type, uint16_t code, int32_t value) {
#if defined(__linux__)
    if (m_uinputFd < 0)
        return false;
    struct input_event ev {};
    std::memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    const ssize_t n = ::write(m_uinputFd, &ev, sizeof(ev));
    return n == static_cast<ssize_t>(sizeof(ev));
#else
    Q_UNUSED(type);
    Q_UNUSED(code);
    Q_UNUSED(value);
    return false;
#endif
}

bool PcInputBridge::emitSync() {
#if defined(__linux__)
    return emitEv(EV_SYN, SYN_REPORT, 0);
#else
    return false;
#endif
}

void PcInputBridge::recordEvent(const QString &kind, const QString &detail, bool usedUinput) {
    if (m_recentEvents.size() >= 128)
        m_recentEvents.removeFirst();
    m_recentEvents.append(InputDispatchRecord{kind, detail, usedUinput});
    Q_EMIT inputDispatched(kind, detail, usedUinput);
}

void PcInputBridge::moveMouseRelative(int dx, int dy) {
    if (dx == 0 && dy == 0)
        return;
    bool hw = false;
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        if (dx != 0)
            emitEv(EV_REL, REL_X, dx);
        if (dy != 0)
            emitEv(EV_REL, REL_Y, dy);
        hw = emitSync();
    }
#endif
    recordEvent(QStringLiteral("mouse_move"), QStringLiteral("dx=%1,dy=%2").arg(dx).arg(dy), hw);
}

void PcInputBridge::setMouseButton(MouseButton btn, bool pressed) {
    bool hw = false;
    const QString bName = (btn == MouseButton::Right) ? QStringLiteral("right")
                        : (btn == MouseButton::Middle) ? QStringLiteral("middle")
                                                       : QStringLiteral("left");
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        const uint16_t code = (btn == MouseButton::Right) ? BTN_RIGHT
                            : (btn == MouseButton::Middle) ? BTN_MIDDLE
                                                           : BTN_LEFT;
        emitEv(EV_KEY, code, pressed ? 1 : 0);
        hw = emitSync();
    }
#endif
    recordEvent(QStringLiteral("mouse_btn"),
                QStringLiteral("%1:%2").arg(bName, pressed ? QStringLiteral("down") : QStringLiteral("up")),
                hw);
}

void PcInputBridge::clickMouseButton(MouseButton btn) {
    setMouseButton(btn, true);
    QThread::msleep(12);
    setMouseButton(btn, false);
}

void PcInputBridge::scrollWheel(int notches) {
    if (notches == 0)
        return;
    bool hw = false;
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        emitEv(EV_REL, REL_WHEEL, notches);
        hw = emitSync();
    }
#endif
    recordEvent(QStringLiteral("mouse_wheel"), QStringLiteral("notches=%1").arg(notches), hw);
}

int PcInputBridge::linuxKeyCodeForToken(const QString &token) {
#if defined(__linux__)
    const QString t = token.trimmed().toLower();
    if (t == QLatin1String("esc") || t == QLatin1String("escape")) return KEY_ESC;
    if (t == QLatin1String("tab")) return KEY_TAB;
    if (t == QLatin1String("enter") || t == QLatin1String("return")) return KEY_ENTER;
    if (t == QLatin1String("space")) return KEY_SPACE;
    if (t == QLatin1String("backspace")) return KEY_BACKSPACE;
    if (t == QLatin1String("shift") || t == QLatin1String("lshift")) return KEY_LEFTSHIFT;
    if (t == QLatin1String("ctrl") || t == QLatin1String("lctrl")) return KEY_LEFTCTRL;
    if (t == QLatin1String("alt") || t == QLatin1String("lalt")) return KEY_LEFTALT;
    if (t == QLatin1String("f1")) return KEY_F1;
    if (t == QLatin1String("f2")) return KEY_F2;
    if (t == QLatin1String("f3")) return KEY_F3;
    if (t == QLatin1String("f4")) return KEY_F4;
    if (t == QLatin1String("f5")) return KEY_F5;
    if (t == QLatin1String("f6")) return KEY_F6;
    if (t == QLatin1String("f7")) return KEY_F7;
    if (t == QLatin1String("f8")) return KEY_F8;
    if (t == QLatin1String("f9")) return KEY_F9;
    if (t == QLatin1String("f10")) return KEY_F10;
    if (t == QLatin1String("f11")) return KEY_F11;
    if (t == QLatin1String("f12")) return KEY_F12;
    if (t == QLatin1String("up")) return KEY_UP;
    if (t == QLatin1String("down")) return KEY_DOWN;
    if (t == QLatin1String("left")) return KEY_LEFT;
    if (t == QLatin1String("right")) return KEY_RIGHT;
    if (t == QLatin1String("m")) return KEY_M;
    if (t == QLatin1String("i")) return KEY_I;
    if (t == QLatin1String("e")) return KEY_E;
    if (t == QLatin1String("q")) return KEY_Q;
    if (t == QLatin1String("r")) return KEY_R;
    if (t == QLatin1String("1")) return KEY_1;
    if (t == QLatin1String("2")) return KEY_2;
    if (t == QLatin1String("3")) return KEY_3;
    if (t == QLatin1String("4")) return KEY_4;
    return -1;
#else
    Q_UNUSED(token);
    return 1;
#endif
}

bool PcInputBridge::sendMacro(const QString &macroId) {
    const QString cleaned = macroId.trimmed().toLower();
    if (cleaned.isEmpty())
        return false;

    const QStringList parts = cleaned.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    QVector<int> codes;
    codes.reserve(parts.size());
    for (const QString &p : parts) {
        const int c = linuxKeyCodeForToken(p);
        if (c < 0)
            return false;
        codes.append(c);
    }
    if (codes.isEmpty())
        return false;

    bool hw = false;
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        for (int c : codes)
            emitEv(EV_KEY, static_cast<uint16_t>(c), 1);
        emitSync();
        QThread::msleep(18);
        for (int i = codes.size() - 1; i >= 0; --i)
            emitEv(EV_KEY, static_cast<uint16_t>(codes[i]), 0);
        hw = emitSync();
    }
#endif
    recordEvent(QStringLiteral("key_macro"), cleaned, hw);
    return true;
}

// ---------------------------------------------------------------------------
// PcTrackpadWidget (Capacitive PC Mouse Surface + Right-Edge Scroll Strip)
// ---------------------------------------------------------------------------

PcTrackpadWidget::PcTrackpadWidget(PcInputBridge *bridge, QWidget *parent)
    : QWidget(parent), m_bridge(bridge) {
    setMinimumSize(220, 180);
    setAttribute(Qt::WA_AcceptTouchEvents, false);
    setCursor(Qt::CrossCursor);
}

QRect PcTrackpadWidget::trackpadRect() const {
    const int stripW = 46;
    return QRect(4, 4, std::max(80, width() - stripW - 14), std::max(80, height() - 8));
}

QRect PcTrackpadWidget::scrollStripRect() const {
    const QRect pad = trackpadRect();
    return QRect(pad.right() + 6, 4, std::max(36, width() - pad.right() - 10), pad.height());
}

void PcTrackpadWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect pad = trackpadRect();
    const QRect scroll = scrollStripRect();

    // Main trackpad glass surface
    p.setBrush(m_touchActive && !m_inScrollStrip ? QColor(14, 24, 38) : QColor(9, 13, 20));
    p.setPen(QPen(m_touchActive && !m_inScrollStrip ? QColor(102, 192, 244) : QColor(42, 56, 78), 1.5));
    p.drawRoundedRect(pad, 14, 14);

    // Subtle capacitive dot grid
    p.setPen(QColor(56, 189, 248, 34));
    for (int x = pad.left() + 24; x < pad.right() - 16; x += 28) {
        for (int y = pad.top() + 24; y < pad.bottom() - 16; y += 28)
            p.drawPoint(x, y);
    }

    p.setPen(QColor(148, 163, 184, 195));
    QFont f = font();
    f.setPixelSize(13);
    f.setBold(true);
    p.setFont(f);
    p.drawText(pad.adjusted(12, 10, -12, -10), Qt::AlignTop | Qt::AlignLeft,
               QStringLiteral("PC TRACKPAD"));
    f.setPixelSize(11);
    f.setBold(false);
    p.setFont(f);
    p.setPen(QColor(100, 116, 139));
    p.drawText(pad.adjusted(12, 10, -12, -10), Qt::AlignBottom | Qt::AlignLeft,
               QStringLiteral("Drag: Move Cursor · Tap: Left-Click"));

    // Right vertical scroll strip
    p.setBrush(m_touchActive && m_inScrollStrip ? QColor(14, 34, 52) : QColor(12, 18, 28));
    p.setPen(QPen(m_touchActive && m_inScrollStrip ? QColor(102, 192, 244) : QColor(42, 56, 78), 1.5));
    p.drawRoundedRect(scroll, 12, 12);

    p.setPen(QColor(148, 163, 184));
    p.drawText(scroll, Qt::AlignCenter, QStringLiteral("▲\nS\nC\nR\n▼"));
}

void PcTrackpadWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton)
        return;
    m_touchActive = true;
    m_pressPos = event->position();
    m_lastPos = m_pressPos;
    m_inScrollStrip = scrollStripRect().contains(m_pressPos.toPoint());
    m_movedBeyondTap = false;
    m_accumX = 0.0;
    m_accumY = 0.0;
    m_scrollAccum = 0.0;
    m_pressTimeMs = QDateTime::currentMSecsSinceEpoch();
    Q_EMIT userActivity();
    update();
}

void PcTrackpadWidget::mouseMoveEvent(QMouseEvent *event) {
    if (!m_touchActive || !m_bridge)
        return;
    const QPointF pos = event->position();
    const QPointF delta = pos - m_lastPos;
    m_lastPos = pos;

    if ((pos - m_pressPos).manhattanLength() > 10.0)
        m_movedBeyondTap = true;

    Q_EMIT userActivity();

    if (m_inScrollStrip) {
        m_scrollAccum += delta.y();
        const int notches = static_cast<int>(m_scrollAccum / 24.0);
        if (notches != 0) {
            m_scrollAccum -= static_cast<double>(notches) * 24.0;
            m_bridge->scrollWheel(-notches);
            if (m_hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
        }
        return;
    }

    // Nonlinear handheld thumb acceleration for precise slow aim + fast edge sweeps
    const double speed = std::hypot(delta.x(), delta.y());
    const double gain = m_sensitivity * (1.0 + std::min(1.8, speed / 22.0));
    m_accumX += delta.x() * gain;
    m_accumY += delta.y() * gain;
    const int ix = static_cast<int>(std::trunc(m_accumX));
    const int iy = static_cast<int>(std::trunc(m_accumY));
    if (ix != 0 || iy != 0) {
        m_accumX -= static_cast<double>(ix);
        m_accumY -= static_cast<double>(iy);
        m_bridge->moveMouseRelative(ix, iy);
    }
}

void PcTrackpadWidget::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton || !m_touchActive)
        return;
    const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_pressTimeMs;
    const bool wasTap = !m_inScrollStrip && !m_movedBeyondTap && elapsed <= 240;
    m_touchActive = false;
    m_inScrollStrip = false;
    update();

    if (wasTap && m_bridge) {
        m_bridge->clickMouseButton(PcInputBridge::MouseButton::Left);
        if (m_hapticsEnabled)
            duoshared::DuoHaptics::instance().playTick();
    }
    Q_EMIT userActivity();
}

} // namespace duosteam
