#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QPair>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <cstdint>
#include <cstring>

namespace duosteam::pb {

// ---------------------------------------------------------------------------
// Minimal C++20 Protobuf Wire Encoder / Decoder (zero external protobuf dep)
// ---------------------------------------------------------------------------

inline void pbAppendVarint(QByteArray &out, quint64 v) {
    while (true) {
        const unsigned char b = static_cast<unsigned char>(v & 0x7Fu);
        v >>= 7;
        if (v != 0) {
            out.append(static_cast<char>(b | 0x80u));
        } else {
            out.append(static_cast<char>(b));
            break;
        }
    }
}

inline void pbAppendTag(QByteArray &out, quint32 fieldNum, quint32 wireType) {
    pbAppendVarint(out, (static_cast<quint64>(fieldNum) << 3) | (wireType & 0x7u));
}

inline void pbAppendBytes(QByteArray &out, quint32 fieldNum, const QByteArray &data) {
    pbAppendTag(out, fieldNum, 2);
    pbAppendVarint(out, static_cast<quint64>(data.size()));
    out.append(data);
}

inline void pbAppendString(QByteArray &out, quint32 fieldNum, const QString &str) {
    pbAppendBytes(out, fieldNum, str.toUtf8());
}

inline void pbAppendVarintField(QByteArray &out, quint32 fieldNum, quint64 v) {
    pbAppendTag(out, fieldNum, 0);
    pbAppendVarint(out, v);
}

// Standard protobuf int32/uint32 negative-capable two's-complement varint (e.g. client_os_type = -203).
inline void pbAppendInt32Field(QByteArray &out, quint32 fieldNum, qint32 v) {
    pbAppendTag(out, fieldNum, 0);
    pbAppendVarint(out, static_cast<quint64>(static_cast<qint64>(v)));
}

// Protobuf zigzag sint32 varint.
inline void pbAppendSint32Field(QByteArray &out, quint32 fieldNum, qint32 v) {
    pbAppendTag(out, fieldNum, 0);
    const quint32 zz = (static_cast<quint32>(v) << 1) ^ static_cast<quint32>(v >> 31);
    pbAppendVarint(out, static_cast<quint64>(zz));
}

inline void pbAppendBoolField(QByteArray &out, quint32 fieldNum, bool v) {
    pbAppendTag(out, fieldNum, 0);
    pbAppendVarint(out, v ? 1ULL : 0ULL);
}

inline void pbAppendFixed32Field(QByteArray &out, quint32 fieldNum, quint32 v) {
    pbAppendTag(out, fieldNum, 5);
    for (int i = 0; i < 4; ++i)
        out.append(static_cast<char>((v >> (i * 8)) & 0xFFu));
}

inline void pbAppendFixed64Field(QByteArray &out, quint32 fieldNum, quint64 v) {
    pbAppendTag(out, fieldNum, 1);
    for (int i = 0; i < 8; ++i)
        out.append(static_cast<char>((v >> (i * 8)) & 0xFFu));
}

inline bool pbReadVarint(const QByteArray &buf, int &pos, quint64 &outVal) {
    outVal = 0;
    int shift = 0;
    while (pos < buf.size() && shift < 64) {
        const unsigned char b = static_cast<unsigned char>(buf.at(pos++));
        outVal |= static_cast<quint64>(b & 0x7Fu) << shift;
        if ((b & 0x80u) == 0)
            return true;
        shift += 7;
    }
    return false;
}

struct PbField {
    quint32 fieldNum = 0;
    quint32 wireType = 0;
    quint64 varintVal = 0;
    quint32 fixed32Val = 0;
    quint64 fixed64Val = 0;
    QByteArray bytesVal;
};

inline QVector<PbField> pbDecodeMessage(const QByteArray &buf) {
    QVector<PbField> fields;
    int pos = 0;
    while (pos < buf.size()) {
        quint64 tag = 0;
        if (!pbReadVarint(buf, pos, tag))
            break;
        PbField f;
        f.fieldNum = static_cast<quint32>(tag >> 3);
        f.wireType = static_cast<quint32>(tag & 0x7u);
        if (f.wireType == 0) {
            if (!pbReadVarint(buf, pos, f.varintVal))
                break;
        } else if (f.wireType == 1) {
            if (pos + 8 > buf.size())
                break;
            quint64 v = 0;
            for (int i = 0; i < 8; ++i)
                v |= static_cast<quint64>(static_cast<unsigned char>(buf.at(pos + i))) << (i * 8);
            f.fixed64Val = v;
            pos += 8;
        } else if (f.wireType == 2) {
            quint64 len = 0;
            if (!pbReadVarint(buf, pos, len) || len > static_cast<quint64>(buf.size() - pos))
                break;
            f.bytesVal = buf.mid(pos, static_cast<int>(len));
            pos += static_cast<int>(len);
        } else if (f.wireType == 5) {
            if (pos + 4 > buf.size())
                break;
            quint32 v = 0;
            for (int i = 0; i < 4; ++i)
                v |= static_cast<quint32>(static_cast<unsigned char>(buf.at(pos + i))) << (i * 8);
            f.fixed32Val = v;
            pos += 4;
        } else {
            break;
        }
        fields.append(f);
    }
    return fields;
}

inline float fixed32ToFloat(quint32 raw) {
    float f = 0.0f;
    std::memcpy(&f, &raw, sizeof(f));
    return f;
}

// ---------------------------------------------------------------------------
// Recursive Valve KeyValues Text-VDF Parser (for PICS AppInfo "ufs" blocks)
// ---------------------------------------------------------------------------

struct VdfNode {
    bool isObject = false;
    QString value;
    QVector<QPair<QString, VdfNode>> children;

    const VdfNode *findChild(const QString &key, Qt::CaseSensitivity cs = Qt::CaseInsensitive) const {
        if (!isObject)
            return nullptr;
        for (const auto &kv : children) {
            if (kv.first.compare(key, cs) == 0)
                return &kv.second;
        }
        return nullptr;
    }

    QJsonValue toJsonValue() const {
        if (!isObject)
            return QJsonValue(value);
        QJsonObject obj;
        for (const auto &kv : children)
            obj.insert(kv.first, kv.second.toJsonValue());
        return obj;
    }
};

namespace detail {

inline void vdfSkipWsAndComments(const QByteArray &src, int &pos) {
    const int n = static_cast<int>(src.size());
    while (pos < n) {
        const unsigned char c = static_cast<unsigned char>(src.at(pos));
        if (c == '\0') {
            pos = n;
            return;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            ++pos;
            continue;
        }
        if (c == '/' && pos + 1 < n && src.at(pos + 1) == '/') {
            pos += 2;
            while (pos < n && src.at(pos) != '\n' && src.at(pos) != '\0')
                ++pos;
            continue;
        }
        break;
    }
}

inline bool vdfReadToken(const QByteArray &src, int &pos, QString &outTok) {
    vdfSkipWsAndComments(src, pos);
    const int n = static_cast<int>(src.size());
    if (pos >= n)
        return false;
    const char c = src.at(pos);
    if (c == '{' || c == '}' || c == '\0')
        return false;

    if (c == '"') {
        ++pos;
        QByteArray raw;
        while (pos < n) {
            const char ch = src.at(pos++);
            if (ch == '\0')
                break;
            if (ch == '"') {
                outTok = QString::fromUtf8(raw);
                return true;
            }
            if (ch == '\\' && pos < n) {
                const char esc = src.at(pos++);
                switch (esc) {
                case 'n': raw.append('\n'); break;
                case 't': raw.append('\t'); break;
                case 'r': raw.append('\r'); break;
                case '\\': raw.append('\\'); break;
                case '"': raw.append('"'); break;
                default: raw.append(esc); break;
                }
            } else {
                raw.append(ch);
            }
        }
        outTok = QString::fromUtf8(raw);
        return true;
    }

    const int start = pos;
    while (pos < n) {
        const unsigned char ch = static_cast<unsigned char>(src.at(pos));
        if (ch == '\0' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' ||
            ch == '{' || ch == '}' || ch == '"') {
            break;
        }
        ++pos;
    }
    if (pos == start)
        return false;
    outTok = QString::fromUtf8(src.constData() + start, pos - start);
    return true;
}

inline bool vdfParseObjectBody(const QByteArray &src, int &pos, VdfNode &outNode, int depth, bool expectClosingBrace) {
    constexpr int kMaxVdfDepth = 64;
    if (depth > kMaxVdfDepth)
        return false;
    outNode.isObject = true;
    const int n = static_cast<int>(src.size());

    while (pos < n) {
        vdfSkipWsAndComments(src, pos);
        if (pos >= n)
            return !expectClosingBrace;
        if (src.at(pos) == '}') {
            if (expectClosingBrace) {
                ++pos;
                return true;
            }
            ++pos;
            continue;
        }

        QString key;
        if (!vdfReadToken(src, pos, key))
            return false;

        vdfSkipWsAndComments(src, pos);
        if (pos >= n)
            return false;

        VdfNode child;
        if (src.at(pos) == '{') {
            ++pos;
            if (!vdfParseObjectBody(src, pos, child, depth + 1, true))
                return false;
        } else {
            QString val;
            if (!vdfReadToken(src, pos, val))
                return false;
            child.isObject = false;
            child.value = val;
        }

        // Replace existing key if duplicated (case-sensitive), else append preserving order.
        bool replaced = false;
        for (auto &kv : outNode.children) {
            if (kv.first == key) {
                kv.second = std::move(child);
                replaced = true;
                break;
            }
        }
        if (!replaced)
            outNode.children.append(qMakePair(std::move(key), std::move(child)));
    }
    return !expectClosingBrace;
}

} // namespace detail

inline VdfNode parseTextVdf(const QByteArray &raw) {
    VdfNode root;
    root.isObject = true;
    int pos = 0;
    // Strip UTF-8 BOM if present.
    if (raw.size() >= 3 &&
        static_cast<unsigned char>(raw.at(0)) == 0xEFu &&
        static_cast<unsigned char>(raw.at(1)) == 0xBBu &&
        static_cast<unsigned char>(raw.at(2)) == 0xBFu) {
        pos = 3;
    }
    detail::vdfParseObjectBody(raw, pos, root, 0, false);
    return root;
}

inline QJsonObject extractUfsJsonFromAppInfoVdf(const QByteArray &vdfBytes) {
    if (vdfBytes.isEmpty())
        return {};
    const VdfNode root = parseTextVdf(vdfBytes);
    if (!root.isObject)
        return {};

    if (const VdfNode *directUfs = root.findChild(QStringLiteral("ufs"))) {
        if (directUfs->isObject)
            return directUfs->toJsonValue().toObject();
    }
    if (const VdfNode *appInfo = root.findChild(QStringLiteral("appinfo"))) {
        if (const VdfNode *ufs = appInfo->findChild(QStringLiteral("ufs"))) {
            if (ufs->isObject)
                return ufs->toJsonValue().toObject();
        }
    }
    // Some dumps wrap AppInfo under a numeric appid root key ("646570" { "ufs" { ... } }).
    for (const auto &kv : root.children) {
        if (kv.second.isObject) {
            if (const VdfNode *ufs = kv.second.findChild(QStringLiteral("ufs"))) {
                if (ufs->isObject)
                    return ufs->toJsonValue().toObject();
            }
        }
    }
    return {};
}

} // namespace duosteam::pb
