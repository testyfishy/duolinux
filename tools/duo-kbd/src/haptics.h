#pragma once

#include <cstdint>
#include <string>

namespace duokbd {

class IHaptics {
public:
    virtual ~IHaptics() = default;
    virtual void playLight() = 0;
    virtual void playMedium() = 0;
    virtual bool isEnabled() const = 0;
    virtual void setEnabled(bool enabled) = 0;
};

// Direct Linux EV_FF LRA haptics driver targeting aw86927-haptics
// (or any /dev/input/event* node supporting EV_FF + FF_RUMBLE/FF_PERIODIC).
class EvdevHaptics final : public IHaptics {
public:
    EvdevHaptics() = default;
    ~EvdevHaptics() override;

    EvdevHaptics(const EvdevHaptics &) = delete;
    EvdevHaptics &operator=(const EvdevHaptics &) = delete;

    bool init(bool debug = false);
    void shutdown();
    void reloadPreference();

    bool isDeviceReady() const { return fd_ >= 0 && light_id_ >= 0; }
    const std::string &deviceNode() const { return dev_path_; }
    const std::string &deviceName() const { return dev_name_; }

    void playLight() override;
    void playMedium() override;
    bool isEnabled() const override { return enabled_; }
    void setEnabled(bool enabled) override;

private:
    static uint64_t monotonicNowMs();
    static std::string configPath();
    void savePreference() const;
    void playEffect(int effect_id, bool is_medium);

    int fd_ = -1;
    int light_id_ = -1;
    int medium_id_ = -1;
    bool enabled_ = true;
    uint64_t last_play_ms_ = 0;
    bool last_was_medium_ = false;
    std::string dev_path_;
    std::string dev_name_;
};

} // namespace duokbd
