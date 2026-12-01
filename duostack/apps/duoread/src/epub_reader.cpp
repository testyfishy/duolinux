#include "epub_reader.h"

#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QHash>
#include <QRegularExpression>
#include <QUrl>
#include <QXmlStreamReader>

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace duoread {

namespace {

quint16 readU16(const uchar *p) {
    return static_cast<quint16>(p[0]) | (static_cast<quint16>(p[1]) << 8);
}

quint32 readU32(const uchar *p) {
    return static_cast<quint32>(p[0]) |
           (static_cast<quint32>(p[1]) << 8) |
           (static_cast<quint32>(p[2]) << 16) |
           (static_cast<quint32>(p[3]) << 24);
}

struct ZipEntry {
    QString name;
    quint16 method = 0;
    quint32 compSize = 0;
    quint32 uncompSize = 0;
    quint32 localOffset = 0;
};

class SimpleZip {
public:
    bool open(const QByteArray &bytes, QString *errorOut) {
        m_data = bytes;
        m_entries.clear();
        m_lowerMap.clear();
        if (m_data.size() < 22) {
            if (errorOut) *errorOut = QStringLiteral("File too small to be an EPUB/ZIP archive");
            return false;
        }

        const int maxBack = std::min<int>(m_data.size(), 65557);
        int eocdOff = -1;
        const uchar *raw = reinterpret_cast<const uchar *>(m_data.constData());
        for (int i = m_data.size() - 22; i >= m_data.size() - maxBack; --i) {
            if (raw[i] == 0x50 && raw[i + 1] == 0x4b && raw[i + 2] == 0x05 && raw[i + 3] == 0x06) {
                const quint16 commentLen = readU16(raw + i + 20);
                if (i + 22 + commentLen <= m_data.size()) {
                    eocdOff = i;
                    break;
                }
            }
        }
        if (eocdOff < 0) {
            if (errorOut) *errorOut = QStringLiteral("ZIP End-of-Central-Directory not found");
            return false;
        }

        const quint16 totalEntries = readU16(raw + eocdOff + 10);
        const quint32 cdSize = readU32(raw + eocdOff + 12);
        const quint32 cdOffset = readU32(raw + eocdOff + 16);
        if (static_cast<qint64>(cdOffset) + static_cast<qint64>(cdSize) > m_data.size()) {
            if (errorOut) *errorOut = QStringLiteral("ZIP central directory out of range");
            return false;
        }

        qint64 pos = cdOffset;
        for (quint16 idx = 0; idx < totalEntries && pos + 46 <= m_data.size(); ++idx) {
            if (readU32(raw + pos) != 0x02014b50u) {
                if (errorOut) *errorOut = QStringLiteral("Corrupt ZIP central directory header");
                return false;
            }
        const quint16 method = readU16(raw + pos + 10);
        const quint32 compSize = readU32(raw + pos + 20);
        const quint32 uncompSize = readU32(raw + pos + 24);
        const quint16 nameLen = readU16(raw + pos + 28);
        const quint16 extraLen = readU16(raw + pos + 30);
        const quint16 cmtLen = readU16(raw + pos + 32);
        const quint32 localOff = readU32(raw + pos + 42);
        if (pos + 46 + nameLen + extraLen + cmtLen > m_data.size())
            break;

        const quint16 flags = readU16(raw + pos + 8);
        const QByteArray nameRaw(reinterpret_cast<const char *>(raw + pos + 46), nameLen);
        QString name = (flags & 0x0800) ? QString::fromUtf8(nameRaw) : QString::fromUtf8(nameRaw);
        if (name.contains(QChar(0xFFFD)))
            name = QString::fromLatin1(nameRaw);
        name.replace(QLatin1Char('\\'), QLatin1Char('/'));
            ZipEntry e{name, method, compSize, uncompSize, localOff};
            const int storedIdx = m_entries.size();
            m_entries.append(e);
            m_lowerMap.insert(name.toLower(), storedIdx);
            pos += 46 + nameLen + extraLen + cmtLen;
        }
        return !m_entries.isEmpty();
    }

    bool readEntry(const QString &path, QByteArray *out, QString *errorOut = nullptr) const {
        QString clean = path;
        clean.replace(QLatin1Char('\\'), QLatin1Char('/'));
        while (clean.startsWith(QLatin1Char('/')))
            clean.remove(0, 1);

        int idx = m_lowerMap.value(clean.toLower(), -1);
        if (idx < 0) {
            const QString decoded = QUrl::fromPercentEncoding(clean.toUtf8());
            idx = m_lowerMap.value(decoded.toLower(), -1);
        }
        if (idx < 0) {
            if (errorOut) *errorOut = QStringLiteral("Missing EPUB archive entry: %1").arg(clean);
            return false;
        }

        const ZipEntry &e = m_entries.at(idx);
        const uchar *raw = reinterpret_cast<const uchar *>(m_data.constData());
        if (static_cast<qint64>(e.localOffset) + 30 > m_data.size() ||
            readU32(raw + e.localOffset) != 0x04034b50u) {
            if (errorOut) *errorOut = QStringLiteral("Invalid ZIP local header for %1").arg(e.name);
            return false;
        }

        const quint16 fnLen = readU16(raw + e.localOffset + 26);
        const quint16 exLen = readU16(raw + e.localOffset + 28);
        const qint64 dataOff = static_cast<qint64>(e.localOffset) + 30 + fnLen + exLen;
        if (dataOff + static_cast<qint64>(e.compSize) > m_data.size()) {
            if (errorOut) *errorOut = QStringLiteral("Truncated ZIP payload for %1").arg(e.name);
            return false;
        }

        if (e.method == 0) {
            *out = m_data.mid(static_cast<int>(dataOff), static_cast<int>(e.compSize));
            return true;
        }
        if (e.method != 8) {
            if (errorOut) *errorOut = QStringLiteral("Unsupported ZIP compression method %1").arg(e.method);
            return false;
        }

        z_stream zs{};
        zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(m_data.constData() + dataOff));
        zs.avail_in = static_cast<uInt>(e.compSize);
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
            if (errorOut) *errorOut = QStringLiteral("zlib inflateInit2 failed");
            return false;
        }

        QByteArray inflated;
        if (e.uncompSize > 0 && e.uncompSize < (64u * 1024u * 1024u))
            inflated.reserve(static_cast<int>(e.uncompSize));

        char buf[16384];
        int rc = Z_OK;
        do {
            zs.next_out = reinterpret_cast<Bytef *>(buf);
            zs.avail_out = sizeof(buf);
            rc = inflate(&zs, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END) {
                inflateEnd(&zs);
                if (errorOut) *errorOut = QStringLiteral("zlib inflate error (%1) on %2").arg(rc).arg(e.name);
                return false;
            }
            const int have = static_cast<int>(sizeof(buf) - zs.avail_out);
            if (have > 0)
                inflated.append(buf, have);
        } while (rc != Z_STREAM_END);

        inflateEnd(&zs);
        *out = inflated;
        return true;
    }

private:
    QByteArray m_data;
    QVector<ZipEntry> m_entries;
    QHash<QString, int> m_lowerMap;
};

QString normalizeZipRelPath(const QString &baseDir, const QString &href) {
    QString raw = QUrl::fromPercentEncoding(href.toUtf8());
    const int hash = raw.indexOf(QLatin1Char('#'));
    if (hash >= 0)
        raw = raw.left(hash);
    raw.replace(QLatin1Char('\\'), QLatin1Char('/'));

    const bool rootRelative = raw.startsWith(QLatin1Char('/'));
    if (rootRelative) {
        while (raw.startsWith(QLatin1Char('/')))
            raw.remove(0, 1);
    }
    const QString combined = (baseDir.isEmpty() || rootRelative) ? raw : (baseDir + QLatin1Char('/') + raw);
    const QStringList parts = combined.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList norm;
    for (const QString &p : parts) {
        if (p == QLatin1String("."))
            continue;
        if (p == QLatin1String("..")) {
            if (!norm.isEmpty())
                norm.removeLast();
        } else {
            norm.append(p);
        }
    }
    return norm.join(QLatin1Char('/'));
}

QString dirNameOfZipPath(const QString &path) {
    const int slash = path.lastIndexOf(QLatin1Char('/'));
    return (slash > 0) ? path.left(slash) : QString();
}

QString guessImageMime(const QString &path) {
    const QString low = path.toLower();
    if (low.endsWith(QLatin1String(".jpg")) || low.endsWith(QLatin1String(".jpeg")))
        return QStringLiteral("image/jpeg");
    if (low.endsWith(QLatin1String(".gif")))
        return QStringLiteral("image/gif");
    if (low.endsWith(QLatin1String(".webp")))
        return QStringLiteral("image/webp");
    if (low.endsWith(QLatin1String(".svg")))
        return QStringLiteral("image/svg+xml");
    return QStringLiteral("image/png");
}

QString inlineZipImageUri(const SimpleZip &zip, const QString &chDir, const QString &src) {
    if (src.isEmpty() || src.startsWith(QLatin1String("data:"), Qt::CaseInsensitive) ||
        src.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
        return src;
    }
    const QString resolved = normalizeZipRelPath(chDir, src);
    QByteArray imgBytes;
    if (!zip.readEntry(resolved, &imgBytes) || imgBytes.isEmpty())
        return {};
    return QStringLiteral("data:%1;base64,%2")
        .arg(guessImageMime(resolved), QString::fromLatin1(imgBytes.toBase64()));
}

QString preprocessHtmlEntities(const QString &raw) {
    QString s = raw;
    static const QPair<const char *, const char *> kNamed[] = {
        {"&nbsp;", "&#160;"},   {"&mdash;", "&#8212;"}, {"&ndash;", "&#8211;"},
        {"&ldquo;", "&#8220;"}, {"&rdquo;", "&#8221;"}, {"&lsquo;", "&#8216;"},
        {"&rsquo;", "&#8217;"}, {"&hellip;", "&#8230;"},{"&bull;", "&#8226;"},
        {"&copy;", "&#169;"},   {"&reg;", "&#174;"},    {"&trade;", "&#8482;"},
        {"&times;", "&#215;"},  {"&divide;", "&#247;"}, {"&deg;", "&#176;"},
        {"&frac12;", "&#189;"}, {"&frac14;", "&#188;"}, {"&frac34;", "&#190;"},
        {"&eacute;", "&#233;"}, {"&egrave;", "&#232;"}, {"&ecirc;", "&#234;"},
        {"&agrave;", "&#224;"}, {"&aacute;", "&#225;"}, {"&uuml;", "&#252;"},
        {"&ouml;", "&#246;"},   {"&auml;", "&#228;"},   {"&ccedil;", "&#231;"},
        {"&sect;", "&#167;"},   {"&para;", "&#182;"},   {"&prime;", "&#8242;"},
        {"&Prime;", "&#8243;"},
    };
    for (const auto &kv : kNamed)
        s.replace(QLatin1String(kv.first), QLatin1String(kv.second));
    s.remove(QRegularExpression(QStringLiteral("(?is)<!DOCTYPE[^>]*>")));
    return s;
}

QString buildFallbackBodyHtml(const QString &preText, const SimpleZip &zip, const QString &chDir) {
    QString s = preText;
    static const QRegularExpression bodyRe(QStringLiteral("(?is)<body[^>]*>(.*)</body>"));
    const auto bm = bodyRe.match(s);
    if (bm.hasMatch())
        s = bm.captured(1);
    s.remove(QRegularExpression(QStringLiteral("(?is)<(head|style|script)[^>]*>.*?</\\1>")));
    s.replace(QRegularExpression(QStringLiteral("(?is)<svg[^>]*>.*?</svg>")), QString());

    // Inline <img src="..."> inside fallback HTML cleanly
    static const QRegularExpression imgRe(QStringLiteral("(?is)<img\\b[^>]*\\bsrc=[\"']([^\"']+)[\"'][^>]*>"));
    QString out;
    int last = 0;
    auto it = imgRe.globalMatch(s);
    while (it.hasNext()) {
        const auto m = it.next();
        out += s.mid(last, m.capturedStart() - last);
        const QString uri = inlineZipImageUri(zip, chDir, m.captured(1));
        if (!uri.isEmpty())
            out += QStringLiteral("<img src=\"%1\"/>").arg(uri);
        last = m.capturedEnd();
    }
    out += s.mid(last);
    return out;
}

struct XhtmlResult {
    QString title;
    QString bodyHtml;
};

XhtmlResult extractCleanXhtml(const QByteArray &rawBytes, const SimpleZip &zip, const QString &chapterPath) {
    XhtmlResult res;
    const QString chDir = dirNameOfZipPath(chapterPath);
    const QString preText = preprocessHtmlEntities(QString::fromUtf8(rawBytes));
    QXmlStreamReader xml(preText);
    bool inHead = false;
    bool inTitle = false;
    bool inScriptOrStyle = false;
    bool inBody = false;
    bool sawBody = false;
    QString titleText;
    QString headingText;
    QString bodyHtml;
    QString fallbackText;

    auto isAllowedTag = [](const QString &tag) {
        return tag == QLatin1String("h1") || tag == QLatin1String("h2") ||
               tag == QLatin1String("h3") || tag == QLatin1String("h4") ||
               tag == QLatin1String("h5") || tag == QLatin1String("h6") ||
               tag == QLatin1String("p") || tag == QLatin1String("div") ||
               tag == QLatin1String("blockquote") || tag == QLatin1String("ul") ||
               tag == QLatin1String("ol") || tag == QLatin1String("li") ||
               tag == QLatin1String("em") || tag == QLatin1String("i") ||
               tag == QLatin1String("strong") || tag == QLatin1String("b") ||
               tag == QLatin1String("u") || tag == QLatin1String("s") ||
               tag == QLatin1String("sup") || tag == QLatin1String("sub") ||
               tag == QLatin1String("br") || tag == QLatin1String("hr") ||
               tag == QLatin1String("pre") || tag == QLatin1String("code") ||
               tag == QLatin1String("span") || tag == QLatin1String("a") ||
               tag == QLatin1String("figure") || tag == QLatin1String("figcaption") ||
               tag == QLatin1String("table") || tag == QLatin1String("caption") ||
               tag == QLatin1String("thead") || tag == QLatin1String("tbody") ||
               tag == QLatin1String("tfoot") || tag == QLatin1String("tr") ||
               tag == QLatin1String("th") || tag == QLatin1String("td");
    };

    while (!xml.atEnd()) {
        const auto tok = xml.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString tag = xml.name().toString().toLower();
            if (tag == QLatin1String("head")) inHead = true;
            else if (tag == QLatin1String("title")) inTitle = true;
            else if (tag == QLatin1String("script") || tag == QLatin1String("style")) inScriptOrStyle = true;
            else if (tag == QLatin1String("body")) { inBody = true; sawBody = true; }
            else if ((inBody || !inHead) && !inScriptOrStyle && (tag == QLatin1String("img") || tag == QLatin1String("image"))) {
                QString src = xml.attributes().value(QLatin1String("src")).toString();
                if (src.isEmpty())
                    src = xml.attributes().value(QLatin1String("href")).toString();
                if (src.isEmpty()) {
                    for (const auto &attr : xml.attributes()) {
                        if (attr.name() == QLatin1String("href")) {
                            src = attr.value().toString();
                            break;
                        }
                    }
                }
                const QString uri = inlineZipImageUri(zip, chDir, src);
                if (!uri.isEmpty())
                    bodyHtml += QStringLiteral("<img src=\"%1\"/>").arg(uri);
            } else if ((inBody || !inHead) && !inScriptOrStyle && isAllowedTag(tag)) {
                if (tag == QLatin1String("br") || tag == QLatin1String("hr")) {
                    bodyHtml += QStringLiteral("<%1/>").arg(tag);
                } else {
                    QString attrsOut;
                    const QString colspan = xml.attributes().value(QLatin1String("colspan")).toString();
                    const QString rowspan = xml.attributes().value(QLatin1String("rowspan")).toString();
                    if (!colspan.isEmpty())
                        attrsOut += QStringLiteral(" colspan=\"%1\"").arg(colspan.toHtmlEscaped());
                    if (!rowspan.isEmpty())
                        attrsOut += QStringLiteral(" rowspan=\"%1\"").arg(rowspan.toHtmlEscaped());
                    bodyHtml += QStringLiteral("<%1%2>").arg(tag, attrsOut);
                }
                if (tag == QLatin1String("h1") || tag == QLatin1String("h2") || tag == QLatin1String("h3"))
                    headingText.clear();
            }
        } else if (tok == QXmlStreamReader::EndElement) {
            const QString tag = xml.name().toString().toLower();
            if (tag == QLatin1String("head")) inHead = false;
            else if (tag == QLatin1String("title")) inTitle = false;
            else if (tag == QLatin1String("script") || tag == QLatin1String("style")) inScriptOrStyle = false;
            else if (tag == QLatin1String("body")) inBody = false;
            else if ((inBody || !inHead) && !inScriptOrStyle && isAllowedTag(tag)) {
                if (tag != QLatin1String("br") && tag != QLatin1String("hr"))
                    bodyHtml += QStringLiteral("</%1>").arg(tag);
            }
        } else if (tok == QXmlStreamReader::Characters) {
            if (inScriptOrStyle)
                continue;
            const QString txt = xml.text().toString();
            if (inTitle)
                titleText += txt;
            if (inBody || (!inHead && sawBody == false)) {
                bodyHtml += txt.toHtmlEscaped();
                fallbackText += txt;
                if (headingText.size() < 120)
                    headingText += txt;
            }
        }
    }

    if (xml.hasError())
        bodyHtml = buildFallbackBodyHtml(preText, zip, chDir);
    if (bodyHtml.trimmed().isEmpty() && !fallbackText.trimmed().isEmpty())
        bodyHtml = QStringLiteral("<p>%1</p>").arg(fallbackText.toHtmlEscaped());

    res.title = titleText.trimmed();
    if (res.title.isEmpty())
        res.title = headingText.simplified().left(80);
    if (res.title.isEmpty() && xml.hasError()) {
        static const QRegularExpression hRe(QStringLiteral("(?is)<h[123][^>]*>(.*?)</h[123]>"));
        const auto m = hRe.match(preText);
        if (m.hasMatch())
            res.title = QString(m.captured(1)).remove(QRegularExpression(QStringLiteral("<[^>]+>"))).simplified().left(80);
    }
    res.bodyHtml = bodyHtml;
    return res;
}

void parseNcxToc(const QByteArray &ncxBytes, const QString &ncxDir, QHash<QString, QString> *outTitles) {
    QXmlStreamReader xr(preprocessHtmlEntities(QString::fromUtf8(ncxBytes)));
    QString currentLabel;
    bool inNavLabel = false;
    bool inText = false;
    while (!xr.atEnd()) {
        const auto tok = xr.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("navlabel")) { inNavLabel = true; currentLabel.clear(); }
            else if (inNavLabel && tag == QLatin1String("text")) inText = true;
            else if (tag == QLatin1String("content")) {
                const QString src = xr.attributes().value(QLatin1String("src")).toString();
                const QString norm = normalizeZipRelPath(ncxDir, src);
                const QString label = currentLabel.simplified();
                if (!norm.isEmpty() && !label.isEmpty() && !outTitles->contains(norm))
                    outTitles->insert(norm, label);
            }
        } else if (tok == QXmlStreamReader::EndElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("navlabel")) inNavLabel = false;
            else if (tag == QLatin1String("text")) inText = false;
        } else if (tok == QXmlStreamReader::Characters && inNavLabel && inText) {
            currentLabel += xr.text().toString();
        }
    }
}

void parseEpub3NavToc(const QByteArray &navBytes, const QString &navDir, QHash<QString, QString> *outTitles) {
    QXmlStreamReader xr(preprocessHtmlEntities(QString::fromUtf8(navBytes)));
    bool inTocNav = false;
    int navDepth = 0;
    QString curHref;
    QString curLabel;
    bool inAnchor = false;
    while (!xr.atEnd()) {
        const auto tok = xr.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("nav")) {
                const QString epubType = xr.attributes().value(QLatin1String("epub:type")).toString()
                                         + QLatin1Char(' ')
                                         + xr.attributes().value(QLatin1String("type")).toString();
                if (!inTocNav && (epubType.contains(QLatin1String("toc"), Qt::CaseInsensitive) || epubType.trimmed().isEmpty())) {
                    inTocNav = true;
                    navDepth = 1;
                } else if (inTocNav) {
                    ++navDepth;
                }
            } else if (inTocNav && tag == QLatin1String("a")) {
                inAnchor = true;
                curHref = xr.attributes().value(QLatin1String("href")).toString();
                curLabel.clear();
            }
        } else if (tok == QXmlStreamReader::EndElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("nav") && inTocNav) {
                if (--navDepth <= 0)
                    inTocNav = false;
            } else if (inTocNav && tag == QLatin1String("a") && inAnchor) {
                inAnchor = false;
                const QString norm = normalizeZipRelPath(navDir, curHref);
                const QString label = curLabel.simplified();
                if (!norm.isEmpty() && !label.isEmpty() && !outTitles->contains(norm))
                    outTitles->insert(norm, label);
            }
        } else if (tok == QXmlStreamReader::Characters && inAnchor) {
            curLabel += xr.text().toString();
        }
    }
}

bool hasNonFontDrm(const QByteArray &encXml) {
    QXmlStreamReader xr(encXml);
    while (!xr.atEnd()) {
        if (xr.readNext() == QXmlStreamReader::StartElement &&
            xr.name().toString().compare(QLatin1String("EncryptionMethod"), Qt::CaseInsensitive) == 0) {
            const QString alg = xr.attributes().value(QLatin1String("Algorithm")).toString();
            if (!alg.isEmpty() &&
                !alg.contains(QLatin1String("idpf.org/epub/2008/embedding"), Qt::CaseInsensitive) &&
                !alg.contains(QLatin1String("ns.adobe.com/pdf/enc#rc"), Qt::CaseInsensitive)) {
                return true;
            }
        }
    }
    return encXml.contains("EncryptedData") &&
           !encXml.contains("idpf.org/epub/2008/embedding") &&
           !encXml.contains("ns.adobe.com/pdf/enc#rc");
}

} // namespace

EpubDocument EpubReader::loadFromFile(const QString &filePath) {
    EpubDocument doc;
    doc.filePath = filePath;

    QFile f(filePath);
    if (!f.open(QIODevice::ReadOnly)) {
        doc.error = QStringLiteral("Failed to open EPUB file: %1").arg(filePath);
        return doc;
    }
    const QByteArray bytes = f.readAll();

    SimpleZip zip;
    QString err;
    if (!zip.open(bytes, &err)) {
        doc.error = err;
        return doc;
    }

    QByteArray encXml;
    if (zip.readEntry(QStringLiteral("META-INF/encryption.xml"), &encXml) && hasNonFontDrm(encXml)) {
        doc.error = QStringLiteral("This EPUB is DRM-encrypted and cannot be opened.");
        return doc;
    }

    QByteArray containerXml;
    if (!zip.readEntry(QStringLiteral("META-INF/container.xml"), &containerXml, &err)) {
        doc.error = err;
        return doc;
    }

    QString opfPath;
    {
        QXmlStreamReader xr(containerXml);
        while (!xr.atEnd()) {
            if (xr.readNext() == QXmlStreamReader::StartElement &&
                xr.name().toString().compare(QLatin1String("rootfile"), Qt::CaseInsensitive) == 0) {
                opfPath = xr.attributes().value(QStringLiteral("full-path")).toString().trimmed();
                if (!opfPath.isEmpty())
                    break;
            }
        }
    }
    if (opfPath.isEmpty()) {
        doc.error = QStringLiteral("No rootfile found in META-INF/container.xml");
        return doc;
    }

    QByteArray opfBytes;
    if (!zip.readEntry(opfPath, &opfBytes, &err)) {
        doc.error = err;
        return doc;
    }

    const QString opfDir = QFileInfo(opfPath).path() == QLatin1String(".") ? QString() : QFileInfo(opfPath).path();

    struct ManifestItem {
        QString href;
        QString mediaType;
        QString properties;
    };
    QHash<QString, ManifestItem> manifest;
    QStringList spineIds;
    QStringList linearSpineIds;
    QString spineTocId;
    QString navHref;
    QString ncxHref;

    {
        QXmlStreamReader opf(opfBytes);
        while (!opf.atEnd()) {
            if (opf.readNext() == QXmlStreamReader::StartElement) {
                const QString name = opf.name().toString().toLower();
                if (name == QLatin1String("title") && doc.title.isEmpty()) {
                    doc.title = opf.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (name == QLatin1String("creator") && doc.author.isEmpty()) {
                    doc.author = opf.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (name == QLatin1String("item")) {
                    const QString id = opf.attributes().value(QStringLiteral("id")).toString();
                    const QString href = opf.attributes().value(QStringLiteral("href")).toString();
                    const QString mt = opf.attributes().value(QStringLiteral("media-type")).toString();
                    const QString props = opf.attributes().value(QStringLiteral("properties")).toString();
                    if (!id.isEmpty() && !href.isEmpty()) {
                        const QString normHref = normalizeZipRelPath(opfDir, href);
                        manifest.insert(id, {normHref, mt, props});
                        if (props.split(QLatin1Char(' '), Qt::SkipEmptyParts).contains(QLatin1String("nav")))
                            navHref = normHref;
                        if (mt.contains(QLatin1String("dtbncx"), Qt::CaseInsensitive))
                            ncxHref = normHref;
                    }
                } else if (name == QLatin1String("spine")) {
                    spineTocId = opf.attributes().value(QStringLiteral("toc")).toString();
                } else if (name == QLatin1String("itemref")) {
                    const QString idref = opf.attributes().value(QStringLiteral("idref")).toString();
                    const QString linear = opf.attributes().value(QStringLiteral("linear")).toString().toLower();
                    if (!idref.isEmpty()) {
                        spineIds.append(idref);
                        if (linear != QLatin1String("no"))
                            linearSpineIds.append(idref);
                    }
                }
            }
        }
    }

    if (ncxHref.isEmpty() && !spineTocId.isEmpty() && manifest.contains(spineTocId))
        ncxHref = manifest.value(spineTocId).href;

    QHash<QString, QString> tocTitles;
    if (!navHref.isEmpty()) {
        QByteArray navBytes;
        if (zip.readEntry(navHref, &navBytes))
            parseEpub3NavToc(navBytes, dirNameOfZipPath(navHref), &tocTitles);
    }
    if (!ncxHref.isEmpty()) {
        QByteArray ncxBytes;
        if (zip.readEntry(ncxHref, &ncxBytes))
            parseNcxToc(ncxBytes, dirNameOfZipPath(ncxHref), &tocTitles);
    }

    if (doc.title.isEmpty())
        doc.title = QFileInfo(filePath).completeBaseName();

    const QStringList &effectiveSpine = linearSpineIds.isEmpty() ? spineIds : linearSpineIds;
    for (const QString &idref : effectiveSpine) {
        if (!manifest.contains(idref))
            continue;
        const ManifestItem item = manifest.value(idref);
        if (!item.mediaType.isEmpty() &&
            !item.mediaType.contains(QLatin1String("html"), Qt::CaseInsensitive) &&
            !item.mediaType.contains(QLatin1String("svg"), Qt::CaseInsensitive)) {
            continue;
        }
        QByteArray chBytes;
        if (!zip.readEntry(item.href, &chBytes))
            continue;

        const XhtmlResult xres = extractCleanXhtml(chBytes, zip, item.href);
        if (xres.bodyHtml.trimmed().isEmpty())
            continue;
        EpubChapter ch;
        ch.index = doc.chapters.size();
        ch.href = item.href;
        const QString tocName = tocTitles.value(item.href);
        if (!tocName.isEmpty())
            ch.title = tocName;
        else if (!xres.title.isEmpty())
            ch.title = xres.title;
        else
            ch.title = QStringLiteral("Chapter %1").arg(ch.index + 1);
        ch.htmlBody = xres.bodyHtml;
        doc.chapters.append(ch);
    }

    if (doc.chapters.isEmpty()) {
        doc.error = QStringLiteral("No readable XHTML chapters found in EPUB spine");
        return doc;
    }

    doc.valid = true;
    return doc;
}

QString EpubReader::readerBackgroundHex(ReaderTheme theme) {
    switch (theme) {
    case ReaderTheme::AntiGhost: return QStringLiteral("#181C24");
    case ReaderTheme::Sepia: return QStringLiteral("#F4ECD8");
    case ReaderTheme::Paper: return QStringLiteral("#FAF9F6");
    case ReaderTheme::Midnight: return QStringLiteral("#0D1117");
    case ReaderTheme::Amoled: return QStringLiteral("#000000");
    }
    return QStringLiteral("#181C24");
}

namespace {

QString fontFamilyCss(const QString &familyKey) {
    const QString k = familyKey.trimmed().toLower();
    if (k == QLatin1String("sans"))
        return QStringLiteral("'Noto Sans','Noto Sans CJK JP','DejaVu Sans',sans-serif");
    if (k == QLatin1String("mono"))
        return QStringLiteral("'DejaVu Sans Mono','Noto Sans Mono',monospace");
    return QStringLiteral("'Noto Serif','Noto Serif CJK JP','DejaVu Serif',Georgia,serif");
}

QString primaryFontFamilyName(const QString &familyKey) {
    const QString k = familyKey.trimmed().toLower();
    if (k == QLatin1String("sans"))
        return QStringLiteral("Noto Sans");
    if (k == QLatin1String("mono"))
        return QStringLiteral("DejaVu Sans Mono");
    return QStringLiteral("Noto Serif");
}

// Balance div/p/sup/sub tags in scraped web chapters so stray closing </div> or </p>
// cannot escape DuoRead's typography wrapper, and unclosed <sup>/<sub> cannot shrink
// the remainder of a chapter or bleed across continuous-scroll chapter boundaries.
QString balanceChapterTags(const QString &html) {
    static const QRegularExpression tagRe(QStringLiteral("<\\s*(/?)\\s*([a-zA-Z0-9]+)\\b([^>]*)>"));
    QString out;
    out.reserve(html.size() + 64);

    int divDepth = 0;
    int pDepth = 0;
    int supDepth = 0;
    int subDepth = 0;

    auto closeSuperSub = [&]() {
        while (supDepth > 0) {
            out.append(QStringLiteral("</sup>"));
            --supDepth;
        }
        while (subDepth > 0) {
            out.append(QStringLiteral("</sub>"));
            --subDepth;
        }
    };

    int last = 0;
    auto it = tagRe.globalMatch(html);
    while (it.hasNext()) {
        const auto m = it.next();
        out.append(html.mid(last, m.capturedStart() - last));
        last = m.capturedEnd();

        const bool closing = !m.captured(1).isEmpty();
        const QString tag = m.captured(2).toLower();
        const QString attrs = m.captured(3);
        const bool selfClosing = attrs.trimmed().endsWith(QLatin1Char('/'));

        const bool isBlock = (tag == QLatin1String("p") || tag == QLatin1String("div") ||
                              tag == QLatin1String("blockquote") || tag == QLatin1String("li") ||
                              tag == QLatin1String("tr") || tag == QLatin1String("br") ||
                              tag == QLatin1String("hr") ||
                              (tag.size() == 2 && tag.at(0) == QLatin1Char('h') &&
                               tag.at(1) >= QLatin1Char('1') && tag.at(1) <= QLatin1Char('6')));
        if (isBlock && (supDepth > 0 || subDepth > 0))
            closeSuperSub();

        if (tag == QLatin1String("div")) {
            if (closing) {
                if (divDepth <= 0)
                    continue; // Drop stray </div> so it never closes DuoRead's outer font-size wrapper!
                --divDepth;
            } else if (!selfClosing) {
                ++divDepth;
            }
        } else if (tag == QLatin1String("p")) {
            if (closing) {
                if (pDepth <= 0)
                    continue; // Drop stray </p> (common in AllNovelFull chapters!)
                --pDepth;
            } else if (!selfClosing) {
                ++pDepth;
            }
        } else if (tag == QLatin1String("sup")) {
            if (closing) {
                if (supDepth <= 0)
                    continue;
                --supDepth;
            } else if (!selfClosing) {
                ++supDepth;
            }
        } else if (tag == QLatin1String("sub")) {
            if (closing) {
                if (subDepth <= 0)
                    continue;
                --subDepth;
            } else if (!selfClosing) {
                ++subDepth;
            }
        }

        out.append(m.captured(0));
    }
    out.append(html.mid(last));

    closeSuperSub();
    while (pDepth > 0) {
        out.append(QStringLiteral("</p>"));
        --pDepth;
    }
    while (divDepth > 0) {
        out.append(QStringLiteral("</div>"));
        --divDepth;
    }
    return out;
}

} // namespace

QFont EpubReader::readerDefaultFont(const ReaderStyleOptions &style) {
    QFont f(primaryFontFamilyName(style.fontFamily));
    // Always use explicit pixel size (clears pointSize to -1) so Qt6 QTextDocument never
    // emits or inherits a 9pt default font alongside pixel-sized spans!
    f.setPixelSize(std::clamp(style.fontSizePx, 16, 36));
    f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    return f;
}

QString EpubReader::sanitizeWebChapterHtml(const QString &rawHtml) {
    if (rawHtml.trimmed().isEmpty())
        return {};
    QString s = rawHtml;
    s.remove(QChar(0x200B));
    s.remove(QChar(0xFEFF));
    s.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    s.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    // Strip dangerous or noisy web-scraped blocks (ads, scripts, stylesheets, forms)
    static const QRegularExpression junkBlocksRe(
        QStringLiteral("(?is)<(script|style|iframe|noscript|form|button|ins|nav|header|footer)\\b[^>]*>.*?</\\1>"));
    s.remove(junkBlocksRe);
    // Also strip any dangling/unclosed <style>/<script> blocks or standalone <link>/<meta> tags
    static const QRegularExpression danglingStyleScriptRe(
        QStringLiteral("(?is)<(script|style)\\b[^>]*>.*$"));
    s.remove(danglingStyleScriptRe);
    static const QRegularExpression standaloneMetaRe(
        QStringLiteral("(?is)</?(?:style|script|link|meta)\\b[^>]*>"));
    s.remove(standaloneMetaRe);

    // Strip hostile inline CSS overrides (font, font-family, font-size, line-height, color, background, margin, padding, width, zoom)
    // so web novels like AllNovelFull (<div style="font-family: Arial; font-size: 18px; ...">) NEVER override DuoRead's Kindle settings!
    static const QRegularExpression styleAttrRe(QStringLiteral("(?is)\\bstyle\\s*=\\s*(?:([\"'])(.*?)\\1|([^\\s>]+))"));
    static const QRegularExpression hostileCssPropRe(
        QStringLiteral("(?i)^\\s*(font|font-family|font-size|font-size-adjust|line-height|color|background|background-color|margin|margin-left|margin-right|padding|padding-left|padding-right|width|max-width|letter-spacing|word-spacing|zoom|text-size-adjust|-webkit-text-size-adjust)\\s*:"));
    {
        QString out;
        out.reserve(s.size());
        int last = 0;
        auto it = styleAttrRe.globalMatch(s);
        while (it.hasNext()) {
            const auto m = it.next();
            out.append(s.mid(last, m.capturedStart() - last));
            const QString rawDecl = m.captured(1).isEmpty() ? m.captured(3) : m.captured(2);
            const QStringList decls = rawDecl.split(QLatin1Char(';'), Qt::SkipEmptyParts);
            QStringList kept;
            for (const QString &d : decls) {
                const QString tr = d.trimmed();
                if (!tr.isEmpty() && !hostileCssPropRe.match(tr).hasMatch())
                    kept.append(tr);
            }
            if (!kept.isEmpty())
                out.append(QStringLiteral("style=\"%1\"").arg(kept.join(QStringLiteral("; "))));
            last = m.capturedEnd();
        }
        out.append(s.mid(last));
        s = std::move(out);
    }

    // Strip legacy & relative-size tags (<font>, <basefont>, <small>, <big>) that shrink or drift across chapters
    static const QRegularExpression sizeTagRe(QStringLiteral("(?is)</?(?:font|basefont|small|big)\\b[^>]*>"));
    s.remove(sizeTagRe);

    // Fix common double-encoded HTML entities from scraped light novel sites
    s.replace(QStringLiteral("&amp;nbsp;"), QStringLiteral(" "));
    s.replace(QStringLiteral("&amp;quot;"), QStringLiteral("&quot;"));
    s.replace(QStringLiteral("&amp;#39;"), QStringLiteral("&#39;"));
    s.replace(QStringLiteral("&amp;ldquo;"), QStringLiteral("&#8220;"));
    s.replace(QStringLiteral("&amp;rdquo;"), QStringLiteral("&#8221;"));
    s.replace(QStringLiteral("&amp;lsquo;"), QStringLiteral("&#8216;"));
    s.replace(QStringLiteral("&amp;rsquo;"), QStringLiteral("&#8217;"));
    s.replace(QStringLiteral("&amp;mdash;"), QStringLiteral("&#8212;"));
    s.replace(QStringLiteral("&amp;hellip;"), QStringLiteral("&#8230;"));

    // Collapse empty placeholder divs/paragraphs & excessive <br> walls
    static const QRegularExpression emptyDivRe(QStringLiteral("(?is)<div\\b[^>]*>\\s*</div>"));
    s.remove(emptyDivRe);
    static const QRegularExpression emptyPRe(QStringLiteral("(?is)<p\\b[^>]*>(?:\\s|&nbsp;|&#160;|<br\\s*/?>)*</p>"));
    s.remove(emptyPRe);
    static const QRegularExpression multiBrRe(QStringLiteral("(?is)(?:<br\\s*/?>\\s*){3,}"));
    s.replace(multiBrRe, QStringLiteral("<br><br>"));

    // Balance div/p/sup/sub so malformed chapters can never close our wrapper or leak small superscript
    s = balanceChapterTags(s);

    // If the scraped chapter is plain text without block HTML tags, wrap paragraphs cleanly
    static const QRegularExpression blockTagRe(QStringLiteral("(?i)<(p|div|br|h[1-6]|blockquote|ul|ol|li|table)\\b"));
    if (!blockTagRe.match(s).hasMatch()) {
        const QStringList lines = s.split(QLatin1Char('\n'));
        QString wrapped;
        wrapped.reserve(s.size() + 64);
        for (const QString &ln : lines) {
            const QString tr = ln.trimmed();
            if (!tr.isEmpty())
                wrapped += QStringLiteral("<p>") + tr + QStringLiteral("</p>");
        }
        if (!wrapped.isEmpty())
            s = std::move(wrapped);
    }

    return s.trimmed();
}

QString EpubReader::readerStyleSheet(const ReaderStyleOptions &style) {
    QString bg = QStringLiteral("#000000");
    QString fg = QStringLiteral("#E2E8F0");
    QString accent = QStringLiteral("#10B981");
    QString muted = QStringLiteral("#64748B");

    switch (style.theme) {
    case ReaderTheme::AntiGhost:
        // Soft charcoal + off-white ink narrows the IPS LCD black-to-white twist delta for faster GtG pixel response and less dark-room glare
        bg = QStringLiteral("#181C24"); fg = QStringLiteral("#CBD5E1"); accent = QStringLiteral("#10B981"); muted = QStringLiteral("#8B98A9");
        break;
    case ReaderTheme::Amoled:
        bg = QStringLiteral("#000000"); fg = QStringLiteral("#E2E8F0"); accent = QStringLiteral("#10B981"); muted = QStringLiteral("#64748B");
        break;
    case ReaderTheme::Midnight:
        bg = QStringLiteral("#0D1117"); fg = QStringLiteral("#F1F5F9"); accent = QStringLiteral("#34D399"); muted = QStringLiteral("#94A3B8");
        break;
    case ReaderTheme::Sepia:
        bg = QStringLiteral("#F4ECD8"); fg = QStringLiteral("#3B2F21"); accent = QStringLiteral("#047857"); muted = QStringLiteral("#786552");
        break;
    case ReaderTheme::Paper:
        bg = QStringLiteral("#FAF9F6"); fg = QStringLiteral("#18181B"); accent = QStringLiteral("#047857"); muted = QStringLiteral("#52525B");
        break;
    }

    const int fs = std::clamp(style.fontSizePx, 16, 36);
    const int lh = std::clamp(style.lineHeightPct, 125, 200);
    const QString ff = fontFamilyCss(style.fontFamily);
    const QString align = (style.textAlign.trimmed().toLower() == QLatin1String("justify"))
                              ? QStringLiteral("justify")
                              : QStringLiteral("left");
    const double pEm = static_cast<double>(std::clamp(style.paragraphSpacing, 30, 130)) / 100.0;
    const int pMarginPx = std::max(6, static_cast<int>(std::lround(static_cast<double>(fs) * pEm)));
    const int metaFs = std::max(13, fs - 6);

    return QStringLiteral(
               "body { background-color:%1; color:%2; font-family:%8;"
               " font-size:%3px; line-height:%4%; margin:24px 0 36px 0; }"
               "h1 { font-family:'Noto Sans','Noto Sans CJK JP','DejaVu Sans',sans-serif; font-size:%11px; color:%5; margin:20px 0 12px 0; }"
               "h2 { font-family:'Noto Sans','Noto Sans CJK JP','DejaVu Sans',sans-serif; font-size:%12px; color:%5; margin:18px 0 10px 0; }"
               "h3,h4,h5,h6 { font-family:'Noto Sans','Noto Sans CJK JP','DejaVu Sans',sans-serif; font-size:%13px; color:%5; margin:16px 0 8px 0; }"
               "p, li { font-family:%8; font-size:%3px; margin:%10px 0; text-align:%9; line-height:%4%; }"
               "div { font-family:%8; font-size:%3px; text-align:%9; line-height:%4%; }"
               "blockquote { font-family:%8; font-size:%3px; border-left:3px solid %5; margin:12px 0 12px 14px; padding-left:14px; color:%6; line-height:%4%; }"
               "img { max-width:100%; height:auto; display:block; margin:12px auto; }"
               "table { border-collapse:collapse; margin:12px 0; }"
               "th, td { font-size:%3px; border:1px solid %6; padding:6px 10px; }"
               ".duo-meta { font-family:'Noto Sans','Noto Sans CJK JP',sans-serif; font-size:%7px; color:%6; border-bottom:1px solid %6;"
               " padding-bottom:8px; margin-top:8px; margin-bottom:18px; }"
               ".duo-ch-sep { font-family:'Noto Sans','Noto Sans CJK JP',sans-serif; font-size:%7px; font-weight:bold; color:%5;"
               " border-top:2px solid %5; border-bottom:1px solid %6; padding:14px 0 10px 0; margin-top:44px; margin-bottom:20px; }")
        .arg(bg, fg)
        .arg(fs)
        .arg(lh)
        .arg(accent, muted)
        .arg(metaFs)
        .arg(ff, align)
        .arg(pMarginPx)
        .arg(fs + 6)
        .arg(fs + 4)
        .arg(fs + 2);
}

QString EpubReader::readerStyleSheet(ReaderTheme theme, int fontSizePx, int lineHeightPct) {
    ReaderStyleOptions opt;
    opt.theme = theme;
    opt.fontSizePx = fontSizePx;
    opt.lineHeightPct = lineHeightPct;
    return readerStyleSheet(opt);
}

QString EpubReader::renderChapterFragment(const EpubChapter &chapter,
                                          const EpubDocument &doc,
                                          const ReaderStyleOptions &style,
                                          bool withTopDivider) {
    QString fg = QStringLiteral("#E2E8F0");
    QString accent = QStringLiteral("#10B981");
    QString muted = QStringLiteral("#64748B");
    switch (style.theme) {
    case ReaderTheme::AntiGhost:
        fg = QStringLiteral("#CBD5E1"); accent = QStringLiteral("#10B981"); muted = QStringLiteral("#8B98A9");
        break;
    case ReaderTheme::Amoled:
        fg = QStringLiteral("#E2E8F0"); accent = QStringLiteral("#10B981"); muted = QStringLiteral("#64748B");
        break;
    case ReaderTheme::Midnight:
        fg = QStringLiteral("#F1F5F9"); accent = QStringLiteral("#34D399"); muted = QStringLiteral("#94A3B8");
        break;
    case ReaderTheme::Sepia:
        fg = QStringLiteral("#3B2F21"); accent = QStringLiteral("#047857"); muted = QStringLiteral("#786552");
        break;
    case ReaderTheme::Paper:
        fg = QStringLiteral("#18181B"); accent = QStringLiteral("#047857"); muted = QStringLiteral("#52525B");
        break;
    }
    const int fs = std::clamp(style.fontSizePx, 16, 36);
    const int lh = std::clamp(style.lineHeightPct, 125, 200);
    const int margin = std::clamp(style.marginPx, 16, 120);
    const QString ff = fontFamilyCss(style.fontFamily);
    const QString align = (style.textAlign.trimmed().toLower() == QLatin1String("justify"))
                              ? QStringLiteral("justify")
                              : QStringLiteral("left");
    const int metaFs = std::max(13, fs - 6);
    const QString dividerStyle = withTopDivider
        ? QStringLiteral("font-family:'Noto Sans','Noto Sans CJK JP',sans-serif; font-size:%1px; font-weight:bold; color:%2;"
                         " border-top:2px solid %2; border-bottom:1px solid %3; padding:14px 0 10px 0; margin-top:40px; margin-bottom:18px;")
              .arg(metaFs)
              .arg(accent, muted)
        : QStringLiteral("font-family:'Noto Sans','Noto Sans CJK JP',sans-serif; font-size:%1px; color:%2;"
                         " border-bottom:1px solid %2; padding-bottom:8px; margin-top:8px; margin-bottom:18px;")
              .arg(metaFs)
              .arg(muted);
    const QString cleanedBody = !chapter.sanitizedHtmlBody.isEmpty()
                                    ? chapter.sanitizedHtmlBody
                                    : sanitizeWebChapterHtml(chapter.htmlBody);
    const QString body = cleanedBody.isEmpty()
                             ? QStringLiteral("<p><em>Loading chapter…</em></p>")
                             : cleanedBody;

    // Assemble cleanly without chaining .arg() after substituting chapter body (which may contain "%10" etc.)
    const QString headerHtml = QStringLiteral(
                                   "<div style=\"margin:0 %1px;\">"
                                   "<div style=\"%2\">%3 &mdash; %4 (%5 / %6)</div>"
                                   "<div style=\"font-family:%7; text-align:%8;"
                                   " font-size:%9px; line-height:%10%; color:%11;\">")
                                   .arg(margin)
                                   .arg(dividerStyle,
                                        doc.title.toHtmlEscaped(),
                                        chapter.title.toHtmlEscaped())
                                   .arg(chapter.index + 1)
                                   .arg(std::max(1, static_cast<int>(doc.chapters.size())))
                                   .arg(ff, align)
                                   .arg(fs)
                                   .arg(lh)
                                   .arg(fg);

    QString out;
    out.reserve(headerHtml.size() + body.size() + 16);
    out.append(headerHtml);
    out.append(body);
    out.append(QStringLiteral("</div></div>"));
    return out;
}

QString EpubReader::renderChapterFragment(const EpubChapter &chapter,
                                          const EpubDocument &doc,
                                          ReaderTheme theme,
                                          int fontSizePx,
                                          int lineHeightPct,
                                          bool withTopDivider) {
    ReaderStyleOptions opt;
    opt.theme = theme;
    opt.fontSizePx = fontSizePx;
    opt.lineHeightPct = lineHeightPct;
    return renderChapterFragment(chapter, doc, opt, withTopDivider);
}

QString EpubReader::renderChapterHtml(const EpubChapter &chapter,
                                      const EpubDocument &doc,
                                      const ReaderStyleOptions &style) {
    return QStringLiteral("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>%1</style></head><body>%2</body></html>")
        .arg(readerStyleSheet(style),
             renderChapterFragment(chapter, doc, style, false));
}

QString EpubReader::renderChapterHtml(const EpubChapter &chapter,
                                      const EpubDocument &doc,
                                      ReaderTheme theme,
                                      int fontSizePx,
                                      int lineHeightPct) {
    ReaderStyleOptions opt;
    opt.theme = theme;
    opt.fontSizePx = fontSizePx;
    opt.lineHeightPct = lineHeightPct;
    return renderChapterHtml(chapter, doc, opt);
}

} // namespace duoread
