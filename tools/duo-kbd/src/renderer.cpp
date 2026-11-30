#include "renderer.h"

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace duokbd {

namespace {

constexpr double kPi = 3.14159265358979323846;

constexpr ColorRGBA hexColor(uint32_t rgb, double alpha = 1.0) {
    return ColorRGBA{
        static_cast<double>((rgb >> 16) & 0xFF) / 255.0,
        static_cast<double>((rgb >> 8) & 0xFF) / 255.0,
        static_cast<double>(rgb & 0xFF) / 255.0,
        alpha,
    };
}

// Dark Gboard exact palette
constexpr ColorRGBA kColBg            = hexColor(0x1b1c1f);
constexpr ColorRGBA kColShadow        = hexColor(0x0c0e11, 0.92);
constexpr ColorRGBA kColCharFill      = hexColor(0x333539);
constexpr ColorRGBA kColCharPress     = hexColor(0x4b4f57);
constexpr ColorRGBA kColCharText      = hexColor(0xf1f3f4);
constexpr ColorRGBA kColHintText      = hexColor(0x9aa0a6);

constexpr ColorRGBA kColUtilFill      = hexColor(0x24262a);
constexpr ColorRGBA kColUtilPress     = hexColor(0x3a3d42);
constexpr ColorRGBA kColUtilText      = hexColor(0xd2d7df);

constexpr ColorRGBA kColOneShotFill   = hexColor(0x284b7e);
constexpr ColorRGBA kColOneShotBorder = hexColor(0x66a3ff);

constexpr ColorRGBA kColLockedFill    = hexColor(0x1a73e8);
constexpr ColorRGBA kColLockedPress   = hexColor(0x2980f2);
constexpr ColorRGBA kColLockedBorder  = hexColor(0x93c5fd);
constexpr ColorRGBA kColWhiteText     = hexColor(0xffffff);

void setSource(cairo_t *cr, const ColorRGBA &c) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, c.a);
}

void addRoundedRect(cairo_t *cr, double x, double y, double w, double h, double radius) {
    const double r = std::min({radius, w * 0.5, h * 0.5});
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -kPi * 0.5, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0, kPi * 0.5);
    cairo_arc(cr, x + r, y + h - r, r, kPi * 0.5, kPi);
    cairo_arc(cr, x + r, y + r, r, kPi, kPi * 1.5);
    cairo_close_path(cr);
}

void drawTextFitted(cairo_t *cr, PangoLayout *layout, const char *text,
                    double box_x, double box_y, double box_w, double box_h,
                    double font_px, bool bold, bool demibold,
                    const ColorRGBA &col, bool top_right_hint) {
    if (!text || !*text)
        return;

    PangoFontDescription *desc = pango_font_description_new();
    pango_font_description_set_family(desc, "Noto Sans");
    if (bold)
        pango_font_description_set_weight(desc, PANGO_WEIGHT_BOLD);
    else if (demibold)
        pango_font_description_set_weight(desc, PANGO_WEIGHT_SEMIBOLD);
    else
        pango_font_description_set_weight(desc, PANGO_WEIGHT_MEDIUM);

    double cur_px = font_px;
    pango_layout_set_text(layout, text, -1);

    if (!top_right_hint) {
        const double max_w = std::max(8.0, box_w - 8.0);
        for (int attempt = 0; attempt < 5; ++attempt) {
            pango_font_description_set_absolute_size(desc, cur_px * PANGO_SCALE);
            pango_layout_set_font_description(layout, desc);
            int pw = 0, ph = 0;
            pango_layout_get_pixel_size(layout, &pw, &ph);
            if (static_cast<double>(pw) <= max_w || cur_px <= 9.0)
                break;
            cur_px = std::max(9.0, cur_px * (max_w / static_cast<double>(pw)) * 0.94);
        }
    } else {
        pango_font_description_set_absolute_size(desc, cur_px * PANGO_SCALE);
        pango_layout_set_font_description(layout, desc);
    }

    int pw = 0, ph = 0;
    pango_layout_get_pixel_size(layout, &pw, &ph);

    double tx = box_x + (box_w - static_cast<double>(pw)) * 0.5;
    double ty = box_y + (box_h - static_cast<double>(ph)) * 0.5;
    if (top_right_hint) {
        tx = box_x + box_w - static_cast<double>(pw) - 5.0;
        ty = box_y + 2.5;
    }

    setSource(cr, col);
    cairo_move_to(cr, tx, ty);
    pango_cairo_show_layout(cr, layout);
    pango_font_description_free(desc);
}

void drawPreviewBubble(cairo_t *cr, PangoLayout *layout,
                       const PreviewBubble &b, double bubble_x, double bubble_y,
                       double bubble_w, double bubble_h) {
    // Drop shadow
    addRoundedRect(cr, bubble_x, bubble_y + 2.0, bubble_w, bubble_h, 10.0);
    setSource(cr, hexColor(0x050608, 0.70));
    cairo_fill(cr);

    // Bubble stem tapering subtly toward keycap
    const ColorRGBA fill = b.is_long_press ? kColLockedFill : kColCharPress;
    const ColorRGBA border = b.is_long_press ? kColLockedBorder : hexColor(0x6e737d, 0.85);

    addRoundedRect(cr, bubble_x, bubble_y, bubble_w, bubble_h, 10.0);
    setSource(cr, fill);
    cairo_fill_preserve(cr);
    setSource(cr, border);
    cairo_set_line_width(cr, 1.3);
    cairo_stroke(cr);

    drawTextFitted(cr, layout, b.glyph.c_str(), bubble_x, bubble_y,
                   bubble_w, bubble_h, 28.0, true, false, kColWhiteText, false);
}

void drawMicVectorIcon(cairo_t *cr, double cx, double cy, double h,
                       const VoiceUiSnapshot *voice, const ColorRGBA &col) {
    cairo_save(cr);
    setSource(cr, col);
    const double s = std::clamp(h * 0.56, 12.0, 20.0);

    if (voice && voice->state == VoiceState::Recording) {
        const double sq = s * 0.54;
        addRoundedRect(cr, cx - sq * 0.5, cy - sq * 0.5, sq, sq, 2.2);
        cairo_fill(cr);
        cairo_restore(cr);
        return;
    }

    if (voice && voice->state == VoiceState::Loading) {
        const double r = s * 0.11;
        const double gap = s * 0.28;
        for (int i = -1; i <= 1; ++i) {
            const double dy = (i == 0) ? -1.2 : 0.6;
            cairo_arc(cr, cx + i * gap, cy + dy, r, 0, kPi * 2.0);
            cairo_fill(cr);
        }
        cairo_restore(cr);
        return;
    }

    // Crisp microphone capsule + U-cradle + base
    const double cap_w = s * 0.34;
    const double cap_h = s * 0.54;
    const double cap_y = cy - s * 0.42;
    addRoundedRect(cr, cx - cap_w * 0.5, cap_y, cap_w, cap_h, cap_w * 0.5);
    cairo_fill(cr);

    cairo_set_line_width(cr, 1.65);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    const double arc_r = s * 0.30;
    const double arc_cy = cy - s * 0.04;
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, arc_cy, arc_r, 0.15, kPi - 0.15);
    cairo_stroke(cr);

    cairo_move_to(cr, cx, arc_cy + arc_r);
    cairo_line_to(cr, cx, cy + s * 0.42);
    cairo_move_to(cr, cx - s * 0.22, cy + s * 0.42);
    cairo_line_to(cr, cx + s * 0.22, cy + s * 0.42);
    cairo_stroke(cr);
    cairo_restore(cr);
}

} // namespace

void KeyboardRenderer::renderMain(cairo_t *cr, float width, float height,
                                  const KeyboardEngine &engine,
                                  bool draw_inline_bubbles,
                                  const VoiceUiSnapshot *voice) const {
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_GOOD);

    // Keyboard background
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    setSource(cr, kColBg);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    PangoLayout *layout = pango_cairo_create_layout(cr);
    pango_layout_set_auto_dir(layout, FALSE);

    const LayoutMetrics &m = engine.layout();

    for (const auto &kr : m.keys) {
        const KeyDef &def = *kr.def;
        const bool pressed = engine.isKeyPressed(kr.index);
        const double radius = kr.compact ? 6.0 : 8.0;

        ColorRGBA fill = kColUtilFill;
        ColorRGBA text_col = kColUtilText;
        ColorRGBA border{0, 0, 0, 0};
        bool draw_border = false;

        switch (def.role) {
        case KeyRole::Char:
        case KeyRole::Space:
            fill = pressed ? kColCharPress : kColCharFill;
            text_col = kColCharText;
            if (def.role == KeyRole::Space && pressed && engine.isSpaceSliding()) {
                border = kColOneShotBorder;
                draw_border = true;
            }
            break;

        case KeyRole::Enter:
            fill = pressed ? kColLockedPress : kColLockedFill;
            border = kColLockedBorder;
            draw_border = true;
            text_col = kColWhiteText;
            break;

        case KeyRole::StickyMod: {
            const ModState ms = engine.modState(def.mod_bit);
            if (ms == ModState::Locked) {
                fill = kColLockedFill;
                border = kColLockedBorder;
                draw_border = true;
                text_col = kColWhiteText;
            } else if (ms == ModState::OneShot) {
                fill = kColOneShotFill;
                border = kColOneShotBorder;
                draw_border = true;
                text_col = kColCharText;
            } else {
                fill = pressed ? kColUtilPress : kColUtilFill;
                text_col = kColUtilText;
            }
            break;
        }

        case KeyRole::FnToggle:
            if (engine.layer() == LayerId::Function) {
                fill = kColLockedFill;
                border = kColLockedBorder;
                draw_border = true;
                text_col = kColWhiteText;
            } else {
                fill = pressed ? kColUtilPress : kColUtilFill;
                text_col = kColUtilText;
            }
            break;

        case KeyRole::VibToggle:
            if (engine.hapticsEnabled()) {
                fill = pressed ? kColLockedFill : kColOneShotFill;
                border = kColOneShotBorder;
                draw_border = true;
                text_col = kColCharText;
            } else {
                fill = pressed ? kColUtilPress : kColUtilFill;
                text_col = kColUtilText;
            }
            break;

        case KeyRole::VoiceMic:
            if (voice && voice->state == VoiceState::Recording) {
                fill = hexColor(0xd93025);
                border = hexColor(0xfca5a5);
                draw_border = true;
                text_col = kColWhiteText;
            } else if (voice && voice->state == VoiceState::Loading) {
                fill = hexColor(0xb45309);
                border = hexColor(0xfbbf24);
                draw_border = true;
                text_col = kColWhiteText;
            } else if (voice && voice->error_flash) {
                fill = hexColor(0x4a161c);
                border = hexColor(0xef4444);
                draw_border = true;
                text_col = hexColor(0xfca5a5);
            } else if (!voice || voice->ready) {
                fill = pressed ? kColLockedFill : kColOneShotFill;
                border = kColOneShotBorder;
                draw_border = true;
                text_col = kColWhiteText;
            } else {
                fill = pressed ? kColUtilPress : kColUtilFill;
                text_col = kColHintText;
            }
            break;

        case KeyRole::Utility:
        case KeyRole::LayerSwitch:
        case KeyRole::Combo:
            fill = pressed ? kColUtilPress : kColUtilFill;
            text_col = kColUtilText;
            break;
        }

        // 1.2px bottom elevation rim (#0c0e11)
        if (!pressed) {
            addRoundedRect(cr, kr.x, kr.y + 1.2, kr.w, kr.h, radius);
            setSource(cr, kColShadow);
            cairo_fill(cr);
        }

        // Keycap body
        const double y_off = pressed ? 0.6 : 0.0;
        addRoundedRect(cr, kr.x, kr.y + y_off, kr.w, kr.h, radius);
        setSource(cr, fill);
        cairo_fill(cr);

        if (draw_border) {
            addRoundedRect(cr, kr.x + 0.6, kr.y + y_off + 0.6, kr.w - 1.2, kr.h - 1.2,
                           std::max(1.0, radius - 0.5));
            setSource(cr, border);
            cairo_set_line_width(cr, 1.2);
            cairo_stroke(cr);
        }

        if (def.role == KeyRole::VoiceMic) {
            const bool is_rec = (voice && voice->state == VoiceState::Recording);
            const double icon_cy = kr.y + y_off + kr.h * (is_rec ? 0.44 : 0.5);
            drawMicVectorIcon(cr, kr.x + kr.w * 0.5, icon_cy, kr.h, voice, text_col);
            if (is_rec) {
                // Sleek 3px live audio level bar inside the bottom of the Mic keycap (0px layout jump)
                const double track_x = kr.x + 6.0;
                const double track_w = std::max(8.0, static_cast<double>(kr.w) - 12.0);
                const double track_h = 3.0;
                const double track_y = kr.y + y_off + kr.h - 6.0;
                addRoundedRect(cr, track_x, track_y, track_w, track_h, 1.5);
                setSource(cr, hexColor(0x450a0a, 0.75));
                cairo_fill(cr);
                const float vu = std::clamp(voice->vu_level, 0.0f, 1.0f);
                if (vu > 0.02f) {
                    const double fill_w = std::max(3.0, track_w * static_cast<double>(vu));
                    addRoundedRect(cr, track_x, track_y, fill_w, track_h, 1.5);
                    setSource(cr, vu > 0.65f ? hexColor(0x34d399) : hexColor(0x7dd3fc));
                    cairo_fill(cr);
                }
            }
            continue;
        }

        // Top-right long-press hint glyph (#9aa0a6, 10px demibold)
        if (def.allow_long_press && def.hint_label && def.hint_label[0] != '\0') {
            drawTextFitted(cr, layout, def.hint_label,
                           kr.x, kr.y + y_off, kr.w, kr.h,
                           10.0, false, true, kColHintText, true);
        }

        // Primary label
        const char *label = engine.displayLabelForKey(def);
        double font_px = 20.0;
        bool bold = false;
        if (kr.compact) {
            font_px = 13.0;
        } else if (def.role == KeyRole::Space) {
            font_px = 13.5;
            label = (pressed && engine.isSpaceSliding())
                        ? "\xE2\x86\x90   Space   \xE2\x86\x92"
                        : "Space";
            text_col = kColHintText;
        } else if (def.role == KeyRole::Utility || def.role == KeyRole::LayerSwitch ||
                   def.role == KeyRole::Combo || def.role == KeyRole::StickyMod) {
            // Keep multi-character navigation/layer words uniform while sizing single-icon glyphs larger.
            const size_t len = std::strlen(label);
            const bool is_word = (len >= 2 && static_cast<unsigned char>(label[0]) < 0x80);
            font_px = is_word ? 14.5 : 20.0;
            if (def.role == KeyRole::StickyMod && engine.modState(def.mod_bit) == ModState::Locked)
                bold = true;
        } else if (def.role == KeyRole::Enter) {
            font_px = 22.0;
            bold = true;
        } else {
            font_px = std::clamp(static_cast<double>(kr.h) * 0.34, 16.0, 24.0);
        }

        // Nudge character center down slightly when a top-right hint sits above it
        const double label_y = (def.allow_long_press && !kr.compact)
                                   ? (kr.y + y_off + 2.0)
                                   : (kr.y + y_off);
        const double label_h = (def.allow_long_press && !kr.compact)
                                   ? (kr.h - 2.0)
                                   : kr.h;

        drawTextFitted(cr, layout, label, kr.x, label_y, kr.w, label_h,
                       font_px, bold, false, text_col, false);
    }

    if (draw_inline_bubbles) {
        for (const auto &b : engine.activePreviews()) {
            const double bw = std::max(static_cast<double>(b.key_w) * 1.18, 48.0);
            const double bh = std::max(static_cast<double>(b.key_h) * 0.92, 54.0);
            const double bx = std::clamp(b.key_x + (b.key_w - bw) * 0.5, 4.0,
                                         static_cast<double>(width) - bw - 4.0);
            const double by = std::max(4.0, static_cast<double>(b.key_y) - bh - 6.0);
            drawPreviewBubble(cr, layout, b, bx, by, bw, bh);
        }
    }

    g_object_unref(layout);
    cairo_restore(cr);
}

void KeyboardRenderer::renderPopup(cairo_t *cr, float width, float popup_height,
                                   float headroom, const KeyboardEngine &engine) const {
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_GOOD);

    // Clear popup surface completely transparent
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.0);
    cairo_rectangle(cr, 0, 0, width, popup_height);
    cairo_fill(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    const auto previews = engine.activePreviews();
    if (!previews.empty()) {
        PangoLayout *layout = pango_cairo_create_layout(cr);
        pango_layout_set_auto_dir(layout, FALSE);
        for (const auto &b : previews) {
            const double bw = std::max(static_cast<double>(b.key_w) * 1.18, 50.0);
            const double bh = std::max(static_cast<double>(b.key_h) * 0.92, 56.0);
            const double bx = std::clamp(b.key_x + (b.key_w - bw) * 0.5, 4.0,
                                         static_cast<double>(width) - bw - 4.0);
            const double by = std::max(2.0,
                                       static_cast<double>(headroom + b.key_y) - bh - 6.0);
            drawPreviewBubble(cr, layout, b, bx, by, bw, bh);
        }
        g_object_unref(layout);
    }

    cairo_restore(cr);
}

bool KeyboardRenderer::dumpLayerPngs(const std::string &dir, float width, float height) {
    mkdir(dir.c_str(), 0755);

    struct DummySink final : public IKeySink {
        void emitKey(uint16_t, bool, uint8_t) override {}
        void emitCombo(const KeyCombo &) override {}
    } sink;
    struct DummyHaptics final : public IHaptics {
        void playLight() override {}
        void playMedium() override {}
        bool isEnabled() const override { return enabled; }
        void setEnabled(bool e) override { enabled = e; }
        bool enabled = true;
    } hap;

    KeyboardRenderer rend;

    auto writeSurf = [&](const char *fname, LayerId layer, bool simulate_press, bool long_press) {
        KeyboardEngine sample_eng(sink, hap);
        sample_eng.setSurfaceSize(width, height);
        sample_eng.setLayer(layer);
        if (simulate_press) {
            // Press Shift one-shot and hold 'f' so preview/long-press states render clearly
            const auto &keys = sample_eng.layout().keys;
            if (layer == LayerId::Letters && keys.size() > 35) {
                const auto &sh = keys[31];
                sample_eng.onTouchDown(10, sh.x + sh.w * 0.5f, sh.y + sh.h * 0.5f, 100);
                sample_eng.onTouchUp(10, 120);
                const auto &fk = keys[25];
                sample_eng.onTouchDown(11, fk.x + fk.w * 0.5f, fk.y + fk.h * 0.5f, 150);
                if (long_press)
                    sample_eng.onTick(150 + KeyboardEngine::kLongPressMs);
            }
        }

        const int iw = static_cast<int>(std::ceil(width));
        const int ih = static_cast<int>(std::ceil(height));
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, iw, ih);
        cairo_t *cr = cairo_create(s);
        rend.renderMain(cr, width, height, sample_eng, true);
        const std::string path = dir + "/" + fname;
        const cairo_status_t st = cairo_surface_write_to_png(s, path.c_str());
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        return st == CAIRO_STATUS_SUCCESS;
    };

    bool ok = true;
    ok &= writeSurf("layer0_abc.png", LayerId::Letters, false, false);
    ok &= writeSurf("layer0_abc_preview.png", LayerId::Letters, true, false);
    ok &= writeSurf("layer0_abc_longpress.png", LayerId::Letters, true, true);
    ok &= writeSurf("layer1_symbols.png", LayerId::Symbols, false, false);
    ok &= writeSurf("layer2_extended.png", LayerId::Extended, false, false);
    ok &= writeSurf("layer3_fn.png", LayerId::Function, false, false);

    auto writeVoiceSurf = [&](const char *fname, const VoiceUiSnapshot &snap) {
        KeyboardEngine sample_eng(sink, hap);
        sample_eng.setSurfaceSize(width, height);
        sample_eng.setLayer(LayerId::Letters);
        const int iw = static_cast<int>(std::ceil(width));
        const int ih = static_cast<int>(std::ceil(height));
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, iw, ih);
        cairo_t *cr = cairo_create(s);
        rend.renderMain(cr, width, height, sample_eng, true, &snap);
        const std::string path = dir + "/" + fname;
        const cairo_status_t st = cairo_surface_write_to_png(s, path.c_str());
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        return st == CAIRO_STATUS_SUCCESS;
    };

    VoiceUiSnapshot rec_snap;
    rec_snap.state = VoiceState::Recording;
    rec_snap.vu_level = 0.68f;
    rec_snap.ready = true;
    ok &= writeVoiceSurf("layer0_voice_recording.png", rec_snap);

    return ok;
}

} // namespace duokbd
