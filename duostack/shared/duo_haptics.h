#pragma once

namespace duoshared {

class DuoHaptics {
public:
    static DuoHaptics &instance();

    void setEnabled(bool enabled);
    bool isEnabled() const;
    static bool readGlobalPreference();

    // Ultra-light 12 ms LRA detent tick (e.g., A-Z alphabet scroll letter transition)
    void playTick();
    // Crisp 22 ms LRA confirm pulse (e.g., 2s Cinema Dim unlock)
    void playConfirm();

private:
    DuoHaptics() = default;
    ~DuoHaptics();
    DuoHaptics(const DuoHaptics &) = delete;
    DuoHaptics &operator=(const DuoHaptics &) = delete;

    bool ensureInit();
    void playEffect(int effectId, unsigned long long minGapMs);

    int m_fd = -1;
    int m_tickId = -1;
    int m_confirmId = -1;
    bool m_initAttempted = false;
    bool m_enabled = true;
    unsigned long long m_lastPlayMs = 0;
};

} // namespace duoshared
