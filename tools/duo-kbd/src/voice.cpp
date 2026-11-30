#include "voice.h"
#include "sherpa_c_api_min.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

namespace duokbd {

namespace {

uint64_t nowMonotonicMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL +
           static_cast<uint64_t>(ts.tv_nsec) / 1000000ULL;
}

bool isExecutableFile(const std::string &path) {
    return !path.empty() && ::access(path.c_str(), X_OK) == 0;
}

bool isReadableFile(const std::string &path) {
    return !path.empty() && ::access(path.c_str(), R_OK) == 0;
}

std::string baseName(const std::string &path) {
    const size_t pos = path.find_last_of('/');
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

bool endsWith(const std::string &s, const char *suffix) {
    const size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool startsWith(const std::string &s, const char *prefix) {
    const size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

std::string findInPath(const char *prog) {
    if (!prog || !*prog)
        return {};
    if (std::strchr(prog, '/'))
        return isExecutableFile(prog) ? std::string(prog) : std::string{};
    const char *env_path = std::getenv("PATH");
    if (!env_path)
        env_path = "/usr/local/bin:/usr/bin:/bin";
    std::stringstream ss(env_path);
    std::string dir;
    while (std::getline(ss, dir, ':')) {
        if (dir.empty())
            continue;
        std::string cand = dir + "/" + prog;
        if (isExecutableFile(cand))
            return cand;
    }
    return {};
}

int spawnRecorderPipe(const std::string &program, const std::vector<std::string> &args, int *out_fd) {
    *out_fd = -1;
    int pfd[2]{-1, -1};
    if (::pipe2(pfd, O_NONBLOCK | O_CLOEXEC) != 0)
        return -1;

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pfd[0]);
        ::close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);

        const int devnull = ::open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            ::dup2(devnull, STDIN_FILENO);
            ::dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO)
                ::close(devnull);
        }
        ::dup2(pfd[1], STDOUT_FILENO);
        ::close(pfd[0]);
        ::close(pfd[1]);

        std::vector<char *> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char *>(program.c_str()));
        for (const std::string &a : args)
            argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(program.c_str(), argv.data());
        _exit(127);
    }

    ::close(pfd[1]);
    *out_fd = pfd[0];
    return static_cast<int>(pid);
}

void stopChildProcess(int &pid) {
    if (pid <= 0)
        return;
    ::kill(pid, SIGTERM);
    int st = 0;
    bool reaped = false;
    for (int i = 0; i < 6; ++i) {
        const pid_t r = ::waitpid(pid, &st, WNOHANG);
        if (r == pid || r < 0) {
            reaped = true;
            break;
        }
        ::usleep(10 * 1000);
    }
    if (!reaped) {
        ::kill(pid, SIGKILL);
        while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    }
    pid = -1;
}

SherpaModelFiles inspectModelDir(const std::string &dir) {
    SherpaModelFiles out;
    DIR *dp = ::opendir(dir.c_str());
    if (!dp)
        return out;
    out.dir = dir;

    std::string enc_int8, enc_fp;
    std::string dec_int8, dec_fp;
    std::string joi_int8, joi_fp;
    std::string tok;

    while (struct dirent *ent = ::readdir(dp)) {
        const std::string name = ent->d_name;
        if (name == "." || name == "..")
            continue;
        const std::string fp = dir + "/" + name;
        if (!isReadableFile(fp))
            continue;
        if (name == "tokens.txt") {
            tok = fp;
        } else if (startsWith(name, "encoder") && endsWith(name, ".onnx")) {
            if (name.find(".int8.") != std::string::npos) enc_int8 = fp;
            else enc_fp = fp;
        } else if (startsWith(name, "decoder") && endsWith(name, ".onnx")) {
            if (name.find(".int8.") != std::string::npos) dec_int8 = fp;
            else dec_fp = fp;
        } else if (startsWith(name, "joiner") && endsWith(name, ".onnx")) {
            if (name.find(".int8.") != std::string::npos) joi_int8 = fp;
            else joi_fp = fp;
        }
    }
    ::closedir(dp);

    out.encoder = !enc_int8.empty() ? enc_int8 : enc_fp;
    out.decoder = !dec_fp.empty() ? dec_fp : dec_int8;
    out.joiner = !joi_int8.empty() ? joi_int8 : joi_fp;
    out.tokens = tok;
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// StreamingWordCommitter (pure C++, append-only, zero-backspace word emitter)
// ---------------------------------------------------------------------------

void StreamingWordCommitter::reset() {
    committed_words_ = 0;
}

std::vector<std::string> StreamingWordCommitter::splitWords(const std::string &text) {
    std::vector<std::string> out;
    size_t i = 0;
    const size_t n = text.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        if (i >= n)
            break;
        const size_t start = i;
        while (i < n && !std::isspace(static_cast<unsigned char>(text[i])))
            ++i;
        out.emplace_back(text.substr(start, i - start));
    }
    return out;
}

std::string StreamingWordCommitter::update(const std::string &hypothesis,
                                           bool flush_final,
                                           bool trailing_space) {
    const std::vector<std::string> words = splitWords(hypothesis);
    const size_t safe_count = flush_final
                                  ? words.size()
                                  : (words.size() > 1 ? (words.size() - 1) : 0);

    std::string emit;
    if (safe_count > committed_words_) {
        for (size_t i = committed_words_; i < safe_count; ++i) {
            if (emitted_any_in_session_)
                emit.push_back(' ');
            emit.append(words[i]);
            emitted_any_in_session_ = true;
        }
        committed_words_ = safe_count;
    }

    if (flush_final && trailing_space && emitted_any_in_session_) {
        // Optional trailing space only when caller explicitly requests final stop pad.
        emit.push_back(' ');
        emitted_any_in_session_ = false;
    }
    return emit;
}

// ---------------------------------------------------------------------------
// Dynamic C API Function Table (dlopen'd from libsherpa-onnx-c-api.so)
// ---------------------------------------------------------------------------

struct VoiceDictator::SherpaApi {
    using CreateRecFn = const SherpaOnnxOnlineRecognizer *(*)(const SherpaOnnxOnlineRecognizerConfig *);
    using DestroyRecFn = void (*)(const SherpaOnnxOnlineRecognizer *);
    using CreateStreamFn = const SherpaOnnxOnlineStream *(*)(const SherpaOnnxOnlineRecognizer *);
    using DestroyStreamFn = void (*)(const SherpaOnnxOnlineStream *);
    using AcceptWaveFn = void (*)(const SherpaOnnxOnlineStream *, int32_t, const float *, int32_t);
    using IsReadyFn = int32_t (*)(const SherpaOnnxOnlineRecognizer *, const SherpaOnnxOnlineStream *);
    using DecodeFn = void (*)(const SherpaOnnxOnlineRecognizer *, const SherpaOnnxOnlineStream *);
    using GetResultFn = const SherpaOnnxOnlineRecognizerResult *(*)(const SherpaOnnxOnlineRecognizer *,
                                                                    const SherpaOnnxOnlineStream *);
    using DestroyResultFn = void (*)(const SherpaOnnxOnlineRecognizerResult *);
    using IsEndpointFn = int32_t (*)(const SherpaOnnxOnlineRecognizer *, const SherpaOnnxOnlineStream *);
    using ResetStreamFn = void (*)(const SherpaOnnxOnlineRecognizer *, const SherpaOnnxOnlineStream *);
    using InputFinishedFn = void (*)(const SherpaOnnxOnlineStream *);

    CreateRecFn create_recognizer = nullptr;
    DestroyRecFn destroy_recognizer = nullptr;
    CreateStreamFn create_stream = nullptr;
    DestroyStreamFn destroy_stream = nullptr;
    AcceptWaveFn accept_waveform = nullptr;
    IsReadyFn is_ready = nullptr;
    DecodeFn decode = nullptr;
    GetResultFn get_result = nullptr;
    DestroyResultFn destroy_result = nullptr;
    IsEndpointFn is_endpoint = nullptr;
    ResetStreamFn reset_stream = nullptr;
    InputFinishedFn input_finished = nullptr;

    bool load(void *handle) {
        auto sym = [handle](const char *name) { return ::dlsym(handle, name); };
        create_recognizer = reinterpret_cast<CreateRecFn>(sym("SherpaOnnxCreateOnlineRecognizer"));
        destroy_recognizer = reinterpret_cast<DestroyRecFn>(sym("SherpaOnnxDestroyOnlineRecognizer"));
        create_stream = reinterpret_cast<CreateStreamFn>(sym("SherpaOnnxCreateOnlineStream"));
        destroy_stream = reinterpret_cast<DestroyStreamFn>(sym("SherpaOnnxDestroyOnlineStream"));
        accept_waveform = reinterpret_cast<AcceptWaveFn>(sym("SherpaOnnxOnlineStreamAcceptWaveform"));
        is_ready = reinterpret_cast<IsReadyFn>(sym("SherpaOnnxIsOnlineStreamReady"));
        decode = reinterpret_cast<DecodeFn>(sym("SherpaOnnxDecodeOnlineStream"));
        get_result = reinterpret_cast<GetResultFn>(sym("SherpaOnnxGetOnlineStreamResult"));
        destroy_result = reinterpret_cast<DestroyResultFn>(sym("SherpaOnnxDestroyOnlineRecognizerResult"));
        is_endpoint = reinterpret_cast<IsEndpointFn>(sym("SherpaOnnxOnlineStreamIsEndpoint"));
        reset_stream = reinterpret_cast<ResetStreamFn>(sym("SherpaOnnxOnlineStreamReset"));
        input_finished = reinterpret_cast<InputFinishedFn>(sym("SherpaOnnxOnlineStreamInputFinished"));
        return create_recognizer && destroy_recognizer && create_stream && destroy_stream &&
               accept_waveform && is_ready && decode && get_result && destroy_result &&
               is_endpoint && reset_stream && input_finished;
    }
};

// ---------------------------------------------------------------------------
// VoiceDictator
// ---------------------------------------------------------------------------

VoiceDictator::VoiceDictator() {
    event_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

VoiceDictator::~VoiceDictator() {
    cancel(0);
    if (prewarm_thread_.joinable())
        prewarm_thread_.join();
    unloadRecognizer();
    if (event_fd_ >= 0) {
        ::close(event_fd_);
        event_fd_ = -1;
    }
}

VoiceConfig VoiceDictator::config() const {
    std::lock_guard<std::mutex> lk(cfg_mu_);
    return cfg_;
}

void VoiceDictator::setConfig(const VoiceConfig &cfg) {
    VoiceConfig next = cfg;
    next.threads = std::clamp(next.threads, 1, 4);
    next.endpoint_silence_sec = std::clamp(next.endpoint_silence_sec, 0.4f, 3.0f);

    bool model_changed = false;
    bool prewarm_enabled_now = false;
    bool prewarm_disabled_now = false;
    {
        std::lock_guard<std::mutex> lk(cfg_mu_);
        model_changed = (next.model_dir_override != cfg_.model_dir_override ||
                         next.threads != cfg_.threads ||
                         next.lib_path_override != cfg_.lib_path_override);
        prewarm_enabled_now = next.prewarm_on_start && !cfg_.prewarm_on_start;
        prewarm_disabled_now = !next.prewarm_on_start && cfg_.prewarm_on_start;
        cfg_ = next;
    }

    if (state_.load() != VoiceState::Idle)
        return;

    if (prewarm_disabled_now) {
        std::unique_lock<std::mutex> rl(rec_mu_, std::try_to_lock);
        if (rl.owns_lock())
            releaseRecognizerLocked();
    } else if (next.prewarm_on_start && (prewarm_enabled_now || (model_changed && model_loaded_.load()))) {
        prewarmAsync();
    }
}

void VoiceDictator::setRecorderOverride(const std::string &program,
                                        const std::vector<std::string> &args) {
    recorder_prog_override_ = program;
    recorder_args_override_ = args;
}

float VoiceDictator::computeRmsLevel(const uint8_t *pcm, size_t len) {
    const size_t sample_count = len / 2;
    if (sample_count == 0 || !pcm)
        return 0.0f;

    double sum = 0.0;
    for (size_t i = 0; i < sample_count; ++i) {
        const uint16_t u = static_cast<uint16_t>(pcm[i * 2]) |
                           (static_cast<uint16_t>(pcm[i * 2 + 1]) << 8);
        sum += static_cast<double>(static_cast<int16_t>(u)) / 32768.0;
    }
    const double mean = sum / static_cast<double>(sample_count);

    double sum_sq = 0.0;
    for (size_t i = 0; i < sample_count; ++i) {
        const uint16_t u = static_cast<uint16_t>(pcm[i * 2]) |
                           (static_cast<uint16_t>(pcm[i * 2 + 1]) << 8);
        const double ac = (static_cast<double>(static_cast<int16_t>(u)) / 32768.0) - mean;
        sum_sq += ac * ac;
    }
    const double rms = std::sqrt(sum_sq / static_cast<double>(sample_count));
    if (rms <= 1e-6)
        return 0.0f;
    const double dbfs = 20.0 * std::log10(rms);
    const double scaled = (dbfs - (-52.0)) / (-12.0 - (-52.0));
    return static_cast<float>(std::clamp(scaled, 0.0, 1.0));
}

std::string VoiceDictator::findSherpaLibrary() {
    const char *home_env = std::getenv("HOME");
    const std::string home = (home_env && *home_env) ? std::string(home_env) : "/home/duo";
    const std::vector<std::string> candidates = {
        "/usr/local/lib/sherpa-onnx/libsherpa-onnx-c-api.so",
        "/usr/local/lib/libsherpa-onnx-c-api.so",
        "/usr/lib/aarch64-linux-gnu/libsherpa-onnx-c-api.so",
        home + "/.local/lib/sherpa-onnx/libsherpa-onnx-c-api.so",
        home + "/.local/lib/libsherpa-onnx-c-api.so",
    };
    for (const auto &p : candidates) {
        if (isReadableFile(p))
            return p;
    }
    return {};
}

SherpaModelFiles VoiceDictator::findStreamingModel(const std::string &override_dir) {
    if (!override_dir.empty()) {
        SherpaModelFiles m = inspectModelDir(override_dir);
        if (m.valid())
            return m;
    }
    const char *home_env = std::getenv("HOME");
    const std::string home = (home_env && *home_env) ? std::string(home_env) : "/home/duo";
    const std::vector<std::string> dirs = {
        home + "/.local/share/duo-kbd/models/streaming-zipformer-en",
        "/home/duo/.local/share/duo-kbd/models/streaming-zipformer-en",
        "/usr/local/share/duo-kbd/models/streaming-zipformer-en",
        "/usr/share/duo-kbd/models/streaming-zipformer-en",
    };
    for (const auto &d : dirs) {
        SherpaModelFiles m = inspectModelDir(d);
        if (m.valid())
            return m;
    }

    // Fallback: scan any installed model subdirectory under models/
    const std::vector<std::string> roots = {
        home + "/.local/share/duo-kbd/models",
        "/home/duo/.local/share/duo-kbd/models",
        "/usr/local/share/duo-kbd/models",
        "/usr/share/duo-kbd/models",
    };
    for (const auto &root : roots) {
        DIR *dp = ::opendir(root.c_str());
        if (!dp)
            continue;
        std::vector<std::string> subdirs;
        while (struct dirent *ent = ::readdir(dp)) {
            const std::string name = ent->d_name;
            if (name.empty() || name[0] == '.')
                continue;
            subdirs.push_back(root + "/" + name);
        }
        ::closedir(dp);
        std::sort(subdirs.begin(), subdirs.end());
        for (const auto &sd : subdirs) {
            SherpaModelFiles m = inspectModelDir(sd);
            if (m.valid())
                return m;
        }
    }
    return {};
}

std::string VoiceDictator::findRecorderBinary() {
    std::string pw = findInPath("pw-record");
    if (!pw.empty())
        return pw;
    return findInPath("arecord");
}

bool VoiceDictator::isReady() const {
    const VoiceConfig cfg = config();
    const std::string lib = cfg.lib_path_override.empty() ? findSherpaLibrary() : cfg.lib_path_override;
    const SherpaModelFiles mod = findStreamingModel(cfg.model_dir_override);
    const std::string rec = recorder_prog_override_.empty() ? findRecorderBinary() : recorder_prog_override_;
    return isReadableFile(lib) && mod.valid() && isExecutableFile(rec);
}

VoiceUiSnapshot VoiceDictator::snapshot(uint64_t now_ms) const {
    VoiceUiSnapshot s;
    s.state = state_.load();
    s.vu_level = (s.state == VoiceState::Recording) ? vu_level_.load() : 0.0f;
    s.ready = isReady();
    s.loaded = model_loaded_.load();
    s.warming = warming_.load();
    const uint64_t err_until = error_until_ms_.load();
    s.error_flash = (err_until > 0 && now_ms < err_until);
    if (s.error_flash) {
        std::lock_guard<std::mutex> lk(queue_mu_);
        s.error_text = last_error_;
    }
    return s;
}

bool VoiceDictator::ensureRecognizerLoadedLocked(const VoiceConfig &cfg, std::string *err_out) {
    const SherpaModelFiles mod = findStreamingModel(cfg.model_dir_override);
    if (!mod.valid()) {
        if (err_out) *err_out = "Missing streaming Zipformer model";
        return false;
    }
    if (recognizer_ && loaded_model_dir_ == mod.dir && loaded_threads_ == cfg.threads) {
        model_loaded_.store(true);
        return true;
    }

    if (recognizer_ && api_) {
        api_->destroy_recognizer(recognizer_);
        recognizer_ = nullptr;
        model_loaded_.store(false);
    }

    if (!dl_handle_) {
        const std::string lib_path = cfg.lib_path_override.empty()
                                         ? findSherpaLibrary()
                                         : cfg.lib_path_override;
        if (lib_path.empty()) {
            if (err_out) *err_out = "Missing libsherpa-onnx-c-api.so";
            return false;
        }
        dl_handle_ = ::dlopen(lib_path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!dl_handle_) {
            const char *dlerr = ::dlerror();
            if (err_out) *err_out = dlerr ? std::string(dlerr) : "dlopen failed";
            return false;
        }
        api_ = new SherpaApi();
        if (!api_->load(dl_handle_)) {
            delete api_;
            api_ = nullptr;
            ::dlclose(dl_handle_);
            dl_handle_ = nullptr;
            if (err_out) *err_out = "Incompatible sherpa-onnx C API symbols";
            return false;
        }
    }

    SherpaOnnxOnlineRecognizerConfig rcfg{};
    std::memset(&rcfg, 0, sizeof(rcfg));
    rcfg.feat_config.sample_rate = static_cast<int32_t>(kSampleRate);
    rcfg.feat_config.feature_dim = 80;
    rcfg.model_config.transducer.encoder = mod.encoder.c_str();
    rcfg.model_config.transducer.decoder = mod.decoder.c_str();
    rcfg.model_config.transducer.joiner = mod.joiner.c_str();
    rcfg.model_config.tokens = mod.tokens.c_str();
    rcfg.model_config.num_threads = std::clamp(cfg.threads, 1, 4);
    rcfg.model_config.provider = "cpu";
    rcfg.model_config.debug = 0;
    rcfg.decoding_method = "greedy_search";
    rcfg.enable_endpoint = 1;
    rcfg.rule1_min_trailing_silence = 2.4f;
    rcfg.rule2_min_trailing_silence = cfg.endpoint_silence_sec;
    rcfg.rule3_min_utterance_length = 20.0f;

    recognizer_ = api_->create_recognizer(&rcfg);
    if (!recognizer_) {
        if (err_out) *err_out = "SherpaOnnxCreateOnlineRecognizer failed";
        model_loaded_.store(false);
        return false;
    }
    loaded_model_dir_ = mod.dir;
    loaded_threads_ = cfg.threads;
    model_loaded_.store(true);
    return true;
}

void VoiceDictator::releaseRecognizerLocked() {
    if (recognizer_ && api_) {
        api_->destroy_recognizer(recognizer_);
        recognizer_ = nullptr;
    }
    loaded_model_dir_.clear();
    loaded_threads_ = 0;
    model_loaded_.store(false);
    ::malloc_trim(0);
}

void VoiceDictator::unloadRecognizer() {
    std::lock_guard<std::mutex> lk(rec_mu_);
    releaseRecognizerLocked();
    delete api_;
    api_ = nullptr;
    if (dl_handle_) {
        ::dlclose(dl_handle_);
        dl_handle_ = nullptr;
    }
}

void VoiceDictator::prewarmAsync() {
    if (!config().prewarm_on_start || !isReady())
        return;
    if (warming_.exchange(true))
        return;
    if (prewarm_thread_.joinable())
        prewarm_thread_.join();
    prewarm_thread_ = std::thread([this]() {
        (void)::setpriority(PRIO_PROCESS, 0, 12);
        {
            std::lock_guard<std::mutex> lk(rec_mu_);
            const VoiceConfig cfg = config();
            if (cfg.prewarm_on_start) {
                std::string err;
                (void)ensureRecognizerLoadedLocked(cfg, &err);
                // Re-check in case user disabled prewarm while model was loading.
                if (!config().prewarm_on_start && state_.load() == VoiceState::Idle)
                    releaseRecognizerLocked();
            } else if (state_.load() == VoiceState::Idle) {
                releaseRecognizerLocked();
            }
        }
        warming_.store(false);
        {
            std::lock_guard<std::mutex> lk(queue_mu_);
            ui_dirty_from_worker_ = true;
        }
        signalEventFd();
    });
}

void VoiceDictator::signalEventFd() {
    if (event_fd_ < 0)
        return;
    const uint64_t one = 1;
    ssize_t ignored = ::write(event_fd_, &one, sizeof(one));
    (void)ignored;
}

void VoiceDictator::enqueueText(const std::string &text) {
    if (text.empty())
        return;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        pending_chunks_.push_back(text);
    }
    signalEventFd();
}

void VoiceDictator::setError(const std::string &msg, uint64_t now_ms) {
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        last_error_ = msg;
        ui_dirty_from_worker_ = true;
    }
    error_until_ms_.store(now_ms + kErrorFlashMs);
    vu_level_.store(0.0f);
    state_.store(VoiceState::Idle);
    signalEventFd();
}

void VoiceDictator::toggleRecording(uint64_t now_ms) {
    const VoiceState cur = state_.load();
    if (cur == VoiceState::Idle)
        startRecording(now_ms);
    else
        stopRecording(now_ms);
}

void VoiceDictator::startRecording(uint64_t now_ms) {
    if (state_.load() != VoiceState::Idle)
        return;

    if (!isReady()) {
        setError("Voice model or recorder unavailable", now_ms);
        return;
    }

    if (worker_thread_.joinable())
        worker_thread_.join();

    stop_requested_.store(false);
    error_until_ms_.store(0);
    vu_level_.store(0.0f);

    // Show amber Loading only if the model is not yet loaded in RAM
    // (either prewarm still running or prewarm disabled); otherwise 0 ms Recording!
    state_.store(!model_loaded_.load() ? VoiceState::Loading : VoiceState::Recording);
    if (on_ui_changed_)
        on_ui_changed_();

    worker_thread_ = std::thread([this]() { workerLoop(); });
}

void VoiceDictator::stopRecording(uint64_t now_ms) {
    (void)now_ms;
    if (state_.load() == VoiceState::Idle)
        return;
    stop_requested_.store(true);
    // Wake pw-record promptly so tail samples flush and stream closes in <60ms.
    const int pid = active_rec_pid_.load();
    if (pid > 0)
        ::kill(pid, SIGTERM);
}

void VoiceDictator::cancel(uint64_t now_ms) {
    (void)now_ms;
    stop_requested_.store(true);
    const int pid = active_rec_pid_.load();
    if (pid > 0)
        ::kill(pid, SIGTERM);
    if (worker_thread_.joinable())
        worker_thread_.join();
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        pending_chunks_.clear();
    }
    vu_level_.store(0.0f);
    state_.store(VoiceState::Idle);
}

void VoiceDictator::workerLoop() {
    const std::string rec_bin = recorder_prog_override_.empty()
                                    ? findRecorderBinary()
                                    : recorder_prog_override_;
    if (rec_bin.empty()) {
        setError("No mic recorder (pw-record/arecord)", nowMonotonicMs());
        return;
    }

    std::vector<std::string> args;
    if (!recorder_prog_override_.empty()) {
        args = recorder_args_override_;
    } else if (baseName(rec_bin).find("pw-record") != std::string::npos) {
        args = {"--raw", "--rate=16000", "--channels=1", "--format=s16", "-"};
    } else {
        args = {"-q", "-f", "S16_LE", "-r", "16000", "-c", "1", "-t", "raw"};
    }

    int rec_fd = -1;
    int rec_pid = spawnRecorderPipe(rec_bin, args, &rec_fd);
    if (rec_pid <= 0 || rec_fd < 0) {
        setError("Failed starting mic capture", nowMonotonicMs());
        return;
    }
    active_rec_pid_.store(rec_pid);

    // Hold rec_mu_ to ensure recognizer is loaded (instant 0ms if prewarmed!).
    // If prewarm is still finishing right after boot, capture early audio samples
    // non-blockingly so zero words are ever dropped.
    std::vector<uint8_t> early_pcm;
    std::unique_lock<std::mutex> rec_lock(rec_mu_, std::defer_lock);
    while (!rec_lock.try_lock()) {
        if (stop_requested_.load()) {
            ::close(rec_fd);
            active_rec_pid_.store(-1);
            stopChildProcess(rec_pid);
            state_.store(VoiceState::Idle);
            {
                std::lock_guard<std::mutex> lk(queue_mu_);
                ui_dirty_from_worker_ = true;
            }
            signalEventFd();
            return;
        }
        struct pollfd pfd{rec_fd, POLLIN, 0};
        if (::poll(&pfd, 1, 40) > 0 && (pfd.revents & POLLIN)) {
            uint8_t tmp[4096];
            const ssize_t n = ::read(rec_fd, tmp, sizeof(tmp));
            if (n > 0 && early_pcm.size() < kBytesPerSecond * 15)
                early_pcm.insert(early_pcm.end(), tmp, tmp + n);
        }
    }

    const VoiceConfig active_cfg = config();
    std::string load_err;
    if (!ensureRecognizerLoadedLocked(active_cfg, &load_err)) {
        rec_lock.unlock();
        ::close(rec_fd);
        active_rec_pid_.store(-1);
        stopChildProcess(rec_pid);
        setError(load_err.empty() ? "Recognizer load failed" : load_err, nowMonotonicMs());
        return;
    }

    if (state_.load() != VoiceState::Recording) {
        state_.store(VoiceState::Recording);
        {
            std::lock_guard<std::mutex> lk(queue_mu_);
            ui_dirty_from_worker_ = true;
        }
        signalEventFd();
    }

    const SherpaOnnxOnlineStream *stream = api_->create_stream(recognizer_);
    if (!stream) {
        rec_lock.unlock();
        ::close(rec_fd);
        active_rec_pid_.store(-1);
        stopChildProcess(rec_pid);
        setError("Failed creating ASR stream", nowMonotonicMs());
        return;
    }

    StreamingWordCommitter committer;
    std::vector<float> fbuf;
    fbuf.reserve(4096);

    auto feedPcmBytes = [&](const uint8_t *data, size_t len) {
        const size_t n_samples = len / 2;
        if (n_samples == 0)
            return;
        fbuf.resize(n_samples);
        for (size_t i = 0; i < n_samples; ++i) {
            const uint16_t u = static_cast<uint16_t>(data[i * 2]) |
                               (static_cast<uint16_t>(data[i * 2 + 1]) << 8);
            fbuf[i] = static_cast<float>(static_cast<int16_t>(u)) / 32768.0f;
        }
        api_->accept_waveform(stream, static_cast<int32_t>(kSampleRate),
                              fbuf.data(), static_cast<int32_t>(n_samples));
        while (api_->is_ready(recognizer_, stream))
            api_->decode(recognizer_, stream);

        const SherpaOnnxOnlineRecognizerResult *res = api_->get_result(recognizer_, stream);
        const std::string hyp = (res && res->text) ? std::string(res->text) : std::string{};
        if (res)
            api_->destroy_result(res);

        const bool endpoint = (api_->is_endpoint(recognizer_, stream) != 0);
        const std::string chunk = committer.update(hyp, endpoint, false);
        if (!chunk.empty())
            enqueueText(chunk);

        if (endpoint) {
            api_->reset_stream(recognizer_, stream);
            committer.reset();
        }
    };

    if (!early_pcm.empty()) {
        feedPcmBytes(early_pcm.data(), early_pcm.size());
        early_pcm.clear();
    }

    uint8_t raw_chunk[4096];
    uint8_t odd_byte = 0;
    bool has_odd = false;
    float smooth_vu = 0.0f;
    float last_sent_vu = -1.0f;
    uint64_t next_vu_emit_ms = nowMonotonicMs();

    while (!stop_requested_.load()) {
        struct pollfd pfd{rec_fd, POLLIN, 0};
        const int prc = ::poll(&pfd, 1, 60);
        if (prc < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        if (prc == 0)
            continue;

        bool eof = false;
        std::vector<uint8_t> batch;
        batch.reserve(4096);
        if (has_odd) {
            batch.push_back(odd_byte);
            has_odd = false;
        }
        while (true) {
            const ssize_t n = ::read(rec_fd, raw_chunk, sizeof(raw_chunk));
            if (n > 0) {
                batch.insert(batch.end(), raw_chunk, raw_chunk + n);
                if (batch.size() >= 6400) // ~200ms max per decode slice for low latency
                    break;
            } else if (n == 0) {
                eof = true;
                break;
            } else {
                if (errno == EINTR)
                    continue;
                if (errno != EAGAIN && errno != EWOULDBLOCK)
                    eof = true;
                break;
            }
        }
        if (batch.size() & 1u) {
            odd_byte = batch.back();
            has_odd = true;
            batch.pop_back();
        }

        if (!batch.empty()) {
            const float fresh_vu = computeRmsLevel(batch.data(), batch.size());
            smooth_vu = 0.45f * fresh_vu + 0.55f * smooth_vu;
            vu_level_.store(smooth_vu);

            // Throttle Mic keycap VU meter redraws to <= 10 Hz -> 0% Wayland flicker!
            const uint64_t now = nowMonotonicMs();
            if (now >= next_vu_emit_ms && std::abs(smooth_vu - last_sent_vu) > 0.04f) {
                last_sent_vu = smooth_vu;
                next_vu_emit_ms = now + 100ULL;
                {
                    std::lock_guard<std::mutex> lk(queue_mu_);
                    ui_dirty_from_worker_ = true;
                }
                signalEventFd();
            }

            feedPcmBytes(batch.data(), batch.size());
        }

        if (eof || (pfd.revents & (POLLERR | POLLHUP)))
            break;
    }

    // Drain any final tail PCM + append 0.35s silence padding so the final spoken word is never clipped.
    ::close(rec_fd);
    active_rec_pid_.store(-1);
    stopChildProcess(rec_pid);

    std::vector<float> tail_zeros(5600, 0.0f); // 0.35s @ 16kHz
    api_->accept_waveform(stream, static_cast<int32_t>(kSampleRate),
                          tail_zeros.data(), static_cast<int32_t>(tail_zeros.size()));
    api_->input_finished(stream);
    while (api_->is_ready(recognizer_, stream))
        api_->decode(recognizer_, stream);

    const SherpaOnnxOnlineRecognizerResult *final_res = api_->get_result(recognizer_, stream);
    const std::string final_hyp = (final_res && final_res->text) ? std::string(final_res->text) : std::string{};
    if (final_res)
        api_->destroy_result(final_res);

    const VoiceConfig end_cfg = config();
    const std::string tail_chunk = committer.update(final_hyp, true, end_cfg.trailing_space);
    if (!tail_chunk.empty())
        enqueueText(tail_chunk);

    api_->destroy_stream(stream);
    if (!end_cfg.prewarm_on_start)
        releaseRecognizerLocked();
    rec_lock.unlock();

    vu_level_.store(0.0f);
    state_.store(VoiceState::Idle);
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        ui_dirty_from_worker_ = true;
    }
    signalEventFd();
}

void VoiceDictator::collectPollFds(std::vector<struct pollfd> &out_pfds) const {
    if (event_fd_ >= 0)
        out_pfds.push_back(pollfd{event_fd_, POLLIN, 0});
}

void VoiceDictator::handlePollEvents(const struct pollfd *pfds, size_t count, uint64_t now_ms) {
    (void)now_ms;
    if (event_fd_ < 0)
        return;

    bool triggered = false;
    for (size_t i = 0; i < count; ++i) {
        if (pfds[i].fd == event_fd_ && (pfds[i].revents & POLLIN)) {
            uint64_t val = 0;
            while (::read(event_fd_, &val, sizeof(val)) == sizeof(val)) {}
            triggered = true;
        }
    }
    if (!triggered)
        return;

    std::deque<std::string> chunks;
    bool ui_dirty = false;
    {
        std::lock_guard<std::mutex> lk(queue_mu_);
        chunks.swap(pending_chunks_);
        ui_dirty = ui_dirty_from_worker_;
        ui_dirty_from_worker_ = false;
    }

    for (const std::string &chunk : chunks) {
        if (on_text_chunk_)
            on_text_chunk_(chunk);
    }
    if (ui_dirty && on_ui_changed_)
        on_ui_changed_();
}

bool VoiceDictator::onTick(uint64_t now_ms) {
    const uint64_t err_until = error_until_ms_.load();
    if (err_until > 0 && now_ms >= err_until) {
        error_until_ms_.store(0);
        return true;
    }
    return false;
}

uint64_t VoiceDictator::nextDeadlineMs() const {
    return error_until_ms_.load();
}

} // namespace duokbd
