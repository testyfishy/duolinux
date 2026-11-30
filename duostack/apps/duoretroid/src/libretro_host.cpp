#include "libretro_host.h"
#include "duo_haptics.h"
#include "retroid_library.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryFile>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>

namespace duoretroid {

namespace {

// Minimal PulseAudio Simple C ABI loaded via dlopen("libpulse-simple.so.0") so PipeWire-Pulse works seamlessly.
enum PaStreamDirection { PA_STREAM_PLAYBACK = 1 };
enum PaSampleFormat { PA_SAMPLE_S16LE = 3 };
struct PaSampleSpec {
    int format;
    uint32_t rate;
    uint8_t channels;
};
struct PaBufferAttr {
    uint32_t maxlength;
    uint32_t tlength;
    uint32_t prebuf;
    uint32_t minreq;
    uint32_t fragsize;
};

using PaSimpleNewFn = void *(*)(const char *, const char *, int, const char *, const char *,
                                const PaSampleSpec *, const void *, const PaBufferAttr *, int *);
using PaSimpleWriteFn = int (*)(void *, const void *, size_t, int *);
using PaSimpleFreeFn = void (*)(void *);

constexpr size_t kMaxRewindSnapshots = 60;
constexpr size_t kMaxRewindBytes = 24u * 1024u * 1024u;

} // namespace

LibretroHost *LibretroHost::s_active = nullptr;

LibretroHost::LibretroHost(QObject *parent)
    : QObject(parent),
      m_tickTimer(new QTimer(this)),
      m_sramTimer(new QTimer(this)) {
    m_tickTimer->setTimerType(Qt::PreciseTimer);
    m_tickTimer->setInterval(4);
    connect(m_tickTimer, &QTimer::timeout, this, &LibretroHost::onFrameTick);

    m_sramTimer->setInterval(30000);
    connect(m_sramTimer, &QTimer::timeout, this, &LibretroHost::flushSaveRam);
}

LibretroHost::~LibretroHost() {
    unloadGame();
}

bool LibretroHost::cbEnvironment(unsigned cmd, void *data) {
    return s_active ? s_active->handleEnvironment(cmd, data) : false;
}

void LibretroHost::cbVideoRefresh(const void *data, unsigned width, unsigned height, size_t pitch) {
    if (s_active)
        s_active->handleVideo(data, width, height, pitch);
}

void LibretroHost::cbAudioSample(int16_t left, int16_t right) {
    if (s_active) {
        const int16_t pair[2] = {left, right};
        s_active->pushAudioFrames(pair, 1);
    }
}

size_t LibretroHost::cbAudioSampleBatch(const int16_t *data, size_t frames) {
    if (s_active && data && frames > 0)
        s_active->pushAudioFrames(data, frames);
    return frames;
}

void LibretroHost::cbInputPoll() {}

int16_t LibretroHost::cbInputState(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (!s_active || port != 0)
        return 0;
    const unsigned baseDev = device & 0xffu;
    if (baseDev == RETRO_DEVICE_JOYPAD) {
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
            int16_t mask = 0;
            for (int i = 0; i < 16; ++i) {
                if (s_active->m_buttons[i])
                    mask |= static_cast<int16_t>(1 << i);
            }
            return mask;
        }
        return (id < 16 && s_active->m_buttons[id]) ? 1 : 0;
    }
    if (baseDev == RETRO_DEVICE_ANALOG) {
        const int slot = (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT ? 2 : 0) + (id == RETRO_DEVICE_ID_ANALOG_Y ? 1 : 0);
        return (slot >= 0 && slot < 4) ? s_active->m_analogs[slot] : 0;
    }
    if (baseDev == RETRO_DEVICE_POINTER) {
        if (id == RETRO_DEVICE_ID_POINTER_X) return s_active->m_pointerX;
        if (id == RETRO_DEVICE_ID_POINTER_Y) return s_active->m_pointerY;
        if (id == RETRO_DEVICE_ID_POINTER_PRESSED) return s_active->m_pointerPressed ? 1 : 0;
    }
    return 0;
}

bool LibretroHost::cbSetRumble(unsigned port, enum retro_rumble_effect, uint16_t strength) {
    if (port == 0 && strength >= 16384)
        duoshared::DuoHaptics::instance().playTick();
    return true;
}

void LibretroHost::cbLog(enum retro_log_level level, const char *fmt, ...) {
    if (level < RETRO_LOG_WARN || !fmt)
        return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::fprintf(stderr, "[libretro] %s", buf);
}

bool LibretroHost::handleEnvironment(unsigned cmd, void *data) {
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        if (!data) return false;
        const auto fmt = *static_cast<const enum retro_pixel_format *>(data);
        if (fmt == RETRO_PIXEL_FORMAT_0RGB1555 ||
            fmt == RETRO_PIXEL_FORMAT_XRGB8888 ||
            fmt == RETRO_PIXEL_FORMAT_RGB565) {
            m_pixelFormat = fmt;
            return true;
        }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
        if (data) *static_cast<const char **>(data) = m_biosDirUtf8.constData();
        return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        if (data) *static_cast<const char **>(data) = m_saveDirUtf8.constData();
        return true;
    case RETRO_ENVIRONMENT_GET_LIBRETRO_PATH:
        if (data) *static_cast<const char **>(data) = m_corePathUtf8.constData();
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        if (data) *static_cast<bool *>(data) = true;
        return true;
    case RETRO_ENVIRONMENT_GET_OVERSCAN:
        if (data) *static_cast<bool *>(data) = false;
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
        if (data) {
            *static_cast<uint64_t *>(data) =
                (1ULL << RETRO_DEVICE_JOYPAD) | (1ULL << RETRO_DEVICE_ANALOG) | (1ULL << RETRO_DEVICE_POINTER);
        }
        return true;
    case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
        if (data) static_cast<struct retro_rumble_interface *>(data)->set_rumble_state = &LibretroHost::cbSetRumble;
        return true;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        if (data) static_cast<struct retro_log_callback *>(data)->log = &LibretroHost::cbLog;
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        if (data) *static_cast<unsigned *>(data) = 0; // English
        return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        if (data) *static_cast<unsigned *>(data) = 0;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        if (!data) return false;
        const auto *vars = static_cast<const struct retro_variable *>(data);
        while (vars && vars->key) {
            if (vars->value) {
                // Default value is the first option after "; " up to '|'
                QByteArray val(vars->value);
                const int semi = val.indexOf(';');
                if (semi >= 0) {
                    val = val.mid(semi + 1).trimmed();
                    const int pipe = val.indexOf('|');
                    if (pipe >= 0) val = val.left(pipe).trimmed();
                }
                if (!m_coreVars.contains(vars->key))
                    m_coreVars.insert(QByteArray(vars->key), val);
            }
            ++vars;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        if (!data) return false;
        auto *var = static_cast<struct retro_variable *>(data);
        if (!var->key) return false;
        const auto it = m_coreVars.constFind(QByteArray(var->key));
        if (it != m_coreVars.constEnd()) {
            var->value = it.value().constData();
            return true;
        }
        var->value = nullptr;
        return false;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        if (data) *static_cast<bool *>(data) = false;
        return true;
    case RETRO_ENVIRONMENT_SET_GEOMETRY: {
        if (data) {
            const auto *g = static_cast<const struct retro_game_geometry *>(data);
            if (g->aspect_ratio > 0.1f)
                m_aspectRatio = g->aspect_ratio;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
        if (data) {
            const auto *av = static_cast<const struct retro_system_av_info *>(data);
            if (av->timing.fps > 10.0 && av->timing.fps < 120.0)
                m_targetFps = av->timing.fps;
            if (av->geometry.aspect_ratio > 0.1f)
                m_aspectRatio = av->geometry.aspect_ratio;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_MESSAGE: {
        if (data) {
            const auto *m = static_cast<const struct retro_message *>(data);
            if (m->msg)
                Q_EMIT coreMessage(QString::fromUtf8(m->msg));
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
    case RETRO_ENVIRONMENT_SET_ROTATION:
        return true;
    default:
        return false;
    }
}

void LibretroHost::handleVideo(const void *data, unsigned width, unsigned height, size_t pitch) {
    if (!data || width == 0 || height == 0)
        return; // Dupe frame

    const size_t outBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4;
    if (m_rgbaBuf.size() != outBytes)
        m_rgbaBuf.resize(outBytes);

    const uint8_t *src = static_cast<const uint8_t *>(data);
    uint8_t *dst = m_rgbaBuf.data();

    if (m_pixelFormat == RETRO_PIXEL_FORMAT_XRGB8888) {
        for (unsigned y = 0; y < height; ++y) {
            const uint32_t *row = reinterpret_cast<const uint32_t *>(src + y * pitch);
            uint8_t *d = dst + static_cast<size_t>(y) * width * 4;
            for (unsigned x = 0; x < width; ++x) {
                const uint32_t px = row[x];
                d[0] = static_cast<uint8_t>((px >> 16) & 0xffu);
                d[1] = static_cast<uint8_t>((px >> 8) & 0xffu);
                d[2] = static_cast<uint8_t>(px & 0xffu);
                d[3] = 255;
                d += 4;
            }
        }
    } else if (m_pixelFormat == RETRO_PIXEL_FORMAT_RGB565) {
        for (unsigned y = 0; y < height; ++y) {
            const uint16_t *row = reinterpret_cast<const uint16_t *>(src + y * pitch);
            uint8_t *d = dst + static_cast<size_t>(y) * width * 4;
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t px = row[x];
                const uint8_t r5 = static_cast<uint8_t>((px >> 11) & 0x1fu);
                const uint8_t g6 = static_cast<uint8_t>((px >> 5) & 0x3fu);
                const uint8_t b5 = static_cast<uint8_t>(px & 0x1fu);
                d[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
                d[1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
                d[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
                d[3] = 255;
                d += 4;
            }
        }
    } else {
        // 0RGB1555
        for (unsigned y = 0; y < height; ++y) {
            const uint16_t *row = reinterpret_cast<const uint16_t *>(src + y * pitch);
            uint8_t *d = dst + static_cast<size_t>(y) * width * 4;
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t px = row[x];
                const uint8_t r5 = static_cast<uint8_t>((px >> 10) & 0x1fu);
                const uint8_t g5 = static_cast<uint8_t>((px >> 5) & 0x1fu);
                const uint8_t b5 = static_cast<uint8_t>(px & 0x1fu);
                d[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
                d[1] = static_cast<uint8_t>((g5 << 3) | (g5 >> 2));
                d[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
                d[3] = 255;
                d += 4;
            }
        }
    }

    m_frameW = static_cast<int>(width);
    m_frameH = static_cast<int>(height);

    Q_EMIT frameReady(m_rgbaBuf.data(), m_frameW, m_frameH, m_aspectRatio, m_dualScreen);
}

void LibretroHost::pushAudioFrames(const int16_t *stereoFrames, size_t frames) {
    if (m_muteAudio.load(std::memory_order_relaxed) || m_fastForward || m_rewinding)
        return;
    const int vol = m_audioVolume.load(std::memory_order_relaxed);
    if (vol <= 0 || !m_audioThread.joinable())
        return;

    const size_t samples = frames * 2;
    std::lock_guard<std::mutex> lk(m_audioMtx);
    // Keep ring bounded (~120 ms max latency)
    if (m_audioFifo.size() > 16384)
        m_audioFifo.clear();
    const size_t oldSize = m_audioFifo.size();
    m_audioFifo.resize(oldSize + samples);
    if (vol >= 100) {
        std::memcpy(m_audioFifo.data() + oldSize, stereoFrames, samples * sizeof(int16_t));
    } else {
        for (size_t i = 0; i < samples; ++i)
            m_audioFifo[oldSize + i] = static_cast<int16_t>((static_cast<int>(stereoFrames[i]) * vol) / 100);
    }
}

void LibretroHost::startAudioThread(double sampleRate) {
    stopAudioThread();
    if (m_muteAudio.load())
        return;

    m_pulseDl = ::dlopen("libpulse-simple.so.0", RTLD_LAZY | RTLD_LOCAL);
    if (!m_pulseDl)
        return;

    auto paNew = reinterpret_cast<PaSimpleNewFn>(::dlsym(m_pulseDl, "pa_simple_new"));
    auto paWrite = reinterpret_cast<PaSimpleWriteFn>(::dlsym(m_pulseDl, "pa_simple_write"));
    auto paFree = reinterpret_cast<PaSimpleFreeFn>(::dlsym(m_pulseDl, "pa_simple_free"));
    if (!paNew || !paWrite || !paFree) {
        ::dlclose(m_pulseDl);
        m_pulseDl = nullptr;
        return;
    }

    const uint32_t rate = static_cast<uint32_t>(std::clamp(sampleRate, 11025.0, 96000.0));
    PaSampleSpec ss{PA_SAMPLE_S16LE, rate, 2};
    PaBufferAttr ba{};
    ba.maxlength = static_cast<uint32_t>(-1);
    ba.tlength = rate * 4 / 20; // ~50ms target buffer
    ba.prebuf = static_cast<uint32_t>(-1);
    ba.minreq = static_cast<uint32_t>(-1);
    ba.fragsize = static_cast<uint32_t>(-1);

    int err = 0;
    void *pa = paNew(nullptr, "DuoRetroid", PA_STREAM_PLAYBACK, nullptr, "Retro Game Audio", &ss, nullptr, &ba, &err);
    if (!pa) {
        ::dlclose(m_pulseDl);
        m_pulseDl = nullptr;
        return;
    }

    m_audioStop.store(false);
    m_audioThread = std::thread([this, pa, paWrite, paFree]() {
        std::vector<int16_t> chunk;
        while (!m_audioStop.load(std::memory_order_relaxed)) {
            {
                std::lock_guard<std::mutex> lk(m_audioMtx);
                if (!m_audioFifo.empty())
                    chunk.swap(m_audioFifo);
            }
            if (!chunk.empty()) {
                int werr = 0;
                paWrite(pa, chunk.data(), chunk.size() * sizeof(int16_t), &werr);
                chunk.clear();
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
        }
        paFree(pa);
    });
}

void LibretroHost::stopAudioThread() {
    m_audioStop.store(true);
    if (m_audioThread.joinable())
        m_audioThread.join();
    {
        std::lock_guard<std::mutex> lk(m_audioMtx);
        m_audioFifo.clear();
    }
    if (m_pulseDl) {
        ::dlclose(m_pulseDl);
        m_pulseDl = nullptr;
    }
}

bool LibretroHost::loadGame(const QString &corePath,
                            const RomEntry &rom,
                            const SystemSpec &sys,
                            const QString &biosDir,
                            const QString &saveDir,
                            QString &errorOut) {
    unloadGame();

    m_dlHandle = ::dlopen(corePath.toUtf8().constData(), RTLD_LAZY | RTLD_LOCAL);
    if (!m_dlHandle) {
        errorOut = QStringLiteral("Failed to load core %1: %2").arg(corePath, QString::fromUtf8(::dlerror()));
        return false;
    }

    auto sym = [this](const char *name) { return ::dlsym(m_dlHandle, name); };
    m_retroApiVersion = reinterpret_cast<unsigned (*)()>(sym("retro_api_version"));
    m_retroInit = reinterpret_cast<void (*)()>(sym("retro_init"));
    m_retroDeinit = reinterpret_cast<void (*)()>(sym("retro_deinit"));
    m_retroSetEnvironment = reinterpret_cast<void (*)(retro_environment_t)>(sym("retro_set_environment"));
    m_retroSetVideoRefresh = reinterpret_cast<void (*)(retro_video_refresh_t)>(sym("retro_set_video_refresh"));
    m_retroSetAudioSample = reinterpret_cast<void (*)(retro_audio_sample_t)>(sym("retro_set_audio_sample"));
    m_retroSetAudioSampleBatch = reinterpret_cast<void (*)(retro_audio_sample_batch_t)>(sym("retro_set_audio_sample_batch"));
    m_retroSetInputPoll = reinterpret_cast<void (*)(retro_input_poll_t)>(sym("retro_set_input_poll"));
    m_retroSetInputState = reinterpret_cast<void (*)(retro_input_state_t)>(sym("retro_set_input_state"));
    m_retroGetSystemInfo = reinterpret_cast<void (*)(struct retro_system_info *)>(sym("retro_get_system_info"));
    m_retroGetSystemAvInfo = reinterpret_cast<void (*)(struct retro_system_av_info *)>(sym("retro_get_system_av_info"));
    m_retroReset = reinterpret_cast<void (*)()>(sym("retro_reset"));
    m_retroRun = reinterpret_cast<void (*)()>(sym("retro_run"));
    m_retroSerializeSize = reinterpret_cast<size_t (*)()>(sym("retro_serialize_size"));
    m_retroSerialize = reinterpret_cast<bool (*)(void *, size_t)>(sym("retro_serialize"));
    m_retroUnserialize = reinterpret_cast<bool (*)(const void *, size_t)>(sym("retro_unserialize"));
    m_retroLoadGame = reinterpret_cast<bool (*)(const struct retro_game_info *)>(sym("retro_load_game"));
    m_retroUnloadGame = reinterpret_cast<void (*)()>(sym("retro_unload_game"));
    m_retroGetMemoryData = reinterpret_cast<void *(*)(unsigned)>(sym("retro_get_memory_data"));
    m_retroGetMemorySize = reinterpret_cast<size_t (*)(unsigned)>(sym("retro_get_memory_size"));

    if (!m_retroInit || !m_retroRun || !m_retroLoadGame || !m_retroSetEnvironment ||
        !m_retroSetVideoRefresh || !m_retroSetInputState || !m_retroGetSystemInfo || !m_retroGetSystemAvInfo) {
        errorOut = QStringLiteral("Invalid libretro core ABI: missing required symbols");
        unloadGame();
        return false;
    }

    if (m_retroApiVersion && m_retroApiVersion() != RETRO_API_VERSION) {
        errorOut = QStringLiteral("Unsupported libretro API version %1").arg(m_retroApiVersion());
        unloadGame();
        return false;
    }

    m_activeRom = rom;
    m_activeSys = sys;
    m_dualScreen = sys.dualScreen;
    m_biosDirUtf8 = biosDir.toUtf8();
    m_saveDirUtf8 = (saveDir + QLatin1Char('/') + rom.systemId).toUtf8();
    QDir().mkpath(QString::fromUtf8(m_saveDirUtf8));
    m_corePathUtf8 = corePath.toUtf8();
    m_coreVars.clear();
    m_pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;

    // For DS cores, prefer vertical top/bottom layout so DuoRetroid splits 1:1 across DSI-1 & DP-1
    if (sys.dualScreen) {
        m_coreVars.insert("melonds_screen_layout", "Top/Bottom");
        m_coreVars.insert("melonds_touch_mode", "Touch");
        m_coreVars.insert("desmume_screens_layout", "top/bottom");
        m_coreVars.insert("desmume_pointer_type", "touch");
    }

    s_active = this;
    m_retroSetEnvironment(&LibretroHost::cbEnvironment);
    m_retroSetVideoRefresh(&LibretroHost::cbVideoRefresh);
    if (m_retroSetAudioSample) m_retroSetAudioSample(&LibretroHost::cbAudioSample);
    if (m_retroSetAudioSampleBatch) m_retroSetAudioSampleBatch(&LibretroHost::cbAudioSampleBatch);
    if (m_retroSetInputPoll) m_retroSetInputPoll(&LibretroHost::cbInputPoll);
    m_retroSetInputState(&LibretroHost::cbInputState);

    struct retro_system_info sinfo{};
    m_retroGetSystemInfo(&sinfo);
    m_coreName = sinfo.library_name ? QString::fromUtf8(sinfo.library_name) : QFileInfo(corePath).baseName();

    m_retroInit();
    m_coreInited = true;

    struct retro_game_info ginfo{};
    const QByteArray romPathUtf8 = rom.filePath.toUtf8();
    ginfo.path = romPathUtf8.constData();
    m_romDataBuf.clear();
    if (!sinfo.need_fullpath) {
        QFile rf(rom.filePath);
        if (!rf.open(QIODevice::ReadOnly)) {
            errorOut = QStringLiteral("Cannot open ROM file: %1").arg(rom.filePath);
            unloadGame();
            return false;
        }
        m_romDataBuf = rf.readAll();
        ginfo.data = m_romDataBuf.constData();
        ginfo.size = static_cast<size_t>(m_romDataBuf.size());
    }

    if (!m_retroLoadGame(&ginfo)) {
        errorOut = QStringLiteral("Core %1 failed to load ROM %2").arg(m_coreName, rom.fileName);
        unloadGame();
        return false;
    }

    m_gameLoaded = true;
    struct retro_system_av_info av{};
    m_retroGetSystemAvInfo(&av);
    m_targetFps = (av.timing.fps > 10.0 && av.timing.fps < 120.0) ? av.timing.fps : 60.0;
    m_sampleRate = (av.timing.sample_rate > 8000.0 && av.timing.sample_rate < 192000.0) ? av.timing.sample_rate : 48000.0;
    m_aspectRatio = (av.geometry.aspect_ratio > 0.1f)
                        ? av.geometry.aspect_ratio
                        : ((av.geometry.base_height > 0)
                               ? (static_cast<float>(av.geometry.base_width) / static_cast<float>(av.geometry.base_height))
                               : (4.0f / 3.0f));

    loadSaveRam();
    m_rewindRing.clear();
    m_rewindTotalBytes = 0;
    m_paused = false;
    m_fastForward = false;
    m_rewinding = false;
    m_frameCount = 0;
    m_accumMs = 0.0;
    m_fpsFrames = 0;

    startAudioThread(m_sampleRate);
    m_frameClock.start();
    m_fpsClock.start();
    m_tickTimer->start();
    m_sramTimer->start();
    return true;
}

void LibretroHost::unloadGame() {
    m_tickTimer->stop();
    m_sramTimer->stop();
    stopAudioThread();

    if (m_gameLoaded) {
        flushSaveRam();
        if (m_retroUnloadGame)
            m_retroUnloadGame();
        m_gameLoaded = false;
    }
    if (m_coreInited) {
        if (m_retroDeinit)
            m_retroDeinit();
        m_coreInited = false;
    }
    if (m_dlHandle) {
        ::dlclose(m_dlHandle);
        m_dlHandle = nullptr;
    }
    if (s_active == this)
        s_active = nullptr;

    m_rewindRing.clear();
    m_rewindTotalBytes = 0;
    m_romDataBuf.clear();
    if (!m_tempExtractedRom.isEmpty()) {
        QFile::remove(m_tempExtractedRom);
        m_tempExtractedRom.clear();
    }
    clearAllInputs();
    Q_EMIT gameStopped();
}

void LibretroHost::setPaused(bool paused) {
    m_paused = paused;
    if (!paused) {
        m_frameClock.restart();
        m_accumMs = 0.0;
    }
}

void LibretroHost::setFastForward(bool enabled, int multiplier) {
    m_fastForward = enabled;
    m_fastForwardRate = std::clamp(multiplier, 2, 4);
}

void LibretroHost::setRewinding(bool enabled) {
    m_rewinding = enabled;
}

void LibretroHost::setAudioVolume(int percent) {
    m_audioVolume.store(std::clamp(percent, 0, 100), std::memory_order_relaxed);
}

void LibretroHost::resetGame() {
    if (m_gameLoaded && m_retroReset)
        m_retroReset();
}

void LibretroHost::loadSaveRam() {
    if (!m_gameLoaded || !m_retroGetMemoryData || !m_retroGetMemorySize)
        return;
    const size_t sz = m_retroGetMemorySize(RETRO_MEMORY_SAVE_RAM);
    void *ptr = m_retroGetMemoryData(RETRO_MEMORY_SAVE_RAM);
    if (!ptr || sz == 0)
        return;
    QFile f(RetroidLibrary::saveRamPathForRom(m_activeRom));
    if (f.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = f.readAll();
        if (!bytes.isEmpty())
            std::memcpy(ptr, bytes.constData(), std::min(sz, static_cast<size_t>(bytes.size())));
    }
}

void LibretroHost::flushSaveRam() {
    if (!m_gameLoaded || !m_retroGetMemoryData || !m_retroGetMemorySize)
        return;
    const size_t sz = m_retroGetMemorySize(RETRO_MEMORY_SAVE_RAM);
    const void *ptr = m_retroGetMemoryData(RETRO_MEMORY_SAVE_RAM);
    if (!ptr || sz == 0)
        return;
    QSaveFile f(RetroidLibrary::saveRamPathForRom(m_activeRom));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(static_cast<const char *>(ptr), static_cast<qint64>(sz));
        f.commit();
    }
}

bool LibretroHost::saveState(int slot, const QImage &thumbOverride) {
    if (!m_gameLoaded || !m_retroSerializeSize || !m_retroSerialize || slot < 0 || slot >= 6)
        return false;
    const size_t sz = m_retroSerializeSize();
    if (sz == 0)
        return false;
    QByteArray buf(static_cast<qsizetype>(sz), '\0');
    if (!m_retroSerialize(buf.data(), sz))
        return false;

    const auto slots = RetroidLibrary::saveSlotsForRom(m_activeRom);
    const SaveSlotInfo &info = slots.at(slot);

    QSaveFile sf(info.statePath);
    if (!sf.open(QIODevice::WriteOnly) || sf.write(buf) != buf.size() || !sf.commit())
        return false;

    const QImage thumb = thumbOverride.isNull() ? captureFrameImage(m_dualScreen) : thumbOverride;
    if (!thumb.isNull())
        thumb.scaled(QSize(240, 160), Qt::KeepAspectRatio, Qt::SmoothTransformation).save(info.thumbPath, "PNG");

    flushSaveRam();
    Q_EMIT stateSaved(slot, info.thumbPath);
    return true;
}

bool LibretroHost::loadState(int slot) {
    if (!m_gameLoaded || !m_retroUnserialize || slot < 0 || slot >= 6)
        return false;
    const auto slots = RetroidLibrary::saveSlotsForRom(m_activeRom);
    const SaveSlotInfo &info = slots.at(slot);
    QFile f(info.statePath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray buf = f.readAll();
    if (buf.isEmpty())
        return false;
    if (!m_retroUnserialize(buf.constData(), static_cast<size_t>(buf.size())))
        return false;
    Q_EMIT stateLoaded(slot);
    return true;
}

void LibretroHost::setButtonState(int retroJoypadId, bool pressed) {
    if (retroJoypadId < 0 || retroJoypadId >= 16)
        return;
    const bool prev = m_buttons[retroJoypadId];
    m_buttons[retroJoypadId] = pressed;

    // RetroArch-standard Select + button chord hotkeys (only on newly pressed edge)
    if (pressed && !prev && m_buttons[RETRO_DEVICE_ID_JOYPAD_SELECT]) {
        if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_START)
            Q_EMIT hotkeyTriggered(QStringLiteral("quick_menu"));
        else if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_R)
            Q_EMIT hotkeyTriggered(QStringLiteral("save"));
        else if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_L)
            Q_EMIT hotkeyTriggered(QStringLiteral("load"));
        else if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_R2)
            Q_EMIT hotkeyTriggered(QStringLiteral("ff"));
    }
    if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_L2 && m_buttons[RETRO_DEVICE_ID_JOYPAD_SELECT])
        m_rewinding = pressed;
}

void LibretroHost::setAnalogState(int index, int axis, int16_t value) {
    const int slot = (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT ? 2 : 0) + (axis == RETRO_DEVICE_ID_ANALOG_Y ? 1 : 0);
    if (slot >= 0 && slot < 4)
        m_analogs[slot] = value;
}

void LibretroHost::setPointerState(bool pressed, int16_t rx, int16_t ry) {
    m_pointerPressed = pressed;
    m_pointerX = rx;
    m_pointerY = ry;
}

void LibretroHost::clearAllInputs() {
    m_buttons.fill(false);
    m_analogs.fill(0);
    m_pointerPressed = false;
    m_pointerX = 0;
    m_pointerY = 0;
}

QImage LibretroHost::captureFrameImage(bool topHalfOnly) const {
    if (m_frameW <= 0 || m_frameH <= 0 || m_rgbaBuf.empty())
        return {};
    const QImage full(m_rgbaBuf.data(), m_frameW, m_frameH, m_frameW * 4, QImage::Format_RGBA8888);
    if (topHalfOnly && m_frameH >= 4)
        return full.copy(0, 0, m_frameW, m_frameH / 2);
    return full.copy();
}

void LibretroHost::onFrameTick() {
    if (!m_gameLoaded || m_paused || !m_retroRun)
        return;

    const double stepMs = 1000.0 / std::max(15.0, m_targetFps);
    const double dtMs = static_cast<double>(m_frameClock.nsecsElapsed()) * 1e-6;
    m_frameClock.restart();
    m_accumMs = std::min(m_accumMs + dtMs, stepMs * 4.0);

    const int maxSteps = m_fastForward ? m_fastForwardRate : 1;
    int stepsRun = 0;

    while (m_accumMs >= stepMs * 0.85 && stepsRun < maxSteps) {
        m_accumMs = std::max(0.0, m_accumMs - stepMs);
        QElapsedTimer runClk;
        runClk.start();

        if (m_rewinding && m_retroUnserialize && !m_rewindRing.empty()) {
            const QByteArray snap = m_rewindRing.back();
            m_rewindRing.pop_back();
            m_rewindTotalBytes -= static_cast<size_t>(snap.size());
            m_retroUnserialize(snap.constData(), static_cast<size_t>(snap.size()));
            m_retroRun();
        } else {
            m_retroRun();
            if (m_rewindEnabled && (m_frameCount % 15 == 0) && m_retroSerializeSize && m_retroSerialize) {
                const size_t sz = m_retroSerializeSize();
                if (sz > 0 && sz <= 2u * 1024u * 1024u) {
                    QByteArray snap(static_cast<qsizetype>(sz), '\0');
                    if (m_retroSerialize(snap.data(), sz)) {
                        while (!m_rewindRing.empty() &&
                               (m_rewindRing.size() >= kMaxRewindSnapshots || m_rewindTotalBytes + sz > kMaxRewindBytes)) {
                            m_rewindTotalBytes -= static_cast<size_t>(m_rewindRing.front().size());
                            m_rewindRing.pop_front();
                        }
                        m_rewindRing.push_back(std::move(snap));
                        m_rewindTotalBytes += sz;
                    }
                }
            }
        }

        m_lastFrameMs = static_cast<double>(runClk.nsecsElapsed()) * 1e-6;
        ++m_frameCount;
        ++m_fpsFrames;
        ++stepsRun;
    }

    if (m_fpsClock.elapsed() >= 500) {
        const double fps = static_cast<double>(m_fpsFrames) * 1000.0 / static_cast<double>(m_fpsClock.elapsed());
        m_fpsFrames = 0;
        m_fpsClock.restart();
        Q_EMIT statsUpdated(fps, m_lastFrameMs);
    }
}

} // namespace duoretroid
