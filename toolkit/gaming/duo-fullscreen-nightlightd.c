/*
 * toolkit/gaming/duo-fullscreen-nightlightd.c
 *
 * Zero-idle-CPU, D-Bus-activated RAII KWin NightLight inhibitor daemon for
 * DuoLinux's Global Fullscreen NightLight Guard (SM6125 / Plasma 6.3.6).
 *
 * Paired with the event-driven KWin 6 JS script:
 *   /usr/share/kwin/scripts/duo-fullscreen-nightlight/contents/code/main.js
 *
 * Exposes session D-Bus service:
 *   Bus Name:  org.duolinux.NightLightGuard
 *   Path:      /org/duolinux/NightLightGuard
 *   Interface: org.duolinux.NightLightGuard
 *   Methods:
 *     SetFullscreen(b active) -> ()
 *     GetState()              -> (b inhibited, u cookie)
 *
 * Why a dedicated C11 RAII helper instead of calling NightLight from KWin JS:
 *   1. KWin 6 JS callDBus() converts JS numbers via QJSValue::toVariant() into
 *      int32 ('i') or double ('d'), never D-Bus uint32 ('u'), which causes
 *      org.kde.KWin.NightLight.uninhibit(u) to fail with UnknownMethod.
 *   2. Holding the inhibit cookie on a dedicated private D-Bus connection
 *      guarantees KWin's QDBusServiceWatcher automatically releases the cookie
 *      if this helper stops, crashes, or is SIGKILLed.
 *   3. D-Bus on-demand activation + 2s post-uninhibit idle exit gives:
 *      - 0 running processes, 0 KiB RSS, 0.00% CPU at desktop idle.
 *      - 0.00% CPU (infinite kernel poll(), 0 wakeups/s) while fullscreen.
 *      - Clean cookie refcount stacking alongside per-app duo-nightlight-inhibit.
 *
 * Build (ARM64, zero extra dev headers):
 *   aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Werror \
 *       -o duo-fullscreen-nightlightd toolkit/gaming/duo-fullscreen-nightlightd.c -ldl
 */
#define _POSIX_C_SOURCE 200809L

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum {
    DUO_DBUS_BUS_SESSION = 0,
    DUO_DBUS_TYPE_INVALID = 0,
    DUO_DBUS_TYPE_BOOLEAN = (int)'b',
    DUO_DBUS_TYPE_UINT32 = (int)'u',
    DUO_DBUS_TYPE_STRING = (int)'s',
    DUO_DBUS_MESSAGE_TYPE_METHOD_CALL = 1,
    DUO_DBUS_MESSAGE_TYPE_SIGNAL = 4,
    DUO_DBUS_NAME_FLAG_DO_NOT_QUEUE = 0x4,
    DUO_DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER = 1,
    DUO_DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER = 4
};

#define IDLE_EXIT_GRACE_MS 2000
#define STARTUP_IDLE_GRACE_MS 5000

static const char *const BUS_NAME = "org.duolinux.NightLightGuard";
static const char *const OBJ_PATH = "/org/duolinux/NightLightGuard";
static const char *const IFACE_NAME = "org.duolinux.NightLightGuard";

static const char *const INTROSPECT_XML =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\"\n"
    " \"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">\n"
    "<node>\n"
    "  <interface name=\"org.freedesktop.DBus.Introspectable\">\n"
    "    <method name=\"Introspect\">\n"
    "      <arg type=\"s\" name=\"xml_data\" direction=\"out\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "  <interface name=\"org.freedesktop.DBus.Peer\">\n"
    "    <method name=\"Ping\"/>\n"
    "  </interface>\n"
    "  <interface name=\"org.duolinux.NightLightGuard\">\n"
    "    <method name=\"SetFullscreen\">\n"
    "      <arg type=\"b\" name=\"active\" direction=\"in\"/>\n"
    "    </method>\n"
    "    <method name=\"GetState\">\n"
    "      <arg type=\"b\" name=\"inhibited\" direction=\"out\"/>\n"
    "      <arg type=\"u\" name=\"cookie\" direction=\"out\"/>\n"
    "    </method>\n"
    "  </interface>\n"
    "</node>\n";

typedef uint32_t duo_dbus_bool_t;

typedef void (*fn_dbus_error_init_t)(void *);
typedef void (*fn_dbus_error_free_t)(void *);
typedef duo_dbus_bool_t (*fn_dbus_error_is_set_t)(const void *);
typedef void *(*fn_dbus_bus_get_private_t)(int, void *);
typedef int (*fn_dbus_bus_request_name_t)(void *, const char *, unsigned int, void *);
typedef int (*fn_dbus_bus_release_name_t)(void *, const char *, void *);
typedef void (*fn_dbus_bus_add_match_t)(void *, const char *, void *);
typedef void (*fn_dbus_connection_set_exit_on_disconnect_t)(void *, duo_dbus_bool_t);
typedef duo_dbus_bool_t (*fn_dbus_connection_get_unix_fd_t)(void *, int *);
typedef duo_dbus_bool_t (*fn_dbus_connection_get_is_connected_t)(void *);
typedef duo_dbus_bool_t (*fn_dbus_connection_read_write_t)(void *, int);
typedef void *(*fn_dbus_connection_pop_message_t)(void *);
typedef duo_dbus_bool_t (*fn_dbus_connection_send_t)(void *, void *, uint32_t *);
typedef void (*fn_dbus_connection_flush_t)(void *);
typedef void *(*fn_dbus_connection_send_with_reply_and_block_t)(void *, void *, int, void *);
typedef void (*fn_dbus_connection_close_t)(void *);
typedef void (*fn_dbus_connection_unref_t)(void *);
typedef void *(*fn_dbus_message_new_method_call_t)(const char *, const char *, const char *, const char *);
typedef void *(*fn_dbus_message_new_method_return_t)(void *);
typedef void *(*fn_dbus_message_new_error_t)(void *, const char *, const char *);
typedef int (*fn_dbus_message_get_type_t)(void *);
typedef duo_dbus_bool_t (*fn_dbus_message_is_method_call_t)(void *, const char *, const char *);
typedef duo_dbus_bool_t (*fn_dbus_message_is_signal_t)(void *, const char *, const char *);
typedef const char *(*fn_dbus_message_get_path_t)(void *);
typedef duo_dbus_bool_t (*fn_dbus_message_append_args_t)(void *, int, ...);
typedef duo_dbus_bool_t (*fn_dbus_message_get_args_t)(void *, void *, int, ...);
typedef void (*fn_dbus_message_unref_t)(void *);

struct dbus_api {
    void *lib;
    fn_dbus_error_init_t error_init;
    fn_dbus_error_free_t error_free;
    fn_dbus_error_is_set_t error_is_set;
    fn_dbus_bus_get_private_t bus_get_private;
    fn_dbus_bus_request_name_t bus_request_name;
    fn_dbus_bus_release_name_t bus_release_name;
    fn_dbus_bus_add_match_t bus_add_match;
    fn_dbus_connection_set_exit_on_disconnect_t conn_set_exit;
    fn_dbus_connection_get_unix_fd_t conn_get_unix_fd;
    fn_dbus_connection_get_is_connected_t conn_is_connected;
    fn_dbus_connection_read_write_t conn_read_write;
    fn_dbus_connection_pop_message_t conn_pop_message;
    fn_dbus_connection_send_t conn_send;
    fn_dbus_connection_flush_t conn_flush;
    fn_dbus_connection_send_with_reply_and_block_t conn_send_block;
    fn_dbus_connection_close_t conn_close;
    fn_dbus_connection_unref_t conn_unref;
    fn_dbus_message_new_method_call_t msg_new_call;
    fn_dbus_message_new_method_return_t msg_new_return;
    fn_dbus_message_new_error_t msg_new_error;
    fn_dbus_message_get_type_t msg_get_type;
    fn_dbus_message_is_method_call_t msg_is_call;
    fn_dbus_message_is_signal_t msg_is_signal;
    fn_dbus_message_get_path_t msg_get_path;
    fn_dbus_message_append_args_t msg_append_args;
    fn_dbus_message_get_args_t msg_get_args;
    fn_dbus_message_unref_t msg_unref;
};

struct guard_state {
    struct dbus_api api;
    void *nl_conn;
    uint32_t nl_cookie;
    int nl_has_cookie;
};

static volatile sig_atomic_t g_stop = 0;
static int g_sig_pipe[2] = { -1, -1 };

static void on_stop_signal(int sig) {
    (void)sig;
    g_stop = 1;
    if (g_sig_pipe[1] >= 0) {
        char b = 1;
        ssize_t ignored = write(g_sig_pipe[1], &b, 1);
        (void)ignored;
    }
}

static int64_t monotonic_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000L);
}

static int setup_signals(void) {
    if (pipe(g_sig_pipe) != 0) {
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        int fl = fcntl(g_sig_pipe[i], F_GETFL, 0);
        if (fl >= 0) {
            (void)fcntl(g_sig_pipe[i], F_SETFL, fl | O_NONBLOCK);
        }
        int fdfl = fcntl(g_sig_pipe[i], F_GETFD, 0);
        if (fdfl >= 0) {
            (void)fcntl(g_sig_pipe[i], F_SETFD, fdfl | FD_CLOEXEC);
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_stop_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGTERM, &sa, NULL) != 0) return -1;
    if (sigaction(SIGINT, &sa, NULL) != 0) return -1;
    if (sigaction(SIGHUP, &sa, NULL) != 0) return -1;
    return 0;
}

#define LOAD_SYM(api_ptr, field, sym_name)                                     \
    do {                                                                       \
        void *sym_ = dlsym((api_ptr)->lib, (sym_name));                        \
        if (!sym_) {                                                           \
            return -1;                                                         \
        }                                                                      \
        memcpy(&(api_ptr)->field, &sym_, sizeof((api_ptr)->field));            \
    } while (0)

static int load_dbus_api(struct dbus_api *api) {
    memset(api, 0, sizeof(*api));
    api->lib = dlopen("libdbus-1.so.3", RTLD_LAZY | RTLD_LOCAL);
    if (!api->lib) {
        return -1;
    }

    LOAD_SYM(api, error_init, "dbus_error_init");
    LOAD_SYM(api, error_free, "dbus_error_free");
    LOAD_SYM(api, error_is_set, "dbus_error_is_set");
    LOAD_SYM(api, bus_get_private, "dbus_bus_get_private");
    LOAD_SYM(api, bus_request_name, "dbus_bus_request_name");
    LOAD_SYM(api, bus_release_name, "dbus_bus_release_name");
    LOAD_SYM(api, bus_add_match, "dbus_bus_add_match");
    LOAD_SYM(api, conn_set_exit, "dbus_connection_set_exit_on_disconnect");
    LOAD_SYM(api, conn_get_unix_fd, "dbus_connection_get_unix_fd");
    LOAD_SYM(api, conn_is_connected, "dbus_connection_get_is_connected");
    LOAD_SYM(api, conn_read_write, "dbus_connection_read_write");
    LOAD_SYM(api, conn_pop_message, "dbus_connection_pop_message");
    LOAD_SYM(api, conn_send, "dbus_connection_send");
    LOAD_SYM(api, conn_flush, "dbus_connection_flush");
    LOAD_SYM(api, conn_send_block, "dbus_connection_send_with_reply_and_block");
    LOAD_SYM(api, conn_close, "dbus_connection_close");
    LOAD_SYM(api, conn_unref, "dbus_connection_unref");
    LOAD_SYM(api, msg_new_call, "dbus_message_new_method_call");
    LOAD_SYM(api, msg_new_return, "dbus_message_new_method_return");
    LOAD_SYM(api, msg_new_error, "dbus_message_new_error");
    LOAD_SYM(api, msg_get_type, "dbus_message_get_type");
    LOAD_SYM(api, msg_is_call, "dbus_message_is_method_call");
    LOAD_SYM(api, msg_is_signal, "dbus_message_is_signal");
    LOAD_SYM(api, msg_get_path, "dbus_message_get_path");
    LOAD_SYM(api, msg_append_args, "dbus_message_append_args");
    LOAD_SYM(api, msg_get_args, "dbus_message_get_args");
    LOAD_SYM(api, msg_unref, "dbus_message_unref");
    return 0;
}

static void nl_inhibit(struct guard_state *st) {
    if (st->nl_conn != NULL) {
        return; /* Idempotent: already holding an inhibit cookie */
    }

    void *err[16];
    memset(err, 0, sizeof(err));
    st->api.error_init(err);

    void *conn = st->api.bus_get_private(DUO_DBUS_BUS_SESSION, err);
    if (!conn) {
        st->api.error_free(err);
        return;
    }
    st->api.conn_set_exit(conn, 0);

    void *msg = st->api.msg_new_call(
        "org.kde.KWin",
        "/org/kde/KWin/NightLight",
        "org.kde.KWin.NightLight",
        "inhibit");
    if (!msg) {
        st->api.conn_close(conn);
        st->api.conn_unref(conn);
        st->api.error_free(err);
        return;
    }

    void *rep = st->api.conn_send_block(conn, msg, 1500, err);
    st->api.msg_unref(msg);
    if (!rep) {
        st->api.conn_close(conn);
        st->api.conn_unref(conn);
        st->api.error_free(err);
        return;
    }

    uint32_t cookie = 0;
    st->api.error_free(err);
    st->api.error_init(err);
    int has_cookie = 0;
    if (st->api.msg_get_args(rep, err,
                             DUO_DBUS_TYPE_UINT32, &cookie,
                             DUO_DBUS_TYPE_INVALID)) {
        has_cookie = 1;
    }
    st->api.msg_unref(rep);
    st->api.error_free(err);

    st->nl_conn = conn;
    st->nl_cookie = cookie;
    st->nl_has_cookie = has_cookie;
}

static void nl_uninhibit(struct guard_state *st) {
    if (st->nl_conn == NULL) {
        return;
    }

    if (st->nl_has_cookie) {
        void *err[16];
        memset(err, 0, sizeof(err));
        st->api.error_init(err);

        void *umsg = st->api.msg_new_call(
            "org.kde.KWin",
            "/org/kde/KWin/NightLight",
            "org.kde.KWin.NightLight",
            "uninhibit");
        if (umsg) {
            if (st->api.msg_append_args(umsg,
                                        DUO_DBUS_TYPE_UINT32, &st->nl_cookie,
                                        DUO_DBUS_TYPE_INVALID)) {
                void *urep = st->api.conn_send_block(st->nl_conn, umsg, 500, err);
                if (urep) {
                    st->api.msg_unref(urep);
                }
            }
            st->api.msg_unref(umsg);
        }
        st->api.error_free(err);
    }

    st->api.conn_close(st->nl_conn);
    st->api.conn_unref(st->nl_conn);
    st->nl_conn = NULL;
    st->nl_cookie = 0;
    st->nl_has_cookie = 0;
}

static void send_empty_reply(struct guard_state *st, void *srv_conn, void *req) {
    void *rep = st->api.msg_new_return(req);
    if (rep) {
        (void)st->api.conn_send(srv_conn, rep, NULL);
        st->api.msg_unref(rep);
    }
}

static void send_error_reply(struct guard_state *st, void *srv_conn, void *req,
                             const char *err_name, const char *err_msg) {
    void *rep = st->api.msg_new_error(req, err_name, err_msg);
    if (rep) {
        (void)st->api.conn_send(srv_conn, rep, NULL);
        st->api.msg_unref(rep);
    }
}

static void handle_message(struct guard_state *st, void *srv_conn, void *msg,
                           int64_t *idle_deadline_ms) {
    int mtype = st->api.msg_get_type(msg);

    if (mtype == DUO_DBUS_MESSAGE_TYPE_SIGNAL) {
        if (st->api.msg_is_signal(msg, "org.freedesktop.DBus", "NameOwnerChanged")) {
            const char *name = NULL;
            const char *old_owner = NULL;
            const char *new_owner = NULL;
            void *err[16];
            memset(err, 0, sizeof(err));
            st->api.error_init(err);
            if (st->api.msg_get_args(msg, err,
                                     DUO_DBUS_TYPE_STRING, &name,
                                     DUO_DBUS_TYPE_STRING, &old_owner,
                                     DUO_DBUS_TYPE_STRING, &new_owner,
                                     DUO_DBUS_TYPE_INVALID)) {
                if (name && strcmp(name, "org.kde.KWin") == 0 &&
                    (!new_owner || new_owner[0] == '\0')) {
                    /* KWin exited/restarted: release our handle and exit cleanly */
                    nl_uninhibit(st);
                    g_stop = 1;
                }
            }
            st->api.error_free(err);
        }
        return;
    }

    if (mtype != DUO_DBUS_MESSAGE_TYPE_METHOD_CALL) {
        return;
    }

    const char *path = st->api.msg_get_path(msg);

    if (st->api.msg_is_call(msg, "org.freedesktop.DBus.Peer", "Ping")) {
        send_empty_reply(st, srv_conn, msg);
        return;
    }

    if (st->api.msg_is_call(msg, "org.freedesktop.DBus.Introspectable", "Introspect")) {
        void *rep = st->api.msg_new_return(msg);
        if (rep) {
            const char *xml = INTROSPECT_XML;
            if (st->api.msg_append_args(rep,
                                        DUO_DBUS_TYPE_STRING, &xml,
                                        DUO_DBUS_TYPE_INVALID)) {
                (void)st->api.conn_send(srv_conn, rep, NULL);
            }
            st->api.msg_unref(rep);
        }
        return;
    }

    if (!path || strcmp(path, OBJ_PATH) != 0) {
        send_error_reply(st, srv_conn, msg,
                         "org.freedesktop.DBus.Error.UnknownObject",
                         "Unknown object path");
        return;
    }

    if (st->api.msg_is_call(msg, IFACE_NAME, "SetFullscreen")) {
        duo_dbus_bool_t active = 0;
        void *err[16];
        memset(err, 0, sizeof(err));
        st->api.error_init(err);
        if (!st->api.msg_get_args(msg, err,
                                  DUO_DBUS_TYPE_BOOLEAN, &active,
                                  DUO_DBUS_TYPE_INVALID)) {
            st->api.error_free(err);
            send_error_reply(st, srv_conn, msg,
                             "org.freedesktop.DBus.Error.InvalidArgs",
                             "Expected boolean argument");
            return;
        }
        st->api.error_free(err);

        if (active) {
            nl_inhibit(st);
            *idle_deadline_ms = 0;
        } else {
            nl_uninhibit(st);
            *idle_deadline_ms = monotonic_ms() + IDLE_EXIT_GRACE_MS;
        }
        send_empty_reply(st, srv_conn, msg);
        return;
    }

    if (st->api.msg_is_call(msg, IFACE_NAME, "GetState")) {
        void *rep = st->api.msg_new_return(msg);
        if (rep) {
            duo_dbus_bool_t inhibited = (st->nl_conn != NULL) ? 1U : 0U;
            uint32_t cookie = st->nl_cookie;
            if (st->api.msg_append_args(rep,
                                        DUO_DBUS_TYPE_BOOLEAN, &inhibited,
                                        DUO_DBUS_TYPE_UINT32, &cookie,
                                        DUO_DBUS_TYPE_INVALID)) {
                (void)st->api.conn_send(srv_conn, rep, NULL);
            }
            st->api.msg_unref(rep);
        }
        return;
    }

    send_error_reply(st, srv_conn, msg,
                     "org.freedesktop.DBus.Error.UnknownMethod",
                     "Unknown method");
}

int main(void) {
    if (setup_signals() != 0) {
        return 1;
    }

    struct guard_state st;
    memset(&st, 0, sizeof(st));
    if (load_dbus_api(&st.api) != 0) {
        return 1;
    }

    void *err[16];
    memset(err, 0, sizeof(err));
    st.api.error_init(err);

    void *srv_conn = st.api.bus_get_private(DUO_DBUS_BUS_SESSION, err);
    if (!srv_conn) {
        st.api.error_free(err);
        dlclose(st.api.lib);
        return 2;
    }
    st.api.conn_set_exit(srv_conn, 0);

    int req_res = st.api.bus_request_name(
        srv_conn, BUS_NAME, DUO_DBUS_NAME_FLAG_DO_NOT_QUEUE, err);
    if (st.api.error_is_set(err) ||
        (req_res != DUO_DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER &&
         req_res != DUO_DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER)) {
        st.api.error_free(err);
        st.api.conn_close(srv_conn);
        st.api.conn_unref(srv_conn);
        dlclose(st.api.lib);
        return 0; /* Another primary owner already holds the bus name */
    }
    st.api.error_free(err);

    memset(err, 0, sizeof(err));
    st.api.error_init(err);
    st.api.bus_add_match(
        srv_conn,
        "type='signal',sender='org.freedesktop.DBus',"
        "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
        "arg0='org.kde.KWin'",
        err);
    st.api.error_free(err);

    int dbus_fd = -1;
    if (!st.api.conn_get_unix_fd(srv_conn, &dbus_fd) || dbus_fd < 0) {
        st.api.conn_close(srv_conn);
        st.api.conn_unref(srv_conn);
        dlclose(st.api.lib);
        return 3;
    }

    int64_t idle_deadline_ms = monotonic_ms() + STARTUP_IDLE_GRACE_MS;

    while (!g_stop) {
        void *msg = NULL;
        while ((msg = st.api.conn_pop_message(srv_conn)) != NULL) {
            handle_message(&st, srv_conn, msg, &idle_deadline_ms);
            st.api.msg_unref(msg);
            if (g_stop) {
                break;
            }
        }
        st.api.conn_flush(srv_conn);

        if (g_stop || !st.api.conn_is_connected(srv_conn)) {
            break;
        }

        int timeout_ms = -1;
        if (st.nl_conn == NULL) {
            int64_t now = monotonic_ms();
            if (idle_deadline_ms > 0) {
                int64_t rem = idle_deadline_ms - now;
                if (rem <= 0) {
                    break; /* Idle grace elapsed with no fullscreen window -> exit cleanly */
                }
                timeout_ms = (rem > 60000) ? 60000 : (int)rem;
            } else {
                idle_deadline_ms = now + IDLE_EXIT_GRACE_MS;
                timeout_ms = IDLE_EXIT_GRACE_MS;
            }
        }

        struct pollfd pfds[2];
        pfds[0].fd = dbus_fd;
        pfds[0].events = POLLIN;
        pfds[0].revents = 0;
        pfds[1].fd = g_sig_pipe[0];
        pfds[1].events = POLLIN;
        pfds[1].revents = 0;

        int prc = poll(pfds, 2, timeout_ms);
        if (prc < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (prc == 0) {
            /* Timeout reached -> re-check idle_deadline_ms at top of loop */
            continue;
        }
        if (pfds[1].revents & POLLIN) {
            break;
        }
        if (pfds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            if (!st.api.conn_read_write(srv_conn, 0)) {
                break;
            }
        }
    }

    nl_uninhibit(&st);

    memset(err, 0, sizeof(err));
    st.api.error_init(err);
    (void)st.api.bus_release_name(srv_conn, BUS_NAME, err);
    st.api.error_free(err);

    st.api.conn_flush(srv_conn);
    st.api.conn_close(srv_conn);
    st.api.conn_unref(srv_conn);
    dlclose(st.api.lib);

    if (g_sig_pipe[0] >= 0) close(g_sig_pipe[0]);
    if (g_sig_pipe[1] >= 0) close(g_sig_pipe[1]);
    return 0;
}
