#pragma once

#include "clipboard.h"
#include "engine.h"
#include "voice.h"

#include <cairo/cairo.h>
#include <cstddef>
#include <cstdint>
#include <string>

namespace duokbd {

struct ColorRGBA {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 1.0;
};

enum class ClipAction : uint8_t {
    None = 0,
    PasteItem,
    TypeItem,
    TogglePin,
    DeleteItem,
    ClearAll,
    PrevPage,
    NextPage,
    CloseDrawer,
};

struct ClipboardHitResult {
    ClipAction action = ClipAction::None;
    size_t item_index = 0;
};

class KeyboardRenderer {
public:
    static constexpr float kBubbleHeadroomPx = 74.0f;

    KeyboardRenderer() = default;
    ~KeyboardRenderer() = default;

    // Renders background, elevation shadows, Gboard top bar (Settings, Clipboard,
    // live clipboard pill, Ctrl, Fn, Mic), either the 4 key rows OR the in-keyboard
    // Clipboard History Drawer, and (optionally) inline preview bubbles.
    void renderMain(cairo_t *cr, float width, float height,
                    const KeyboardEngine &engine, bool draw_inline_bubbles,
                    const VoiceUiSnapshot *voice = nullptr,
                    const ClipboardSnapshot *clipboard = nullptr) const;

    // Renders floating key preview bubbles into the popup overlay surface
    // positioned `headroom` px above the keyboard top edge `(y_popup = key_y + headroom)`.
    void renderPopup(cairo_t *cr, float width, float popup_height,
                     float headroom, const KeyboardEngine &engine) const;

    // Exact shared geometry hit-test for the Clipboard History Drawer.
    static ClipboardHitResult hitTestClipboardDrawer(float width, float height,
                                                     float top_strip_bottom,
                                                     const ClipboardSnapshot &clip,
                                                     float x, float y);

    // Renders all 4 layers, voice recording state, and clipboard drawer to PNGs in `dir`.
    static bool dumpLayerPngs(const std::string &dir, float width, float height);
};

} // namespace duokbd
