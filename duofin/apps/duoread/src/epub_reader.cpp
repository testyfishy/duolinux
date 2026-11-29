#include "epub_reader.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QUrl>
#include <QXmlStreamReader>

#include <zlib.h>

#include <algorithm>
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

            QString name = QString::fromUtf8(reinterpret_cast<const char *>(raw + pos + 46), nameLen);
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

    QString combined = baseDir.isEmpty() ? raw : (baseDir + QLatin1Char('/') + raw);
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

struct XhtmlResult {
    QString title;
    QString bodyHtml;
};

XhtmlResult extractCleanXhtml(const QByteArray &rawBytes) {
    XhtmlResult res;
    QXmlStreamReader xml(rawBytes);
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
               tag == QLatin1String("p") || tag == QLatin1String("div") ||
               tag == QLatin1String("blockquote") || tag == QLatin1String("ul") ||
               tag == QLatin1String("ol") || tag == QLatin1String("li") ||
               tag == QLatin1String("em") || tag == QLatin1String("i") ||
               tag == QLatin1String("strong") || tag == QLatin1String("b") ||
               tag == QLatin1String("br") || tag == QLatin1String("hr") ||
               tag == QLatin1String("pre") || tag == QLatin1String("code") ||
               tag == QLatin1String("span");
    };

    while (!xml.atEnd()) {
        const auto tok = xml.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString tag = xml.name().toString().toLower();
            if (tag == QLatin1String("head")) inHead = true;
            else if (tag == QLatin1String("title")) inTitle = true;
            else if (tag == QLatin1String("script") || tag == QLatin1String("style")) inScriptOrStyle = true;
            else if (tag == QLatin1String("body")) { inBody = true; sawBody = true; }
            else if ((inBody || !inHead) && !inScriptOrStyle && isAllowedTag(tag)) {
                if (tag == QLatin1String("br") || tag == QLatin1String("hr"))
                    bodyHtml += QStringLiteral("<%1/>").arg(tag);
                else
                    bodyHtml += QStringLiteral("<%1>").arg(tag);
                if (tag == QLatin1String("h1") || tag == QLatin1String("h2"))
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

    if (xml.hasError() && bodyHtml.trimmed().isEmpty()) {
        QString s = QString::fromUtf8(rawBytes);
        s.remove(QRegularExpression(QStringLiteral("(?is)<(head|style|script)[^>]*>.*?</\\1>")));
        s.replace(QRegularExpression(QStringLiteral("(?i)</?(html|body)[^>]*>")), QString());
        bodyHtml = s;
    }
    if (bodyHtml.trimmed().isEmpty() && !fallbackText.trimmed().isEmpty())
        bodyHtml = QStringLiteral("<p>%1</p>").arg(fallbackText.toHtmlEscaped());

    res.title = titleText.trimmed();
    if (res.title.isEmpty())
        res.title = headingText.simplified().left(80);
    res.bodyHtml = bodyHtml;
    return res;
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
    };
    QHash<QString, ManifestItem> manifest;
    QStringList spineIds;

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
                    if (!id.isEmpty() && !href.isEmpty())
                        manifest.insert(id, {normalizeZipRelPath(opfDir, href), mt});
                } else if (name == QLatin1String("itemref")) {
                    const QString idref = opf.attributes().value(QStringLiteral("idref")).toString();
                    if (!idref.isEmpty())
                        spineIds.append(idref);
                }
            }
        }
    }

    if (doc.title.isEmpty())
        doc.title = QFileInfo(filePath).completeBaseName();

    for (const QString &idref : spineIds) {
        if (!manifest.contains(idref))
            continue;
        const ManifestItem item = manifest.value(idref);
        if (!item.mediaType.isEmpty() &&
            !item.mediaType.contains(QLatin1String("html"), Qt::CaseInsensitive) &&
            !item.mediaType.contains(QLatin1String("xml"), Qt::CaseInsensitive)) {
            continue;
        }
        QByteArray chBytes;
        if (!zip.readEntry(item.href, &chBytes))
            continue;

        const XhtmlResult xres = extractCleanXhtml(chBytes);
        EpubChapter ch;
        ch.index = doc.chapters.size();
        ch.href = item.href;
        ch.title = xres.title.isEmpty() ? QStringLiteral("Chapter %1").arg(ch.index + 1) : xres.title;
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

QString EpubReader::renderChapterHtml(const EpubChapter &chapter,
                                      const EpubDocument &doc,
                                      ReaderTheme theme,
                                      int fontSizePx,
                                      int lineHeightPct) {
    QString bg = QStringLiteral("#000000");
    QString fg = QStringLiteral("#E2E8F0");
    QString accent = QStringLiteral("#10B981");
    QString muted = QStringLiteral("#64748B");

    switch (theme) {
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

    const int fs = std::clamp(fontSizePx, 16, 36);
    const int lh = std::clamp(lineHeightPct, 125, 200);
    return QStringLiteral(
               "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>"
               "body { background-color:%1; color:%2; font-family:'Noto Serif','DejaVu Serif',Georgia,serif;"
               " font-size:%3px; line-height:%4%; margin:28px 56px 40px 56px; }"
               "h1,h2,h3 { font-family:'Noto Sans','DejaVu Sans',sans-serif; color:%5; margin-top:0.8em; margin-bottom:0.5em; }"
               "p { margin:0.65em 0; text-align:left; }"
               "blockquote { border-left:3px solid %5; margin-left:14px; padding-left:14px; color:%6; }"
               ".duo-meta { font-family:sans-serif; font-size:%7px; color:%6; border-bottom:1px solid %6; "
               "padding-bottom:8px; margin-bottom:18px; }"
               "</style></head><body>"
               "<div class=\"duo-meta\">%8 &mdash; %9 (%10 / %11)</div>"
               "%12"
               "</body></html>")
        .arg(bg, fg)
        .arg(fs)
        .arg(lh)
        .arg(accent, muted)
        .arg(std::max(13, fs - 6))
        .arg(doc.title.toHtmlEscaped(), chapter.title.toHtmlEscaped())
        .arg(chapter.index + 1)
        .arg(doc.chapters.size())
        .arg(chapter.htmlBody);
}

} // namespace duoread
