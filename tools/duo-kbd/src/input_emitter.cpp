#include "input_emitter.h"

#include "virtual-keyboard-unstable-v1-client-protocol.h"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>

namespace duokbd {

namespace {

int createMemfdKeymap(const char *str, size_t *out_size) {
    const size_t len = std::strlen(str) + 1;
    int fd = memfd_create("duo-kbd-keymap", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    if (ftruncate(fd, static_cast<off_t>(len)) < 0) {
        close(fd);
        return -1;
    }
    size_t written = 0;
    while (written < len) {
        ssize_t n = write(fd, str + written, len - written);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        written += static_cast<size_t>(n);
    }
    lseek(fd, 0, SEEK_SET);
    *out_size = len;
    return fd;
}

uint32_t toWaylandModsMask(bool shift, uint8_t mods) {
    // Standard XKB US keymap virtual modifier bits:
    // bit 0 (1) = Shift, bit 2 (4) = Control, bit 3 (8) = Mod1 (Alt), bit 6 (64) = Mod4 (Super)
    uint32_t m = 0;
    if (shift || (mods & MOD_SHIFT)) m |= 1u;
    if (mods & MOD_CTRL)             m |= 4u;
    if (mods & MOD_ALT)              m |= 8u;
    if (mods & MOD_WIN)              m |= 64u;
    return m;
}

} // namespace

SystemKeyEmitter::~SystemKeyEmitter() {
    shutdown();
}

bool SystemKeyEmitter::initUinput() {
    if (uinput_fd_ >= 0)
        return true;

    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        fd = open("/dev/input/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        std::fprintf(stderr, "duo-kbd: cannot open /dev/uinput: %s\n", std::strerror(errno));
        return false;
    }

    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0 ||
        ioctl(fd, UI_SET_EVBIT, EV_SYN) < 0) {
        std::fprintf(stderr, "duo-kbd: uinput UI_SET_EVBIT failed: %s\n", std::strerror(errno));
        close(fd);
        return false;
    }

    for (int code = 1; code <= KEY_MAX; ++code)
        ioctl(fd, UI_SET_KEYBIT, code);

    struct uinput_setup setup{};
    std::snprintf(setup.name, UINPUT_MAX_NAME_SIZE, "duo-on-screen keyboard");
    setup.id.bustype = BUS_USB;
    setup.id.vendor = 0x1209;
    setup.id.product = 0x0001;
    setup.id.version = 1;

    if (ioctl(fd, UI_DEV_SETUP, &setup) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
        std::fprintf(stderr, "duo-kbd: UI_DEV_CREATE failed: %s\n", std::strerror(errno));
        close(fd);
        return false;
    }

    // Wait briefly so udev publishes the node before any immediate key events.
    usleep(120 * 1000);
    uinput_fd_ = fd;
    return true;
}

void SystemKeyEmitter::setVirtualKeyboardFallback(zwp_virtual_keyboard_v1 *vkbd) {
    vkbd_ = vkbd;
    wayland_keymap_sent_ = false;
    if (!vkbd_)
        return;

    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!ctx)
        return;
    struct xkb_rule_names names{};
    names.rules = "evdev";
    names.model = "pc105";
    names.layout = "us";
    struct xkb_keymap *km = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    if (km) {
        char *str = xkb_keymap_get_as_string(km, XKB_KEYMAP_FORMAT_TEXT_V1);
        if (str) {
            size_t size = 0;
            int fd = createMemfdKeymap(str, &size);
            if (fd >= 0) {
                zwp_virtual_keyboard_v1_keymap(vkbd_, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd,
                                               static_cast<uint32_t>(size));
                close(fd);
                wayland_keymap_sent_ = true;
            }
            free(str);
        }
        xkb_keymap_unref(km);
    }
    xkb_context_unref(ctx);
}

void SystemKeyEmitter::writeUinputEvent(uint16_t type, uint16_t code, int32_t value) {
    struct input_event ev{};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (write(uinput_fd_, &ev, sizeof(ev)) < 0 && errno != EAGAIN) {
        std::fprintf(stderr, "duo-kbd: uinput write failed: %s\n", std::strerror(errno));
    }
}

void SystemKeyEmitter::syncUinput() {
    writeUinputEvent(EV_SYN, SYN_REPORT, 0);
}

void SystemKeyEmitter::emitViaUinput(uint16_t evdev_code, bool need_shift, uint8_t extra_mods) {
    const bool shift = need_shift || ((extra_mods & MOD_SHIFT) != 0);
    const bool ctrl  = (extra_mods & MOD_CTRL) != 0;
    const bool alt   = (extra_mods & MOD_ALT) != 0;
    const bool win   = (extra_mods & MOD_WIN) != 0;

    if (ctrl)  writeUinputEvent(EV_KEY, KEY_LEFTCTRL, 1);
    if (alt)   writeUinputEvent(EV_KEY, KEY_LEFTALT, 1);
    if (win)   writeUinputEvent(EV_KEY, KEY_LEFTMETA, 1);
    if (shift) writeUinputEvent(EV_KEY, KEY_LEFTSHIFT, 1);
    if (ctrl || alt || win || shift)
        syncUinput();

    writeUinputEvent(EV_KEY, evdev_code, 1);
    syncUinput();

    writeUinputEvent(EV_KEY, evdev_code, 0);
    syncUinput();

    if (shift) writeUinputEvent(EV_KEY, KEY_LEFTSHIFT, 0);
    if (win)   writeUinputEvent(EV_KEY, KEY_LEFTMETA, 0);
    if (alt)   writeUinputEvent(EV_KEY, KEY_LEFTALT, 0);
    if (ctrl)  writeUinputEvent(EV_KEY, KEY_LEFTCTRL, 0);
    if (ctrl || alt || win || shift)
        syncUinput();
}

void SystemKeyEmitter::emitViaWayland(uint16_t evdev_code, bool need_shift, uint8_t extra_mods) {
    if (!vkbd_ || !wayland_keymap_sent_)
        return;
    const uint32_t mods = toWaylandModsMask(need_shift, extra_mods);
    if (mods)
        zwp_virtual_keyboard_v1_modifiers(vkbd_, mods, 0, 0, 0);
    zwp_virtual_keyboard_v1_key(vkbd_, 0, evdev_code, WL_KEYBOARD_KEY_STATE_PRESSED);
    zwp_virtual_keyboard_v1_key(vkbd_, 10, evdev_code, WL_KEYBOARD_KEY_STATE_RELEASED);
    if (mods)
        zwp_virtual_keyboard_v1_modifiers(vkbd_, 0, 0, 0, 0);
}

void SystemKeyEmitter::emitKey(uint16_t evdev_code, bool need_shift, uint8_t extra_mods) {
    if (evdev_code == 0)
        return;
    if (uinput_fd_ >= 0) {
        emitViaUinput(evdev_code, need_shift, extra_mods);
    } else if (vkbd_) {
        emitViaWayland(evdev_code, need_shift, extra_mods);
    }
}

void SystemKeyEmitter::emitCombo(const KeyCombo &combo) {
    emitKey(combo.evdev_code, combo.need_shift, combo.mods);
}

void SystemKeyEmitter::shutdown() {
    if (uinput_fd_ >= 0) {
        ioctl(uinput_fd_, UI_DEV_DESTROY);
        close(uinput_fd_);
        uinput_fd_ = -1;
    }
}

} // namespace duokbd
