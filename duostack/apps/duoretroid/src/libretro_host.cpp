#include "libretro_host.h"
#include "duo_haptics.h"
#include "retroid_library.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaType>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

namespace duoretroid {

namespace {

// Minimal PulseAudio Simple C ABI loaded via dlopen("libpulse-simple.so.0") for PipeWire-Pulse.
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

// Linux kernel uclamp sched_attr layout (uapi/linux/sched/types.h)
#ifndef SCHED_FLAG_KEEP_POLICY
#define SCHED_FLAG_KEEP_POLICY 0x08
#endif
#ifndef SCHED_FLAG_KEEP_PARAMS
#define SCHED_FLAG_KEEP_PARAMS 0x10
#endif
#ifndef SCHED_FLAG_UTIL_CLAMP_MIN
#define SCHED_FLAG_UTIL_CLAMP_MIN 0x20
#endif

struct DuoSchedAttr {
    uint32_t size;
    uint32_t sched_policy;
    uint64_t sched_flags;
    int32_t sched_nice;
    uint32_t sched_priority;
    uint64_t sched_runtime;
    uint64_t sched_deadline;
    uint64_t sched_period;
    uint32_t sched_util_min;
    uint32_t sched_util_max;
};

int currentTid() {
#ifdef SYS_gettid
    return static_cast<int>(::syscall(SYS_gettid));
#else
    return 0;
#endif
}

bool pinTidToRange(int tid, int firstCpu, int lastCpuInclusive) {
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu < 4)
        return false;
    const int hi = std::min<int>(static_cast<int>(ncpu) - 1, lastCpuInclusive);
    if (firstCpu > hi)
        return false;
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = firstCpu; c <= hi; ++c)
        CPU_SET(c, &set);
    return ::sched_setaffinity(static_cast<pid_t>(tid), sizeof(set), &set) == 0;
}

bool pinCurrentThreadToA73() {
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu < 8)
        return false;
    return pinTidToRange(0, 4, 7);
}

bool pinCurrentThreadToLittle() {
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu < 4)
        return false;
    return pinTidToRange(0, 0, 3);
}

bool pinCurrentThreadToCore(int cpuId) {
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu <= cpuId || cpuId < 0)
        return false;
    return pinTidToRange(0, cpuId, cpuId);
}

void restoreTidAffinityAll(int tid) {
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu <= 0)
        return;
    cpu_set_t set;
    CPU_ZERO(&set);
    for (int c = 0; c < std::min<int>(static_cast<int>(ncpu), CPU_SETSIZE); ++c)
        CPU_SET(c, &set);
    ::sched_setaffinity(static_cast<pid_t>(tid), sizeof(set), &set);
}

std::set<int> snapshotProcessTids() {
    std::set<int> tids;
    DIR *d = ::opendir("/proc/self/task");
    if (!d)
        return tids;
    while (struct dirent *ent = ::readdir(d)) {
        if (ent->d_name[0] >= '0' && ent->d_name[0] <= '9') {
            const int tid = std::atoi(ent->d_name);
            if (tid > 0)
                tids.insert(tid);
        }
    }
    ::closedir(d);
    return tids;
}

bool applyUclampMinTid(int tid, uint32_t utilMin) {
#ifdef SYS_sched_setattr
    DuoSchedAttr attr{};
    attr.size = sizeof(attr);
    attr.sched_flags = SCHED_FLAG_KEEP_POLICY | SCHED_FLAG_KEEP_PARAMS | SCHED_FLAG_UTIL_CLAMP_MIN;
    attr.sched_util_min = utilMin; // 0..1024 (640 ~= 62.5% locks A73 scheduler capacity high between frames)
    return ::syscall(SYS_sched_setattr, static_cast<pid_t>(tid), &attr, 0u) == 0;
#else
    (void)tid;
    (void)utilMin;
    return false;
#endif
}

bool applyUclampMin(uint32_t utilMin) {
    return applyUclampMinTid(0, utilMin);
}

inline void cpuSpinYield() {
#if defined(__aarch64__) || defined(__arm__)
    __asm__ __volatile__("yield" ::: "memory");
#elif defined(__x86_64__) || defined(__i386__)
    __asm__ __volatile__("pause" ::: "memory");
#else
    std::this_thread::yield();
#endif
}

// ---------------------------------------------------------------------------
// POSIX Libretro VFS V1..V3 implementation (needed by melonDS DS, Snes9x, SwanStation)
// ---------------------------------------------------------------------------
struct VfsFile {
    FILE *fp = nullptr;
    std::string path;
};

struct VfsDir {
    DIR *dir = nullptr;
    std::string basePath;
    bool includeHidden = false;
    std::string curName;
    bool curIsDir = false;
};

const char *vfsGetPath(retro_vfs_file_handle *h) {
    return h ? reinterpret_cast<VfsFile *>(h)->path.c_str() : nullptr;
}

retro_vfs_file_handle *vfsOpen(const char *path, unsigned mode, unsigned) {
    if (!path)
        return nullptr;
    const bool r = (mode & RETRO_VFS_FILE_ACCESS_READ) != 0;
    const bool w = (mode & RETRO_VFS_FILE_ACCESS_WRITE) != 0;
    const bool upd = (mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING) != 0;
    const char *fmode = "rb";
    if (r && w)
        fmode = upd ? "r+b" : "w+b";
    else if (w)
        fmode = upd ? "r+b" : "wb";
    FILE *fp = std::fopen(path, fmode);
    if (!fp && w && upd)
        fp = std::fopen(path, r ? "w+b" : "wb");
    if (!fp)
        return nullptr;
    auto *vf = new VfsFile{fp, path};
    return reinterpret_cast<retro_vfs_file_handle *>(vf);
}

int vfsClose(retro_vfs_file_handle *h) {
    if (!h)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    const int rc = vf->fp ? std::fclose(vf->fp) : 0;
    delete vf;
    return rc;
}

int64_t vfsSize(retro_vfs_file_handle *h) {
    if (!h)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    if (!vf->fp)
        return -1;
    struct stat st{};
    if (::fstat(::fileno(vf->fp), &st) == 0)
        return static_cast<int64_t>(st.st_size);
    return -1;
}

int64_t vfsTell(retro_vfs_file_handle *h) {
    if (!h)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    return vf->fp ? static_cast<int64_t>(::ftello(vf->fp)) : -1;
}

int64_t vfsSeek(retro_vfs_file_handle *h, int64_t offset, int seekPos) {
    if (!h)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    if (!vf->fp)
        return -1;
    int whence = SEEK_SET;
    if (seekPos == RETRO_VFS_SEEK_POSITION_CURRENT) whence = SEEK_CUR;
    else if (seekPos == RETRO_VFS_SEEK_POSITION_END) whence = SEEK_END;
    if (::fseeko(vf->fp, static_cast<off_t>(offset), whence) != 0)
        return -1;
    return static_cast<int64_t>(::ftello(vf->fp));
}

int64_t vfsRead(retro_vfs_file_handle *h, void *s, uint64_t len) {
    if (!h || !s)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    return vf->fp ? static_cast<int64_t>(std::fread(s, 1, static_cast<size_t>(len), vf->fp)) : -1;
}

int64_t vfsWrite(retro_vfs_file_handle *h, const void *s, uint64_t len) {
    if (!h || !s)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    return vf->fp ? static_cast<int64_t>(std::fwrite(s, 1, static_cast<size_t>(len), vf->fp)) : -1;
}

int vfsFlush(retro_vfs_file_handle *h) {
    if (!h)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    return vf->fp ? std::fflush(vf->fp) : -1;
}

int vfsRemove(const char *path) { return path ? std::remove(path) : -1; }
int vfsRename(const char *oldPath, const char *newPath) { return (oldPath && newPath) ? std::rename(oldPath, newPath) : -1; }

int64_t vfsTruncate(retro_vfs_file_handle *h, int64_t length) {
    if (!h)
        return -1;
    auto *vf = reinterpret_cast<VfsFile *>(h);
    if (!vf->fp)
        return -1;
    std::fflush(vf->fp);
    return (::ftruncate(::fileno(vf->fp), static_cast<off_t>(length)) == 0) ? 0 : -1;
}

int vfsStat(const char *path, int32_t *size) {
    if (!path)
        return 0;
    struct stat st{};
    if (::stat(path, &st) != 0)
        return 0;
    if (size)
        *size = static_cast<int32_t>(st.st_size);
    int flags = RETRO_VFS_STAT_IS_VALID;
    if (S_ISDIR(st.st_mode)) flags |= RETRO_VFS_STAT_IS_DIRECTORY;
    if (S_ISCHR(st.st_mode)) flags |= RETRO_VFS_STAT_IS_CHARACTER_SPECIAL;
    return flags;
}

int vfsMkdir(const char *dir) {
    if (!dir)
        return -1;
    if (::mkdir(dir, 0755) == 0)
        return 0;
    struct stat st{};
    if (::stat(dir, &st) == 0 && S_ISDIR(st.st_mode))
        return -2; // Already exists per Libretro VFS spec
    return -1;
}

retro_vfs_dir_handle *vfsOpendir(const char *dir, bool includeHidden) {
    if (!dir)
        return nullptr;
    DIR *d = ::opendir(dir);
    if (!d)
        return nullptr;
    auto *vd = new VfsDir{d, dir, includeHidden, {}, false};
    return reinterpret_cast<retro_vfs_dir_handle *>(vd);
}

bool vfsReaddir(retro_vfs_dir_handle *h) {
    if (!h)
        return false;
    auto *vd = reinterpret_cast<VfsDir *>(h);
    while (struct dirent *ent = ::readdir(vd->dir)) {
        const char *name = ent->d_name;
        if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0)
            continue;
        if (!vd->includeHidden && name[0] == '.')
            continue;
        vd->curName = name;
        struct stat st{};
        const std::string full = vd->basePath + "/" + name;
        vd->curIsDir = (::stat(full.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
        return true;
    }
    return false;
}

const char *vfsDirentName(retro_vfs_dir_handle *h) {
    return h ? reinterpret_cast<VfsDir *>(h)->curName.c_str() : nullptr;
}

bool vfsDirentIsDir(retro_vfs_dir_handle *h) {
    return h ? reinterpret_cast<VfsDir *>(h)->curIsDir : false;
}

int vfsClosedir(retro_vfs_dir_handle *h) {
    if (!h)
        return -1;
    auto *vd = reinterpret_cast<VfsDir *>(h);
    if (vd->dir)
        ::closedir(vd->dir);
    delete vd;
    return 0;
}

retro_vfs_interface kVfsInterface = {
    &vfsGetPath, &vfsOpen, &vfsClose, &vfsSize, &vfsTell, &vfsSeek,
    &vfsRead, &vfsWrite, &vfsFlush, &vfsRemove, &vfsRename,
    &vfsTruncate, &vfsStat, &vfsMkdir, &vfsOpendir, &vfsReaddir,
    &vfsDirentName, &vfsDirentIsDir, &vfsClosedir
};

// Minimal ZIP reader helpers for automatic .zip ROM extraction
uint16_t rdLe16(const uchar *p) { return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8); }
uint32_t rdLe32(const uchar *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool inflateZipEntry(const uchar *src, size_t srcLen, size_t expectedOut, QByteArray &out) {
    out.resize(static_cast<qsizetype>(expectedOut));
    z_stream zs{};
    zs.next_in = const_cast<Bytef *>(reinterpret_cast<const Bytef *>(src));
    zs.avail_in = static_cast<uInt>(srcLen);
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = static_cast<uInt>(expectedOut);
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
        return false;
    const int rc = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (rc != Z_STREAM_END)
        return false;
    out.resize(static_cast<qsizetype>(zs.total_out));
    return true;
}

constexpr size_t kMaxRewindSnapshots = 60;
constexpr size_t kMaxRewindBytes = 24u * 1024u * 1024u;
constexpr size_t kMaxAutoRewindStateBytes = 1536u * 1024u; // Skip auto-rewind on multi-MB DS/PS1 states

} // namespace

LibretroHost *LibretroHost::s_active = nullptr;

LibretroHost::LibretroHost(QObject *parent)
    : QObject(parent),
      m_sramTimer(new QTimer(this)),
      m_audioRing(kAudioRingFrames * 2, 0) {
    qRegisterMetaType<std::shared_ptr<const duoretroid::FramePacket>>();
    for (auto &a : m_analogs)
        a.store(0, std::memory_order_relaxed);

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
        const uint16_t mask = s_active->m_buttonMask.load(std::memory_order_relaxed);
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
            return static_cast<int16_t>(mask);
        return (id < 16 && ((mask >> id) & 1u)) ? 1 : 0;
    }
    if (baseDev == RETRO_DEVICE_ANALOG) {
        const int slot = (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT ? 2 : 0) + (id == RETRO_DEVICE_ID_ANALOG_Y ? 1 : 0);
        return (slot >= 0 && slot < 4) ? s_active->m_analogs[slot].load(std::memory_order_relaxed) : 0;
    }
    if (baseDev == RETRO_DEVICE_POINTER) {
        if (id == RETRO_DEVICE_ID_POINTER_X) return s_active->m_pointerX.load(std::memory_order_relaxed);
        if (id == RETRO_DEVICE_ID_POINTER_Y) return s_active->m_pointerY.load(std::memory_order_relaxed);
        if (id == RETRO_DEVICE_ID_POINTER_PRESSED) return s_active->m_pointerPressed.load(std::memory_order_relaxed) ? 1 : 0;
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
    // Throttle runaway core warning storms (e.g. corrupt savestate CPSR loops) so stderr never stalls emulation.
    static std::atomic<uint64_t> s_logCount{0};
    const uint64_t n = s_logCount.fetch_add(1, std::memory_order_relaxed);
    if (n >= 200 && (n % 1000) != 0)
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
    case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
        if (!data) return false;
        auto *info = static_cast<struct retro_vfs_interface_info *>(data);
        if (info->required_interface_version <= 3) {
            info->iface = &kVfsInterface;
            return true;
        }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
        if (data) {
            int mask = 0;
            if (!m_suppressVideo) mask |= 1; // Bit 0 = video
            if (!m_suppressAudio) mask |= 2; // Bit 1 = audio
            *static_cast<int *>(data) = mask;
        }
        return true;
    case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
        if (data) *static_cast<bool *>(data) = m_fastForward.load(std::memory_order_relaxed);
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        if (data) *static_cast<unsigned *>(data) = 0; // English
        return true;
    case RETRO_ENVIRONMENT_GET_USERNAME:
        if (data) *static_cast<const char **>(data) = "DuoPlayer";
        return true;
    case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
        if (data) *static_cast<unsigned *>(data) = 1;
        return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        if (data) *static_cast<unsigned *>(data) = 2;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        if (!data) return false;
        const auto *vars = static_cast<const struct retro_variable *>(data);
        while (vars && vars->key) {
            if (vars->value && !m_coreVars.contains(vars->key)) {
                QByteArray val(vars->value);
                const int semi = val.indexOf(';');
                if (semi >= 0) {
                    val = val.mid(semi + 1).trimmed();
                    const int pipe = val.indexOf('|');
                    if (pipe >= 0) val = val.left(pipe).trimmed();
                }
                m_coreVars.insert(QByteArray(vars->key), val);
            }
            ++vars;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL: {
        const struct retro_core_option_definition *defs =
            (cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL && data)
                ? static_cast<const struct retro_core_options_intl *>(data)->us
                : static_cast<const struct retro_core_option_definition *>(data);
        while (defs && defs->key) {
            if (!m_coreVars.contains(defs->key)) {
                const char *dv = defs->default_value ? defs->default_value : defs->values[0].value;
                if (dv)
                    m_coreVars.insert(QByteArray(defs->key), QByteArray(dv));
            }
            ++defs;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL: {
        const struct retro_core_options_v2 *v2 =
            (cmd == RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL && data)
                ? static_cast<const struct retro_core_options_v2_intl *>(data)->us
                : static_cast<const struct retro_core_options_v2 *>(data);
        const struct retro_core_option_v2_definition *defs = v2 ? v2->definitions : nullptr;
        while (defs && defs->key) {
            if (!m_coreVars.contains(defs->key)) {
                const char *dv = defs->default_value ? defs->default_value : defs->values[0].value;
                if (dv)
                    m_coreVars.insert(QByteArray(defs->key), QByteArray(dv));
            }
            ++defs;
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
    case RETRO_ENVIRONMENT_SET_HW_RENDER:
        // Record that this core requested a 3D HW context (routed to RetroArch Turnip Vulkan 1.3!)
        m_requestedHwRender = true;
        return false;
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
    case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
        if (data) {
            const auto *m = static_cast<const struct retro_message_ext *>(data);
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
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
    case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
        return true;
    default:
        return false;
    }
}

void LibretroHost::handleVideo(const void *data, unsigned width, unsigned height, size_t pitch) {
    if (m_suppressVideo || !data || width == 0 || height == 0)
        return; // Headless Run-Ahead frame N or dupe frame

    const auto presentT0 = std::chrono::steady_clock::now();

    // Reuse an idle FramePacket slot from our 4-slot pool when refcount == 1 (0 per-frame heap alloc!)
    std::shared_ptr<FramePacket> pkt;
    for (auto &slot : m_packetPool) {
        if (!slot) {
            slot = std::make_shared<FramePacket>();
            pkt = slot;
            break;
        }
        if (slot.use_count() == 1) {
            pkt = slot;
            break;
        }
    }
    if (!pkt)
        pkt = std::make_shared<FramePacket>();
    pkt->width = static_cast<int>(width);
    pkt->height = static_cast<int>(height);
    pkt->aspect = m_aspectRatio;
    pkt->dualScreen = m_dualScreen;
    pkt->sequence = ++m_frameSeq;

    const uint8_t *src = static_cast<const uint8_t *>(data);

    // Zero CPU pixel-conversion fast path for RGB565 & XRGB8888 (99% of all libretro cores!)
    if (m_pixelFormat == RETRO_PIXEL_FORMAT_RGB565) {
        pkt->format = FramePixelFormat::Rgb565;
        const size_t rowBytes = static_cast<size_t>(width) * 2;
        pkt->pitchBytes = static_cast<int>(rowBytes);
        pkt->pixels.resize(rowBytes * height);
        if (pitch == rowBytes) {
            std::memcpy(pkt->pixels.data(), src, rowBytes * height);
        } else {
            for (unsigned y = 0; y < height; ++y)
                std::memcpy(pkt->pixels.data() + y * rowBytes, src + y * pitch, rowBytes);
        }
    } else if (m_pixelFormat == RETRO_PIXEL_FORMAT_XRGB8888) {
        pkt->format = FramePixelFormat::Xrgb8888;
        const size_t rowBytes = static_cast<size_t>(width) * 4;
        pkt->pitchBytes = static_cast<int>(rowBytes);
        pkt->pixels.resize(rowBytes * height);
        if (pitch == rowBytes) {
            std::memcpy(pkt->pixels.data(), src, rowBytes * height);
        } else {
            for (unsigned y = 0; y < height; ++y)
                std::memcpy(pkt->pixels.data() + y * rowBytes, src + y * pitch, rowBytes);
        }
    } else {
        // Legacy 0RGB1555 -> packed RGB565 (2 Bpp, fast bit-op)
        pkt->format = FramePixelFormat::Rgb565;
        pkt->pitchBytes = static_cast<int>(width) * 2;
        pkt->pixels.resize(static_cast<size_t>(width) * height * 2);
        auto *dst16 = reinterpret_cast<uint16_t *>(pkt->pixels.data());
        for (unsigned y = 0; y < height; ++y) {
            const auto *row = reinterpret_cast<const uint16_t *>(src + y * pitch);
            uint16_t *d = dst16 + static_cast<size_t>(y) * width;
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t px = row[x];
                const uint16_t r5 = (px >> 10) & 0x1fu;
                const uint16_t g5 = (px >> 5) & 0x1fu;
                const uint16_t b5 = px & 0x1fu;
                d[x] = static_cast<uint16_t>((r5 << 11) | (g5 << 6) | ((g5 >> 4) << 5) | b5);
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(m_frameMtx);
        m_latestPacket = pkt;
    }

    Q_EMIT framePacketReady(std::move(pkt));

    const double presentMs = std::chrono::duration<double, std::milli>(
                                 std::chrono::steady_clock::now() - presentT0)
                                 .count();
    m_lastPresentMs.store(presentMs, std::memory_order_relaxed);
}

void LibretroHost::pushAudioFrames(const int16_t *stereoFrames, size_t frames) {
    if (m_suppressAudio ||
        m_muteAudio.load(std::memory_order_relaxed) ||
        m_fastForward.load(std::memory_order_relaxed) ||
        m_rewinding.load(std::memory_order_relaxed)) {
        return;
    }
    const int vol = m_audioVolume.load(std::memory_order_relaxed);
    if (vol <= 0 || !m_audioThread.joinable() || frames == 0)
        return;

    uint32_t wr = m_audioWritePos.load(std::memory_order_relaxed);
    const uint32_t rd = m_audioReadPos.load(std::memory_order_acquire);
    const uint32_t mask = static_cast<uint32_t>(kAudioRingFrames - 1);
    const uint32_t avail = (wr - rd) & mask;

    // 1:1 VBlank-aware Dynamic Rate Control (DRC):
    // Feed-forward ratio locks audio cleanly to DSI-1 hardware VBlank cadence (59.812-60.0 Hz:
    // -0.023% NDS, +0.14% GBA, -0.48% SNES — pitch-inaudible!) + gentle ring-fill feedback eliminates underruns!
    double baseRatio = 1.0;
    if (m_vblankLiveActive.load(std::memory_order_relaxed)) {
        const double panelHz = m_measuredVblankHz.load(std::memory_order_relaxed);
        if (panelHz >= 50.0 && panelHz <= 72.0 && m_targetFps >= 50.0 && m_targetFps <= 72.0) {
            baseRatio = std::clamp(m_targetFps / panelHz, 0.988, 1.012);
        }
    }
    const double fill = static_cast<double>(avail) / static_cast<double>(kAudioRingFrames);
    const double targetFill = 0.30;
    const double err = targetFill - fill; // >0 = ring getting empty (stretch slightly), <0 = filling up (compress)
    m_drcRatio = std::clamp(baseRatio * (1.0 + err * 0.010), 0.985, 1.015);

    const double step = 1.0 / m_drcRatio;
    double pos = m_drcFrac;
    const size_t total = frames;

    auto writeSample = [&](int16_t l, int16_t r) {
        const uint32_t nextWr = (wr + 1) & mask;
        if (nextWr == rd)
            return; // Ring full — smoothly drop rather than harsh clear!
        if (vol < 100) {
            l = static_cast<int16_t>((static_cast<int>(l) * vol) / 100);
            r = static_cast<int16_t>((static_cast<int>(r) * vol) / 100);
        }
        m_audioRing[wr * 2] = l;
        m_audioRing[wr * 2 + 1] = r;
        wr = nextWr;
    };

    while (pos < static_cast<double>(total)) {
        const int idx = static_cast<int>(std::floor(pos));
        const double frac = pos - static_cast<double>(idx);
        int16_t l0 = (idx < 0) ? m_drcPrevL : stereoFrames[static_cast<size_t>(idx) * 2];
        int16_t r0 = (idx < 0) ? m_drcPrevR : stereoFrames[static_cast<size_t>(idx) * 2 + 1];
        const size_t idx1 = std::min(total - 1, static_cast<size_t>(std::max(0, idx + 1)));
        int16_t l1 = stereoFrames[idx1 * 2];
        int16_t r1 = stereoFrames[idx1 * 2 + 1];
        const auto ol = static_cast<int16_t>(l0 + frac * (l1 - l0));
        const auto orr = static_cast<int16_t>(r0 + frac * (r1 - r0));
        writeSample(ol, orr);
        pos += step;
    }

    m_drcFrac = pos - static_cast<double>(total);
    m_drcPrevL = stereoFrames[(total - 1) * 2];
    m_drcPrevR = stereoFrames[(total - 1) * 2 + 1];

    m_audioWritePos.store(wr, std::memory_order_release);
    m_audioWakeCv.notify_one();
}

void LibretroHost::startAudioThread(double sampleRate) {
    stopAudioThread();
    if (m_muteAudio.load(std::memory_order_relaxed))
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
    const uint32_t targetBytes = (rate * 4u * 24u) / 1000u; // ~24 ms low-latency target buffer
    ba.maxlength = targetBytes * 3u;
    ba.tlength = targetBytes;
    ba.prebuf = targetBytes / 2u;
    ba.minreq = targetBytes / 3u;
    ba.fragsize = static_cast<uint32_t>(-1);

    int err = 0;
    void *pa = paNew(nullptr, "DuoRetroid", PA_STREAM_PLAYBACK, nullptr, "Retro Game Audio", &ss, nullptr, &ba, &err);
    if (!pa) {
        ::dlclose(m_pulseDl);
        m_pulseDl = nullptr;
        return;
    }

    m_audioWritePos.store(0, std::memory_order_relaxed);
    m_audioReadPos.store(0, std::memory_order_relaxed);
    m_audioUnderruns.store(0, std::memory_order_relaxed);
    m_drcFrac = 0.0;
    m_drcRatio = 1.0;
    m_drcPrevL = 0;
    m_drcPrevR = 0;

    m_audioStop.store(false, std::memory_order_release);
    m_audioThread = std::thread([this, pa, paWrite, paFree]() {
        ::pthread_setname_np(::pthread_self(), "duoretro-aud");
        m_audioTid.store(currentTid(), std::memory_order_relaxed);
        // Keep PipeWire/audio playback strictly on LITTLE A53 cores 0-3 (never preempts A73 or wakes BIG cluster!)
        pinCurrentThreadToLittle();
        std::vector<int16_t> chunk;
        chunk.reserve(2048);
        const uint32_t mask = static_cast<uint32_t>(kAudioRingFrames - 1);

        while (!m_audioStop.load(std::memory_order_acquire)) {
            uint32_t rd = m_audioReadPos.load(std::memory_order_relaxed);
            const uint32_t wr = m_audioWritePos.load(std::memory_order_acquire);
            const uint32_t avail = (wr - rd) & mask;

            if (avail > 0) {
                const uint32_t take = std::min<uint32_t>(avail, 1024u);
                chunk.resize(take * 2u);
                for (uint32_t i = 0; i < take; ++i) {
                    const uint32_t idx = (rd + i) & mask;
                    chunk[i * 2u] = m_audioRing[idx * 2u];
                    chunk[i * 2u + 1u] = m_audioRing[idx * 2u + 1u];
                }
                m_audioReadPos.store((rd + take) & mask, std::memory_order_release);
                int werr = 0;
                paWrite(pa, chunk.data(), chunk.size() * sizeof(int16_t), &werr);
            } else {
                std::unique_lock<std::mutex> lk(m_audioWakeMtx);
                m_audioWakeCv.wait_for(lk, std::chrono::milliseconds(8), [this]() {
                    return m_audioStop.load(std::memory_order_acquire) ||
                           m_audioWritePos.load(std::memory_order_acquire) != m_audioReadPos.load(std::memory_order_relaxed);
                });
            }
        }
        paFree(pa);
    });
}

void LibretroHost::stopAudioThread() {
    m_audioStop.store(true, std::memory_order_release);
    m_audioWakeCv.notify_all();
    if (m_audioThread.joinable())
        m_audioThread.join();
    m_audioWritePos.store(0, std::memory_order_relaxed);
    m_audioReadPos.store(0, std::memory_order_relaxed);
    if (m_pulseDl) {
        ::dlclose(m_pulseDl);
        m_pulseDl = nullptr;
    }
}

bool LibretroHost::extractRomFromZipIfNeeded(const QString &zipPath, const QString &validExts, QString &outTempPath) {
    if (!zipPath.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
        return false;
    QFile f(zipPath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = f.readAll();
    const uchar *buf = reinterpret_cast<const uchar *>(bytes.constData());
    const size_t len = static_cast<size_t>(bytes.size());
    if (len < 22)
        return false;

    size_t eocd = len - 22;
    const size_t minSearch = (len > 65557) ? (len - 65557) : 0;
    bool foundEocd = false;
    while (true) {
        if (buf[eocd] == 0x50 && buf[eocd + 1] == 0x4b && buf[eocd + 2] == 0x05 && buf[eocd + 3] == 0x06) {
            foundEocd = true;
            break;
        }
        if (eocd == minSearch)
            break;
        --eocd;
    }
    if (!foundEocd)
        return false;

    QStringList allowed;
    for (const QString &e : validExts.split(QLatin1Char('|'), Qt::SkipEmptyParts))
        allowed.append(e.trimmed().toLower());

    const uint16_t entries = rdLe16(buf + eocd + 10);
    size_t pos = rdLe32(buf + eocd + 16);
    for (uint16_t i = 0; i < entries && pos + 46 <= len; ++i) {
        if (buf[pos] != 0x50 || buf[pos + 1] != 0x4b || buf[pos + 2] != 0x01 || buf[pos + 3] != 0x02)
            break;
        const uint16_t method = rdLe16(buf + pos + 10);
        const uint32_t compSize = rdLe32(buf + pos + 20);
        const uint32_t uncompSize = rdLe32(buf + pos + 24);
        const uint16_t nameLen = rdLe16(buf + pos + 28);
        const uint16_t extraLen = rdLe16(buf + pos + 30);
        const uint16_t commentLen = rdLe16(buf + pos + 32);
        const uint32_t localOff = rdLe32(buf + pos + 42);
        if (pos + 46 + nameLen > len)
            break;
        const QString entryName = QString::fromUtf8(reinterpret_cast<const char *>(buf + pos + 46), nameLen);
        pos += 46 + nameLen + extraLen + commentLen;

        if (entryName.endsWith(QLatin1Char('/')) || uncompSize == 0)
            continue;
        const QString ext = QFileInfo(entryName).suffix().toLower();
        if (!allowed.isEmpty() && !allowed.contains(ext))
            continue;
        if (localOff + 30 > len)
            continue;
        const uint16_t lNameLen = rdLe16(buf + localOff + 26);
        const uint16_t lExtraLen = rdLe16(buf + localOff + 28);
        const size_t dataOff = localOff + 30 + lNameLen + lExtraLen;
        if (dataOff + compSize > len)
            continue;

        QByteArray raw;
        if (method == 0)
            raw = QByteArray(reinterpret_cast<const char *>(buf + dataOff), static_cast<qsizetype>(compSize));
        else if (method == 8) {
            if (!inflateZipEntry(buf + dataOff, compSize, uncompSize, raw))
                continue;
        } else {
            continue;
        }

        const QString tmpDir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/duoretroid_zip");
        QDir().mkpath(tmpDir);
        outTempPath = tmpDir + QLatin1Char('/') + QFileInfo(entryName).fileName();
        QSaveFile sf(outTempPath);
        if (sf.open(QIODevice::WriteOnly) && sf.write(raw) == raw.size() && sf.commit())
            return true;
    }
    return false;
}

void LibretroHost::applySm6125CoreDefaults(QHash<QByteArray, QByteArray> &vars,
                                           const SystemSpec &sys,
                                           const RomEntry &rom,
                                           const QString &corePath) {
    const QString baseCore = QFileInfo(corePath).baseName().toLower();
    const QString sysId = sys.id.trimmed().toLower();

    // 8/16-bit lightweight defaults
    if (sysId == QLatin1String("gb") || sysId == QLatin1String("gbc") || baseCore.contains(QLatin1String("gambatte"))) {
        vars.insert("gambatte_gb_bootloader", "enabled");
        vars.insert("gambatte_gb_hwmode", "Auto");
        vars.insert("gambatte_gb_colorization", "auto");
        vars.insert("gambatte_gbc_color_correction", "GBC only");
        vars.insert("gambatte_gbc_color_correction_mode", "accurate");
        vars.insert("gambatte_mix_frames", "lcd_ghosting_fast");
        vars.insert("gambatte_audio_resampler", "sinc");
    }
    if (sysId == QLatin1String("gba") || baseCore.contains(QLatin1String("mgba"))) {
        vars.insert("mgba_use_bios", "ON");
        vars.insert("mgba_skip_bios", "OFF");
        vars.insert("mgba_idle_optimization", "Remove Known");
        vars.insert("mgba_frameskip", "0");
    }
    if (sysId == QLatin1String("snes") || baseCore.contains(QLatin1String("snes9x"))) {
        vars.insert("snes9x_frameskip", "disabled");
        vars.insert("snes9x_overclock_cycles", "disabled");
        vars.insert("snes9x_reduce_sprite_flicker", "disabled");
    }
    if (sysId == QLatin1String("megadrive") || baseCore.contains(QLatin1String("genesis_plus_gx"))) {
        vars.insert("genesis_plus_gx_render", "single field");
        vars.insert("genesis_plus_gx_audio_filter", "low-pass");
        vars.insert("genesis_plus_gx_frameskip", "disabled");
    }
    if (sysId == QLatin1String("nes") || baseCore.contains(QLatin1String("nestopia"))) {
        vars.insert("nestopia_nospritelimit", "disabled");
        vars.insert("nestopia_favored_system", "auto");
        vars.insert("nestopia_blargg_ntsc_filter", "disabled");
    }

    // PlayStation 1 (ARM64 dynarec, threaded SPU/renderer, 1x native default for locked 60 FPS)
    if (sysId == QLatin1String("psx") || baseCore.contains(QLatin1String("pcsx_rearmed")) ||
        baseCore.contains(QLatin1String("swanstation"))) {
        vars.insert("pcsx_rearmed_drc", "enabled");
        vars.insert("pcsx_rearmed_spu_thread", "enabled");
        vars.insert("pcsx_rearmed_neon_enhancement_enable", "disabled");
        vars.insert("pcsx_rearmed_neon_interlace_enable", "disabled");
        vars.insert("pcsx_rearmed_frameskip_type", "disabled");
        vars.insert("pcsx_rearmed_show_bios_bootlogo", "disabled");
        vars.insert("swanstation_CPU_ExecutionMode", "Recompiler");
        vars.insert("swanstation_GPU_ResolutionScale", "1");
        vars.insert("swanstation_GPU_ThreadedPresentation", "true");
        vars.insert("duckstation_CPU.ExecutionMode", "Recompiler");
        vars.insert("duckstation_GPU.ResolutionScale", "1");
        vars.insert("duckstation_GPU.UseThread", "true");
    }

    // Sega Dreamcast (Flycast: threaded renderer, per-triangle sorting, 640x480, mipmapping off)
    if (sysId == QLatin1String("dc") || baseCore.contains(QLatin1String("flycast"))) {
        vars.insert("reicast_threaded_rendering", "enabled");
        vars.insert("reicast_alpha_sorting", "per-triangle (normal)");
        vars.insert("reicast_internal_resolution", "640x480");
        vars.insert("reicast_mipmapping", "disabled");
        vars.insert("reicast_frame_skipping", "disabled");
    }

    // Nintendo 64 (Mupen64Plus-Next: ARM64 dynarec, GLideN64, threaded renderer, 4:3 640x480)
    if (sysId == QLatin1String("n64") || baseCore.contains(QLatin1String("mupen64plus"))) {
        vars.insert("mupen64plus-cpucore", "dynamic_recompiler");
        vars.insert("mupen64plus-rdp-plugin", "gliden64");
        vars.insert("mupen64plus-EnableLODEmulation", "False");
        vars.insert("mupen64plus-ThreadedRenderer", "True");
        vars.insert("mupen64plus-43screensize", "640x480");
        vars.insert("mupen64plus-aspect", "4:3");
    }

    // PlayStation Portable (libretro PPSSPP fallback: Turnip Vulkan, ARM64 JIT, fastmem, 2x 960x544)
    if (sysId == QLatin1String("psp") || baseCore.contains(QLatin1String("ppsspp"))) {
        vars.insert("ppsspp_backend", "vulkan");
        vars.insert("ppsspp_cpu_core", "jit");
        vars.insert("ppsspp_fast_memory", "enabled");
        vars.insert("ppsspp_internal_resolution", "960x544");
        vars.insert("ppsspp_separate_io_thread", "enabled");
        vars.insert("ppsspp_auto_frameskip", "disabled");
    }

    // Nintendo DS / DSi (vertical top/bottom split, touch mode, JIT + threaded software renderer)
    if (sys.dualScreen || sysId == QLatin1String("nds") || sysId == QLatin1String("dsi") ||
        baseCore.contains(QLatin1String("melonds"))) {
        const bool isDsiRom = rom.fileName.endsWith(QLatin1String(".dsi"), Qt::CaseInsensitive) ||
                              sysId == QLatin1String("dsi");
        const bool isMelonDsDs = baseCore.contains(QLatin1String("melondsds"));
        vars.insert("melonds_screen_layout", "Top/Bottom");
        vars.insert("melonds_screen_layout1", "top-bottom");
        vars.insert("melonds_touch_mode", isMelonDsDs ? "auto" : "Touch");
        vars.insert("melonds_jit_enable", "enabled");
        vars.insert("melonds_jit_branch_optimisations", "enabled");
        vars.insert("melonds_jit_literal_optimisations", "enabled");
        vars.insert("melonds_jit_fast_memory", "enabled");
        vars.insert("melonds_jit_block_size", "32");
        vars.insert("melonds_threaded_renderer", "enabled");
        vars.insert("melonds_render_mode", "software");
        vars.insert("melonds_sysfile_mode", "native");
        vars.insert("melonds_firmware_nds_path", "firmware.bin");
        vars.insert("melonds_boot_mode", "direct");
        vars.insert("melonds_boot_directly", "enabled");
        vars.insert("melonds_console_mode", isDsiRom ? "dsi" : "ds");
        vars.insert("melonds_audio_interpolation", isMelonDsDs ? "linear" : "Linear");
        vars.insert("desmume_screens_layout", "top/bottom");
        vars.insert("desmume_pointer_type", "touch");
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
    m_isMelonDs = corePath.contains(QLatin1String("melonds"), Qt::CaseInsensitive) ||
                  sys.dualScreen ||
                  sys.id.compare(QLatin1String("nds"), Qt::CaseInsensitive) == 0 ||
                  sys.id.compare(QLatin1String("dsi"), Qt::CaseInsensitive) == 0;
    m_ecoLittleMode = !m_isMelonDs && isLightweight2DSystem(sys.id) &&
                      (m_perfMode != PerformanceMode::Always);
    m_requestedHwRender = false;
    m_biosDirUtf8 = biosDir.toUtf8();
    m_saveDirUtf8 = (saveDir + QLatin1Char('/') + rom.systemId).toUtf8();
    QDir().mkpath(QString::fromUtf8(m_saveDirUtf8));
    m_corePathUtf8 = corePath.toUtf8();
    m_coreVars.clear();
    m_pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;
    m_suppressVideo = false;
    m_suppressAudio = false;
    m_runAheadDirty = false;
    m_runAheadAutoBypassed = false;
    m_runAheadEligible = false;
    m_runAheadBuf.clear();

    // Snapshot existing process TIDs before retro_init/load_game so melondsds worker threads can be pinned to A73 5-6!
    m_preCoreTids = snapshotProcessTids();
    m_pinnedWorkerTids.clear();
    m_mainUiTid = currentTid();
    if (m_ecoLittleMode || m_isMelonDs) {
        // Keep Qt UI / Wayland presentation on LITTLE A53 0-3 so A73 stays power-gated (2D) or dedicated to ARM9+3D (NDS)
        pinTidToRange(m_mainUiTid, 0, 3);
    }

    // Optimal SM6125 defaults for all supported retro cores
    applySm6125CoreDefaults(m_coreVars, sys, rom, corePath);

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

    QString effectiveRomPath = rom.filePath;
    if (!sinfo.block_extract && rom.filePath.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)) {
        QString extracted;
        const QString validExts = sinfo.valid_extensions ? QString::fromUtf8(sinfo.valid_extensions) : QString{};
        if (extractRomFromZipIfNeeded(rom.filePath, validExts, extracted)) {
            m_tempExtractedRom = extracted;
            effectiveRomPath = extracted;
        }
    }

    struct retro_game_info ginfo{};
    const QByteArray romPathUtf8 = effectiveRomPath.toUtf8();
    ginfo.path = romPathUtf8.constData();
    m_romDataBuf.clear();
    if (!sinfo.need_fullpath) {
        QFile rf(effectiveRomPath);
        if (!rf.open(QIODevice::ReadOnly)) {
            errorOut = QStringLiteral("Cannot open ROM file: %1").arg(effectiveRomPath);
            unloadGame();
            return false;
        }
        m_romDataBuf = rf.readAll();
        ginfo.data = m_romDataBuf.constData();
        ginfo.size = static_cast<size_t>(m_romDataBuf.size());
    }

    if (!m_retroLoadGame(&ginfo)) {
        errorOut = m_requestedHwRender
                       ? QStringLiteral("Core %1 requires hardware rendering").arg(m_coreName)
                       : QStringLiteral("Failed to load %1").arg(rom.fileName);
        unloadGame();
        return false;
    }

    m_gameLoaded.store(true, std::memory_order_release);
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
    m_rewindAutoThrottled = false;
    m_rewindStride = 15;
    m_paused.store(false, std::memory_order_release);
    m_fastForward.store(false, std::memory_order_release);
    m_rewinding.store(false, std::memory_order_release);
    m_frameCount.store(0, std::memory_order_relaxed);
    m_frameSeq = 0;

    // Reset VBlank sync & DP-1 Dirty-Screen counters
    m_vblankSeq.store(0, std::memory_order_relaxed);
    m_lastPaintedSeq.store(0, std::memory_order_relaxed);
    m_lastVblankNs.store(0, std::memory_order_relaxed);
    m_measuredVblankHz.store(59.812, std::memory_order_relaxed);
    m_vblankLiveActive.store(false, std::memory_order_relaxed);
    m_dp1Presented.store(0, std::memory_order_relaxed);
    m_dp1Skipped.store(0, std::memory_order_relaxed);

    // Check 1-Frame Predictive Run-Ahead eligibility (fast 2D cores with state <= 4 MiB, NOT dual-screen NDS)
    constexpr size_t kMaxRunAheadStateBytes = 4u * 1024u * 1024u;
    if (!m_dualScreen && !m_isMelonDs && isLightweight2DSystem(sys.id) &&
        m_retroSerializeSize && m_retroSerialize && m_retroUnserialize) {
        const size_t serSz = m_retroSerializeSize();
        if (serSz > 0 && serSz <= kMaxRunAheadStateBytes) {
            m_runAheadBuf.resize(serSz);
            m_runAheadEligible = true;
        }
    }

    startAudioThread(m_sampleRate);

    // Pin any melondsds rasterizer threads spawned during retro_init / retro_load_game to A73 cores 5-6
    if (m_isMelonDs)
        pinNewMelondsWorkerThreads();

    // Launch dedicated real-time emulation thread (Eco-60 LITTLE 0-3 for 2D, A73 Core 4 for NDS!)
    m_emuStop.store(false, std::memory_order_release);
    m_emuThread = std::thread(&LibretroHost::emuThreadLoop, this);
    m_sramTimer->start();
    return true;
}

void LibretroHost::unloadGame() {
    m_sramTimer->stop();

    if (m_emuThread.joinable()) {
        m_emuStop.store(true, std::memory_order_release);
        m_cmdCv.notify_all();
        m_vblankCv.notify_all();
        m_emuThread.join();
    }

    stopAudioThread();

    if (m_gameLoaded.exchange(false, std::memory_order_acq_rel)) {
        restoreRunAheadStateUnlocked();
        flushSaveRamUnlocked();
        if (m_retroUnloadGame)
            m_retroUnloadGame();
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

    if (m_mainUiTid > 0) {
        restoreTidAffinityAll(m_mainUiTid);
        applyUclampMinTid(m_mainUiTid, 0);
        m_mainUiTid = 0;
    }
    m_emuTid.store(0, std::memory_order_relaxed);
    m_audioTid.store(0, std::memory_order_relaxed);
    m_preCoreTids.clear();
    m_pinnedWorkerTids.clear();
    m_runAheadBuf.clear();
    m_runAheadEligible = false;
    m_runAheadDirty = false;
    m_suppressVideo = false;
    m_suppressAudio = false;
    for (auto &slot : m_packetPool)
        slot.reset();

    {
        std::lock_guard<std::mutex> lk(m_frameMtx);
        m_latestPacket.reset();
    }
    {
        std::lock_guard<std::mutex> lk(m_statsMtx);
        m_stats = HostFrameStats{};
    }
    m_lastPresentMs.store(0.0, std::memory_order_relaxed);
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

bool LibretroHost::runOnEmuThreadSync(std::function<bool()> fn) {
    if (!m_emuThread.joinable() || m_emuStop.load(std::memory_order_acquire))
        return fn();
    std::unique_lock<std::mutex> lk(m_cmdMtx);
    m_pendingCmd = std::move(fn);
    m_pendingCmdDone = false;
    m_cmdCv.notify_one();
    m_vblankCv.notify_one();
    m_cmdCv.wait(lk, [this]() { return m_pendingCmdDone || m_emuStop.load(std::memory_order_acquire); });
    return m_pendingCmdResult;
}

void LibretroHost::setPaused(bool paused) {
    m_paused.store(paused, std::memory_order_release);
    m_cmdCv.notify_one();
    m_vblankCv.notify_one();
}

void LibretroHost::notifyVBlank(int64_t monotonicNs, uint64_t paintedSeq) {
    const int64_t prevNs = m_lastVblankNs.exchange(monotonicNs, std::memory_order_relaxed);
    if (prevNs > 0 && monotonicNs > prevNs) {
        const double dtMs = static_cast<double>(monotonicNs - prevNs) * 1e-6;
        // Accept genuine ~50..72 Hz panel VBlank intervals for smooth EMA refresh estimation
        if (dtMs >= 13.5 && dtMs <= 20.5) {
            const double instHz = 1000.0 / dtMs;
            const double curHz = m_measuredVblankHz.load(std::memory_order_relaxed);
            m_measuredVblankHz.store(curHz * 0.92 + instHz * 0.08, std::memory_order_relaxed);
        }
    }
    if (paintedSeq > 0) {
        uint64_t prevPainted = m_lastPaintedSeq.load(std::memory_order_relaxed);
        while (paintedSeq > prevPainted &&
               !m_lastPaintedSeq.compare_exchange_weak(prevPainted, paintedSeq, std::memory_order_release, std::memory_order_relaxed)) {
        }
    }
    m_vblankLiveActive.store(true, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(m_vblankMtx);
        m_vblankSeq.fetch_add(1, std::memory_order_release);
    }
    m_vblankCv.notify_one();
}

void LibretroHost::updateDp1Counters(uint64_t presented, uint64_t skipped) {
    m_dp1Presented.store(presented, std::memory_order_relaxed);
    m_dp1Skipped.store(skipped, std::memory_order_relaxed);
}

void LibretroHost::restoreRunAheadStateUnlocked() {
    if (m_runAheadDirty && m_retroUnserialize && !m_runAheadBuf.empty()) {
        m_retroUnserialize(m_runAheadBuf.data(), m_runAheadBuf.size());
        m_runAheadDirty = false;
    }
}

int LibretroHost::pinNewMelondsWorkerThreads() {
    if (!m_isMelonDs)
        return 0;
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu < 7)
        return 0;
    const int emuTid = m_emuTid.load(std::memory_order_relaxed);
    const int audTid = m_audioTid.load(std::memory_order_relaxed);
    auto isInfrastructureThread = [](int tid) -> bool {
        char path[64];
        std::snprintf(path, sizeof(path), "/proc/self/task/%d/comm", tid);
        FILE *fp = std::fopen(path, "r");
        if (!fp)
            return true;
        char comm[64] = {};
        const size_t n = std::fread(comm, 1, sizeof(comm) - 1, fp);
        std::fclose(fp);
        comm[n] = '\0';
        const char *skipTokens[] = {
            "QDBus", "Wayland", "Thread (", "duoretr:", "duoretro:", "duoret:",
            "gallium", "glthread", "gdrv", "disk$", "traceq", "ir3q",
            "pipewire", "pw-", "pulse", "threaded-ml", "duoretro-emu", "duoretro-aud"
        };
        for (const char *tok : skipTokens) {
            if (std::strstr(comm, tok) != nullptr)
                return true;
        }
        return false;
    };
    const std::set<int> nowTids = snapshotProcessTids();
    for (int tid : nowTids) {
        if (tid <= 0 || tid == m_mainUiTid || tid == emuTid || tid == audTid)
            continue;
        if (m_preCoreTids.count(tid) || m_pinnedWorkerTids.count(tid))
            continue;
        if (isInfrastructureThread(tid))
            continue;
        // Pin melondsds 3D software rasterizer worker thread(s) strictly to BIG A73 cores 5-6!
        if (pinTidToRange(tid, 5, 6)) {
            applyUclampMinTid(tid, 640);
            m_pinnedWorkerTids.insert(tid);
        }
    }
    return static_cast<int>(m_pinnedWorkerTids.size());
}

void LibretroHost::setFastForward(bool enabled, int multiplier) {
    m_fastForwardRate.store(std::clamp(multiplier, 2, 4), std::memory_order_relaxed);
    m_fastForward.store(enabled, std::memory_order_release);
}

void LibretroHost::setRewinding(bool enabled) {
    m_rewinding.store(enabled, std::memory_order_release);
}

void LibretroHost::setAudioVolume(int percent) {
    m_audioVolume.store(std::clamp(percent, 0, 100), std::memory_order_relaxed);
}

void LibretroHost::resetGame() {
    if (!isRunning() || !m_retroReset)
        return;
    runOnEmuThreadSync([this]() {
        m_retroReset();
        return true;
    });
}

void LibretroHost::loadSaveRam() {
    if (!isRunning() || !m_retroGetMemoryData || !m_retroGetMemorySize)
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

void LibretroHost::flushSaveRamUnlocked() {
    if (!m_retroGetMemoryData || !m_retroGetMemorySize)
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

void LibretroHost::flushSaveRam() {
    if (!isRunning())
        return;
    runOnEmuThreadSync([this]() {
        flushSaveRamUnlocked();
        return true;
    });
}

bool LibretroHost::saveState(int slot, const QImage &thumbOverride) {
    if (!isRunning() || !m_retroSerializeSize || !m_retroSerialize || slot < 0 || slot >= 6)
        return false;

    QByteArray buf;
    const bool ok = runOnEmuThreadSync([this, &buf]() {
        const size_t sz = m_retroSerializeSize();
        if (sz == 0)
            return false;
        buf.resize(static_cast<qsizetype>(sz));
        if (!m_retroSerialize(buf.data(), sz))
            return false;
        flushSaveRamUnlocked();
        return true;
    });
    if (!ok || buf.isEmpty())
        return false;

    const auto slots = RetroidLibrary::saveSlotsForRom(m_activeRom);
    const SaveSlotInfo &info = slots.at(slot);

    QSaveFile sf(info.statePath);
    if (!sf.open(QIODevice::WriteOnly) || sf.write(buf) != buf.size() || !sf.commit())
        return false;

    const QImage thumb = thumbOverride.isNull() ? captureFrameImage(m_dualScreen) : thumbOverride;
    if (!thumb.isNull())
        thumb.scaled(QSize(240, 160), Qt::KeepAspectRatio, Qt::SmoothTransformation).save(info.thumbPath, "PNG");

    Q_EMIT stateSaved(slot, info.thumbPath);
    return true;
}

bool LibretroHost::loadState(int slot) {
    if (!isRunning() || !m_retroUnserialize || slot < 0 || slot >= 6)
        return false;
    const auto slots = RetroidLibrary::saveSlotsForRom(m_activeRom);
    const SaveSlotInfo &info = slots.at(slot);
    if (!loadStateFromFile(info.statePath))
        return false;
    Q_EMIT stateLoaded(slot);
    return true;
}

bool LibretroHost::loadStateFromFile(const QString &statePath) {
    if (!isRunning() || !m_retroUnserialize || statePath.isEmpty())
        return false;
    QFile f(statePath);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray buf = f.readAll();
    if (buf.isEmpty())
        return false;

    return runOnEmuThreadSync([this, &buf]() {
        return m_retroUnserialize(buf.constData(), static_cast<size_t>(buf.size()));
    });
}

void LibretroHost::setButtonState(int retroJoypadId, bool pressed) {
    if (retroJoypadId < 0 || retroJoypadId >= 16)
        return;
    const uint16_t bit = static_cast<uint16_t>(1u << retroJoypadId);
    const uint16_t curMask = m_buttonMask.load(std::memory_order_acquire);
    const bool wasPressed = (curMask & bit) != 0;
    const bool selectHeld = (curMask & (1u << RETRO_DEVICE_ID_JOYPAD_SELECT)) != 0;

    // Intercept Select+<combo> hotkeys cleanly without leaking SELECT/L/R/Start into the game
    // (e.g. prevents Select+L Load State from opening Chrono Trigger's world map!).
    if (selectHeld && retroJoypadId != RETRO_DEVICE_ID_JOYPAD_SELECT) {
        const bool isHotkeyBtn =
            (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_START ||
             retroJoypadId == RETRO_DEVICE_ID_JOYPAD_R ||
             retroJoypadId == RETRO_DEVICE_ID_JOYPAD_L ||
             retroJoypadId == RETRO_DEVICE_ID_JOYPAD_R2 ||
             retroJoypadId == RETRO_DEVICE_ID_JOYPAD_L2);
        if (isHotkeyBtn) {
            if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_L2)
                m_rewinding.store(pressed, std::memory_order_release);
            if (pressed && !wasPressed) {
                // Clear SELECT bit so the core never sees a spurious SELECT tap on hotkey press
                const uint16_t clearBits = static_cast<uint16_t>((1u << RETRO_DEVICE_ID_JOYPAD_SELECT) | bit);
                uint16_t p = m_buttonMask.load(std::memory_order_relaxed);
                while (!m_buttonMask.compare_exchange_weak(p, static_cast<uint16_t>(p & ~clearBits),
                                                           std::memory_order_release, std::memory_order_relaxed)) {
                }
                if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_START)
                    Q_EMIT hotkeyTriggered(QStringLiteral("quick_menu"));
                else if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_R)
                    Q_EMIT hotkeyTriggered(QStringLiteral("save"));
                else if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_L)
                    Q_EMIT hotkeyTriggered(QStringLiteral("load"));
                else if (retroJoypadId == RETRO_DEVICE_ID_JOYPAD_R2)
                    Q_EMIT hotkeyTriggered(QStringLiteral("ff"));
            }
            return;
        }
    }

    uint16_t prev = m_buttonMask.load(std::memory_order_relaxed);
    uint16_t next = pressed ? static_cast<uint16_t>(prev | bit) : static_cast<uint16_t>(prev & ~bit);
    while (!m_buttonMask.compare_exchange_weak(prev, next, std::memory_order_release, std::memory_order_relaxed))
        next = pressed ? static_cast<uint16_t>(prev | bit) : static_cast<uint16_t>(prev & ~bit);
}

void LibretroHost::setAnalogState(int index, int axis, int16_t value) {
    const int slot = (index == RETRO_DEVICE_INDEX_ANALOG_RIGHT ? 2 : 0) + (axis == RETRO_DEVICE_ID_ANALOG_Y ? 1 : 0);
    if (slot >= 0 && slot < 4)
        m_analogs[slot].store(value, std::memory_order_relaxed);
}

void LibretroHost::setPointerState(bool pressed, int16_t rx, int16_t ry) {
    m_pointerX.store(rx, std::memory_order_relaxed);
    m_pointerY.store(ry, std::memory_order_relaxed);
    m_pointerPressed.store(pressed, std::memory_order_release);
}

void LibretroHost::clearAllInputs() {
    m_buttonMask.store(0, std::memory_order_release);
    for (auto &a : m_analogs)
        a.store(0, std::memory_order_relaxed);
    m_pointerPressed.store(false, std::memory_order_release);
    m_pointerX.store(0, std::memory_order_relaxed);
    m_pointerY.store(0, std::memory_order_relaxed);
}

QImage LibretroHost::captureFrameImage(bool topHalfOnly) const {
    std::shared_ptr<const FramePacket> pkt;
    {
        std::lock_guard<std::mutex> lk(m_frameMtx);
        pkt = m_latestPacket;
    }
    if (!pkt || pkt->width <= 0 || pkt->height <= 0 || pkt->pixels.empty())
        return {};
    QImage full;
    if (pkt->format == FramePixelFormat::Rgb565)
        full = QImage(pkt->pixels.data(), pkt->width, pkt->height, pkt->width * 2, QImage::Format_RGB16).convertToFormat(QImage::Format_RGB888);
    else if (pkt->format == FramePixelFormat::Xrgb8888)
        full = QImage(pkt->pixels.data(), pkt->width, pkt->height, pkt->width * 4, QImage::Format_RGB32).convertToFormat(QImage::Format_RGB888);
    else
        full = QImage(pkt->pixels.data(), pkt->width, pkt->height, pkt->width * 4, QImage::Format_RGBA8888).copy();

    if (topHalfOnly && full.height() >= 4)
        return full.copy(0, 0, full.width(), full.height() / 2);
    return full;
}

HostFrameStats LibretroHost::latestStats() const {
    std::lock_guard<std::mutex> lk(m_statsMtx);
    return m_stats;
}

void LibretroHost::emuThreadLoop() {
    ::pthread_setname_np(::pthread_self(), "duoretro-emu");
    m_emuTid.store(currentTid(), std::memory_order_relaxed);

    bool pinnedA73 = false;
    bool pinnedEcoLittle = false;
    bool ecoPromotedToBig = false;
    bool pinnedNdsCore4 = false;
    bool clamped = false;
    int ndsRasterPinned = static_cast<int>(m_pinnedWorkerTids.size());

    if (m_ecoLittleMode) {
        // "Eco-60": Pin 2D cores strictly to Cortex-A53 LITTLE cores 0-3 (BIG A73 cluster stays power-gated!).
        // uclamp_min=640 on a 0-3-pinned thread ONLY keeps LITTLE A53 at brisk 1.5-1.8 GHz (cannot wake A73 4-7!).
        pinnedEcoLittle = pinCurrentThreadToLittle();
        if (pinnedEcoLittle) {
            clamped = applyUclampMin(640);
            if (m_mainUiTid > 0)
                applyUclampMinTid(m_mainUiTid, 512);
        }
    } else if (m_isMelonDs) {
        // Dedicated NDS/DSi topology: ARM9/ARM7 strictly on BIG A73 Core 4, 3D rasterizer workers on Cores 5-6!
        pinnedNdsCore4 = pinCurrentThreadToCore(4);
        pinnedA73 = pinnedNdsCore4 || pinCurrentThreadToA73();
        clamped = applyUclampMin(640);
        if (m_mainUiTid > 0)
            applyUclampMinTid(m_mainUiTid, 512);
    } else {
        pinnedA73 = pinCurrentThreadToA73();
        clamped = applyUclampMin(640);
    }

    auto nowNs = []() -> int64_t {
        struct timespec ts{};
        ::clock_gettime(CLOCK_MONOTONIC, &ts);
        return static_cast<int64_t>(ts.tv_sec) * 1000000000LL + ts.tv_nsec;
    };

    const double fpsTarget = std::clamp(m_targetFps, 15.0, 120.0);
    const int64_t stepNs = static_cast<int64_t>(std::llround(1e9 / fpsTarget));
    // Wake ~320 us early from clock_nanosleep and spin-yield the tail (<0.35 ms) for sub-0.1 ms pacing jitter!
    constexpr int64_t kSpinTailNs = 320000LL;
    constexpr size_t kRollingWindow = 200;
    constexpr size_t kMaxRunAheadStateBytes = 4u * 1024u * 1024u;

    int64_t nextFrameNs = nowNs() + stepNs;
    auto lastFrameSteady = std::chrono::steady_clock::now();
    bool hasLastFrame = false;

    int64_t statStartNs = nowNs();
    std::vector<double> runSamples;
    runSamples.reserve(64);
    std::vector<double> presentSamples;
    presentSamples.reserve(64);
    std::vector<double> serSamples;
    serSamples.reserve(64);
    QVector<double> batchFrameTimesMs;
    batchFrameTimesMs.reserve(32);
    std::deque<double> rollingFrameTimesMs;
    int statFrames = 0;
    int ecoSlowWindows = 0;
    int runAheadWarmup = 0;
    int runAheadSlowStreak = 0;

    while (!m_emuStop.load(std::memory_order_acquire)) {
        // Service synchronous Save/Load/Reset/SRAM commands between frames (restore authoritative Run-Ahead state first!)
        {
            std::unique_lock<std::mutex> lk(m_cmdMtx);
            if (m_pendingCmd) {
                auto fn = std::move(m_pendingCmd);
                m_pendingCmd = nullptr;
                lk.unlock();
                restoreRunAheadStateUnlocked();
                const bool res = fn();
                lk.lock();
                m_pendingCmdResult = res;
                m_pendingCmdDone = true;
                m_cmdCv.notify_all();
                nextFrameNs = nowNs() + stepNs;
                hasLastFrame = false;
            }
        }

        if (m_paused.load(std::memory_order_acquire)) {
            restoreRunAheadStateUnlocked();
            std::unique_lock<std::mutex> lk(m_cmdMtx);
            m_cmdCv.wait_for(lk, std::chrono::milliseconds(16), [this]() {
                return m_emuStop.load(std::memory_order_acquire) ||
                       !m_paused.load(std::memory_order_acquire) ||
                       static_cast<bool>(m_pendingCmd);
            });
            nextFrameNs = nowNs() + stepNs;
            statStartNs = nowNs();
            hasLastFrame = false;
            statFrames = 0;
            runSamples.clear();
            presentSamples.clear();
            serSamples.clear();
            batchFrameTimesMs.clear();
            continue;
        }

        const bool ff = m_fastForward.load(std::memory_order_relaxed);
        const bool rew = m_rewinding.load(std::memory_order_relaxed);
        const int steps = ff ? m_fastForwardRate.load(std::memory_order_relaxed) : 1;
        const bool wantRunAhead = !ff && !rew &&
                                  m_runAheadEligible &&
                                  !m_runAheadAutoBypassed &&
                                  m_runAheadEnabled.load(std::memory_order_acquire);

        if (!wantRunAhead && m_runAheadDirty) {
            restoreRunAheadStateUnlocked();
        }

        const uint64_t prevVblankSeq = m_vblankSeq.load(std::memory_order_acquire);
        uint64_t emittedSeqThisTick = 0;

        for (int s = 0; s < steps && !m_emuStop.load(std::memory_order_acquire); ++s) {
            const auto runT0 = std::chrono::steady_clock::now();

            if (rew && m_retroUnserialize && !m_rewindRing.empty()) {
                restoreRunAheadStateUnlocked();
                const QByteArray snap = m_rewindRing.back();
                m_rewindRing.pop_back();
                m_rewindTotalBytes -= static_cast<size_t>(snap.size());
                m_retroUnserialize(snap.constData(), static_cast<size_t>(snap.size()));
                m_suppressVideo = false;
                m_suppressAudio = false;
                m_retroRun();
            } else if (wantRunAhead) {
                // Step 4 (from previous tick): restore authoritative state before running frame N+1 with fresh live input
                if (m_runAheadDirty) {
                    m_retroUnserialize(m_runAheadBuf.data(), m_runAheadBuf.size());
                    m_runAheadDirty = false;
                }

                // Step 1: Authoritative frame N (produces real audio, suppresses video output via GET_AUDIO_VIDEO_ENABLE)
                m_suppressVideo = true;
                m_suppressAudio = false;
                m_retroRun();
                m_suppressVideo = false;

                // Step 2: Serialize authoritative post-frame-N state into reusable pre-allocated buffer (0 per-frame alloc!)
                const size_t curSz = m_retroSerializeSize();
                bool serOk = false;
                double serMs = 0.0;
                if (curSz > 0 && curSz <= kMaxRunAheadStateBytes) {
                    if (m_runAheadBuf.size() != curSz)
                        m_runAheadBuf.resize(curSz);
                    const int64_t s0 = nowNs();
                    serOk = m_retroSerialize(m_runAheadBuf.data(), curSz);
                    serMs = static_cast<double>(nowNs() - s0) * 1e-6;
                    serSamples.push_back(serMs);
                }

                // Auto-bypass if retro_serialize fails, or sustains > 5.0 ms for 5 consecutive frames after warmup
                if (serOk && runAheadWarmup >= 20 && serMs > 5.0)
                    ++runAheadSlowStreak;
                else if (serOk)
                    runAheadSlowStreak = 0;

                if (!serOk || runAheadSlowStreak >= 5) {
                    m_runAheadAutoBypassed = true;
                    // Run next frame normally without audio suppression so video updates cleanly
                    m_suppressVideo = false;
                    m_suppressAudio = true;
                    m_retroRun();
                    m_suppressAudio = false;
                } else {
                    ++runAheadWarmup;

                    // Opportunistically reuse the already-serialized Run-Ahead buffer for Rewind (0 double-serialize!)
                    const uint64_t fc = m_frameCount.load(std::memory_order_relaxed);
                    if (m_rewindEnabled.load(std::memory_order_relaxed) && !m_rewindAutoThrottled &&
                        (fc % static_cast<uint64_t>(m_rewindStride) == 0)) {
                        if (curSz > kMaxAutoRewindStateBytes) {
                            m_rewindAutoThrottled = true;
                        } else {
                            if (serMs > 1.2)
                                m_rewindStride = 30;
                            while (!m_rewindRing.empty() &&
                                   (m_rewindRing.size() >= kMaxRewindSnapshots || m_rewindTotalBytes + curSz > kMaxRewindBytes)) {
                                m_rewindTotalBytes -= static_cast<size_t>(m_rewindRing.front().size());
                                m_rewindRing.pop_front();
                            }
                            m_rewindRing.emplace_back(reinterpret_cast<const char *>(m_runAheadBuf.data()),
                                                      static_cast<qsizetype>(curSz));
                            m_rewindTotalBytes += curSz;
                        }
                    }

                    // Step 3: Speculative headless frame N+1 (audio muted, video presented -> strips 16.7 ms input lag!)
                    m_suppressVideo = false;
                    m_suppressAudio = true;
                    m_retroRun();
                    m_suppressAudio = false;
                    m_runAheadDirty = true;
                }
            } else {
                m_suppressVideo = false;
                m_suppressAudio = false;
                m_retroRun();

                const uint64_t fc = m_frameCount.load(std::memory_order_relaxed);
                // Discover and pin lazily spawned melondsds 3D software rasterizer worker threads to A73 5-6!
                if (m_isMelonDs && (fc == 1 || fc == 15 || fc == 60)) {
                    ndsRasterPinned = pinNewMelondsWorkerThreads();
                }

                if (!ff && m_rewindEnabled.load(std::memory_order_relaxed) && !m_rewindAutoThrottled &&
                    (fc % static_cast<uint64_t>(m_rewindStride) == 0) && m_retroSerializeSize && m_retroSerialize) {
                    const size_t sz = m_retroSerializeSize();
                    if (sz > kMaxAutoRewindStateBytes) {
                        m_rewindAutoThrottled = true;
                    } else if (sz > 0) {
                        const int64_t s0 = nowNs();
                        QByteArray snap(static_cast<qsizetype>(sz), '\0');
                        const bool ok = m_retroSerialize(snap.data(), sz);
                        const double serMs = static_cast<double>(nowNs() - s0) * 1e-6;
                        if (serMs > 3.5) {
                            // Auto-throttle rewind on cores with slow serialize to keep 60fps silky!
                            m_rewindAutoThrottled = true;
                        } else if (ok) {
                            if (serMs > 1.2)
                                m_rewindStride = 30;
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

            emittedSeqThisTick = m_frameSeq;
            const auto runT1 = std::chrono::steady_clock::now();
            const double runMs = std::chrono::duration<double, std::milli>(runT1 - runT0).count();
            runSamples.push_back(runMs);
            presentSamples.push_back(m_lastPresentMs.load(std::memory_order_relaxed));
            m_frameCount.fetch_add(1, std::memory_order_relaxed);
            ++statFrames;
        }

        // Pacing: Decoupled PLL Hrtimer locked to measured DSI-1 panel refresh (default, immune to DP-1 GUI repaints!)
        // Optional DUO_RETROID_LEGACY_VBLANK_WAIT=1 restores blocking QOpenGLWidget::frameSwapped wait for A/B testing.
        static const bool legacyVblankWait = (std::getenv("DUO_RETROID_LEGACY_VBLANK_WAIT") != nullptr &&
                                              std::getenv("DUO_RETROID_LEGACY_VBLANK_WAIT")[0] == '1');
        const bool vblankActive = !ff && m_vblankSyncEnabled.load(std::memory_order_acquire) &&
                                  m_vblankLiveActive.load(std::memory_order_acquire);
        bool waitedOnVblank = false;
        if (legacyVblankWait && vblankActive) {
            std::unique_lock<std::mutex> lk(m_vblankMtx);
            const bool woken = m_vblankCv.wait_for(lk, std::chrono::milliseconds(25), [&]() {
                if (m_emuStop.load(std::memory_order_acquire) || m_paused.load(std::memory_order_acquire))
                    return true;
                {
                    std::lock_guard<std::mutex> clk(m_cmdMtx);
                    if (m_pendingCmd)
                        return true;
                }
                return m_vblankSeq.load(std::memory_order_acquire) != prevVblankSeq;
            });
            if (woken) {
                waitedOnVblank = true;
                nextFrameNs = nowNs() + stepNs;
            } else {
                m_vblankLiveActive.store(false, std::memory_order_release);
                nextFrameNs = nowNs() + stepNs;
            }
        }
        (void)emittedSeqThisTick;

        if (!ff && !waitedOnVblank) {
            // Compute PLL-disciplined frame step: when DSI-1 VBlank is live and within 0.75 Hz of native core FPS
            // (SNES 60.098 / GBA 59.727 / NDS 59.826 vs DSI-1 59.812 Hz), lock cadence 1:1 to panel VBlank
            // without EVER stalling emuThread on Qt GUI-thread / DP-1 Wayland backingstore repaints!
            int64_t effStepNs = stepNs;
            if (vblankActive) {
                const double panelHz = m_measuredVblankHz.load(std::memory_order_relaxed);
                if (panelHz >= 50.0 && panelHz <= 72.0 && std::abs(fpsTarget - panelHz) <= 0.75) {
                    effStepNs = static_cast<int64_t>(std::llround(1e9 / panelHz));
                }
            }
            // Exact sub-millisecond hrtimer pacing (clock_nanosleep + <0.35 ms busy-spin tail!)
            const int64_t now = nowNs();
            if (nextFrameNs > now) {
                if (nextFrameNs - now > kSpinTailNs + 100000LL) {
                    const int64_t wakeNs = nextFrameNs - kSpinTailNs;
                    struct timespec ts{};
                    ts.tv_sec = static_cast<time_t>(wakeNs / 1000000000LL);
                    ts.tv_nsec = static_cast<long>(wakeNs % 1000000000LL);
                    ::clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, nullptr);
                }
                while (!m_emuStop.load(std::memory_order_acquire) && nowNs() < nextFrameNs) {
                    cpuSpinYield();
                }
                nextFrameNs += effStepNs;
            } else {
                // If we fell behind by > 2 frames, resync cleanly to avoid burst catch-up
                nextFrameNs = (now - nextFrameNs > effStepNs * 2) ? (now + effStepNs) : (nextFrameNs + effStepNs);
            }
        } else if (ff) {
            nextFrameNs = nowNs() + stepNs;
        }

        // Record true end-to-end frame delivery time with steady_clock on every real frame
        const auto frameEndSteady = std::chrono::steady_clock::now();
        if (hasLastFrame) {
            const double ftMs = std::clamp(
                std::chrono::duration<double, std::milli>(frameEndSteady - lastFrameSteady).count(),
                0.5, 250.0);
            batchFrameTimesMs.append(ftMs);
            rollingFrameTimesMs.push_back(ftMs);
            while (rollingFrameTimesMs.size() > kRollingWindow)
                rollingFrameTimesMs.pop_front();
        }
        lastFrameSteady = frameEndSteady;
        hasLastFrame = true;

        // Publish telemetry every ~250 ms so the live Frame-Time Graph stays fluid at 4 Hz
        const int64_t now = nowNs();
        if (now - statStartNs >= 250000000LL && statFrames > 0) {
            const double elapsedSec = static_cast<double>(now - statStartNs) * 1e-9;
            const double fps = static_cast<double>(statFrames) / std::max(0.001, elapsedSec);

            std::sort(runSamples.begin(), runSamples.end());
            double runSum = 0.0;
            for (double v : runSamples) runSum += v;
            const double avgRunMs = runSum / static_cast<double>(runSamples.size());
            const double p95RunMs = runSamples[static_cast<size_t>(runSamples.size() * 0.95)];
            const double p99RunMs = runSamples[static_cast<size_t>(runSamples.size() * 0.99)];

            // Eco-60 auto-promotion guard: if a 2D core + Run-Ahead ever sustains > 11 ms on LITTLE 0-3
            // (after 1.5s warmup), cleanly promote to A73 so 60fps never drops!
            if (pinnedEcoLittle && !ecoPromotedToBig && !ff && m_frameCount.load(std::memory_order_relaxed) > 90) {
                if (avgRunMs > 11.5) {
                    if (++ecoSlowWindows >= 6) {
                        if (pinCurrentThreadToA73()) {
                            pinnedEcoLittle = false;
                            pinnedA73 = true;
                            ecoPromotedToBig = true;
                            clamped = applyUclampMin(640);
                        }
                    }
                } else {
                    ecoSlowWindows = 0;
                }
            }

            double presSum = 0.0;
            for (double v : presentSamples) presSum += v;
            const double avgPresentMs = presentSamples.empty() ? 0.0 : (presSum / static_cast<double>(presentSamples.size()));

            double serSum = 0.0;
            for (double v : serSamples) serSum += v;
            const double avgSerMs = serSamples.empty() ? 0.0 : (serSum / static_cast<double>(serSamples.size()));

            double avgFrameMs = (fps > 0.1) ? (1000.0 / fps) : 0.0;
            double p50FrameMs = avgFrameMs;
            double p95FrameMs = avgFrameMs;
            double p99FrameMs = avgFrameMs;
            double low1Fps = fps;
            double jitterSdMs = 0.0;
            QVector<double> rollingVec;
            if (!rollingFrameTimesMs.empty()) {
                rollingVec.reserve(static_cast<int>(rollingFrameTimesMs.size()));
                double ftSum = 0.0;
                for (double v : rollingFrameTimesMs) {
                    rollingVec.append(v);
                    ftSum += v;
                }
                avgFrameMs = ftSum / static_cast<double>(rollingFrameTimesMs.size());
                double varSum = 0.0;
                for (double v : rollingFrameTimesMs) {
                    const double d = v - avgFrameMs;
                    varSum += d * d;
                }
                jitterSdMs = std::sqrt(varSum / static_cast<double>(rollingFrameTimesMs.size()));

                QVector<double> sortedFt = rollingVec;
                std::sort(sortedFt.begin(), sortedFt.end());
                const int n = static_cast<int>(sortedFt.size());
                p50FrameMs = sortedFt.at(std::clamp(n / 2, 0, n - 1));
                p95FrameMs = sortedFt.at(std::clamp(static_cast<int>(std::ceil(n * 0.95)) - 1, 0, n - 1));
                p99FrameMs = sortedFt.at(std::clamp(static_cast<int>(std::ceil(n * 0.99)) - 1, 0, n - 1));
                const int top1 = std::max(1, n / 100);
                double slowSum = 0.0;
                for (int i = n - top1; i < n; ++i)
                    slowSum += sortedFt.at(i);
                low1Fps = (slowSum > 0.1) ? (1000.0 / (slowSum / static_cast<double>(top1))) : fps;
            }

            const uint64_t dp1Pres = m_dp1Presented.load(std::memory_order_relaxed);
            const uint64_t dp1Skip = m_dp1Skipped.load(std::memory_order_relaxed);
            const uint64_t dp1Tot = dp1Pres + dp1Skip;
            const double dp1SkipPct = (dp1Tot > 0) ? (100.0 * static_cast<double>(dp1Skip) / static_cast<double>(dp1Tot)) : 0.0;

            FramePixelFormat curFmt = FramePixelFormat::Rgba8888;
            if (m_pixelFormat == RETRO_PIXEL_FORMAT_RGB565 || m_pixelFormat == RETRO_PIXEL_FORMAT_0RGB1555)
                curFmt = FramePixelFormat::Rgb565;
            else if (m_pixelFormat == RETRO_PIXEL_FORMAT_XRGB8888)
                curFmt = FramePixelFormat::Xrgb8888;

            {
                std::lock_guard<std::mutex> lk(m_statsMtx);
                m_stats.fps = fps;
                m_stats.avgFps = (avgFrameMs > 0.1) ? (1000.0 / avgFrameMs) : fps;
                m_stats.avgFrameMs = avgFrameMs;
                m_stats.p50FrameMs = p50FrameMs;
                m_stats.p95FrameMs = p95FrameMs;
                m_stats.p99FrameMs = p99FrameMs;
                m_stats.low1Fps = low1Fps;
                m_stats.jitterSdMs = jitterSdMs;
                m_stats.coreExecMs = avgRunMs;
                m_stats.presentMs = avgPresentMs;
                m_stats.avgRunMs = avgRunMs;
                m_stats.p95RunMs = p95RunMs;
                m_stats.p99RunMs = p99RunMs;
                m_stats.frames = m_frameCount.load(std::memory_order_relaxed);
                m_stats.audioUnderruns = m_audioUnderruns.load(std::memory_order_relaxed);
                m_stats.pinnedA73 = pinnedA73;
                m_stats.pinnedEcoLittle = pinnedEcoLittle;
                m_stats.ecoPromotedToBig = ecoPromotedToBig;
                m_stats.pinnedNdsCore4 = pinnedNdsCore4;
                m_stats.ndsRasterThreadsPinned = ndsRasterPinned;
                m_stats.uclampApplied = clamped;
                m_stats.rewindThrottled = m_rewindAutoThrottled;
                m_stats.vblankSynced = m_vblankLiveActive.load(std::memory_order_relaxed);
                m_stats.measuredVblankHz = m_measuredVblankHz.load(std::memory_order_relaxed);
                m_stats.runAheadActive = wantRunAhead && !m_runAheadAutoBypassed;
                m_stats.runAheadAutoBypassed = m_runAheadAutoBypassed;
                m_stats.avgSerializeMs = avgSerMs;
                m_stats.dp1PresentedFrames = dp1Pres;
                m_stats.dp1SkippedFrames = dp1Skip;
                m_stats.dp1SkipPercent = dp1SkipPct;
                m_stats.pixelFormat = curFmt;
                m_stats.frameTimeSamplesMs = std::move(rollingVec);
            }

            if (!batchFrameTimesMs.isEmpty()) {
                Q_EMIT frameTimesReady(batchFrameTimesMs);
                batchFrameTimesMs.clear();
            }
            Q_EMIT statsUpdated(fps, avgFrameMs);
            statStartNs = now;
            statFrames = 0;
            runSamples.clear();
            presentSamples.clear();
            serSamples.clear();
        }
    }
    restoreRunAheadStateUnlocked();
}

} // namespace duoretroid
