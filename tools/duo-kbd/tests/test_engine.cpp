#undef NDEBUG
#include "engine.h"
#include "haptics.h"
#include "input_emitter.h"
#include "layout.h"
#include "renderer.h"
#include "voice.h"

#include <cairo/cairo.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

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
        // Must have 6 top Gboard utility keys (Cfg, Clip, Clipboard pill, Ctrl, Fn, Mic) + 4 main rows
        int compact_cnt = 0;
        for (const auto &k : m.keys) {
            assert(k.x >= 0.0f && k.y >= 0.0f);
            assert(k.x + k.w <= 800.1f && k.y + k.h <= 420.1f);
            assert(k.w > 10.0f && k.h > 10.0f);
            if (k.compact)
                ++compact_cnt;
        }
        assert(compact_cnt == 6);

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

    // Vib toggle lives on Fn layer now
    assert(eng.hapticsEnabled());
    tapKey(eng, "Vib", 0, 170, 180);
    assert(!eng.hapticsEnabled());

    // Fn toggle restores previous layer
    tapKey(eng, "Fn", 0, 190, 200);
    assert(eng.layer() == duokbd::LayerId::Letters);
}

void testGboardTopBarAndClipboardDrawer() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    int cfg_calls = 0, clip_toggle_calls = 0, clip_pill_calls = 0;
    eng.setSettingsCallback([&]() { ++cfg_calls; });
    eng.setClipboardToggleCallback([&]() {
        ++clip_toggle_calls;
        eng.setClipboardOpen(!eng.clipboardOpen());
    });
    eng.setClipboardPillCallback([&]() { ++clip_pill_calls; });

    tapKey(eng, "Cfg", 0, 10, 20);
    assert(cfg_calls == 1);
    tapKey(eng, "Clip", 0, 30, 40);
    assert(clip_toggle_calls == 1 && eng.clipboardOpen());
    tapKey(eng, "Clipboard", 0, 50, 60);
    assert(clip_pill_calls == 1);

    // Pure ClipboardManager dedup, pin, clear, and preview tests
    duokbd::ClipboardManager cm;
    assert(cm.addText("First clip\nsecond line", 100, true));
    assert(cm.addText("Second clip", 200, true));
    assert(cm.addText("First clip\nsecond line", 300, true)); // dedup moves to top
    auto snap = cm.snapshot();
    assert(snap.items.size() == 2);
    assert(snap.items[0].text == "First clip\nsecond line");
    assert(snap.has_banner_suggestion);

    cm.togglePin(1); // Pin "Second clip" -> moves to index 0
    snap = cm.snapshot();
    assert(snap.items[0].pinned && snap.items[0].text == "Second clip");

    cm.clearUnpinned();
    snap = cm.snapshot();
    assert(snap.items.size() == 1 && snap.items[0].pinned);

    // Drawer render & hit-test smoke check
    duokbd::KeyboardRenderer rend;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 420);
    cairo_t *cr = cairo_create(s);
    rend.renderMain(cr, 800.0f, 420.0f, eng, false, nullptr, &snap);
    cairo_destroy(cr);
    cairo_surface_destroy(s);

    const float top_bot = eng.layout().top_strip_bottom;
    const auto hit_close = duokbd::KeyboardRenderer::hitTestClipboardDrawer(800.0f, 420.0f, top_bot, snap, 40.0f, 395.0f);
    assert(hit_close.action == duokbd::ClipAction::CloseDrawer);
    const auto hit_card = duokbd::KeyboardRenderer::hitTestClipboardDrawer(800.0f, 420.0f, top_bot, snap, 80.0f, top_bot + 30.0f);
    assert(hit_card.action == duokbd::ClipAction::PasteItem && hit_card.item_index == 0);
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

uint64_t monoNowMsTest() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

void testStreamingWordCommitter() {
    duokbd::StreamingWordCommitter c;

    // 1. Single partial word is held until a second word arrives (zero backspaces!)
    assert(c.update("Hel", false, false) == "");
    assert(c.update("Hello", false, false) == "");
    assert(c.update("Hello wo", false, false) == "Hello");
    assert(c.update("Hello world", false, false) == "");
    assert(c.update("Hello world how", false, false) == " world");
    // Endpoint flush commits remaining word(s) with exact single spacing
    assert(c.update("Hello world how are you.", true, false) == " how are you.");

    // 2. Reset for second utterance in the same dictation session -> space-separated!
    c.reset();
    assert(c.update("Great", false, false) == "");
    assert(c.update("Great thanks!", true, false) == " Great thanks!");

    // 3. Final stop with trailing_space=true pads exactly one space even if already flushed
    c.reset();
    assert(c.update("", true, true) == " ");
    // Calling again after session pad emits nothing
    assert(c.update("", true, true) == "");

    // 4. Fresh session with nothing spoken emits nothing even with trailing_space=true
    duokbd::StreamingWordCommitter empty_c;
    assert(empty_c.update("   ", true, true) == "");

    // 5. Single-word session with trailing_space=true
    duokbd::StreamingWordCommitter one_c;
    assert(one_c.update("Firefox", false, false) == "");
    assert(one_c.update("Firefox", true, true) == "Firefox ");
}

void testLogarithmicRmsMeter() {
    std::vector<uint8_t> silence(1600, 0);
    assert(duokbd::VoiceDictator::computeRmsLevel(silence.data(), silence.size()) == 0.0f);

    // Threshold check: <= -52 dBFS (amplitude ~82) -> 0.0f
    std::vector<uint8_t> floor_sig(1600, 0);
    for (size_t i = 0; i < 800; ++i) {
        const int16_t s = (i % 2 == 0) ? 75 : -75;
        floor_sig[i * 2] = static_cast<uint8_t>(s & 0xFF);
        floor_sig[i * 2 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
    }
    assert(duokbd::VoiceDictator::computeRmsLevel(floor_sig.data(), floor_sig.size()) == 0.0f);

    // Speech around RMS ~ 800 (~ -32.2 dBFS -> ~0.49 on [-52, -12] dBFS curve)
    std::vector<uint8_t> soft(1600, 0);
    for (size_t i = 0; i < 800; ++i) {
        const int16_t s = (i % 2 == 0) ? 800 : -800;
        soft[i * 2] = static_cast<uint8_t>(s & 0xFF);
        soft[i * 2 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
    }
    const float soft_lvl = duokbd::VoiceDictator::computeRmsLevel(soft.data(), soft.size());
    assert(soft_lvl > 0.44f && soft_lvl < 0.56f);

    // Constant DMIC DC offset must measure 0.0f (AC-coupled VU meter)
    std::vector<uint8_t> pure_dc(1600, 0);
    for (size_t i = 0; i < 800; ++i) {
        const int16_t s = -3000;
        pure_dc[i * 2] = static_cast<uint8_t>(s & 0xFF);
        pure_dc[i * 2 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
    }
    assert(duokbd::VoiceDictator::computeRmsLevel(pure_dc.data(), pure_dc.size()) == 0.0f);

    // >= -12 dBFS AC signal -> 1.0f
    std::vector<uint8_t> loud(1600, 0);
    for (size_t i = 0; i < 800; ++i) {
        const int16_t s = (i % 2 == 0) ? 9000 : -9000;
        loud[i * 2] = static_cast<uint8_t>(s & 0xFF);
        loud[i * 2 + 1] = static_cast<uint8_t>((s >> 8) & 0xFF);
    }
    assert(duokbd::VoiceDictator::computeRmsLevel(loud.data(), loud.size()) == 1.0f);
}

void testVoiceMicKeyNoBannerJump() {
    RecordingSink sink;
    RecordingHaptics hap;
    duokbd::KeyboardEngine eng(sink, hap);
    eng.setSurfaceSize(800.0f, 420.0f);

    int toggle_calls = 0;
    eng.setVoiceToggleCallback([&]() { ++toggle_calls; });

    const auto &mic = findKey(eng.layout(), "Mic");
    assert(mic.def->role == duokbd::KeyRole::VoiceMic);
    assert(mic.y + mic.h <= eng.layout().top_strip_bottom + 0.1f);
    assert(eng.layout().banner_h == 0.0f);

    eng.onTouchDown(0, mic.x + mic.w * 0.5f, mic.y + mic.h * 0.5f, 100);
    eng.onTouchUp(0, 120);
    assert(toggle_calls == 1);
    assert(hap.light_count == 1);
    assert(sink.events.empty());

    // Render with active VoiceUiSnapshot (Recording + Loading + ErrorFlash) at locked 800x420
    duokbd::KeyboardRenderer rend;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 800, 420);
    cairo_t *cr = cairo_create(s);
    duokbd::VoiceUiSnapshot vs;
    vs.ready = true;
    vs.state = duokbd::VoiceState::Recording;
    vs.vu_level = 0.65f;
    rend.renderMain(cr, 800.0f, 420.0f, eng, false, &vs);
    vs.state = duokbd::VoiceState::Loading;
    rend.renderMain(cr, 800.0f, 420.0f, eng, false, &vs);
    vs.state = duokbd::VoiceState::Idle;
    vs.error_flash = true;
    rend.renderMain(cr, 800.0f, 420.0f, eng, false, &vs);
    cairo_destroy(cr);
    cairo_surface_destroy(s);
}

void testVoiceModelDiscoveryAndErrorFlash() {
    const int pid = static_cast<int>(getpid());
    const std::string mdir = "/tmp/test_duo_zipformer_" + std::to_string(pid);
    mkdir(mdir.c_str(), 0755);

    auto touchFile = [](const std::string &p) {
        FILE *f = std::fopen(p.c_str(), "wb");
        assert(f != nullptr);
        std::fclose(f);
    };
    touchFile(mdir + "/encoder-epoch-99.int8.onnx");
    touchFile(mdir + "/encoder-epoch-99.onnx");
    touchFile(mdir + "/decoder-epoch-99.onnx");
    touchFile(mdir + "/joiner-epoch-99.int8.onnx");
    touchFile(mdir + "/tokens.txt");

    // Must prefer int8 encoder/joiner and fp32 decoder
    const auto found = duokbd::VoiceDictator::findStreamingModel(mdir);
    assert(found.valid());
    assert(found.encoder.find(".int8.onnx") != std::string::npos);
    assert(found.decoder.find("decoder-epoch-99.onnx") != std::string::npos);
    assert(found.joiner.find(".int8.onnx") != std::string::npos);
    assert(found.tokens == mdir + "/tokens.txt");

    // Clean up temp model dir
    unlink((mdir + "/encoder-epoch-99.int8.onnx").c_str());
    unlink((mdir + "/encoder-epoch-99.onnx").c_str());
    unlink((mdir + "/decoder-epoch-99.onnx").c_str());
    unlink((mdir + "/joiner-epoch-99.int8.onnx").c_str());
    unlink((mdir + "/tokens.txt").c_str());
    rmdir(mdir.c_str());

    // Unavailable library must flash error briefly and auto-clear on onTick()
    duokbd::VoiceDictator vd;
    duokbd::VoiceConfig vc;
    vc.lib_path_override = "/nonexistent/libsherpa-onnx-c-api.so";
    vc.model_dir_override = "/nonexistent/model";
    vc.prewarm_on_start = false;
    vd.setConfig(vc);
    assert(!vd.isReady());
    const uint64_t t0 = monoNowMsTest();
    vd.startRecording(t0);
    assert(vd.state() == duokbd::VoiceState::Idle);
    assert(vd.snapshot(t0).error_flash);
    assert(vd.onTick(t0 + duokbd::VoiceDictator::kErrorFlashMs + 1));
    assert(!vd.snapshot(t0 + duokbd::VoiceDictator::kErrorFlashMs + 1).error_flash);
}

void testLiveVoiceStreamingOptional() {
    const char *pcm_path = std::getenv("DUO_LIVE_VOICE_PCM");
    if (!pcm_path || !*pcm_path)
        return;

    // Feed real 16kHz mono s16 PCM at ~2x realtime in 100ms (3200B) slices to verify
    // true incremental word-by-word streaming + prewarm unload lifecycle!
    const int pid = static_cast<int>(getpid());
    const std::string rec_sh = "/tmp/test_duo_live_rec_" + std::to_string(pid) + ".sh";
    {
        FILE *f = std::fopen(rec_sh.c_str(), "w");
        assert(f != nullptr);
        std::fprintf(f,
                     "#!/bin/sh\n"
                     "python3 -c '\n"
                     "import sys, time\n"
                     "data = open(sys.argv[1], \"rb\").read()\n"
                     "for i in range(0, len(data), 3200):\n"
                     "    sys.stdout.buffer.write(data[i:i+3200])\n"
                     "    sys.stdout.buffer.flush()\n"
                     "    time.sleep(0.05)\n"
                     "' \"%s\"\n",
                     pcm_path);
        std::fclose(f);
        chmod(rec_sh.c_str(), 0755);
    }

    duokbd::VoiceDictator vd;
    duokbd::VoiceConfig vc;
    vc.prewarm_on_start = true;
    vc.trailing_space = false;
    vc.threads = 4;
    vd.setConfig(vc);
    vd.setRecorderOverride(rec_sh, {});
    assert(vd.isReady());

    // 1. Pre-warm asynchronously in background and wait until loaded in RAM
    vd.prewarmAsync();
    const uint64_t warm_deadline = monoNowMsTest() + 30000;
    while (!vd.isModelLoaded() && monoNowMsTest() < warm_deadline)
        usleep(50 * 1000);
    assert(vd.isModelLoaded());

    std::vector<std::string> chunks;
    std::string full_text;
    vd.setOnTextChunk([&](const std::string &chunk) {
        chunks.push_back(chunk);
        full_text += chunk;
    });

    // 2. Start recording -> must jump straight to Recording in 0 ms!
    const uint64_t t0 = monoNowMsTest();
    vd.startRecording(t0);
    assert(vd.state() == duokbd::VoiceState::Recording);

    const uint64_t deadline = t0 + 15000;
    while (monoNowMsTest() < deadline) {
        std::vector<struct pollfd> pfds;
        vd.collectPollFds(pfds);
        if (!pfds.empty()) {
            poll(pfds.data(), static_cast<nfds_t>(pfds.size()), 50);
            vd.handlePollEvents(pfds.data(), pfds.size(), monoNowMsTest());
        } else {
            usleep(20 * 1000);
        }
        vd.onTick(monoNowMsTest());
        if (vd.state() == duokbd::VoiceState::Idle)
            break;
    }

    assert(vd.state() == duokbd::VoiceState::Idle);
    assert(vd.isModelLoaded());
    std::printf("LIVE STREAMING RESULT (%zu chunks, err='%s'): \"%s\"\n",
                chunks.size(), vd.snapshot(monoNowMsTest()).error_text.c_str(), full_text.c_str());
    for (size_t i = 0; i < chunks.size(); ++i)
        std::printf("  chunk[%zu] = \"%s\"\n", i, chunks[i].c_str());
    assert(chunks.size() >= 3); // Proves true incremental word-by-word streaming!
    assert(full_text.find("country") != std::string::npos);

    // 3. Test dynamic prewarm OFF -> immediate RAM unload!
    vc.prewarm_on_start = false;
    vd.setConfig(vc);
    assert(!vd.isModelLoaded());
    std::printf("DYNAMIC PREWARM UNLOAD OK\n");

    unlink(rec_sh.c_str());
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
    testGboardTopBarAndClipboardDrawer();
    testOffscreenRenderSmoke();
    testCustomPrefs();
    testStreamingWordCommitter();
    testLogarithmicRmsMeter();
    testVoiceMicKeyNoBannerJump();
    testVoiceModelDiscoveryAndErrorFlash();
    testLiveVoiceStreamingOptional();
    std::printf("ALL 13 duo-kbd-tests PASSED\n");
    return 0;
}
