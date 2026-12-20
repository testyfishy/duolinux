// duotube-sink: Standalone ultra-low-power zero-Qt, zero-OpenGL hardware video/audio daemon
// Target: Qualcomm SM6125 (Venus AR50 V4L2 DMABUF + Qualcomm DPU + Cortex-A53 LITTLE cluster)
// Optimizations:
//   1. True Zero-Copy Venus DMABUF (v4l2vp9dec / v4l2h264dec / v4l2h265dec -> waylandsink DMA_DRM)
//   2. Native Hardware VP9 + H.264 + HEVC decode
//   3. LITTLE-Core Only (0-3) affinity + uclamp_max + native 48 kHz Opus & 2048-frame quantum
//   4. Headless UNIX domain socket JSON-lines IPC with UI_FREEZE zero-wakeup throttling
//   5. Race-to-Sleep Burst-Sleep HTTP/TLS Prefetcher (8 MiB ring, 20%..95% hysteresis)
//      + Static-Frame Deduplication / Skip-Frame Gating

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <arpa/inet.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

// ============================================================================
// Linux sched_setattr / uclamp definitions (zero external header assumptions)
// ============================================================================
struct LinuxSchedAttr {
    uint32_t size;
    uint32_t sched_policy;
    uint64_t sched_flags;
    int32_t sched_nice;
    uint32_t sched_priority;
    uint64_t sched_runtime;
    uint64_t sched_deadline;
    uint64_t sched_period;
    uint32_t sched_util_min;
    uint32_t sched_util_max;
};

constexpr uint64_t kSchedFlagKeepPolicy = 0x08ULL;
constexpr uint64_t kSchedFlagKeepParams = 0x10ULL;
constexpr uint64_t kSchedFlagUtilClampMax = 0x40ULL;

// ============================================================================
// Minimal ABI-verified GLib / GObject / GStreamer 1.26 / libcurl definitions
// ============================================================================
using gboolean = int;
using gint = int;
using guint = unsigned int;
using gulong = unsigned long;
using gint64 = int64_t;
using guint64 = uint64_t;
using gsize = size_t;
using gpointer = void *;
using GType = size_t;

struct GError {
    uint32_t domain;
    gint code;
    char *message;
};

struct GstElement;
struct GstBin;
struct GstBus;
struct GstPad;
struct GstCaps;
struct GstStructure;
struct GstEvent;
struct GstAppSrc;
struct GstAllocator;
struct GstAllocationParams;
struct GstEvent;

// Hardware-verified on aarch64 GStreamer 1.26.2 (sizeof(GstMiniObject) == 64)
struct GstMiniObject {
    GType type;
    gint refcount;
    gint lockstate;
    guint flags;
    gpointer copy;
    gpointer dispose;
    gpointer free;
    guint priv_uint;
    gpointer priv_pointer;
};

struct GstBuffer {
    GstMiniObject mini_object;
    gpointer pool;
    uint64_t pts;
    uint64_t dts;
    uint64_t duration;
    uint64_t offset;
    uint64_t offset_end;
};

struct GstMessage {
    GstMiniObject mini_object;
    uint32_t type;
    uint64_t timestamp;
    gpointer src;
    uint32_t seqnum;
};

struct GstPadProbeInfo {
    uint32_t type;
    gulong id;
    gpointer data;
    uint64_t offset;
    guint size;
};

struct GstAppSrcCallbacks {
    void (*need_data)(GstAppSrc *src, guint length, gpointer user_data);
    void (*enough_data)(GstAppSrc *src, gpointer user_data);
    gboolean (*seek_data)(GstAppSrc *src, guint64 offset, gpointer user_data);
    gpointer _gst_reserved[4];
};

constexpr uint64_t kGstClockTimeNone = ~uint64_t(0);
constexpr uint64_t kGstSecond = 1000000000ULL;

enum GstState : int {
    GST_STATE_VOID_PENDING = 0,
    GST_STATE_NULL = 1,
    GST_STATE_READY = 2,
    GST_STATE_PAUSED = 3,
    GST_STATE_PLAYING = 4
};

enum GstStateChangeReturn : int {
    GST_STATE_CHANGE_FAILURE = 0,
    GST_STATE_CHANGE_SUCCESS = 1,
    GST_STATE_CHANGE_ASYNC = 2,
    GST_STATE_CHANGE_NO_PREROLL = 3
};

enum GstFormat : int {
    GST_FORMAT_BYTES = 2,
    GST_FORMAT_TIME = 3
};

enum GstSeekFlags : int {
    GST_SEEK_FLAG_FLUSH = 1 << 0,
    GST_SEEK_FLAG_ACCURATE = 1 << 1,
    GST_SEEK_FLAG_KEY_UNIT = 1 << 2
};

enum GstSeekType : int {
    GST_SEEK_TYPE_NONE = 0,
    GST_SEEK_TYPE_SET = 1
};

enum GstPadProbeType : uint32_t {
    GST_PAD_PROBE_TYPE_BUFFER = 1U << 4
};

enum GstPadProbeReturn : int {
    GST_PAD_PROBE_DROP = 0,
    GST_PAD_PROBE_OK = 1,
    GST_PAD_PROBE_REMOVE = 2
};

enum GstBusSyncReply : int {
    GST_BUS_DROP = 0,
    GST_BUS_PASS = 1,
    GST_BUS_ASYNC = 2
};

enum GstMessageType : uint32_t {
    GST_MESSAGE_EOS = 1U << 0,
    GST_MESSAGE_ERROR = 1U << 1,
    GST_MESSAGE_WARNING = 1U << 2,
    GST_MESSAGE_STATE_CHANGED = 1U << 6,
    GST_MESSAGE_ASYNC_DONE = 1U << 21,
    GST_MESSAGE_QOS = 1U << 25
};

// GstBufferFlags: GST_MINI_OBJECT_FLAG_LAST = (1 << 4), DELTA_UNIT = (LAST << 9) = (1 << 13) = 0x2000
constexpr uint32_t kGstBufferFlagDeltaUnit = (1U << 13);

enum GstAppStreamType : int {
    GST_APP_STREAM_TYPE_STREAM = 0,
    GST_APP_STREAM_TYPE_SEEKABLE = 1
};

// libcurl minimal ABI constants
struct CURL;
struct curl_slist;
constexpr int kCurlGlobalDefault = 3;
constexpr int kCurlOptWriteData = 10001;
constexpr int kCurlOptUrl = 10002;
constexpr int kCurlOptRange = 10007;
constexpr int kCurlOptHttpHeader = 10023;
constexpr int kCurlOptHeaderData = 10029;
constexpr int kCurlOptXferInfoData = 10057;
constexpr int kCurlOptUserAgent = 10018;
constexpr int kCurlOptWriteFunction = 20011;
constexpr int kCurlOptHeaderFunction = 20079;
constexpr int kCurlOptXferInfoFunction = 20219;
constexpr int kCurlOptNoProgress = 43;
constexpr int kCurlOptFollowLocation = 52;
constexpr int kCurlOptNoSignal = 99;
constexpr int kCurlOptConnectTimeout = 78;
constexpr int kCurlOptLowSpeedLimit = 19;
constexpr int kCurlOptLowSpeedTime = 20;
constexpr int kCurlOptAcceptEncoding = 10102;
constexpr int kCurlInfoResponseCode = 0x200002;
constexpr int kCurlEAbortedByCallback = 42;

template <typename Fn>
bool loadSym(void *handle, const char *name, Fn &out) {
    void *sym = ::dlsym(handle, name);
    if (!sym)
        return false;
    std::memcpy(&out, &sym, sizeof(Fn));
    return true;
}

struct DynApi {
    void *hGlib = nullptr;
    void *hGobj = nullptr;
    void *hGst = nullptr;
    void *hGstApp = nullptr;
    void *hCurl = nullptr;

    // GLib / GObject
    void (*g_set_prgname)(const char *) = nullptr;
    void (*g_free)(gpointer) = nullptr;
    void (*g_error_free)(GError *) = nullptr;
    void (*g_object_set)(gpointer, const char *, ...) = nullptr;
    void (*g_object_unref)(gpointer) = nullptr;
    gulong (*g_signal_connect_data)(gpointer, const char *, gpointer, gpointer, gpointer, int) = nullptr;

    // GStreamer core
    gboolean (*gst_init_check)(int *, char ***, GError **) = nullptr;
    GstElement *(*gst_pipeline_new)(const char *) = nullptr;
    GstElement *(*gst_element_factory_make)(const char *, const char *) = nullptr;
    gboolean (*gst_bin_add)(GstBin *, GstElement *) = nullptr;
    gboolean (*gst_element_link)(GstElement *, GstElement *) = nullptr;
    gboolean (*gst_element_link_filtered)(GstElement *, GstElement *, GstCaps *) = nullptr;
    GstStateChangeReturn (*gst_element_set_state)(GstElement *, GstState) = nullptr;
    GstStateChangeReturn (*gst_element_get_state)(GstElement *, GstState *, GstState *, uint64_t) = nullptr;
    GstBus *(*gst_element_get_bus)(GstElement *) = nullptr;
    GstMessage *(*gst_bus_pop)(GstBus *) = nullptr;
    void (*gst_bus_set_sync_handler)(GstBus *, GstBusSyncReply (*)(GstBus *, GstMessage *, gpointer), gpointer, gpointer) = nullptr;
    void (*gst_message_parse_error)(GstMessage *, GError **, char **) = nullptr;
    void (*gst_message_parse_qos_stats)(GstMessage *, GstFormat *, uint64_t *, uint64_t *) = nullptr;
    void (*gst_mini_object_unref)(GstMiniObject *) = nullptr;
    void (*gst_object_unref)(gpointer) = nullptr;
    gboolean (*gst_element_query_position)(GstElement *, GstFormat, gint64 *) = nullptr;
    gboolean (*gst_element_query_duration)(GstElement *, GstFormat, gint64 *) = nullptr;
    gboolean (*gst_element_seek_simple)(GstElement *, GstFormat, GstSeekFlags, gint64) = nullptr;
    gboolean (*gst_element_seek)(GstElement *, double, GstFormat, GstSeekFlags, GstSeekType, gint64, GstSeekType, gint64) = nullptr;
    GstPad *(*gst_element_get_static_pad)(GstElement *, const char *) = nullptr;
    int (*gst_pad_link)(GstPad *, GstPad *) = nullptr;
    gboolean (*gst_pad_is_linked)(GstPad *) = nullptr;
    gboolean (*gst_pad_send_event)(GstPad *, GstEvent *) = nullptr;
    GstEvent *(*gst_event_new_flush_start)(void) = nullptr;
    GstEvent *(*gst_event_new_flush_stop)(gboolean) = nullptr;
    gulong (*gst_pad_add_probe)(GstPad *, uint32_t, GstPadProbeReturn (*)(GstPad *, GstPadProbeInfo *, gpointer), gpointer, gpointer) = nullptr;
    GstCaps *(*gst_pad_get_current_caps)(GstPad *) = nullptr;
    GstCaps *(*gst_pad_query_caps)(GstPad *, GstCaps *) = nullptr;
    GstCaps *(*gst_caps_from_string)(const char *) = nullptr;
    GstStructure *(*gst_caps_get_structure)(const GstCaps *, guint) = nullptr;
    const char *(*gst_structure_get_name)(const GstStructure *) = nullptr;
    const char *(*gst_structure_get_string)(const GstStructure *, const char *) = nullptr;
    gboolean (*gst_structure_get_int)(const GstStructure *, const char *, gint *) = nullptr;
    gboolean (*gst_structure_get_fraction)(const GstStructure *, const char *, gint *, gint *) = nullptr;
    gsize (*gst_buffer_get_size)(GstBuffer *) = nullptr;
    GstBuffer *(*gst_buffer_new_allocate)(GstAllocator *, gsize, GstAllocationParams *) = nullptr;
    gsize (*gst_buffer_fill)(GstBuffer *, gsize, const void *, gsize) = nullptr;
    gboolean (*gst_element_sync_state_with_parent)(GstElement *) = nullptr;

    // GStreamer AppSrc
    int (*gst_app_src_push_buffer)(GstAppSrc *, GstBuffer *) = nullptr;
    int (*gst_app_src_end_of_stream)(GstAppSrc *) = nullptr;
    void (*gst_app_src_set_stream_type)(GstAppSrc *, GstAppStreamType) = nullptr;
    void (*gst_app_src_set_size)(GstAppSrc *, gint64) = nullptr;
    void (*gst_app_src_set_max_bytes)(GstAppSrc *, guint64) = nullptr;
    void (*gst_app_src_set_callbacks)(GstAppSrc *, GstAppSrcCallbacks *, gpointer, gpointer) = nullptr;

    // libcurl
    int (*curl_global_init)(long) = nullptr;
    CURL *(*curl_easy_init)(void) = nullptr;
    int (*curl_easy_setopt)(CURL *, int, ...) = nullptr;
    int (*curl_easy_perform)(CURL *) = nullptr;
    int (*curl_easy_getinfo)(CURL *, int, ...) = nullptr;
    void (*curl_easy_cleanup)(CURL *) = nullptr;
    void (*curl_easy_reset)(CURL *) = nullptr;
    curl_slist *(*curl_slist_append)(curl_slist *, const char *) = nullptr;
    void (*curl_slist_free_all)(curl_slist *) = nullptr;

    bool init(std::string &errOut) {
        hGlib = ::dlopen("libglib-2.0.so.0", RTLD_LAZY | RTLD_GLOBAL);
        hGobj = ::dlopen("libgobject-2.0.so.0", RTLD_LAZY | RTLD_GLOBAL);
        hGst = ::dlopen("libgstreamer-1.0.so.0", RTLD_LAZY | RTLD_GLOBAL);
        hGstApp = ::dlopen("libgstapp-1.0.so.0", RTLD_LAZY | RTLD_GLOBAL);
        hCurl = ::dlopen("libcurl.so.4", RTLD_LAZY | RTLD_LOCAL);
        if (!hCurl)
            hCurl = ::dlopen("libcurl-gnutls.so.4", RTLD_LAZY | RTLD_LOCAL);

        if (!hGlib || !hGobj || !hGst || !hGstApp) {
            errOut = "Failed to dlopen GStreamer/GLib runtime libraries";
            return false;
        }

        bool ok = true;
        ok &= loadSym(hGlib, "g_set_prgname", g_set_prgname);
        ok &= loadSym(hGlib, "g_free", g_free);
        ok &= loadSym(hGlib, "g_error_free", g_error_free);
        ok &= loadSym(hGobj, "g_object_set", g_object_set);
        ok &= loadSym(hGobj, "g_object_unref", g_object_unref);
        ok &= loadSym(hGobj, "g_signal_connect_data", g_signal_connect_data);

        ok &= loadSym(hGst, "gst_init_check", gst_init_check);
        ok &= loadSym(hGst, "gst_pipeline_new", gst_pipeline_new);
        ok &= loadSym(hGst, "gst_element_factory_make", gst_element_factory_make);
        ok &= loadSym(hGst, "gst_bin_add", gst_bin_add);
        ok &= loadSym(hGst, "gst_element_link", gst_element_link);
        ok &= loadSym(hGst, "gst_element_link_filtered", gst_element_link_filtered);
        ok &= loadSym(hGst, "gst_element_set_state", gst_element_set_state);
        ok &= loadSym(hGst, "gst_element_get_state", gst_element_get_state);
        ok &= loadSym(hGst, "gst_element_get_bus", gst_element_get_bus);
        ok &= loadSym(hGst, "gst_bus_pop", gst_bus_pop);
        ok &= loadSym(hGst, "gst_bus_set_sync_handler", gst_bus_set_sync_handler);
        ok &= loadSym(hGst, "gst_message_parse_error", gst_message_parse_error);
        loadSym(hGst, "gst_message_parse_qos_stats", gst_message_parse_qos_stats);
        ok &= loadSym(hGst, "gst_mini_object_unref", gst_mini_object_unref);
        ok &= loadSym(hGst, "gst_object_unref", gst_object_unref);
        ok &= loadSym(hGst, "gst_element_query_position", gst_element_query_position);
        ok &= loadSym(hGst, "gst_element_query_duration", gst_element_query_duration);
        ok &= loadSym(hGst, "gst_element_seek_simple", gst_element_seek_simple);
        ok &= loadSym(hGst, "gst_element_seek", gst_element_seek);
        ok &= loadSym(hGst, "gst_element_get_static_pad", gst_element_get_static_pad);
        ok &= loadSym(hGst, "gst_pad_link", gst_pad_link);
        ok &= loadSym(hGst, "gst_pad_is_linked", gst_pad_is_linked);
        ok &= loadSym(hGst, "gst_pad_send_event", gst_pad_send_event);
        ok &= loadSym(hGst, "gst_event_new_flush_start", gst_event_new_flush_start);
        ok &= loadSym(hGst, "gst_event_new_flush_stop", gst_event_new_flush_stop);
        ok &= loadSym(hGst, "gst_pad_add_probe", gst_pad_add_probe);
        ok &= loadSym(hGst, "gst_pad_get_current_caps", gst_pad_get_current_caps);
        ok &= loadSym(hGst, "gst_pad_query_caps", gst_pad_query_caps);
        ok &= loadSym(hGst, "gst_caps_from_string", gst_caps_from_string);
        ok &= loadSym(hGst, "gst_caps_get_structure", gst_caps_get_structure);
        ok &= loadSym(hGst, "gst_structure_get_name", gst_structure_get_name);
        ok &= loadSym(hGst, "gst_structure_get_string", gst_structure_get_string);
        ok &= loadSym(hGst, "gst_structure_get_int", gst_structure_get_int);
        ok &= loadSym(hGst, "gst_structure_get_fraction", gst_structure_get_fraction);
        ok &= loadSym(hGst, "gst_buffer_get_size", gst_buffer_get_size);
        ok &= loadSym(hGst, "gst_buffer_new_allocate", gst_buffer_new_allocate);
        ok &= loadSym(hGst, "gst_buffer_fill", gst_buffer_fill);
        ok &= loadSym(hGst, "gst_element_sync_state_with_parent", gst_element_sync_state_with_parent);

        ok &= loadSym(hGstApp, "gst_app_src_push_buffer", gst_app_src_push_buffer);
        ok &= loadSym(hGstApp, "gst_app_src_end_of_stream", gst_app_src_end_of_stream);
        ok &= loadSym(hGstApp, "gst_app_src_set_stream_type", gst_app_src_set_stream_type);
        ok &= loadSym(hGstApp, "gst_app_src_set_size", gst_app_src_set_size);
        ok &= loadSym(hGstApp, "gst_app_src_set_max_bytes", gst_app_src_set_max_bytes);
        ok &= loadSym(hGstApp, "gst_app_src_set_callbacks", gst_app_src_set_callbacks);

        if (hCurl) {
            bool curlOk = true;
            curlOk &= loadSym(hCurl, "curl_global_init", curl_global_init);
            curlOk &= loadSym(hCurl, "curl_easy_init", curl_easy_init);
            curlOk &= loadSym(hCurl, "curl_easy_setopt", curl_easy_setopt);
            curlOk &= loadSym(hCurl, "curl_easy_perform", curl_easy_perform);
            curlOk &= loadSym(hCurl, "curl_easy_getinfo", curl_easy_getinfo);
            curlOk &= loadSym(hCurl, "curl_easy_cleanup", curl_easy_cleanup);
            curlOk &= loadSym(hCurl, "curl_easy_reset", curl_easy_reset);
            curlOk &= loadSym(hCurl, "curl_slist_append", curl_slist_append);
            curlOk &= loadSym(hCurl, "curl_slist_free_all", curl_slist_free_all);
            if (curlOk) {
                curl_global_init(kCurlGlobalDefault);
            } else {
                curl_easy_init = nullptr;
            }
        }

        if (!ok) {
            errOut = "Missing required GStreamer/GLib symbols";
            return false;
        }
        return true;
    }

    bool hasCurl() const { return curl_easy_init != nullptr; }
};

DynApi g_api;
std::atomic<bool> g_quitRequested{false};

void handleSignal(int) {
    g_quitRequested.store(true);
}

// ============================================================================
// Minimal zero-dependency JSON parser & serializer for JSON-lines IPC
// ============================================================================
struct JsonVal {
    enum Type { Null, Bool, Number, String, Array, Object } type = Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JsonVal> arr;
    std::map<std::string, JsonVal> obj;

    bool has(const std::string &k) const {
        return type == Object && obj.find(k) != obj.end();
    }
    const JsonVal *get(const std::string &k) const {
        if (type != Object) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string str(const std::string &k, const std::string &def = {}) const {
        const JsonVal *v = get(k);
        return (v && v->type == String) ? v->s : def;
    }
    double num(const std::string &k, double def = 0.0) const {
        const JsonVal *v = get(k);
        return (v && v->type == Number) ? v->n : def;
    }
    bool boolean(const std::string &k, bool def = false) const {
        const JsonVal *v = get(k);
        return (v && v->type == Bool) ? v->b : def;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string &in) : s_(in) {}
    bool parse(JsonVal &out) {
        skipWs();
        if (!parseVal(out)) return false;
        skipWs();
        return pos_ == s_.size();
    }

private:
    const std::string &s_;
    size_t pos_ = 0;

    void skipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_])))
            ++pos_;
    }
    bool match(const char *lit) {
        size_t len = std::strlen(lit);
        if (pos_ + len <= s_.size() && s_.compare(pos_, len, lit) == 0) {
            pos_ += len;
            return true;
        }
        return false;
    }
    bool parseVal(JsonVal &out) {
        skipWs();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '{') return parseObj(out);
        if (c == '[') return parseArr(out);
        if (c == '"') {
            out.type = JsonVal::String;
            return parseStr(out.s);
        }
        if (c == 't' && match("true")) {
            out.type = JsonVal::Bool;
            out.b = true;
            return true;
        }
        if (c == 'f' && match("false")) {
            out.type = JsonVal::Bool;
            out.b = false;
            return true;
        }
        if (c == 'n' && match("null")) {
            out.type = JsonVal::Null;
            return true;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNum(out);
        }
        return false;
    }
    bool parseStr(std::string &out) {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char e = s_[pos_++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > s_.size()) return false;
                    unsigned int cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        char h = s_[pos_++];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                        else return false;
                    }
                    if (cp < 0x80) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: return false;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseNum(JsonVal &out) {
        const char *start = s_.c_str() + pos_;
        char *end = nullptr;
        double v = std::strtod(start, &end);
        if (end == start) return false;
        pos_ = static_cast<size_t>(end - s_.c_str());
        out.type = JsonVal::Number;
        out.n = v;
        return true;
    }
    bool parseArr(JsonVal &out) {
        ++pos_; // '['
        out.type = JsonVal::Array;
        out.arr.clear();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            JsonVal item;
            if (!parseVal(item)) return false;
            out.arr.push_back(std::move(item));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }
    bool parseObj(JsonVal &out) {
        ++pos_; // '{'
        out.type = JsonVal::Object;
        out.obj.clear();
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (pos_ < s_.size()) {
            skipWs();
            std::string key;
            if (!parseStr(key)) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            JsonVal val;
            if (!parseVal(val)) return false;
            out.obj[std::move(key)] = std::move(val);
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            return false;
        }
        return false;
    }
};

std::string jsonEscape(const std::string &in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
        }
    }
    return out;
}

std::string toLowerAscii(std::string s) {
    for (char &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ============================================================================
// Optimization #3: LITTLE-Core Pinning (0-3) + uclamp_max
// ============================================================================
bool applyLittleCoreAndUclamp(bool pinLittle, uint32_t uclampMax) {
    bool pinned = false;
    if (pinLittle) {
        long ncpu = ::sysconf(_SC_NPROCESSORS_ONLN);
        if (ncpu >= 8) {
            cpu_set_t set;
            CPU_ZERO(&set);
            for (int c = 0; c < 4; ++c)
                CPU_SET(c, &set);
            if (::sched_setaffinity(0, sizeof(set), &set) == 0) {
                pinned = true;
            }
        }
    }

    if (uclampMax > 0 && uclampMax <= 1024) {
        LinuxSchedAttr attr{};
        attr.size = sizeof(attr);
        attr.sched_flags = kSchedFlagKeepPolicy | kSchedFlagKeepParams | kSchedFlagUtilClampMax;
        attr.sched_util_max = uclampMax;
        ::syscall(SYS_sched_setattr, 0, &attr, 0);
    }
    return pinned;
}

// ============================================================================
// Optimization #5A: True "Race-to-Sleep" Burst-Sleep HTTP/TLS Prefetcher
// Pulls a full 6-8 MiB Range burst in <1 s, then sleeps its network thread
// with ZERO open socket reads until the ring buffer drains to <=20%.
// ============================================================================
class BurstHttpSource {
public:
    BurstHttpSource(std::string url,
                    std::vector<std::string> headers,
                    size_t ringCapacityBytes,
                    double estimatedBitrateBps)
        : url_(std::move(url)),
          headers_(std::move(headers)),
          ringCap_(std::max<size_t>(ringCapacityBytes, 512 * 1024)),
          lowWatermark_(ringCap_ / 5),          // 20%
          highWatermark_((ringCap_ * 95) / 100), // 95%
          estBitrateBytesPerSec_(std::max(16000.0, estimatedBitrateBps / 8.0)) {
        if (url_.rfind("file://", 0) == 0) {
            isLocalFile_ = true;
            localPath_ = url_.substr(7);
        } else if (!url_.empty() && url_[0] == '/') {
            isLocalFile_ = true;
            localPath_ = url_;
        }
    }

    ~BurstHttpSource() {
        stop();
    }

    bool attachAndStart(GstAppSrc *appsrc) {
        appsrc_ = appsrc;
        if (!appsrc_) return false;

        if (isLocalFile_) {
            localFd_ = ::open(localPath_.c_str(), O_RDONLY);
            if (localFd_ < 0) return false;
            struct stat st{};
            if (::fstat(localFd_, &st) == 0 && st.st_size > 0) {
                totalSize_ = static_cast<int64_t>(st.st_size);
                g_api.gst_app_src_set_size(appsrc_, totalSize_);
            }
        } else {
            // Probe initial Content-Range / size via first burst cleanly on fetch thread,
            // or do a tiny fast synchronous check? Better: do an immediate initial 256 KiB
            // range probe or let first burst set size before pushing so qtdemux knows exact size!
            probeInitialSize();
            if (totalSize_ > 0) {
                g_api.gst_app_src_set_size(appsrc_, totalSize_);
            }
        }

        g_api.gst_app_src_set_stream_type(appsrc_, GST_APP_STREAM_TYPE_SEEKABLE);
        g_api.gst_app_src_set_max_bytes(appsrc_, 512 * 1024);

        GstAppSrcCallbacks cbs{};
        cbs.need_data = &BurstHttpSource::onNeedData;
        cbs.enough_data = &BurstHttpSource::onEnoughData;
        cbs.seek_data = &BurstHttpSource::onSeekData;
        g_api.gst_app_src_set_callbacks(appsrc_, &cbs, this, nullptr);

        running_.store(true);
        if (!isLocalFile_) {
            fetchThread_ = std::thread(&BurstHttpSource::fetchLoop, this);
        }
        pushThread_ = std::thread(&BurstHttpSource::pushLoop, this);
        return true;
    }

    void stop() {
        if (!running_.exchange(false))
            return;
        abortTransfer_.store(true);
        {
            std::lock_guard<std::mutex> lk(mu_);
            generation_++;
            needData_ = false;
        }
        cvFetch_.notify_all();
        cvPush_.notify_all();
        if (fetchThread_.joinable()) fetchThread_.join();
        if (pushThread_.joinable()) pushThread_.join();
        if (localFd_ >= 0) {
            ::close(localFd_);
            localFd_ = -1;
        }
        appsrc_ = nullptr;
    }

    std::string burstState() const {
        if (isLocalFile_) return "IDLE";
        std::lock_guard<std::mutex> lk(mu_);
        return burstState_;
    }

    int bufferPercent() const {
        std::lock_guard<std::mutex> lk(mu_);
        if (isLocalFile_) return 100;
        if (ringCap_ == 0) return 0;
        const size_t avail = ringEnd_ - ringReadPos_;
        return static_cast<int>(std::clamp<size_t>((avail * 100) / ringCap_, 0, 100));
    }

    double bufferSeconds() const {
        std::lock_guard<std::mutex> lk(mu_);
        if (isLocalFile_) return 0.0;
        const size_t avail = ringEnd_ - ringReadPos_;
        double rate = measuredBytesPerSec_ > 8000.0 ? measuredBytesPerSec_ : estBitrateBytesPerSec_;
        return rate > 1.0 ? static_cast<double>(avail) / rate : 0.0;
    }

    uint64_t totalBursts() const { return burstCount_.load(); }
    int64_t contentLength() const { return totalSize_; }
    bool hasFatalError(std::string &outMsg) const {
        std::lock_guard<std::mutex> lk(mu_);
        if (!fatalError_) return false;
        outMsg = fatalErrMsg_;
        return true;
    }
    void setWakeFd(int fd) { wakeFd_ = fd; }

private:
    struct WriteCtx {
        BurstHttpSource *self;
        uint64_t gen;
        bool aborted = false;
    };

    static size_t curlHeaderCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
        const size_t n = size * nmemb;
        auto *self = static_cast<BurstHttpSource *>(userdata);
        std::string line(ptr, n);
        std::string low = toLowerAscii(line);
        // Content-Range: bytes 0-65535/30846580
        if (low.rfind("content-range:", 0) == 0) {
            auto slash = line.find('/');
            if (slash != std::string::npos) {
                std::string tot = line.substr(slash + 1);
                char *end = nullptr;
                long long v = std::strtoll(tot.c_str(), &end, 10);
                if (end != tot.c_str() && v > 0) {
                    self->totalSize_ = static_cast<int64_t>(v);
                }
            }
        } else if (low.rfind("content-length:", 0) == 0 && self->totalSize_ <= 0 && !self->sentRangeHeader_) {
            std::string val = line.substr(15);
            char *end = nullptr;
            long long v = std::strtoll(val.c_str(), &end, 10);
            if (end != val.c_str() && v > 0) {
                self->totalSize_ = static_cast<int64_t>(v);
            }
        }
        return n;
    }

    static size_t curlWriteCb(char *ptr, size_t size, size_t nmemb, void *userdata) {
        const size_t n = size * nmemb;
        auto *ctx = static_cast<WriteCtx *>(userdata);
        auto *self = ctx->self;
        if (!self->running_.load() || self->abortTransfer_.load()) {
            ctx->aborted = true;
            return 0;
        }
        std::lock_guard<std::mutex> lk(self->mu_);
        if (ctx->gen != self->generation_) {
            ctx->aborted = true;
            return 0;
        }
        // Compact consumed bytes if needed
        if (self->ringReadPos_ > 0 && self->buf_.size() + n > self->ringCap_ + (512 * 1024)) {
            self->compactLocked();
        }
        const uint8_t *bytes = reinterpret_cast<const uint8_t *>(ptr);
        self->buf_.insert(self->buf_.end(), bytes, bytes + n);
        self->ringEnd_ = self->buf_.size();
        self->fetchOffset_ += n;
        self->cvPush_.notify_one();
        return n;
    }

    static int curlXferInfoCb(void *clientp, int64_t, int64_t, int64_t, int64_t) {
        auto *ctx = static_cast<WriteCtx *>(clientp);
        if (!ctx->self->running_.load() || ctx->self->abortTransfer_.load())
            return 1;
        if (ctx->gen != ctx->self->generation_.load())
            return 1;
        return 0;
    }

    void compactLocked() {
        if (ringReadPos_ == 0) return;
        // Keep up to 128 KiB behind read cursor for tiny backward demuxer seeks (e.g., MKV/MP4 headers)
        const size_t keepBack = std::min<size_t>(ringReadPos_, 128 * 1024);
        const size_t drop = ringReadPos_ - keepBack;
        if (drop > 0) {
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(drop));
            baseOffset_ += drop;
            ringReadPos_ -= drop;
            ringEnd_ = buf_.size();
        }
    }

    curl_slist *buildHeaderList() {
        curl_slist *list = nullptr;
        bool hasUa = false;
        for (const std::string &h : headers_) {
            if (h.empty()) continue;
            std::string low = toLowerAscii(h);
            if (low.rfind("range:", 0) == 0) continue; // we manage Range ourselves
            if (low.rfind("user-agent:", 0) == 0) hasUa = true;
            list = g_api.curl_slist_append(list, h.c_str());
        }
        if (!hasUa) {
            list = g_api.curl_slist_append(
                list, "User-Agent: Mozilla/5.0 (X11; Linux aarch64) DuoTube/3.0");
        }
        return list;
    }

    void probeInitialSize() {
        if (!g_api.hasCurl()) return;
        // Fetch first 256 KiB immediately as a fast Range burst so demuxer headers + Content-Range arrive instantly!
        CURL *curl = g_api.curl_easy_init();
        if (!curl) return;
        curl_slist *hdrs = buildHeaderList();
        WriteCtx ctx{this, generation_.load(), false};
        sentRangeHeader_ = true;
        running_.store(true);
        abortTransfer_.store(false);
        g_api.curl_easy_setopt(curl, kCurlOptUrl, url_.c_str());
        g_api.curl_easy_setopt(curl, kCurlOptFollowLocation, 1L);
        g_api.curl_easy_setopt(curl, kCurlOptNoSignal, 1L);
        g_api.curl_easy_setopt(curl, kCurlOptNoProgress, 0L);
        g_api.curl_easy_setopt(curl, kCurlOptConnectTimeout, 10L);
        g_api.curl_easy_setopt(curl, kCurlOptLowSpeedLimit, 1024L);
        g_api.curl_easy_setopt(curl, kCurlOptLowSpeedTime, 10L);
        g_api.curl_easy_setopt(curl, kCurlOptRange, "0-262143");
        g_api.curl_easy_setopt(curl, kCurlOptHttpHeader, hdrs);
        g_api.curl_easy_setopt(curl, kCurlOptWriteFunction, &BurstHttpSource::curlWriteCb);
        g_api.curl_easy_setopt(curl, kCurlOptWriteData, &ctx);
        g_api.curl_easy_setopt(curl, kCurlOptHeaderFunction, &BurstHttpSource::curlHeaderCb);
        g_api.curl_easy_setopt(curl, kCurlOptHeaderData, this);
        g_api.curl_easy_setopt(curl, kCurlOptXferInfoFunction, &BurstHttpSource::curlXferInfoCb);
        g_api.curl_easy_setopt(curl, kCurlOptXferInfoData, &ctx);
        int res = g_api.curl_easy_perform(curl);
        long httpCode = 0;
        g_api.curl_easy_getinfo(curl, kCurlInfoResponseCode, &httpCode);
        if (res == 0 && httpCode == 206) {
            rangeSupported_ = true;
            if (totalSize_ > 0 && static_cast<int64_t>(fetchOffset_) >= totalSize_) {
                fetchEof_ = true;
            }
        } else if (res == 0 && httpCode == 200) {
            rangeSupported_ = false;
            fetchEof_ = true;
        }
        if (hdrs) g_api.curl_slist_free_all(hdrs);
        g_api.curl_easy_cleanup(curl);
        running_.store(false);
    }

    void fetchLoop() {
        if (!g_api.hasCurl()) return;
        CURL *curl = g_api.curl_easy_init();
        if (!curl) return;

        while (running_.load()) {
            uint64_t curGen = 0;
            uint64_t startByte = 0;
            uint64_t wantBytes = 0;

            {
                std::unique_lock<std::mutex> lk(mu_);
                // RACE-TO-SLEEP HYSTERESIS:
                // Only wake and issue an HTTP Range burst when unread bytes <= lowWatermark (20%)
                // AND we haven't reached EOF! Otherwise HIBERNATE with ZERO socket activity!
                auto needsBurst = [&]() {
                    if (!running_.load()) return true;
                    if (fetchEof_) return false;
                    const size_t avail = ringEnd_ - ringReadPos_;
                    if (avail == 0) return true;
                    if (inBurstCycle_) return avail < highWatermark_;
                    return avail <= lowWatermark_;
                };

                if (!needsBurst()) {
                    burstState_ = fetchEof_ ? "HIBERNATING" : "HIBERNATING";
                    cvFetch_.wait(lk, needsBurst);
                }
                if (!running_.load()) break;

                compactLocked();
                const size_t avail = ringEnd_ - ringReadPos_;
                if (avail >= highWatermark_) {
                    inBurstCycle_ = false;
                    burstState_ = "HIBERNATING";
                    continue;
                }

                inBurstCycle_ = true;
                burstState_ = "BURSTING";
                curGen = generation_.load();
                startByte = fetchOffset_;
                wantBytes = highWatermark_ - avail;
                if (totalSize_ > 0) {
                    if (static_cast<int64_t>(startByte) >= totalSize_) {
                        fetchEof_ = true;
                        inBurstCycle_ = false;
                        burstState_ = "HIBERNATING";
                        cvPush_.notify_all();
                        continue;
                    }
                    uint64_t rem = static_cast<uint64_t>(totalSize_) - startByte;
                    if (wantBytes > rem) wantBytes = rem;
                }
            }

            if (wantBytes == 0) continue;

            // Execute ONE high-speed HTTP Range burst (e.g., 6-7.6 MiB in <1 s)
            abortTransfer_.store(false);
            g_api.curl_easy_reset(curl);
            curl_slist *hdrs = buildHeaderList();
            WriteCtx ctx{this, curGen, false};

            std::string rangeSpec = std::to_string(startByte) + "-" + std::to_string(startByte + wantBytes - 1);
            sentRangeHeader_ = true;

            g_api.curl_easy_setopt(curl, kCurlOptUrl, url_.c_str());
            g_api.curl_easy_setopt(curl, kCurlOptFollowLocation, 1L);
            g_api.curl_easy_setopt(curl, kCurlOptNoSignal, 1L);
            g_api.curl_easy_setopt(curl, kCurlOptNoProgress, 0L);
            g_api.curl_easy_setopt(curl, kCurlOptConnectTimeout, 10L);
            g_api.curl_easy_setopt(curl, kCurlOptLowSpeedLimit, 1024L);
            g_api.curl_easy_setopt(curl, kCurlOptLowSpeedTime, 12L);
            g_api.curl_easy_setopt(curl, kCurlOptRange, rangeSpec.c_str());
            g_api.curl_easy_setopt(curl, kCurlOptHttpHeader, hdrs);
            g_api.curl_easy_setopt(curl, kCurlOptWriteFunction, &BurstHttpSource::curlWriteCb);
            g_api.curl_easy_setopt(curl, kCurlOptWriteData, &ctx);
            g_api.curl_easy_setopt(curl, kCurlOptHeaderFunction, &BurstHttpSource::curlHeaderCb);
            g_api.curl_easy_setopt(curl, kCurlOptHeaderData, this);
            g_api.curl_easy_setopt(curl, kCurlOptXferInfoFunction, &BurstHttpSource::curlXferInfoCb);
            g_api.curl_easy_setopt(curl, kCurlOptXferInfoData, &ctx);

            int rc = g_api.curl_easy_perform(curl);
            long httpCode = 0;
            g_api.curl_easy_getinfo(curl, kCurlInfoResponseCode, &httpCode);
            if (hdrs) g_api.curl_slist_free_all(hdrs);

            if (!running_.load()) break;

            {
                std::unique_lock<std::mutex> lk(mu_);
                if (curGen != generation_.load()) {
                    // A seek invalidated this burst; loop immediately for new offset
                    continue;
                }
                if (rc == 0 && (httpCode == 206 || httpCode == 200)) {
                    consecutiveErrors_ = 0;
                    burstCount_.fetch_add(1);
                    if (httpCode == 200 ||
                        (totalSize_ > 0 && static_cast<int64_t>(fetchOffset_) >= totalSize_) ||
                        fetchOffset_ == startByte) {
                        fetchEof_ = true;
                    }
                    // Burst complete -> HIBERNATE until ring drains <= 20%!
                    inBurstCycle_ = false;
                    burstState_ = "HIBERNATING";
                    cvPush_.notify_all();
                } else if (httpCode == 416) {
                    consecutiveErrors_ = 0;
                    fetchEof_ = true;
                    inBurstCycle_ = false;
                    burstState_ = "HIBERNATING";
                    cvPush_.notify_all();
                } else if (rc != kCurlEAbortedByCallback) {
                    // Track consecutive failures so YouTube 403/throttle NEVER spins Burst-Fill <-> Burst-Sleep forever!
                    consecutiveErrors_++;
                    inBurstCycle_ = false;
                    burstState_ = "HIBERNATING";
                    const bool hardHttpDeny = (httpCode == 403 || httpCode == 404 || httpCode == 410);
                    if (hardHttpDeny || consecutiveErrors_ >= 3) {
                        fatalError_ = true;
                        fatalErrMsg_ = "HTTP stream burst failed (rc=" + std::to_string(rc) +
                                       ", http=" + std::to_string(httpCode) + ")";
                        fetchEof_ = true;
                        cvPush_.notify_all();
                        if (wakeFd_ >= 0) {
                            const char b = 'W';
                            ssize_t ignored = ::write(wakeFd_, &b, 1);
                            (void)ignored;
                        }
                        break;
                    }
                    cvPush_.notify_all();
                    lk.unlock();
                    std::this_thread::sleep_for(std::chrono::milliseconds(500));
                }
            }
        }

        g_api.curl_easy_cleanup(curl);
    }

    void pushLoop() {
        constexpr size_t kChunkSize = 65536;
        std::vector<uint8_t> tmp(kChunkSize);
        auto rateWinStart = std::chrono::steady_clock::now();
        uint64_t rateWinBytes = 0;

        while (running_.load()) {
            size_t toPush = 0;
            uint64_t chunkOffset = 0;
            uint64_t chunkGen = 0;
            bool sendEos = false;

            if (isLocalFile_) {
                {
                    std::unique_lock<std::mutex> lk(mu_);
                    cvPush_.wait(lk, [&]() { return !running_.load() || needData_; });
                    if (!running_.load()) break;
                    chunkOffset = localOffset_;
                    chunkGen = generation_.load();
                }
                ssize_t n = ::pread(localFd_, tmp.data(), kChunkSize, static_cast<off_t>(chunkOffset));
                if (!running_.load() || chunkGen != generation_.load())
                    continue;
                if (n > 0) {
                    toPush = static_cast<size_t>(n);
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        if (chunkGen != generation_.load())
                            continue;
                        if (localOffset_ == chunkOffset) localOffset_ += toPush;
                    }
                    if (appsrc_) {
                        GstBuffer *gbuf = g_api.gst_buffer_new_allocate(nullptr, toPush, nullptr);
                        if (gbuf) {
                            g_api.gst_buffer_fill(gbuf, 0, tmp.data(), toPush);
                            gbuf->offset = chunkOffset;
                            gbuf->offset_end = chunkOffset + toPush;
                            g_api.gst_app_src_push_buffer(appsrc_, gbuf);
                        }
                    }
                } else {
                    if (appsrc_) g_api.gst_app_src_end_of_stream(appsrc_);
                    std::unique_lock<std::mutex> lk(mu_);
                    needData_ = false;
                    cvPush_.wait(lk, [&]() { return !running_.load() || needData_; });
                }
                continue;
            }

            // Wait for data or EOF
            {
                std::unique_lock<std::mutex> lk(mu_);
                cvPush_.wait(lk, [&]() {
                    if (!running_.load()) return true;
                    if (!needData_) return false;
                    return (ringEnd_ > ringReadPos_) || fetchEof_;
                });
                if (!running_.load()) break;
            }

            // NEVER hold any mutex across gst_app_src_push_buffer() / end_of_stream():
            // GStreamer invokes onSeekData() from its streaming/main thread while holding
            // appsrc internal locks, so holding a lock here would AB-BA deadlock with seek!
            {
                std::lock_guard<std::mutex> lk(mu_);
                if (!running_.load() || !needData_) continue;
                const size_t avail = ringEnd_ - ringReadPos_;
                if (avail > 0) {
                    toPush = std::min(avail, kChunkSize);
                    std::memcpy(tmp.data(), buf_.data() + ringReadPos_, toPush);
                    chunkOffset = baseOffset_ + ringReadPos_;
                    chunkGen = generation_.load();
                    ringReadPos_ += toPush;
                    const size_t rem = ringEnd_ - ringReadPos_;
                    if (rem <= lowWatermark_ && !fetchEof_) {
                        cvFetch_.notify_one();
                    }
                } else if (fetchEof_) {
                    sendEos = true;
                    needData_ = false;
                }
            }

            if (sendEos && appsrc_) {
                g_api.gst_app_src_end_of_stream(appsrc_);
            } else if (toPush > 0 && appsrc_ && chunkGen == generation_.load()) {
                GstBuffer *gbuf = g_api.gst_buffer_new_allocate(nullptr, toPush, nullptr);
                if (gbuf) {
                    g_api.gst_buffer_fill(gbuf, 0, tmp.data(), toPush);
                    gbuf->offset = chunkOffset;
                    gbuf->offset_end = chunkOffset + toPush;
                    g_api.gst_app_src_push_buffer(appsrc_, gbuf);
                }
            }

            if (sendEos) {
                std::unique_lock<std::mutex> lk(mu_);
                cvPush_.wait(lk, [&]() { return !running_.load() || needData_; });
                continue;
            }

            if (toPush > 0) {
                rateWinBytes += toPush;
                auto now = std::chrono::steady_clock::now();
                double dt = std::chrono::duration<double>(now - rateWinStart).count();
                if (dt >= 2.0) {
                    std::lock_guard<std::mutex> lk(mu_);
                    double inst = static_cast<double>(rateWinBytes) / dt;
                    measuredBytesPerSec_ = measuredBytesPerSec_ > 0.0
                                               ? (measuredBytesPerSec_ * 0.7 + inst * 0.3)
                                               : inst;
                    rateWinStart = now;
                    rateWinBytes = 0;
                }
            }
        }
    }

    static void onNeedData(GstAppSrc *, guint, gpointer user_data) {
        auto *self = static_cast<BurstHttpSource *>(user_data);
        {
            std::lock_guard<std::mutex> lk(self->mu_);
            self->needData_ = true;
            if (!self->isLocalFile_ && (self->ringEnd_ - self->ringReadPos_) <= self->lowWatermark_ && !self->fetchEof_) {
                self->cvFetch_.notify_one();
            }
        }
        self->cvPush_.notify_one();
    }

    static void onEnoughData(GstAppSrc *, gpointer user_data) {
        auto *self = static_cast<BurstHttpSource *>(user_data);
        std::lock_guard<std::mutex> lk(self->mu_);
        self->needData_ = false;
    }

    static gboolean onSeekData(GstAppSrc *, guint64 offset, gpointer user_data) {
        auto *self = static_cast<BurstHttpSource *>(user_data);
        if (self->isLocalFile_) {
            std::lock_guard<std::mutex> lk(self->mu_);
            self->generation_.fetch_add(1);
            self->localOffset_ = offset;
            self->needData_ = true;
            self->cvPush_.notify_one();
            return 1;
        }
        std::lock_guard<std::mutex> lk(self->mu_);
        // Zero-network cache hit if offset is already inside our ring buffer!
        if (offset >= self->baseOffset_ && offset <= self->baseOffset_ + self->ringEnd_) {
            self->ringReadPos_ = static_cast<size_t>(offset - self->baseOffset_);
            self->needData_ = true;
            if ((self->ringEnd_ - self->ringReadPos_) <= self->lowWatermark_ && !self->fetchEof_) {
                self->cvFetch_.notify_one();
            }
            self->cvPush_.notify_one();
            return 1;
        }
        // Cache miss -> abort any in-flight burst and start fresh Range burst at requested offset
        self->generation_.fetch_add(1);
        self->abortTransfer_.store(true);
        self->buf_.clear();
        self->baseOffset_ = offset;
        self->ringReadPos_ = 0;
        self->ringEnd_ = 0;
        self->fetchOffset_ = offset;
        self->fetchEof_ = false;
        self->inBurstCycle_ = true;
        self->needData_ = true;
        self->cvFetch_.notify_one();
        self->cvPush_.notify_one();
        return 1;
    }

    std::string url_;
    std::vector<std::string> headers_;
    bool isLocalFile_ = false;
    std::string localPath_;
    int localFd_ = -1;
    uint64_t localOffset_ = 0;

    size_t ringCap_;
    size_t lowWatermark_;
    size_t highWatermark_;
    double estBitrateBytesPerSec_;

    GstAppSrc *appsrc_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> abortTransfer_{false};
    std::atomic<uint64_t> generation_{1};
    std::atomic<uint64_t> burstCount_{0};

    mutable std::mutex mu_;
    std::condition_variable cvFetch_;
    std::condition_variable cvPush_;
    std::vector<uint8_t> buf_;
    uint64_t baseOffset_ = 0;
    size_t ringReadPos_ = 0;
    size_t ringEnd_ = 0;
    uint64_t fetchOffset_ = 0;
    int64_t totalSize_ = -1;
    bool sentRangeHeader_ = false;
    bool rangeSupported_ = true;
    bool fetchEof_ = false;
    bool inBurstCycle_ = false;
    bool needData_ = false;
    int consecutiveErrors_ = 0;
    bool fatalError_ = false;
    std::string fatalErrMsg_;
    int wakeFd_ = -1;
    std::string burstState_ = "IDLE";
    double measuredBytesPerSec_ = 0.0;

    std::thread fetchThread_;
    std::thread pushThread_;
};

// ============================================================================
// Optimization #5B: Static-Frame Deduplication / Skip-Frame Gating Tracker
// ============================================================================
struct StaticFrameGate {
    size_t thresholdBytes = 256;
    std::atomic<int64_t> skippedCount{0};
    std::atomic<int64_t> totalFrames{0};

    std::mutex mu;
    std::array<uint64_t, 64> skipPtsRing{};
    size_t ringIdx = 0;
    uint64_t lastCommittedMonotonicNs = 0;

    void reset() {
        skippedCount.store(0);
        totalFrames.store(0);
        std::lock_guard<std::mutex> lk(mu);
        skipPtsRing.fill(kGstClockTimeNone);
        ringIdx = 0;
        lastCommittedMonotonicNs = 0;
    }

    void recordEncodedPacket(uint64_t pts, size_t sizeBytes, uint32_t flags) {
        if (pts == kGstClockTimeNone) return;
        const bool isDelta = (flags & kGstBufferFlagDeltaUnit) != 0;
        if (isDelta && sizeBytes > 0 && sizeBytes <= thresholdBytes) {
            std::lock_guard<std::mutex> lk(mu);
            skipPtsRing[ringIdx] = pts;
            ringIdx = (ringIdx + 1) % skipPtsRing.size();
        }
    }

    bool shouldDropDecodedFrame(uint64_t pts) {
        totalFrames.fetch_add(1);
        const uint64_t nowNs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
        if (pts == kGstClockTimeNone) {
            std::lock_guard<std::mutex> lk(mu);
            lastCommittedMonotonicNs = nowNs;
            return false;
        }
        std::lock_guard<std::mutex> lk(mu);
        bool matched = false;
        for (uint64_t &entry : skipPtsRing) {
            if (entry == pts) {
                matched = true;
                entry = kGstClockTimeNone;
                break;
            }
        }
        // Always commit at least 1 heartbeat frame per second so KWin & sync stay rock-solid
        if (matched && lastCommittedMonotonicNs != 0 && (nowNs - lastCommittedMonotonicNs) < 1000000000ULL) {
            skippedCount.fetch_add(1);
            return true;
        }
        lastCommittedMonotonicNs = nowNs;
        return false;
    }
};

// ============================================================================
// Core Hardware Playback Engine (GStreamer Venus DMABUF + Native 48 kHz Opus)
// ============================================================================
struct LoadParams {
    std::string videoUrl;
    std::string audioUrl;
    std::vector<std::string> headers;
    double startSec = 0.0;
    bool paused = false;
    double volume = 0.9;
    double speed = 1.0;
    bool audioOnly = false;
    std::string videoCodec;
    std::string audioCodec;
    int width = 0;
    int height = 0;
    double fps = 0.0;
};

struct SinkRuntimeConfig {
    std::string socketPath;
    bool pinLittle = true;
    uint32_t uclampMax = 512;
    size_t staticSkipBytes = 256;
    size_t videoBurstBytes = 2 * 1024 * 1024;
    size_t audioBurstBytes = 1 * 1024 * 1024;
};

class HardwarePipeline {
public:
    explicit HardwarePipeline(const SinkRuntimeConfig &cfg, int wakePipeWriteFd)
        : cfg_(cfg), wakeFd_(wakePipeWriteFd) {
        staticGate_.thresholdBytes = cfg_.staticSkipBytes;
    }

    ~HardwarePipeline() {
        stop();
    }

    bool load(const LoadParams &p, std::string &errCode, std::string &errMsg) {
        stop();

        const std::string vcLow = toLowerAscii(p.videoCodec);
        if (!p.audioOnly && !p.videoUrl.empty() &&
            (vcLow.find("av01") != std::string::npos || vcLow.find("av1") != std::string::npos)) {
            errCode = "UNSUPPORTED_CODEC";
            errMsg = "AV1 is not supported by Qualcomm Venus AR50 hardware decoder";
            return false;
        }

        currentLoad_ = p;
        volume_ = std::clamp(p.volume > 1.0 ? p.volume / 100.0 : p.volume, 0.0, 1.0);
        speed_ = std::clamp(p.speed, 0.25, 2.0);
        paused_ = p.paused;
        videoEnabled_ = !p.audioOnly && !p.videoUrl.empty();
        pendingStartSec_ = std::max(0.0, p.startSec);
        initialSeekDone_ = (pendingStartSec_ < 0.25);
        awaitingPostSeekPlay_ = false;
        eofSignaled_ = false;
        errorSignaled_ = false;
        droppedFrames_.store(0);
        staticGate_.reset();

        {
            std::lock_guard<std::mutex> lk(metaMu_);
            width_ = p.width;
            height_ = p.height;
            fps_ = p.fps;
            codec_ = videoEnabled_ ? normalizeCodecName(p.videoCodec) : "audio";
            hwdec_.clear();
            drmFormat_ = videoEnabled_ ? "NV12" : "";
            unsupportedCodecDetected_.store(false);
        }

        pipeline_ = g_api.gst_pipeline_new("duotube-sink-pipeline");
        if (!pipeline_) {
            errCode = "PIPELINE_ERROR";
            errMsg = "Failed to create GStreamer pipeline";
            return false;
        }

        bus_ = g_api.gst_element_get_bus(pipeline_);
        if (bus_) {
            g_api.gst_bus_set_sync_handler(bus_, &HardwarePipeline::onBusSync, this, nullptr);
        }

        bool hasVideoBranch = false;
        bool hasAudioBranch = false;

        if (videoEnabled_) {
            if (!buildStreamBranch(p.videoUrl, p.headers, true, p.audioUrl.empty(), p.videoCodec, p.audioCodec, errMsg)) {
                errCode = "LOAD_FAILED";
                stop();
                return false;
            }
            hasVideoBranch = true;
            if (p.audioUrl.empty())
                hasAudioBranch = true; // muxed stream may provide audio pad on same demuxer
        }

        const std::string effectiveAudioUrl = !p.audioUrl.empty()
                                                  ? p.audioUrl
                                                  : (p.audioOnly ? p.videoUrl : std::string{});
        if (!effectiveAudioUrl.empty()) {
            if (!buildStreamBranch(effectiveAudioUrl, p.headers, false, true, "", p.audioCodec, errMsg)) {
                errCode = "LOAD_FAILED";
                stop();
                return false;
            }
            hasAudioBranch = true;
        }

        if (!hasVideoBranch && !hasAudioBranch) {
            errCode = "LOAD_FAILED";
            errMsg = "No playable video or audio URL provided";
            stop();
            return false;
        }

        // Start in PAUSED if startPaused or initial seek pending, otherwise PLAYING
        GstState target = (paused_ || !initialSeekDone_) ? GST_STATE_PAUSED : GST_STATE_PLAYING;
        GstStateChangeReturn ret = g_api.gst_element_set_state(pipeline_, target);
        if (ret == GST_STATE_CHANGE_FAILURE) {
            errCode = "PIPELINE_ERROR";
            errMsg = "GStreamer failed to start pipeline";
            stop();
            return false;
        }

        active_ = true;
        return true;
    }

    void stop() {
        active_ = false;
        if (videoSrc_) videoSrc_->stop();
        if (audioSrc_) audioSrc_->stop();
        if (pipeline_) {
            if (bus_) {
                g_api.gst_bus_set_sync_handler(bus_, nullptr, nullptr, nullptr);
                g_api.gst_object_unref(bus_);
                bus_ = nullptr;
            }
            g_api.gst_element_set_state(pipeline_, GST_STATE_NULL);
            g_api.gst_object_unref(pipeline_);
            pipeline_ = nullptr;
        }
        videoSrc_.reset();
        audioSrc_.reset();
        demuxContexts_.clear();
        volumeEl_ = nullptr;
        vDecEl_ = nullptr;
        waylandsinkEl_ = nullptr;
        videoPadLinked_ = false;
        audioPadLinked_ = false;
        ::malloc_trim(0);
    }

    void setPaused(bool paused) {
        if (!active_ || !pipeline_) return;
        paused_ = paused;
        g_api.gst_element_set_state(pipeline_, paused_ ? GST_STATE_PAUSED : GST_STATE_PLAYING);
    }

    void togglePause() {
        setPaused(!paused_);
    }

    void seekAbsolute(double sec) {
        if (!active_ || !pipeline_) return;
        const double target = std::max(0.0, sec);
        const gint64 ns = static_cast<gint64>(target * static_cast<double>(kGstSecond));

        // Workaround for Qualcomm Venus AR50 v4l2vp9dec V4L2 flush quirk:
        // After FLUSH_START/FLUSH_STOP, Venus VP9 capture DQBUF can stall unless v4l2vp9dec
        // re-opens /dev/video1 cleanly via READY -> parent state sync.
        bool isVp9 = false;
        {
            std::lock_guard<std::mutex> lk(metaMu_);
            isVp9 = (codec_ == "vp9");
        }
        if (isVp9 && vDecEl_) {
            const bool wasPlaying = !paused_;
            g_api.gst_element_set_state(pipeline_, GST_STATE_PAUSED);
            g_api.gst_element_get_state(pipeline_, nullptr, nullptr, kGstSecond / 5);

            // Unblock v_dec:src from waylandsink wait_preroll() BEFORE taking v4l2vp9dec
            // to READY (otherwise v_dec pad deactivation deadlocks on srcpad STREAM_LOCK!).
            GstPad *wlSinkPad = waylandsinkEl_
                                    ? g_api.gst_element_get_static_pad(waylandsinkEl_, "sink")
                                    : nullptr;
            if (wlSinkPad) {
                g_api.gst_pad_send_event(wlSinkPad, g_api.gst_event_new_flush_start());
            }
            // Reset v4l2vp9dec cleanly BEFORE the seek so /dev/video1 restarts fresh on the
            // seeked VP9 keyframe instead of hitting Qualcomm Venus VP9 post-flush capture stall!
            g_api.gst_element_set_state(vDecEl_, GST_STATE_READY);
            if (wlSinkPad) {
                g_api.gst_pad_send_event(wlSinkPad, g_api.gst_event_new_flush_stop(1));
                g_api.gst_object_unref(wlSinkPad);
            }
            g_api.gst_element_set_state(vDecEl_, GST_STATE_PAUSED);

            const GstSeekFlags flags = static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT);
            if (std::abs(speed_ - 1.0) > 0.01) {
                g_api.gst_element_seek(
                    pipeline_, speed_, GST_FORMAT_TIME, flags,
                    GST_SEEK_TYPE_SET, ns, GST_SEEK_TYPE_NONE, -1);
            } else {
                g_api.gst_element_seek_simple(pipeline_, GST_FORMAT_TIME, flags, ns);
            }
            if (wasPlaying) {
                g_api.gst_element_set_state(pipeline_, GST_STATE_PLAYING);
            }
            return;
        }

        const GstSeekFlags flags = static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT);
        if (std::abs(speed_ - 1.0) > 0.01) {
            g_api.gst_element_seek(
                pipeline_, speed_, GST_FORMAT_TIME, flags,
                GST_SEEK_TYPE_SET, ns, GST_SEEK_TYPE_NONE, -1);
        } else {
            g_api.gst_element_seek_simple(pipeline_, GST_FORMAT_TIME, flags, ns);
        }
    }

    void seekRelative(double deltaSec) {
        if (!active_ || !pipeline_) return;
        double cur = queryPositionSec();
        double dur = queryDurationSec();
        double target = std::max(0.0, cur + deltaSec);
        if (dur > 0.5) target = std::min(target, dur);
        seekAbsolute(target);
    }

    void setVolume(double v) {
        volume_ = std::clamp(v > 1.0 ? v / 100.0 : v, 0.0, 1.0);
        if (volumeEl_) {
            g_api.g_object_set(volumeEl_, "volume", volume_, static_cast<void *>(nullptr));
        }
    }

    void setSpeed(double s) {
        speed_ = std::clamp(s, 0.25, 2.0);
        if (!active_ || !pipeline_) return;
        double cur = queryPositionSec();
        const gint64 ns = static_cast<gint64>(std::max(0.0, cur) * static_cast<double>(kGstSecond));
        g_api.gst_element_seek(
            pipeline_, speed_, GST_FORMAT_TIME,
            static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_ACCURATE),
            GST_SEEK_TYPE_SET, ns, GST_SEEK_TYPE_NONE, -1);
    }

    bool setVideoEnabled(bool enabled, std::string &errCode, std::string &errMsg) {
        if (!active_) {
            videoEnabled_ = enabled;
            return true;
        }
        if (enabled == videoEnabled_) return true;
        LoadParams next = currentLoad_;
        next.startSec = queryPositionSec();
        next.paused = paused_;
        next.volume = volume_;
        next.speed = speed_;
        next.audioOnly = !enabled;
        return load(next, errCode, errMsg);
    }

    struct BusEvent {
        bool eos = false;
        bool error = false;
        std::string errCode;
        std::string errMsg;
        bool stateChanged = false;
    };

    BusEvent pollBus() {
        BusEvent ev;
        if (!bus_ || !pipeline_) return ev;

        if (unsupportedCodecDetected_.exchange(false)) {
            ev.error = true;
            ev.errCode = "UNSUPPORTED_CODEC";
            ev.errMsg = "AV1 stream unsupported by Qualcomm Venus AR50 hardware";
            errorSignaled_ = true;
            return ev;
        }
        std::string netErr;
        if (!errorSignaled_ &&
            ((videoSrc_ && videoSrc_->hasFatalError(netErr)) ||
             (audioSrc_ && audioSrc_->hasFatalError(netErr)))) {
            errorSignaled_ = true;
            ev.error = true;
            ev.errCode = "NETWORK_ERROR";
            ev.errMsg = netErr;
            return ev;
        }

        while (GstMessage *msg = g_api.gst_bus_pop(bus_)) {
            const uint32_t mtype = msg->type;
            if (mtype == GST_MESSAGE_EOS) {
                if (!eofSignaled_) {
                    eofSignaled_ = true;
                    ev.eos = true;
                }
            } else if (mtype == GST_MESSAGE_ERROR) {
                GError *gerr = nullptr;
                char *dbg = nullptr;
                g_api.gst_message_parse_error(msg, &gerr, &dbg);
                if (!errorSignaled_) {
                    errorSignaled_ = true;
                    ev.error = true;
                    ev.errCode = "PIPELINE_ERROR";
                    ev.errMsg = (gerr && gerr->message) ? gerr->message : "GStreamer pipeline error";
                }
                if (gerr) g_api.g_error_free(gerr);
                if (dbg) g_api.g_free(dbg);
            } else if (mtype == GST_MESSAGE_ASYNC_DONE) {
                if (!initialSeekDone_) {
                    initialSeekDone_ = true;
                    if (pendingStartSec_ >= 0.25) {
                        seekAbsolute(pendingStartSec_);
                        // Wait for the post-seek ASYNC_DONE before transitioning to PLAYING!
                        awaitingPostSeekPlay_ = !paused_;
                    } else if (!paused_) {
                        g_api.gst_element_set_state(pipeline_, GST_STATE_PLAYING);
                    }
                } else if (awaitingPostSeekPlay_) {
                    awaitingPostSeekPlay_ = false;
                    if (!paused_) {
                        g_api.gst_element_set_state(pipeline_, GST_STATE_PLAYING);
                    }
                }
                refreshVideoCaps();
                ev.stateChanged = true;
            } else if (mtype == GST_MESSAGE_QOS) {
                if (g_api.gst_message_parse_qos_stats) {
                    GstFormat fmt = GST_FORMAT_TIME;
                    uint64_t processed = 0;
                    uint64_t dropped = 0;
                    g_api.gst_message_parse_qos_stats(msg, &fmt, &processed, &dropped);
                    if (dropped > 0) {
                        droppedFrames_.store(static_cast<int64_t>(dropped));
                    }
                }
            }
            g_api.gst_mini_object_unref(&msg->mini_object);
        }
        return ev;
    }

    double queryPositionSec() const {
        if (!active_ || !pipeline_) return 0.0;
        gint64 posNs = 0;
        if (g_api.gst_element_query_position(pipeline_, GST_FORMAT_TIME, &posNs) && posNs >= 0) {
            return static_cast<double>(posNs) / static_cast<double>(kGstSecond);
        }
        return pendingStartSec_;
    }

    double queryDurationSec() const {
        if (!active_ || !pipeline_) return 0.0;
        gint64 durNs = 0;
        if (g_api.gst_element_query_duration(pipeline_, GST_FORMAT_TIME, &durNs) && durNs > 0) {
            return static_cast<double>(durNs) / static_cast<double>(kGstSecond);
        }
        return 0.0;
    }

    std::string serializeStateJson(bool littleOnly) {
        refreshVideoCaps();
        const double pos = queryPositionSec();
        const double dur = queryDurationSec();

        std::string codec;
        std::string hwdec;
        std::string drmFmt;
        int w = 0, h = 0;
        double fps = 0.0;
        {
            std::lock_guard<std::mutex> lk(metaMu_);
            codec = codec_;
            hwdec = hwdec_;
            drmFmt = drmFormat_;
            w = width_;
            h = height_;
            fps = fps_;
        }

        BurstHttpSource *primarySrc = videoSrc_ ? videoSrc_.get() : audioSrc_.get();
        std::string bState = primarySrc ? primarySrc->burstState() : "IDLE";
        double bufSec = primarySrc ? primarySrc->bufferSeconds() : 0.0;
        int bufPct = primarySrc ? primarySrc->bufferPercent() : 0;

        std::ostringstream os;
        os << std::fixed << std::setprecision(2);
        os << "{\"event\":\"STATE\""
           << ",\"playing\":" << ((active_ && !paused_) ? "true" : "false")
           << ",\"paused\":" << (paused_ ? "true" : "false")
           << ",\"pos\":" << pos
           << ",\"dur\":" << dur
           << ",\"volume\":" << volume_
           << ",\"speed\":" << speed_
           << ",\"videoEnabled\":" << (videoEnabled_ ? "true" : "false")
           << ",\"codec\":\"" << jsonEscape(codec) << "\""
           << ",\"hwdec\":\"" << jsonEscape(hwdec) << "\""
           << ",\"drmFormat\":\"" << jsonEscape(drmFmt) << "\""
           << ",\"width\":" << w
           << ",\"height\":" << h
           << ",\"fps\":" << fps
           << ",\"dropped\":" << droppedFrames_.load()
           << ",\"staticSkipped\":" << staticGate_.skippedCount.load()
           << ",\"burstState\":\"" << jsonEscape(bState) << "\""
           << ",\"bufferSec\":" << bufSec
           << ",\"bufferPct\":" << bufPct
           << ",\"littleOnly\":" << (littleOnly ? "true" : "false")
           << "}";
        return os.str();
    }

    bool isActive() const { return active_; }
    bool isPaused() const { return paused_; }

private:
    struct DemuxContext {
        HardwarePipeline *self;
        bool allowVideo;
        bool allowAudio;
    };

    static std::string normalizeCodecName(const std::string &hint) {
        const std::string c = toLowerAscii(hint);
        if (c.find("vp9") != std::string::npos || c.find("vp09") != std::string::npos) return "vp9";
        if (c.find("h264") != std::string::npos || c.find("avc") != std::string::npos) return "h264";
        if (c.find("h265") != std::string::npos || c.find("hevc") != std::string::npos || c.find("hvc1") != std::string::npos) return "h265";
        if (c.find("opus") != std::string::npos) return "opus";
        return c.empty() ? "vp9" : c;
    }

    static bool looksLikeWebm(const std::string &url, const std::string &codecHint) {
        const std::string c = toLowerAscii(codecHint);
        if (c.find("vp9") != std::string::npos || c.find("vp09") != std::string::npos ||
            c.find("vp8") != std::string::npos || c.find("opus") != std::string::npos) {
            return true;
        }
        if (c.find("avc") != std::string::npos || c.find("h264") != std::string::npos ||
            c.find("mp4a") != std::string::npos || c.find("aac") != std::string::npos ||
            c.find("hevc") != std::string::npos || c.find("h265") != std::string::npos) {
            return false;
        }
        const std::string u = toLowerAscii(url);
        if (u.find("webm") != std::string::npos || u.find("matroska") != std::string::npos ||
            u.find(".mkv") != std::string::npos) {
            return true;
        }
        if (u.find("mp4") != std::string::npos || u.find(".m4a") != std::string::npos) {
            return false;
        }
        return true; // Default YouTube modern DASH (VP9 / Opus) is WebM
    }

    bool buildStreamBranch(const std::string &url,
                           const std::vector<std::string> &headers,
                           bool allowVideo,
                           bool allowAudio,
                           const std::string &videoCodecHint,
                           const std::string &audioCodecHint,
                           std::string &errMsg) {
        const bool isVideoBranch = allowVideo;
        const std::string tag = isVideoBranch ? "v" : "a";

        GstElement *appsrcEl = g_api.gst_element_factory_make("appsrc", (tag + "_appsrc").c_str());
        const bool useMkv = looksLikeWebm(url, isVideoBranch ? videoCodecHint : audioCodecHint);
        GstElement *demux = g_api.gst_element_factory_make(
            useMkv ? "matroskademux" : "qtdemux",
            (tag + "_demux").c_str());

        if (!appsrcEl || !demux) {
            errMsg = "Missing required GStreamer demuxer/appsrc element";
            return false;
        }

        g_api.g_object_set(appsrcEl, "format", static_cast<int>(GST_FORMAT_BYTES),
                           "is-live", 0, "block", 0, static_cast<void *>(nullptr));

        g_api.gst_bin_add(reinterpret_cast<GstBin *>(pipeline_), appsrcEl);
        g_api.gst_bin_add(reinterpret_cast<GstBin *>(pipeline_), demux);
        if (!g_api.gst_element_link(appsrcEl, demux)) {
            errMsg = "Failed to link appsrc to demuxer";
            return false;
        }

        auto *ctx = new DemuxContext{this, allowVideo, allowAudio};
        demuxContexts_.emplace_back(ctx);
        gpointer cbPtr = nullptr;
        auto cbFn = &HardwarePipeline::onDemuxPadAdded;
        std::memcpy(&cbPtr, &cbFn, sizeof(cbPtr));
        g_api.g_signal_connect_data(demux, "pad-added", cbPtr, ctx, nullptr, 0);

        const size_t ringBytes = isVideoBranch ? cfg_.videoBurstBytes : cfg_.audioBurstBytes;
        const double estBitrate = isVideoBranch ? 2000000.0 : 128000.0;
        auto src = std::make_unique<BurstHttpSource>(url, headers, ringBytes, estBitrate);
        src->setWakeFd(wakeFd_);
        if (!src->attachAndStart(reinterpret_cast<GstAppSrc *>(appsrcEl))) {
            errMsg = "Failed to initialize BurstHttpSource for " + tag;
            return false;
        }
        if (isVideoBranch)
            videoSrc_ = std::move(src);
        else
            audioSrc_ = std::move(src);

        return true;
    }

    static void onDemuxPadAdded(GstElement *, GstPad *newPad, gpointer userData) {
        auto *ctx = static_cast<DemuxContext *>(userData);
        if (!ctx || !ctx->self) return;
        ctx->self->handleDemuxPadAdded(newPad, ctx->allowVideo, ctx->allowAudio);
    }

    void handleDemuxPadAdded(GstPad *newPad, bool allowVideo, bool allowAudio) {
        GstCaps *caps = g_api.gst_pad_get_current_caps(newPad);
        if (!caps) caps = g_api.gst_pad_query_caps(newPad, nullptr);
        if (!caps) return;

        GstStructure *st = g_api.gst_caps_get_structure(caps, 0);
        const char *media = st ? g_api.gst_structure_get_name(st) : nullptr;
        std::string mediaType = media ? media : "";
        g_api.gst_mini_object_unref(reinterpret_cast<GstMiniObject *>(caps));

        if (allowVideo && !videoPadLinked_ && mediaType.rfind("video/", 0) == 0) {
            linkVideoChain(newPad, mediaType);
        } else if (allowAudio && !audioPadLinked_ && mediaType.rfind("audio/", 0) == 0) {
            linkAudioChain(newPad, mediaType);
        }
    }

    void linkVideoChain(GstPad *demuxPad, const std::string &mediaType) {
        if (mediaType == "video/x-av1") {
            unsupportedCodecDetected_.store(true);
            notifyWake();
            return;
        }

        const char *parserName = nullptr;
        const char *decName = nullptr;
        std::string codecShort;
        if (mediaType == "video/x-vp9") {
            parserName = "vp9parse";
            decName = "v4l2vp9dec";
            codecShort = "vp9";
        } else if (mediaType == "video/x-h264") {
            parserName = "h264parse";
            decName = "v4l2h264dec";
            codecShort = "h264";
        } else if (mediaType == "video/x-h265") {
            parserName = "h265parse";
            decName = "v4l2h265dec";
            codecShort = "h265";
        } else {
            unsupportedCodecDetected_.store(true);
            notifyWake();
            return;
        }

        GstElement *parser = g_api.gst_element_factory_make(parserName, "v_parse");
        GstElement *vq = g_api.gst_element_factory_make("queue", "v_queue");
        GstElement *dec = g_api.gst_element_factory_make(decName, "v_dec");
        GstElement *sink = g_api.gst_element_factory_make("waylandsink", "v_sink");
        if (!parser || !vq || !dec || !sink) {
            return;
        }

        // Small bounded queue between parser and Venus decoder (burst buffering lives in BurstHttpSource!)
        g_api.g_object_set(vq, "max-size-buffers", static_cast<guint>(32),
                           "max-size-bytes", static_cast<guint>(0),
                           "max-size-time", static_cast<guint64>(0),
                           static_cast<void *>(nullptr));

        // Optimization #1: True Zero-Copy Venus DMABUF export (capture-io-mode = 4 = GST_V4L2_IO_DMABUF)
        g_api.g_object_set(dec, "capture-io-mode", static_cast<gint>(4), static_cast<void *>(nullptr));

        // Fullscreen borderless Wayland surface (routed to DSI-1 via [duotube-sink-top] KWin rule).
        // Must set fullscreen=1 on waylandsink so xdg_toplevel_set_fullscreen scales the 1920x1080
        // DMABUF cleanly to DSI-1's 1200x675@1.6x logical viewport with ZERO DP-1 spill!
        // enable-last-sample=false avoids pinning an extra 1080p DMABUF frame in memory.
        g_api.g_object_set(sink,
                           "fullscreen", static_cast<gboolean>(1),
                           "sync", static_cast<gboolean>(1),
                           "enable-last-sample", static_cast<gboolean>(0),
                           static_cast<void *>(nullptr));

        g_api.gst_bin_add(reinterpret_cast<GstBin *>(pipeline_), parser);
        g_api.gst_bin_add(reinterpret_cast<GstBin *>(pipeline_), vq);
        g_api.gst_bin_add(reinterpret_cast<GstBin *>(pipeline_), dec);
        g_api.gst_bin_add(reinterpret_cast<GstBin *>(pipeline_), sink);

        if (!g_api.gst_element_link(parser, vq) ||
            !g_api.gst_element_link(vq, dec) ||
            !g_api.gst_element_link(dec, sink)) {
            return;
        }

        // Optimization #5B: Attach lightweight Static-Frame Deduplication probes
        if (GstPad *parseSrc = g_api.gst_element_get_static_pad(parser, "src")) {
            g_api.gst_pad_add_probe(parseSrc, GST_PAD_PROBE_TYPE_BUFFER,
                                    &HardwarePipeline::onEncodedVideoProbe, this, nullptr);
            g_api.gst_object_unref(parseSrc);
        }
        if (GstPad *sinkPad = g_api.gst_element_get_static_pad(sink, "sink")) {
            g_api.gst_pad_add_probe(sinkPad, GST_PAD_PROBE_TYPE_BUFFER,
                                    &HardwarePipeline::onDecodedVideoProbe, this, nullptr);
            g_api.gst_object_unref(sinkPad);
        }

        g_api.gst_element_sync_state_with_parent(sink);
        g_api.gst_element_sync_state_with_parent(dec);
        g_api.gst_element_sync_state_with_parent(vq);
        g_api.gst_element_sync_state_with_parent(parser);

        if (GstPad *parseSink = g_api.gst_element_get_static_pad(parser, "sink")) {
            if (!g_api.gst_pad_is_linked(parseSink)) {
                if (g_api.gst_pad_link(demuxPad, parseSink) == 0) {
                    videoPadLinked_ = true;
                    vDecEl_ = dec;
                    waylandsinkEl_ = sink;
                    std::lock_guard<std::mutex> lk(metaMu_);
                    codec_ = codecShort;
                    hwdec_ = std::string(decName) + "+dmabuf";
                }
            }
            g_api.gst_object_unref(parseSink);
        }
    }

    void linkAudioChain(GstPad *demuxPad, const std::string &mediaType) {
        const bool isOpus = (mediaType == "audio/x-opus");
        GstElement *parser = g_api.gst_element_factory_make(isOpus ? "opusparse" : "aacparse", "a_parse");
        GstElement *dec = g_api.gst_element_factory_make(isOpus ? "opusdec" : "faad", "a_dec");
        GstElement *resample = isOpus ? nullptr : g_api.gst_element_factory_make("audioresample", "a_resamp");
        GstElement *aq = g_api.gst_element_factory_make("queue", "a_queue");
        GstElement *tempo = g_api.gst_element_factory_make("scaletempo", "a_tempo");
        GstElement *vol = g_api.gst_element_factory_make("volume", "a_vol");
        GstElement *sink = g_api.gst_element_factory_make("pulsesink", "a_sink");
        if (!parser || !dec || !aq || !vol || !sink) {
            return;
        }

        // Optimization #3: Native 48 kHz + 2048-frame quantum (42.67 ms = 8x fewer audio interrupts!)
        g_api.g_object_set(vol, "volume", volume_, static_cast<void *>(nullptr));
        g_api.g_object_set(sink,
                           "latency-time", static_cast<gint64>(42666),
                           "buffer-time", static_cast<gint64>(256000),
                           "client-name", "duotube-sink",
                           static_cast<void *>(nullptr));
        g_api.g_object_set(aq, "max-size-buffers", static_cast<guint>(64),
                           "max-size-bytes", static_cast<guint>(0),
                           "max-size-time", static_cast<guint64>(0),
                           static_cast<void *>(nullptr));

        GstBin *bin = reinterpret_cast<GstBin *>(pipeline_);
        g_api.gst_bin_add(bin, parser);
        g_api.gst_bin_add(bin, dec);
        if (resample) g_api.gst_bin_add(bin, resample);
        g_api.gst_bin_add(bin, aq);
        if (tempo) g_api.gst_bin_add(bin, tempo);
        g_api.gst_bin_add(bin, vol);
        g_api.gst_bin_add(bin, sink);

        GstCaps *caps48k = g_api.gst_caps_from_string("audio/x-raw,rate=48000");

        bool linked = g_api.gst_element_link(parser, dec);
        GstElement *afterDec = dec;
        if (linked && resample) {
            linked = g_api.gst_element_link(afterDec, resample);
            afterDec = resample;
        }
        if (linked) {
            // Force native 48 kHz (zero-resample for Opus itag 251!)
            linked = caps48k ? g_api.gst_element_link_filtered(afterDec, aq, caps48k)
                             : g_api.gst_element_link(afterDec, aq);
        }
        if (caps48k) g_api.gst_mini_object_unref(reinterpret_cast<GstMiniObject *>(caps48k));

        GstElement *tail = aq;
        if (linked && tempo) {
            linked = g_api.gst_element_link(tail, tempo);
            tail = tempo;
        }
        if (linked) linked = g_api.gst_element_link(tail, vol);
        if (linked) linked = g_api.gst_element_link(vol, sink);
        if (!linked) return;

        g_api.gst_element_sync_state_with_parent(sink);
        g_api.gst_element_sync_state_with_parent(vol);
        if (tempo) g_api.gst_element_sync_state_with_parent(tempo);
        g_api.gst_element_sync_state_with_parent(aq);
        if (resample) g_api.gst_element_sync_state_with_parent(resample);
        g_api.gst_element_sync_state_with_parent(dec);
        g_api.gst_element_sync_state_with_parent(parser);

        if (GstPad *parseSink = g_api.gst_element_get_static_pad(parser, "sink")) {
            if (!g_api.gst_pad_is_linked(parseSink)) {
                if (g_api.gst_pad_link(demuxPad, parseSink) == 0) {
                    audioPadLinked_ = true;
                    volumeEl_ = vol;
                }
            }
            g_api.gst_object_unref(parseSink);
        }
    }

    static GstPadProbeReturn onEncodedVideoProbe(GstPad *, GstPadProbeInfo *info, gpointer userData) {
        auto *self = static_cast<HardwarePipeline *>(userData);
        if (self && info && info->data) {
            auto *buf = static_cast<GstBuffer *>(info->data);
            const gsize sz = g_api.gst_buffer_get_size(buf);
            self->staticGate_.recordEncodedPacket(buf->pts, sz, buf->mini_object.flags);
        }
        return GST_PAD_PROBE_OK;
    }

    static GstPadProbeReturn onDecodedVideoProbe(GstPad *, GstPadProbeInfo *info, gpointer userData) {
        auto *self = static_cast<HardwarePipeline *>(userData);
        if (self && info && info->data) {
            auto *buf = static_cast<GstBuffer *>(info->data);
            if (self->staticGate_.shouldDropDecodedFrame(buf->pts)) {
                return GST_PAD_PROBE_DROP;
            }
        }
        return GST_PAD_PROBE_OK;
    }

    static GstBusSyncReply onBusSync(GstBus *, GstMessage *msg, gpointer userData) {
        auto *self = static_cast<HardwarePipeline *>(userData);
        if (self && msg) {
            const uint32_t t = msg->type;
            if (t == GST_MESSAGE_EOS || t == GST_MESSAGE_ERROR || t == GST_MESSAGE_ASYNC_DONE) {
                self->notifyWake();
            }
        }
        return GST_BUS_PASS;
    }

    void notifyWake() {
        if (wakeFd_ >= 0) {
            const char b = 'W';
            ssize_t ignored = ::write(wakeFd_, &b, 1);
            (void)ignored;
        }
    }

    void refreshVideoCaps() {
        if (!waylandsinkEl_) return;
        GstPad *sinkPad = g_api.gst_element_get_static_pad(waylandsinkEl_, "sink");
        if (!sinkPad) return;
        GstCaps *caps = g_api.gst_pad_get_current_caps(sinkPad);
        g_api.gst_object_unref(sinkPad);
        if (!caps) return;

        GstStructure *st = g_api.gst_caps_get_structure(caps, 0);
        if (st) {
            gint w = 0, h = 0, fn = 0, fd = 1;
            const char *drmFmt = g_api.gst_structure_get_string(st, "drm-format");
            const char *pixFmt = g_api.gst_structure_get_string(st, "format");
            std::lock_guard<std::mutex> lk(metaMu_);
            if (g_api.gst_structure_get_int(st, "width", &w) && w > 0) width_ = w;
            if (g_api.gst_structure_get_int(st, "height", &h) && h > 0) height_ = h;
            if (g_api.gst_structure_get_fraction(st, "framerate", &fn, &fd) && fd > 0 && fn > 0) {
                fps_ = static_cast<double>(fn) / static_cast<double>(fd);
            }
            if (drmFmt && *drmFmt) drmFormat_ = drmFmt;
            else if (pixFmt && *pixFmt) drmFormat_ = pixFmt;
        }
        g_api.gst_mini_object_unref(reinterpret_cast<GstMiniObject *>(caps));
    }

    SinkRuntimeConfig cfg_;
    int wakeFd_ = -1;
    GstElement *pipeline_ = nullptr;
    GstBus *bus_ = nullptr;
    GstElement *volumeEl_ = nullptr;
    GstElement *vDecEl_ = nullptr;
    GstElement *waylandsinkEl_ = nullptr;

    std::unique_ptr<BurstHttpSource> videoSrc_;
    std::unique_ptr<BurstHttpSource> audioSrc_;
    std::vector<std::unique_ptr<DemuxContext>> demuxContexts_;

    LoadParams currentLoad_;
    bool active_ = false;
    bool paused_ = false;
    bool videoEnabled_ = true;
    double volume_ = 0.9;
    double speed_ = 1.0;
    double pendingStartSec_ = 0.0;
    bool initialSeekDone_ = true;
    bool awaitingPostSeekPlay_ = false;
    bool eofSignaled_ = false;
    bool errorSignaled_ = false;
    bool videoPadLinked_ = false;
    bool audioPadLinked_ = false;

    std::atomic<int64_t> droppedFrames_{0};
    std::atomic<bool> unsupportedCodecDetected_{false};
    StaticFrameGate staticGate_;

    mutable std::mutex metaMu_;
    int width_ = 0;
    int height_ = 0;
    double fps_ = 0.0;
    std::string codec_;
    std::string hwdec_;
    std::string drmFormat_;
};

// ============================================================================
// UNIX Domain Socket JSON-Lines Server (Zero-Wakeup UI_FREEZE aware)
// ============================================================================
std::string defaultSocketPath() {
    if (const char *env = std::getenv("DUOTUBE_SINK_SOCKET")) {
        if (*env) return env;
    }
    if (const char *xdg = std::getenv("XDG_RUNTIME_DIR")) {
        if (*xdg) return std::string(xdg) + "/duotube-sink.sock";
    }
    return "/tmp/duotube-sink-" + std::to_string(static_cast<unsigned long>(::getuid())) + ".sock";
}

bool sendLine(int fd, const std::string &line) {
    if (fd < 0) return false;
    std::string payload = line;
    payload.push_back('\n');
    const char *ptr = payload.data();
    size_t left = payload.size();
    while (left > 0) {
        ssize_t n = ::send(fd, ptr, left, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        ptr += n;
        left -= static_cast<size_t>(n);
    }
    return true;
}

void printUsage(const char *prog) {
    std::cerr << "Usage: " << prog << " [--socket <path>] [--uclamp-max <0..1024>] "
              << "[--static-skip-bytes <N>] [--burst-mib <N>] [--no-little-pin]\n";
}

} // namespace

int main(int argc, char *argv[]) {
    SinkRuntimeConfig cfg;
    cfg.socketPath = defaultSocketPath();

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "--socket" || arg == "-s") && i + 1 < argc) {
            cfg.socketPath = argv[++i];
        } else if (arg == "--uclamp-max" && i + 1 < argc) {
            cfg.uclampMax = static_cast<uint32_t>(std::clamp(std::atoi(argv[++i]), 0, 1024));
        } else if (arg == "--static-skip-bytes" && i + 1 < argc) {
            cfg.staticSkipBytes = static_cast<size_t>(std::max(0, std::atoi(argv[++i])));
        } else if (arg == "--burst-mib" && i + 1 < argc) {
            int mb = std::clamp(std::atoi(argv[++i]), 1, 32);
            cfg.videoBurstBytes = static_cast<size_t>(mb) * 1024 * 1024;
        } else if (arg == "--no-little-pin") {
            cfg.pinLittle = false;
        } else if (arg == "--version") {
            std::cout << "duotube-sink 3.0\n";
            return 0;
        } else if (arg == "--help" || arg == "-h") {
            printUsage(argv[0]);
            return 0;
        }
    }

    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGINT, handleSignal);
    ::signal(SIGTERM, handleSignal);

    // Optimization #3: Apply LITTLE-core affinity + uclamp_max + 2048/48000 PipeWire quantum
    // BEFORE gst_init_check() so every spawned GStreamer/Pulse/Wayland thread inherits them!
    const bool littlePinned = applyLittleCoreAndUclamp(cfg.pinLittle, cfg.uclampMax);
    ::setenv("PIPEWIRE_LATENCY", "2048/48000", 1);

    // Fast startup & low RSS: skip GStreamer registry rescan if cache already exists
    if (const char *home = std::getenv("HOME")) {
        std::string regPath = std::string(home) + "/.cache/gstreamer-1.0/registry.aarch64.bin";
        struct stat st{};
        if (::stat(regPath.c_str(), &st) == 0 && st.st_size > 1024) {
            ::setenv("GST_REGISTRY_UPDATE", "no", 1);
        }
    }

    // Lazy-init GStreamer on first LOAD so idle daemon RSS stays <5 MiB!
    bool gstInitialized = false;
    const auto ensureGstReady = [&](std::string &errOut) -> bool {
        if (gstInitialized) return true;
        if (!g_api.init(errOut)) return false;
        // Set Wayland xdg_toplevel app_id = "duotube-sink" (matched by [duotube-sink-top] in kwinrulesrc)
        g_api.g_set_prgname("duotube-sink");
        GError *gstErr = nullptr;
        if (!g_api.gst_init_check(nullptr, nullptr, &gstErr)) {
            errOut = (gstErr && gstErr->message) ? gstErr->message : "gst_init_check failed";
            if (gstErr) g_api.g_error_free(gstErr);
            return false;
        }
        gstInitialized = true;
        return true;
    };

    // Self-pipe so GStreamer EOS/ERROR bus notifications wake poll() immediately even during UI_FREEZE
    int wakePipe[2] = {-1, -1};
    if (::pipe2(wakePipe, O_NONBLOCK | O_CLOEXEC) != 0) {
        std::perror("pipe2");
        return 1;
    }

    // Create UNIX domain listening socket
    ::unlink(cfg.socketPath.c_str());
    int listenFd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (listenFd < 0) {
        std::perror("socket");
        return 1;
    }

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (cfg.socketPath.size() >= sizeof(addr.sun_path)) {
        std::cerr << "duotube-sink: socket path too long: " << cfg.socketPath << "\n";
        ::close(listenFd);
        return 1;
    }
    std::strncpy(addr.sun_path, cfg.socketPath.c_str(), sizeof(addr.sun_path) - 1);

    if (::bind(listenFd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) {
        std::perror("bind");
        ::close(listenFd);
        return 1;
    }
    ::chmod(cfg.socketPath.c_str(), 0600);
    if (::listen(listenFd, 4) != 0) {
        std::perror("listen");
        ::close(listenFd);
        ::unlink(cfg.socketPath.c_str());
        return 1;
    }

    HardwarePipeline engine(cfg, wakePipe[1]);
    int clientFd = -1;
    std::string readBuf;
    bool uiFrozen = false;
    auto lastStateEmit = std::chrono::steady_clock::now();

    const auto emitReady = [&](int fd) {
        std::ostringstream os;
        os << "{\"event\":\"READY\",\"pid\":" << static_cast<long>(::getpid())
           << ",\"version\":\"3.0\",\"hwCodecs\":[\"h264\",\"vp9\",\"h265\"],\"dmabuf\":true}";
        sendLine(fd, os.str());
    };

    const auto emitError = [&](const std::string &code, const std::string &msg) {
        if (clientFd < 0) return;
        std::ostringstream os;
        os << "{\"event\":\"ERROR\",\"code\":\"" << jsonEscape(code)
           << "\",\"message\":\"" << jsonEscape(msg) << "\"}";
        sendLine(clientFd, os.str());
    };

    const auto emitStateNow = [&]() {
        if (clientFd < 0) return;
        sendLine(clientFd, engine.serializeStateJson(littlePinned));
        lastStateEmit = std::chrono::steady_clock::now();
    };

    const auto handleCommandLine = [&](const std::string &line) {
        JsonVal root;
        JsonParser parser(line);
        if (!parser.parse(root) || root.type != JsonVal::Object) {
            return;
        }
        const std::string cmd = root.str("cmd");
        if (cmd == "PING") {
            std::ostringstream os;
            os << "{\"event\":\"PONG\",\"pid\":" << static_cast<long>(::getpid()) << "}";
            sendLine(clientFd, os.str());
            return;
        }
        if (cmd == "QUIT") {
            engine.stop();
            g_quitRequested.store(true);
            return;
        }
        if (cmd == "STOP") {
            engine.stop();
            uiFrozen = false;
            emitStateNow();
            return;
        }
        if (cmd == "UI_FREEZE") {
            const bool nextFreeze = root.boolean("enabled", false);
            uiFrozen = nextFreeze;
            if (!uiFrozen) {
                // Immediately snap client UI to exact playback position on thaw!
                emitStateNow();
            }
            return;
        }
        if (cmd == "PAUSE") {
            if (root.has("paused")) {
                engine.setPaused(root.boolean("paused", false));
            } else {
                engine.togglePause();
            }
            emitStateNow();
            return;
        }
        if (cmd == "SEEK") {
            double target = root.has("pos") ? root.num("pos", 0.0) : root.num("position", 0.0);
            engine.seekAbsolute(target);
            emitStateNow();
            return;
        }
        if (cmd == "SEEK_REL") {
            engine.seekRelative(root.num("delta", 0.0));
            emitStateNow();
            return;
        }
        if (cmd == "VOLUME") {
            double v = root.has("value") ? root.num("value", 0.9) : root.num("volume", 0.9);
            engine.setVolume(v);
            if (!uiFrozen) emitStateNow();
            return;
        }
        if (cmd == "SPEED") {
            double s = root.has("value") ? root.num("value", 1.0) : root.num("speed", 1.0);
            engine.setSpeed(s);
            if (!uiFrozen) emitStateNow();
            return;
        }
        if (cmd == "VIDEO_ENABLE") {
            std::string code, msg;
            if (!engine.setVideoEnabled(root.boolean("enabled", true), code, msg)) {
                emitError(code, msg);
            } else {
                emitStateNow();
            }
            return;
        }
        if (cmd == "LOAD") {
            std::string initErr;
            if (!ensureGstReady(initErr)) {
                emitError("PIPELINE_ERROR", initErr);
                return;
            }
            LoadParams lp;
            lp.videoUrl = root.str("videoUrl");
            lp.audioUrl = root.str("audioUrl");
            lp.startSec = root.num("startSec", 0.0);
            lp.paused = root.boolean("paused", false);
            lp.volume = root.num("volume", 0.9);
            lp.speed = root.num("speed", 1.0);
            lp.audioOnly = root.boolean("audioOnly", false);
            lp.videoCodec = root.has("videoCodec") ? root.str("videoCodec") : root.str("codec");
            lp.audioCodec = root.str("audioCodec");
            lp.width = static_cast<int>(root.num("width", 0.0));
            lp.height = static_cast<int>(root.num("height", 0.0));
            lp.fps = root.num("fps", 0.0);
            if (const JsonVal *hdrs = root.get("headers")) {
                if (hdrs->type == JsonVal::Array) {
                    for (const JsonVal &h : hdrs->arr) {
                        if (h.type == JsonVal::String) lp.headers.push_back(h.s);
                    }
                }
            }
            uiFrozen = false;
            std::string code, msg;
            if (!engine.load(lp, code, msg)) {
                emitError(code, msg);
            } else {
                emitStateNow();
            }
            return;
        }
    };

    while (!g_quitRequested.load()) {
        std::vector<pollfd> pfds;
        pfds.push_back(pollfd{listenFd, POLLIN, 0});
        pfds.push_back(pollfd{wakePipe[0], POLLIN, 0});
        if (clientFd >= 0) {
            pfds.push_back(pollfd{clientFd, POLLIN, 0});
        }

        // Zero-wakeup optimization:
        // - Idle (no active playback): block indefinitely (-1) -> 0 wakeups/sec!
        // - Active + UI_FREEZE true: 1000 ms lazy timeout (still wakes instantly on socket or EOS/ERROR pipe!)
        // - Active + UI_FREEZE false: 250 ms cadence for smooth seekbar updates
        int timeoutMs = -1;
        if (engine.isActive()) {
            timeoutMs = uiFrozen ? 1000 : 250;
        }

        int ready = ::poll(pfds.data(), pfds.size(), timeoutMs);
        if (ready < 0) {
            if (errno == EINTR) continue;
            break;
        }

        // Drain wake pipe
        if (pfds[1].revents & POLLIN) {
            char drain[64];
            while (::read(wakePipe[0], drain, sizeof(drain)) > 0) {}
        }

        // Accept new client (replaces any stale previous client cleanly)
        if (pfds[0].revents & POLLIN) {
            int newFd = ::accept4(listenFd, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
            if (newFd >= 0) {
                if (clientFd >= 0) ::close(clientFd);
                clientFd = newFd;
                readBuf.clear();
                emitReady(clientFd);
                if (engine.isActive()) emitStateNow();
            }
        }

        // Read client JSON-lines commands
        if (clientFd >= 0 && pfds.size() >= 3 && (pfds[2].revents & (POLLIN | POLLHUP | POLLERR))) {
            char buf[4096];
            bool disconnected = false;
            while (true) {
                ssize_t n = ::recv(clientFd, buf, sizeof(buf), 0);
                if (n > 0) {
                    readBuf.append(buf, static_cast<size_t>(n));
                } else if (n == 0) {
                    disconnected = true;
                    break;
                } else {
                    if (errno == EAGAIN || errno == EWOULDBLOCK) break;
                    disconnected = true;
                    break;
                }
            }
            while (true) {
                auto nl = readBuf.find('\n');
                if (nl == std::string::npos) break;
                std::string line = readBuf.substr(0, nl);
                readBuf.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) handleCommandLine(line);
            }
            if (disconnected) {
                ::close(clientFd);
                clientFd = -1;
                readBuf.clear();
            }
        }

        // Process GStreamer bus events (EOF and ERROR are ALWAYS delivered even during UI_FREEZE!)
        if (engine.isActive()) {
            auto bev = engine.pollBus();
            if (bev.eos) {
                if (clientFd >= 0) sendLine(clientFd, "{\"event\":\"EOF\"}");
                engine.stop();
            } else if (bev.error) {
                emitError(bev.errCode, bev.errMsg);
                engine.stop();
            } else if (bev.stateChanged && !uiFrozen) {
                emitStateNow();
            }
        }

        // Periodic 250 ms STATE push ONLY when active AND not frozen
        if (engine.isActive() && !uiFrozen && clientFd >= 0) {
            auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastStateEmit).count() >= 250) {
                emitStateNow();
            }
        }
    }

    engine.stop();
    if (clientFd >= 0) ::close(clientFd);
    ::close(listenFd);
    ::close(wakePipe[0]);
    ::close(wakePipe[1]);
    ::unlink(cfg.socketPath.c_str());
    return 0;
}
