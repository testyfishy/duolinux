/* Synthetic ABI-exact ARM64 libretro core for DuoRetroid hardware selftest.
 * Renders a crisp 60fps 256x384 dual-screen (top + bottom) pattern, persists SRAM
 * and full retro_serialize/retro_unserialize state, and echoes bottom touch stylus hits. */
#include "libretro.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static retro_environment_t g_env = NULL;
static retro_video_refresh_t g_video = NULL;
static retro_audio_sample_t g_audio = NULL;
static retro_audio_sample_batch_t g_audio_batch = NULL;
static retro_input_poll_t g_input_poll = NULL;
static retro_input_state_t g_input_state = NULL;

#define FB_W 256
#define FB_H 384

static uint32_t g_fb[FB_W * FB_H];
static uint8_t g_sram[4096];
static uint32_t g_frame = 0;
static int16_t g_last_px = 0;
static int16_t g_last_py = 0;
static uint8_t g_touch_seen = 0;

struct MockState {
    uint32_t magic;
    uint32_t frame;
    int16_t last_px;
    int16_t last_py;
    uint8_t touch_seen;
    uint8_t pad[3];
    uint8_t sram[64];
};

unsigned retro_api_version(void) { return RETRO_API_VERSION; }

void retro_set_environment(retro_environment_t cb) { g_env = cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { g_video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { g_audio = cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { g_audio_batch = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { g_input_poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { g_input_state = cb; }

void retro_init(void) {
    memset(g_fb, 0, sizeof(g_fb));
    memset(g_sram, 0, sizeof(g_sram));
    g_frame = 0;
    g_touch_seen = 0;
}

void retro_deinit(void) {}

void retro_get_system_info(struct retro_system_info *info) {
    memset(info, 0, sizeof(*info));
    info->library_name = "DuoMockDS";
    info->library_version = "1.0";
    info->valid_extensions = "nds|gba|bin";
    info->need_fullpath = false;
}

void retro_get_system_av_info(struct retro_system_av_info *info) {
    memset(info, 0, sizeof(*info));
    info->geometry.base_width = FB_W;
    info->geometry.base_height = FB_H;
    info->geometry.max_width = FB_W;
    info->geometry.max_height = FB_H;
    info->geometry.aspect_ratio = (float)FB_W / (float)FB_H;
    info->timing.fps = 60.0;
    info->timing.sample_rate = 48000.0;
}

void retro_reset(void) { g_frame = 0; }

bool retro_load_game(const struct retro_game_info *game) {
    enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    if (g_env)
        g_env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
    if (game && game->data && game->size > 0) {
        size_t n = game->size < 32 ? game->size : 32;
        memcpy(g_sram, game->data, n);
    }
    return true;
}

void retro_unload_game(void) {}

size_t retro_serialize_size(void) { return sizeof(struct MockState); }

bool retro_serialize(void *data, size_t size) {
    if (!data || size < sizeof(struct MockState))
        return false;
    struct MockState st;
    st.magic = 0x44554F52u;
    st.frame = g_frame;
    st.last_px = g_last_px;
    st.last_py = g_last_py;
    st.touch_seen = g_touch_seen;
    memset(st.pad, 0, sizeof(st.pad));
    memcpy(st.sram, g_sram, sizeof(st.sram));
    memcpy(data, &st, sizeof(st));
    return true;
}

bool retro_unserialize(const void *data, size_t size) {
    if (!data || size < sizeof(struct MockState))
        return false;
    struct MockState st;
    memcpy(&st, data, sizeof(st));
    if (st.magic != 0x44554F52u)
        return false;
    g_frame = st.frame;
    g_last_px = st.last_px;
    g_last_py = st.last_py;
    g_touch_seen = st.touch_seen;
    memcpy(g_sram, st.sram, sizeof(st.sram));
    return true;
}

void *retro_get_memory_data(unsigned id) {
    return (id == RETRO_MEMORY_SAVE_RAM) ? g_sram : NULL;
}

size_t retro_get_memory_size(unsigned id) {
    return (id == RETRO_MEMORY_SAVE_RAM) ? sizeof(g_sram) : 0;
}

void retro_run(void) {
    if (g_input_poll)
        g_input_poll();
    if (g_input_state) {
        int16_t pressed = g_input_state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED);
        if (pressed) {
            g_last_px = g_input_state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
            g_last_py = g_input_state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
            g_touch_seen = 1;
            g_sram[63] = 0xAB;
        }
    }

    ++g_frame;
    // Top half (y: 0..191): vibrant cyan/indigo animated gaming showcase
    for (int y = 0; y < 192; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            uint8_t r = (uint8_t)((x + g_frame * 2) & 0xFF);
            uint8_t g = (uint8_t)((y + 40) & 0xFF);
            uint8_t b = 220;
            g_fb[y * FB_W + x] = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
        }
    }
    // Bottom half (y: 192..383): deep tactical grid + touch cursor echo
    int dotX = (int)(((g_last_px + 32767) * (FB_W - 1)) / 65534);
    int dotY = 192 + (int)(((g_last_py + 32767) * 191) / 65534);
    for (int y = 192; y < FB_H; ++y) {
        for (int x = 0; x < FB_W; ++x) {
            uint32_t col = ((x % 32 == 0) || ((y - 192) % 32 == 0)) ? 0x00224466u : 0x000F172Au;
            if (g_touch_seen && abs(x - dotX) < 10 && abs(y - dotY) < 10)
                col = 0x0022D3EEu;
            g_fb[y * FB_W + x] = col;
        }
    }

    if (g_video)
        g_video(g_fb, FB_W, FB_H, FB_W * sizeof(uint32_t));
}
