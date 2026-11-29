#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct pollfd;

namespace duokbd {

enum class VoiceState : uint8_t {
    Idle = 0,
    Recording = 1,
    Transcribing = 2,
};

enum class VoiceBannerKind : uint8_t {
    None = 0,
    Recording = 1,
    Transcribing = 2,
    Sent = 3,
    Error = 4,
};

struct VoiceConfig {
    std::string model_override; // "" or "auto" = auto-select fastest
    int max_record_sec = 15;
    bool live_draft_enabled = true;
    bool base_polish_enabled = false;
    bool trailing_space = true;
    int threads = 4;
    int draft_interval_ms = 1500;
    size_t draft_min_audio_bytes = 38400; // 1.2s @ 16 kHz mono s16
};

struct VoiceUiSnapshot {
    VoiceState state = VoiceState::Idle;
    VoiceBannerKind banner_kind = VoiceBannerKind::None;
    int elapsed_sec = 0;
    int max_sec = 15;
    float vu_level = 0.0f;
    std::string draft_text;
    std::string final_text;
    std::string status_text;
    std::string error_text;
    int64_t last_transcribe_ms = 0;
    double last_rt_factor = 0.0;
    bool pulse_phase = false;
    bool ready = false;
};

class VoiceDictator {
public:
    static constexpr int kDefaultMaxRecordSec = 15;
    static constexpr int kMinMaxRecordSec = 5;
    static constexpr int kMaxMaxRecordSec = 30;
    static constexpr uint32_t kSampleRate = 16000;
    static constexpr uint16_t kChannels = 1;
    static constexpr uint32_t kBytesPerSecond = kSampleRate * kChannels * 2;
    static constexpr size_t kMinPcmBytes = kBytesPerSecond / 10;          // 100 ms
    static constexpr size_t kDraftMaxWindowBytes = kBytesPerSecond * 10; // rolling 10s
    static constexpr size_t kDraftMinNewBytes = kBytesPerSecond / 2;     // 0.5s new audio
    static constexpr uint64_t kBannerLingerMs = 3000;

    VoiceDictator() = default;
    ~VoiceDictator();

    VoiceDictator(const VoiceDictator &) = delete;
    VoiceDictator &operator=(const VoiceDictator &) = delete;

    void setConfig(const VoiceConfig &cfg);
    const VoiceConfig &config() const { return cfg_; }

    // Test overrides (empty clears override back to system discovery).
    void setWhisperBinaryOverride(const std::string &path) { whisper_bin_override_ = path; }
    void setModelPathOverride(const std::string &path) { model_override_test_ = path; }
    void setRecorderOverride(const std::string &program, const std::vector<std::string> &args);

    void setOnUiChanged(std::function<void()> cb) { on_ui_changed_ = std::move(cb); }
    void setOnTranscriptReady(
        std::function<void(const std::string &cleaned, const std::string &payload)> cb) {
        on_transcript_ready_ = std::move(cb);
    }

    VoiceState state() const { return state_; }
    bool isReady() const;
    bool isBannerVisible(uint64_t now_ms) const;
    std::string resolvedWhisperBinary() const;
    std::string resolvedDraftModelPath() const;
    std::string resolvedFinalModelPath() const;
    std::string resolvedRecorderBinary() const;
    VoiceUiSnapshot snapshot(uint64_t now_ms) const;

    void toggleRecording(uint64_t now_ms);
    void startRecording(uint64_t now_ms);
    void stopAndTranscribe(uint64_t now_ms);
    void cancel(uint64_t now_ms);

    // POSIX poll / signalfd integration.
    void collectPollFds(std::vector<struct pollfd> &out_pfds) const;
    void handlePollEvents(const struct pollfd *pfds, size_t count, uint64_t now_ms);
    void onSigChild(uint64_t now_ms);
    bool onTick(uint64_t now_ms);
    uint64_t nextDeadlineMs() const;

    // Pure C++ utilities (exposed for unit tests).
    static std::vector<uint8_t> buildWavFromPcm16(
        const uint8_t *pcm,
        size_t len,
        uint32_t sample_rate = kSampleRate,
        uint16_t channels = kChannels);
    static float computeRmsLevel(const uint8_t *pcm, size_t len);
    static int computeAudioContext(double duration_sec) noexcept;
    static std::string sanitizeTranscript(const std::string &raw);
    static std::string findWhisperBinary();
    static std::vector<std::string> findAvailableModels();
    static std::string findRecorderBinary();

private:
    void cancelDraft();
    void stopRecorderProcess();
    void drainFdNonBlocking(int fd, std::vector<uint8_t> &buf, size_t max_bytes, bool *eof_out);
    void drainStringFdNonBlocking(int fd, std::string &out, bool *eof_out);
    void maybeLaunchDraftPass(uint64_t now_ms);
    void processDraftExit(int status);
    void processFinalExit(int status, uint64_t now_ms);
    void finishDraftPass();
    void finishFinalPass(uint64_t now_ms);
    void setErrorBanner(const std::string &msg, uint64_t now_ms);
    void notifyUi();

    VoiceConfig cfg_{};
    std::string whisper_bin_override_;
    std::string model_override_test_;
    std::string recorder_prog_override_;
    std::vector<std::string> recorder_args_override_;

    std::function<void()> on_ui_changed_;
    std::function<void(const std::string &, const std::string &)> on_transcript_ready_;

    VoiceState state_ = VoiceState::Idle;
    VoiceBannerKind banner_kind_ = VoiceBannerKind::None;
    uint64_t banner_expire_ms_ = 0;

    int rec_pid_ = -1;
    int rec_fd_ = -1;
    uint64_t rec_start_ms_ = 0;
    uint64_t next_progress_ms_ = 0;
    uint64_t next_draft_ms_ = 0;
    bool pulse_phase_ = false;
    float vu_level_ = 0.0f;
    std::vector<uint8_t> pcm_buf_;
    size_t last_draft_bytes_ = 0;

    int draft_pid_ = -1;
    int draft_fd_ = -1;
    std::string draft_wav_path_;
    std::string draft_stdout_;
    std::string draft_text_;
    uint64_t draft_deadline_ms_ = 0;

    int final_pid_ = -1;
    int final_fd_ = -1;
    std::string final_wav_path_;
    std::string final_stdout_;
    uint64_t final_start_ms_ = 0;
    uint64_t final_deadline_ms_ = 0;
    double pending_audio_dur_sec_ = 0.0;

    std::string final_text_;
    std::string status_text_;
    std::string error_text_;
    int64_t last_transcribe_ms_ = 0;
    double last_rt_factor_ = 0.0;
    uint64_t wav_seq_ = 0;
};

} // namespace duokbd
