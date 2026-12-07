#pragma once

#include "libretro.h"
#include "retro_gl_canvas.h"
#include "retroid_models.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QString>
#include <QTimer>

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace duoretroid {

struct HostFrameStats {
    double fps = 0.0;
    double avgFps = 0.0;
    double avgFrameMs = 0.0;
    double p50FrameMs = 0.0;
    double p95FrameMs = 0.0;
    double p99FrameMs = 0.0;
    double low1Fps = 0.0;
    double jitterSdMs = 0.0;
    double coreExecMs = 0.0;
    double presentMs = 0.0;
    double avgRunMs = 0.0;
    double p95RunMs = 0.0;
    double p99RunMs = 0.0;
    uint64_t frames = 0;
    uint32_t audioUnderruns = 0;
    bool pinnedA73 = false;
    bool pinnedEcoLittle = false;
    bool ecoPromotedToBig = false;
    bool pinnedNdsCore4 = false;
    int ndsRasterThreadsPinned = 0;
    bool uclampApplied = false;
    bool rewindThrottled = false;
    bool vblankSynced = false;
    double measuredVblankHz = 0.0;
    bool runAheadActive = false;
    bool runAheadAutoBypassed = false;
    double avgSerializeMs = 0.0;
    uint64_t dp1PresentedFrames = 0;
    uint64_t dp1SkippedFrames = 0;
    double dp1SkipPercent = 0.0;
    FramePixelFormat pixelFormat = FramePixelFormat::Rgba8888;
    QVector<double> frameTimeSamplesMs; // Rolling up to 200 real frame-to-frame ms samples
};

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

    bool isRunning() const { return m_gameLoaded.load(std::memory_order_acquire); }
    bool isPaused() const { return m_paused.load(std::memory_order_acquire); }
    bool isDualScreenGame() const { return m_dualScreen; }
    bool isFastForward() const { return m_fastForward.load(std::memory_order_acquire); }
    bool isRewinding() const { return m_rewinding.load(std::memory_order_acquire); }
    bool requestedHwRender() const { return m_requestedHwRender; }
    const RomEntry &activeRom() const { return m_activeRom; }
    QString coreName() const { return m_coreName; }
    double targetFps() const { return m_targetFps; }

    void setPaused(bool paused);
    void setFastForward(bool enabled, int multiplier = 3);
    void setRewinding(bool enabled);
    void setRewindEnabled(bool enabled) { m_rewindEnabled.store(enabled, std::memory_order_relaxed); }
    void setRunAheadEnabled(bool enabled) { m_runAheadEnabled.store(enabled, std::memory_order_release); }
    bool isRunAheadEnabled() const { return m_runAheadEnabled.load(std::memory_order_acquire); }
    void setVBlankSyncEnabled(bool enabled) { m_vblankSyncEnabled.store(enabled, std::memory_order_release); }
    void setPerformanceMode(PerformanceMode mode) { m_perfMode = mode; }
    void notifyVBlank(int64_t monotonicNs, uint64_t paintedSeq);
    void updateDp1Counters(uint64_t presented, uint64_t skipped);
    void setAudioVolume(int percent); // 0..100
    void setMuteAudio(bool mute) { m_muteAudio.store(mute, std::memory_order_relaxed); }
    void resetGame();

    // Save/Load states (0..5) + direct file load + SRAM persistence (synchronized safely with m_emuThread!)
    bool saveState(int slot, const QImage &thumbOverride = {});
    bool loadState(int slot);
    bool loadStateFromFile(const QString &statePath);
    void flushSaveRam();

    // Thread-safe input setters (from keyboard / DuoGamepad / DS bottom touchscreen)
    void setButtonState(int retroJoypadId, bool pressed);
    void setAnalogState(int index, int axis, int16_t value);
    void setPointerState(bool pressed, int16_t rx, int16_t ry);
    void clearAllInputs();

    // Latest frame snapshot (for thumbnail capture) & telemetry
    QImage captureFrameImage(bool topHalfOnly = false) const;
    quint64 frameCount() const { return m_frameCount.load(std::memory_order_relaxed); }
    HostFrameStats latestStats() const;

    // Populates proven non-destructive SM6125 core defaults before retro_init()
    static void applySm6125CoreDefaults(QHash<QByteArray, QByteArray> &vars,
                                        const SystemSpec &sys,
                                        const RomEntry &rom,
                                        const QString &corePath);

Q_SIGNALS:
    void framePacketReady(std::shared_ptr<const duoretroid::FramePacket> packet);
    void frameTimesReady(const QVector<double> &samplesMs);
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
    void emuThreadLoop();
    bool runOnEmuThreadSync(std::function<bool()> fn);
    void restoreRunAheadStateUnlocked();
    int pinNewMelondsWorkerThreads();
    void loadSaveRam();
    void flushSaveRamUnlocked();
    void startAudioThread(double sampleRate);
    void stopAudioThread();
    bool extractRomFromZipIfNeeded(const QString &zipPath, const QString &validExts, QString &outTempPath);

    RomEntry m_activeRom;
    SystemSpec m_activeSys;
    PerformanceMode m_perfMode = PerformanceMode::Auto;
    QString m_coreName;
    QByteArray m_biosDirUtf8;
    QByteArray m_saveDirUtf8;
    QByteArray m_corePathUtf8;
    QByteArray m_romDataBuf;
    QString m_tempExtractedRom;

    bool m_coreInited = false;
    std::atomic<bool> m_gameLoaded{false};
    std::atomic<bool> m_paused{false};
    bool m_dualScreen = false;
    bool m_isMelonDs = false;
    bool m_ecoLittleMode = false;
    bool m_requestedHwRender = false;
    std::atomic<bool> m_fastForward{false};
    std::atomic<int> m_fastForwardRate{3};
    std::atomic<bool> m_rewinding{false};
    std::atomic<bool> m_rewindEnabled{true};
    bool m_rewindAutoThrottled = false;
    int m_rewindStride = 15;

    // 1-Frame Predictive Run-Ahead state (fast 2D cores, zero per-frame heap alloc!)
    std::atomic<bool> m_runAheadEnabled{true};
    bool m_runAheadEligible = false;
    bool m_runAheadAutoBypassed = false;
    bool m_runAheadDirty = false;
    bool m_suppressVideo = false;
    bool m_suppressAudio = false;
    std::vector<uint8_t> m_runAheadBuf;

    // 1:1 Hardware-Locked DSI-1 Wayland VBlank Sync + measured panel cadence
    std::atomic<bool> m_vblankSyncEnabled{true};
    std::mutex m_vblankMtx;
    std::condition_variable m_vblankCv;
    std::atomic<uint64_t> m_vblankSeq{0};
    std::atomic<uint64_t> m_lastPaintedSeq{0};
    std::atomic<int64_t> m_lastVblankNs{0};
    std::atomic<double> m_measuredVblankHz{59.812};
    std::atomic<bool> m_vblankLiveActive{false};

    // DP-1 Dirty-Screen Gating telemetry counters (updated lock-free from GUI canvas)
    std::atomic<uint64_t> m_dp1Presented{0};
    std::atomic<uint64_t> m_dp1Skipped{0};

    // Thread affinity / cluster pinning discovery state
    std::set<int> m_preCoreTids;
    std::set<int> m_pinnedWorkerTids;
    int m_mainUiTid = 0;
    std::atomic<int> m_emuTid{0};
    std::atomic<int> m_audioTid{0};

    // Reusable FramePacket pool (eliminates 60/s 192 KB heap allocations)
    std::array<std::shared_ptr<FramePacket>, 4> m_packetPool;

    enum retro_pixel_format m_pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;
    double m_targetFps = 60.0;
    double m_sampleRate = 48000.0;
    float m_aspectRatio = 4.0f / 3.0f;

    // Zero-copy latest packet + sequence counter
    mutable std::mutex m_frameMtx;
    std::shared_ptr<const FramePacket> m_latestPacket;
    uint64_t m_frameSeq = 0;

    // Atomic / lock-free input state (GUI thread writes, A73 emu thread reads!)
    std::atomic<uint16_t> m_buttonMask{0};
    std::array<std::atomic<int16_t>, 4> m_analogs{}; // Lx, Ly, Rx, Ry
    std::atomic<bool> m_pointerPressed{false};
    std::atomic<int16_t> m_pointerX{0};
    std::atomic<int16_t> m_pointerY{0};

    // Core options storage (V0 + V1 + V2)
    QHash<QByteArray, QByteArray> m_coreVars;

    // Dedicated A73 real-time emulation thread + command queue
    std::thread m_emuThread;
    std::atomic<bool> m_emuStop{false};
    std::mutex m_cmdMtx;
    std::condition_variable m_cmdCv;
    std::function<bool()> m_pendingCmd;
    bool m_pendingCmdResult = false;
    bool m_pendingCmdDone = false;

    QTimer *m_sramTimer = nullptr;
    std::atomic<uint64_t> m_frameCount{0};
    std::atomic<double> m_lastPresentMs{0.0};

    mutable std::mutex m_statsMtx;
    HostFrameStats m_stats;

    // Rewind ring buffer (max 60 snapshots / 24 MB)
    std::deque<QByteArray> m_rewindRing;
    size_t m_rewindTotalBytes = 0;

    // Lock-free SPSC audio ring + Dynamic Rate Control (DRC) + Pulse/PipeWire thread
    static constexpr size_t kAudioRingFrames = 8192; // ~170ms @ 48kHz, power-of-2
    std::vector<int16_t> m_audioRing;
    std::atomic<uint32_t> m_audioWritePos{0};
    std::atomic<uint32_t> m_audioReadPos{0};
    std::atomic<uint32_t> m_audioUnderruns{0};
    double m_drcFrac = 0.0;
    double m_drcRatio = 1.0;
    int16_t m_drcPrevL = 0;
    int16_t m_drcPrevR = 0;

    void *m_pulseDl = nullptr;
    std::thread m_audioThread;
    std::atomic<bool> m_audioStop{false};
    std::atomic<int> m_audioVolume{90};
    std::atomic<bool> m_muteAudio{false};
    std::mutex m_audioWakeMtx;
    std::condition_variable m_audioWakeCv;
};

} // namespace duoretroid

Q_DECLARE_METATYPE(std::shared_ptr<const duoretroid::FramePacket>)
