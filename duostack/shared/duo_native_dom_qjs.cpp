#include "duo_native_dom.h"

#include <quickjs.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace duoshared {

namespace {

std::uint64_t fnv1a64(std::string_view sv) {
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : sv) {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

struct CachedDocSlot {
    std::uint64_t hash = 0;
    std::uint64_t lastUse = 0;
    std::string html;
    NativeDomDocument doc;
};

constexpr std::size_t kMaxCachedHtmlBytes = 4u * 1024u * 1024u;
constexpr std::size_t kDocCacheSlots = 4;

const NativeDomDocument &getOrParseCachedDoc(std::string_view html, NativeDomDocument &scratch) {
    if (html.size() > kMaxCachedHtmlBytes) {
        scratch.parse(html);
        return scratch;
    }

    thread_local std::array<CachedDocSlot, kDocCacheSlots> s_cache;
    thread_local std::uint64_t s_clock = 0;

    const std::uint64_t h = fnv1a64(html);
    ++s_clock;

    std::size_t evictIdx = 0;
    std::uint64_t oldestUse = s_cache[0].lastUse;

    for (std::size_t i = 0; i < kDocCacheSlots; ++i) {
        CachedDocSlot &slot = s_cache[i];
        if (slot.lastUse > 0 && slot.hash == h && slot.html.size() == html.size() && slot.html == html) {
            slot.lastUse = s_clock;
            return slot.doc;
        }
        if (slot.lastUse < oldestUse) {
            oldestUse = slot.lastUse;
            evictIdx = i;
        }
    }

    CachedDocSlot &target = s_cache[evictIdx];
    target.hash = h;
    target.lastUse = s_clock;
    target.html.assign(html.data(), html.size());
    target.doc.parse(target.html);
    return target.doc;
}

JSValue jsDuoDomQuery(JSContext *ctx, JSValueConst /*this_val*/, int argc, JSValueConst *argv) {
    if (argc < 2)
        return JS_NewArray(ctx);

    std::size_t htmlLen = 0;
    const char *htmlPtr = JS_ToCStringLen(ctx, &htmlLen, argv[0]);
    if (!htmlPtr)
        return JS_EXCEPTION;

    std::size_t selLen = 0;
    const char *selPtr = JS_ToCStringLen(ctx, &selLen, argv[1]);
    if (!selPtr) {
        JS_FreeCString(ctx, htmlPtr);
        return JS_EXCEPTION;
    }

    const std::string_view htmlView(htmlPtr, htmlLen);
    const std::string_view selView(selPtr, selLen);

    NativeDomDocument scratch;
    const NativeDomDocument &doc = getOrParseCachedDoc(htmlView, scratch);
    const std::vector<NativeDomMatch> matches = doc.query(selView);

    JS_FreeCString(ctx, selPtr);
    JS_FreeCString(ctx, htmlPtr);

    JSValue arr = JS_NewArray(ctx);
    if (JS_IsException(arr))
        return arr;

    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(matches.size()); ++i) {
        const NativeDomMatch &m = matches[i];
        JSValue obj = JS_NewObject(ctx);
        if (JS_IsException(obj)) {
            JS_FreeValue(ctx, arr);
            return JS_EXCEPTION;
        }

        JS_SetPropertyStr(ctx, obj, "tag", JS_NewStringLen(ctx, m.tag.data(), m.tag.size()));
        JS_SetPropertyStr(ctx, obj, "text", JS_NewStringLen(ctx, m.text.data(), m.text.size()));
        JS_SetPropertyStr(ctx, obj, "html", JS_NewStringLen(ctx, m.html.data(), m.html.size()));
        JS_SetPropertyStr(ctx, obj, "outerHtml", JS_NewStringLen(ctx, m.outerHtml.data(), m.outerHtml.size()));

        JSValue attrsObj = JS_NewObject(ctx);
        if (!JS_IsException(attrsObj)) {
            for (const auto &kv : m.attrs) {
                JS_SetPropertyStr(ctx,
                                  attrsObj,
                                  kv.first.c_str(),
                                  JS_NewStringLen(ctx, kv.second.data(), kv.second.size()));
            }
            JS_SetPropertyStr(ctx, obj, "attrs", attrsObj);
        }

        JS_SetPropertyUint32(ctx, arr, i, obj);
    }

    return arr;
}

} // namespace

bool registerNativeDomToQuickJs(JSContext *ctx) {
    if (!ctx)
        return false;
    JSValue global = JS_GetGlobalObject(ctx);
    if (JS_IsException(global))
        return false;
    JSValue fn = JS_NewCFunction(ctx, jsDuoDomQuery, "__duoDomQuery", 2);
    if (JS_IsException(fn)) {
        JS_FreeValue(ctx, global);
        return false;
    }
    const int rc = JS_SetPropertyStr(ctx, global, "__duoDomQuery", fn);
    JS_FreeValue(ctx, global);
    return rc >= 0;
}

} // namespace duoshared
