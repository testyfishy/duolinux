#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct JSContext;

namespace duoshared {

struct NativeDomMatch {
    std::string tag;
    std::string text;
    std::string html;      // innerHTML
    std::string outerHtml; // outerHTML
    std::vector<std::pair<std::string, std::string>> attrs;
};

// High-speed pure-C++ HTML5-tolerant arena DOM parser + CSS selector engine.
// Supports: *, tag, .class, #id, compound tag#id.c1.c2, [attr], [attr=val],
// [attr~=val], [attr|=val], [attr^=val], [attr$=val], [attr*=val],
// combinators (A B, A > B, A + B, A ~ B), comma lists (A, B), and
// :first-child, :last-child, :only-child, :nth-child(...), :first-of-type,
// :last-of-type, :empty, :not(...), :contains(...).
class NativeDomDocument {
public:
    NativeDomDocument();
    ~NativeDomDocument();
    NativeDomDocument(NativeDomDocument &&) noexcept;
    NativeDomDocument &operator=(NativeDomDocument &&) noexcept;

    bool parse(std::string_view html);
    std::vector<NativeDomMatch> query(std::string_view selector) const;
    std::string textContent() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

// One-shot HTML parse + CSS query.
std::vector<NativeDomMatch> nativeDomQuery(std::string_view html, std::string_view selector);

// Registers global `__duoDomQuery(html, selector)` on a QuickJS-NG context,
// returning an array of `{tag, text, html, outerHtml, attrs}` objects.
// Uses a thread-local LRU parsed-document cache so repeated queries on the
// same HTML document skip re-tokenization.
bool registerNativeDomToQuickJs(JSContext *ctx);

} // namespace duoshared
