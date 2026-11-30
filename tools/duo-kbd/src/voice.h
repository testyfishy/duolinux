#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct pollfd;
struct SherpaOnnxOnlineRecognizer;

namespace duokbd {

enum class VoiceState : uint8_t {
    Idle = 0,
    Loading = 1,   // Pre-warm still completing after user tapped Mic
    Recording = 2, // Active real-time word-by-word streaming directly to cursor
};

struct VoiceConfig {
    std::string model_dir_override; // "" = auto-discover streaming-zipformer-en
    std::string lib_path_override;  // "" = auto-discover libsherpa-onnx-c-api.so
    bool trailing_space = false;
    bool prewarm_on_start = true;
    int threads = 4;
    float endpoint_silence_sec = 0.85f; // Natural pause flush duration
};

struct VoiceUiSnapshot {
    VoiceState state = VoiceState::Idle;
    float vu_level = 0.0f;
    bool ready = false;
    bool loaded = false;
    bool warming = false;
    bool error_flash = false;
    std::string error_text;
};

// Pure C++ append-only streaming word committer (unit-testable, zero backspaces).
// Tracks words emitted so far in the current utterance and returns only newly
// stabilized complete words (words followed by a subsequent word, or flushed on
// endpoint/stop) so browser address bars (Firefox AwesomeBar) and terminals are
// never scrambled by mid-sentence backspaces.
class StreamingWordCommitter {
public:
    void reset();

    // Feed latest cumulative streaming hypothesis for the current utterance.
    // Returns newly completed words ready to type directly at the cursor (may be empty).
    std::string update(const std::string &hypothesis, bool flush_final, bool trailing_space);

    // Split a hypothesis into whitespace-delimited words.
    static std::vector<std::string> splitWords(const std::string &text);

private:
    size_t committed_words_ = 0;
    bool emitted_any_in_session_ = false;
};

struct SherpaModelFiles {
    std::string dir;
    std::string encoder;
    std::string decoder;
    std::string joiner;
    std::string tokens;

    bool valid() const {
        return !encoder.empty() && !decoder.empty() && !joiner.empty() && !tokens.empty();
    }
};

class VoiceDictator {
public:
    static constexpr uint32_t kSampleRate = 16000;
    static constexpr uint16_t kChannels = 1;
    static constexpr uint32_t kBytesPerSecond = kSampleRate * kChannels * 2;
    static constexpr uint64_t kErrorFlashMs = 1800;

    VoiceDictator();
    ~VoiceDictator();

    VoiceDictator(const VoiceDictator &) = delete;
    VoiceDictator &operator=(const VoiceDictator &) = delete;

    void setConfig(const VoiceConfig &cfg);
    VoiceConfig config() const;

    // Pre-load the streaming Zipformer model asynchronously on a low-priority
    // background thread so tapping Mic starts streaming in 0 ms.
    void prewarmAsync();

    // Test overrides.
    void setRecorderOverride(const std::string &program, const std::vector<std::string> &args);

    void setOnUiChanged(std::function<void()> cb) { on_ui_changed_ = std::move(cb); }
    void setOnTextChunk(std::function<void(const std::string &text)> cb) {
        on_text_chunk_ = std::move(cb);
    }

    VoiceState state() const { return state_.load(); }
    bool isReady() const;
    bool isModelLoaded() const { return model_loaded_.load(); }
    VoiceUiSnapshot snapshot(uint64_t now_ms) const;

    void toggleRecording(uint64_t now_ms);
    void startRecording(uint64_t now_ms);
    void stopRecording(uint64_t now_ms);
    void cancel(uint64_t now_ms);

    // POSIX poll integration via eventfd.
    void collectPollFds(std::vector<struct pollfd> &out_pfds) const;
    void handlePollEvents(const struct pollfd *pfds, size_t count, uint64_t now_ms);
    bool onTick(uint64_t now_ms);
    uint64_t nextDeadlineMs() const;

    // Pure C++ utilities (exposed for unit tests & diagnostics).
    static float computeRmsLevel(const uint8_t *pcm, size_t len);
    static std::string findSherpaLibrary();
    static SherpaModelFiles findStreamingModel(const std::string &override_dir = {});
    static std::string findRecorderBinary();

private:
    struct SherpaApi;

    bool ensureRecognizerLoadedLocked(const VoiceConfig &cfg, std::string *err_out);
    void releaseRecognizerLocked();
    void unloadRecognizer();
    void workerLoop();
    void enqueueText(const std::string &text);
    void signalEventFd();
    void setError(const std::string &msg, uint64_t now_ms);

    mutable std::mutex cfg_mu_;
    VoiceConfig cfg_{};
    std::string recorder_prog_override_;
    std::vector<std::string> recorder_args_override_;

    std::function<void()> on_ui_changed_;
    std::function<void(const std::string &)> on_text_chunk_;

    int event_fd_ = -1;

    std::atomic<VoiceState> state_{VoiceState::Idle};
    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> warming_{false};
    std::atomic<bool> model_loaded_{false};
    std::atomic<float> vu_level_{0.0f};
    std::atomic<uint64_t> error_until_ms_{0};

    mutable std::mutex queue_mu_;
    std::deque<std::string> pending_chunks_;
    std::string last_error_;
    bool ui_dirty_from_worker_ = false;

    // Recognizer lifecycle (protected by rec_mu_ so prewarm thread & worker share safely).
    std::mutex rec_mu_;
    void *dl_handle_ = nullptr;
    SherpaApi *api_ = nullptr;
    const SherpaOnnxOnlineRecognizer *recognizer_ = nullptr;
    std::string loaded_model_dir_;
    int loaded_threads_ = 0;

    std::thread prewarm_thread_;
    std::thread worker_thread_;
    std::atomic<int> active_rec_pid_{-1};
};

} // namespace duokbd
