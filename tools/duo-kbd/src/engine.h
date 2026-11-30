#pragma once

#include "haptics.h"
#include "input_emitter.h"
#include "layout.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace duokbd {

enum class ModState : uint8_t {
    Off = 0,
    OneShot = 1,
    Locked = 2,
};

struct PreviewBubble {
    int key_index = -1;
    float key_x = 0.0f;
    float key_y = 0.0f;
    float key_w = 0.0f;
    float key_h = 0.0f;
    std::string glyph;
    bool is_long_press = false;
};

struct TouchSlot {
    int32_t id = 0;
    int key_index = -1;
    uint64_t press_ms = 0;
    uint64_t next_long_press_ms = 0;
    uint64_t next_repeat_ms = 0;
    bool committed = false;
    bool long_press_fired = false;
    bool space_sliding = false;
    float start_x = 0.0f;
    float last_slide_x = 0.0f;
    bool mod_used_while_held = false;
    ModMask held_mod = MOD_NONE;
};

class KeyboardEngine {
public:
    static constexpr uint64_t kLongPressMs      = 320;
    static constexpr uint64_t kRepeatDelayMs    = 350;
    static constexpr uint64_t kRepeatIntervalMs = 68;
    static constexpr float    kSpaceSlideStepPx = 18.0f;

    KeyboardEngine(IKeySink &sink, IHaptics &haptics);

    void setSurfaceSize(float w, float h);
    void setVoiceBannerHeight(float h);
    float voiceBannerHeight() const { return voice_banner_h_; }
    void setVoiceToggleCallback(std::function<void()> cb) { voice_toggle_cb_ = std::move(cb); }
    void setSettingsCallback(std::function<void()> cb) { settings_cb_ = std::move(cb); }
    void setClipboardToggleCallback(std::function<void()> cb) { clipboard_toggle_cb_ = std::move(cb); }
    void setClipboardPillCallback(std::function<void()> cb) { clipboard_pill_cb_ = std::move(cb); }
    void setClipboardOpen(bool open) { clipboard_open_ = open; }
    bool clipboardOpen() const { return clipboard_open_; }
    void setLayer(LayerId layer);
    LayerId layer() const { return layer_; }
    const LayoutMetrics &layout() const { return metrics_; }

    void setLongPressMs(uint64_t ms);
    uint64_t longPressMs() const { return long_press_ms_; }
    void setPreviewEnabled(bool enabled) { preview_enabled_ = enabled; }
    bool previewEnabled() const { return preview_enabled_; }
    void setSpaceSlideEnabled(bool enabled) { space_slide_enabled_ = enabled; }
    bool spaceSlideEnabled() const { return space_slide_enabled_; }

    // Touch / pointer event handlers. Return true if visual redraw is needed.
    bool onTouchDown(int32_t touch_id, float x, float y, uint64_t now_ms);
    bool onTouchMotion(int32_t touch_id, float x, float y, uint64_t now_ms);
    bool onTouchUp(int32_t touch_id, uint64_t now_ms);
    bool onTouchCancel(int32_t touch_id);

    // Advances timers (long-press alternate & auto-repeat). Returns true if redraw needed.
    bool onTick(uint64_t now_ms);

    // Returns earliest upcoming timer deadline in monotonic ms, or 0 if none pending.
    uint64_t nextDeadlineMs() const;

    // Clears active touches/timers on hide(). Preserves locked modifiers & haptics setting.
    bool resetForHide();

    ModState modState(ModMask bit) const;
    bool isShiftActive() const { return modState(MOD_SHIFT) != ModState::Off; }
    bool isKeyPressed(int key_index) const;
    bool hapticsEnabled() const { return haptics_.isEnabled(); }
    bool isSpaceSliding() const;

    std::vector<PreviewBubble> activePreviews() const;

    // Dynamic display label considering Shift / Caps Lock state.
    const char *displayLabelForKey(const KeyDef &k) const;

private:
    int modIndex(ModMask bit) const;
    void setModState(ModMask bit, ModState st);
    uint8_t activeExtraMods(bool include_shift) const;
    void clearOneShotMods(bool include_shift);
    void markHeldModifiersUsed();

    void commitPrimaryKey(const KeyDef &def);
    void commitLongPressKey(const KeyDef &def);
    void armSlotTimers(TouchSlot &slot, const KeyDef &def, float x, uint64_t now_ms);

    IKeySink &sink_;
    IHaptics &haptics_;
    float width_ = 800.0f;
    float height_ = 384.0f;
    float voice_banner_h_ = 0.0f;
    bool clipboard_open_ = false;
    std::function<void()> voice_toggle_cb_;
    std::function<void()> settings_cb_;
    std::function<void()> clipboard_toggle_cb_;
    std::function<void()> clipboard_pill_cb_;
    LayerId layer_ = LayerId::Letters;
    LayerId prev_non_fn_layer_ = LayerId::Letters;
    LayoutMetrics metrics_;
    uint64_t long_press_ms_ = kLongPressMs;
    bool preview_enabled_ = true;
    bool space_slide_enabled_ = true;

    // Shift, Ctrl, Alt, Win
    ModState mod_states_[4] = {ModState::Off, ModState::Off, ModState::Off, ModState::Off};
    std::unordered_map<int32_t, TouchSlot> touches_;
};

} // namespace duokbd
