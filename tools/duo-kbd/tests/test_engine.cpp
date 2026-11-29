#undef NDEBUG
#include "engine.h"
#include "haptics.h"
#include "input_emitter.h"
#include "layout.h"
#include "renderer.h"

#include <cairo/cairo.h>
#include <linux/input-event-codes.h>

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct EmittedEvent {
    uint16_t code = 0;
    bool shift = false;
    uint8_t mods = 0;
};

struct RecordingSink final : public duokbd::IKeySink {
    std::vector<EmittedEvent> events;

    void emitKey(uint16_t code, bool shift, uint8_t extra_mods) override {
        events.push_back(EmittedEvent{code, shift, extra_mods});
    }

    void emitCombo(const duokbd::KeyCombo &combo) override {
        events.push_back(EmittedEvent{combo.evdev_code, combo.need_shift, combo.mods});
    }

    void clear() { events.clear(); }
};

struct RecordingHaptics final : public duokbd::IHaptics {
    int light_count = 0;
    int medium_count = 0;
    bool enabled = true;

    void playLight() override {
        if (enabled)
            ++light_count;
    }
    void playMedium() override {
        if (enabled)
            ++medium_count;
    }
    bool isEnabled() const override { return enabled; }
    void setEnabled(bool e) override { enabled = e; }
};

const duokbd::KeyRect &findKey(const duokbd::LayoutMetrics &m, const char *label) {
    for (const auto &k : m.keys) {
        if (std::strcmp(k.def->label, label) == 0)
            return k;
    }
    std::fprintf(stderr, "MISSING KEY IN LAYOUT: %s\n", label);
    assert(false && "key not found");
    return m.keys[0];
}

void tapKey(duokbd::KeyboardEngine &eng, const char *label, int32_t id,
            uint64_t t_down, uint64_t t_up) {
    const auto &kr = findKey(eng.layout(), label);
    eng.onTouchDown(id, kr.x + kr.w * 0.5f, kr.y + kr.h * 0.5f, t_down);
    eng.onTouchUp(id, t_up);
}

void testAllLayoutsAndBounds() {
    for (int li = 0; li < static_cast<int>(duokbd::LayerId::Count); ++li) {
        const auto layer = static_cast<duokbd::LayerId>(li);
        const auto m = duokbd::computeLayout(layer, 800.0f, 420.0f);
        assert(!m.keys.empty());
        // Must have 12 top utility keys + 4 main rows
        int compact_cnt = 0;
        for (const auto &k : m.keys) {
            assert(k.x >= 0.0f && k.y >= 0.0f);
            assert(k.x + k.w <= 800.1f && k.y + k.h <= 420.1f);
            assert(k.w > 10.0f && k.h > 10.0f);
            if (k.compact)
                ++compact_cnt;
        }
        assert(compact_cnt == 12);

        // No overlapping key rectangles
        for (size_t i = 0; i < m.keys.size(); ++i) {
            for (size_t j = i + 1; j < m.keys.size(); ++j) {
                const auto &a = m.keys[i];
                const auto &b = m.keys[j];
                const bool overlap_x = (a.x < b.x + b.w - 0.5f) && (b.x < a.x + a.w - 0.5f);
                const bool overlap_y = (a.y < b.y + b.h - 0.5f) && (b.y < a.y + a.h - 0.5f);
                assert(!(overlap_x && overlap_y));
            }
        }
    }

    // Verify exact required ABC long-press hints
    const auto abc = duokbd::computeLayout(duokbd::LayerId::Letters, 800.0f, 420.0f);
    assert(std::strcmp(findKey(abc, "q").def->hint_label, "1") == 0);
    assert(std::strcmp(findKey(abc, "p").def->hint_label, "0") == 0);
    assert(std::strcmp(findKey(abc, "a").def->hint_label, "@") == 0);
    assert(std::strcmp(findKey(abc, "l").def->hint_label, ")") == 0);
    assert(std::strcmp(findKey(abc, "z").def->hint_label, "*") == 0);
    assert(std::strcmp(findKey(abc, "m").def->hint_label, "?") == 0);
    assert(std::strcmp(findKey(abc, ",").def->hint_label, "-") == 0);
    assert(std::strcmp(findKey(abc, ".").def->hint_label, "/") == 0);
}

void testTwoThumbRollover() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    const auto &t_key = findKey(eng.layout(), "t");
    const auto &h_key = findKey(eng.layout(), "h");

    // Thumb 0 presses 't', then Thumb 1 presses 'h' before Thumb 0 releases,
    // then Thumb 1 releases before Thumb 0 releases. Must emit KEY_T then KEY_H.
    eng.onTouchDown(0, t_key.x + t_key.w * 0.5f, t_key.y + t_key.h * 0.5f, 100);
    assert(sink.events.empty());

    eng.onTouchDown(1, h_key.x + h_key.w * 0.5f, h_key.y + h_key.h * 0.5f, 130);
    assert(sink.events.size() == 1);
    assert(sink.events[0].code == KEY_T);

    eng.onTouchUp(1, 150);
    assert(sink.events.size() == 2);
    assert(sink.events[1].code == KEY_H);

    // Thumb 0 lifting after rollover must NOT duplicate KEY_T!
    eng.onTouchUp(0, 170);
    assert(sink.events.size() == 2);
}

void testStickyModifiersAndChordHold() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    // 1 tap -> OneShot (clears after next key)
    tapKey(eng, "\xE2\x87\xA7", 0, 100, 120); // ⇧
    assert(eng.modState(duokbd::MOD_SHIFT) == duokbd::ModState::OneShot);
    assert(std::strcmp(eng.displayLabelForKey(*findKey(eng.layout(), "a").def), "A") == 0);

    tapKey(eng, "a", 0, 150, 180);
    assert(sink.events.size() == 1);
    assert(sink.events[0].code == KEY_A && sink.events[0].shift == true);
    assert(eng.modState(duokbd::MOD_SHIFT) == duokbd::ModState::Off);

    // 2 taps -> Locked (⇪), persists across multiple letters, 3rd tap -> Off
    tapKey(eng, "\xE2\x87\xA7", 0, 200, 220);
    tapKey(eng, "\xE2\x87\xA7", 0, 240, 260);
    assert(eng.modState(duokbd::MOD_SHIFT) == duokbd::ModState::Locked);
    assert(std::strcmp(eng.displayLabelForKey(*findKey(eng.layout(), "\xE2\x87\xA7").def),
                       "\xE2\x87\xAA") == 0); // ⇪

    sink.clear();
    tapKey(eng, "b", 0, 300, 320);
    tapKey(eng, ",", 0, 340, 360); // ',' bypasses Shift -> remains ','
    assert(sink.events.size() == 2);
    assert(sink.events[0].code == KEY_B && sink.events[0].shift == true);
    assert(sink.events[1].code == KEY_COMMA && sink.events[1].shift == false);
    assert(eng.modState(duokbd::MOD_SHIFT) == duokbd::ModState::Locked);

    tapKey(eng, "\xE2\x87\xA7", 0, 400, 420); // 3rd tap turns Locked -> Off
    assert(eng.modState(duokbd::MOD_SHIFT) == duokbd::ModState::Off);

    // Hold Ctrl with thumb 0 while tapping 'c' with thumb 1 -> clears Ctrl on release
    sink.clear();
    const auto &ctrl = findKey(eng.layout(), "Ctrl");
    const auto &c_key = findKey(eng.layout(), "c");
    eng.onTouchDown(0, ctrl.x + ctrl.w * 0.5f, ctrl.y + ctrl.h * 0.5f, 500);
    assert(eng.modState(duokbd::MOD_CTRL) == duokbd::ModState::OneShot);
    eng.onTouchDown(1, c_key.x + c_key.w * 0.5f, c_key.y + c_key.h * 0.5f, 530);
    eng.onTouchUp(1, 560);
    assert(sink.events.size() == 1);
    assert(sink.events[0].code == KEY_C && sink.events[0].mods == duokbd::MOD_CTRL);
    assert(eng.modState(duokbd::MOD_CTRL) == duokbd::ModState::OneShot); // held!
    eng.onTouchUp(0, 590);
    assert(eng.modState(duokbd::MOD_CTRL) == duokbd::ModState::Off);
}

void testLongPressBypassShift() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    // Activate OneShot Shift first
    tapKey(eng, "\xE2\x87\xA7", 0, 100, 120);
    const auto &q_key = findKey(eng.layout(), "q");

    eng.onTouchDown(0, q_key.x + q_key.w * 0.5f, q_key.y + q_key.h * 0.5f, 1000);
    assert(eng.nextDeadlineMs() == 1320);
    assert(eng.activePreviews().size() == 1);
    assert(!eng.activePreviews()[0].is_long_press);
    assert(eng.activePreviews()[0].glyph == "Q");

    assert(!eng.onTick(1319));
    assert(eng.onTick(1320)); // fires 320ms long-press alternate '1' bypassing Shift!

    assert(sink.events.size() == 1);
    assert(sink.events[0].code == KEY_1 && sink.events[0].shift == false);
    assert(hap.medium_count == 1);
    assert(eng.activePreviews().size() == 1);
    assert(eng.activePreviews()[0].is_long_press);
    assert(eng.activePreviews()[0].glyph == "1");

    // Releasing finger must NOT emit 'q'
    eng.onTouchUp(0, 1400);
    assert(sink.events.size() == 1);
}

void testAutoRepeat() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    const auto &bs = findKey(eng.layout(), "\xE2\x8C\xAB"); // ⌫
    eng.onTouchDown(0, bs.x + bs.w * 0.5f, bs.y + bs.h * 0.5f, 1000);
    assert(sink.events.size() == 1);
    assert(sink.events[0].code == KEY_BACKSPACE);
    assert(eng.nextDeadlineMs() == 1350);

    assert(!eng.onTick(1349));
    assert(eng.onTick(1350)); // 1st repeat after 350ms
    assert(sink.events.size() == 2);
    assert(eng.nextDeadlineMs() == 1418);

    assert(eng.onTick(1418)); // 2nd repeat after +68ms
    assert(sink.events.size() == 3);
    assert(hap.light_count == 3);

    eng.onTouchUp(0, 1430);
    assert(eng.nextDeadlineMs() == 0);
}

void testSpacebarSliding() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    const auto &sp = findKey(eng.layout(), "Space");
    const float sx = sp.x + sp.w * 0.5f;
    const float sy = sp.y + sp.h * 0.5f;

    // 1. Small jitter (< 18px) emits Space on release
    eng.onTouchDown(0, sx, sy, 100);
    eng.onTouchMotion(0, sx + 10.0f, sy, 120);
    assert(sink.events.empty());
    eng.onTouchUp(0, 140);
    assert(sink.events.size() == 1);
    assert(sink.events[0].code == KEY_SPACE);

    // 2. Sliding +38px right -> emits 2 Right arrows, cancels Space on lift
    sink.clear();
    eng.onTouchDown(0, sx, sy, 200);
    eng.onTouchMotion(0, sx + 38.0f, sy, 230);
    assert(sink.events.size() == 2);
    assert(sink.events[0].code == KEY_RIGHT && sink.events[1].code == KEY_RIGHT);
    assert(eng.isSpaceSliding());

    // Slide back past 18px threshold from sx+36 -> emits 1 Left arrow
    eng.onTouchMotion(0, sx + 17.0f, sy, 260);
    assert(sink.events.size() == 3);
    assert(sink.events[2].code == KEY_LEFT);

    eng.onTouchUp(0, 290);
    assert(sink.events.size() == 3); // no Space emitted!
}

void testLayersCombosAndVib() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    // ?123 -> =\< -> ABC
    tapKey(eng, "?123", 0, 10, 20);
    assert(eng.layer() == duokbd::LayerId::Symbols);
    tapKey(eng, "=\\<", 0, 30, 40);
    assert(eng.layer() == duokbd::LayerId::Extended);
    tapKey(eng, "ABC", 0, 50, 60);
    assert(eng.layer() == duokbd::LayerId::Letters);

    // Fn toggle & desktop combos
    tapKey(eng, "Fn", 0, 70, 80);
    assert(eng.layer() == duokbd::LayerId::Function);

    tapKey(eng, "Ctrl+Alt+Del", 0, 90, 100);
    tapKey(eng, "Copy", 0, 110, 120);
    tapKey(eng, "Win+D", 0, 130, 140);
    assert(sink.events.size() == 3);
    assert(sink.events[0].code == KEY_DELETE &&
           sink.events[0].mods == (duokbd::MOD_CTRL | duokbd::MOD_ALT));
    assert(sink.events[1].code == KEY_C && sink.events[1].mods == duokbd::MOD_CTRL);
    assert(sink.events[2].code == KEY_D && sink.events[2].mods == duokbd::MOD_WIN);

    // Fn toggle restores previous layer
    tapKey(eng, "Fn", 0, 150, 160);
    assert(eng.layer() == duokbd::LayerId::Letters);

    // Vib toggle
    assert(eng.hapticsEnabled());
    tapKey(eng, "Vib", 0, 170, 180);
    assert(!eng.hapticsEnabled());
}

void testOffscreenRenderSmoke() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);
    duokbd::KeyboardRenderer rend;

    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 420);
    cairo_t *cr = cairo_create(s);
    rend.renderMain(cr, 800.0f, 420.0f, eng, true);
    cairo_surface_flush(s);
    const unsigned char *px = cairo_image_surface_get_data(s);
    assert(px != nullptr);
    // Top-left corner pixel (0,0) in ARGB32 little-endian must match #1b1c1f (B=0x1f,G=0x1c,R=0x1b,A=0xff)
    assert(px[0] == 0x1f && px[1] == 0x1c && px[2] == 0x1b && px[3] == 0xff);
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

void testCustomPrefs() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    // Custom long-press delay 250ms & disabled preview bubble
    eng.setLongPressMs(250);
    eng.setPreviewEnabled(false);
    eng.setSpaceSlideEnabled(false);
    assert(eng.longPressMs() == 250);

    const auto &w_key = findKey(eng.layout(), "w");
    eng.onTouchDown(0, w_key.x + w_key.w * 0.5f, w_key.y + w_key.h * 0.5f, 1000);
    assert(eng.activePreviews().empty());
    assert(eng.nextDeadlineMs() == 1250);
    assert(!eng.onTick(1249));
    assert(eng.onTick(1250));
    assert(sink.events.size() == 1 && sink.events[0].code == KEY_2);
    eng.onTouchUp(0, 1300);

    // Spacebar sliding disabled -> emits space on release instead of arrows
    sink.clear();
    const auto &sp = findKey(eng.layout(), "Space");
    const float sx = sp.x + sp.w * 0.5f;
    const float sy = sp.y + sp.h * 0.5f;
    eng.onTouchDown(1, sx, sy, 2000);
    eng.onTouchMotion(1, sx + 40.0f, sy, 2030);
    assert(sink.events.empty());
    eng.onTouchUp(1, 2050);
    assert(sink.events.size() == 1 && sink.events[0].code == KEY_SPACE);
}

} // namespace

int main() {
    testAllLayoutsAndBounds();
    testTwoThumbRollover();
    testStickyModifiersAndChordHold();
    testLongPressBypassShift();
    testAutoRepeat();
    testSpacebarSliding();
    testLayersCombosAndVib();
    testOffscreenRenderSmoke();
    testCustomPrefs();
    std::printf("ALL 9 duo-kbd-tests PASSED\n");
    return 0;
}
