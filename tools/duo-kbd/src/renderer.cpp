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

struct RectF {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(float px, float py) const {
        return w > 0.0f && h > 0.0f && px >= x && px <= (x + w) && py >= y && py <= (y + h);
    }
};

struct DrawerCardRects {
    size_t item_index = 0;
    RectF card;
    RectF pin_btn;
    RectF type_btn;
    RectF del_btn;
};

struct DrawerLayout {
    std::vector<DrawerCardRects> cards;
    RectF clear_btn;
    RectF prev_btn;
    RectF next_btn;
    RectF close_btn;
    RectF page_label_box;
};

DrawerLayout computeDrawerLayout(float width, float height, float top_strip_bottom,
                                 const ClipboardSnapshot &clip) {
    DrawerLayout out;
    const float pad_x = 8.0f;
    const float pad_bot = 8.0f;
    const float top_y = top_strip_bottom + 4.0f;
    const float foot_h = 38.0f;
    const float foot_y = height - pad_bot - foot_h;
    const float grid_h = std::max(60.0f, foot_y - top_y - 6.0f);
    const float grid_w = std::max(100.0f, width - 2.0f * pad_x);

    // Footer buttons
    const float fgap = 8.0f;
    out.close_btn = RectF{pad_x, foot_y, 138.0f, foot_h};
    out.clear_btn = RectF{width - pad_x - 138.0f, foot_y, 138.0f, foot_h};
    const float mid_x = out.close_btn.x + out.close_btn.w + fgap;
    const float mid_w = std::max(60.0f, out.clear_btn.x - fgap - mid_x);
    if (clip.total_pages > 1) {
        const float nav_w = 54.0f;
        const float cx = mid_x + mid_w * 0.5f;
        out.prev_btn = RectF{cx - 94.0f, foot_y, nav_w, foot_h};
        out.next_btn = RectF{cx + 40.0f, foot_y, nav_w, foot_h};
        out.page_label_box = RectF{cx - 40.0f, foot_y, 80.0f, foot_h};
    } else {
        out.page_label_box = RectF{mid_x, foot_y, mid_w, foot_h};
    }

    // 2 columns x 4 rows of clipboard cards
    const int cols = 2;
    const int rows = 4;
    const float cgap = 7.0f;
    const float rgap = 6.0f;
    const float card_w = (grid_w - cgap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float card_h = (grid_h - rgap * static_cast<float>(rows - 1)) / static_cast<float>(rows);

    const size_t start = static_cast<size_t>(std::max(0, clip.page)) *
                         static_cast<size_t>(ClipboardManager::kItemsPerPage);
    for (int slot = 0; slot < ClipboardManager::kItemsPerPage; ++slot) {
        const size_t idx = start + static_cast<size_t>(slot);
        if (idx >= clip.items.size())
            break;
        const int r = slot / cols;
        const int c = slot % cols;
        const float cx = pad_x + static_cast<float>(c) * (card_w + cgap);
        const float cy = top_y + static_cast<float>(r) * (card_h + rgap);

        DrawerCardRects dc;
        dc.item_index = idx;
        dc.card = RectF{cx, cy, card_w, card_h};
        const float btn_w = 34.0f;
        const float btn_h = std::min(30.0f, (card_h - 8.0f) * 0.5f);
        const float rx = cx + card_w - btn_w - 4.0f;
        dc.pin_btn = RectF{rx, cy + 4.0f, btn_w, btn_h};
        dc.del_btn = RectF{rx, cy + card_h - btn_h - 4.0f, btn_w, btn_h};
        dc.type_btn = RectF{rx - btn_w - 4.0f, cy + card_h - btn_h - 4.0f, btn_w, btn_h};
        out.cards.push_back(dc);
    }
    return out;
}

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

    pango_layout_set_width(layout, -1);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);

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

void drawTextElidedLeft(cairo_t *cr, PangoLayout *layout, const char *text,
                        double box_x, double box_y, double box_w, double box_h,
                        double font_px, bool bold, const ColorRGBA &col, int max_lines = 1) {
    if (!text || !*text || box_w <= 8.0)
        return;

    PangoFontDescription *desc = pango_font_description_new();
    pango_font_description_set_family(desc, "Noto Sans");
    pango_font_description_set_weight(desc, bold ? PANGO_WEIGHT_SEMIBOLD : PANGO_WEIGHT_NORMAL);
    pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);

    pango_layout_set_font_description(layout, desc);
    pango_layout_set_width(layout, static_cast<int>(box_w * PANGO_SCALE));
    pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
    pango_layout_set_height(layout, -max_lines);
    pango_layout_set_text(layout, text, -1);

    int pw = 0, ph = 0;
    pango_layout_get_pixel_size(layout, &pw, &ph);
    const double ty = box_y + std::max(0.0, (box_h - static_cast<double>(ph)) * 0.5);

    setSource(cr, col);
    cairo_move_to(cr, box_x, ty);
    pango_cairo_show_layout(cr, layout);

    // Reset layout width/ellipsize for subsequent draws
    pango_layout_set_width(layout, -1);
    pango_layout_set_height(layout, -1);
    pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_NONE);
    pango_font_description_free(desc);
}

void drawPreviewBubble(cairo_t *cr, PangoLayout *layout,
                       const PreviewBubble &b, double bubble_x, double bubble_y,
                       double bubble_w, double bubble_h) {
    addRoundedRect(cr, bubble_x, bubble_y + 2.0, bubble_w, bubble_h, 10.0);
    setSource(cr, hexColor(0x050608, 0.70));
    cairo_fill(cr);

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

void drawGearVectorIcon(cairo_t *cr, double cx, double cy, double h, const ColorRGBA &col) {
    cairo_save(cr);
    setSource(cr, col);
    const double r_outer = std::clamp(h * 0.25, 6.0, 9.5);
    const double r_inner = r_outer * 0.68;
    const double r_hole = r_outer * 0.34;
    const int teeth = 8;

    cairo_new_path(cr);
    for (int i = 0; i < teeth * 2; ++i) {
        const double ang = static_cast<double>(i) * (kPi / static_cast<double>(teeth));
        const double r = (i % 2 == 0) ? r_outer : r_inner;
        const double px = cx + std::cos(ang) * r;
        const double py = cy + std::sin(ang) * r;
        if (i == 0) cairo_move_to(cr, px, py);
        else cairo_line_to(cr, px, py);
    }
    cairo_close_path(cr);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD);
    cairo_new_sub_path(cr);
    cairo_arc(cr, cx, cy, r_hole, 0.0, kPi * 2.0);
    cairo_fill(cr);
    cairo_restore(cr);
}

void drawClipboardVectorIcon(cairo_t *cr, double cx, double cy, double h, const ColorRGBA &col) {
    cairo_save(cr);
    setSource(cr, col);
    const double bw = std::clamp(h * 0.36, 10.0, 14.0);
    const double bh = std::clamp(h * 0.44, 12.0, 17.0);
    const double bx = cx - bw * 0.5;
    const double by = cy - bh * 0.5 + 1.0;

    cairo_set_line_width(cr, 1.6);
    addRoundedRect(cr, bx, by, bw, bh, 2.2);
    cairo_stroke(cr);

    // Top clip clasp
    const double cw = bw * 0.54;
    const double ch = 3.6;
    addRoundedRect(cr, cx - cw * 0.5, by - 2.0, cw, ch, 1.4);
    cairo_fill(cr);

    // Two subtle text lines inside clipboard
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr, 1.3);
    cairo_move_to(cr, bx + 3.0, by + bh * 0.48);
    cairo_line_to(cr, bx + bw - 3.0, by + bh * 0.48);
    cairo_move_to(cr, bx + 3.0, by + bh * 0.72);
    cairo_line_to(cr, bx + bw - 5.0, by + bh * 0.72);
    cairo_stroke(cr);
    cairo_restore(cr);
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

void drawClipboardDrawer(cairo_t *cr, PangoLayout *layout, float width, float height,
                         float top_strip_bottom, const ClipboardSnapshot &clip) {
    const DrawerLayout dl = computeDrawerLayout(width, height, top_strip_bottom, clip);

    if (clip.items.empty()) {
        drawTextFitted(cr, layout,
                       "Clipboard is empty — copy text anywhere to see it here",
                       16.0, top_strip_bottom + 24.0, width - 32.0,
                       height - top_strip_bottom - 90.0,
                       15.0, false, false, kColHintText, false);
    } else {
        for (const auto &dc : dl.cards) {
            const ClipboardItem &item = clip.items[dc.item_index];

            // Card elevation shadow
            addRoundedRect(cr, dc.card.x, dc.card.y + 1.5, dc.card.w, dc.card.h, 9.0);
            setSource(cr, kColShadow);
            cairo_fill(cr);

            // Card fill + subtle border (pinned cards get cyan/blue accent edge)
            addRoundedRect(cr, dc.card.x, dc.card.y, dc.card.w, dc.card.h, 9.0);
            setSource(cr, item.pinned ? hexColor(0x223047) : kColCharFill);
            cairo_fill_preserve(cr);
            setSource(cr, item.pinned ? kColOneShotBorder : hexColor(0x464a52, 0.8));
            cairo_set_line_width(cr, item.pinned ? 1.3 : 1.0);
            cairo_stroke(cr);

            // Two-line preview text on the left side of the card
            const std::string preview = ClipboardManager::makeSingleLinePreview(item.text, 120);
            const double text_w = std::max(40.0, static_cast<double>(dc.type_btn.x - dc.card.x) - 16.0);
            drawTextElidedLeft(cr, layout, preview.c_str(),
                               dc.card.x + 11.0, dc.card.y + 6.0,
                               text_w, dc.card.h - 12.0,
                               13.5, false, kColCharText, 2);

            // Pin button (top-right)
            addRoundedRect(cr, dc.pin_btn.x, dc.pin_btn.y, dc.pin_btn.w, dc.pin_btn.h, 6.0);
            setSource(cr, item.pinned ? kColLockedFill : kColUtilFill);
            cairo_fill(cr);
            drawTextFitted(cr, layout, item.pinned ? "\xE2\x98\x85" : "\xE2\x98\x86", // ★ / ☆
                           dc.pin_btn.x, dc.pin_btn.y, dc.pin_btn.w, dc.pin_btn.h,
                           13.5, item.pinned, false,
                           item.pinned ? kColWhiteText : kColHintText, false);

            // Direct-type button (⌨ for terminals that ignore Ctrl+V)
            addRoundedRect(cr, dc.type_btn.x, dc.type_btn.y, dc.type_btn.w, dc.type_btn.h, 6.0);
            setSource(cr, kColUtilFill);
            cairo_fill(cr);
            drawTextFitted(cr, layout, "\xE2\x8C\xA8", // ⌨
                           dc.type_btn.x, dc.type_btn.y, dc.type_btn.w, dc.type_btn.h,
                           13.0, false, false, kColUtilText, false);

            // Delete button (bottom-right ×)
            addRoundedRect(cr, dc.del_btn.x, dc.del_btn.y, dc.del_btn.w, dc.del_btn.h, 6.0);
            setSource(cr, hexColor(0x3a2427));
            cairo_fill(cr);
            drawTextFitted(cr, layout, "\xC3\x97", // ×
                           dc.del_btn.x, dc.del_btn.y, dc.del_btn.w, dc.del_btn.h,
                           15.0, true, false, hexColor(0xfca5a5), false);
        }
    }

    // Footer bar: [← Keyboard]   [◀] 1 / 2 [▶]   [Clear Unpinned]
    auto drawFooterBtn = [&](const RectF &r, const char *lbl, const ColorRGBA &fill,
                             const ColorRGBA &txt, bool border) {
        addRoundedRect(cr, r.x, r.y, r.w, r.h, 7.0);
        setSource(cr, fill);
        cairo_fill(cr);
        if (border) {
            addRoundedRect(cr, r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, 6.5);
            setSource(cr, kColOneShotBorder);
            cairo_set_line_width(cr, 1.1);
            cairo_stroke(cr);
        }
        drawTextFitted(cr, layout, lbl, r.x, r.y, r.w, r.h, 13.0, false, true, txt, false);
    };

    drawFooterBtn(dl.close_btn, "\xE2\x86\x90 Keyboard", kColOneShotFill, kColWhiteText, true);
    drawFooterBtn(dl.clear_btn, "Clear Unpinned", kColUtilFill, kColUtilText, false);

    if (clip.total_pages > 1) {
        drawFooterBtn(dl.prev_btn, "\xE2\x97\x80", kColUtilFill,
                      clip.page > 0 ? kColCharText : kColHintText, false);
        drawFooterBtn(dl.next_btn, "\xE2\x96\xB6", kColUtilFill,
                      (clip.page + 1 < clip.total_pages) ? kColCharText : kColHintText, false);
        char pbuf[32];
        std::snprintf(pbuf, sizeof(pbuf), "%d / %d", clip.page + 1, clip.total_pages);
        drawTextFitted(cr, layout, pbuf, dl.page_label_box.x, dl.page_label_box.y,
                       dl.page_label_box.w, dl.page_label_box.h, 13.0, false, true,
                       kColHintText, false);
    } else {
        drawTextFitted(cr, layout, "Tap a clip to paste  \xC2\xB7  \xE2\x8C\xA8 types into terminals",
                       dl.page_label_box.x, dl.page_label_box.y,
                       dl.page_label_box.w, dl.page_label_box.h, 12.0, false, false,
                       kColHintText, false);
    }
}

} // namespace

ClipboardHitResult KeyboardRenderer::hitTestClipboardDrawer(float width, float height,
                                                            float top_strip_bottom,
                                                            const ClipboardSnapshot &clip,
                                                            float x, float y) {
    ClipboardHitResult res;
    if (y <= top_strip_bottom)
        return res;
    const DrawerLayout dl = computeDrawerLayout(width, height, top_strip_bottom, clip);

    if (dl.close_btn.contains(x, y)) {
        res.action = ClipAction::CloseDrawer;
        return res;
    }
    if (dl.clear_btn.contains(x, y)) {
        res.action = ClipAction::ClearAll;
        return res;
    }
    if (dl.prev_btn.contains(x, y)) {
        res.action = ClipAction::PrevPage;
        return res;
    }
    if (dl.next_btn.contains(x, y)) {
        res.action = ClipAction::NextPage;
        return res;
    }
    for (const auto &dc : dl.cards) {
        if (!dc.card.contains(x, y))
            continue;
        res.item_index = dc.item_index;
        if (dc.pin_btn.contains(x, y)) {
            res.action = ClipAction::TogglePin;
            return res;
        }
        if (dc.del_btn.contains(x, y)) {
            res.action = ClipAction::DeleteItem;
            return res;
        }
        if (dc.type_btn.contains(x, y)) {
            res.action = ClipAction::TypeItem;
            return res;
        }
        res.action = ClipAction::PasteItem;
        return res;
    }
    return res;
}

void KeyboardRenderer::renderMain(cairo_t *cr, float width, float height,
                                  const KeyboardEngine &engine,
                                  bool draw_inline_bubbles,
                                  const VoiceUiSnapshot *voice,
                                  const ClipboardSnapshot *clipboard) const {
    cairo_save(cr);
    cairo_set_antialias(cr, CAIRO_ANTIALIAS_GOOD);

    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    setSource(cr, kColBg);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    PangoLayout *layout = pango_cairo_create_layout(cr);
    pango_layout_set_auto_dir(layout, FALSE);

    const LayoutMetrics &m = engine.layout();
    const bool drawer_open = engine.clipboardOpen();

    for (const auto &kr : m.keys) {
        // When the Clipboard History Drawer is open, draw only the top Gboard bar (row 0)
        // and render the drawer cards in the 4-row area below.
        if (drawer_open && kr.row_index > 0)
            continue;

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
            if (!drawer_open && engine.layer() == LayerId::Function) {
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

        case KeyRole::Settings:
            fill = pressed ? kColUtilPress : kColUtilFill;
            text_col = kColUtilText;
            break;

        case KeyRole::ClipboardToggle:
            if (drawer_open) {
                fill = kColLockedFill;
                border = kColLockedBorder;
                draw_border = true;
                text_col = kColWhiteText;
            } else if (clipboard && !clipboard->items.empty()) {
                fill = pressed ? kColLockedFill : kColOneShotFill;
                border = kColOneShotBorder;
                draw_border = true;
                text_col = kColWhiteText;
            } else {
                fill = pressed ? kColUtilPress : kColUtilFill;
                text_col = kColUtilText;
            }
            break;

        case KeyRole::ClipboardPill:
            if (clipboard && clipboard->has_banner_suggestion && !clipboard->latest_preview.empty()) {
                fill = pressed ? hexColor(0x284b7e) : hexColor(0x262b35);
                border = hexColor(0x4b77be, 0.85);
                draw_border = true;
                text_col = kColCharText;
            } else {
                fill = pressed ? kColUtilPress : hexColor(0x202226);
                text_col = kColHintText;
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

        if (def.role == KeyRole::Settings) {
            drawGearVectorIcon(cr, kr.x + kr.w * 0.5, kr.y + y_off + kr.h * 0.5, kr.h, text_col);
            continue;
        }

        if (def.role == KeyRole::ClipboardToggle) {
            drawClipboardVectorIcon(cr, kr.x + kr.w * 0.5, kr.y + y_off + kr.h * 0.5, kr.h, text_col);
            if (!drawer_open && clipboard && !clipboard->items.empty()) {
                // Small glowing indicator dot at top-right showing saved clipboard clips
                cairo_arc(cr, kr.x + kr.w - 8.0, kr.y + y_off + 8.0, 3.0, 0.0, kPi * 2.0);
                setSource(cr, hexColor(0x38bdf8));
                cairo_fill(cr);
            }
            continue;
        }

        if (def.role == KeyRole::ClipboardPill) {
            if (drawer_open) {
                char hdr[64];
                const size_t cnt = clipboard ? clipboard->items.size() : 0;
                std::snprintf(hdr, sizeof(hdr), "Clipboard History (%zu)", cnt);
                drawTextFitted(cr, layout, hdr, kr.x, kr.y + y_off, kr.w, kr.h,
                               13.5, false, true, kColCharText, false);
            } else if (clipboard && clipboard->has_banner_suggestion && !clipboard->latest_preview.empty()) {
                // Gboard-style Paste pill: small cyan "Paste" tag + elided preview of copied text!
                const double tag_w = 48.0;
                addRoundedRect(cr, kr.x + 6.0, kr.y + y_off + 6.0, tag_w, kr.h - 12.0, 5.0);
                setSource(cr, kColLockedFill);
                cairo_fill(cr);
                drawTextFitted(cr, layout, "Paste", kr.x + 6.0, kr.y + y_off + 6.0,
                               tag_w, kr.h - 12.0, 11.5, true, false, kColWhiteText, false);

                drawTextElidedLeft(cr, layout, clipboard->latest_preview.c_str(),
                                   kr.x + tag_w + 14.0, kr.y + y_off + 4.0,
                                   std::max(30.0, static_cast<double>(kr.w) - tag_w - 22.0),
                                   kr.h - 8.0, 13.0, false, kColCharText, 1);
            } else if (clipboard && !clipboard->items.empty()) {
                drawTextElidedLeft(cr, layout,
                                   ("Clipboard: " + clipboard->latest_preview).c_str(),
                                   kr.x + 12.0, kr.y + y_off + 4.0,
                                   std::max(30.0, static_cast<double>(kr.w) - 24.0),
                                   kr.h - 8.0, 12.5, false, kColHintText, 1);
            } else {
                drawTextFitted(cr, layout, "Clipboard", kr.x, kr.y + y_off, kr.w, kr.h,
                               12.5, false, false, kColHintText, false);
            }
            continue;
        }

        if (def.role == KeyRole::VoiceMic) {
            const bool is_rec = (voice && voice->state == VoiceState::Recording);
            const double icon_cy = kr.y + y_off + kr.h * (is_rec ? 0.44 : 0.5);
            drawMicVectorIcon(cr, kr.x + kr.w * 0.5, icon_cy, kr.h, voice, text_col);
            if (is_rec) {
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

        if (def.allow_long_press && def.hint_label && def.hint_label[0] != '\0') {
            drawTextFitted(cr, layout, def.hint_label,
                           kr.x, kr.y + y_off, kr.w, kr.h,
                           10.0, false, true, kColHintText, true);
        }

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
                   def.role == KeyRole::Combo || def.role == KeyRole::StickyMod ||
                   def.role == KeyRole::VibToggle) {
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

        const double label_y = (def.allow_long_press && !kr.compact)
                                   ? (kr.y + y_off + 2.0)
                                   : (kr.y + y_off);
        const double label_h = (def.allow_long_press && !kr.compact)
                                   ? (kr.h - 2.0)
                                   : kr.h;

        drawTextFitted(cr, layout, label, kr.x, label_y, kr.w, label_h,
                       font_px, bold, false, text_col, false);
    }

    if (drawer_open) {
        ClipboardSnapshot empty_clip;
        drawClipboardDrawer(cr, layout, width, height, m.top_strip_bottom,
                            clipboard ? *clipboard : empty_clip);
    } else if (draw_inline_bubbles) {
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

    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.0);
    cairo_rectangle(cr, 0, 0, width, popup_height);
    cairo_fill(cr);

    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);
    if (!engine.clipboardOpen()) {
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

    ClipboardSnapshot sample_clip;
    sample_clip.items = {
        {"https://raw.githubusercontent.com/LNReader/lnreader-plugins/plugins/v3.0.0/.dist/plugins.min.json", true, 300},
        {"Ask not what your country can do for you.", false, 200},
        {"sudo systemctl status duo-kbd", false, 150},
        {"ReoNa - ANIMA", false, 100},
    };
    sample_clip.latest_preview = ClipboardManager::makeSingleLinePreview(sample_clip.items[0].text, 54);
    sample_clip.has_banner_suggestion = true;
    sample_clip.page = 0;
    sample_clip.total_pages = 1;

    auto writeSurf = [&](const char *fname, LayerId layer, bool clip_open, const VoiceUiSnapshot *vsnap) {
        KeyboardEngine sample_eng(sink, hap);
        sample_eng.setSurfaceSize(width, height);
        sample_eng.setLayer(layer);
        sample_eng.setClipboardOpen(clip_open);
        const int iw = static_cast<int>(std::ceil(width));
        const int ih = static_cast<int>(std::ceil(height));
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, iw, ih);
        cairo_t *cr = cairo_create(s);
        rend.renderMain(cr, width, height, sample_eng, true, vsnap, &sample_clip);
        const std::string path = dir + "/" + fname;
        const cairo_status_t st = cairo_surface_write_to_png(s, path.c_str());
        cairo_destroy(cr);
        cairo_surface_destroy(s);
        return st == CAIRO_STATUS_SUCCESS;
    };

    bool ok = true;
    ok &= writeSurf("layer0_abc.png", LayerId::Letters, false, nullptr);
    ok &= writeSurf("layer1_symbols.png", LayerId::Symbols, false, nullptr);
    ok &= writeSurf("layer2_extended.png", LayerId::Extended, false, nullptr);
    ok &= writeSurf("layer3_fn.png", LayerId::Function, false, nullptr);
    ok &= writeSurf("layer0_clipboard_drawer.png", LayerId::Letters, true, nullptr);

    VoiceUiSnapshot rec_snap;
    rec_snap.state = VoiceState::Recording;
    rec_snap.vu_level = 0.68f;
    rec_snap.ready = true;
    ok &= writeSurf("layer0_voice_recording.png", LayerId::Letters, false, &rec_snap);

    return ok;
}

} // namespace duokbd
