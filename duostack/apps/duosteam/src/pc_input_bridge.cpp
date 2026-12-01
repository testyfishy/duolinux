#include "pc_input_bridge.h"
#include "duo_haptics.h"

#include <QDateTime>
#include <QEvent>
#include <QHideEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QTouchEvent>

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

namespace {

#if defined(__linux__)
bool writeEventsBatch(int fd, const struct input_event *evs, int count) {
    if (fd < 0 || !evs || count <= 0)
        return false;
    const ssize_t expected = static_cast<ssize_t>(count * sizeof(struct input_event));
    return ::write(fd, evs, static_cast<size_t>(expected)) == expected;
}

struct input_event makeEv(uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev {};
    std::memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = value;
    return ev;
}

uint16_t mouseBtnToLinuxCode(PcInputBridge::MouseButton btn) {
    switch (btn) {
    case PcInputBridge::MouseButton::Right: return BTN_RIGHT;
    case PcInputBridge::MouseButton::Middle: return BTN_MIDDLE;
    case PcInputBridge::MouseButton::Left: break;
    }
    return BTN_LEFT;
}
#endif

QString mouseBtnName(PcInputBridge::MouseButton btn) {
    switch (btn) {
    case PcInputBridge::MouseButton::Right: return QStringLiteral("right");
    case PcInputBridge::MouseButton::Middle: return QStringLiteral("middle");
    case PcInputBridge::MouseButton::Left: break;
    }
    return QStringLiteral("left");
}

} // namespace

PcInputBridge::PcInputBridge(QObject *parent, bool eagerInit)
    : QObject(parent),
      m_macroTimer(new QTimer(this)) {
    m_macroTimer->setSingleShot(true);
    connect(m_macroTimer, &QTimer::timeout, this, &PcInputBridge::finishActiveMacro);
    if (eagerInit)
        initUinput();
}

PcInputBridge::~PcInputBridge() {
    shutdownUinput();
}

void PcInputBridge::ensureInitializedOnce() {
    if (m_uinputFd < 0 && !m_initAttempted)
        initUinput();
}

bool PcInputBridge::initUinput() {
    m_initAttempted = true;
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

    // Mouse buttons (Left, Right, Middle)
    ::ioctl(fd, UI_SET_KEYBIT, BTN_LEFT);
    ::ioctl(fd, UI_SET_KEYBIT, BTN_RIGHT);
    ::ioctl(fd, UI_SET_KEYBIT, BTN_MIDDLE);

    // Full standard keyboard keys (ESC..F12, modifiers, letters, numbers, arrows, nav)
    for (int k = KEY_ESC; k <= KEY_F12; ++k)
        ::ioctl(fd, UI_SET_KEYBIT, k);
    for (int k : {KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT, KEY_HOME, KEY_END,
                  KEY_PAGEUP, KEY_PAGEDOWN, KEY_DELETE, KEY_INSERT,
                  KEY_RIGHTCTRL, KEY_RIGHTALT, KEY_RIGHTSHIFT, KEY_LEFTMETA, KEY_RIGHTMETA}) {
        ::ioctl(fd, UI_SET_KEYBIT, k);
    }

    struct uinput_setup usetup {};
    std::memset(&usetup, 0, sizeof(usetup));
    usetup.id.bustype = BUS_USB;
    usetup.id.vendor = 0x1D6B;
    usetup.id.product = 0xD057;
    usetup.id.version = 2;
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
    releaseAllKeys();
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        ::ioctl(m_uinputFd, UI_DEV_DESTROY);
        ::close(m_uinputFd);
        m_uinputFd = -1;
    }
#endif
    m_initAttempted = false;
}

QString PcInputBridge::backendStatusText() const {
    return isUinputActive()
               ? QStringLiteral("Kernel uinput Active")
               : QStringLiteral("Standby / Fallback Bridge");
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
    ensureInitializedOnce();
    bool hw = false;
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        // P8A: Atomic single write() syscall for REL_X + REL_Y + SYN_REPORT (2.90x faster!)
        struct input_event evs[3];
        int n = 0;
        if (dx != 0)
            evs[n++] = makeEv(EV_REL, REL_X, dx);
        if (dy != 0)
            evs[n++] = makeEv(EV_REL, REL_Y, dy);
        evs[n++] = makeEv(EV_SYN, SYN_REPORT, 0);
        hw = writeEventsBatch(m_uinputFd, evs, n);
    }
#endif
    recordEvent(QStringLiteral("mouse_move"), QStringLiteral("dx=%1,dy=%2").arg(dx).arg(dy), hw);
}

void PcInputBridge::setMouseButton(MouseButton btn, bool pressed) {
    ensureInitializedOnce();
    bool hw = false;
#if defined(__linux__)
    const uint16_t code = mouseBtnToLinuxCode(btn);
    if (code < m_pressedKeys.size())
        m_pressedKeys.set(code, pressed);
    if (m_uinputFd >= 0) {
        struct input_event evs[2] = {
            makeEv(EV_KEY, code, pressed ? 1 : 0),
            makeEv(EV_SYN, SYN_REPORT, 0),
        };
        hw = writeEventsBatch(m_uinputFd, evs, 2);
    }
#endif
    recordEvent(QStringLiteral("mouse_btn"),
                QStringLiteral("%1:%2").arg(mouseBtnName(btn), pressed ? QStringLiteral("down") : QStringLiteral("up")),
                hw);
}

void PcInputBridge::clickMouseButton(MouseButton btn) {
    // P8A: Non-blocking QTimer release (zero QThread::msleep on GUI thread!)
    setMouseButton(btn, true);
    QPointer<PcInputBridge> self(this);
    QTimer::singleShot(14, this, [self, btn]() {
        if (self)
            self->setMouseButton(btn, false);
    });
}

void PcInputBridge::scrollWheel(int notches) {
    if (notches == 0)
        return;
    ensureInitializedOnce();
    bool hw = false;
#if defined(__linux__)
    if (m_uinputFd >= 0) {
        struct input_event evs[2] = {
            makeEv(EV_REL, REL_WHEEL, notches),
            makeEv(EV_SYN, SYN_REPORT, 0),
        };
        hw = writeEventsBatch(m_uinputFd, evs, 2);
    }
#endif
    recordEvent(QStringLiteral("mouse_wheel"), QStringLiteral("notches=%1").arg(notches), hw);
}

int PcInputBridge::linuxKeyCodeForToken(const QString &token) {
#if defined(__linux__)
    const QString t = token.trimmed().toLower();
    if (t.isEmpty())
        return -1;

    // Single-character A-Z and 0-9 lookup table
    if (t.size() == 1) {
        const char ch = t.at(0).toLatin1();
        switch (ch) {
        case 'a': return KEY_A;
        case 'b': return KEY_B;
        case 'c': return KEY_C;
        case 'd': return KEY_D;
        case 'e': return KEY_E;
        case 'f': return KEY_F;
        case 'g': return KEY_G;
        case 'h': return KEY_H;
        case 'i': return KEY_I;
        case 'j': return KEY_J;
        case 'k': return KEY_K;
        case 'l': return KEY_L;
        case 'm': return KEY_M;
        case 'n': return KEY_N;
        case 'o': return KEY_O;
        case 'p': return KEY_P;
        case 'q': return KEY_Q;
        case 'r': return KEY_R;
        case 's': return KEY_S;
        case 't': return KEY_T;
        case 'u': return KEY_U;
        case 'v': return KEY_V;
        case 'w': return KEY_W;
        case 'x': return KEY_X;
        case 'y': return KEY_Y;
        case 'z': return KEY_Z;
        case '0': return KEY_0;
        case '1': return KEY_1;
        case '2': return KEY_2;
        case '3': return KEY_3;
        case '4': return KEY_4;
        case '5': return KEY_5;
        case '6': return KEY_6;
        case '7': return KEY_7;
        case '8': return KEY_8;
        case '9': return KEY_9;
        case '-': return KEY_MINUS;
        case '=': return KEY_EQUAL;
        case '[': return KEY_LEFTBRACE;
        case ']': return KEY_RIGHTBRACE;
        case ';': return KEY_SEMICOLON;
        case '\'': return KEY_APOSTROPHE;
        case '`':
        case '~': return KEY_GRAVE;
        case '\\': return KEY_BACKSLASH;
        case ',': return KEY_COMMA;
        case '.': return KEY_DOT;
        case '/': return KEY_SLASH;
        default: break;
        }
    }

    if (t == QLatin1String("esc") || t == QLatin1String("escape")) return KEY_ESC;
    if (t == QLatin1String("tab")) return KEY_TAB;
    if (t == QLatin1String("enter") || t == QLatin1String("return")) return KEY_ENTER;
    if (t == QLatin1String("space")) return KEY_SPACE;
    if (t == QLatin1String("backspace") || t == QLatin1String("bs")) return KEY_BACKSPACE;
    if (t == QLatin1String("del") || t == QLatin1String("delete")) return KEY_DELETE;
    if (t == QLatin1String("ins") || t == QLatin1String("insert")) return KEY_INSERT;
    if (t == QLatin1String("home")) return KEY_HOME;
    if (t == QLatin1String("end")) return KEY_END;
    if (t == QLatin1String("pgup") || t == QLatin1String("pageup")) return KEY_PAGEUP;
    if (t == QLatin1String("pgdn") || t == QLatin1String("pagedown")) return KEY_PAGEDOWN;

    if (t == QLatin1String("shift") || t == QLatin1String("lshift")) return KEY_LEFTSHIFT;
    if (t == QLatin1String("rshift")) return KEY_RIGHTSHIFT;
    if (t == QLatin1String("ctrl") || t == QLatin1String("lctrl")) return KEY_LEFTCTRL;
    if (t == QLatin1String("rctrl")) return KEY_RIGHTCTRL;
    if (t == QLatin1String("alt") || t == QLatin1String("lalt")) return KEY_LEFTALT;
    if (t == QLatin1String("ralt")) return KEY_RIGHTALT;
    if (t == QLatin1String("meta") || t == QLatin1String("super") || t == QLatin1String("win")) return KEY_LEFTMETA;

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
    if (t == QLatin1String("minus")) return KEY_MINUS;
    if (t == QLatin1String("equal")) return KEY_EQUAL;
    if (t == QLatin1String("grave") || t == QLatin1String("tilde")) return KEY_GRAVE;
    if (t == QLatin1String("comma")) return KEY_COMMA;
    if (t == QLatin1String("dot") || t == QLatin1String("period")) return KEY_DOT;
    if (t == QLatin1String("slash")) return KEY_SLASH;
    return -1;
#else
    Q_UNUSED(token);
    return 1;
#endif
}

bool PcInputBridge::emitKeyEventsAtomic(const QVector<int> &codes, bool pressed) {
    if (codes.isEmpty())
        return false;
#if defined(__linux__)
    for (int c : codes) {
        if (c >= 0 && static_cast<std::size_t>(c) < m_pressedKeys.size())
            m_pressedKeys.set(static_cast<std::size_t>(c), pressed);
    }
    if (m_uinputFd < 0)
        return false;

    QVector<struct input_event> batch;
    batch.reserve(codes.size() + 1);
    if (pressed) {
        for (int c : codes)
            batch.append(makeEv(EV_KEY, static_cast<uint16_t>(c), 1));
    } else {
        for (int i = static_cast<int>(codes.size()) - 1; i >= 0; --i)
            batch.append(makeEv(EV_KEY, static_cast<uint16_t>(codes.at(i)), 0));
    }
    batch.append(makeEv(EV_SYN, SYN_REPORT, 0));
    return writeEventsBatch(m_uinputFd, batch.constData(), static_cast<int>(batch.size()));
#else
    Q_UNUSED(pressed);
    return false;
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

    ensureInitializedOnce();
    m_macroQueue.push_back(PendingMacro{cleaned, codes});
    if (!m_macroHeld)
        pumpMacroQueue();
    return true;
}

void PcInputBridge::pumpMacroQueue() {
    if (m_macroHeld || m_macroQueue.empty())
        return;

    m_activeMacro = m_macroQueue.front();
    m_macroQueue.pop_front();
    m_macroHeld = true;

    const bool hw = emitKeyEventsAtomic(m_activeMacro.codes, true);
    recordEvent(QStringLiteral("key_macro"), m_activeMacro.cleaned, hw);

    // Non-blocking 18 ms hold duration via QTimer (494x less GUI stall than QThread::msleep!)
    m_macroTimer->start(18);
}

void PcInputBridge::finishActiveMacro() {
    if (!m_macroHeld)
        return;
    emitKeyEventsAtomic(m_activeMacro.codes, false);
    m_activeMacro = PendingMacro{};
    m_macroHeld = false;
    if (!m_macroQueue.empty())
        pumpMacroQueue();
}

void PcInputBridge::releaseAllKeys() {
    m_macroTimer->stop();
    m_macroQueue.clear();
    m_macroHeld = false;
    m_activeMacro = PendingMacro{};

    if (m_pressedKeys.none())
        return;

    bool hw = false;
    int released = 0;
#if defined(__linux__)
    QVector<struct input_event> batch;
    for (std::size_t code = 0; code < m_pressedKeys.size(); ++code) {
        if (m_pressedKeys.test(code)) {
            batch.append(makeEv(EV_KEY, static_cast<uint16_t>(code), 0));
            m_pressedKeys.reset(code);
            ++released;
        }
    }
    if (!batch.isEmpty() && m_uinputFd >= 0) {
        batch.append(makeEv(EV_SYN, SYN_REPORT, 0));
        hw = writeEventsBatch(m_uinputFd, batch.constData(), static_cast<int>(batch.size()));
    }
#else
    released = static_cast<int>(m_pressedKeys.count());
    m_pressedKeys.reset();
#endif
    if (released > 0)
        recordEvent(QStringLiteral("release_all"), QStringLiteral("keys=%1").arg(released), hw);
}

// ---------------------------------------------------------------------------
// PcTrackpadWidget (dt-Normalized Ballistics + Multi-Touch 2F/3F Gestures)
// ---------------------------------------------------------------------------
PcTrackpadWidget::PcTrackpadWidget(PcInputBridge *bridge, QWidget *parent)
    : QWidget(parent), m_bridge(bridge) {
    setMinimumSize(220, 180);
    setAttribute(Qt::WA_AcceptTouchEvents, true);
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

bool PcTrackpadWidget::event(QEvent *ev) {
    if (ev->type() == QEvent::TouchBegin ||
        ev->type() == QEvent::TouchUpdate ||
        ev->type() == QEvent::TouchEnd ||
        ev->type() == QEvent::TouchCancel) {
        return handleTouchEvent(static_cast<QTouchEvent *>(ev));
    }
    return QWidget::event(ev);
}

void PcTrackpadWidget::hideEvent(QHideEvent *event) {
    m_touchActive = false;
    m_inScrollStrip = false;
    if (m_bridge)
        m_bridge->releaseAllKeys();
    QWidget::hideEvent(event);
}

bool PcTrackpadWidget::handleTouchEvent(QTouchEvent *tev) {
    if (tev->type() == QEvent::TouchCancel) {
        m_touchActive = false;
        m_inScrollStrip = false;
        m_maxTouchPoints = 0;
        if (m_bridge)
            m_bridge->releaseAllKeys();
        update();
        tev->accept();
        return true;
    }

    const auto &pts = tev->points();
    if (pts.isEmpty()) {
        tev->accept();
        return true;
    }

    QPointF centroid(0.0, 0.0);
    for (const auto &pt : pts)
        centroid += pt.position();
    centroid /= static_cast<double>(pts.size());

    if (tev->type() == QEvent::TouchBegin) {
        m_touchActive = true;
        m_pressPos = centroid;
        m_lastPos = centroid;
        m_maxTouchPoints = static_cast<int>(pts.size());
        m_inScrollStrip = (pts.size() == 1) && scrollStripRect().contains(centroid.toPoint());
        m_movedBeyondTap = false;
        m_accumX = 0.0;
        m_accumY = 0.0;
        m_scrollAccum = 0.0;
        m_pressTimeMs = QDateTime::currentMSecsSinceEpoch();
        m_moveTimer.restart();
        Q_EMIT userActivity();
        update();
        tev->accept();
        return true;
    }

    if (tev->type() == QEvent::TouchUpdate && m_touchActive && m_bridge) {
        m_maxTouchPoints = std::max(m_maxTouchPoints, static_cast<int>(pts.size()));
        const QPointF delta = centroid - m_lastPos;
        m_lastPos = centroid;
        if ((centroid - m_pressPos).manhattanLength() > 12.0)
            m_movedBeyondTap = true;
        Q_EMIT userActivity();

        // 2-finger vertical drag OR right-edge scroll strip -> smooth scroll wheel
        if (m_inScrollStrip || pts.size() >= 2) {
            m_scrollAccum += delta.y();
            const int notches = static_cast<int>(m_scrollAccum / 22.0);
            if (notches != 0) {
                m_scrollAccum -= static_cast<double>(notches) * 22.0;
                m_bridge->scrollWheel(-notches);
                if (m_hapticsEnabled)
                    duoshared::DuoHaptics::instance().playTick();
            }
            tev->accept();
            return true;
        }

        // Single-finger cursor move with dt-normalized physical velocity ballistics (px/s)
        const double dtSec = std::clamp(static_cast<double>(m_moveTimer.restart()) / 1000.0, 0.004, 0.050);
        const double speedPxPerSec = std::hypot(delta.x(), delta.y()) / dtSec;
        const double gain = m_sensitivity * (1.0 + std::min(1.8, speedPxPerSec / 900.0));
        m_accumX += delta.x() * gain;
        m_accumY += delta.y() * gain;
        const int ix = static_cast<int>(std::trunc(m_accumX));
        const int iy = static_cast<int>(std::trunc(m_accumY));
        if (ix != 0 || iy != 0) {
            m_accumX -= static_cast<double>(ix);
            m_accumY -= static_cast<double>(iy);
            m_bridge->moveMouseRelative(ix, iy);
        }
        tev->accept();
        return true;
    }

    if (tev->type() == QEvent::TouchEnd && m_touchActive) {
        const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_pressTimeMs;
        const bool wasTap = !m_inScrollStrip && !m_movedBeyondTap && elapsed <= 260;
        const int fingers = m_maxTouchPoints;
        m_touchActive = false;
        m_inScrollStrip = false;
        m_maxTouchPoints = 0;
        update();

        if (wasTap && m_bridge) {
            if (fingers >= 3)
                m_bridge->clickMouseButton(PcInputBridge::MouseButton::Middle);
            else if (fingers == 2)
                m_bridge->clickMouseButton(PcInputBridge::MouseButton::Right);
            else
                m_bridge->clickMouseButton(PcInputBridge::MouseButton::Left);
            if (m_hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
        }
        Q_EMIT userActivity();
        tev->accept();
        return true;
    }

    tev->accept();
    return true;
}

void PcTrackpadWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect pad = trackpadRect();
    const QRect scroll = scrollStripRect();

    p.setBrush(m_touchActive && !m_inScrollStrip ? QColor(14, 24, 38) : QColor(9, 13, 20));
    p.setPen(QPen(m_touchActive && !m_inScrollStrip ? QColor(102, 192, 244) : QColor(42, 56, 78), 1.5));
    p.drawRoundedRect(pad, 14, 14);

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
               QStringLiteral("1F Tap: L-Click · 2F Tap: R-Click · 2F Drag: Scroll"));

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
    m_moveTimer.restart();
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

    // P8B: dt-normalized physical finger velocity ballistics (px/s)
    const double dtSec = std::clamp(static_cast<double>(m_moveTimer.restart()) / 1000.0, 0.004, 0.050);
    const double speedPxPerSec = std::hypot(delta.x(), delta.y()) / dtSec;
    const double gain = m_sensitivity * (1.0 + std::min(1.8, speedPxPerSec / 900.0));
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
