#include "engine.h"

#include <algorithm>
#include <cmath>
#include <linux/input-event-codes.h>

namespace duokbd {

namespace {

ModState cycleStickyMod(ModState st) {
    switch (st) {
    case ModState::Off:     return ModState::OneShot;
    case ModState::OneShot: return ModState::Locked;
    case ModState::Locked:  return ModState::Off;
    }
    return ModState::Off;
}

} // namespace

KeyboardEngine::KeyboardEngine(IKeySink &sink, IHaptics &haptics)
    : sink_(sink), haptics_(haptics) {
    metrics_ = computeLayout(layer_, width_, height_, voice_banner_h_);
}

void KeyboardEngine::setSurfaceSize(float w, float h) {
    if (w <= 0.0f || h <= 0.0f)
        return;
    width_ = w;
    height_ = h;
    metrics_ = computeLayout(layer_, width_, height_, voice_banner_h_);
}

void KeyboardEngine::setVoiceBannerHeight(float h) {
    const float clamped = (h > 0.0f) ? h : 0.0f;
    if (std::abs(voice_banner_h_ - clamped) < 0.1f)
        return;
    voice_banner_h_ = clamped;
    metrics_ = computeLayout(layer_, width_, height_, voice_banner_h_);
}

void KeyboardEngine::setLayer(LayerId layer) {
    if (layer_ == layer)
        return;
    if (layer == LayerId::Function && layer_ != LayerId::Function)
        prev_non_fn_layer_ = layer_;
    layer_ = layer;
    metrics_ = computeLayout(layer_, width_, height_, voice_banner_h_);
}

int KeyboardEngine::modIndex(ModMask bit) const {
    switch (bit) {
    case MOD_SHIFT: return 0;
    case MOD_CTRL:  return 1;
    case MOD_ALT:   return 2;
    case MOD_WIN:   return 3;
    default:        return -1;
    }
}

ModState KeyboardEngine::modState(ModMask bit) const {
    const int idx = modIndex(bit);
    return (idx >= 0) ? mod_states_[idx] : ModState::Off;
}

void KeyboardEngine::setModState(ModMask bit, ModState st) {
    const int idx = modIndex(bit);
    if (idx >= 0)
        mod_states_[idx] = st;
}

uint8_t KeyboardEngine::activeExtraMods(bool include_shift) const {
    uint8_t m = MOD_NONE;
    if (include_shift && mod_states_[0] != ModState::Off) m |= MOD_SHIFT;
    if (mod_states_[1] != ModState::Off)                  m |= MOD_CTRL;
    if (mod_states_[2] != ModState::Off)                  m |= MOD_ALT;
    if (mod_states_[3] != ModState::Off)                  m |= MOD_WIN;
    return m;
}

void KeyboardEngine::clearOneShotMods(bool include_shift) {
    // Keep any modifier that is currently physically held by an active finger;
    // it will reset on touch release via mod_used_while_held.
    auto isHeld = [&](ModMask bit) -> bool {
        for (const auto &[id, slot] : touches_) {
            (void)id;
            if (slot.held_mod == bit)
                return true;
        }
        return false;
    };
    const ModMask bits[4] = {MOD_SHIFT, MOD_CTRL, MOD_ALT, MOD_WIN};
    for (int i = 0; i < 4; ++i) {
        if (!include_shift && bits[i] == MOD_SHIFT)
            continue;
        if (mod_states_[i] == ModState::OneShot && !isHeld(bits[i]))
            mod_states_[i] = ModState::Off;
    }
}

void KeyboardEngine::markHeldModifiersUsed() {
    for (auto &[id, slot] : touches_) {
        (void)id;
        if (slot.held_mod != MOD_NONE)
            slot.mod_used_while_held = true;
    }
}

void KeyboardEngine::commitPrimaryKey(const KeyDef &def) {
    const bool apply_shift = !def.primary.bypass_shift;
    const uint8_t mods = activeExtraMods(apply_shift);
    const bool shift = def.primary.need_shift || ((mods & MOD_SHIFT) != 0);
    sink_.emitKey(def.primary.evdev_code, shift, mods & ~MOD_SHIFT);
    haptics_.playLight();
    markHeldModifiersUsed();
    clearOneShotMods(apply_shift);
}

void KeyboardEngine::commitLongPressKey(const KeyDef &def) {
    // Long-press alternates bypass Shift intentionally (per spec).
    const uint8_t mods = activeExtraMods(false);
    sink_.emitKey(def.long_press.evdev_code, def.long_press.need_shift, mods);
    haptics_.playMedium();
    markHeldModifiersUsed();
    clearOneShotMods(false);
}

void KeyboardEngine::setLongPressMs(uint64_t ms) {
    long_press_ms_ = std::clamp<uint64_t>(ms, 150, 800);
}

void KeyboardEngine::armSlotTimers(TouchSlot &slot, const KeyDef &def, float x, uint64_t now_ms) {
    slot.press_ms = now_ms;
    slot.next_long_press_ms = 0;
    slot.next_repeat_ms = 0;
    slot.committed = false;
    slot.long_press_fired = false;
    slot.space_sliding = false;
    slot.start_x = x;
    slot.last_slide_x = x;

    if (def.allow_long_press)
        slot.next_long_press_ms = now_ms + long_press_ms_;

    if (def.repeatable) {
        // Repeatable navigation / erase keys fire immediately on press + 350ms/68ms repeat.
        commitPrimaryKey(def);
        slot.committed = true;
        slot.next_repeat_ms = now_ms + kRepeatDelayMs;
    }
}

bool KeyboardEngine::onTouchDown(int32_t touch_id, float x, float y, uint64_t now_ms) {
    const int idx = hitTestKey(metrics_, x, y);
    if (idx < 0 || idx >= static_cast<int>(metrics_.keys.size()))
        return false;

    const KeyDef &def = *metrics_.keys[idx].def;

    // Fast two-thumb rollover: if another finger is holding an uncommitted primary
    // character key (not a long-press already fired, not Space, not modifier/layer),
    // immediately commit that earlier finger's key before activating the new touch.
    if (def.role == KeyRole::Char || def.role == KeyRole::Space ||
        def.role == KeyRole::Enter || def.role == KeyRole::Utility) {
        for (auto &[other_id, other] : touches_) {
            if (other_id == touch_id || other.committed || other.key_index < 0)
                continue;
            if (other.key_index >= static_cast<int>(metrics_.keys.size()))
                continue;
            const KeyDef &other_def = *metrics_.keys[other.key_index].def;
            if (other_def.role == KeyRole::Char || other_def.role == KeyRole::Enter) {
                commitPrimaryKey(other_def);
                other.committed = true;
                other.next_long_press_ms = 0;
            }
        }
    }

    // Remove any stale slot sharing touch_id
    touches_.erase(touch_id);

    TouchSlot slot;
    slot.id = touch_id;
    slot.key_index = idx;

    switch (def.role) {
    case KeyRole::StickyMod:
        setModState(def.mod_bit, cycleStickyMod(modState(def.mod_bit)));
        slot.held_mod = def.mod_bit;
        slot.committed = true;
        haptics_.playLight();
        break;

    case KeyRole::LayerSwitch:
        haptics_.playLight();
        setLayer(def.target_layer);
        // After switching layout, don't bind touch to the swapped key rect.
        slot.key_index = -1;
        slot.committed = true;
        break;

    case KeyRole::FnToggle:
        haptics_.playLight();
        if (layer_ == LayerId::Function)
            setLayer(prev_non_fn_layer_);
        else
            setLayer(LayerId::Function);
        slot.key_index = -1;
        slot.committed = true;
        break;

    case KeyRole::VibToggle:
        haptics_.setEnabled(!haptics_.isEnabled());
        if (haptics_.isEnabled())
            haptics_.playMedium();
        slot.committed = true;
        break;

    case KeyRole::Combo:
        sink_.emitCombo(def.combo);
        haptics_.playLight();
        markHeldModifiersUsed();
        clearOneShotMods(true);
        slot.committed = true;
        break;

    case KeyRole::VoiceMic:
        haptics_.playLight();
        slot.key_index = -1;
        slot.committed = true;
        if (voice_toggle_cb_) {
            touches_.emplace(touch_id, slot);
            voice_toggle_cb_();
            return true;
        }
        break;

    case KeyRole::Settings:
        haptics_.playLight();
        slot.key_index = -1;
        slot.committed = true;
        if (settings_cb_) {
            touches_.emplace(touch_id, slot);
            settings_cb_();
            return true;
        }
        break;

    case KeyRole::ClipboardToggle:
        haptics_.playLight();
        slot.key_index = -1;
        slot.committed = true;
        if (clipboard_toggle_cb_) {
            touches_.emplace(touch_id, slot);
            clipboard_toggle_cb_();
            return true;
        }
        break;

    case KeyRole::ClipboardPill:
        haptics_.playLight();
        slot.key_index = -1;
        slot.committed = true;
        if (clipboard_pill_cb_) {
            touches_.emplace(touch_id, slot);
            clipboard_pill_cb_();
            return true;
        }
        break;

    case KeyRole::Char:
    case KeyRole::Space:
    case KeyRole::Enter:
    case KeyRole::Utility:
        armSlotTimers(slot, def, x, now_ms);
        break;
    }

    touches_.emplace(touch_id, slot);
    return true;
}

bool KeyboardEngine::onTouchMotion(int32_t touch_id, float x, float y, uint64_t now_ms) {
    auto it = touches_.find(touch_id);
    if (it == touches_.end())
        return false;
    TouchSlot &slot = it->second;
    if (slot.key_index < 0 || slot.key_index >= static_cast<int>(metrics_.keys.size()))
        return false;

    const KeyDef &cur_def = *metrics_.keys[slot.key_index].def;

    // Spacebar cursor sliding takes priority once started on Spacebar.
    if (cur_def.role == KeyRole::Space && space_slide_enabled_) {
        if (!slot.space_sliding) {
            const float total_dx = x - slot.start_x;
            if (std::abs(total_dx) >= kSpaceSlideStepPx) {
                slot.space_sliding = true;
                slot.committed = true;
                const uint8_t mods = activeExtraMods(true);
                const uint16_t arrow = (total_dx > 0.0f) ? KEY_RIGHT : KEY_LEFT;
                sink_.emitKey(arrow, (mods & MOD_SHIFT) != 0, mods & ~MOD_SHIFT);
                haptics_.playLight();
                markHeldModifiersUsed();
                slot.last_slide_x = slot.start_x + (total_dx > 0.0f ? kSpaceSlideStepPx : -kSpaceSlideStepPx);
                // Consume any additional full 18px steps in one jump.
                while (std::abs(x - slot.last_slide_x) >= kSpaceSlideStepPx) {
                    const bool right = (x - slot.last_slide_x) > 0.0f;
                    sink_.emitKey(right ? KEY_RIGHT : KEY_LEFT, (mods & MOD_SHIFT) != 0, mods & ~MOD_SHIFT);
                    haptics_.playLight();
                    slot.last_slide_x += right ? kSpaceSlideStepPx : -kSpaceSlideStepPx;
                }
                return true;
            }
            return false;
        }

        bool emitted = false;
        const uint8_t mods = activeExtraMods(true);
        while (std::abs(x - slot.last_slide_x) >= kSpaceSlideStepPx) {
            const bool right = (x - slot.last_slide_x) > 0.0f;
            sink_.emitKey(right ? KEY_RIGHT : KEY_LEFT, (mods & MOD_SHIFT) != 0, mods & ~MOD_SHIFT);
            haptics_.playLight();
            markHeldModifiersUsed();
            slot.last_slide_x += right ? kSpaceSlideStepPx : -kSpaceSlideStepPx;
            emitted = true;
        }
        return emitted;
    }

    // Do not slide off a key that has already long-pressed, is a modifier, or is repeating.
    if (slot.long_press_fired || slot.committed || cur_def.repeatable || slot.held_mod != MOD_NONE)
        return false;

    const int new_idx = hitTestKey(metrics_, x, y);
    if (new_idx == slot.key_index)
        return false;

    if (new_idx < 0 || new_idx >= static_cast<int>(metrics_.keys.size())) {
        slot.key_index = -1;
        slot.next_long_press_ms = 0;
        return true;
    }

    const KeyDef &new_def = *metrics_.keys[new_idx].def;
    if (new_def.role == KeyRole::Char || new_def.role == KeyRole::Space ||
        new_def.role == KeyRole::Enter || new_def.role == KeyRole::Utility) {
        slot.key_index = new_idx;
        armSlotTimers(slot, new_def, x, now_ms);
        return true;
    }
    return false;
}

bool KeyboardEngine::onTouchUp(int32_t touch_id, uint64_t now_ms) {
    (void)now_ms;
    auto it = touches_.find(touch_id);
    if (it == touches_.end())
        return false;

    TouchSlot slot = it->second;
    touches_.erase(it);

    if (slot.held_mod != MOD_NONE) {
        // If another finger used this modifier while held as a chord, reset to Off on lift.
        if (slot.mod_used_while_held && modState(slot.held_mod) != ModState::Locked)
            setModState(slot.held_mod, ModState::Off);
        return true;
    }

    if (slot.key_index >= 0 && slot.key_index < static_cast<int>(metrics_.keys.size())) {
        const KeyDef &def = *metrics_.keys[slot.key_index].def;
        if (!slot.committed && !slot.long_press_fired && !slot.space_sliding) {
            if (def.role == KeyRole::Char || def.role == KeyRole::Space ||
                def.role == KeyRole::Enter || def.role == KeyRole::Utility) {
                commitPrimaryKey(def);
            }
        }
    }
    return true;
}

bool KeyboardEngine::onTouchCancel(int32_t touch_id) {
    return touches_.erase(touch_id) > 0;
}

bool KeyboardEngine::onTick(uint64_t now_ms) {
    bool dirty = false;
    for (auto &[id, slot] : touches_) {
        (void)id;
        if (slot.key_index < 0 || slot.key_index >= static_cast<int>(metrics_.keys.size()))
            continue;
        const KeyDef &def = *metrics_.keys[slot.key_index].def;

        if (!slot.committed && !slot.long_press_fired &&
            slot.next_long_press_ms > 0 && now_ms >= slot.next_long_press_ms) {
            commitLongPressKey(def);
            slot.long_press_fired = true;
            slot.committed = true;
            slot.next_long_press_ms = 0;
            dirty = true;
        }

        if (def.repeatable && slot.next_repeat_ms > 0 && now_ms >= slot.next_repeat_ms) {
            const uint8_t mods = activeExtraMods(!def.primary.bypass_shift);
            const bool shift = def.primary.need_shift || ((mods & MOD_SHIFT) != 0);
            sink_.emitKey(def.primary.evdev_code, shift, mods & ~MOD_SHIFT);
            haptics_.playLight();
            slot.next_repeat_ms = now_ms + kRepeatIntervalMs;
            dirty = true;
        }
    }
    return dirty;
}

uint64_t KeyboardEngine::nextDeadlineMs() const {
    uint64_t earliest = 0;
    auto consider = [&](uint64_t t) {
        if (t > 0 && (earliest == 0 || t < earliest))
            earliest = t;
    };
    for (const auto &[id, slot] : touches_) {
        (void)id;
        consider(slot.next_long_press_ms);
        consider(slot.next_repeat_ms);
    }
    return earliest;
}

bool KeyboardEngine::resetForHide() {
    if (touches_.empty())
        return false;
    touches_.clear();
    return true;
}

bool KeyboardEngine::isKeyPressed(int key_index) const {
    for (const auto &[id, slot] : touches_) {
        (void)id;
        if (slot.key_index == key_index)
            return true;
    }
    return false;
}

bool KeyboardEngine::isSpaceSliding() const {
    for (const auto &[id, slot] : touches_) {
        (void)id;
        if (slot.space_sliding)
            return true;
    }
    return false;
}

std::vector<PreviewBubble> KeyboardEngine::activePreviews() const {
    std::vector<PreviewBubble> out;
    if (!preview_enabled_)
        return out;
    for (const auto &[id, slot] : touches_) {
        (void)id;
        if (slot.key_index < 0 || slot.key_index >= static_cast<int>(metrics_.keys.size()))
            continue;
        const KeyRect &kr = metrics_.keys[slot.key_index];
        const KeyDef &def = *kr.def;
        if (!def.allow_preview || slot.space_sliding)
            continue;
        PreviewBubble b;
        b.key_index = kr.index;
        b.key_x = kr.x;
        b.key_y = kr.y;
        b.key_w = kr.w;
        b.key_h = kr.h;
        b.is_long_press = slot.long_press_fired;
        b.glyph = slot.long_press_fired ? def.hint_label : displayLabelForKey(def);
        out.push_back(std::move(b));
    }
    return out;
}

const char *KeyboardEngine::displayLabelForKey(const KeyDef &k) const {
    if (k.role == KeyRole::StickyMod && k.mod_bit == MOD_SHIFT &&
        modState(MOD_SHIFT) == ModState::Locked) {
        return "\xE2\x87\xAA"; // ⇪
    }
    if (k.role == KeyRole::Char && isShiftActive() &&
        k.shift_label && k.shift_label[0] != '\0' && !k.primary.bypass_shift) {
        return k.shift_label;
    }
    return k.label;
}

} // namespace duokbd
