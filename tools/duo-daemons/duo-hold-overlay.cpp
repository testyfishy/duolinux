// Standardized fullscreen Wayland layer-shell countdown overlay for DuoLite button holds.
// Renders a translucent superficial opacity scrim + frosted circular progress ring + 3..2..1 / 2..1
// countdown above all windows (including fullscreen keepAbove stages) without stealing focus or input.

#include <cairo/cairo.h>
#include <pango/pangocairo.h>
#include <wayland-client.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <poll.h>
#include <string>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <vector>

#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#define namespace wl_namespace
#include "wlr-layer-shell-unstable-v1-client-protocol.h"
#undef namespace

namespace {

constexpr double kPi = 3.14159265358979323846;

volatile std::sig_atomic_t gStop = 0;

void handleSignal(int) {
    gStop = 1;
}

uint64_t monotonicNowMs() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

int createShmFile(size_t size) {
    int fd = ::memfd_create("duo-hold-overlay-shm", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    if (::ftruncate(fd, static_cast<off_t>(size)) < 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

enum class OverlayMode {
    Close,
    BottomOff,
    BottomOn,
};

struct BufferSlot {
    wl_buffer *buf = nullptr;
    void *data = nullptr;
    size_t size = 0;
    uint32_t w = 0;
    uint32_t h = 0;
    bool busy = false;
};

void destroyBufferSlot(BufferSlot &s) {
    if (s.buf) {
        wl_buffer_destroy(s.buf);
        s.buf = nullptr;
    }
    if (s.data && s.data != MAP_FAILED) {
        ::munmap(s.data, s.size);
        s.data = nullptr;
    }
    s.size = 0;
    s.w = 0;
    s.h = 0;
    s.busy = false;
}

const wl_buffer_listener kBufferListener = {
    [](void *data, wl_buffer *) {
        auto *slot = static_cast<BufferSlot *>(data);
        slot->busy = false;
    },
};

struct OutputSurface {
    static constexpr int kSlotCount = 3;
    uint32_t globalName = 0;
    std::string name;
    wl_output *output = nullptr;
    wl_surface *surface = nullptr;
    zwlr_layer_surface_v1 *layerSurface = nullptr;
    wp_viewport *viewport = nullptr;
    wl_callback *frameCb = nullptr;
    bool framePending = false;
    uint64_t lastCommitMs = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool configured = false;
    bool closed = false;
    BufferSlot slots[kSlotCount]{};
};

struct AppState {
    wl_display *display = nullptr;
    wl_registry *registry = nullptr;
    wl_compositor *compositor = nullptr;
    wl_shm *shm = nullptr;
    wl_region *emptyRegion = nullptr;
    zwlr_layer_shell_v1 *layerShell = nullptr;
    wp_viewporter *viewporter = nullptr;
    std::deque<OutputSurface> outputs;
    OverlayMode mode = OverlayMode::Close;
    uint64_t startMonoMs = 0;
    double durationMs = 2000.0;
    double initialElapsedMs = 220.0;
    int freezeMs = -1;
};

const wl_callback_listener kFrameListener = {
    [](void *data, wl_callback *cb, uint32_t) {
        auto *os = static_cast<OutputSurface *>(data);
        if (os->frameCb == cb)
            os->frameCb = nullptr;
        wl_callback_destroy(cb);
        os->framePending = false;
    },
};

BufferSlot *acquireBuffer(wl_shm *shm, OutputSurface &os) {
    if (!shm || os.width == 0 || os.height == 0)
        return nullptr;

    BufferSlot *chosen = nullptr;
    for (int i = 0; i < OutputSurface::kSlotCount; ++i) {
        if (!os.slots[i].busy) {
            chosen = &os.slots[i];
            break;
        }
    }
    // NEVER overwrite a busy SHM buffer while KWin is actively compositing it!
    if (!chosen)
        return nullptr;

    const uint32_t stride = os.width * 4;
    const size_t size = static_cast<size_t>(stride) * os.height;
    if (!chosen->buf || chosen->w != os.width || chosen->h != os.height || chosen->size != size) {
        destroyBufferSlot(*chosen);
        int fd = createShmFile(size);
        if (fd < 0)
            return nullptr;
        void *mem = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (mem == MAP_FAILED) {
            ::close(fd);
            return nullptr;
        }
        wl_shm_pool *pool = wl_shm_create_pool(shm, fd, static_cast<int32_t>(size));
        wl_buffer *buf = wl_shm_pool_create_buffer(
            pool, 0, static_cast<int32_t>(os.width), static_cast<int32_t>(os.height),
            static_cast<int32_t>(stride), WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        ::close(fd);
        if (!buf) {
            ::munmap(mem, size);
            return nullptr;
        }
        wl_buffer_add_listener(buf, &kBufferListener, chosen);
        chosen->buf = buf;
        chosen->data = mem;
        chosen->size = size;
        chosen->w = os.width;
        chosen->h = os.height;
        chosen->busy = false;
    }
    return chosen;
}

void drawRoundedRect(cairo_t *cr, double x, double y, double w, double h, double r) {
    const double rr = std::min(r, std::min(w, h) * 0.5);
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - rr, y + rr, rr, -kPi * 0.5, 0.0);
    cairo_arc(cr, x + w - rr, y + h - rr, rr, 0.0, kPi * 0.5);
    cairo_arc(cr, x + rr, y + h - rr, rr, kPi * 0.5, kPi);
    cairo_arc(cr, x + rr, y + rr, rr, kPi, kPi * 1.5);
    cairo_close_path(cr);
}

void drawCenteredText(cairo_t *cr, const char *text, const char *fontDesc,
                      double cx, double cy, double r, double g, double b, double a) {
    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *desc = pango_font_description_from_string(fontDesc);
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    pango_layout_set_text(layout, text, -1);

    PangoRectangle ink{}, logical{};
    pango_layout_get_pixel_extents(layout, &ink, &logical);
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, a);
    cairo_move_to(cr, cx - logical.width * 0.5, cy - logical.height * 0.5);
    pango_cairo_show_layout(cr, layout);
    cairo_restore(cr);

    pango_font_description_free(desc);
    g_object_unref(layout);
}

void renderFrame(AppState &app, OutputSurface &os, double elapsedMs, uint64_t nowMs) {
    if (!os.configured || os.closed || os.width == 0 || os.height == 0)
        return;
    if (os.framePending)
        return;
    // Smooth 30 fps pacing (33 ms) — eliminates busy-spin & keeps CPU/RAM bandwidth tiny
    if (os.lastCommitMs > 0 && app.freezeMs <= 0 && (nowMs - os.lastCommitMs) < 33ULL)
        return;

    BufferSlot *slot = acquireBuffer(app.shm, os);
    if (!slot)
        return;

    const double W = static_cast<double>(os.width);
    const double H = static_cast<double>(os.height);
    const double progress = std::clamp(elapsedMs / std::max(1.0, app.durationMs), 0.0, 1.0);
    const double visibleAgeMs = std::max(0.0, elapsedMs - app.initialElapsedMs);
    const double fadeIn = (app.freezeMs > 0) ? 1.0 : std::clamp(visibleAgeMs / 140.0, 0.0, 1.0);
    const double easeIn = 1.0 - std::pow(1.0 - fadeIn, 3.0);

    const bool isBottomOutput =
        (!os.name.empty() && os.name.rfind("DP", 0) == 0) ||
        (os.name.empty() && os.width <= 900 && os.height <= 640);

    // Accent color & copy per standardized mode
    double accR = 0.957, accG = 0.247, accB = 0.369;  // #F43F5E coral-red (Close)
    const char *title = "CLOSING APP";
    double scrimBase = 0.42;
    double scrimPeak = 0.66;

    if (app.mode == OverlayMode::BottomOff) {
        accR = 0.220; accG = 0.741; accB = 0.973;     // #38BDF8 sky-cyan
        title = "BOTTOM SCREEN OFF";
        if (isBottomOutput) {
            // Deepen bottom screen smoothly toward black right before backlight cut
            scrimBase = 0.40;
            scrimPeak = 0.88;
        } else {
            // Subtle unobtrusive scrim on top screen
            scrimBase = 0.20;
            scrimPeak = 0.36;
        }
    } else if (app.mode == OverlayMode::BottomOn) {
        accR = 0.133; accG = 0.773; accB = 0.369;     // #22C55E emerald
        title = "BOTTOM SCREEN ON";
        scrimBase = 0.24;
        scrimPeak = 0.42;
    }

    const double scrimAlpha = (scrimBase + (scrimPeak - scrimBase) * progress) * easeIn;

    // Remaining whole seconds: e.g. 2 -> 1 for 2s close, 3 -> 2 -> 1 for 3s bottom screen
    const double remainingSec = std::max(0.001, (app.durationMs - elapsedMs) / 1000.0);
    const int maxSec = std::max(1, static_cast<int>(std::lround(app.durationMs / 1000.0)));
    const int countNum = std::clamp(static_cast<int>(std::ceil(remainingSec)), 1, maxSec);
    // Micro-pop on each integer transition (countNum just changed when fractional part is near 1.0)
    const double secFrac = static_cast<double>(countNum) - remainingSec;  // 0.0 right at tick -> 1.0
    const double tickPop = 1.0 + 0.14 * std::exp(-secFrac * 9.5);

    // 1. Ultra-fast premultiplied black scrim fill (0.3ms vs Cairo full-surface paint)
    const uint32_t alphaByte = static_cast<uint32_t>(
        std::clamp(std::lround(scrimAlpha * 255.0), 0L, 255L));
    const uint32_t scrimPx = alphaByte << 24;
    auto *pixels = static_cast<uint32_t *>(slot->data);
    std::fill_n(pixels, static_cast<size_t>(os.width) * os.height, scrimPx);

    cairo_surface_t *cs = cairo_image_surface_create_for_data(
        static_cast<unsigned char *>(slot->data), CAIRO_FORMAT_ARGB32,
        static_cast<int>(os.width), static_cast<int>(os.height),
        static_cast<int>(os.width * 4));
    cairo_t *cr = cairo_create(cs);
    cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

    // 2. Centered frosted AMOLED badge
    const double minDim = std::min(W, H);
    const double cardW = std::clamp(minDim * 0.40, 220.0, 276.0);
    const double cardH = std::clamp(minDim * 0.42, 232.0, 286.0);
    const double cardX = (W - cardW) * 0.5;
    const double cardY = (H - cardH) * 0.5;
    const double cardScale = 0.92 + 0.08 * easeIn;

    cairo_save(cr);
    cairo_translate(cr, W * 0.5, H * 0.5);
    cairo_scale(cr, cardScale, cardScale);
    cairo_translate(cr, -W * 0.5, -H * 0.5);

    // Soft outer halo behind badge
    drawRoundedRect(cr, cardX - 4.0, cardY - 4.0, cardW + 8.0, cardH + 8.0, 32.0);
    cairo_set_source_rgba(cr, accR, accG, accB, 0.14 * easeIn);
    cairo_fill(cr);

    // Badge surface
    drawRoundedRect(cr, cardX, cardY, cardW, cardH, 28.0);
    cairo_set_source_rgba(cr, 0.045, 0.055, 0.082, 0.90 * easeIn);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.5);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.14 * easeIn);
    cairo_stroke(cr);

    // 3. Circular countdown progress ring
    const double ringCx = W * 0.5;
    const double ringCy = cardY + cardH * 0.42;
    const double ringR = std::clamp(cardW * 0.25, 52.0, 68.0);
    const double strokeW = 8.5;

    // Background track ring
    cairo_new_path(cr);
    cairo_arc(cr, ringCx, ringCy, ringR, 0.0, 2.0 * kPi);
    cairo_set_line_width(cr, strokeW);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.13 * easeIn);
    cairo_stroke(cr);

    // Active progress arc (clockwise from 12 o'clock)
    const double startAngle = -kPi * 0.5;
    const double endAngle = startAngle + 2.0 * kPi * std::max(0.015, progress);

    // Soft glow under arc
    cairo_new_path(cr);
    cairo_arc(cr, ringCx, ringCy, ringR, startAngle, endAngle);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr, strokeW + 6.0);
    cairo_set_source_rgba(cr, accR, accG, accB, 0.28 * easeIn);
    cairo_stroke(cr);

    // Crisp foreground arc
    cairo_new_path(cr);
    cairo_arc(cr, ringCx, ringCy, ringR, startAngle, endAngle);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr, strokeW);
    cairo_set_source_rgba(cr, accR, accG, accB, 0.98 * easeIn);
    cairo_stroke(cr);

    // 4. Countdown numeral inside ring with micro-pop
    char numBuf[16];
    std::snprintf(numBuf, sizeof(numBuf), "%d", countNum);
    cairo_save(cr);
    cairo_translate(cr, ringCx, ringCy);
    cairo_scale(cr, tickPop, tickPop);
    drawCenteredText(cr, numBuf, "Sans Bold 44", 0.0, 0.0, 1.0, 1.0, 1.0, 0.98 * easeIn);
    cairo_restore(cr);

    // 5. Title & subtle cancel hint
    drawCenteredText(cr, title, "Sans Bold 13",
                     W * 0.5, cardY + cardH * 0.785,
                     0.95, 0.97, 1.0, 0.96 * easeIn);
    drawCenteredText(cr, "Release to cancel", "Sans 10",
                     W * 0.5, cardY + cardH * 0.895,
                     0.66, 0.72, 0.82, 0.82 * easeIn);

    cairo_restore(cr);

    cairo_destroy(cr);
    cairo_surface_destroy(cs);

    slot->busy = true;
    wl_surface_attach(os.surface, slot->buf, 0, 0);
    wl_surface_damage_buffer(os.surface, 0, 0, static_cast<int32_t>(os.width), static_cast<int32_t>(os.height));
    if (os.viewport) {
        wp_viewport_set_destination(os.viewport, static_cast<int32_t>(os.width), static_cast<int32_t>(os.height));
    }
    if (os.frameCb) {
        wl_callback_destroy(os.frameCb);
        os.frameCb = nullptr;
    }
    os.frameCb = wl_surface_frame(os.surface);
    wl_callback_add_listener(os.frameCb, &kFrameListener, &os);
    os.framePending = true;
    os.lastCommitMs = nowMs;
    wl_surface_commit(os.surface);
}

const wl_output_listener kOutputListener = {
    [](void *, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t,
       const char *, const char *, int32_t) {},
    [](void *, wl_output *, uint32_t, int32_t, int32_t, int32_t) {},
    [](void *, wl_output *) {},
    [](void *, wl_output *, int32_t) {},
    [](void *data, wl_output *, const char *name) {
        auto *os = static_cast<OutputSurface *>(data);
        if (name)
            os->name = name;
    },
    [](void *, wl_output *, const char *) {},
};

const zwlr_layer_surface_v1_listener kLayerSurfaceListener = {
    [](void *data, zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
        auto *os = static_cast<OutputSurface *>(data);
        zwlr_layer_surface_v1_ack_configure(ls, serial);
        if (w > 0) os->width = w;
        if (h > 0) os->height = h;
        os->configured = true;
    },
    [](void *data, zwlr_layer_surface_v1 *) {
        auto *os = static_cast<OutputSurface *>(data);
        os->closed = true;
    },
};

const wl_registry_listener kRegistryListener = {
    [](void *data, wl_registry *reg, uint32_t name, const char *iface, uint32_t version) {
        auto *app = static_cast<AppState *>(data);
        if (std::strcmp(iface, wl_compositor_interface.name) == 0) {
            app->compositor = static_cast<wl_compositor *>(
                wl_registry_bind(reg, name, &wl_compositor_interface, std::min(version, 4U)));
        } else if (std::strcmp(iface, wl_shm_interface.name) == 0) {
            app->shm = static_cast<wl_shm *>(
                wl_registry_bind(reg, name, &wl_shm_interface, 1));
        } else if (std::strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
            app->layerShell = static_cast<zwlr_layer_shell_v1 *>(
                wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, std::min(version, 4U)));
        } else if (std::strcmp(iface, wp_viewporter_interface.name) == 0) {
            app->viewporter = static_cast<wp_viewporter *>(
                wl_registry_bind(reg, name, &wp_viewporter_interface, 1));
        } else if (std::strcmp(iface, wl_output_interface.name) == 0) {
            app->outputs.emplace_back();
            OutputSurface &os = app->outputs.back();
            os.globalName = name;
            os.output = static_cast<wl_output *>(
                wl_registry_bind(reg, name, &wl_output_interface, std::min(version, 4U)));
            wl_output_add_listener(os.output, &kOutputListener, &os);
        }
    },
    [](void *, wl_registry *, uint32_t) {},
};

void cleanup(AppState &app) {
    for (auto &os : app.outputs) {
        if (os.frameCb) {
            wl_callback_destroy(os.frameCb);
            os.frameCb = nullptr;
        }
        for (int i = 0; i < OutputSurface::kSlotCount; ++i)
            destroyBufferSlot(os.slots[i]);
        if (os.layerSurface) zwlr_layer_surface_v1_destroy(os.layerSurface);
        if (os.viewport) wp_viewport_destroy(os.viewport);
        if (os.surface) wl_surface_destroy(os.surface);
        if (os.output) wl_output_destroy(os.output);
    }
    app.outputs.clear();
    if (app.emptyRegion) wl_region_destroy(app.emptyRegion);
    if (app.viewporter) wp_viewporter_destroy(app.viewporter);
    if (app.layerShell) zwlr_layer_shell_v1_destroy(app.layerShell);
    if (app.shm) wl_shm_destroy(app.shm);
    if (app.compositor) wl_compositor_destroy(app.compositor);
    if (app.registry) wl_registry_destroy(app.registry);
    if (app.display) {
        wl_display_flush(app.display);
        wl_display_disconnect(app.display);
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    AppState app;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            const char *m = argv[++i];
            if (std::strcmp(m, "bottom-off") == 0)
                app.mode = OverlayMode::BottomOff;
            else if (std::strcmp(m, "bottom-on") == 0)
                app.mode = OverlayMode::BottomOn;
            else
                app.mode = OverlayMode::Close;
        } else if (std::strcmp(argv[i], "--duration-ms") == 0 && i + 1 < argc) {
            app.durationMs = std::clamp(std::atof(argv[++i]), 500.0, 10000.0);
        } else if (std::strcmp(argv[i], "--elapsed-ms") == 0 && i + 1 < argc) {
            app.initialElapsedMs = std::clamp(std::atof(argv[++i]), 0.0, 10000.0);
        } else if (std::strcmp(argv[i], "--freeze-ms") == 0 && i + 1 < argc) {
            app.freezeMs = std::clamp(std::atoi(argv[++i]), 100, 15000);
        }
    }

    struct sigaction sa{};
    sa.sa_handler = handleSignal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);

    app.display = wl_display_connect(nullptr);
    if (!app.display) {
        std::fprintf(stderr, "duo-hold-overlay: wl_display_connect failed\n");
        return 1;
    }

    app.registry = wl_display_get_registry(app.display);
    wl_registry_add_listener(app.registry, &kRegistryListener, &app);
    wl_display_roundtrip(app.display);
    wl_display_roundtrip(app.display);  // Receive wl_output name events

    if (!app.compositor || !app.shm || !app.layerShell || app.outputs.empty()) {
        std::fprintf(stderr, "duo-hold-overlay: missing Wayland globals or outputs\n");
        cleanup(app);
        return 1;
    }

    // Empty input region so touch/pointer events pass straight through
    app.emptyRegion = wl_compositor_create_region(app.compositor);

    for (auto &os : app.outputs) {
        os.surface = wl_compositor_create_surface(app.compositor);
        wl_surface_set_input_region(os.surface, app.emptyRegion);
        if (app.viewporter)
            os.viewport = wp_viewporter_get_viewport(app.viewporter, os.surface);
        os.layerSurface = zwlr_layer_shell_v1_get_layer_surface(
            app.layerShell, os.surface, os.output,
            ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY, "duo-hold-overlay");
        zwlr_layer_surface_v1_set_anchor(
            os.layerSurface,
            ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
            ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(os.layerSurface, 0, 0);
        zwlr_layer_surface_v1_set_exclusive_zone(os.layerSurface, -1);
        zwlr_layer_surface_v1_set_keyboard_interactivity(
            os.layerSurface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        zwlr_layer_surface_v1_add_listener(os.layerSurface, &kLayerSurfaceListener, &os);
        wl_surface_commit(os.surface);
    }

    wl_display_roundtrip(app.display);

    app.startMonoMs = monotonicNowMs();
    const uint64_t hardTimeoutMs = (app.freezeMs > 0)
                                       ? static_cast<uint64_t>(app.freezeMs)
                                       : static_cast<uint64_t>(std::max(300.0, app.durationMs - app.initialElapsedMs + 250.0));

    const int wlFd = wl_display_get_fd(app.display);
    bool freezeDrawn = false;

    while (!gStop) {
        const uint64_t nowMs = monotonicNowMs();
        const uint64_t sinceStartMs = nowMs - app.startMonoMs;
        if (sinceStartMs >= hardTimeoutMs)
            break;

        const double elapsedMs = (app.freezeMs > 0)
                                     ? app.initialElapsedMs
                                     : (app.initialElapsedMs + static_cast<double>(sinceStartMs));

        if (app.freezeMs <= 0 || !freezeDrawn) {
            bool anyConfigured = false;
            for (auto &os : app.outputs) {
                if (os.configured && !os.closed) {
                    renderFrame(app, os, elapsedMs, nowMs);
                    anyConfigured = true;
                }
            }
            if (anyConfigured && app.freezeMs > 0)
                freezeDrawn = true;
        }

        if (wl_display_flush(app.display) < 0 && errno != EAGAIN)
            break;

        // Compute exact sleep until next 33ms animation frame so wl_buffer.release
        // wakes dispatch cleanly without triggering redundant tight-loop repaints.
        int waitMs = (app.freezeMs > 0) ? 50 : 16;
        if (app.freezeMs <= 0) {
            uint64_t nextFrameDue = nowMs + 33ULL;
            for (const auto &os : app.outputs) {
                if (os.configured && !os.closed && !os.framePending && os.lastCommitMs > 0) {
                    const uint64_t due = os.lastCommitMs + 33ULL;
                    if (due < nextFrameDue)
                        nextFrameDue = due;
                }
            }
            waitMs = (nextFrameDue > nowMs) ? static_cast<int>(std::min<uint64_t>(33ULL, nextFrameDue - nowMs)) : 8;
        }

        struct pollfd pfd{wlFd, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, waitMs);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            if (wl_display_dispatch(app.display) < 0)
                break;
        } else if (pr > 0 && (pfd.revents & (POLLERR | POLLHUP))) {
            break;
        }
    }

    cleanup(app);
    return 0;
}
