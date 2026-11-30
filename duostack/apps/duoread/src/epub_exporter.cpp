#include "epub_exporter.h"

#include "calibre_config.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QVector>

#include <zlib.h>

#include <cstring>

namespace duoread {

namespace {

void appendU16(QByteArray &buf, quint16 v) {
    buf.append(static_cast<char>(v & 0xff));
    buf.append(static_cast<char>((v >> 8) & 0xff));
}

void appendU32(QByteArray &buf, quint32 v) {
    buf.append(static_cast<char>(v & 0xff));
    buf.append(static_cast<char>((v >> 8) & 0xff));
    buf.append(static_cast<char>((v >> 16) & 0xff));
    buf.append(static_cast<char>((v >> 24) & 0xff));
}

QByteArray rawDeflate(const QByteArray &input, bool *okOut) {
    if (okOut) *okOut = false;
    z_stream zs{};
    if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
        return {};
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(input.constData()));
    zs.avail_in = static_cast<uInt>(input.size());

    QByteArray out;
    out.reserve(std::max<qsizetype>(64, input.size() / 2));
    char buf[16384];
    int rc = Z_OK;
    do {
        zs.next_out = reinterpret_cast<Bytef *>(buf);
        zs.avail_out = sizeof(buf);
        rc = deflate(&zs, Z_FINISH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            deflateEnd(&zs);
            return {};
        }
        const int have = static_cast<int>(sizeof(buf) - zs.avail_out);
        if (have > 0)
            out.append(buf, have);
    } while (rc != Z_STREAM_END);

    deflateEnd(&zs);
    if (okOut) *okOut = true;
    return out;
}

class SimpleZipWriter {
public:
    bool addFile(const QString &name, const QByteArray &data, bool storeUncompressed = false) {
        const QByteArray nameUtf8 = name.toUtf8();
        const quint32 crc = static_cast<quint32>(
            ::crc32(0L, reinterpret_cast<const Bytef *>(data.constData()), static_cast<uInt>(data.size())));

        quint16 method = 0;
        QByteArray payload = data;
        if (!storeUncompressed && !data.isEmpty()) {
            bool ok = false;
            const QByteArray comp = rawDeflate(data, &ok);
            if (ok && comp.size() < data.size()) {
                method = 8;
                payload = comp;
            }
        }

        const quint32 localOffset = static_cast<quint32>(m_body.size());
        const quint16 flags = storeUncompressed ? 0x0000 : 0x0800; // UTF-8 filename flag (0 on mimetype per OCF)

        // Local file header (30 bytes + filename)
        appendU32(m_body, 0x04034b50u);
        appendU16(m_body, 20); // version needed 2.0
        appendU16(m_body, flags);
        appendU16(m_body, method);
        appendU16(m_body, 0); // mod time
        appendU16(m_body, 0); // mod date
        appendU32(m_body, crc);
        appendU32(m_body, static_cast<quint32>(payload.size()));
        appendU32(m_body, static_cast<quint32>(data.size()));
        appendU16(m_body, static_cast<quint16>(nameUtf8.size()));
        appendU16(m_body, 0); // extra len
        m_body.append(nameUtf8);
        m_body.append(payload);

        // Central directory header (46 bytes + filename)
        appendU32(m_centralDir, 0x02014b50u);
        appendU16(m_centralDir, 20); // version made by
        appendU16(m_centralDir, 20); // version needed
        appendU16(m_centralDir, flags);
        appendU16(m_centralDir, method);
        appendU16(m_centralDir, 0);
        appendU16(m_centralDir, 0);
        appendU32(m_centralDir, crc);
        appendU32(m_centralDir, static_cast<quint32>(payload.size()));
        appendU32(m_centralDir, static_cast<quint32>(data.size()));
        appendU16(m_centralDir, static_cast<quint16>(nameUtf8.size()));
        appendU16(m_centralDir, 0); // extra
        appendU16(m_centralDir, 0); // comment
        appendU16(m_centralDir, 0); // disk start
        appendU16(m_centralDir, 0); // internal attr
        appendU32(m_centralDir, 0); // external attr
        appendU32(m_centralDir, localOffset);
        m_centralDir.append(nameUtf8);

        ++m_count;
        return true;
    }

    QByteArray finish() const {
        QByteArray out;
        out.reserve(m_body.size() + m_centralDir.size() + 22);
        out.append(m_body);
        const quint32 cdOffset = static_cast<quint32>(out.size());
        out.append(m_centralDir);

        // End of central directory (22 bytes)
        appendU32(out, 0x06054b50u);
        appendU16(out, 0); // disk
        appendU16(out, 0); // cd start disk
        appendU16(out, m_count);
        appendU16(out, m_count);
        appendU32(out, static_cast<quint32>(m_centralDir.size()));
        appendU32(out, cdOffset);
        appendU16(out, 0); // comment len
        return out;
    }

private:
    QByteArray m_body;
    QByteArray m_centralDir;
    quint16 m_count = 0;
};

QString xmlEscape(const QString &s) {
    QString out;
    out.reserve(s.size() + 16);
    for (const QChar c : s) {
        switch (c.unicode()) {
        case '&': out += QStringLiteral("&amp;"); break;
        case '<': out += QStringLiteral("&lt;"); break;
        case '>': out += QStringLiteral("&gt;"); break;
        case '"': out += QStringLiteral("&quot;"); break;
        case '\'': out += QStringLiteral("&apos;"); break;
        default: out += c; break;
        }
    }
    return out;
}

QString sanitizeChapterForXhtml(const QString &rawHtml) {
    QString s = rawHtml;
    static const QRegularExpression scriptRe(
        QStringLiteral("<(script|style|iframe)[^>]*>[\\s\\S]*?</\\1>"),
        QRegularExpression::CaseInsensitiveOption);
    s.remove(scriptRe);

    // Replace common HTML entities that aren't predefined XML entities
    s.replace(QStringLiteral("&nbsp;"), QStringLiteral("&#160;"));
    s.replace(QStringLiteral("&mdash;"), QStringLiteral("&#8212;"));
    s.replace(QStringLiteral("&ndash;"), QStringLiteral("&#8211;"));
    s.replace(QStringLiteral("&hellip;"), QStringLiteral("&#8230;"));
    s.replace(QStringLiteral("&rsquo;"), QStringLiteral("&#8217;"));
    s.replace(QStringLiteral("&lsquo;"), QStringLiteral("&#8216;"));
    s.replace(QStringLiteral("&rdquo;"), QStringLiteral("&#8221;"));
    s.replace(QStringLiteral("&ldquo;"), QStringLiteral("&#8220;"));

    // Escape stray bare '&' not starting a valid XML entity reference
    static const QRegularExpression bareAmpRe(QStringLiteral("&(?!(amp|lt|gt|quot|apos|#\\d+|#x[0-9a-fA-F]+);)"));
    s.replace(bareAmpRe, QStringLiteral("&amp;"));

    // Make void HTML tags XML-friendly self-closing
    static const QRegularExpression brRe(QStringLiteral("<(br|hr)(\\s[^>]*)?(?<!/)>"), QRegularExpression::CaseInsensitiveOption);
    s.replace(brRe, QStringLiteral("<\\1\\2/>"));
    static const QRegularExpression imgRe(QStringLiteral("<img(\\s[^>]*?)?(?<!/)>"), QRegularExpression::CaseInsensitiveOption);
    s.replace(imgRe, QStringLiteral("<img\\1/>"));

    if (s.trimmed().isEmpty())
        return QStringLiteral("<p></p>");
    if (!s.contains(QLatin1Char('<'))) {
        // Plain text chapter -> wrap lines in paragraphs
        const QStringList lines = s.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        QString wrapped;
        for (const QString &ln : lines) {
            const QString t = ln.trimmed();
            if (!t.isEmpty())
                wrapped += QStringLiteral("<p>") + xmlEscape(t) + QStringLiteral("</p>\n");
        }
        return wrapped.isEmpty() ? QStringLiteral("<p></p>") : wrapped;
    }
    return s;
}

QPair<QString, QString> detectCoverFormat(const QByteArray &bytes) {
    if (bytes.size() >= 8 && bytes.startsWith("\x89PNG\r\n\x1a\n"))
        return {QStringLiteral("cover.png"), QStringLiteral("image/png")};
    if (bytes.size() >= 12 && bytes.startsWith("RIFF") && bytes.mid(8, 4) == "WEBP")
        return {QStringLiteral("cover.webp"), QStringLiteral("image/webp")};
    return {QStringLiteral("cover.jpg"), QStringLiteral("image/jpeg")};
}

} // namespace

bool EpubExporter::exportLnNovel(const LnNovel &novel,
                                 const QString &destPath,
                                 const QByteArray &coverBytes,
                                 QString *errorOut,
                                 int *exportedChaptersOut) {
    if (exportedChaptersOut)
        *exportedChaptersOut = 0;

    struct ExportCh {
        QString title;
        QString html;
        QString href;
        QString id;
    };

    const QString nKey = novel.uniqueKey();
    QVector<ExportCh> chapters;
    chapters.reserve(novel.chapters.size());

    for (int i = 0; i < novel.chapters.size(); ++i) {
        const auto &ch = novel.chapters.at(i);
        const QString html = CalibreConfigStore::loadCachedChapterHtml(nKey, ch.path);
        if (html.trimmed().isEmpty())
            continue;
        const int num = chapters.size() + 1;
        ExportCh ec;
        ec.title = ch.name.trimmed().isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : ch.name.trimmed();
        ec.html = sanitizeChapterForXhtml(html);
        ec.id = QStringLiteral("ch%1").arg(num, 4, 10, QLatin1Char('0'));
        ec.href = ec.id + QStringLiteral(".xhtml");
        chapters.append(ec);
    }

    if (chapters.isEmpty()) {
        if (errorOut)
            *errorOut = QStringLiteral("No downloaded chapters available to export. Download chapters first.");
        return false;
    }

    SimpleZipWriter zip;
    // Entry 0 MUST be stored uncompressed with exact MIME string per EPUB OCF spec
    zip.addFile(QStringLiteral("mimetype"), QByteArrayLiteral("application/epub+zip"), true);

    zip.addFile(
        QStringLiteral("META-INF/container.xml"),
        QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
            "  <rootfiles>\n"
            "    <rootfile full-path=\"OEBPS/content.opf\" media-type=\"application/oebps-package+xml\"/>\n"
            "  </rootfiles>\n"
            "</container>\n"));

    const QByteArray css = QByteArrayLiteral(
        "body { font-family: serif; line-height: 1.6; margin: 1.2em; }\n"
        "h1 { font-size: 1.35em; margin-bottom: 0.8em; }\n"
        "p { margin: 0.65em 0; }\n");
    zip.addFile(QStringLiteral("OEBPS/style.css"), css);

    QByteArray effCover = coverBytes;
    if (effCover.isEmpty())
        effCover = CalibreConfigStore::loadNovelArchivedCover(nKey);
    QString coverFile;
    QString coverMime;
    if (!effCover.isEmpty()) {
        const auto fmt = detectCoverFormat(effCover);
        coverFile = fmt.first;
        coverMime = fmt.second;
        zip.addFile(QStringLiteral("OEBPS/") + coverFile, effCover, false);
    }

    const QString titleEsc = xmlEscape(novel.displayTitle());
    const QString authorEsc = xmlEscape(novel.author.trimmed().isEmpty()
                                            ? (novel.pluginName.isEmpty() ? QStringLiteral("Unknown") : novel.pluginName)
                                            : novel.author.trimmed());
    const QString descEsc = xmlEscape(novel.summary.trimmed());
    const QString bookUid = QStringLiteral("urn:duoread:") + xmlEscape(nKey);
    const QString isoNow = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssZ"));

    // Build OPF, EPUB3 nav.xhtml, EPUB2 toc.ncx, and each chapter XHTML
    QString manifest;
    manifest += QStringLiteral("    <item id=\"nav\" href=\"nav.xhtml\" media-type=\"application/xhtml+xml\" properties=\"nav\"/>\n");
    manifest += QStringLiteral("    <item id=\"ncx\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>\n");
    manifest += QStringLiteral("    <item id=\"css\" href=\"style.css\" media-type=\"text/css\"/>\n");
    if (!coverFile.isEmpty()) {
        manifest += QStringLiteral("    <item id=\"cover-img\" href=\"%1\" media-type=\"%2\" properties=\"cover-image\"/>\n")
                        .arg(coverFile, coverMime);
    }

    QString spine;
    QString navItems;
    QString ncxPoints;

    for (int i = 0; i < chapters.size(); ++i) {
        const auto &ec = chapters.at(i);
        const QString chTitleEsc = xmlEscape(ec.title);
        manifest += QStringLiteral("    <item id=\"%1\" href=\"%2\" media-type=\"application/xhtml+xml\"/>\n")
                        .arg(ec.id, ec.href);
        spine += QStringLiteral("    <itemref idref=\"%1\"/>\n").arg(ec.id);
        navItems += QStringLiteral("        <li><a href=\"%1\">%2</a></li>\n").arg(ec.href, chTitleEsc);
        ncxPoints += QStringLiteral(
                         "    <navPoint id=\"navPoint-%1\" playOrder=\"%1\">\n"
                         "      <navLabel><text>%2</text></navLabel>\n"
                         "      <content src=\"%3\"/>\n"
                         "    </navPoint>\n")
                         .arg(i + 1)
                         .arg(chTitleEsc, ec.href);

        const QString chXhtml = QStringLiteral(
                                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                    "<!DOCTYPE html>\n"
                                    "<html xmlns=\"http://www.w3.org/1999/xhtml\">\n"
                                    "<head>\n"
                                    "  <meta charset=\"utf-8\"/>\n"
                                    "  <title>%1</title>\n"
                                    "  <link rel=\"stylesheet\" type=\"text/css\" href=\"style.css\"/>\n"
                                    "</head>\n"
                                    "<body>\n"
                                    "  <h1>%1</h1>\n"
                                    "%2\n"
                                    "</body>\n"
                                    "</html>\n")
                                    .arg(chTitleEsc, ec.html);
        zip.addFile(QStringLiteral("OEBPS/") + ec.href, chXhtml.toUtf8());
    }

    const QString navXhtml = QStringLiteral(
                                 "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                                 "<!DOCTYPE html>\n"
                                 "<html xmlns=\"http://www.w3.org/1999/xhtml\" xmlns:epub=\"http://www.idpf.org/2007/ops\">\n"
                                 "<head><meta charset=\"utf-8\"/><title>%1</title></head>\n"
                                 "<body>\n"
                                 "  <nav epub:type=\"toc\" id=\"toc\">\n"
                                 "    <h1>Table of Contents</h1>\n"
                                 "    <ol>\n"
                                 "%2"
                                 "    </ol>\n"
                                 "  </nav>\n"
                                 "</body>\n"
                                 "</html>\n")
                                 .arg(titleEsc, navItems);
    zip.addFile(QStringLiteral("OEBPS/nav.xhtml"), navXhtml.toUtf8());

    const QString tocNcx = QStringLiteral(
                               "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                               "<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\">\n"
                               "  <head>\n"
                               "    <meta name=\"dtb:uid\" content=\"%1\"/>\n"
                               "  </head>\n"
                               "  <docTitle><text>%2</text></docTitle>\n"
                               "  <navMap>\n"
                               "%3"
                               "  </navMap>\n"
                               "</ncx>\n")
                               .arg(bookUid, titleEsc, ncxPoints);
    zip.addFile(QStringLiteral("OEBPS/toc.ncx"), tocNcx.toUtf8());

    QString opf = QStringLiteral(
                      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                      "<package xmlns=\"http://www.idpf.org/2007/opf\" xmlns:opf=\"http://www.idpf.org/2007/opf\" "
                      "unique-identifier=\"bookid\" version=\"3.0\">\n"
                      "  <metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\" xmlns:opf=\"http://www.idpf.org/2007/opf\">\n"
                      "    <dc:identifier id=\"bookid\" opf:scheme=\"URI\">%1</dc:identifier>\n"
                      "    <dc:title>%2</dc:title>\n"
                      "    <dc:creator opf:role=\"aut\" opf:file-as=\"%3\">%3</dc:creator>\n"
                      "    <dc:language>en</dc:language>\n"
                      "    <dc:date>%4</dc:date>\n"
                      "    <meta property=\"dcterms:modified\">%4</meta>\n"
                      "    <meta name=\"calibre:timestamp\" content=\"%4\"/>\n"
                      "    <meta name=\"calibre:title_sort\" content=\"%2\"/>\n")
                      .arg(bookUid, titleEsc, authorEsc, isoNow);
    if (!descEsc.isEmpty())
        opf += QStringLiteral("    <dc:description>%1</dc:description>\n").arg(descEsc);
    if (!novel.pluginName.isEmpty()) {
        opf += QStringLiteral("    <dc:publisher>%1</dc:publisher>\n").arg(xmlEscape(novel.pluginName));
        opf += QStringLiteral("    <dc:source>%1</dc:source>\n").arg(xmlEscape(novel.pluginName));
    }
    // Emit rich Calibre tags (<dc:subject>) for genres, status, source & favorite!
    QStringList subjects;
    subjects.append(QStringLiteral("Light Novel"));
    if (!novel.status.trimmed().isEmpty() && novel.status != QLatin1String("Unknown"))
        subjects.append(novel.status.trimmed());
    if (novel.favorite)
        subjects.append(QStringLiteral("Favorite"));
    static const QRegularExpression genreSplitRe(QStringLiteral("[,;|/]+"));
    for (const QString &g : novel.genres.split(genreSplitRe, Qt::SkipEmptyParts)) {
        const QString t = g.trimmed();
        if (!t.isEmpty() && !subjects.contains(t, Qt::CaseInsensitive))
            subjects.append(t);
    }
    for (const QString &tag : novel.tags) {
        const QString t = tag.trimmed();
        if (!t.isEmpty() && !subjects.contains(t, Qt::CaseInsensitive))
            subjects.append(t);
    }
    for (const QString &subj : subjects)
        opf += QStringLiteral("    <dc:subject>%1</dc:subject>\n").arg(xmlEscape(subj));
    if (novel.favorite)
        opf += QStringLiteral("    <meta name=\"calibre:rating\" content=\"10\"/>\n");
    if (!coverFile.isEmpty())
        opf += QStringLiteral("    <meta name=\"cover\" content=\"cover-img\"/>\n");
    opf += QStringLiteral(
               "  </metadata>\n"
               "  <manifest>\n"
               "%1"
               "  </manifest>\n"
               "  <spine toc=\"ncx\">\n"
               "%2"
               "  </spine>\n"
               "</package>\n")
               .arg(manifest, spine);
    zip.addFile(QStringLiteral("OEBPS/content.opf"), opf.toUtf8());

    const QByteArray epubBytes = zip.finish();
    QDir().mkpath(QFileInfo(destPath).absolutePath());
    QSaveFile out(destPath);
    if (!out.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Could not open EPUB output path: %1").arg(destPath);
        return false;
    }
    if (out.write(epubBytes) != epubBytes.size() || !out.commit()) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to write EPUB file: %1").arg(destPath);
        return false;
    }

    if (exportedChaptersOut)
        *exportedChaptersOut = chapters.size();
    return true;
}

} // namespace duoread
