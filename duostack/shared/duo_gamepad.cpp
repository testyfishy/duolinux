#include "duo_gamepad.h"

#include <QFile>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/joystick.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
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
        m_hasAxisMap = false;
        m_hasBtnMap = false;
        m_receivedNonInitEvent = false;
        m_lx = m_ly = m_rx = m_ry = m_l2 = m_r2 = 0.0f;
        m_l2Active = m_r2Active = false;
        m_dpadX = m_dpadY = 0;
        Q_EMIT axesUpdated(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
        Q_EMIT dpadChanged(0, 0);
        Q_EMIT connectionChanged(false);
    }
}

void DuoGamepad::scanDevice() {
    // If we attached early to js0 before InputPlumber finished creating virtual js1
    // and js0 has produced zero events, upgrade seamlessly to js1 once it appears.
    if (m_fd >= 0 && m_devicePath == QLatin1String("/dev/input/js0") && !m_receivedNonInitEvent) {
        const int probeFd = ::open("/dev/input/js1", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (probeFd >= 0) {
            char nameBuf[128] = {};
            const bool isAccel = (::ioctl(probeFd, JSIOCGNAME(sizeof(nameBuf)), nameBuf) >= 0 &&
                                  QString::fromUtf8(nameBuf).contains(QLatin1String("Accelerometer"), Qt::CaseInsensitive));
            ::close(probeFd);
            if (!isAccel)
                closeDevice();
        }
    }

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
        m_receivedNonInitEvent = false;
        m_axisMap.fill(0, ABS_CNT);
        m_btnMap.fill(0, KEY_MAX - BTN_MISC + 1);
        m_hasAxisMap = (::ioctl(m_fd, JSIOCGAXMAP, m_axisMap.data()) >= 0);
        m_hasBtnMap = (::ioctl(m_fd, JSIOCGBTNMAP, m_btnMap.data()) >= 0);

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
        if (!isInit)
            m_receivedNonInitEvent = true;
        const __u8 type = static_cast<__u8>(ev.type & ~JS_EVENT_INIT);

        if (type == JS_EVENT_AXIS) {
            int code = -1;
            if (m_hasAxisMap && ev.number < m_axisMap.size()) {
                code = m_axisMap[ev.number];
            } else {
                static constexpr int kFallbackAxes[] = {
                    ABS_X, ABS_Y, ABS_Z, ABS_RX, ABS_RY, ABS_RZ, ABS_HAT0X, ABS_HAT0Y
                };
                if (ev.number < 8)
                    code = kFallbackAxes[ev.number];
            }

            switch (code) {
            case ABS_X:
                m_lx = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case ABS_Y:
                m_ly = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case ABS_Z:
            case ABS_BRAKE:
                m_l2 = normalizeTrigger(ev.value);
                axesDirty = true;
                if (!isInit) {
                    const bool pressed = m_l2 > 0.55f;
                    if (pressed && !m_l2Active)
                        Q_EMIT buttonPressed(Button::L2);
                    m_l2Active = pressed;
                }
                break;
            case ABS_RX:
                m_rx = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case ABS_RY:
                m_ry = normalizeStick(ev.value);
                axesDirty = true;
                break;
            case ABS_RZ:
            case ABS_GAS:
                m_r2 = normalizeTrigger(ev.value);
                axesDirty = true;
                if (!isInit) {
                    const bool pressed = m_r2 > 0.55f;
                    if (pressed && !m_r2Active)
                        Q_EMIT buttonPressed(Button::R2);
                    m_r2Active = pressed;
                }
                break;
            case ABS_HAT0X: {
                const int dir = (ev.value < -16000) ? -1 : (ev.value > 16000 ? 1 : 0);
                if (dir != m_dpadX) {
                    const int prev = m_dpadX;
                    m_dpadX = dir;
                    if (!isInit) {
                        if (dir < 0) Q_EMIT buttonPressed(Button::DpadLeft);
                        else if (dir > 0) Q_EMIT buttonPressed(Button::DpadRight);
                        else if (prev < 0) Q_EMIT buttonReleased(Button::DpadLeft);
                        else if (prev > 0) Q_EMIT buttonReleased(Button::DpadRight);
                        Q_EMIT dpadChanged(m_dpadX, m_dpadY);
                    }
                }
                break;
            }
            case ABS_HAT0Y: {
                const int dir = (ev.value < -16000) ? -1 : (ev.value > 16000 ? 1 : 0);
                if (dir != m_dpadY) {
                    const int prev = m_dpadY;
                    m_dpadY = dir;
                    if (!isInit) {
                        if (dir < 0) Q_EMIT buttonPressed(Button::DpadUp);
                        else if (dir > 0) Q_EMIT buttonPressed(Button::DpadDown);
                        else if (prev < 0) Q_EMIT buttonReleased(Button::DpadUp);
                        else if (prev > 0) Q_EMIT buttonReleased(Button::DpadDown);
                        Q_EMIT dpadChanged(m_dpadX, m_dpadY);
                    }
                }
                break;
            }
            default:
                break;
            }
        } else if (type == JS_EVENT_BUTTON && !isInit) {
            int code = -1;
            if (m_hasBtnMap && ev.number < m_btnMap.size()) {
                code = m_btnMap[ev.number];
            } else {
                static constexpr int kFallbackBtns[] = {
                    BTN_SOUTH, BTN_EAST, BTN_WEST, BTN_NORTH,
                    BTN_TL, BTN_TR, BTN_SELECT, BTN_START
                };
                if (ev.number < 8)
                    code = kFallbackBtns[ev.number];
            }

            const bool pressed = (ev.value != 0);
            auto emitBtn = [this, pressed](Button b) {
                if (pressed)
                    Q_EMIT buttonPressed(b);
                else
                    Q_EMIT buttonReleased(b);
            };

            switch (code) {
            case BTN_SOUTH: emitBtn(Button::South); break;
            case BTN_EAST: emitBtn(Button::East); break;
            case BTN_WEST: emitBtn(Button::West); break;
            case BTN_NORTH: emitBtn(Button::North); break;
            case BTN_TL: emitBtn(Button::L1); break;
            case BTN_TR: emitBtn(Button::R1); break;
            case BTN_TL2: emitBtn(Button::L2); break;
            case BTN_TR2: emitBtn(Button::R2); break;
            case BTN_SELECT: emitBtn(Button::Select); break;
            case BTN_START: emitBtn(Button::Start); break;
            case BTN_DPAD_UP:
                emitBtn(Button::DpadUp);
                m_dpadY = pressed ? -1 : (m_dpadY < 0 ? 0 : m_dpadY);
                Q_EMIT dpadChanged(m_dpadX, m_dpadY);
                break;
            case BTN_DPAD_DOWN:
                emitBtn(Button::DpadDown);
                m_dpadY = pressed ? 1 : (m_dpadY > 0 ? 0 : m_dpadY);
                Q_EMIT dpadChanged(m_dpadX, m_dpadY);
                break;
            case BTN_DPAD_LEFT:
                emitBtn(Button::DpadLeft);
                m_dpadX = pressed ? -1 : (m_dpadX < 0 ? 0 : m_dpadX);
                Q_EMIT dpadChanged(m_dpadX, m_dpadY);
                break;
            case BTN_DPAD_RIGHT:
                emitBtn(Button::DpadRight);
                m_dpadX = pressed ? 1 : (m_dpadX > 0 ? 0 : m_dpadX);
                Q_EMIT dpadChanged(m_dpadX, m_dpadY);
                break;
            default: break;
            }
        }
    }

    if (axesDirty)
        Q_EMIT axesUpdated(m_lx, m_ly, m_rx, m_ry, m_l2, m_r2);
}

} // namespace duoshared
