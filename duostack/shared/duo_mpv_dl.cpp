#include "duo_mpv_dl.h"

#include <dlfcn.h>
#include <mutex>

namespace duoshared {

namespace {

template <typename FnPtr>
bool loadSym(void *handle, const char *name, FnPtr &out) {
    out = reinterpret_cast<FnPtr>(::dlsym(handle, name));
    return out != nullptr;
}

} // namespace

const MpvApi *mpvApi() {
    static std::once_flag s_once;
    static MpvApi s_api{};
    static bool s_ok = false;

    std::call_once(s_once, []() {
        static constexpr const char *kCandidates[] = {
            "libmpv.so.2",
            "libmpv.so",
            "libmpv.so.1",
        };
        void *handle = nullptr;
        for (const char *soname : kCandidates) {
            handle = ::dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
            if (handle)
                break;
        }
        if (!handle)
            return;

        bool ok = true;
        ok &= loadSym(handle, "mpv_create", s_api.create);
        ok &= loadSym(handle, "mpv_initialize", s_api.initialize);
        ok &= loadSym(handle, "mpv_terminate_destroy", s_api.terminate_destroy);
        ok &= loadSym(handle, "mpv_error_string", s_api.error_string);
        ok &= loadSym(handle, "mpv_set_option_string", s_api.set_option_string);
        ok &= loadSym(handle, "mpv_set_property", s_api.set_property);
        ok &= loadSym(handle, "mpv_set_property_async", s_api.set_property_async);
        ok &= loadSym(handle, "mpv_set_property_string", s_api.set_property_string);
        ok &= loadSym(handle, "mpv_get_property", s_api.get_property);
        ok &= loadSym(handle, "mpv_observe_property", s_api.observe_property);
        ok &= loadSym(handle, "mpv_command_async", s_api.command_async);
        ok &= loadSym(handle, "mpv_set_wakeup_callback", s_api.set_wakeup_callback);
        ok &= loadSym(handle, "mpv_wait_event", s_api.wait_event);
        ok &= loadSym(handle, "mpv_render_context_create", s_api.render_context_create);
        ok &= loadSym(handle, "mpv_render_context_free", s_api.render_context_free);
        ok &= loadSym(handle, "mpv_render_context_render", s_api.render_context_render);
        ok &= loadSym(handle, "mpv_render_context_set_update_callback", s_api.render_context_set_update_callback);
        ok &= loadSym(handle, "mpv_render_context_update", s_api.render_context_update);

        if (!ok) {
            ::dlclose(handle);
            s_api = MpvApi{};
            return;
        }
        s_ok = true;
    });

    return s_ok ? &s_api : nullptr;
}

} // namespace duoshared
