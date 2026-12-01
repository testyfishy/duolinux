#include "duo_native_dom.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>

namespace duoshared {

namespace {

inline char asciiLower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool isAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

std::string toLowerCopy(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv)
        out.push_back(asciiLower(c));
    return out;
}

std::string_view trimView(std::string_view sv) {
    while (!sv.empty() && isAsciiSpace(sv.front()))
        sv.remove_prefix(1);
    while (!sv.empty() && isAsciiSpace(sv.back()))
        sv.remove_suffix(1);
    return sv;
}

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (asciiLower(a[i]) != asciiLower(b[i]))
            return false;
    }
    return true;
}

bool startsWithIgnoreCase(std::string_view s, std::string_view prefix) {
    if (s.size() < prefix.size())
        return false;
    return equalsIgnoreCase(s.substr(0, prefix.size()), prefix);
}

bool endsWithIgnoreCase(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size())
        return false;
    return equalsIgnoreCase(s.substr(s.size() - suffix.size()), suffix);
}

bool containsIgnoreCase(std::string_view haystack, std::string_view needle) {
    if (needle.empty())
        return true;
    if (haystack.size() < needle.size())
        return false;
    const std::size_t limit = haystack.size() - needle.size();
    for (std::size_t i = 0; i <= limit; ++i) {
        if (equalsIgnoreCase(haystack.substr(i, needle.size()), needle))
            return true;
    }
    return false;
}

bool isVoidTag(std::string_view tag) {
    static constexpr std::string_view kVoid[] = {
        "area", "base", "br", "col", "embed", "hr", "img",
        "input", "link", "meta", "param", "source", "track", "wbr",
    };
    for (std::string_view v : kVoid) {
        if (tag == v)
            return true;
    }
    return false;
}

bool isRawTextTag(std::string_view tag) {
    return tag == "script" || tag == "style" || tag == "textarea" || tag == "title";
}

bool shouldAutoClose(std::string_view curTag, std::string_view nextTag) {
    if (curTag == "p") {
        static constexpr std::string_view kClosers[] = {
            "p", "div", "h1", "h2", "h3", "h4", "h5", "h6",
            "ul", "ol", "li", "blockquote", "section", "article", "table",
        };
        for (std::string_view c : kClosers) {
            if (nextTag == c)
                return true;
        }
        return false;
    }
    if (curTag == "li")
        return nextTag == "li";
    if (curTag == "tr")
        return nextTag == "tr";
    if (curTag == "td" || curTag == "th")
        return nextTag == "td" || nextTag == "th";
    if (curTag == "dt" || curTag == "dd")
        return nextTag == "dt" || nextTag == "dd";
    if (curTag == "option")
        return nextTag == "option";
    return false;
}

void appendUtf8Codepoint(std::string &out, std::uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFFu)
        return;
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string decodeEntities(std::string_view input) {
    if (input.find('&') == std::string_view::npos)
        return std::string(input);

    std::string out;
    out.reserve(input.size());
    std::size_t i = 0;
    const std::size_t n = input.size();

    while (i < n) {
        if (input[i] != '&') {
            out.push_back(input[i++]);
            continue;
        }
        const std::size_t semi = input.find(';', i + 1);
        if (semi == std::string_view::npos || semi - i > 12) {
            out.push_back(input[i++]);
            continue;
        }
        const std::string_view code = input.substr(i + 1, semi - i - 1);
        bool decoded = false;
        if (code.size() >= 2 && code[0] == '#') {
            std::uint32_t cp = 0;
            bool ok = true;
            if (code[1] == 'x' || code[1] == 'X') {
                if (code.size() < 3)
                    ok = false;
                for (std::size_t k = 2; ok && k < code.size(); ++k) {
                    const char c = code[k];
                    cp <<= 4;
                    if (c >= '0' && c <= '9')
                        cp |= static_cast<std::uint32_t>(c - '0');
                    else if (c >= 'a' && c <= 'f')
                        cp |= static_cast<std::uint32_t>(10 + (c - 'a'));
                    else if (c >= 'A' && c <= 'F')
                        cp |= static_cast<std::uint32_t>(10 + (c - 'A'));
                    else
                        ok = false;
                }
            } else {
                for (std::size_t k = 1; ok && k < code.size(); ++k) {
                    const char c = code[k];
                    if (c >= '0' && c <= '9')
                        cp = cp * 10u + static_cast<std::uint32_t>(c - '0');
                    else
                        ok = false;
                }
            }
            if (ok && cp > 0 && cp <= 0x10FFFFu) {
                appendUtf8Codepoint(out, cp);
                decoded = true;
            }
        } else {
            struct NamedEnt {
                std::string_view name;
                std::string_view val;
            };
            static constexpr NamedEnt kNamed[] = {
                {"amp", "&"},
                {"lt", "<"},
                {"gt", ">"},
                {"quot", "\""},
                {"apos", "'"},
                {"nbsp", "\xC2\xA0"},
                {"mdash", "\xE2\x80\x94"},
                {"ndash", "\xE2\x80\x93"},
                {"hellip", "\xE2\x80\xA6"},
                {"lsquo", "\xE2\x80\x98"},
                {"rsquo", "\xE2\x80\x99"},
                {"ldquo", "\xE2\x80\x9C"},
                {"rdquo", "\xE2\x80\x9D"},
                {"copy", "\xC2\xA9"},
                {"reg", "\xC2\xAE"},
                {"trade", "\xE2\x84\xA2"},
                {"bull", "\xE2\x80\xA2"},
                {"middot", "\xC2\xB7"},
                {"laquo", "\xC2\xAB"},
                {"raquo", "\xC2\xBB"},
                {"times", "\xC3\x97"},
                {"divide", "\xC3\xB7"},
            };
            for (const NamedEnt &e : kNamed) {
                if (equalsIgnoreCase(code, e.name)) {
                    out.append(e.val);
                    decoded = true;
                    break;
                }
            }
        }

        if (decoded) {
            i = semi + 1;
        } else {
            out.push_back(input[i++]);
        }
    }
    return out;
}

void appendEscapedText(std::string &out, std::string_view s) {
    for (char c : s) {
        switch (c) {
        case '&': out.append("&amp;"); break;
        case '<': out.append("&lt;"); break;
        case '>': out.append("&gt;"); break;
        default: out.push_back(c); break;
        }
    }
}

void appendEscapedAttr(std::string &out, std::string_view s) {
    for (char c : s) {
        switch (c) {
        case '&': out.append("&amp;"); break;
        case '<': out.append("&lt;"); break;
        case '>': out.append("&gt;"); break;
        case '"': out.append("&quot;"); break;
        default: out.push_back(c); break;
        }
    }
}

bool isValidTagName(std::string_view s) {
    if (s.empty())
        return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                        c == ':' || c == '_' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

std::size_t findRawCloseTag(std::string_view html, std::size_t from, std::string_view tag) {
    const std::size_t n = html.size();
    std::size_t pos = from;
    while (pos < n) {
        const std::size_t lt = html.find("</", pos);
        if (lt == std::string_view::npos)
            return std::string_view::npos;
        std::size_t j = lt + 2;
        while (j < n && isAsciiSpace(html[j]))
            ++j;
        if (j + tag.size() <= n && equalsIgnoreCase(html.substr(j, tag.size()), tag)) {
            j += tag.size();
            while (j < n && isAsciiSpace(html[j]))
                ++j;
            if (j < n && html[j] == '>')
                return lt;
        }
        pos = lt + 2;
    }
    return std::string_view::npos;
}

// ============================================================================
// DOM Arena
// ============================================================================

struct DomNode {
    enum class Kind : std::uint8_t { Root, Element, Text };

    Kind kind = Kind::Root;
    int parent = -1;
    int firstChild = -1;
    int lastChild = -1;
    int prevSibling = -1;
    int nextSibling = -1;
    int elementIndexInParent = 0; // 1-based among element siblings
    int elementChildCount = 0;    // count of direct element children
    std::string name;             // lowercased tag for Element; text for Text
    std::string idValue;
    std::string classValue;
    std::vector<std::pair<std::string, std::string>> attrs;
};

// ============================================================================
// CSS Selector AST & Parser
// ============================================================================

struct AttrCondition {
    enum class Op : std::uint8_t { Exists, Equals, Word, Dash, Prefix, Suffix, Substring };
    std::string name;
    Op op = Op::Exists;
    std::string value;
    bool caseInsensitive = false;
};

struct NthExpr {
    int a = 0;
    int b = 0;
    bool valid = false;

    bool matches(int oneBasedIndex) const {
        if (!valid || oneBasedIndex <= 0)
            return false;
        if (a == 0)
            return oneBasedIndex == b;
        const int diff = oneBasedIndex - b;
        if (a > 0)
            return diff >= 0 && (diff % a) == 0;
        return diff <= 0 && (diff % a) == 0;
    }
};

struct PseudoCondition {
    enum class Kind : std::uint8_t {
        FirstChild,
        LastChild,
        OnlyChild,
        NthChild,
        FirstOfType,
        LastOfType,
        Empty,
        Contains,
        Not,
    };
    Kind kind = Kind::FirstChild;
    NthExpr nth;
    std::string arg;
};

struct CompoundSelector {
    bool universal = false;
    std::string tag;
    std::string id;
    std::vector<std::string> classes;
    std::vector<AttrCondition> attrs;
    std::vector<PseudoCondition> pseudos;
};

struct SelectorStep {
    char combinator = 0; // 0 (first), ' ', '>', '+', '~'
    CompoundSelector compound;
};

using ComplexSelector = std::vector<SelectorStep>;

NthExpr parseNthExpr(std::string_view raw) {
    NthExpr res;
    std::string s;
    for (char c : raw) {
        if (!isAsciiSpace(c))
            s.push_back(asciiLower(c));
    }
    if (s.empty())
        return res;
    if (s == "odd") {
        res.a = 2;
        res.b = 1;
        res.valid = true;
        return res;
    }
    if (s == "even") {
        res.a = 2;
        res.b = 0;
        res.valid = true;
        return res;
    }

    const std::size_t nPos = s.find('n');
    auto parseInt = [](std::string_view sv, int &out) -> bool {
        if (sv.empty())
            return false;
        std::size_t idx = 0;
        int sign = 1;
        if (sv[idx] == '+') {
            ++idx;
        } else if (sv[idx] == '-') {
            sign = -1;
            ++idx;
        }
        if (idx >= sv.size())
            return false;
        int val = 0;
        for (; idx < sv.size(); ++idx) {
            if (sv[idx] < '0' || sv[idx] > '9')
                return false;
            val = val * 10 + (sv[idx] - '0');
        }
        out = sign * val;
        return true;
    };

    if (nPos == std::string::npos) {
        int b = 0;
        if (!parseInt(s, b))
            return res;
        res.a = 0;
        res.b = b;
        res.valid = true;
        return res;
    }

    const std::string_view aPart(s.data(), nPos);
    const std::string_view bPart(s.data() + nPos + 1, s.size() - nPos - 1);

    if (aPart.empty() || aPart == "+") {
        res.a = 1;
    } else if (aPart == "-") {
        res.a = -1;
    } else if (!parseInt(aPart, res.a)) {
        return res;
    }

    if (bPart.empty()) {
        res.b = 0;
    } else if (!parseInt(bPart, res.b)) {
        return res;
    }

    res.valid = true;
    return res;
}

bool parseCompound(std::string_view raw, CompoundSelector &out) {
    raw = trimView(raw);
    if (raw.empty())
        return false;
    if (raw == "*") {
        out.universal = true;
        return true;
    }

    std::size_t i = 0;
    const std::size_t n = raw.size();
    while (i < n) {
        const char ch = raw[i];
        if (ch == '*') {
            out.universal = true;
            ++i;
        } else if (ch == '#') {
            const std::size_t start = ++i;
            while (i < n && raw[i] != '.' && raw[i] != '#' && raw[i] != '[' && raw[i] != ':')
                ++i;
            out.id = std::string(raw.substr(start, i - start));
        } else if (ch == '.') {
            const std::size_t start = ++i;
            while (i < n && raw[i] != '.' && raw[i] != '#' && raw[i] != '[' && raw[i] != ':')
                ++i;
            if (i > start)
                out.classes.emplace_back(raw.substr(start, i - start));
        } else if (ch == '[') {
            ++i;
            std::size_t end = i;
            char quote = 0;
            while (end < n) {
                if (quote) {
                    if (raw[end] == quote && (end == i || raw[end - 1] != '\\'))
                        quote = 0;
                } else {
                    if (raw[end] == '"' || raw[end] == '\'')
                        quote = raw[end];
                    else if (raw[end] == ']')
                        break;
                }
                ++end;
            }
            const std::string_view inner = trimView(raw.substr(i, end - i));
            i = (end < n) ? (end + 1) : n;

            if (!inner.empty()) {
                AttrCondition cond;
                std::size_t pos = 0;
                while (pos < inner.size() && !isAsciiSpace(inner[pos]) &&
                       inner[pos] != '=' && inner[pos] != '~' && inner[pos] != '|' &&
                       inner[pos] != '^' && inner[pos] != '$' && inner[pos] != '*') {
                    ++pos;
                }
                cond.name = toLowerCopy(inner.substr(0, pos));
                while (pos < inner.size() && isAsciiSpace(inner[pos]))
                    ++pos;
                if (pos < inner.size()) {
                    if (inner[pos] == '=') {
                        cond.op = AttrCondition::Op::Equals;
                        ++pos;
                    } else if (pos + 1 < inner.size() && inner[pos + 1] == '=') {
                        switch (inner[pos]) {
                        case '~': cond.op = AttrCondition::Op::Word; break;
                        case '|': cond.op = AttrCondition::Op::Dash; break;
                        case '^': cond.op = AttrCondition::Op::Prefix; break;
                        case '$': cond.op = AttrCondition::Op::Suffix; break;
                        case '*': cond.op = AttrCondition::Op::Substring; break;
                        default: break;
                        }
                        pos += 2;
                    }
                    std::string_view valPart = trimView(inner.substr(pos));
                    if (valPart.size() >= 2 && (valPart.front() == '"' || valPart.front() == '\'')) {
                        const char q = valPart.front();
                        const std::size_t closeQ = valPart.find(q, 1);
                        if (closeQ != std::string_view::npos) {
                            cond.value = std::string(valPart.substr(1, closeQ - 1));
                            const std::string_view flags = trimView(valPart.substr(closeQ + 1));
                            if (!flags.empty() && asciiLower(flags.front()) == 'i')
                                cond.caseInsensitive = true;
                        } else {
                            cond.value = std::string(valPart.substr(1));
                        }
                    } else {
                        // Optional trailing whitespace + 'i' flag on unquoted value
                        const std::size_t sp = valPart.find(' ');
                        if (sp != std::string_view::npos) {
                            const std::string_view flags = trimView(valPart.substr(sp + 1));
                            if (!flags.empty() && asciiLower(flags.front()) == 'i')
                                cond.caseInsensitive = true;
                            valPart = valPart.substr(0, sp);
                        }
                        cond.value = std::string(valPart);
                    }
                }
                if (!cond.name.empty())
                    out.attrs.push_back(std::move(cond));
            }
        } else if (ch == ':') {
            ++i;
            if (i < n && raw[i] == ':')
                ++i; // tolerate pseudo-elements
            const std::size_t nameStart = i;
            while (i < n && raw[i] != '(' && raw[i] != '.' && raw[i] != '#' &&
                   raw[i] != '[' && raw[i] != ':') {
                ++i;
            }
            const std::string pName = toLowerCopy(raw.substr(nameStart, i - nameStart));
            std::string_view pArg;
            if (i < n && raw[i] == '(') {
                ++i;
                const std::size_t argStart = i;
                int depth = 1;
                char quote = 0;
                while (i < n && depth > 0) {
                    if (quote) {
                        if (raw[i] == quote && raw[i - 1] != '\\')
                            quote = 0;
                    } else {
                        if (raw[i] == '"' || raw[i] == '\'')
                            quote = raw[i];
                        else if (raw[i] == '(')
                            ++depth;
                        else if (raw[i] == ')')
                            --depth;
                    }
                    ++i;
                }
                pArg = trimView(raw.substr(argStart, (depth == 0 ? i - 1 : i) - argStart));
            }

            PseudoCondition pc;
            if (pName == "first-child") {
                pc.kind = PseudoCondition::Kind::FirstChild;
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "last-child") {
                pc.kind = PseudoCondition::Kind::LastChild;
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "only-child") {
                pc.kind = PseudoCondition::Kind::OnlyChild;
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "nth-child") {
                pc.kind = PseudoCondition::Kind::NthChild;
                pc.nth = parseNthExpr(pArg);
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "first-of-type") {
                pc.kind = PseudoCondition::Kind::FirstOfType;
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "last-of-type") {
                pc.kind = PseudoCondition::Kind::LastOfType;
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "empty") {
                pc.kind = PseudoCondition::Kind::Empty;
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "contains") {
                pc.kind = PseudoCondition::Kind::Contains;
                if (pArg.size() >= 2 &&
                    ((pArg.front() == '"' && pArg.back() == '"') ||
                     (pArg.front() == '\'' && pArg.back() == '\''))) {
                    pArg = pArg.substr(1, pArg.size() - 2);
                }
                pc.arg = std::string(pArg);
                out.pseudos.push_back(std::move(pc));
            } else if (pName == "not") {
                pc.kind = PseudoCondition::Kind::Not;
                pc.arg = std::string(pArg);
                out.pseudos.push_back(std::move(pc));
            }
        } else {
            const std::size_t start = i;
            while (i < n && raw[i] != '.' && raw[i] != '#' && raw[i] != '[' && raw[i] != ':')
                ++i;
            out.tag = toLowerCopy(raw.substr(start, i - start));
        }
    }
    return true;
}

std::vector<std::string_view> splitCommaSelectors(std::string_view selector) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    int parenDepth = 0;
    int bracketDepth = 0;
    char quote = 0;

    for (std::size_t i = 0; i < selector.size(); ++i) {
        const char ch = selector[i];
        if (quote) {
            if (ch == quote && (i == 0 || selector[i - 1] != '\\'))
                quote = 0;
            continue;
        }
        if (ch == '"' || ch == '\'') {
            quote = ch;
            continue;
        }
        if (ch == '(')
            ++parenDepth;
        else if (ch == ')' && parenDepth > 0)
            --parenDepth;
        else if (ch == '[')
            ++bracketDepth;
        else if (ch == ']' && bracketDepth > 0)
            --bracketDepth;
        else if (ch == ',' && parenDepth == 0 && bracketDepth == 0) {
            const std::string_view part = trimView(selector.substr(start, i - start));
            if (!part.empty())
                parts.push_back(part);
            start = i + 1;
        }
    }

    const std::string_view tail = trimView(selector.substr(start));
    if (!tail.empty())
        parts.push_back(tail);
    return parts;
}

ComplexSelector parseComplexSelector(std::string_view sel) {
    ComplexSelector steps;
    sel = trimView(sel);
    std::size_t i = 0;
    const std::size_t n = sel.size();
    char pendingComb = ' ';

    while (i < n) {
        while (i < n && isAsciiSpace(sel[i]))
            ++i;
        if (i >= n)
            break;

        if (sel[i] == '>' || sel[i] == '+' || sel[i] == '~') {
            pendingComb = sel[i++];
            while (i < n && isAsciiSpace(sel[i]))
                ++i;
        }

        const std::size_t start = i;
        int parenDepth = 0;
        int bracketDepth = 0;
        char quote = 0;
        while (i < n) {
            const char ch = sel[i];
            if (quote) {
                if (ch == quote && (i == 0 || sel[i - 1] != '\\'))
                    quote = 0;
                ++i;
                continue;
            }
            if (ch == '"' || ch == '\'') {
                quote = ch;
                ++i;
                continue;
            }
            if (ch == '(')
                ++parenDepth;
            else if (ch == ')' && parenDepth > 0)
                --parenDepth;
            else if (ch == '[')
                ++bracketDepth;
            else if (ch == ']' && bracketDepth > 0)
                --bracketDepth;
            if (parenDepth == 0 && bracketDepth == 0 &&
                (isAsciiSpace(ch) || ch == '>' || ch == '+' || ch == '~')) {
                break;
            }
            ++i;
        }

        const std::string_view token = trimView(sel.substr(start, i - start));
        if (!token.empty()) {
            SelectorStep step;
            step.combinator = steps.empty() ? 0 : pendingComb;
            if (!parseCompound(token, step.compound))
                return {};
            steps.push_back(std::move(step));
            pendingComb = ' ';
        }
    }

    return steps;
}

} // namespace

// ============================================================================
// NativeDomDocument::Impl
// ============================================================================

struct NativeDomDocument::Impl {
    std::vector<DomNode> nodes;

    void reset() {
        nodes.clear();
        DomNode root;
        root.kind = DomNode::Kind::Root;
        nodes.push_back(std::move(root));
    }

    int appendNode(int parentIdx, DomNode node) {
        const int idx = static_cast<int>(nodes.size());
        node.parent = parentIdx;
        DomNode &parent = nodes[static_cast<std::size_t>(parentIdx)];
        if (node.kind == DomNode::Kind::Element) {
            ++parent.elementChildCount;
            node.elementIndexInParent = parent.elementChildCount;
        }
        node.prevSibling = parent.lastChild;
        if (parent.lastChild >= 0)
            nodes[static_cast<std::size_t>(parent.lastChild)].nextSibling = idx;
        else
            parent.firstChild = idx;
        parent.lastChild = idx;
        nodes.push_back(std::move(node));
        return idx;
    }

    void parseAttributes(std::string_view raw, DomNode &node) {
        std::size_t i = 0;
        const std::size_t n = raw.size();
        while (i < n) {
            while (i < n && (isAsciiSpace(raw[i]) || raw[i] == '/'))
                ++i;
            if (i >= n)
                break;
            const std::size_t nameStart = i;
            while (i < n && !isAsciiSpace(raw[i]) && raw[i] != '=' && raw[i] != '/' && raw[i] != '>')
                ++i;
            if (i == nameStart) {
                ++i;
                continue;
            }
            std::string attrName = toLowerCopy(raw.substr(nameStart, i - nameStart));
            while (i < n && isAsciiSpace(raw[i]))
                ++i;

            std::string attrVal;
            if (i < n && raw[i] == '=') {
                ++i;
                while (i < n && isAsciiSpace(raw[i]))
                    ++i;
                if (i < n && (raw[i] == '"' || raw[i] == '\'')) {
                    const char q = raw[i++];
                    const std::size_t valStart = i;
                    while (i < n && raw[i] != q)
                        ++i;
                    attrVal = decodeEntities(raw.substr(valStart, i - valStart));
                    if (i < n && raw[i] == q)
                        ++i;
                } else {
                    const std::size_t valStart = i;
                    while (i < n && !isAsciiSpace(raw[i]) && raw[i] != '>')
                        ++i;
                    attrVal = decodeEntities(raw.substr(valStart, i - valStart));
                }
            }

            if (attrName == "id")
                node.idValue = attrVal;
            else if (attrName == "class")
                node.classValue = attrVal;

            bool updated = false;
            for (auto &kv : node.attrs) {
                if (kv.first == attrName) {
                    kv.second = attrVal;
                    updated = true;
                    break;
                }
            }
            if (!updated)
                node.attrs.emplace_back(std::move(attrName), std::move(attrVal));
        }
    }

    void parseHtml(std::string_view html) {
        reset();
        nodes.reserve(std::max<std::size_t>(64, html.size() / 24));

        std::vector<int> stack;
        stack.reserve(64);
        stack.push_back(0); // root

        auto pushText = [&](std::string text) {
            if (text.empty())
                return;
            DomNode t;
            t.kind = DomNode::Kind::Text;
            t.name = std::move(text);
            appendNode(stack.back(), std::move(t));
        };

        std::size_t i = 0;
        const std::size_t len = html.size();

        while (i < len) {
            const std::size_t lt = html.find('<', i);
            if (lt == std::string_view::npos) {
                pushText(decodeEntities(html.substr(i)));
                break;
            }
            if (lt > i)
                pushText(decodeEntities(html.substr(i, lt - i)));

            if (lt + 4 <= len && html.substr(lt, 4) == "<!--") {
                const std::size_t end = html.find("-->", lt + 4);
                i = (end == std::string_view::npos) ? len : (end + 3);
                continue;
            }
            if (lt + 9 <= len && html.substr(lt, 9) == "<![CDATA[") {
                const std::size_t end = html.find("]]>", lt + 9);
                const std::size_t endPos = (end == std::string_view::npos) ? len : end;
                pushText(std::string(html.substr(lt + 9, endPos - (lt + 9))));
                i = (end == std::string_view::npos) ? len : (end + 3);
                continue;
            }
            if (lt + 1 < len && (html[lt + 1] == '!' || html[lt + 1] == '?')) {
                const std::size_t gt = html.find('>', lt + 2);
                i = (gt == std::string_view::npos) ? len : (gt + 1);
                continue;
            }

            std::size_t gt = lt + 1;
            char quote = 0;
            while (gt < len) {
                const char ch = html[gt];
                if (quote) {
                    if (ch == quote)
                        quote = 0;
                } else {
                    if (ch == '"' || ch == '\'')
                        quote = ch;
                    else if (ch == '>')
                        break;
                }
                ++gt;
            }
            if (gt >= len) {
                pushText(decodeEntities(html.substr(lt)));
                break;
            }

            const std::string_view inside = trimView(html.substr(lt + 1, gt - (lt + 1)));
            i = gt + 1;
            if (inside.empty())
                continue;

            if (inside.front() == '/') {
                std::string_view closePart = trimView(inside.substr(1));
                std::size_t sp = 0;
                while (sp < closePart.size() && !isAsciiSpace(closePart[sp]))
                    ++sp;
                const std::string closeName = toLowerCopy(closePart.substr(0, sp));
                if (!closeName.empty() && !isVoidTag(closeName)) {
                    for (std::size_t k = stack.size(); k-- > 1;) {
                        if (nodes[static_cast<std::size_t>(stack[k])].name == closeName) {
                            stack.resize(k);
                            break;
                        }
                    }
                }
                continue;
            }

            const bool selfClose = (!inside.empty() && inside.back() == '/');
            const std::string_view cleanInside = selfClose
                                                     ? trimView(inside.substr(0, inside.size() - 1))
                                                     : inside;
            std::size_t sp = 0;
            while (sp < cleanInside.size() && !isAsciiSpace(cleanInside[sp]))
                ++sp;
            const std::string tagName = toLowerCopy(cleanInside.substr(0, sp));
            if (!isValidTagName(tagName)) {
                std::string literal;
                literal.reserve(inside.size() + 2);
                literal.push_back('<');
                literal.append(inside);
                literal.push_back('>');
                pushText(std::move(literal));
                continue;
            }

            const int curIdx = stack.back();
            if (nodes[static_cast<std::size_t>(curIdx)].kind == DomNode::Kind::Element &&
                shouldAutoClose(nodes[static_cast<std::size_t>(curIdx)].name, tagName)) {
                stack.pop_back();
            }

            DomNode elem;
            elem.kind = DomNode::Kind::Element;
            elem.name = tagName;
            if (sp < cleanInside.size())
                parseAttributes(cleanInside.substr(sp + 1), elem);

            const int elemIdx = appendNode(stack.back(), std::move(elem));
            if (!selfClose && !isVoidTag(tagName)) {
                stack.push_back(elemIdx);
                if (isRawTextTag(tagName)) {
                    const std::size_t closeAt = findRawCloseTag(html, i, tagName);
                    if (closeAt != std::string_view::npos) {
                        if (closeAt > i)
                            pushText(std::string(html.substr(i, closeAt - i)));
                        stack.pop_back();
                        const std::size_t closeGt = html.find('>', closeAt + 2);
                        i = (closeGt == std::string_view::npos) ? len : (closeGt + 1);
                    }
                }
            }
        }
    }

    void collectText(int nodeIdx, std::string &out) const {
        const DomNode &node = nodes[static_cast<std::size_t>(nodeIdx)];
        if (node.kind == DomNode::Kind::Text) {
            out.append(node.name);
            return;
        }
        for (int ch = node.firstChild; ch >= 0; ch = nodes[static_cast<std::size_t>(ch)].nextSibling)
            collectText(ch, out);
    }

    void serializeNode(int nodeIdx, std::string &out) const {
        const DomNode &node = nodes[static_cast<std::size_t>(nodeIdx)];
        if (node.kind == DomNode::Kind::Text) {
            appendEscapedText(out, node.name);
            return;
        }
        if (node.kind == DomNode::Kind::Root) {
            for (int ch = node.firstChild; ch >= 0; ch = nodes[static_cast<std::size_t>(ch)].nextSibling)
                serializeNode(ch, out);
            return;
        }
        out.push_back('<');
        out.append(node.name);
        for (const auto &kv : node.attrs) {
            out.push_back(' ');
            out.append(kv.first);
            out.append("=\"");
            appendEscapedAttr(out, kv.second);
            out.push_back('"');
        }
        out.push_back('>');
        if (isVoidTag(node.name))
            return;
        for (int ch = node.firstChild; ch >= 0; ch = nodes[static_cast<std::size_t>(ch)].nextSibling)
            serializeNode(ch, out);
        out.append("</");
        out.append(node.name);
        out.push_back('>');
    }

    void serializeInnerHtml(int nodeIdx, std::string &out) const {
        const DomNode &node = nodes[static_cast<std::size_t>(nodeIdx)];
        for (int ch = node.firstChild; ch >= 0; ch = nodes[static_cast<std::size_t>(ch)].nextSibling)
            serializeNode(ch, out);
    }

    const std::string *findAttr(const DomNode &node, std::string_view name) const {
        for (const auto &kv : node.attrs) {
            if (kv.first == name)
                return &kv.second;
        }
        return nullptr;
    }

    bool hasClassToken(std::string_view classAttr, std::string_view wanted) const {
        if (classAttr.empty() || wanted.empty())
            return false;
        std::size_t i = 0;
        const std::size_t n = classAttr.size();
        while (i < n) {
            while (i < n && isAsciiSpace(classAttr[i]))
                ++i;
            const std::size_t start = i;
            while (i < n && !isAsciiSpace(classAttr[i]))
                ++i;
            if (i > start && classAttr.substr(start, i - start) == wanted)
                return true;
        }
        return false;
    }

    bool matchesAttr(const DomNode &node, const AttrCondition &cond) const {
        const std::string *valPtr = findAttr(node, cond.name);
        if (!valPtr)
            return false;
        if (cond.op == AttrCondition::Op::Exists)
            return true;

        const std::string_view actual = *valPtr;
        const std::string_view target = cond.value;

        auto eq = [&](std::string_view a, std::string_view b) {
            return cond.caseInsensitive ? equalsIgnoreCase(a, b) : (a == b);
        };

        switch (cond.op) {
        case AttrCondition::Op::Exists:
            return true;
        case AttrCondition::Op::Equals:
            return eq(actual, target);
        case AttrCondition::Op::Word: {
            if (target.empty())
                return false;
            std::size_t i = 0;
            while (i < actual.size()) {
                while (i < actual.size() && isAsciiSpace(actual[i]))
                    ++i;
                const std::size_t start = i;
                while (i < actual.size() && !isAsciiSpace(actual[i]))
                    ++i;
                if (i > start && eq(actual.substr(start, i - start), target))
                    return true;
            }
            return false;
        }
        case AttrCondition::Op::Dash:
            if (eq(actual, target))
                return true;
            return actual.size() > target.size() &&
                   actual[target.size()] == '-' &&
                   eq(actual.substr(0, target.size()), target);
        case AttrCondition::Op::Prefix:
            if (target.empty())
                return false;
            return cond.caseInsensitive ? startsWithIgnoreCase(actual, target)
                                        : (actual.size() >= target.size() && actual.substr(0, target.size()) == target);
        case AttrCondition::Op::Suffix:
            if (target.empty())
                return false;
            return cond.caseInsensitive ? endsWithIgnoreCase(actual, target)
                                        : (actual.size() >= target.size() &&
                                           actual.substr(actual.size() - target.size()) == target);
        case AttrCondition::Op::Substring:
            if (target.empty())
                return false;
            return cond.caseInsensitive ? containsIgnoreCase(actual, target)
                                        : (actual.find(target) != std::string_view::npos);
        }
        return false;
    }

    bool matchesCompound(int nodeIdx, const CompoundSelector &sel) const {
        const DomNode &node = nodes[static_cast<std::size_t>(nodeIdx)];
        if (node.kind != DomNode::Kind::Element)
            return false;

        if (!sel.tag.empty() && node.name != sel.tag)
            return false;
        if (!sel.id.empty() && node.idValue != sel.id)
            return false;
        for (const std::string &cls : sel.classes) {
            if (!hasClassToken(node.classValue, cls))
                return false;
        }
        for (const AttrCondition &ac : sel.attrs) {
            if (!matchesAttr(node, ac))
                return false;
        }

        for (const PseudoCondition &pc : sel.pseudos) {
            switch (pc.kind) {
            case PseudoCondition::Kind::FirstChild:
                if (node.elementIndexInParent != 1)
                    return false;
                break;
            case PseudoCondition::Kind::LastChild: {
                if (node.parent < 0)
                    return false;
                const DomNode &par = nodes[static_cast<std::size_t>(node.parent)];
                if (node.elementIndexInParent != par.elementChildCount)
                    return false;
                break;
            }
            case PseudoCondition::Kind::OnlyChild: {
                if (node.parent < 0)
                    return false;
                const DomNode &par = nodes[static_cast<std::size_t>(node.parent)];
                if (par.elementChildCount != 1)
                    return false;
                break;
            }
            case PseudoCondition::Kind::NthChild:
                if (!pc.nth.matches(node.elementIndexInParent))
                    return false;
                break;
            case PseudoCondition::Kind::FirstOfType: {
                for (int s = node.prevSibling; s >= 0; s = nodes[static_cast<std::size_t>(s)].prevSibling) {
                    const DomNode &sib = nodes[static_cast<std::size_t>(s)];
                    if (sib.kind == DomNode::Kind::Element && sib.name == node.name)
                        return false;
                }
                break;
            }
            case PseudoCondition::Kind::LastOfType: {
                for (int s = node.nextSibling; s >= 0; s = nodes[static_cast<std::size_t>(s)].nextSibling) {
                    const DomNode &sib = nodes[static_cast<std::size_t>(s)];
                    if (sib.kind == DomNode::Kind::Element && sib.name == node.name)
                        return false;
                }
                break;
            }
            case PseudoCondition::Kind::Empty: {
                if (node.firstChild >= 0) {
                    for (int ch = node.firstChild; ch >= 0; ch = nodes[static_cast<std::size_t>(ch)].nextSibling) {
                        const DomNode &c = nodes[static_cast<std::size_t>(ch)];
                        if (c.kind == DomNode::Kind::Element ||
                            (c.kind == DomNode::Kind::Text && !c.name.empty())) {
                            return false;
                        }
                    }
                }
                break;
            }
            case PseudoCondition::Kind::Contains: {
                std::string txt;
                collectText(nodeIdx, txt);
                if (txt.find(pc.arg) == std::string::npos)
                    return false;
                break;
            }
            case PseudoCondition::Kind::Not: {
                const auto subParts = splitCommaSelectors(pc.arg);
                for (std::string_view sp : subParts) {
                    const ComplexSelector sub = parseComplexSelector(sp);
                    if (!sub.empty() && matchesComplex(nodeIdx, sub, static_cast<int>(sub.size()) - 1))
                        return false;
                }
                break;
            }
            }
        }
        return true;
    }

    bool matchesComplex(int nodeIdx, const ComplexSelector &steps, int stepIdx) const {
        if (nodeIdx < 0 || stepIdx < 0)
            return false;
        if (!matchesCompound(nodeIdx, steps[static_cast<std::size_t>(stepIdx)].compound))
            return false;
        if (stepIdx == 0)
            return true;

        const char comb = steps[static_cast<std::size_t>(stepIdx)].combinator;
        const DomNode &node = nodes[static_cast<std::size_t>(nodeIdx)];

        if (comb == '>') {
            return node.parent > 0 && matchesComplex(node.parent, steps, stepIdx - 1);
        }
        if (comb == ' ') {
            for (int anc = node.parent; anc > 0; anc = nodes[static_cast<std::size_t>(anc)].parent) {
                if (matchesComplex(anc, steps, stepIdx - 1))
                    return true;
            }
            return false;
        }
        if (comb == '+') {
            for (int s = node.prevSibling; s >= 0; s = nodes[static_cast<std::size_t>(s)].prevSibling) {
                if (nodes[static_cast<std::size_t>(s)].kind == DomNode::Kind::Element)
                    return matchesComplex(s, steps, stepIdx - 1);
            }
            return false;
        }
        if (comb == '~') {
            for (int s = node.prevSibling; s >= 0; s = nodes[static_cast<std::size_t>(s)].prevSibling) {
                if (nodes[static_cast<std::size_t>(s)].kind == DomNode::Kind::Element &&
                    matchesComplex(s, steps, stepIdx - 1)) {
                    return true;
                }
            }
            return false;
        }
        return false;
    }
};

// ============================================================================
// NativeDomDocument public methods
// ============================================================================

NativeDomDocument::NativeDomDocument() : m_impl(std::make_unique<Impl>()) {
    m_impl->reset();
}

NativeDomDocument::~NativeDomDocument() = default;
NativeDomDocument::NativeDomDocument(NativeDomDocument &&) noexcept = default;
NativeDomDocument &NativeDomDocument::operator=(NativeDomDocument &&) noexcept = default;

bool NativeDomDocument::parse(std::string_view html) {
    m_impl->parseHtml(html);
    return true;
}

std::string NativeDomDocument::textContent() const {
    std::string out;
    if (m_impl && !m_impl->nodes.empty())
        m_impl->collectText(0, out);
    return out;
}

std::vector<NativeDomMatch> NativeDomDocument::query(std::string_view selector) const {
    std::vector<NativeDomMatch> out;
    if (!m_impl || m_impl->nodes.size() <= 1)
        return out;

    const auto parts = splitCommaSelectors(selector);
    if (parts.empty())
        return out;

    std::vector<ComplexSelector> compiled;
    compiled.reserve(parts.size());
    for (std::string_view part : parts) {
        ComplexSelector cs = parseComplexSelector(part);
        if (!cs.empty())
            compiled.push_back(std::move(cs));
    }
    if (compiled.empty())
        return out;

    const int totalNodes = static_cast<int>(m_impl->nodes.size());
    for (int idx = 1; idx < totalNodes; ++idx) {
        const DomNode &node = m_impl->nodes[static_cast<std::size_t>(idx)];
        if (node.kind != DomNode::Kind::Element)
            continue;

        bool matched = false;
        for (const ComplexSelector &cs : compiled) {
            if (m_impl->matchesComplex(idx, cs, static_cast<int>(cs.size()) - 1)) {
                matched = true;
                break;
            }
        }
        if (!matched)
            continue;

        NativeDomMatch m;
        m.tag = node.name;
        m_impl->collectText(idx, m.text);
        m_impl->serializeInnerHtml(idx, m.html);
        m_impl->serializeNode(idx, m.outerHtml);
        m.attrs = node.attrs;
        out.push_back(std::move(m));
    }

    return out;
}

std::vector<NativeDomMatch> nativeDomQuery(std::string_view html, std::string_view selector) {
    NativeDomDocument doc;
    doc.parse(html);
    return doc.query(selector);
}

} // namespace duoshared
