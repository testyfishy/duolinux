#pragma once

#include "engine.h"
#include "voice.h"

#include <cairo/cairo.h>
#include <string>

namespace duokbd {

struct ColorRGBA {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 1.0;
};

class KeyboardRenderer {
public:
    static constexpr float kBubbleHeadroomPx = 74.0f;

    KeyboardRenderer() = default;
    ~KeyboardRenderer() = default;

    // Renders background, elevation shadows, keycaps, modifier states,
    // top-right hint glyphs, optional voice transcript strip, and (optionally)
    // inline preview bubbles onto `cr` in logical `(0..w, 0..h)` coordinates.
    void renderMain(cairo_t *cr, float width, float height,
                    const KeyboardEngine &engine, bool draw_inline_bubbles,
                    const VoiceUiSnapshot *voice = nullptr) const;

    // Renders floating key preview bubbles into the popup overlay surface
    // positioned `headroom` px above the keyboard top edge `(y_popup = key_y + headroom)`.
    void renderPopup(cairo_t *cr, float width, float popup_height,
                     float headroom, const KeyboardEngine &engine) const;

    // Renders all 4 layers (and sample preview bubbles) to PNG files in `dir`.
    static bool dumpLayerPngs(const std::string &dir, float width, float height);
};

} // namespace duokbd
