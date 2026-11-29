#include "haptics.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace duokbd {

namespace {

bool testBit(const unsigned long *bits, int bit) {
    const int word = bit / static_cast<int>(sizeof(unsigned long) * 8);
    const int offset = bit % static_cast<int>(sizeof(unsigned long) * 8);
    return (bits[word] & (1UL << offset)) != 0;
}

bool strContainsIgnoreCase(const char *haystack, const char *needle) {
    if (!haystack || !needle)
        return false;
    const size_t nlen = std::strlen(needle);
    for (const char *p = haystack; *p; ++p) {
        if (strncasecmp(p, needle, nlen) == 0)
            return true;
    }
    return false;
}

} // namespace

EvdevHaptics::~EvdevHaptics() {
    shutdown();
}

uint64_t EvdevHaptics::monotonicNowMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

std::string EvdevHaptics::configPath() {
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        return {};
    return std::string(home) + "/.config/duo/kbd-haptics";
}

void EvdevHaptics::reloadPreference() {
    enabled_ = true;
    const std::string p = configPath();
    if (p.empty())
        return;
    FILE *f = std::fopen(p.c_str(), "r");
    if (!f)
        return;
    char buf[32]{};
    if (std::fgets(buf, sizeof(buf), f)) {
        if (buf[0] == '0' || strncasecmp(buf, "off", 3) == 0 ||
            strncasecmp(buf, "false", 5) == 0) {
            enabled_ = false;
        }
    }
    std::fclose(f);
}

void EvdevHaptics::savePreference() const {
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        return;
    std::string dir = std::string(home) + "/.config/duo";
    mkdir((std::string(home) + "/.config").c_str(), 0755);
    mkdir(dir.c_str(), 0755);
    const std::string p = dir + "/kbd-haptics";
    FILE *f = std::fopen(p.c_str(), "w");
    if (!f)
        return;
    std::fprintf(f, "%d\n", enabled_ ? 1 : 0);
    std::fclose(f);
}

bool EvdevHaptics::init(bool debug) {
    shutdown();
    reloadPreference();

    DIR *dir = opendir("/dev/input");
    if (!dir)
        return false;

    int best_fd = -1;
    int best_score = -1;
    std::string best_path;
    std::string best_name;

    struct dirent *ent = nullptr;
    while ((ent = readdir(dir)) != nullptr) {
        if (std::strncmp(ent->d_name, "event", 5) != 0)
            continue;
        std::string path = std::string("/dev/input/") + ent->d_name;
        int fd = open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;

        unsigned long ev_bits[(EV_MAX / (sizeof(unsigned long) * 8)) + 1]{};
        if (ioctl(fd, EVIOCGBIT(0, sizeof(ev_bits)), ev_bits) < 0 ||
            !testBit(ev_bits, EV_FF)) {
            close(fd);
            continue;
        }

        unsigned long ff_bits[(FF_MAX / (sizeof(unsigned long) * 8)) + 1]{};
        if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff_bits)), ff_bits) < 0 ||
            (!testBit(ff_bits, FF_RUMBLE) && !testBit(ff_bits, FF_PERIODIC))) {
            close(fd);
            continue;
        }

        char name[256] = "unknown";
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);

        int score = 1;
        if (strContainsIgnoreCase(name, "aw86927"))
            score = 100;
        else if (strContainsIgnoreCase(name, "haptics") ||
                 strContainsIgnoreCase(name, "vibrator") ||
                 strContainsIgnoreCase(name, "lra"))
            score = 50;

        if (score > best_score) {
            if (best_fd >= 0)
                close(best_fd);
            best_fd = fd;
            best_score = score;
            best_path = path;
            best_name = name;
        } else {
            close(fd);
        }
    }
    closedir(dir);

    if (best_fd < 0) {
        if (debug)
            std::fprintf(stderr, "duo-kbd: no EV_FF haptics device found\n");
        return false;
    }

    // Set master FF gain to 0xFFFF.
    struct input_event gain{};
    gain.type = EV_FF;
    gain.code = FF_GAIN;
    gain.value = 0xFFFF;
    if (write(best_fd, &gain, sizeof(gain)) < 0 && errno != EAGAIN) {
        if (debug)
            std::fprintf(stderr, "duo-kbd: FF_GAIN write failed: %s\n", std::strerror(errno));
    }

    // Upload reusable short LRA rumble effects:
    // Light tap/repeat: 18 ms @ 0x6000; Medium long-press: 26 ms @ 0x9000.
    struct ff_effect light{};
    light.type = FF_RUMBLE;
    light.id = -1;
    light.u.rumble.strong_magnitude = 0x6000;
    light.u.rumble.weak_magnitude = 0x6000;
    light.replay.length = 18;
    light.replay.delay = 0;
    if (ioctl(best_fd, EVIOCSFF, &light) < 0) {
        std::fprintf(stderr, "duo-kbd: EVIOCSFF light failed on %s: %s\n",
                     best_path.c_str(), std::strerror(errno));
        close(best_fd);
        return false;
    }

    struct ff_effect medium{};
    medium.type = FF_RUMBLE;
    medium.id = -1;
    medium.u.rumble.strong_magnitude = 0x9000;
    medium.u.rumble.weak_magnitude = 0x9000;
    medium.replay.length = 26;
    medium.replay.delay = 0;
    if (ioctl(best_fd, EVIOCSFF, &medium) < 0) {
        std::fprintf(stderr, "duo-kbd: EVIOCSFF medium fallback to light on %s: %s\n",
                     best_path.c_str(), std::strerror(errno));
        medium.id = light.id;
    }

    fd_ = best_fd;
    light_id_ = light.id;
    medium_id_ = medium.id;
    dev_path_ = best_path;
    dev_name_ = best_name;

    if (debug) {
        std::fprintf(stderr, "duo-kbd: haptics ready on %s (%s), ids=[%d, %d], enabled=%d\n",
                     dev_path_.c_str(), dev_name_.c_str(), light_id_, medium_id_, enabled_ ? 1 : 0);
    }
    return true;
}

void EvdevHaptics::playEffect(int effect_id, bool is_medium) {
    if (!enabled_ || fd_ < 0 || effect_id < 0)
        return;

    const uint64_t now = monotonicNowMs();
    const uint64_t min_gap = (is_medium && !last_was_medium_) ? 10ULL : 22ULL;
    if (last_play_ms_ != 0 && (now - last_play_ms_) < min_gap)
        return;

    struct input_event play{};
    play.type = EV_FF;
    play.code = static_cast<uint16_t>(effect_id);
    play.value = 1;
    if (write(fd_, &play, sizeof(play)) >= 0) {
        last_play_ms_ = now;
        last_was_medium_ = is_medium;
    }
}

void EvdevHaptics::playLight() {
    playEffect(light_id_, false);
}

void EvdevHaptics::playMedium() {
    playEffect(medium_id_, true);
}

void EvdevHaptics::setEnabled(bool enabled) {
    if (enabled_ == enabled)
        return;
    enabled_ = enabled;
    savePreference();
}

void EvdevHaptics::shutdown() {
    if (fd_ >= 0) {
        if (light_id_ >= 0)
            ioctl(fd_, EVIOCRMFF, light_id_);
        if (medium_id_ >= 0 && medium_id_ != light_id_)
            ioctl(fd_, EVIOCRMFF, medium_id_);
        close(fd_);
        fd_ = -1;
    }
    light_id_ = -1;
    medium_id_ = -1;
}

} // namespace duokbd
