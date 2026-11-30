#include "clipboard.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sstream>
#include <sys/eventfd.h>
#include <sys/stat.h>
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

bool isBlankUtf8(const std::string &s) {
    for (unsigned char c : s) {
        if (!std::isspace(c))
            return false;
    }
    return true;
}

std::string trimForCompare(const std::string &s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == '\r' || s[a] == '\n'))
        ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == '\r' || s[b - 1] == '\n'))
        --b;
    return s.substr(a, b - a);
}

std::string escapeTsv(const std::string &s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(c);
    }
    return out;
}

std::string unescapeTsv(const std::string &s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char n = s[++i];
            if (n == 'n') out.push_back('\n');
            else if (n == 'r') out.push_back('\r');
            else if (n == 't') out.push_back('\t');
            else out.push_back(n);
        } else {
            out.push_back(s[i]);
        }
    }
    return out;
}

void ensureParentDir(const std::string &file_path) {
    const size_t slash = file_path.find_last_of('/');
    if (slash == std::string::npos || slash == 0)
        return;
    std::string cur;
    for (size_t i = 0; i < slash; ++i) {
        cur.push_back(file_path[i]);
        if (file_path[i] == '/' && cur.size() > 1)
            ::mkdir(cur.c_str(), 0700);
    }
    ::mkdir(cur.c_str(), 0700);
}

int spawnPipeStdout(const std::vector<std::string> &argv_str, int *out_fd) {
    *out_fd = -1;
    if (argv_str.empty())
        return -1;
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
        const int dn = ::open("/dev/null", O_RDWR);
        if (dn >= 0) {
            ::dup2(dn, STDIN_FILENO);
            ::dup2(dn, STDERR_FILENO);
            if (dn > STDERR_FILENO)
                ::close(dn);
        }
        ::dup2(pfd[1], STDOUT_FILENO);
        ::close(pfd[0]);
        ::close(pfd[1]);
        std::vector<char *> argv;
        argv.reserve(argv_str.size() + 1);
        for (const auto &a : argv_str)
            argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(argv[0], argv.data());
        _exit(127);
    }
    ::close(pfd[1]);
    *out_fd = pfd[0];
    return static_cast<int>(pid);
}

void reapChild(int pid) {
    if (pid <= 0)
        return;
    ::kill(pid, SIGTERM);
    int st = 0;
    for (int i = 0; i < 6; ++i) {
        const pid_t r = ::waitpid(pid, &st, WNOHANG);
        if (r == pid || r < 0)
            return;
        ::usleep(10 * 1000);
    }
    ::kill(pid, SIGKILL);
    while (::waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
}

} // namespace

ClipboardManager::ClipboardManager() {
    event_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

ClipboardManager::~ClipboardManager() {
    stop();
    if (event_fd_ >= 0) {
        ::close(event_fd_);
        event_fd_ = -1;
    }
}

std::string ClipboardManager::historyFilePath() const {
    const char *home = std::getenv("HOME");
    if (!home || !*home)
        return {};
    return std::string(home) + "/.cache/duo-kbd/clipboard.tsv";
}

void ClipboardManager::loadFromDiskLocked() {
    const std::string path = historyFilePath();
    if (path.empty())
        return;
    FILE *f = std::fopen(path.c_str(), "r");
    if (!f)
        return;
    items_.clear();
    char buf[16384];
    while (std::fgets(buf, sizeof(buf), f)) {
        std::string line(buf);
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
            line.pop_back();
        const size_t t1 = line.find('\t');
        if (t1 == std::string::npos)
            continue;
        ClipboardItem it;
        it.pinned = (line.substr(0, t1) == "1");
        it.text = unescapeTsv(line.substr(t1 + 1));
        if (!it.text.empty() && !isBlankUtf8(it.text) && items_.size() < kMaxItems)
            items_.push_back(std::move(it));
    }
    std::fclose(f);
}

void ClipboardManager::saveToDiskLocked() const {
    const std::string path = historyFilePath();
    if (path.empty())
        return;
    ensureParentDir(path);
    const std::string tmp = path + ".tmp";
    FILE *f = std::fopen(tmp.c_str(), "w");
    if (!f)
        return;
    for (const auto &it : items_) {
        std::fprintf(f, "%d\t%s\n", it.pinned ? 1 : 0, escapeTsv(it.text).c_str());
    }
    std::fclose(f);
    ::chmod(tmp.c_str(), 0600);
    ::rename(tmp.c_str(), path.c_str());
}

void ClipboardManager::notifyUi() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        dirty_ui_ = true;
    }
    if (event_fd_ >= 0) {
        const uint64_t one = 1;
        ssize_t ignored = ::write(event_fd_, &one, sizeof(one));
        (void)ignored;
    }
}

void ClipboardManager::start() {
    if (running_.exchange(true))
        return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        loadFromDiskLocked();
        if (!items_.empty())
            show_suggestion_ = true;
    }
    watch_thread_ = std::thread([this]() { watcherLoop(); });
}

void ClipboardManager::stop() {
    if (!running_.exchange(false))
        return;
    const int pid = watch_pid_.exchange(-1);
    if (pid > 0)
        ::kill(pid, SIGTERM);
    if (watch_thread_.joinable())
        watch_thread_.join();
}

std::string ClipboardManager::readSystemClipboardNow() {
    int fd = -1;
    const int pid = spawnPipeStdout({"wl-paste", "--no-newline", "--type", "text/plain"}, &fd);
    if (pid <= 0 || fd < 0)
        return {};
    std::string out;
    out.reserve(512);
    char buf[2048];
    const uint64_t deadline = nowMonotonicMs() + 500ULL;
    while (nowMonotonicMs() < deadline && out.size() < kMaxItemBytes) {
        struct pollfd pfd{fd, POLLIN, 0};
        const int prc = ::poll(&pfd, 1, 100);
        if (prc <= 0) {
            if (prc == 0)
                break;
            if (errno == EINTR)
                continue;
            break;
        }
        const ssize_t n = ::read(fd, buf, sizeof(buf));
        if (n > 0) {
            const size_t take = std::min<size_t>(static_cast<size_t>(n), kMaxItemBytes - out.size());
            out.append(buf, take);
        } else if (n == 0) {
            break;
        } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            break;
        }
    }
    ::close(fd);
    reapChild(pid);
    return out;
}

void ClipboardManager::watcherLoop() {
    // Seed with current system clipboard once on startup.
    const std::string initial = readSystemClipboardNow();
    if (!initial.empty() && addText(initial, nowMonotonicMs(), true))
        notifyUi();

    while (running_.load()) {
        int fd = -1;
        // `wl-paste --watch` blocks on Wayland display fd (0.00% idle CPU)
        // and runs `echo 1` whenever clipboard content changes.
        const int pid = spawnPipeStdout({"wl-paste", "--type", "text/plain", "--watch", "echo", "1"}, &fd);
        if (pid <= 0 || fd < 0) {
            // wl-paste missing or Wayland not ready; back off cleanly
            for (int i = 0; i < 30 && running_.load(); ++i)
                ::usleep(100 * 1000);
            continue;
        }
        watch_pid_.store(pid);

        char buf[128];
        while (running_.load()) {
            struct pollfd pfd{fd, POLLIN, 0};
            const int prc = ::poll(&pfd, 1, 500);
            if (prc < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (prc == 0)
                continue;
            if (pfd.revents & POLLIN) {
                ssize_t n = ::read(fd, buf, sizeof(buf));
                if (n <= 0)
                    break;
                // Drain any burst notifications before reading clipboard once.
                while (::read(fd, buf, sizeof(buf)) > 0) {}
                const std::string txt = readSystemClipboardNow();
                if (!txt.empty()) {
                    bool is_self = false;
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        if (!last_pushed_by_us_.empty() && txt == last_pushed_by_us_) {
                            is_self = true;
                            last_pushed_by_us_.clear();
                        }
                    }
                    if (!is_self && addText(txt, nowMonotonicMs(), true))
                        notifyUi();
                }
            }
            if (pfd.revents & (POLLHUP | POLLERR))
                break;
        }

        ::close(fd);
        watch_pid_.store(-1);
        reapChild(pid);
        if (running_.load())
            ::usleep(300 * 1000);
    }
}

bool ClipboardManager::addText(const std::string &utf8, uint64_t now_ms, bool mark_suggestion) {
    if (utf8.empty() || isBlankUtf8(utf8))
        return false;
    std::string clipped = (utf8.size() > kMaxItemBytes) ? utf8.substr(0, kMaxItemBytes) : utf8;
    const std::string cmp = trimForCompare(clipped);
    if (cmp.empty())
        return false;

    std::lock_guard<std::mutex> lk(mu_);
    bool was_pinned = false;
    for (auto it = items_.begin(); it != items_.end(); ++it) {
        if (trimForCompare(it->text) == cmp) {
            was_pinned = it->pinned;
            items_.erase(it);
            break;
        }
    }

    ClipboardItem entry;
    entry.text = std::move(clipped);
    entry.pinned = was_pinned;
    entry.timestamp_ms = now_ms;

    // Insert pinned at very front; unpinned right after pinned items.
    if (entry.pinned) {
        items_.insert(items_.begin(), std::move(entry));
    } else {
        auto pos = items_.begin();
        while (pos != items_.end() && pos->pinned)
            ++pos;
        items_.insert(pos, std::move(entry));
    }

    // Cap list length by dropping oldest unpinned items from the back.
    while (items_.size() > kMaxItems) {
        bool removed = false;
        for (size_t i = items_.size(); i-- > 0;) {
            if (!items_[i].pinned) {
                items_.erase(items_.begin() + static_cast<ptrdiff_t>(i));
                removed = true;
                break;
            }
        }
        if (!removed)
            items_.pop_back();
    }

    if (mark_suggestion)
        show_suggestion_ = true;
    saveToDiskLocked();
    return true;
}

void ClipboardManager::togglePin(size_t index) {
    std::lock_guard<std::mutex> lk(mu_);
    if (index >= items_.size())
        return;
    ClipboardItem item = items_[index];
    item.pinned = !item.pinned;
    items_.erase(items_.begin() + static_cast<ptrdiff_t>(index));
    if (item.pinned) {
        items_.insert(items_.begin(), std::move(item));
    } else {
        auto pos = items_.begin();
        while (pos != items_.end() && pos->pinned)
            ++pos;
        items_.insert(pos, std::move(item));
    }
    saveToDiskLocked();
}

void ClipboardManager::removeItem(size_t index) {
    std::lock_guard<std::mutex> lk(mu_);
    if (index >= items_.size())
        return;
    items_.erase(items_.begin() + static_cast<ptrdiff_t>(index));
    if (items_.empty())
        show_suggestion_ = false;
    const int tp = std::max(1, static_cast<int>((items_.size() + kItemsPerPage - 1) / kItemsPerPage));
    if (page_ >= tp)
        page_ = tp - 1;
    saveToDiskLocked();
}

void ClipboardManager::clearUnpinned() {
    std::lock_guard<std::mutex> lk(mu_);
    items_.erase(std::remove_if(items_.begin(), items_.end(),
                                [](const ClipboardItem &it) { return !it.pinned; }),
                 items_.end());
    show_suggestion_ = false;
    page_ = 0;
    saveToDiskLocked();
}

void ClipboardManager::dismissSuggestion() {
    std::lock_guard<std::mutex> lk(mu_);
    show_suggestion_ = false;
}

void ClipboardManager::setPage(int page) {
    std::lock_guard<std::mutex> lk(mu_);
    const int tp = std::max(1, static_cast<int>((items_.size() + kItemsPerPage - 1) / kItemsPerPage));
    page_ = std::clamp(page, 0, tp - 1);
}

int ClipboardManager::page() const {
    std::lock_guard<std::mutex> lk(mu_);
    return page_;
}

int ClipboardManager::totalPages() const {
    std::lock_guard<std::mutex> lk(mu_);
    return std::max(1, static_cast<int>((items_.size() + kItemsPerPage - 1) / kItemsPerPage));
}

ClipboardSnapshot ClipboardManager::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    ClipboardSnapshot s;
    s.items = items_;
    s.total_pages = std::max(1, static_cast<int>((items_.size() + kItemsPerPage - 1) / kItemsPerPage));
    s.page = std::clamp(page_, 0, s.total_pages - 1);
    if (!items_.empty()) {
        // Show the most recently copied item in the Gboard top suggestion pill!
        const ClipboardItem *newest = &items_.front();
        for (const auto &it : items_) {
            if (it.timestamp_ms > newest->timestamp_ms)
                newest = &it;
        }
        s.latest_preview = makeSingleLinePreview(newest->text, 54);
        s.has_banner_suggestion = show_suggestion_;
    }
    return s;
}

std::string ClipboardManager::latestText() const {
    std::lock_guard<std::mutex> lk(mu_);
    if (items_.empty())
        return {};
    const ClipboardItem *newest = &items_.front();
    for (const auto &it : items_) {
        if (it.timestamp_ms > newest->timestamp_ms)
            newest = &it;
    }
    return newest->text;
}

bool ClipboardManager::hasSuggestion() const {
    std::lock_guard<std::mutex> lk(mu_);
    return show_suggestion_ && !items_.empty();
}

void ClipboardManager::copyToSystemClipboard(const std::string &text) {
    if (text.empty())
        return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        last_pushed_by_us_ = text;
    }
    int pfd[2]{-1, -1};
    if (::pipe2(pfd, O_CLOEXEC) != 0)
        return;
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pfd[0]);
        ::close(pfd[1]);
        return;
    }
    if (pid == 0) {
        sigset_t empty;
        sigemptyset(&empty);
        sigprocmask(SIG_SETMASK, &empty, nullptr);
        const int dn = ::open("/dev/null", O_RDWR);
        if (dn >= 0) {
            ::dup2(dn, STDOUT_FILENO);
            ::dup2(dn, STDERR_FILENO);
            if (dn > STDERR_FILENO)
                ::close(dn);
        }
        ::dup2(pfd[0], STDIN_FILENO);
        ::close(pfd[0]);
        ::close(pfd[1]);
        ::execlp("wl-copy", "wl-copy", "--type", "text/plain;charset=utf-8", static_cast<char *>(nullptr));
        _exit(127);
    }
    ::close(pfd[0]);
    size_t off = 0;
    while (off < text.size()) {
        const ssize_t w = ::write(pfd[1], text.data() + off, text.size() - off);
        if (w <= 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        off += static_cast<size_t>(w);
    }
    ::close(pfd[1]);
    // wl-copy forks a tiny background daemon and exits its parent in ~5ms.
    int st = 0;
    for (int i = 0; i < 12; ++i) {
        if (::waitpid(pid, &st, WNOHANG) == pid)
            return;
        ::usleep(5 * 1000);
    }
}

void ClipboardManager::collectPollFds(std::vector<struct pollfd> &out_pfds) const {
    if (event_fd_ >= 0)
        out_pfds.push_back(pollfd{event_fd_, POLLIN, 0});
}

void ClipboardManager::handlePollEvents(const struct pollfd *pfds, size_t count) {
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
    bool dirty = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        dirty = dirty_ui_;
        dirty_ui_ = false;
    }
    if (dirty && on_changed_)
        on_changed_();
}

std::string ClipboardManager::makeSingleLinePreview(const std::string &text, size_t max_chars) {
    std::string out;
    out.reserve(std::min(text.size(), max_chars + 4));
    bool prev_space = true;
    for (size_t i = 0; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
        } else if (c >= 0x20) {
            out.push_back(static_cast<char>(c));
            prev_space = false;
        }
        if (out.size() >= max_chars) {
            // Avoid slicing mid-UTF-8 continuation byte
            while (!out.empty() && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80)
                out.pop_back();
            out += "\xE2\x80\xA6"; // …
            break;
        }
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out;
}

} // namespace duokbd
