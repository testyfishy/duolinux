#include "clipboard.h"
#include "engine.h"
#include "haptics.h"
#include "input_emitter.h"
#include "layout.h"
#include "renderer.h"
#include "voice.h"

#include "fractional-scale-v1-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "virtual-keyboard-unstable-v1-client-protocol.h"
#define namespace wl_namespace
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#undef namespace
#include "xdg-shell-client-protocol.h"

#include <cairo/cairo.h>
#include <wayland-client.h>

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string>
#include <strings.h>
#include <sys/mman.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {

uint64_t monotonicNowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

int createShmFile(size_t size) {
    int fd = memfd_create("duo-kbd-shm", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    if (ftruncate(fd, static_cast<off_t>(size)) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

struct OutputInfo {
    uint32_t global_name = 0;
    std::string name;
    int32_t scale = 1;
    wl_output *wl_out = nullptr;
};

struct BufferSlot {
    wl_buffer *buf = nullptr;
    void *data = nullptr;
    size_t size = 0;
    uint32_t px_w = 0;
    uint32_t px_h = 0;
    bool busy = false;
};

struct SurfaceState {
    static constexpr int kSlotCount = 3;
    wl_surface *surf = nullptr;
    wp_viewport *viewport = nullptr;
    wp_fractional_scale_v1 *frac_scale = nullptr;
    wl_callback *frame_cb = nullptr;
    bool frame_pending = false;
    BufferSlot slots[kSlotCount]{};
};

void destroyBufferSlot(BufferSlot &s) {
    if (s.buf) {
        wl_buffer_destroy(s.buf);
        s.buf = nullptr;
    }
    if (s.data && s.data != MAP_FAILED) {
        munmap(s.data, s.size);
        s.data = nullptr;
    }
    s.size = 0;
    s.px_w = 0;
    s.px_h = 0;
    s.busy = false;
}

void destroySurfaceSlots(SurfaceState &st) {
    if (st.frame_cb) {
        wl_callback_destroy(st.frame_cb);
        st.frame_cb = nullptr;
    }
    st.frame_pending = false;
    for (int i = 0; i < SurfaceState::kSlotCount; ++i)
        destroyBufferSlot(st.slots[i]);
}

const wl_buffer_listener kBufferListener = {
    [](void *data, wl_buffer *) {
        auto *slot = static_cast<BufferSlot *>(data);
        slot->busy = false;
    },
};

BufferSlot *acquireBuffer(wl_shm *shm, SurfaceState &st, uint32_t px_w, uint32_t px_h) {
    if (!shm || px_w == 0 || px_h == 0)
        return nullptr;

    BufferSlot *chosen = nullptr;
    for (int i = 0; i < SurfaceState::kSlotCount; ++i) {
        if (!st.slots[i].busy) {
            chosen = &st.slots[i];
            break;
        }
    }
    // NEVER overwrite a busy SHM buffer that KWin is actively compositing (zero flicker!).
    if (!chosen)
        return nullptr;

    const uint32_t stride = px_w * 4;
    const size_t size = static_cast<size_t>(stride) * px_h;

    if (!chosen->buf || chosen->px_w != px_w || chosen->px_h != px_h || chosen->size != size) {
        destroyBufferSlot(*chosen);
        int fd = createShmFile(size);
        if (fd < 0)
            return nullptr;
        void *mem = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (mem == MAP_FAILED) {
            close(fd);
            return nullptr;
        }
        wl_shm_pool *pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
        wl_buffer *buf = wl_shm_pool_create_buffer(
            pool, 0, static_cast<int32_t>(px_w), static_cast<int32_t>(px_h),
            static_cast<int32_t>(stride), WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        close(fd);
        if (!buf) {
            munmap(mem, size);
            return nullptr;
        }
        wl_buffer_add_listener(buf, &kBufferListener, chosen);
        chosen->buf = buf;
        chosen->data = mem;
        chosen->size = size;
        chosen->px_w = px_w;
        chosen->px_h = px_h;
        chosen->busy = false;
    }
    return chosen;
}

struct AppState {
    wl_display *display = nullptr;
    wl_compositor *compositor = nullptr;
    wl_shm *shm = nullptr;
    wl_seat *seat = nullptr;
    wl_pointer *pointer = nullptr;
    wl_touch *touch = nullptr;
    wl_region *empty_region = nullptr;
    zwlr_layer_shell_v1 *layer_shell = nullptr;
    zwlr_layer_surface_v1 *layer_surface = nullptr;
    xdg_wm_base *wm_base = nullptr;
    wp_fractional_scale_manager_v1 *frac_mgr = nullptr;
    wp_viewporter *viewporter = nullptr;
    zwp_virtual_keyboard_manager_v1 *vkbd_mgr = nullptr;

    xdg_surface *popup_xdg_surf = nullptr;
    xdg_popup *popup_xdg_popup = nullptr;
    xdg_positioner *popup_pos = nullptr;
    bool popup_configured = false;
    bool popup_had_content = false;

    SurfaceState main_surf;
    SurfaceState popup_surf;

    std::deque<OutputInfo> outputs;
    OutputInfo *current_output = nullptr;
    std::string requested_output_name;

    bool running = true;
    bool hidden = false;
    bool main_configured = false;
    bool dirty_main = false;
    bool dirty_popup = false;
    bool debug = false;

    uint32_t requested_height = 420;
    uint32_t target_height = 420;
    uint32_t logical_w = 800;
    uint32_t logical_h = 420;
    double preferred_scale = 1.0;
    double fractional_scale = 0.0;

    bool pointer_pressed = false;
    double pointer_x = -1.0;
    double pointer_y = -1.0;

    int timer_fd = -1;

    duokbd::SystemKeyEmitter emitter;
    duokbd::EvdevHaptics haptics;
    duokbd::KeyboardEngine *engine = nullptr;
    duokbd::KeyboardRenderer renderer;
    duokbd::VoiceDictator voice;
    duokbd::ClipboardManager clipboard;
};

double effectiveScale(const AppState &app) {
    if (app.fractional_scale > 0.1)
        return app.fractional_scale;
    if (app.preferred_scale > 0.1)
        return app.preferred_scale;
    return 1.0;
}

void updateTimerFd(AppState &app) {
    if (app.timer_fd < 0 || !app.engine)
        return;
    const uint64_t t_eng = app.engine->nextDeadlineMs();
    const uint64_t t_voice = app.voice.nextDeadlineMs();
    uint64_t next_ms = 0;
    if (t_eng > 0 && t_voice > 0)
        next_ms = std::min(t_eng, t_voice);
    else
        next_ms = (t_eng > 0) ? t_eng : t_voice;
    struct itimerspec its{};
    if (next_ms > 0) {
        its.it_value.tv_sec = static_cast<time_t>(next_ms / 1000ULL);
        its.it_value.tv_nsec = static_cast<long>((next_ms % 1000ULL) * 1000000ULL);
        timerfd_settime(app.timer_fd, TFD_TIMER_ABSTIME, &its, nullptr);
    } else {
        timerfd_settime(app.timer_fd, 0, &its, nullptr);
    }
}

void renderAndCommit(AppState &app, bool bypass_frame_pace = false);

const wl_callback_listener kMainFrameListener = {
    [](void *data, wl_callback *cb, uint32_t) {
        auto *a = static_cast<AppState *>(data);
        if (a->main_surf.frame_cb == cb)
            a->main_surf.frame_cb = nullptr;
        wl_callback_destroy(cb);
        a->main_surf.frame_pending = false;
        if (a->dirty_main || a->dirty_popup)
            renderAndCommit(*a, false);
    },
};

void renderAndCommit(AppState &app, bool bypass_frame_pace) {
    if (app.hidden || !app.main_configured || !app.main_surf.surf || !app.engine)
        return;

    const double scale = effectiveScale(app);
    const bool use_popup = (app.popup_surf.surf && app.popup_configured);

    if (app.dirty_main && (bypass_frame_pace || !app.main_surf.frame_pending)) {
        const uint32_t px_w = static_cast<uint32_t>(std::ceil(app.logical_w * scale));
        const uint32_t px_h = static_cast<uint32_t>(std::ceil(app.logical_h * scale));
        BufferSlot *slot = acquireBuffer(app.shm, app.main_surf, px_w, px_h);
        if (slot) {
            if (app.viewporter && app.main_surf.viewport) {
                wp_viewport_set_destination(app.main_surf.viewport,
                                            static_cast<int32_t>(app.logical_w),
                                            static_cast<int32_t>(app.logical_h));
            } else {
                wl_surface_set_buffer_scale(app.main_surf.surf,
                                            static_cast<int32_t>(std::lround(scale)));
            }
            cairo_surface_t *cs = cairo_image_surface_create_for_data(
                static_cast<unsigned char *>(slot->data), CAIRO_FORMAT_ARGB32,
                static_cast<int>(px_w), static_cast<int>(px_h), static_cast<int>(px_w * 4));
            cairo_t *cr = cairo_create(cs);
            cairo_scale(cr, scale, scale);
            const duokbd::VoiceUiSnapshot vsnap = app.voice.snapshot(monotonicNowMs());
            const duokbd::ClipboardSnapshot csnap = app.clipboard.snapshot();
            app.renderer.renderMain(cr, static_cast<float>(app.logical_w),
                                    static_cast<float>(app.logical_h), *app.engine,
                                    !use_popup, &vsnap, &csnap);
            cairo_destroy(cr);
            cairo_surface_destroy(cs);

            slot->busy = true;
            wl_surface_attach(app.main_surf.surf, slot->buf, 0, 0);
            wl_surface_damage_buffer(app.main_surf.surf, 0, 0,
                                     static_cast<int32_t>(px_w), static_cast<int32_t>(px_h));
            if (app.main_surf.frame_cb) {
                wl_callback_destroy(app.main_surf.frame_cb);
                app.main_surf.frame_cb = nullptr;
            }
            app.main_surf.frame_cb = wl_surface_frame(app.main_surf.surf);
            wl_callback_add_listener(app.main_surf.frame_cb, &kMainFrameListener, &app);
            app.main_surf.frame_pending = true;
            wl_surface_commit(app.main_surf.surf);
            app.dirty_main = false;
        }
    }

    if (app.dirty_popup && use_popup) {
        const auto previews = app.engine->activePreviews();
        if (!previews.empty() || app.popup_had_content) {
            const float headroom = duokbd::KeyboardRenderer::kBubbleHeadroomPx;
            const uint32_t pop_log_h = app.logical_h + static_cast<uint32_t>(headroom);
            const uint32_t px_w = static_cast<uint32_t>(std::ceil(app.logical_w * scale));
            const uint32_t px_h = static_cast<uint32_t>(std::ceil(pop_log_h * scale));
            BufferSlot *slot = acquireBuffer(app.shm, app.popup_surf, px_w, px_h);
            if (slot) {
                if (app.viewporter && app.popup_surf.viewport) {
                    wp_viewport_set_destination(app.popup_surf.viewport,
                                                static_cast<int32_t>(app.logical_w),
                                                static_cast<int32_t>(pop_log_h));
                } else {
                    wl_surface_set_buffer_scale(app.popup_surf.surf,
                                                static_cast<int32_t>(std::lround(scale)));
                }
                cairo_surface_t *cs = cairo_image_surface_create_for_data(
                    static_cast<unsigned char *>(slot->data), CAIRO_FORMAT_ARGB32,
                    static_cast<int>(px_w), static_cast<int>(px_h), static_cast<int>(px_w * 4));
                cairo_t *cr = cairo_create(cs);
                cairo_scale(cr, scale, scale);
                app.renderer.renderPopup(cr, static_cast<float>(app.logical_w),
                                         static_cast<float>(pop_log_h), headroom, *app.engine);
                cairo_destroy(cr);
                cairo_surface_destroy(cs);

                slot->busy = true;
                wl_surface_attach(app.popup_surf.surf, slot->buf, 0, 0);
                wl_surface_damage_buffer(app.popup_surf.surf, 0, 0,
                                         static_cast<int32_t>(px_w), static_cast<int32_t>(px_h));
                wl_surface_commit(app.popup_surf.surf);
                app.popup_had_content = !previews.empty();
            }
        }
        app.dirty_popup = false;
    }
}

void destroyPopup(AppState &app) {
    if (app.popup_surf.frac_scale) {
        wp_fractional_scale_v1_destroy(app.popup_surf.frac_scale);
        app.popup_surf.frac_scale = nullptr;
    }
    if (app.popup_surf.viewport) {
        wp_viewport_destroy(app.popup_surf.viewport);
        app.popup_surf.viewport = nullptr;
    }
    if (app.popup_xdg_popup) {
        xdg_popup_destroy(app.popup_xdg_popup);
        app.popup_xdg_popup = nullptr;
    }
    if (app.popup_xdg_surf) {
        xdg_surface_destroy(app.popup_xdg_surf);
        app.popup_xdg_surf = nullptr;
    }
    if (app.popup_surf.surf) {
        wl_surface_destroy(app.popup_surf.surf);
        app.popup_surf.surf = nullptr;
    }
    destroySurfaceSlots(app.popup_surf);
    app.popup_configured = false;
    app.popup_had_content = false;
}

void createPopup(AppState &app, uint32_t w, uint32_t h) {
    destroyPopup(app);
    if (!app.wm_base || !app.layer_surface || !app.popup_pos)
        return;

    const int32_t headroom = static_cast<int32_t>(duokbd::KeyboardRenderer::kBubbleHeadroomPx);
    const int32_t pop_h = static_cast<int32_t>(h) + headroom;

    app.popup_surf.surf = wl_compositor_create_surface(app.compositor);
    wl_surface_set_input_region(app.popup_surf.surf, app.empty_region);

    xdg_positioner_set_size(app.popup_pos, static_cast<int32_t>(w), pop_h);
    xdg_positioner_set_anchor_rect(app.popup_pos, 0, -headroom,
                                   static_cast<int32_t>(w), pop_h);
    xdg_positioner_set_anchor(app.popup_pos, XDG_POSITIONER_ANCHOR_TOP_LEFT);
    xdg_positioner_set_gravity(app.popup_pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
    xdg_positioner_set_constraint_adjustment(
        app.popup_pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_NONE);

    app.popup_xdg_surf = xdg_wm_base_get_xdg_surface(app.wm_base, app.popup_surf.surf);
    static const xdg_surface_listener kPopupSurfListener = {
        [](void *d, xdg_surface *s, uint32_t serial) {
            auto *a = static_cast<AppState *>(d);
            xdg_surface_ack_configure(s, serial);
            a->popup_configured = true;
        },
    };
    xdg_surface_add_listener(app.popup_xdg_surf, &kPopupSurfListener, &app);

    app.popup_xdg_popup = xdg_surface_get_popup(app.popup_xdg_surf, nullptr, app.popup_pos);
    static const xdg_popup_listener kPopupListener = {
        [](void *, xdg_popup *, int32_t, int32_t, int32_t, int32_t) {},
        [](void *d, xdg_popup *) {
            auto *a = static_cast<AppState *>(d);
            a->popup_configured = false;
        },
        [](void *, xdg_popup *, uint32_t) {}, // repositioned
    };
    xdg_popup_add_listener(app.popup_xdg_popup, &kPopupListener, &app);
    zwlr_layer_surface_v1_get_popup(app.layer_surface, app.popup_xdg_popup);

    if (app.viewporter) {
        app.popup_surf.viewport = wp_viewporter_get_viewport(app.viewporter, app.popup_surf.surf);
    }
    wl_surface_commit(app.popup_surf.surf);
}

void hideKeyboard(AppState &app) {
    if (app.hidden && !app.layer_surface)
        return;

    app.voice.cancel(monotonicNowMs());
    if (app.engine) {
        app.engine->setVoiceBannerHeight(0.0f);
        app.engine->resetForHide();
    }
    app.target_height = std::min<uint32_t>(app.requested_height, 580u);
    app.pointer_pressed = false;
    updateTimerFd(app);

    destroyPopup(app);

    if (app.main_surf.frac_scale) {
        wp_fractional_scale_v1_destroy(app.main_surf.frac_scale);
        app.main_surf.frac_scale = nullptr;
    }
    if (app.main_surf.viewport) {
        wp_viewport_destroy(app.main_surf.viewport);
        app.main_surf.viewport = nullptr;
    }
    if (app.layer_surface) {
        zwlr_layer_surface_v1_destroy(app.layer_surface);
        app.layer_surface = nullptr;
    }
    if (app.main_surf.surf) {
        wl_surface_destroy(app.main_surf.surf);
        app.main_surf.surf = nullptr;
    }
    destroySurfaceSlots(app.main_surf);
    app.main_configured = false;
    app.hidden = true;
}

OutputInfo *resolveTargetOutput(AppState &app) {
    if (!app.requested_output_name.empty()) {
        for (int tries = 0; tries < 20; ++tries) {
            for (auto &o : app.outputs) {
                if (o.name == app.requested_output_name)
                    return &o;
            }
            wl_display_roundtrip(app.display);
        }
    }
    return app.current_output ? app.current_output
                              : (app.outputs.empty() ? nullptr : &app.outputs[0]);
}

void showKeyboard(AppState &app) {
    if (!app.hidden && app.layer_surface)
        return;

    app.hidden = false;
    app.main_configured = false;

    app.main_surf.surf = wl_compositor_create_surface(app.compositor);

    static const wl_surface_listener kSurfListener = {
        [](void *d, wl_surface *, wl_output *out) {
            auto *a = static_cast<AppState *>(d);
            for (auto &o : a->outputs) {
                if (o.wl_out == out) {
                    a->current_output = &o;
                    a->preferred_scale = static_cast<double>(o.scale);
                    a->dirty_main = true;
                    break;
                }
            }
        },
        [](void *, wl_surface *, wl_output *) {},
        [](void *, wl_surface *, int32_t) {},  // preferred_buffer_scale
        [](void *, wl_surface *, uint32_t) {}, // preferred_buffer_transform
    };
    wl_surface_add_listener(app.main_surf.surf, &kSurfListener, &app);

    if (app.frac_mgr && app.viewporter) {
        app.main_surf.frac_scale =
            wp_fractional_scale_manager_v1_get_fractional_scale(app.frac_mgr, app.main_surf.surf);
        static const wp_fractional_scale_v1_listener kFracListener = {
            [](void *d, wp_fractional_scale_v1 *, uint32_t scale120) {
                auto *a = static_cast<AppState *>(d);
                const double ns = static_cast<double>(scale120) / 120.0;
                if (std::abs(ns - a->fractional_scale) > 0.001) {
                    a->fractional_scale = ns;
                    a->dirty_main = true;
                    if (a->main_configured)
                        renderAndCommit(*a);
                }
            },
        };
        wp_fractional_scale_v1_add_listener(app.main_surf.frac_scale, &kFracListener, &app);
        app.main_surf.viewport = wp_viewporter_get_viewport(app.viewporter, app.main_surf.surf);
    }

    OutputInfo *target_out = resolveTargetOutput(app);
    wl_output *wl_out = target_out ? target_out->wl_out : nullptr;
    if (target_out && target_out->scale > 0)
        app.preferred_scale = static_cast<double>(target_out->scale);

    app.layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        app.layer_shell, app.main_surf.surf, wl_out, ZWLR_LAYER_SHELL_V1_LAYER_TOP, "duo-kbd");

    static const zwlr_layer_surface_v1_listener kLayerListener = {
        [](void *d, zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
            auto *a = static_cast<AppState *>(d);
            zwlr_layer_surface_v1_ack_configure(ls, serial);
            const bool size_changed = (a->logical_w != w || a->logical_h != h);
            if (w > 0) a->logical_w = w;
            if (h > 0) a->logical_h = h;
            if (a->engine)
                a->engine->setSurfaceSize(static_cast<float>(a->logical_w),
                                          static_cast<float>(a->logical_h));
            if (size_changed || !a->main_configured)
                createPopup(*a, a->logical_w, a->logical_h);
            a->main_configured = true;
            a->dirty_main = true;
            renderAndCommit(*a, true);
        },
        [](void *d, zwlr_layer_surface_v1 *) {
            auto *a = static_cast<AppState *>(d);
            hideKeyboard(*a);
        },
    };
    zwlr_layer_surface_v1_add_listener(app.layer_surface, &kLayerListener, &app);

    app.target_height = std::min<uint32_t>(app.requested_height, 580u);
    const uint32_t anchor = ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                            ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                            ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
    zwlr_layer_surface_v1_set_size(app.layer_surface, 0, app.target_height);
    zwlr_layer_surface_v1_set_anchor(app.layer_surface, anchor);
    zwlr_layer_surface_v1_set_exclusive_zone(app.layer_surface,
                                             static_cast<int32_t>(app.target_height));
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        app.layer_surface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);

    wl_surface_commit(app.main_surf.surf);
    wl_display_flush(app.display);
}

void triggerRedraw(AppState &app) {
    app.dirty_main = true;
    app.dirty_popup = true;
    updateTimerFd(app);
    renderAndCommit(app, false);
}

std::string readStringPrefFile(const std::string &path) {
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f)
        return {};
    char buf[512]{};
    std::string res;
    if (std::fgets(buf, sizeof(buf), f)) {
        res = buf;
        while (!res.empty() && (res.back() == '\n' || res.back() == '\r' || res.back() == ' '))
            res.pop_back();
    }
    std::fclose(f);
    return res;
}

bool readBoolPrefFile(const std::string &path, bool default_val) {
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f)
        return default_val;
    char buf[32]{};
    bool res = default_val;
    if (std::fgets(buf, sizeof(buf), f)) {
        if (buf[0] == '0' || !strncasecmp(buf, "off", 3) || !strncasecmp(buf, "false", 5))
            res = false;
        else if (buf[0] == '1' || !strncasecmp(buf, "on", 2) || !strncasecmp(buf, "true", 4))
            res = true;
    }
    std::fclose(f);
    return res;
}

uint64_t readIntPrefFile(const std::string &path, uint64_t default_val) {
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f)
        return default_val;
    char buf[32]{};
    uint64_t res = default_val;
    if (std::fgets(buf, sizeof(buf), f)) {
        const long v = std::strtol(buf, nullptr, 10);
        if (v > 0)
            res = static_cast<uint64_t>(v);
    }
    std::fclose(f);
    return res;
}

void loadUserPrefs(AppState &app) {
    app.haptics.reloadPreference();
    if (!app.engine)
        return;
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        return;
    const std::string base = std::string(home) + "/.config/duo/";
    app.engine->setLongPressMs(
        readIntPrefFile(base + "kbd-longpress-ms", duokbd::KeyboardEngine::kLongPressMs));
    app.engine->setPreviewEnabled(readBoolPrefFile(base + "kbd-preview", true));
    app.engine->setSpaceSlideEnabled(readBoolPrefFile(base + "kbd-space-slide", true));

    duokbd::VoiceConfig vc = app.voice.config();
    vc.model_dir_override = readStringPrefFile(base + "kbd-voice-model-dir");
    if (vc.model_dir_override == "auto")
        vc.model_dir_override.clear();
    vc.trailing_space = readBoolPrefFile(base + "kbd-voice-trailing-space", false);
    vc.prewarm_on_start = readBoolPrefFile(base + "kbd-voice-prewarm", true);
    app.voice.setConfig(vc);

    if (app.debug) {
        std::fprintf(stderr,
                     "duo-kbd: prefs reloaded (haptics=%d, lp=%llu ms, preview=%d, slide=%d, voice_ready=%d, trail_sp=%d)\n",
                     app.haptics.isEnabled() ? 1 : 0,
                     static_cast<unsigned long long>(app.engine->longPressMs()),
                     app.engine->previewEnabled() ? 1 : 0,
                     app.engine->spaceSlideEnabled() ? 1 : 0,
                     app.voice.isReady() ? 1 : 0,
                     app.voice.config().trailing_space ? 1 : 0);
    }
}

void launchKeyboardSettings() {
    const pid_t pid = ::fork();
    if (pid == 0) {
        if (::fork() == 0) {
            sigset_t empty;
            sigemptyset(&empty);
            sigprocmask(SIG_SETMASK, &empty, nullptr);
            ::setsid();
            ::execl("/usr/local/bin/duo-controller", "duo-controller",
                    "--page", "keyboard", static_cast<char *>(nullptr));
            _exit(127);
        }
        _exit(0);
    }
    if (pid > 0)
        ::waitpid(pid, nullptr, 0);
}

bool handleClipboardDrawerTap(AppState &app, float tx, float ty) {
    if (!app.engine || !app.engine->clipboardOpen())
        return false;
    const auto &m = app.engine->layout();
    if (ty <= m.top_strip_bottom)
        return false;
    const duokbd::ClipboardSnapshot snap = app.clipboard.snapshot();
    const auto hit = duokbd::KeyboardRenderer::hitTestClipboardDrawer(
        static_cast<float>(app.logical_w), static_cast<float>(app.logical_h),
        m.top_strip_bottom, snap, tx, ty);
    switch (hit.action) {
    case duokbd::ClipAction::None:
        return true; // Consume taps inside drawer area
    case duokbd::ClipAction::CloseDrawer:
        app.haptics.playLight();
        app.engine->setClipboardOpen(false);
        return true;
    case duokbd::ClipAction::ClearAll:
        app.haptics.playMedium();
        app.clipboard.clearUnpinned();
        return true;
    case duokbd::ClipAction::PrevPage:
        app.haptics.playLight();
        app.clipboard.setPage(snap.page - 1);
        return true;
    case duokbd::ClipAction::NextPage:
        app.haptics.playLight();
        app.clipboard.setPage(snap.page + 1);
        return true;
    case duokbd::ClipAction::TogglePin:
        app.haptics.playLight();
        app.clipboard.togglePin(hit.item_index);
        return true;
    case duokbd::ClipAction::DeleteItem:
        app.haptics.playMedium();
        app.clipboard.removeItem(hit.item_index);
        return true;
    case duokbd::ClipAction::PasteItem:
        if (hit.item_index < snap.items.size()) {
            const std::string text = snap.items[hit.item_index].text;
            app.haptics.playLight();
            if (text != app.clipboard.latestText())
                app.clipboard.copyToSystemClipboard(text);
            app.emitter.emitCombo(duokbd::KeyCombo{duokbd::MOD_CTRL, false, 47 /* KEY_V */});
            app.engine->setClipboardOpen(false);
        }
        return true;
    case duokbd::ClipAction::TypeItem:
        if (hit.item_index < snap.items.size()) {
            const std::string text = snap.items[hit.item_index].text;
            app.haptics.playLight();
            app.emitter.emitText(text);
            app.engine->setClipboardOpen(false);
        }
        return true;
    }
    return true;
}

// Wayland seat listeners
const wl_touch_listener kTouchListener = {
    [](void *d, wl_touch *, uint32_t, uint32_t, wl_surface *surf,
       int32_t id, wl_fixed_t fx, wl_fixed_t fy) {
        auto *a = static_cast<AppState *>(d);
        if (!a->main_configured || surf != a->main_surf.surf)
            return;
        const float tx = static_cast<float>(wl_fixed_to_double(fx));
        const float ty = static_cast<float>(wl_fixed_to_double(fy));
        if (handleClipboardDrawerTap(*a, tx, ty)) {
            triggerRedraw(*a);
            return;
        }
        if (a->engine->onTouchDown(id, tx, ty, monotonicNowMs())) {
            triggerRedraw(*a);
        }
    },
    [](void *d, wl_touch *, uint32_t, uint32_t, int32_t id) {
        auto *a = static_cast<AppState *>(d);
        if (!a->main_configured)
            return;
        if (a->engine->onTouchUp(id, monotonicNowMs()))
            triggerRedraw(*a);
    },
    [](void *d, wl_touch *, uint32_t, int32_t id, wl_fixed_t fx, wl_fixed_t fy) {
        auto *a = static_cast<AppState *>(d);
        if (!a->main_configured)
            return;
        if (a->engine->onTouchMotion(id, static_cast<float>(wl_fixed_to_double(fx)),
                                     static_cast<float>(wl_fixed_to_double(fy)),
                                     monotonicNowMs())) {
            triggerRedraw(*a);
        }
    },
    [](void *, wl_touch *) {},
    [](void *d, wl_touch *) {
        auto *a = static_cast<AppState *>(d);
        if (a->engine && a->engine->resetForHide())
            triggerRedraw(*a);
    },
    [](void *, wl_touch *, int32_t, wl_fixed_t, wl_fixed_t) {},
    [](void *, wl_touch *, int32_t, wl_fixed_t) {},
};

const wl_pointer_listener kPointerListener = {
    [](void *, wl_pointer *, uint32_t, wl_surface *, wl_fixed_t, wl_fixed_t) {},
    [](void *d, wl_pointer *, uint32_t, wl_surface *) {
        auto *a = static_cast<AppState *>(d);
        a->pointer_x = -1.0;
        a->pointer_y = -1.0;
    },
    [](void *d, wl_pointer *, uint32_t, wl_fixed_t fx, wl_fixed_t fy) {
        auto *a = static_cast<AppState *>(d);
        a->pointer_x = wl_fixed_to_double(fx);
        a->pointer_y = wl_fixed_to_double(fy);
        if (a->main_configured && a->pointer_pressed) {
            if (a->engine->onTouchMotion(-1, static_cast<float>(a->pointer_x),
                                         static_cast<float>(a->pointer_y),
                                         monotonicNowMs())) {
                triggerRedraw(*a);
            }
        }
    },
    [](void *d, wl_pointer *, uint32_t, uint32_t, uint32_t button, uint32_t state) {
        auto *a = static_cast<AppState *>(d);
        if (!a->main_configured || button != 0x110 /* BTN_LEFT */)
            return;
        if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
            a->pointer_pressed = true;
            if (a->pointer_x >= 0.0 && a->pointer_y >= 0.0) {
                const float px = static_cast<float>(a->pointer_x);
                const float py = static_cast<float>(a->pointer_y);
                if (handleClipboardDrawerTap(*a, px, py)) {
                    triggerRedraw(*a);
                    return;
                }
                if (a->engine->onTouchDown(-1, px, py, monotonicNowMs())) {
                    triggerRedraw(*a);
                }
            }
        } else {
            a->pointer_pressed = false;
            if (a->engine->onTouchUp(-1, monotonicNowMs()))
                triggerRedraw(*a);
        }
    },
    [](void *, wl_pointer *, uint32_t, uint32_t, wl_fixed_t) {},
    [](void *, wl_pointer *) {},                          // frame
    [](void *, wl_pointer *, uint32_t) {},                // axis_source
    [](void *, wl_pointer *, uint32_t, uint32_t) {},      // axis_stop
    [](void *, wl_pointer *, uint32_t, int32_t) {},       // axis_discrete
    [](void *, wl_pointer *, uint32_t, int32_t) {},       // axis_value120
    [](void *, wl_pointer *, uint32_t, uint32_t) {},      // axis_relative_direction
};

void usage(const char *prog) {
    std::fprintf(stderr,
                 "usage: %s [--output NAME] [-H height] [--hidden] [--debug] [--dump-png DIR]\n",
                 prog);
}

} // namespace

int main(int argc, char **argv) {
    AppState app;
    std::string dump_png_dir;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!std::strcmp(arg, "-h") || !std::strcmp(arg, "--help")) {
            usage(argv[0]);
            return 0;
        } else if ((!std::strcmp(arg, "--output") || !std::strcmp(arg, "-o")) && i + 1 < argc) {
            app.requested_output_name = argv[++i];
        } else if ((!std::strcmp(arg, "-H") || !std::strcmp(arg, "--height") ||
                    !std::strcmp(arg, "-L")) &&
                   i + 1 < argc) {
            const int h = std::atoi(argv[++i]);
            if (h >= 120)
                app.requested_height = static_cast<uint32_t>(h);
        } else if (!std::strcmp(arg, "--hidden") || !std::strcmp(arg, "-hidden")) {
            app.hidden = true;
        } else if (!std::strcmp(arg, "--debug") || !std::strcmp(arg, "-D")) {
            app.debug = true;
        } else if (!std::strcmp(arg, "--dump-png") && i + 1 < argc) {
            dump_png_dir = argv[++i];
        } else if (!std::strcmp(arg, "-R") && i + 1 < argc) {
            ++i; // Accepted for compatibility
        } else {
            std::fprintf(stderr, "duo-kbd: unknown argument %s\n", arg);
            usage(argv[0]);
            return 1;
        }
    }

    if (!dump_png_dir.empty()) {
        const float w = 800.0f;
        const float h = static_cast<float>(app.requested_height);
        if (!duokbd::KeyboardRenderer::dumpLayerPngs(dump_png_dir, w, h)) {
            std::fprintf(stderr, "duo-kbd: failed writing PNGs to %s\n", dump_png_dir.c_str());
            return 1;
        }
        std::printf("wrote preview PNGs to %s\n", dump_png_dir.c_str());
        return 0;
    }

    // Block handled signals before uinput/Wayland setup so an early SIGUSR2
    // right after launch is queued cleanly into signalfd rather than missed.
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGUSR1);
    sigaddset(&mask, SIGUSR2);
    sigaddset(&mask, SIGHUP);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGRTMIN);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    const int sig_fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);

    app.display = wl_display_connect(nullptr);
    if (!app.display) {
        std::fprintf(stderr, "duo-kbd: failed to connect to Wayland display\n");
        return 1;
    }

    wl_registry *reg = wl_display_get_registry(app.display);
    static const wl_output_listener kOutListener = {
        [](void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t,
           const char *, const char *, int32_t) {},
        [](void *, wl_output *, uint32_t, int32_t, int32_t, int32_t) {},
        [](void *, wl_output *) {},
        [](void *d, wl_output *, int32_t factor) {
            auto *o = static_cast<OutputInfo *>(d);
            o->scale = factor > 0 ? factor : 1;
        },
        [](void *d, wl_output *, const char *name) {
            auto *o = static_cast<OutputInfo *>(d);
            if (name)
                o->name = name;
        },
        [](void *, wl_output *, const char *) {},
    };
    static const wl_seat_listener kSeatListener = {
        [](void *d, wl_seat *seat, uint32_t caps) {
            auto *a = static_cast<AppState *>(d);
            if ((caps & WL_SEAT_CAPABILITY_TOUCH) && !a->touch) {
                a->touch = wl_seat_get_touch(seat);
                wl_touch_add_listener(a->touch, &kTouchListener, a);
            }
            if ((caps & WL_SEAT_CAPABILITY_POINTER) && !a->pointer) {
                a->pointer = wl_seat_get_pointer(seat);
                wl_pointer_add_listener(a->pointer, &kPointerListener, a);
            }
        },
        [](void *, wl_seat *, const char *) {},
    };
    static const xdg_wm_base_listener kWmListener = {
        [](void *, xdg_wm_base *wm, uint32_t serial) { xdg_wm_base_pong(wm, serial); },
    };
    static const wl_registry_listener kRegListener = {
        [](void *d, wl_registry *r, uint32_t name, const char *iface, uint32_t ver) {
            auto *a = static_cast<AppState *>(d);
            if (!std::strcmp(iface, wl_compositor_interface.name)) {
                a->compositor = static_cast<wl_compositor *>(
                    wl_registry_bind(r, name, &wl_compositor_interface, ver < 4 ? ver : 4));
            } else if (!std::strcmp(iface, wl_shm_interface.name)) {
                a->shm = static_cast<wl_shm *>(wl_registry_bind(r, name, &wl_shm_interface, 1));
            } else if (!std::strcmp(iface, wl_output_interface.name)) {
                OutputInfo o;
                o.global_name = name;
                const uint32_t v = ver < 4 ? ver : 4;
                o.wl_out = static_cast<wl_output *>(
                    wl_registry_bind(r, name, &wl_output_interface, v));
                a->outputs.push_back(o);
                wl_output_add_listener(o.wl_out, &kOutListener, &a->outputs.back());
            } else if (!std::strcmp(iface, wl_seat_interface.name)) {
                a->seat = static_cast<wl_seat *>(wl_registry_bind(r, name, &wl_seat_interface, 1));
                wl_seat_add_listener(a->seat, &kSeatListener, a);
            } else if (!std::strcmp(iface, zwlr_layer_shell_v1_interface.name)) {
                a->layer_shell = static_cast<zwlr_layer_shell_v1 *>(
                    wl_registry_bind(r, name, &zwlr_layer_shell_v1_interface, 1));
            } else if (!std::strcmp(iface, xdg_wm_base_interface.name)) {
                a->wm_base = static_cast<xdg_wm_base *>(
                    wl_registry_bind(r, name, &xdg_wm_base_interface, 1));
                xdg_wm_base_add_listener(a->wm_base, &kWmListener, a);
            } else if (!std::strcmp(iface, wp_fractional_scale_manager_v1_interface.name)) {
                a->frac_mgr = static_cast<wp_fractional_scale_manager_v1 *>(
                    wl_registry_bind(r, name, &wp_fractional_scale_manager_v1_interface, 1));
            } else if (!std::strcmp(iface, wp_viewporter_interface.name)) {
                a->viewporter = static_cast<wp_viewporter *>(
                    wl_registry_bind(r, name, &wp_viewporter_interface, 1));
            } else if (!std::strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name)) {
                a->vkbd_mgr = static_cast<zwp_virtual_keyboard_manager_v1 *>(
                    wl_registry_bind(r, name, &zwp_virtual_keyboard_manager_v1_interface, 1));
            }
        },
        [](void *, wl_registry *, uint32_t) {},
    };

    wl_registry_add_listener(reg, &kRegListener, &app);
    wl_display_roundtrip(app.display);
    wl_display_roundtrip(app.display);

    if (!app.compositor || !app.shm || !app.layer_shell) {
        std::fprintf(stderr, "duo-kbd: required Wayland globals missing\n");
        return 1;
    }

    app.empty_region = wl_compositor_create_region(app.compositor);
    if (app.wm_base)
        app.popup_pos = xdg_wm_base_create_positioner(app.wm_base);

    app.emitter.initUinput();
    if (!app.emitter.usingUinput() && app.vkbd_mgr && app.seat) {
        app.emitter.setVirtualKeyboardFallback(
            zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(app.vkbd_mgr, app.seat));
    }
    if (!app.emitter.hasBackend()) {
        std::fprintf(stderr, "duo-kbd: warning: neither /dev/uinput nor virtual-keyboard available\n");
    }

    app.haptics.init(app.debug);
    if (app.debug) {
        std::fprintf(stderr, "duo-kbd: input_backend=%s, haptics=%s\n",
                     app.emitter.usingUinput() ? "uinput"
                                               : (app.emitter.hasBackend() ? "virtual_keyboard" : "none"),
                     app.haptics.isDeviceReady() ? app.haptics.deviceNode().c_str() : "unavailable");
    }

    duokbd::KeyboardEngine eng(app.emitter, app.haptics);
    app.engine = &eng;
    app.target_height = std::min<uint32_t>(app.requested_height, 580u);
    loadUserPrefs(app);
    eng.setSurfaceSize(static_cast<float>(app.logical_w), static_cast<float>(app.target_height));

    app.voice.setOnUiChanged([&app]() {
        if (!app.hidden)
            triggerRedraw(app);
        else
            updateTimerFd(app);
    });
    app.voice.setOnTextChunk([&app](const std::string &chunk) {
        app.emitter.emitText(chunk);
    });
    eng.setVoiceToggleCallback([&app]() {
        app.voice.toggleRecording(monotonicNowMs());
    });
    eng.setSettingsCallback([&app]() {
        app.engine->setClipboardOpen(false);
        hideKeyboard(app);
        launchKeyboardSettings();
    });
    eng.setClipboardToggleCallback([&app]() {
        app.engine->setClipboardOpen(!app.engine->clipboardOpen());
    });
    eng.setClipboardPillCallback([&app]() {
        if (app.engine->clipboardOpen()) {
            app.engine->setClipboardOpen(false);
            return;
        }
        const std::string latest = app.clipboard.latestText();
        if (!latest.empty() && app.clipboard.hasSuggestion()) {
            app.emitter.emitCombo(duokbd::KeyCombo{duokbd::MOD_CTRL, false, 47 /* KEY_V */});
        } else {
            app.engine->setClipboardOpen(true);
        }
    });
    app.clipboard.setOnChanged([&app]() {
        if (!app.hidden)
            triggerRedraw(app);
    });
    app.clipboard.start();
    // Pre-warm streaming Zipformer in low-priority background thread so Mic tap starts in 0ms!
    app.voice.prewarmAsync();

    app.timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);

    if (!app.hidden)
        showKeyboard(app);

    while (app.running) {
        while (wl_display_prepare_read(app.display) != 0) {
            wl_display_dispatch_pending(app.display);
        }
        wl_display_flush(app.display);

        std::vector<struct pollfd> pfds;
        pfds.reserve(8);
        pfds.push_back(pollfd{wl_display_get_fd(app.display), POLLIN, 0});
        pfds.push_back(pollfd{sig_fd, POLLIN, 0});
        pfds.push_back(pollfd{app.timer_fd, POLLIN, 0});
        const size_t voice_fd_idx = pfds.size();
        app.voice.collectPollFds(pfds);
        const size_t clip_fd_idx = pfds.size();
        app.clipboard.collectPollFds(pfds);

        const int prc = poll(pfds.data(), static_cast<nfds_t>(pfds.size()), -1);
        if (prc < 0) {
            wl_display_cancel_read(app.display);
            if (errno == EINTR)
                continue;
            break;
        }

        if (pfds[0].revents & POLLIN) {
            wl_display_read_events(app.display);
            if (wl_display_dispatch_pending(app.display) < 0)
                app.running = false;
        } else {
            wl_display_cancel_read(app.display);
        }

        if (pfds[0].revents & (POLLERR | POLLHUP))
            app.running = false;

        if (pfds[1].revents & POLLIN) {
            signalfd_siginfo si{};
            while (read(sig_fd, &si, sizeof(si)) == sizeof(si)) {
                if (si.ssi_signo == SIGUSR1) {
                    hideKeyboard(app);
                } else if (si.ssi_signo == SIGUSR2) {
                    showKeyboard(app);
                } else if (si.ssi_signo == SIGHUP) {
                    loadUserPrefs(app);
                    if (!app.hidden)
                        triggerRedraw(app);
                } else if (si.ssi_signo == SIGCHLD) {
                    // Worker thread reaps its own recorder child via waitpid(rec_pid).
                } else if (si.ssi_signo == static_cast<uint32_t>(SIGRTMIN)) {
                    if (app.hidden)
                        showKeyboard(app);
                    else
                        hideKeyboard(app);
                } else if (si.ssi_signo == SIGTERM || si.ssi_signo == SIGINT) {
                    app.running = false;
                }
            }
        }

        if (pfds[2].revents & POLLIN) {
            uint64_t exp = 0;
            while (read(app.timer_fd, &exp, sizeof(exp)) == sizeof(exp)) {}
            const uint64_t now = monotonicNowMs();
            const bool eng_dirty = !app.hidden && app.engine->onTick(now);
            const bool voice_dirty = app.voice.onTick(now);
            if ((eng_dirty || voice_dirty) && !app.hidden)
                triggerRedraw(app);
            else
                updateTimerFd(app);
        }

        if (clip_fd_idx > voice_fd_idx) {
            app.voice.handlePollEvents(&pfds[voice_fd_idx], clip_fd_idx - voice_fd_idx, monotonicNowMs());
        }
        if (pfds.size() > clip_fd_idx) {
            app.clipboard.handlePollEvents(&pfds[clip_fd_idx], pfds.size() - clip_fd_idx);
        }
    }

    app.clipboard.stop();
    app.voice.cancel(monotonicNowMs());
    hideKeyboard(app);
    app.haptics.shutdown();
    app.emitter.shutdown();
    if (app.timer_fd >= 0) close(app.timer_fd);
    if (sig_fd >= 0) close(sig_fd);
    if (app.popup_pos) xdg_positioner_destroy(app.popup_pos);
    if (app.empty_region) wl_region_destroy(app.empty_region);
    wl_display_disconnect(app.display);
    return 0;
}
