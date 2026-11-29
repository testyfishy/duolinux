#include "duo_haptics.h"

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <linux/input.h>
#include <string>
#include <strings.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

namespace duoshared {

namespace {

bool testBit(const unsigned long *bits, int bit) {
    const int word = bit / static_cast<int>(sizeof(unsigned long) * 8);
    const int offset = bit % static_cast<int>(sizeof(unsigned long) * 8);
    return (bits[word] & (1UL << offset)) != 0;
}

bool containsIgnoreCase(const char *haystack, const char *needle) {
    if (!haystack || !needle)
        return false;
    const size_t nlen = std::strlen(needle);
    for (const char *p = haystack; *p; ++p) {
        if (strncasecmp(p, needle, nlen) == 0)
            return true;
    }
    return false;
}

unsigned long long monotonicNowMs() {
    struct timespec ts{};
    ::clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<unsigned long long>(ts.tv_sec) * 1000ULL +
           static_cast<unsigned long long>(ts.tv_nsec) / 1000000ULL;
}

} // namespace

DuoHaptics &DuoHaptics::instance() {
    static DuoHaptics inst;
    return inst;
}

DuoHaptics::~DuoHaptics() {
    if (m_fd >= 0) {
        if (m_tickId >= 0)
            ::ioctl(m_fd, EVIOCRMFF, m_tickId);
        if (m_confirmId >= 0 && m_confirmId != m_tickId)
            ::ioctl(m_fd, EVIOCRMFF, m_confirmId);
        ::close(m_fd);
        m_fd = -1;
    }
}

void DuoHaptics::setEnabled(bool enabled) {
    m_enabled = enabled;
}

bool DuoHaptics::readGlobalPreference() {
    static unsigned long long cachedAtMs = 0;
    static bool cachedVal = true;
    const unsigned long long now = monotonicNowMs();
    if (cachedAtMs != 0 && (now - cachedAtMs) < 2000ULL)
        return cachedVal;
    cachedAtMs = now;

    const char *home = std::getenv("HOME");
    const std::string path = std::string((home && *home) ? home : "/home/duo") + "/.config/duo/ui-haptics";
    std::ifstream in(path);
    if (!in) {
        cachedVal = true;
        return cachedVal;
    }
    std::string raw;
    std::getline(in, raw);
    std::string low;
    for (char c : raw) {
        if (!std::isspace(static_cast<unsigned char>(c)))
            low.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    if (low == "off" || low == "0" || low == "false" || low == "no")
        cachedVal = false;
    else
        cachedVal = true;
    return cachedVal;
}

bool DuoHaptics::isEnabled() const {
    return m_enabled && readGlobalPreference();
}

bool DuoHaptics::ensureInit() {
    if (m_fd >= 0)
        return true;
    if (m_initAttempted)
        return false;
    m_initAttempted = true;

    DIR *dir = ::opendir("/dev/input");
    if (!dir)
        return false;

    int bestFd = -1;
    int bestScore = -1;
    struct dirent *ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr) {
        if (std::strncmp(ent->d_name, "event", 5) != 0)
            continue;
        const std::string path = std::string("/dev/input/") + ent->d_name;
        const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;

        unsigned long evBits[(EV_MAX / (sizeof(unsigned long) * 8)) + 1]{};
        if (::ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) < 0 || !testBit(evBits, EV_FF)) {
            ::close(fd);
            continue;
        }
        unsigned long ffBits[(FF_MAX / (sizeof(unsigned long) * 8)) + 1]{};
        if (::ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ffBits)), ffBits) < 0 ||
            (!testBit(ffBits, FF_RUMBLE) && !testBit(ffBits, FF_PERIODIC))) {
            ::close(fd);
            continue;
        }

        char name[256] = "unknown";
        ::ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        int score = 1;
        if (containsIgnoreCase(name, "aw86927"))
            score = 100;
        else if (containsIgnoreCase(name, "haptics") ||
                 containsIgnoreCase(name, "vibrator") ||
                 containsIgnoreCase(name, "lra"))
            score = 50;

        if (score > bestScore) {
            if (bestFd >= 0)
                ::close(bestFd);
            bestFd = fd;
            bestScore = score;
        } else {
            ::close(fd);
        }
    }
    ::closedir(dir);

    if (bestFd < 0)
        return false;

    struct input_event gain{};
    gain.type = EV_FF;
    gain.code = FF_GAIN;
    gain.value = 0xFFFF;
    const ssize_t ignored = ::write(bestFd, &gain, sizeof(gain));
    (void)ignored;

    struct ff_effect tick{};
    tick.type = FF_RUMBLE;
    tick.id = -1;
    tick.u.rumble.strong_magnitude = 0x4800;
    tick.u.rumble.weak_magnitude = 0x4800;
    tick.replay.length = 12;
    tick.replay.delay = 0;
    if (::ioctl(bestFd, EVIOCSFF, &tick) < 0) {
        ::close(bestFd);
        return false;
    }

    struct ff_effect confirm{};
    confirm.type = FF_RUMBLE;
    confirm.id = -1;
    confirm.u.rumble.strong_magnitude = 0x8000;
    confirm.u.rumble.weak_magnitude = 0x8000;
    confirm.replay.length = 22;
    confirm.replay.delay = 0;
    if (::ioctl(bestFd, EVIOCSFF, &confirm) < 0) {
        confirm.id = tick.id;
    }

    m_fd = bestFd;
    m_tickId = tick.id;
    m_confirmId = confirm.id;
    return true;
}

void DuoHaptics::playEffect(int effectId, unsigned long long minGapMs) {
    if (!isEnabled() || !ensureInit() || m_fd < 0 || effectId < 0)
        return;
    const unsigned long long now = monotonicNowMs();
    if (m_lastPlayMs != 0 && (now - m_lastPlayMs) < minGapMs)
        return;

    struct input_event play{};
    play.type = EV_FF;
    play.code = static_cast<uint16_t>(effectId);
    play.value = 1;
    if (::write(m_fd, &play, sizeof(play)) >= 0)
        m_lastPlayMs = now;
}

void DuoHaptics::playTick() {
    playEffect(m_tickId, 28ULL);
}

void DuoHaptics::playConfirm() {
    playEffect(m_confirmId, 20ULL);
}

} // namespace duoshared
