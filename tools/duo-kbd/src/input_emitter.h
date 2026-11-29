#pragma once

#include "layout.h"

#include <cstdint>
#include <string>

struct zwp_virtual_keyboard_v1;

namespace duokbd {

// Sink interface so KeyboardEngine can be unit-tested headlessly without /dev/uinput.
class IKeySink {
public:
    virtual ~IKeySink() = default;

    // Emit a single key press+release with optional Shift and modifier mask
    // (MOD_CTRL | MOD_ALT | MOD_WIN).
    virtual void emitKey(uint16_t evdev_code, bool need_shift, uint8_t extra_mods) = 0;

    // Emit a full chord combo (mods + optional shift + key).
    virtual void emitCombo(const KeyCombo &combo) = 0;

    // Emit UTF-8 text into the currently focused client without stealing focus.
    virtual void emitText(const std::string &utf8_text) { (void)utf8_text; }
};

// Emits key events atomically via Linux /dev/uinput ("duo-on-screen keyboard"),
// with automatic fallback to Wayland zwp_virtual_keyboard_v1 if available and
// /dev/uinput could not be opened.
class SystemKeyEmitter final : public IKeySink {
public:
    SystemKeyEmitter() = default;
    ~SystemKeyEmitter() override;

    SystemKeyEmitter(const SystemKeyEmitter &) = delete;
    SystemKeyEmitter &operator=(const SystemKeyEmitter &) = delete;

    // Opens /dev/uinput if permitted; returns true if uinput is ready.
    bool initUinput();

    // Attaches optional zwp_virtual_keyboard_v1 fallback and uploads a US keymap.
    void setVirtualKeyboardFallback(zwp_virtual_keyboard_v1 *vkbd);

    bool hasBackend() const { return uinput_fd_ >= 0 || vkbd_ != nullptr; }
    bool usingUinput() const { return uinput_fd_ >= 0; }

    void emitKey(uint16_t evdev_code, bool need_shift, uint8_t extra_mods) override;
    void emitCombo(const KeyCombo &combo) override;
    void emitText(const std::string &utf8_text) override;

    void shutdown();

private:
    void writeUinputEvent(uint16_t type, uint16_t code, int32_t value);
    void syncUinput();
    void emitViaUinput(uint16_t evdev_code, bool need_shift, uint8_t extra_mods);
    void emitViaWayland(uint16_t evdev_code, bool need_shift, uint8_t extra_mods);

    int uinput_fd_ = -1;
    zwp_virtual_keyboard_v1 *vkbd_ = nullptr;
    bool wayland_keymap_sent_ = false;
};

} // namespace duokbd
