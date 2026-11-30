#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace duokbd {

enum class LayerId : uint8_t {
    Letters = 0,
    Symbols = 1,
    Extended = 2,
    Function = 3,
    Count = 4,
};

enum ModMask : uint8_t {
    MOD_NONE  = 0,
    MOD_SHIFT = 1 << 0,
    MOD_CTRL  = 1 << 1,
    MOD_ALT   = 1 << 2,
    MOD_WIN   = 1 << 3,
};

enum class KeyRole : uint8_t {
    Char,          // Normal letter/digit/punctuation keycap (#333539)
    Space,         // Spacebar (#333539) with horizontal cursor slide
    Enter,         // Primary Enter accent (#1a73e8)
    Utility,       // Action/navigation utility keycap (#24262a)
    StickyMod,     // Sticky modifier key (Shift, Ctrl, Alt, Win)
    LayerSwitch,   // Switch to fixed target layer (ABC / ?123 / =\<)
    FnToggle,      // Toggle Function layer on/off
    VibToggle,     // Toggle LRA hardware haptic feedback
    Combo,         // Multi-key desktop shortcut (e.g. Ctrl+Alt+Del)
    VoiceMic,      // Offline streaming Zipformer voice dictation toggle
    Settings,      // Top-left gear: opens DuoLite Control Keyboard settings
    ClipboardToggle, // Opens/closes in-keyboard Gboard clipboard history drawer
    ClipboardPill, // Center Gboard clipboard suggestion pill (tap to paste)
};

struct KeyAction {
    uint16_t evdev_code = 0;
    bool need_shift = false;
    bool bypass_shift = false; // If true, sticky Shift will NOT be applied
};

struct KeyCombo {
    uint8_t mods = MOD_NONE;
    bool need_shift = false;
    uint16_t evdev_code = 0;
};

struct KeyDef {
    const char *label = "";
    const char *shift_label = ""; // Optional label shown when Shift active (e.g. uppercase)
    const char *hint_label = "";  // Secondary top-right long-press hint (#9aa0a6)
    float weight = 1.0f;
    float left_spacer = 0.0f;     // Horizontal spacer before this key (row units)
    float right_spacer = 0.0f;    // Horizontal spacer after this key (row units)
    KeyRole role = KeyRole::Char;
    ModMask mod_bit = MOD_NONE;   // For KeyRole::StickyMod
    LayerId target_layer = LayerId::Letters; // For KeyRole::LayerSwitch
    bool compact = false;         // Top utility strip keycap (6px radius)
    bool repeatable = false;      // Supports 350ms/68ms auto-repeat
    bool allow_long_press = false;
    bool allow_preview = false;   // Shows floating Gboard bubble above key
    KeyAction primary{};
    KeyAction long_press{};
    KeyCombo combo{};             // For KeyRole::Combo
};

struct KeyRect {
    const KeyDef *def = nullptr;
    int index = -1;
    int row_index = -1;
    bool compact = false;
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
};

struct LayoutMetrics {
    float surface_w = 0.0f;
    float surface_h = 0.0f;
    float banner_h = 0.0f;
    float banner_stop_x = 0.0f;
    float banner_stop_y = 0.0f;
    float banner_stop_w = 0.0f;
    float banner_stop_h = 0.0f;
    float banner_cancel_x = 0.0f;
    float banner_cancel_y = 0.0f;
    float banner_cancel_w = 0.0f;
    float banner_cancel_h = 0.0f;
    float top_strip_bottom = 0.0f;
    std::vector<KeyRect> keys;
};

// Returns all keys for the top desktop utility strip.
const std::vector<KeyDef> &topUtilityKeys();

// Returns rows (always 4 rows) of the requested layer.
const std::vector<std::vector<KeyDef>> &layerRows(LayerId layer);

// Computes pixel-crisp key rectangles for a logical surface size (W x H),
// reserving optional top_inset px above the top utility strip for voice UI.
LayoutMetrics computeLayout(LayerId layer, float width, float height, float top_inset = 0.0f);

// Nearest-gap-friendly hit test within logical bounds. Returns index into
// metrics.keys or -1 if outside keyboard area.
int hitTestKey(const LayoutMetrics &metrics, float x, float y);

} // namespace duokbd
