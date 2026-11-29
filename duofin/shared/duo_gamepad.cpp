#include "duo_gamepad.h"

#include <QFile>
#include <fcntl.h>
#include <linux/joystick.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <sys/ioctl.h>

namespace duoshared {

namespace {

constexpr float kDeadzone = 0.18f;

float normalizeStick(int raw) {
    const float v = std::clamp(static_cast<float>(raw) / 32767.0f, -1.0f, 1.0f);
    if (std::abs(v) < kDeadzone)
        return 0.0f;
    return (v > 0.0f) ? ((v - kDeadzone) / (1.0f - kDeadzone))
                      : ((v + kDeadzone) / (1.0f - kDeadzone));
}

float normalizeTrigger(int raw) {
    return std::clamp((static_cast<float>(raw) + 32767.0f) / 65534.0f, 0.0f, 1.0f);
}

} // namespace

DuoGamepad::DuoGamepad(QObject *parent) : QObject(parent) {
    m_scanTimer = new QTimer(this);
    m_scanTimer->setInterval(2000);
    connect(m_scanTimer, &QTimer::timeout, this, &DuoGamepad::scanDevice);
    m_scanTimer->start();
    scanDevice();
}

DuoGamepad::~DuoGamepad() {
    closeDevice();
}

void DuoGamepad::closeDevice() {
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
        m_devicePath.clear();
        Q_EMIT connectionChanged(false);
    }
}

void DuoGamepad::scanDevice() {
    if (m_fd >= 0)
        return;

    // Prefer InputPlumber's Microsoft X-Box 360 virtual pad (typically js1), then js0..js3
    for (const char *cand : {"/dev/input/js1", "/dev/input/js0", "/dev/input/js2", "/dev/input/js3"}) {
        const int fd = ::open(cand, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        char nameBuf[128] = {};
        if (::ioctl(fd, JSIOCGNAME(sizeof(nameBuf)), nameBuf) >= 0) {
            const QString devName = QString::fromUtf8(nameBuf);
            // Skip if raw IMU or non-gamepad accidentally created a js node
            if (devName.contains(QLatin1String("Accelerometer"), Qt::CaseInsensitive)) {
                ::close(fd);
                continue;
            }
        }
        m_fd = fd;
        m_devicePath = QString::fromLatin1(cand);
        m_notifier = new QSocketNotifier(m_fd, QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &DuoGamepad::onReadyRead);
        Q_EMIT connectionChanged(true);
        return;
    }
}

void DuoGamepad::onReadyRead() {
    if (m_fd < 0)
        return;

    struct js_event ev{};
    bool axesDirty = false;
    while (true) {
        const ssize_t n = ::read(m_fd, &ev, sizeof(ev));
        if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK)
                break;
            closeDevice();
            return;
        }
        if (n != static_cast<ssize_t>(sizeof(ev)))
            break;

        const bool isInit = (ev.type & JS_EVENT_INIT) != 0;
        const __u8 type = static_cast<__u8>(ev.type & ~JS_EVENT_INIT);

        if (type == JS_EVENT_AXIS) {
            switch (ev.number) {
            case 0:
                m_lx = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case 1:
                m_ly = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case 2:
                m_l2 = normalizeTrigger(ev.value);
                axesDirty = true;
                if (!isInit) {
                    const bool pressed = m_l2 > 0.55f;
                    if (pressed && !m_l2Active)
                        Q_EMIT buttonPressed(Button::L2);
                    m_l2Active = pressed;
                }
                break;
            case 3:
                m_rx = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case 4:
                m_ry = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case 5:
                m_r2 = normalizeTrigger(ev.value);
                axesDirty = true;
                if (!isInit) {
                    const bool pressed = m_r2 > 0.55f;
                    if (pressed && !m_r2Active)
                        Q_EMIT buttonPressed(Button::R2);
                    m_r2Active = pressed;
                }
                break;
            case 6: {
                const int dir = (ev.value < -16000) ? -1 : (ev.value > 16000 ? 1 : 0);
                if (!isInit && dir != m_dpadX) {
                    if (dir < 0) Q_EMIT buttonPressed(Button::DpadLeft);
                    else if (dir > 0) Q_EMIT buttonPressed(Button::DpadRight);
                }
                m_dpadX = dir;
                break;
            }
            case 7: {
                const int dir = (ev.value < -16000) ? -1 : (ev.value > 16000 ? 1 : 0);
                if (!isInit && dir != m_dpadY) {
                    if (dir < 0) Q_EMIT buttonPressed(Button::DpadUp);
                    else if (dir > 0) Q_EMIT buttonPressed(Button::DpadDown);
                }
                m_dpadY = dir;
                break;
            }
            default:
                break;
            }
        } else if (type == JS_EVENT_BUTTON && !isInit && ev.value == 1) {
            switch (ev.number) {
            case 0: Q_EMIT buttonPressed(Button::South); break;
            case 1: Q_EMIT buttonPressed(Button::East); break;
            case 2: Q_EMIT buttonPressed(Button::West); break;
            case 3: Q_EMIT buttonPressed(Button::North); break;
            case 4: Q_EMIT buttonPressed(Button::L1); break;
            case 5: Q_EMIT buttonPressed(Button::R1); break;
            case 6: Q_EMIT buttonPressed(Button::Select); break;
            case 7: Q_EMIT buttonPressed(Button::Start); break;
            default: break;
            }
        }
    }

    if (axesDirty)
        Q_EMIT axesUpdated(m_lx, m_ly, m_rx, m_ry, m_l2, m_r2);
}

} // namespace duoshared
