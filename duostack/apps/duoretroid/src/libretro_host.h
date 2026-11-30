#pragma once

#include "libretro.h"
#include "retroid_models.h"

#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace duoretroid {

class LibretroHost : public QObject {
    Q_OBJECT
public:
    explicit LibretroHost(QObject *parent = nullptr);
    ~LibretroHost() override;

    bool loadGame(const QString &corePath,
                  const RomEntry &rom,
                  const SystemSpec &sys,
                  const QString &biosDir,
                  const QString &saveDir,
                  QString &errorOut);
    void unloadGame();

    bool isRunning() const { return m_gameLoaded; }
    bool isPaused() const { return m_paused; }
    bool isDualScreenGame() const { return m_dualScreen; }
    bool isFastForward() const { return m_fastForward; }
    bool isRewinding() const { return m_rewinding; }
    const RomEntry &activeRom() const { return m_activeRom; }
    QString coreName() const { return m_coreName; }
    double targetFps() const { return m_targetFps; }

    void setPaused(bool paused);
    void setFastForward(bool enabled, int multiplier = 3);
    void setRewinding(bool enabled);
    void setRewindEnabled(bool enabled) { m_rewindEnabled = enabled; }
    void setAudioVolume(int percent); // 0..100
    void setMuteAudio(bool mute) { m_muteAudio = mute; }
    void resetGame();

    // Save/Load states (0..5) + SRAM persistence
    bool saveState(int slot, const QImage &thumbOverride = {});
    bool loadState(int slot);
    void flushSaveRam();

    // Input setters (from keyboard / DuoGamepad / DS bottom touchscreen)
    void setButtonState(int retroJoypadId, bool pressed);
    void setAnalogState(int index, int axis, int16_t value);
    void setPointerState(bool pressed, int16_t rx, int16_t ry);
    void clearAllInputs();

    // Latest RGBA frame buffer snapshot (for direct thumbnail capture)
    QImage captureFrameImage(bool topHalfOnly = false) const;
    quint64 frameCount() const { return m_frameCount; }

Q_SIGNALS:
    void frameReady(const uint8_t *rgba, int width, int height, float aspect, bool dualScreen);
    void statsUpdated(double fps, double frameMs);
    void coreMessage(const QString &msg);
    void stateSaved(int slot, const QString &thumbPath);
    void stateLoaded(int slot);
    void hotkeyTriggered(const QString &action); // quick_menu | save | load | ff
    void gameStopped();

private:
    // Dynamic libretro C function pointers
    void *m_dlHandle = nullptr;
    unsigned (*m_retroApiVersion)() = nullptr;
    void (*m_retroInit)() = nullptr;
    void (*m_retroDeinit)() = nullptr;
    void (*m_retroSetEnvironment)(retro_environment_t) = nullptr;
    void (*m_retroSetVideoRefresh)(retro_video_refresh_t) = nullptr;
    void (*m_retroSetAudioSample)(retro_audio_sample_t) = nullptr;
    void (*m_retroSetAudioSampleBatch)(retro_audio_sample_batch_t) = nullptr;
    void (*m_retroSetInputPoll)(retro_input_poll_t) = nullptr;
    void (*m_retroSetInputState)(retro_input_state_t) = nullptr;
    void (*m_retroGetSystemInfo)(struct retro_system_info *) = nullptr;
    void (*m_retroGetSystemAvInfo)(struct retro_system_av_info *) = nullptr;
    void (*m_retroReset)() = nullptr;
    void (*m_retroRun)() = nullptr;
    size_t (*m_retroSerializeSize)() = nullptr;
    bool (*m_retroSerialize)(void *, size_t) = nullptr;
    bool (*m_retroUnserialize)(const void *, size_t) = nullptr;
    bool (*m_retroLoadGame)(const struct retro_game_info *) = nullptr;
    void (*m_retroUnloadGame)() = nullptr;
    void *(*m_retroGetMemoryData)(unsigned) = nullptr;
    size_t (*m_retroGetMemorySize)(unsigned) = nullptr;

    // Singleton active instance for C callbacks
    static LibretroHost *s_active;
    static bool cbEnvironment(unsigned cmd, void *data);
    static void cbVideoRefresh(const void *data, unsigned width, unsigned height, size_t pitch);
    static void cbAudioSample(int16_t left, int16_t right);
    static size_t cbAudioSampleBatch(const int16_t *data, size_t frames);
    static void cbInputPoll();
    static int16_t cbInputState(unsigned port, unsigned device, unsigned index, unsigned id);
    static bool cbSetRumble(unsigned port, enum retro_rumble_effect effect, uint16_t strength);
    static void cbLog(enum retro_log_level level, const char *fmt, ...);

    bool handleEnvironment(unsigned cmd, void *data);
    void handleVideo(const void *data, unsigned width, unsigned height, size_t pitch);
    void pushAudioFrames(const int16_t *stereoFrames, size_t frames);
    void onFrameTick();
    void loadSaveRam();
    void startAudioThread(double sampleRate);
    void stopAudioThread();

    RomEntry m_activeRom;
    SystemSpec m_activeSys;
    QString m_coreName;
    QByteArray m_biosDirUtf8;
    QByteArray m_saveDirUtf8;
    QByteArray m_corePathUtf8;
    QByteArray m_romDataBuf;
    QString m_tempExtractedRom;

    bool m_coreInited = false;
    bool m_gameLoaded = false;
    bool m_paused = false;
    bool m_dualScreen = false;
    bool m_fastForward = false;
    int m_fastForwardRate = 3;
    bool m_rewinding = false;
    bool m_rewindEnabled = true;

    enum retro_pixel_format m_pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;
    double m_targetFps = 60.0;
    double m_sampleRate = 48000.0;
    float m_aspectRatio = 4.0f / 3.0f;

    std::vector<uint8_t> m_rgbaBuf;
    int m_frameW = 0;
    int m_frameH = 0;

    // Input state
    std::array<bool, 16> m_buttons{};
    std::array<int16_t, 4> m_analogs{}; // Lx, Ly, Rx, Ry
    bool m_pointerPressed = false;
    int16_t m_pointerX = 0;
    int16_t m_pointerY = 0;

    // Core options storage
    QHash<QByteArray, QByteArray> m_coreVars;

    // Frame pacing & stats
    QTimer *m_tickTimer = nullptr;
    QTimer *m_sramTimer = nullptr;
    QElapsedTimer m_frameClock;
    QElapsedTimer m_fpsClock;
    double m_accumMs = 0.0;
    int m_fpsFrames = 0;
    double m_lastFrameMs = 16.67;
    quint64 m_frameCount = 0;

    // Rewind ring buffer (max 60 snapshots / 24 MB)
    std::deque<QByteArray> m_rewindRing;
    size_t m_rewindTotalBytes = 0;

    // PipeWire-Pulse async audio ring
    void *m_pulseDl = nullptr;
    std::thread m_audioThread;
    std::atomic<bool> m_audioStop{false};
    std::atomic<int> m_audioVolume{90};
    std::atomic<bool> m_muteAudio{false};
    std::mutex m_audioMtx;
    std::vector<int16_t> m_audioFifo;
};

} // namespace duoretroid
