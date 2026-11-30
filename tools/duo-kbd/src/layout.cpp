#include "layout.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>

namespace duokbd {

namespace {

KeyDef makeUtility(const char *label, uint16_t code, float weight = 1.0f,
                   bool compact = false, bool repeatable = false,
                   bool bypass_shift = false) {
    KeyDef k;
    k.label = label;
    k.weight = weight;
    k.role = KeyRole::Utility;
    k.compact = compact;
    k.repeatable = repeatable;
    k.primary = KeyAction{code, false, bypass_shift};
    return k;
}

KeyDef makeMod(const char *label, ModMask mod_bit, float weight = 1.0f,
               bool compact = false) {
    KeyDef k;
    k.label = label;
    k.weight = weight;
    k.role = KeyRole::StickyMod;
    k.mod_bit = mod_bit;
    k.compact = compact;
    return k;
}

KeyDef makeChar(const char *label, const char *shift_label, const char *hint,
                uint16_t code, bool need_shift,
                uint16_t lp_code, bool lp_shift,
                float weight = 1.0f, bool bypass_shift = false) {
    KeyDef k;
    k.label = label;
    k.shift_label = shift_label;
    k.hint_label = hint ? hint : "";
    k.weight = weight;
    k.role = KeyRole::Char;
    k.allow_preview = true;
    k.primary = KeyAction{code, need_shift, bypass_shift};
    if (lp_code != 0) {
        k.allow_long_press = true;
        k.long_press = KeyAction{lp_code, lp_shift, true};
    }
    return k;
}

KeyDef makeSym(const char *label, uint16_t code, bool need_shift,
               const char *hint = "", uint16_t lp_code = 0, bool lp_shift = false,
               float weight = 1.0f) {
    KeyDef k;
    k.label = label;
    k.shift_label = label;
    k.hint_label = hint ? hint : "";
    k.weight = weight;
    k.role = KeyRole::Char;
    k.allow_preview = true;
    k.primary = KeyAction{code, need_shift, true};
    if (lp_code != 0) {
        k.allow_long_press = true;
        k.long_press = KeyAction{lp_code, lp_shift, true};
    }
    return k;
}

KeyDef makeLayerSwitch(const char *label, LayerId target, float weight = 1.5f) {
    KeyDef k;
    k.label = label;
    k.weight = weight;
    k.role = KeyRole::LayerSwitch;
    k.target_layer = target;
    return k;
}

KeyDef makeSpace(float weight) {
    KeyDef k;
    k.label = "Space";
    k.weight = weight;
    k.role = KeyRole::Space;
    k.primary = KeyAction{KEY_SPACE, false, false};
    return k;
}

KeyDef makeEnter(float weight = 2.0f) {
    KeyDef k;
    k.label = "\xE2\x86\xB5"; // ↵
    k.weight = weight;
    k.role = KeyRole::Enter;
    k.primary = KeyAction{KEY_ENTER, false, false};
    return k;
}

KeyDef makeCombo(const char *label, uint8_t mods, bool need_shift,
                 uint16_t code, float weight) {
    KeyDef k;
    k.label = label;
    k.weight = weight;
    k.role = KeyRole::Combo;
    k.combo = KeyCombo{mods, need_shift, code};
    return k;
}

KeyDef makeFnToggle() {
    KeyDef k;
    k.label = "Fn";
    k.weight = 1.0f;
    k.role = KeyRole::FnToggle;
    k.compact = true;
    return k;
}

KeyDef makeVibToggle() {
    KeyDef k;
    k.label = "Vib";
    k.weight = 1.0f;
    k.role = KeyRole::VibToggle;
    k.compact = true;
    return k;
}

KeyDef makeVoiceMic() {
    KeyDef k;
    k.label = "Mic";
    k.weight = 1.15f;
    k.role = KeyRole::VoiceMic;
    k.compact = true;
    return k;
}

KeyDef makeSettingsKey() {
    KeyDef k;
    k.label = "Cfg";
    k.weight = 0.95f;
    k.role = KeyRole::Settings;
    k.compact = true;
    return k;
}

KeyDef makeClipboardToggle() {
    KeyDef k;
    k.label = "Clip";
    k.weight = 1.0f;
    k.role = KeyRole::ClipboardToggle;
    k.compact = true;
    return k;
}

KeyDef makeClipboardPill() {
    KeyDef k;
    k.label = "Clipboard";
    k.weight = 6.85f;
    k.role = KeyRole::ClipboardPill;
    k.compact = true;
    return k;
}

} // namespace

const std::vector<KeyDef> &topUtilityKeys() {
    // Gboard-style top bar: Settings (top-left) · Clipboard drawer · Live Clipboard Paste Pill · Ctrl · Fn · Mic
    static const std::vector<KeyDef> strip = {
        makeSettingsKey(),
        makeClipboardToggle(),
        makeClipboardPill(),
        makeMod("Ctrl", MOD_CTRL, 1.05f, true),
        makeFnToggle(),
        makeVoiceMic(),
    };
    return strip;
}

const std::vector<std::vector<KeyDef>> &layerRows(LayerId layer) {
    static const std::vector<std::vector<KeyDef>> letters = {
        {
            makeChar("q", "Q", "1", KEY_Q, false, KEY_1, false),
            makeChar("w", "W", "2", KEY_W, false, KEY_2, false),
            makeChar("e", "E", "3", KEY_E, false, KEY_3, false),
            makeChar("r", "R", "4", KEY_R, false, KEY_4, false),
            makeChar("t", "T", "5", KEY_T, false, KEY_5, false),
            makeChar("y", "Y", "6", KEY_Y, false, KEY_6, false),
            makeChar("u", "U", "7", KEY_U, false, KEY_7, false),
            makeChar("i", "I", "8", KEY_I, false, KEY_8, false),
            makeChar("o", "O", "9", KEY_O, false, KEY_9, false),
            makeChar("p", "P", "0", KEY_P, false, KEY_0, false),
        },
        {
            []() {
                auto k = makeChar("a", "A", "@", KEY_A, false, KEY_2, true);
                k.left_spacer = 0.5f;
                return k;
            }(),
            makeChar("s", "S", "#", KEY_S, false, KEY_3, true),
            makeChar("d", "D", "$", KEY_D, false, KEY_4, true),
            makeChar("f", "F", "&", KEY_F, false, KEY_7, true),
            makeChar("g", "G", "_", KEY_G, false, KEY_MINUS, true),
            makeChar("h", "H", "-", KEY_H, false, KEY_MINUS, false),
            makeChar("j", "J", "+", KEY_J, false, KEY_EQUAL, true),
            makeChar("k", "K", "(", KEY_K, false, KEY_9, true),
            []() {
                auto k = makeChar("l", "L", ")", KEY_L, false, KEY_0, true);
                k.right_spacer = 0.5f;
                return k;
            }(),
        },
        {
            makeMod("\xE2\x87\xA7", MOD_SHIFT, 1.5f, false), // ⇧
            makeChar("z", "Z", "*",  KEY_Z, false, KEY_8, true),
            makeChar("x", "X", "\"", KEY_X, false, KEY_APOSTROPHE, true),
            makeChar("c", "C", "'",  KEY_C, false, KEY_APOSTROPHE, false),
            makeChar("v", "V", ":",  KEY_V, false, KEY_SEMICOLON, true),
            makeChar("b", "B", ";",  KEY_B, false, KEY_SEMICOLON, false),
            makeChar("n", "N", "!",  KEY_N, false, KEY_1, true),
            makeChar("m", "M", "?",  KEY_M, false, KEY_SLASH, true),
            makeUtility("\xE2\x8C\xAB", KEY_BACKSPACE, 1.5f, false, true, false), // ⌫
        },
        {
            makeLayerSwitch("?123", LayerId::Symbols, 1.5f),
            makeSym(",", KEY_COMMA, false, "-", KEY_MINUS, false, 1.0f),
            makeSpace(4.5f),
            makeSym(".", KEY_DOT, false, "/", KEY_SLASH, false, 1.0f),
            makeEnter(2.0f),
        },
    };

    static const std::vector<std::vector<KeyDef>> symbols = {
        {
            makeSym("1", KEY_1, false, "!", KEY_1, true),
            makeSym("2", KEY_2, false, "@", KEY_2, true),
            makeSym("3", KEY_3, false, "#", KEY_3, true),
            makeSym("4", KEY_4, false, "$", KEY_4, true),
            makeSym("5", KEY_5, false, "%", KEY_5, true),
            makeSym("6", KEY_6, false, "^", KEY_6, true),
            makeSym("7", KEY_7, false, "&", KEY_7, true),
            makeSym("8", KEY_8, false, "*", KEY_8, true),
            makeSym("9", KEY_9, false, "(", KEY_9, true),
            makeSym("0", KEY_0, false, ")", KEY_0, true),
        },
        {
            makeSym("@", KEY_2, true,      "~", KEY_GRAVE, true),
            makeSym("#", KEY_3, true,      "=", KEY_EQUAL, false),
            makeSym("$", KEY_4, true,      "[", KEY_LEFTBRACE, false),
            makeSym("_", KEY_MINUS, true,  "]", KEY_RIGHTBRACE, false),
            makeSym("&", KEY_7, true,      "\\", KEY_BACKSLASH, false),
            makeSym("-", KEY_MINUS, false),
            makeSym("+", KEY_EQUAL, true),
            makeSym("(", KEY_9, true),
            makeSym(")", KEY_0, true),
            makeSym("/", KEY_SLASH, false),
        },
        {
            makeLayerSwitch("=\\<", LayerId::Extended, 1.5f),
            makeSym("*",  KEY_8, true),
            makeSym("\"", KEY_APOSTROPHE, true),
            makeSym("'",  KEY_APOSTROPHE, false),
            makeSym(":",  KEY_SEMICOLON, true),
            makeSym(";",  KEY_SEMICOLON, false),
            makeSym("!",  KEY_1, true),
            makeSym("?",  KEY_SLASH, true),
            makeUtility("\xE2\x8C\xAB", KEY_BACKSPACE, 1.5f, false, true, false), // ⌫
        },
        {
            makeLayerSwitch("ABC", LayerId::Letters, 1.5f),
            makeSym(",", KEY_COMMA, false, "-", KEY_MINUS, false, 1.0f),
            makeSpace(4.5f),
            makeSym(".", KEY_DOT, false, "/", KEY_SLASH, false, 1.0f),
            makeEnter(2.0f),
        },
    };

    static const std::vector<std::vector<KeyDef>> extended = {
        {
            makeSym("~",  KEY_GRAVE, true),
            makeSym("`",  KEY_GRAVE, false),
            makeSym("|",  KEY_BACKSLASH, true),
            makeSym("^",  KEY_6, true),
            makeSym("%",  KEY_5, true),
            makeSym("{",  KEY_LEFTBRACE, true),
            makeSym("}",  KEY_RIGHTBRACE, true),
            makeSym("[",  KEY_LEFTBRACE, false),
            makeSym("]",  KEY_RIGHTBRACE, false),
            makeSym("\\", KEY_BACKSLASH, false),
        },
        {
            makeSym("<", KEY_COMMA, true),
            makeSym(">", KEY_DOT, true),
            makeSym("=", KEY_EQUAL, false),
            makeSym("+", KEY_EQUAL, true),
            makeSym("-", KEY_MINUS, false),
            makeSym("*", KEY_8, true),
            makeSym("/", KEY_SLASH, false),
            makeSym("_", KEY_MINUS, true),
            makeSym("&", KEY_7, true),
            makeSym("#", KEY_3, true),
        },
        {
            makeLayerSwitch("?123", LayerId::Symbols, 1.5f),
            makeUtility("Home", KEY_HOME,     1.4f, false, false, false),
            makeUtility("End",  KEY_END,      1.4f, false, false, false),
            makeUtility("PgUp", KEY_PAGEUP,   1.4f, false, false, false),
            makeUtility("PgDn", KEY_PAGEDOWN, 1.4f, false, false, false),
            makeUtility("Ins",  KEY_INSERT,   1.4f, false, false, false),
            makeUtility("\xE2\x8C\xAB", KEY_BACKSPACE, 1.5f, false, true, false),
        },
        {
            makeLayerSwitch("ABC", LayerId::Letters, 1.5f),
            makeSym(",", KEY_COMMA, false, "-", KEY_MINUS, false, 1.0f),
            makeSpace(4.5f),
            makeSym(".", KEY_DOT, false, "/", KEY_SLASH, false, 1.0f),
            makeEnter(2.0f),
        },
    };

    static const std::vector<std::vector<KeyDef>> functionLayer = {
        {
            makeUtility("Esc",  KEY_ESC,     1.0f, false, false, false),
            makeUtility("Tab",  KEY_TAB,     1.0f, false, false, false),
            makeMod("Alt",      MOD_ALT,     1.0f, false),
            makeMod("Win",      MOD_WIN,     1.0f, false),
            makeUtility("Del",  KEY_DELETE,  1.0f, false, true,  false),
            makeUtility("Home", KEY_HOME,    1.0f, false, false, false),
            makeUtility("End",  KEY_END,     1.0f, false, false, false),
            makeUtility("PgUp", KEY_PAGEUP,  1.0f, false, false, false),
            makeUtility("PgDn", KEY_PAGEDOWN,1.0f, false, false, false),
            []() { auto k = makeVibToggle(); k.compact = false; return k; }(),
        },
        {
            makeUtility("F1",  KEY_F1),
            makeUtility("F2",  KEY_F2),
            makeUtility("F3",  KEY_F3),
            makeUtility("F4",  KEY_F4),
            makeUtility("F5",  KEY_F5),
            makeUtility("F6",  KEY_F6),
            makeUtility("F7",  KEY_F7),
            makeUtility("F8",  KEY_F8),
            makeUtility("F9",  KEY_F9),
            makeUtility("F10", KEY_F10),
        },
        {
            makeCombo("Ctrl+Alt+Del",  MOD_CTRL | MOD_ALT, false, KEY_DELETE, 1.55f),
            makeCombo("Alt+Tab",       MOD_ALT,            false, KEY_TAB,    1.25f),
            makeCombo("Win+D",         MOD_WIN,            false, KEY_D,      1.05f),
            makeCombo("Copy",          MOD_CTRL,           false, KEY_C,      1.05f),
            makeCombo("Paste",         MOD_CTRL,           false, KEY_V,      1.05f),
            makeCombo("Undo",          MOD_CTRL,           false, KEY_Z,      1.05f),
            makeUtility("F11",         KEY_F11,            0.85f),
            makeUtility("F12",         KEY_F12,            0.85f),
            makeUtility("\xE2\x8C\xAB", KEY_BACKSPACE,     1.3f, false, true, false),
        },
        {
            makeLayerSwitch("ABC", LayerId::Letters, 1.4f),
            makeLayerSwitch("?123", LayerId::Symbols, 1.3f),
            makeSpace(2.6f),
            makeUtility("\xE2\x86\x90", KEY_LEFT,  0.9f, false, true, false), // ←
            makeUtility("\xE2\x86\x93", KEY_DOWN,  0.9f, false, true, false), // ↓
            makeUtility("\xE2\x86\x91", KEY_UP,    0.9f, false, true, false), // ↑
            makeUtility("\xE2\x86\x92", KEY_RIGHT, 0.9f, false, true, false), // →
            makeEnter(1.1f),
        },
    };

    switch (layer) {
    case LayerId::Letters:  return letters;
    case LayerId::Symbols:  return symbols;
    case LayerId::Extended: return extended;
    case LayerId::Function: return functionLayer;
    case LayerId::Count:    return letters;
    }
    return letters;
}

LayoutMetrics computeLayout(LayerId layer, float width, float height, float top_inset) {
    LayoutMetrics m;
    m.surface_w = width;
    m.surface_h = height;
    if (width <= 0.0f || height <= 0.0f)
        return m;

    const float pad_x = std::clamp(width * 0.008f, 4.0f, 10.0f);
    const float pad_top = std::clamp(height * 0.018f, 4.0f, 8.0f);
    const float pad_bot = std::clamp(height * 0.022f, 5.0f, 10.0f);
    const float gap_x = std::clamp(width * 0.006f, 3.0f, 6.0f);
    const float gap_y = std::clamp(height * 0.018f, 4.0f, 7.0f);

    const float inner_w = width - 2.0f * pad_x;
    const float clamped_inset = (top_inset > 10.0f) ? std::min(top_inset, height * 0.35f) : 0.0f;
    m.banner_h = clamped_inset;
    if (clamped_inset > 0.0f) {
        const float card_x = pad_x;
        const float card_y = pad_top;
        const float card_w = inner_w;
        m.banner_cancel_w = 26.0f;
        m.banner_cancel_h = 20.0f;
        m.banner_cancel_x = card_x + card_w - 6.0f - m.banner_cancel_w;
        m.banner_cancel_y = card_y + 4.0f;
        m.banner_stop_w = 56.0f;
        m.banner_stop_h = 20.0f;
        m.banner_stop_x = m.banner_cancel_x - 5.0f - m.banner_stop_w;
        m.banner_stop_y = card_y + 4.0f;
    }

    const float y_start = (clamped_inset > 0.0f) ? (clamped_inset + 2.0f) : pad_top;
    const float total_h = std::max(80.0f, height - y_start - pad_bot);

    // 1 compact top strip (weight 0.62) + 4 main rows (weight 1.0 each)
    const float strip_weight = 0.62f;
    const float num_main_rows = 4.0f;
    const float total_row_gaps = gap_y * 4.0f;
    const float unit_h = std::max(10.0f, (total_h - total_row_gaps) / (strip_weight + num_main_rows));
    const float strip_h = unit_h * strip_weight;
    const float row_h = unit_h;

    auto layoutRow = [&](const std::vector<KeyDef> &row, int row_idx, float y, float h, bool compact) {
        float total_units = 0.0f;
        for (const auto &k : row)
            total_units += k.left_spacer + k.weight + k.right_spacer;
        if (total_units <= 0.0f || row.empty())
            return;

        // Gap applies between every visual unit boundary where keys exist; inset spacers
        // borrow exact unit+gap equivalence cleanly from inner_w.
        const float unit_w = (inner_w - gap_x * (static_cast<float>(row.size()) - 1.0f)) / total_units;
        float cx = pad_x;
        for (size_t i = 0; i < row.size(); ++i) {
            const auto &k = row[i];
            if (k.left_spacer > 0.0f)
                cx += k.left_spacer * unit_w;
            const float kw = k.weight * unit_w;
            KeyRect r;
            r.def = &k;
            r.index = static_cast<int>(m.keys.size());
            r.row_index = row_idx;
            r.compact = compact || k.compact;
            r.x = cx;
            r.y = y;
            r.w = kw;
            r.h = h;
            m.keys.push_back(r);
            cx += kw + k.right_spacer * unit_w + gap_x;
        }
    };

    float y = y_start;
    layoutRow(topUtilityKeys(), 0, y, strip_h, true);
    m.top_strip_bottom = y + strip_h + gap_y * 0.5f;
    y += strip_h + gap_y;

    const auto &rows = layerRows(layer);
    for (size_t r = 0; r < rows.size(); ++r) {
        layoutRow(rows[r], static_cast<int>(r) + 1, y, row_h, false);
        y += row_h + gap_y;
    }

    return m;
}

int hitTestKey(const LayoutMetrics &metrics, float x, float y) {
    if (metrics.keys.empty())
        return -1;
    if (x < 0.0f || x > metrics.surface_w || y < 0.0f || y > metrics.surface_h)
        return -1;

    // 1. Direct containment
    for (const auto &k : metrics.keys) {
        if (x >= k.x && x <= (k.x + k.w) && y >= k.y && y <= (k.y + k.h))
            return k.index;
    }

    // 2. Forgiving nearest-key fallback within 18px (handles inter-key gaps & bottom/edge taps)
    int best_idx = -1;
    float best_dist2 = 18.0f * 18.0f;
    for (const auto &k : metrics.keys) {
        const float dx = (x < k.x) ? (k.x - x) : (x > k.x + k.w ? x - (k.x + k.w) : 0.0f);
        const float dy = (y < k.y) ? (k.y - y) : (y > k.y + k.h ? y - (k.y + k.h) : 0.0f);
        const float d2 = dx * dx + dy * dy;
        if (d2 < best_dist2) {
            best_dist2 = d2;
            best_idx = k.index;
        }
    }
    return best_idx;
}

} // namespace duokbd
