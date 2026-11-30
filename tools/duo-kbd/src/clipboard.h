#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct pollfd;

namespace duokbd {

struct ClipboardItem {
    std::string text;
    bool pinned = false;
    uint64_t timestamp_ms = 0;
};

struct ClipboardSnapshot {
    std::vector<ClipboardItem> items;
    std::string latest_preview;
    bool has_banner_suggestion = false;
    int page = 0;
    int total_pages = 1;
};

// Gboard-style Wayland clipboard history manager + 0% idle CPU watcher.
// Watches Wayland selection changes via `wl-paste --watch`, persists recent
// text entries to ~/.cache/duo-kbd/clipboard.tsv, and supports pinning,
// deletion, clearing unpinned items, and instant paste.
class ClipboardManager {
public:
    static constexpr size_t kMaxItems = 24;
    static constexpr size_t kMaxItemBytes = 8192;
    static constexpr int kItemsPerPage = 8;

    ClipboardManager();
    ~ClipboardManager();

    ClipboardManager(const ClipboardManager &) = delete;
    ClipboardManager &operator=(const ClipboardManager &) = delete;

    // Starts background `wl-paste --watch` listener & loads persisted history.
    void start();
    void stop();

    void setOnChanged(std::function<void()> cb) { on_changed_ = std::move(cb); }

    // Pure data API (also unit-testable without Wayland).
    bool addText(const std::string &utf8, uint64_t now_ms, bool mark_suggestion = true);
    void togglePin(size_t index);
    void removeItem(size_t index);
    void clearUnpinned();
    void dismissSuggestion();

    void setPage(int page);
    int page() const;
    int totalPages() const;

    ClipboardSnapshot snapshot() const;
    std::string latestText() const;
    bool hasSuggestion() const;

    // Copies `text` back to the Wayland clipboard (via `wl-copy`) if it is not
    // already the active selection so Ctrl+V pastes the exact selected item.
    void copyToSystemClipboard(const std::string &text);

    // POSIX poll integration via eventfd.
    void collectPollFds(std::vector<struct pollfd> &out_pfds) const;
    void handlePollEvents(const struct pollfd *pfds, size_t count);

    static std::string makeSingleLinePreview(const std::string &text, size_t max_chars = 64);

private:
    void watcherLoop();
    std::string readSystemClipboardNow();
    void loadFromDiskLocked();
    void saveToDiskLocked() const;
    std::string historyFilePath() const;
    void notifyUi();

    mutable std::mutex mu_;
    std::vector<ClipboardItem> items_;
    bool show_suggestion_ = false;
    int page_ = 0;
    bool dirty_ui_ = false;
    std::string last_pushed_by_us_;

    std::function<void()> on_changed_;
    int event_fd_ = -1;
    std::atomic<bool> running_{false};
    std::atomic<int> watch_pid_{-1};
    std::thread watch_thread_;
};

} // namespace duokbd
