#pragma once

#include <QString>

namespace duoshared {

// Unified OS-wide PipeWire / WirePlumber volume control (0..125%).
// Keeps application players (libmpv2 / GStreamer) at 100% unity so the handheld has
// one single volume level synchronized with hardware keys and KDE Plasma OSD.
class SystemAudio {
public:
    static constexpr int kSoftMaxPercent = 100;
    static constexpr int kBoostMaxPercent = 125;

    // Reads @DEFAULT_AUDIO_SINK@ volume via wpctl (0..125). Returns fallbackPct on error.
    static int readVolumePercent(int fallbackPct = 70, bool *mutedOut = nullptr);

    // Sets @DEFAULT_AUDIO_SINK@ volume asynchronously via wpctl (clamped 0..125).
    // Automatically unmutes when percent > 0.
    static void writeVolumePercent(int percent, bool triggerPlasmaOsd = false);

    // Shows KDE Plasma's native volume OSD (supports >100% boost visualization).
    static void showPlasmaVolumeOsd(int percent);
};

} // namespace duoshared
