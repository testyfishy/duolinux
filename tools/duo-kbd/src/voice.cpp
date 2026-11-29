#include "voice.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace duokbd {

namespace {

constexpr int kMinSafeAudioCtx = 384;
constexpr int kMaxAudioCtx = 1500;
constexpr int kDraftChildNice = 12;
constexpr int kFinalChildNice = 10;

void writeLe16(std::vector<uint8_t> &out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void writeLe32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

std::string toLowerStr(std::string s) {
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string baseName(const std::string &path) {
    const size_t pos = path.find_last_of('/');
    return (pos == std::string::npos) ? path : path.substr(pos + 1);
}

int fastModelRank(const std::string &filename) {
    const std::string lower = toLowerStr(filename);
    if (lower.find("tiny.en-q8") != std::string::npos) return 0;
    if (lower.find("tiny.en-q5") != std::string::npos) return 1;
    if (lower.find("tiny.en") != std::string::npos) return 2;
    if (lower.find("base.en-q8") != std::string::npos) return 3;
    if (lower.find("base.en-q5") != std::string::npos) return 4;
    if (lower.find("base.en") != std::string::npos) return 5;
    if (lower.find("tiny") != std::string::npos) return 6;
    if (lower.find("base") != std::string::npos) return 7;
    return 10;
}

int polishModelRank(const std::string &filename) {
    const std::string lower = toLowerStr(filename);
    if (lower.find("base.en-q8") != std::string::npos) return 0;
    if (lower.find("base.en-q5") != std::string::npos) return 1;
    if (lower.find("base.en") != std::string::npos) return 2;
    if (lower.find("base") != std::string::npos) return 3;
    if (lower.find("tiny.en-q8") != std::string::npos) return 4;
    if (lower.find("tiny.en-q5") != std::string::npos) return 5;
    return 10;
}

std::string pickBestModel(const std::vector<std::string> &models, int (*rank_fn)(const std::string &)) {
    if (models.empty())
        return {};
    std::string best = models.front();
    int best_rank = rank_fn(baseName(best));
    for (size_t i = 1; i < models.size(); ++i) {
        const int r = rank_fn(baseName(models[i]));
        if (r < best_rank) {
            best_rank = r;
            best = models[i];
        }
    }
    return best;
}

bool isExecutableFile(const std::string &path) {
    return !path.empty() && ::access(path.c_str(), X_OK) == 0;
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

bool writeAllFile(const std::string &path, const std::vector<uint8_t> &data) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0)
        return false;
    size_t off = 0;
    while (off < data.size()) {
        const ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            ::close(fd);
            ::unlink(path.c_str());
            return false;
        }
        off += static_cast<size_t>(n);
    }
    ::close(fd);
    return true;
}

int spawnChildStdoutPipe(const std::string &program,
                         const std::vector<std::string> &args,
                         int nice_prio,
                         int *out_fd) {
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
        // Parent blocks signals for signalfd; restore default signals in child before execvp.
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);

        if (nice_prio != 0)
            (void)::setpriority(PRIO_PROCESS, 0, nice_prio);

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

bool startsWith(const std::string &s, size_t pos, const char *lit) {
    const size_t n = std::strlen(lit);
    return pos + n <= s.size() && s.compare(pos, n, lit) == 0;
}

bool isDigit(char c) {
    return c >= '0' && c <= '9';
}

bool matchTimestampBracket(const std::string &s, size_t pos, size_t &end_out) {
    // [HH:MM:SS.mmm --> HH:MM:SS.mmm]
    if (pos + 29 >= s.size() || s[pos] != '[')
        return false;
    const size_t close = s.find(']', pos + 1);
    if (close == std::string::npos || close - pos > 48)
        return false;
    const std::string inner = s.substr(pos + 1, close - pos - 1);
    if (inner.find("-->") != std::string::npos && inner.find(':') != std::string::npos &&
        inner.find('.') != std::string::npos && isDigit(inner[0])) {
        end_out = close + 1;
        return true;
    }
    return false;
}

bool matchNoiseBracket(const std::string &s, size_t pos, size_t &end_out) {
    if (pos >= s.size() || s[pos] != '[')
        return false;
    const size_t close = s.find(']', pos + 1);
    if (close == std::string::npos || close - pos > 64)
        return false;
    const std::string lower = toLowerStr(s.substr(pos + 1, close - pos - 1));
    static const char *kTags[] = {
        "blank_audio", "inaudible", "silence", "noise", "music", "applause", "laughter",
    };
    for (const char *tag : kTags) {
        if (lower == tag) {
            end_out = close + 1;
            return true;
        }
    }
    if (lower.find("silence") != std::string::npos) {
        end_out = close + 1;
        return true;
    }
    return false;
}

bool matchNoiseParen(const std::string &s, size_t pos, size_t &end_out) {
    if (pos >= s.size() || s[pos] != '(')
        return false;
    const size_t close = s.find(')', pos + 1);
    if (close == std::string::npos || close - pos > 64)
        return false;
    const std::string lower = toLowerStr(s.substr(pos + 1, close - pos - 1));
    static const char *kTags[] = {
        "blank audio", "inaudible", "silence", "noise", "music",
        "applause",    "laughter",  "sighs",   "clears throat",
    };
    for (const char *tag : kTags) {
        if (lower == tag) {
            end_out = close + 1;
            return true;
        }
    }
    return false;
}

} // namespace

VoiceDictator::~VoiceDictator() {
    cancel(0);
}

void VoiceDictator::setConfig(const VoiceConfig &cfg) {
    cfg_ = cfg;
    cfg_.max_record_sec = std::clamp(cfg_.max_record_sec, kMinMaxRecordSec, kMaxMaxRecordSec);
    cfg_.threads = std::clamp(cfg_.threads, 1, 4);
    cfg_.draft_interval_ms = std::clamp(cfg_.draft_interval_ms, 100, 5000);
    if (cfg_.draft_min_audio_bytes < kMinPcmBytes)
        cfg_.draft_min_audio_bytes = kMinPcmBytes;
    if (!cfg_.live_draft_enabled)
        cancelDraft();
}

void VoiceDictator::setRecorderOverride(const std::string &program,
                                        const std::vector<std::string> &args) {
    recorder_prog_override_ = program;
    recorder_args_override_ = args;
}

std::vector<uint8_t> VoiceDictator::buildWavFromPcm16(
    const uint8_t *pcm, size_t len, uint32_t sample_rate, uint16_t channels) {
    const uint16_t bits_per_sample = 16;
    const uint16_t block_align = static_cast<uint16_t>(channels * (bits_per_sample / 8));
    const uint32_t byte_rate = sample_rate * block_align;
    const size_t aligned_len = (block_align > 0) ? (len - (len % block_align)) : 0;
    const uint32_t data_bytes = static_cast<uint32_t>(aligned_len);
    const uint32_t riff_size = 36u + data_bytes;

    std::vector<uint8_t> wav;
    wav.reserve(44 + data_bytes);
    wav.insert(wav.end(), {'R', 'I', 'F', 'F'});
    writeLe32(wav, riff_size);
    wav.insert(wav.end(), {'W', 'A', 'V', 'E'});

    wav.insert(wav.end(), {'f', 'm', 't', ' '});
    writeLe32(wav, 16u);
    writeLe16(wav, 1u); // PCM
    writeLe16(wav, channels);
    writeLe32(wav, sample_rate);
    writeLe32(wav, byte_rate);
    writeLe16(wav, block_align);
    writeLe16(wav, bits_per_sample);

    wav.insert(wav.end(), {'d', 'a', 't', 'a'});
    writeLe32(wav, data_bytes);
    if (data_bytes > 0 && pcm)
        wav.insert(wav.end(), pcm, pcm + data_bytes);
    return wav;
}

float VoiceDictator::computeRmsLevel(const uint8_t *pcm, size_t len) {
    const size_t sample_count = len / 2;
    if (sample_count == 0 || !pcm)
        return 0.0f;

    double sum = 0.0;
    for (size_t i = 0; i < sample_count; ++i) {
        const uint16_t u = static_cast<uint16_t>(pcm[i * 2]) |
                           (static_cast<uint16_t>(pcm[i * 2 + 1]) << 8);
        const int16_t s = static_cast<int16_t>(u);
        sum += static_cast<double>(s) / 32768.0;
    }
    const double mean = sum / static_cast<double>(sample_count);

    double sum_sq = 0.0;
    for (size_t i = 0; i < sample_count; ++i) {
        const uint16_t u = static_cast<uint16_t>(pcm[i * 2]) |
                           (static_cast<uint16_t>(pcm[i * 2 + 1]) << 8);
        const int16_t s = static_cast<int16_t>(u);
        const double ac = (static_cast<double>(s) / 32768.0) - mean;
        sum_sq += ac * ac;
    }
    const double rms = std::sqrt(sum_sq / static_cast<double>(sample_count));
    if (rms <= 1e-6)
        return 0.0f;
    // Map AC-coupled Duo MEMS speech levels (-52 to -12 dBFS) cleanly across 0..100%.
    const double dbfs = 20.0 * std::log10(rms);
    const double scaled = (dbfs - (-52.0)) / (-12.0 - (-52.0));
    return static_cast<float>(std::clamp(scaled, 0.0, 1.0));
}

int VoiceDictator::computeAudioContext(double duration_sec) noexcept {
    if (!std::isfinite(duration_sec) || duration_sec <= 0.0)
        return kMinSafeAudioCtx;
    const int needed = static_cast<int>(std::ceil(duration_sec * 50.0)) + 64;
    const int aligned = ((needed + 63) / 64) * 64;
    return std::clamp(aligned, kMinSafeAudioCtx, kMaxAudioCtx);
}

std::string VoiceDictator::sanitizeTranscript(const std::string &raw) {
    std::string stripped;
    stripped.reserve(raw.size());

    size_t i = 0;
    while (i < raw.size()) {
        size_t next = i;
        if (raw[i] == '[' &&
            (matchTimestampBracket(raw, i, next) || matchNoiseBracket(raw, i, next))) {
            stripped.push_back(' ');
            i = next;
            continue;
        }
        if (raw[i] == '(' && matchNoiseParen(raw, i, next)) {
            stripped.push_back(' ');
            i = next;
            continue;
        }
        stripped.push_back(raw[i]);
        ++i;
    }

    std::string collapsed;
    collapsed.reserve(stripped.size());
    bool in_ws = true;
    for (char c : stripped) {
        const bool is_ws = (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v');
        if (is_ws) {
            if (!in_ws) {
                collapsed.push_back(' ');
                in_ws = true;
            }
        } else {
            collapsed.push_back(c);
            in_ws = false;
        }
    }
    while (!collapsed.empty() && collapsed.back() == ' ')
        collapsed.pop_back();
    return collapsed;
}

std::string VoiceDictator::findWhisperBinary() {
    const char *home_env = std::getenv("HOME");
    const std::string home = (home_env && *home_env) ? std::string(home_env) : "/home/duo";
    const std::vector<std::string> candidates = {
        home + "/.local/bin/whisper-cli",
        "/home/duo/.local/bin/whisper-cli",
        "/usr/local/bin/whisper-cli",
        "/usr/bin/whisper-cli",
        home + "/.local/bin/whisper-cpp",
        "/usr/local/bin/whisper-cpp",
    };
    for (const auto &p : candidates) {
        if (isExecutableFile(p))
            return p;
    }
    std::string found = findInPath("whisper-cli");
    if (!found.empty())
        return found;
    return findInPath("whisper-cpp");
}

std::vector<std::string> VoiceDictator::findAvailableModels() {
    const char *home_env = std::getenv("HOME");
    const std::string home = (home_env && *home_env) ? std::string(home_env) : "/home/duo";
    const std::vector<std::string> dirs = {
        home + "/.local/share/DuoGuac/models",
        "/home/duo/.local/share/DuoGuac/models",
        "/usr/local/share/DuoGuac/models",
        "/usr/share/whisper.cpp",
        home + "/.cache/whisper",
    };

    std::vector<std::string> models;
    auto alreadyHave = [&](const std::string &fp) {
        return std::find(models.begin(), models.end(), fp) != models.end();
    };

    for (const auto &d : dirs) {
        DIR *dir = ::opendir(d.c_str());
        if (!dir)
            continue;
        while (struct dirent *ent = ::readdir(dir)) {
            const std::string name = ent->d_name;
            if (!startsWith(name, 0, "ggml-"))
                continue;
            if (name.size() < 9 || name.compare(name.size() - 4, 4, ".bin") != 0)
                continue;
            const std::string fp = d + "/" + name;
            if (::access(fp.c_str(), R_OK) == 0 && !alreadyHave(fp))
                models.push_back(fp);
        }
        ::closedir(dir);
    }

    std::sort(models.begin(), models.end(), [](const std::string &a, const std::string &b) {
        const std::string fa = baseName(a);
        const std::string fb = baseName(b);
        const int ra = fastModelRank(fa);
        const int rb = fastModelRank(fb);
        if (ra != rb)
            return ra < rb;
        return fa < fb;
    });
    return models;
}

std::string VoiceDictator::findRecorderBinary() {
    std::string pw = findInPath("pw-record");
    if (!pw.empty())
        return pw;
    return findInPath("arecord");
}

std::string VoiceDictator::resolvedWhisperBinary() const {
    if (!whisper_bin_override_.empty())
        return whisper_bin_override_;
    return findWhisperBinary();
}

std::string VoiceDictator::resolvedDraftModelPath() const {
    if (!model_override_test_.empty())
        return model_override_test_;
    if (!cfg_.model_override.empty() && cfg_.model_override != "auto") {
        if (::access(cfg_.model_override.c_str(), R_OK) == 0)
            return cfg_.model_override;
    }
    return pickBestModel(findAvailableModels(), &fastModelRank);
}

std::string VoiceDictator::resolvedFinalModelPath() const {
    if (!model_override_test_.empty())
        return model_override_test_;
    const auto models = findAvailableModels();
    if (cfg_.base_polish_enabled)
        return pickBestModel(models, &polishModelRank);
    if (!cfg_.model_override.empty() && cfg_.model_override != "auto") {
        if (::access(cfg_.model_override.c_str(), R_OK) == 0)
            return cfg_.model_override;
    }
    return pickBestModel(models, &fastModelRank);
}

std::string VoiceDictator::resolvedRecorderBinary() const {
    if (!recorder_prog_override_.empty())
        return recorder_prog_override_;
    return findRecorderBinary();
}

bool VoiceDictator::isReady() const {
    return !resolvedWhisperBinary().empty() &&
           !resolvedFinalModelPath().empty() &&
           !resolvedRecorderBinary().empty();
}

bool VoiceDictator::isBannerVisible(uint64_t now_ms) const {
    if (banner_kind_ == VoiceBannerKind::None)
        return false;
    if (banner_kind_ == VoiceBannerKind::Recording ||
        banner_kind_ == VoiceBannerKind::Transcribing) {
        return true;
    }
    return now_ms < banner_expire_ms_;
}

VoiceUiSnapshot VoiceDictator::snapshot(uint64_t now_ms) const {
    VoiceUiSnapshot s;
    s.state = state_;
    s.banner_kind = isBannerVisible(now_ms) ? banner_kind_ : VoiceBannerKind::None;
    s.max_sec = cfg_.max_record_sec;
    if (state_ == VoiceState::Recording && now_ms >= rec_start_ms_) {
        s.elapsed_sec = std::clamp(
            static_cast<int>((now_ms - rec_start_ms_) / 1000ULL),
            0, cfg_.max_record_sec);
    }
    s.vu_level = (state_ == VoiceState::Recording) ? vu_level_ : 0.0f;
    s.draft_text = draft_text_;
    s.final_text = final_text_;
    s.status_text = status_text_;
    s.error_text = error_text_;
    s.last_transcribe_ms = last_transcribe_ms_;
    s.last_rt_factor = last_rt_factor_;
    s.pulse_phase = pulse_phase_;
    s.ready = isReady();
    return s;
}

void VoiceDictator::notifyUi() {
    if (on_ui_changed_)
        on_ui_changed_();
}

void VoiceDictator::setErrorBanner(const std::string &msg, uint64_t now_ms) {
    state_ = VoiceState::Idle;
    banner_kind_ = VoiceBannerKind::Error;
    banner_expire_ms_ = now_ms + kBannerLingerMs;
    error_text_ = msg;
    status_text_ = msg;
    vu_level_ = 0.0f;
    notifyUi();
}

void VoiceDictator::toggleRecording(uint64_t now_ms) {
    switch (state_) {
    case VoiceState::Idle:
        startRecording(now_ms);
        break;
    case VoiceState::Recording:
        stopAndTranscribe(now_ms);
        break;
    case VoiceState::Transcribing:
        cancel(now_ms);
        break;
    }
}

void VoiceDictator::startRecording(uint64_t now_ms) {
    if (state_ != VoiceState::Idle)
        return;

    const std::string rec_bin = resolvedRecorderBinary();
    if (rec_bin.empty()) {
        setErrorBanner("No mic recorder (pw-record/arecord)", now_ms);
        return;
    }
    const std::string whisper_bin = resolvedWhisperBinary();
    if (whisper_bin.empty()) {
        setErrorBanner("Missing ~/.local/bin/whisper-cli", now_ms);
        return;
    }
    if (resolvedFinalModelPath().empty()) {
        setErrorBanner("No model in ~/.local/share/DuoGuac/models/", now_ms);
        return;
    }

    pcm_buf_.clear();
    const size_t max_bytes = static_cast<size_t>(cfg_.max_record_sec) * kBytesPerSecond;
    pcm_buf_.reserve(std::min<size_t>(max_bytes, kBytesPerSecond * 6));
    last_draft_bytes_ = 0;
    draft_text_.clear();
    final_text_.clear();
    error_text_.clear();
    vu_level_ = 0.0f;

    std::vector<std::string> args;
    if (!recorder_prog_override_.empty()) {
        args = recorder_args_override_;
    } else if (baseName(rec_bin).find("pw-record") != std::string::npos) {
        args = {"--raw", "--rate=16000", "--channels=1", "--format=s16", "-"};
    } else {
        args = {"-q", "-f", "S16_LE", "-r", "16000", "-c", "1", "-t", "raw"};
    }

    int fd = -1;
    const int pid = spawnChildStdoutPipe(rec_bin, args, 0, &fd);
    if (pid <= 0 || fd < 0) {
        setErrorBanner("Failed starting mic capture", now_ms);
        return;
    }

    rec_pid_ = pid;
    rec_fd_ = fd;
    rec_start_ms_ = now_ms;
    next_progress_ms_ = now_ms + 250;
    next_draft_ms_ = cfg_.live_draft_enabled ? (now_ms + static_cast<uint64_t>(cfg_.draft_interval_ms)) : 0;
    pulse_phase_ = false;
    state_ = VoiceState::Recording;
    banner_kind_ = VoiceBannerKind::Recording;
    banner_expire_ms_ = 0;
    status_text_ = "Listening 0s / " + std::to_string(cfg_.max_record_sec) + "s";
    notifyUi();
}

void VoiceDictator::cancelDraft() {
    if (draft_pid_ > 0) {
        ::kill(draft_pid_, SIGKILL);
        int st = 0;
        while (::waitpid(draft_pid_, &st, 0) < 0 && errno == EINTR) {}
        draft_pid_ = -1;
    }
    if (draft_fd_ >= 0) {
        ::close(draft_fd_);
        draft_fd_ = -1;
    }
    if (!draft_wav_path_.empty()) {
        ::unlink(draft_wav_path_.c_str());
        draft_wav_path_.clear();
    }
    draft_stdout_.clear();
    draft_deadline_ms_ = 0;
}

void VoiceDictator::stopRecorderProcess() {
    if (rec_pid_ > 0) {
        ::kill(rec_pid_, SIGTERM);
        if (rec_fd_ >= 0) {
            // Brief non-blocking drain for final tail samples buffered in pipe.
            struct pollfd pfd{rec_fd_, POLLIN, 0};
            const size_t max_bytes = static_cast<size_t>(cfg_.max_record_sec) * kBytesPerSecond;
            if (::poll(&pfd, 1, 45) > 0) {
                bool eof = false;
                drainFdNonBlocking(rec_fd_, pcm_buf_, max_bytes, &eof);
            }
            ::close(rec_fd_);
            rec_fd_ = -1;
        }
        int st = 0;
        bool reaped = false;
        for (int i = 0; i < 6; ++i) {
            const pid_t r = ::waitpid(rec_pid_, &st, WNOHANG);
            if (r == rec_pid_ || r < 0) {
                reaped = true;
                break;
            }
            ::usleep(10 * 1000);
        }
        if (!reaped) {
            ::kill(rec_pid_, SIGKILL);
            while (::waitpid(rec_pid_, &st, 0) < 0 && errno == EINTR) {}
        }
        rec_pid_ = -1;
    } else if (rec_fd_ >= 0) {
        ::close(rec_fd_);
        rec_fd_ = -1;
    }
}

void VoiceDictator::stopAndTranscribe(uint64_t now_ms) {
    if (state_ != VoiceState::Recording)
        return;

    cancelDraft();
    stopRecorderProcess();

    if (pcm_buf_.size() < kMinPcmBytes) {
        pcm_buf_.clear();
        setErrorBanner("Recording too short (speak longer)", now_ms);
        return;
    }

    const std::string whisper_bin = resolvedWhisperBinary();
    const std::string model_path = resolvedFinalModelPath();
    if (whisper_bin.empty() || model_path.empty()) {
        pcm_buf_.clear();
        setErrorBanner("whisper-cli or model unavailable", now_ms);
        return;
    }

    const double dur_sec = static_cast<double>(pcm_buf_.size()) / static_cast<double>(kBytesPerSecond);
    const std::vector<uint8_t> wav = buildWavFromPcm16(pcm_buf_.data(), pcm_buf_.size(), kSampleRate, kChannels);
    pcm_buf_.clear();

    ++wav_seq_;
    char tmp_path[128];
    std::snprintf(tmp_path, sizeof(tmp_path), "/tmp/duo_kbd_final_%d_%llu.wav",
                  static_cast<int>(::getpid()), static_cast<unsigned long long>(wav_seq_));
    if (!writeAllFile(tmp_path, wav)) {
        setErrorBanner("Failed writing temp WAV", now_ms);
        return;
    }

    final_wav_path_ = tmp_path;
    final_stdout_.clear();
    pending_audio_dur_sec_ = dur_sec;

    const int audio_ctx = computeAudioContext(dur_sec);
    const std::vector<std::string> args = {
        "-m", model_path,
        "-f", final_wav_path_,
        "-l", "en",
        "-t", std::to_string(std::clamp(cfg_.threads, 1, 4)),
        "-bo", "1",
        "-bs", "1",
        "-nf",
        "-ac", std::to_string(audio_ctx),
        "--no-timestamps",
        "--no-prints",
    };

    int fd = -1;
    const int pid = spawnChildStdoutPipe(whisper_bin, args, kFinalChildNice, &fd);
    if (pid <= 0 || fd < 0) {
        ::unlink(final_wav_path_.c_str());
        final_wav_path_.clear();
        setErrorBanner("Failed starting whisper-cli", now_ms);
        return;
    }

    final_pid_ = pid;
    final_fd_ = fd;
    final_start_ms_ = now_ms;
    const uint64_t timeout_ms = std::max<uint64_t>(20000ULL, static_cast<uint64_t>(dur_sec * 4000.0));
    final_deadline_ms_ = now_ms + timeout_ms;

    char dur_buf[32];
    std::snprintf(dur_buf, sizeof(dur_buf), "%.1fs", dur_sec);
    state_ = VoiceState::Transcribing;
    banner_kind_ = VoiceBannerKind::Transcribing;
    banner_expire_ms_ = 0;
    vu_level_ = 0.0f;
    status_text_ = cfg_.base_polish_enabled
                       ? (std::string("Polishing ") + dur_buf + " (" + baseName(model_path) + ")...")
                       : (std::string("Refining ") + dur_buf + "...");
    notifyUi();
}

void VoiceDictator::cancel(uint64_t now_ms) {
    cancelDraft();
    stopRecorderProcess();

    if (final_pid_ > 0) {
        ::kill(final_pid_, SIGKILL);
        int st = 0;
        while (::waitpid(final_pid_, &st, 0) < 0 && errno == EINTR) {}
        final_pid_ = -1;
    }
    if (final_fd_ >= 0) {
        ::close(final_fd_);
        final_fd_ = -1;
    }
    if (!final_wav_path_.empty()) {
        ::unlink(final_wav_path_.c_str());
        final_wav_path_.clear();
    }
    final_stdout_.clear();
    pcm_buf_.clear();
    last_draft_bytes_ = 0;
    draft_text_.clear();
    vu_level_ = 0.0f;
    final_deadline_ms_ = 0;
    next_progress_ms_ = 0;
    next_draft_ms_ = 0;

    const bool was_active = (state_ != VoiceState::Idle || banner_kind_ != VoiceBannerKind::None);
    state_ = VoiceState::Idle;
    banner_kind_ = VoiceBannerKind::None;
    banner_expire_ms_ = 0;
    (void)now_ms;
    if (was_active)
        notifyUi();
}

void VoiceDictator::drainFdNonBlocking(int fd, std::vector<uint8_t> &buf,
                                       size_t max_bytes, bool *eof_out) {
    if (eof_out)
        *eof_out = false;
    uint8_t chunk[8192];
    std::vector<uint8_t> fresh;
    while (true) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n > 0) {
            const size_t room = (buf.size() < max_bytes) ? (max_bytes - buf.size()) : 0;
            const size_t take = std::min(room, static_cast<size_t>(n));
            if (take > 0)
                buf.insert(buf.end(), chunk, chunk + take);
            fresh.insert(fresh.end(), chunk, chunk + static_cast<size_t>(n));
        } else if (n == 0) {
            if (eof_out)
                *eof_out = true;
            break;
        } else {
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                if (eof_out)
                    *eof_out = true;
            }
            break;
        }
    }
    if (!fresh.empty())
        vu_level_ = computeRmsLevel(fresh.data(), fresh.size());
}

void VoiceDictator::drainStringFdNonBlocking(int fd, std::string &out, bool *eof_out) {
    if (eof_out)
        *eof_out = false;
    char chunk[4096];
    while (true) {
        const ssize_t n = ::read(fd, chunk, sizeof(chunk));
        if (n > 0) {
            out.append(chunk, static_cast<size_t>(n));
        } else if (n == 0) {
            if (eof_out)
                *eof_out = true;
            break;
        } else {
            if (errno == EINTR)
                continue;
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                if (eof_out)
                    *eof_out = true;
            }
            break;
        }
    }
}

void VoiceDictator::maybeLaunchDraftPass(uint64_t now_ms) {
    if (state_ != VoiceState::Recording || !cfg_.live_draft_enabled || draft_pid_ > 0)
        return;

    const size_t cur_bytes = pcm_buf_.size();
    if (cur_bytes < cfg_.draft_min_audio_bytes)
        return;
    if (last_draft_bytes_ > 0 && (cur_bytes - last_draft_bytes_) < kDraftMinNewBytes)
        return;

    const std::string whisper_bin = resolvedWhisperBinary();
    const std::string draft_model = resolvedDraftModelPath();
    if (whisper_bin.empty() || draft_model.empty())
        return;

    last_draft_bytes_ = cur_bytes;
    const size_t window_bytes = std::min(cur_bytes, kDraftMaxWindowBytes);
    const size_t offset = cur_bytes - window_bytes;
    const double slice_dur = static_cast<double>(window_bytes) / static_cast<double>(kBytesPerSecond);
    const std::vector<uint8_t> wav =
        buildWavFromPcm16(pcm_buf_.data() + offset, window_bytes, kSampleRate, kChannels);

    cancelDraft();
    ++wav_seq_;
    char tmp_path[128];
    std::snprintf(tmp_path, sizeof(tmp_path), "/tmp/duo_kbd_draft_%d_%llu.wav",
                  static_cast<int>(::getpid()), static_cast<unsigned long long>(wav_seq_));
    if (!writeAllFile(tmp_path, wav))
        return;

    draft_wav_path_ = tmp_path;
    draft_stdout_.clear();
    const int ctx = computeAudioContext(slice_dur);
    const std::vector<std::string> args = {
        "-m", draft_model,
        "-f", draft_wav_path_,
        "-l", "en",
        "-t", "2",
        "-bo", "1",
        "-bs", "1",
        "-nf",
        "-ac", std::to_string(ctx),
        "--no-timestamps",
        "--no-prints",
    };

    int fd = -1;
    const int pid = spawnChildStdoutPipe(whisper_bin, args, kDraftChildNice, &fd);
    if (pid <= 0 || fd < 0) {
        ::unlink(draft_wav_path_.c_str());
        draft_wav_path_.clear();
        return;
    }

    draft_pid_ = pid;
    draft_fd_ = fd;
    draft_deadline_ms_ = now_ms + 8000ULL;
}

void VoiceDictator::processDraftExit(int st) {
    if (draft_fd_ >= 0) {
        bool eof = false;
        drainStringFdNonBlocking(draft_fd_, draft_stdout_, &eof);
        ::close(draft_fd_);
        draft_fd_ = -1;
    }
    if (!draft_wav_path_.empty()) {
        ::unlink(draft_wav_path_.c_str());
        draft_wav_path_.clear();
    }
    draft_deadline_ms_ = 0;

    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
        const std::string clean = sanitizeTranscript(draft_stdout_);
        if (!clean.empty() && clean != draft_text_) {
            draft_text_ = clean;
            notifyUi();
        }
    }
    draft_stdout_.clear();
}

void VoiceDictator::finishDraftPass() {
    int st = 0;
    if (draft_pid_ > 0) {
        while (::waitpid(draft_pid_, &st, 0) < 0 && errno == EINTR) {}
        draft_pid_ = -1;
    }
    processDraftExit(st);
}

void VoiceDictator::processFinalExit(int st, uint64_t now_ms) {
    if (final_fd_ >= 0) {
        bool eof = false;
        drainStringFdNonBlocking(final_fd_, final_stdout_, &eof);
        ::close(final_fd_);
        final_fd_ = -1;
    }
    if (!final_wav_path_.empty()) {
        ::unlink(final_wav_path_.c_str());
        final_wav_path_.clear();
    }
    final_deadline_ms_ = 0;

    last_transcribe_ms_ = std::max<int64_t>(1, static_cast<int64_t>(now_ms - final_start_ms_));
    last_rt_factor_ = (pending_audio_dur_sec_ > 0.0 && last_transcribe_ms_ > 0)
                          ? (pending_audio_dur_sec_ * 1000.0) / static_cast<double>(last_transcribe_ms_)
                          : 0.0;

    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        final_stdout_.clear();
        setErrorBanner("Local STT failed", now_ms);
        return;
    }

    const std::string cleaned = sanitizeTranscript(final_stdout_);
    final_stdout_.clear();
    if (cleaned.empty()) {
        setErrorBanner("No speech detected", now_ms);
        return;
    }

    final_text_ = cleaned;
    draft_text_ = cleaned;
    const std::string payload = cfg_.trailing_space ? (cleaned + " ") : cleaned;

    char buf[96];
    const double sec = static_cast<double>(last_transcribe_ms_) / 1000.0;
    if (sec > 0.0 && last_rt_factor_ > 0.0)
        std::snprintf(buf, sizeof(buf), "Sent (%.1fs \xE2\x80\xA2 %.1f\xC3\x97 RT)", sec, last_rt_factor_);
    else
        std::snprintf(buf, sizeof(buf), "Sent");

    state_ = VoiceState::Idle;
    banner_kind_ = VoiceBannerKind::Sent;
    banner_expire_ms_ = now_ms + kBannerLingerMs;
    status_text_ = buf;
    error_text_.clear();
    notifyUi();

    if (on_transcript_ready_)
        on_transcript_ready_(cleaned, payload);
}

void VoiceDictator::finishFinalPass(uint64_t now_ms) {
    int st = 0;
    if (final_pid_ > 0) {
        while (::waitpid(final_pid_, &st, 0) < 0 && errno == EINTR) {}
        final_pid_ = -1;
    }
    processFinalExit(st, now_ms);
}

void VoiceDictator::collectPollFds(std::vector<struct pollfd> &out_pfds) const {
    if (rec_fd_ >= 0)
        out_pfds.push_back(pollfd{rec_fd_, POLLIN, 0});
    if (draft_fd_ >= 0)
        out_pfds.push_back(pollfd{draft_fd_, POLLIN, 0});
    if (final_fd_ >= 0)
        out_pfds.push_back(pollfd{final_fd_, POLLIN, 0});
}

void VoiceDictator::handlePollEvents(const struct pollfd *pfds, size_t count, uint64_t now_ms) {
    for (size_t i = 0; i < count; ++i) {
        const struct pollfd &p = pfds[i];
        if (p.revents == 0)
            continue;

        if (rec_fd_ >= 0 && p.fd == rec_fd_) {
            bool eof = false;
            const size_t max_bytes = static_cast<size_t>(cfg_.max_record_sec) * kBytesPerSecond;
            const float prev_vu = vu_level_;
            drainFdNonBlocking(rec_fd_, pcm_buf_, max_bytes, &eof);
            if (pcm_buf_.size() >= max_bytes) {
                stopAndTranscribe(now_ms);
                return;
            }
            if (eof || (p.revents & (POLLERR | POLLHUP))) {
                if (pcm_buf_.size() >= kMinPcmBytes)
                    stopAndTranscribe(now_ms);
                else
                    setErrorBanner("Mic stream ended", now_ms);
                return;
            }
            if (std::abs(vu_level_ - prev_vu) > 0.03f)
                notifyUi();
        } else if (draft_fd_ >= 0 && p.fd == draft_fd_) {
            bool eof = false;
            drainStringFdNonBlocking(draft_fd_, draft_stdout_, &eof);
            if (eof || (p.revents & (POLLERR | POLLHUP)))
                finishDraftPass();
        } else if (final_fd_ >= 0 && p.fd == final_fd_) {
            bool eof = false;
            drainStringFdNonBlocking(final_fd_, final_stdout_, &eof);
            if (eof || (p.revents & (POLLERR | POLLHUP)))
                finishFinalPass(now_ms);
        }
    }
}

void VoiceDictator::onSigChild(uint64_t now_ms) {
    int st = 0;
    if (draft_pid_ > 0 && ::waitpid(draft_pid_, &st, WNOHANG) == draft_pid_) {
        draft_pid_ = -1;
        processDraftExit(st);
    }

    if (final_pid_ > 0 && ::waitpid(final_pid_, &st, WNOHANG) == final_pid_) {
        final_pid_ = -1;
        processFinalExit(st, now_ms);
    }

    if (rec_pid_ > 0 && ::waitpid(rec_pid_, &st, WNOHANG) == rec_pid_) {
        rec_pid_ = -1;
        if (rec_fd_ >= 0) {
            bool eof = false;
            const size_t max_bytes = static_cast<size_t>(cfg_.max_record_sec) * kBytesPerSecond;
            drainFdNonBlocking(rec_fd_, pcm_buf_, max_bytes, &eof);
            ::close(rec_fd_);
            rec_fd_ = -1;
        }
        if (state_ == VoiceState::Recording) {
            if (pcm_buf_.size() >= kMinPcmBytes)
                stopAndTranscribe(now_ms);
            else
                setErrorBanner("Mic capture stopped", now_ms);
        }
    }
}

bool VoiceDictator::onTick(uint64_t now_ms) {
    bool changed = false;

    if (state_ == VoiceState::Recording) {
        const uint64_t max_ms = rec_start_ms_ + static_cast<uint64_t>(cfg_.max_record_sec) * 1000ULL;
        if (now_ms >= max_ms) {
            stopAndTranscribe(now_ms);
            return true;
        }
        if (next_progress_ms_ > 0 && now_ms >= next_progress_ms_) {
            next_progress_ms_ = now_ms + 250;
            pulse_phase_ = !pulse_phase_;
            const int elapsed = std::clamp(
                static_cast<int>((now_ms - rec_start_ms_) / 1000ULL),
                0, cfg_.max_record_sec);
            status_text_ = "Listening " + std::to_string(elapsed) + "s / " +
                           std::to_string(cfg_.max_record_sec) + "s";
            changed = true;
        }
        if (cfg_.live_draft_enabled && next_draft_ms_ > 0 && now_ms >= next_draft_ms_) {
            next_draft_ms_ = now_ms + static_cast<uint64_t>(cfg_.draft_interval_ms);
            maybeLaunchDraftPass(now_ms);
        }
        if (draft_pid_ > 0 && draft_deadline_ms_ > 0 && now_ms >= draft_deadline_ms_) {
            cancelDraft();
        }
    } else if (state_ == VoiceState::Transcribing) {
        if (final_deadline_ms_ > 0 && now_ms >= final_deadline_ms_) {
            cancel(now_ms);
            setErrorBanner("Voice transcription timed out", now_ms);
            return true;
        }
    }

    if ((banner_kind_ == VoiceBannerKind::Sent || banner_kind_ == VoiceBannerKind::Error) &&
        banner_expire_ms_ > 0 && now_ms >= banner_expire_ms_) {
        banner_kind_ = VoiceBannerKind::None;
        banner_expire_ms_ = 0;
        changed = true;
    }

    if (changed)
        notifyUi();
    return changed;
}

uint64_t VoiceDictator::nextDeadlineMs() const {
    uint64_t best = 0;
    auto push = [&](uint64_t t) {
        if (t > 0 && (best == 0 || t < best))
            best = t;
    };
    if (state_ == VoiceState::Recording) {
        push(rec_start_ms_ + static_cast<uint64_t>(cfg_.max_record_sec) * 1000ULL);
        push(next_progress_ms_);
        if (cfg_.live_draft_enabled)
            push(next_draft_ms_);
        if (draft_pid_ > 0)
            push(draft_deadline_ms_);
    } else if (state_ == VoiceState::Transcribing) {
        push(final_deadline_ms_);
    }
    if ((banner_kind_ == VoiceBannerKind::Sent || banner_kind_ == VoiceBannerKind::Error) &&
        banner_expire_ms_ > 0) {
        push(banner_expire_ms_);
    }
    return best;
}

} // namespace duokbd
