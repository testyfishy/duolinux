#include "duo_chapter_pack.h"

#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <mutex>
#include <zlib.h>

namespace duoshared {

namespace {

// ============================================================================
// Little-endian binary helpers
// ============================================================================

void appendU16(QByteArray &buf, std::uint16_t v) {
    char b[2] = {
        static_cast<char>(v & 0xFFu),
        static_cast<char>((v >> 8) & 0xFFu),
    };
    buf.append(b, 2);
}

void appendU32(QByteArray &buf, std::uint32_t v) {
    char b[4] = {
        static_cast<char>(v & 0xFFu),
        static_cast<char>((v >> 8) & 0xFFu),
        static_cast<char>((v >> 16) & 0xFFu),
        static_cast<char>((v >> 24) & 0xFFu),
    };
    buf.append(b, 4);
}

void appendU64(QByteArray &buf, std::uint64_t v) {
    char b[8] = {
        static_cast<char>(v & 0xFFu),
        static_cast<char>((v >> 8) & 0xFFu),
        static_cast<char>((v >> 16) & 0xFFu),
        static_cast<char>((v >> 24) & 0xFFu),
        static_cast<char>((v >> 32) & 0xFFu),
        static_cast<char>((v >> 40) & 0xFFu),
        static_cast<char>((v >> 48) & 0xFFu),
        static_cast<char>((v >> 56) & 0xFFu),
    };
    buf.append(b, 8);
}

std::uint16_t readU16(const unsigned char *p) {
    return static_cast<std::uint16_t>(p[0]) |
           (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t readU32(const unsigned char *p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t readU64(const unsigned char *p) {
    return static_cast<std::uint64_t>(readU32(p)) |
           (static_cast<std::uint64_t>(readU32(p + 4)) << 32);
}

std::uint32_t computeCrc32(const QByteArray &data) {
    uLong crc = ::crc32(0L, Z_NULL, 0);
    if (!data.isEmpty()) {
        crc = ::crc32(crc,
                      reinterpret_cast<const Bytef *>(data.constData()),
                      static_cast<uInt>(data.size()));
    }
    return static_cast<std::uint32_t>(crc);
}

bool inflateRawDeflate(const unsigned char *src,
                       std::size_t srcLen,
                       std::size_t expectedOutLen,
                       QByteArray &out,
                       QString *errorOut) {
    z_stream zs{};
    if (::inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        if (errorOut)
            *errorOut = QStringLiteral("zlib inflateInit2 failed");
        return false;
    }

    out.clear();
    if (expectedOutLen > 0 && expectedOutLen <= (256u * 1024u * 1024u))
        out.reserve(static_cast<qsizetype>(expectedOutLen));

    zs.next_in = const_cast<Bytef *>(reinterpret_cast<const Bytef *>(src));
    zs.avail_in = static_cast<uInt>(srcLen);

    char chunk[65536];
    int ret = Z_OK;
    while (ret != Z_STREAM_END) {
        zs.next_out = reinterpret_cast<Bytef *>(chunk);
        zs.avail_out = sizeof(chunk);
        ret = ::inflate(&zs, Z_NO_FLUSH);
        if (ret != Z_OK && ret != Z_STREAM_END) {
            ::inflateEnd(&zs);
            if (errorOut)
                *errorOut = QStringLiteral("zlib inflate failed (%1)").arg(ret);
            out.clear();
            return false;
        }
        const std::size_t produced = sizeof(chunk) - zs.avail_out;
        if (produced > 0)
            out.append(chunk, static_cast<qsizetype>(produced));
        if (zs.avail_in == 0 && ret != Z_STREAM_END && produced == 0) {
            ::inflateEnd(&zs);
            if (errorOut)
                *errorOut = QStringLiteral("Truncated DEFLATE stream");
            out.clear();
            return false;
        }
    }

    ::inflateEnd(&zs);
    return true;
}

bool compressZlibBlob(const QByteArray &input, int level, QByteArray &output) {
    uLongf destLen = ::compressBound(static_cast<uLong>(input.size()));
    output.resize(static_cast<qsizetype>(destLen));
    const int zLevel = std::clamp(level, 1, 9);
    const int rc = ::compress2(reinterpret_cast<Bytef *>(output.data()),
                               &destLen,
                               reinterpret_cast<const Bytef *>(input.constData()),
                               static_cast<uLong>(input.size()),
                               zLevel);
    if (rc != Z_OK) {
        output.clear();
        return false;
    }
    output.resize(static_cast<qsizetype>(destLen));
    return true;
}

bool decompressZlibBlob(const unsigned char *src,
                        std::size_t srcLen,
                        std::size_t expectedOutLen,
                        QByteArray &out,
                        QString *errorOut) {
    if (expectedOutLen > (256u * 1024u * 1024u)) {
        if (errorOut)
            *errorOut = QStringLiteral("Uncompressed entry exceeds 256 MiB safety limit");
        return false;
    }
    out.resize(static_cast<qsizetype>(expectedOutLen));
    uLongf destLen = static_cast<uLongf>(expectedOutLen);
    const int rc = ::uncompress(reinterpret_cast<Bytef *>(out.data()),
                                &destLen,
                                reinterpret_cast<const Bytef *>(src),
                                static_cast<uLong>(srcLen));
    if (rc != Z_OK) {
        out.clear();
        if (errorOut)
            *errorOut = QStringLiteral("zlib uncompress failed (%1)").arg(rc);
        return false;
    }
    out.resize(static_cast<qsizetype>(destLen));
    return true;
}

// ============================================================================
// Runtime dlopen("libzstd.so.1") loader
// ============================================================================

template <typename FnPtr>
bool loadSym(void *handle, const char *name, FnPtr &out) {
    void *sym = ::dlsym(handle, name);
    if (!sym) {
        out = nullptr;
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
}

struct ZstdApi {
    std::size_t (*compress)(void *, std::size_t, const void *, std::size_t, int) = nullptr;
    std::size_t (*decompress)(void *, std::size_t, const void *, std::size_t) = nullptr;
    std::size_t (*compressBound)(std::size_t) = nullptr;
    unsigned (*isError)(std::size_t) = nullptr;
    const char *(*getErrorName)(std::size_t) = nullptr;
};

const ZstdApi *zstdApi() {
    static std::once_flag s_once;
    static ZstdApi s_api{};
    static bool s_ok = false;

    std::call_once(s_once, []() {
        static constexpr const char *kCandidates[] = {
            "libzstd.so.1",
            "libzstd.so",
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
        ok &= loadSym(handle, "ZSTD_compress", s_api.compress);
        ok &= loadSym(handle, "ZSTD_decompress", s_api.decompress);
        ok &= loadSym(handle, "ZSTD_compressBound", s_api.compressBound);
        ok &= loadSym(handle, "ZSTD_isError", s_api.isError);
        ok &= loadSym(handle, "ZSTD_getErrorName", s_api.getErrorName);

        if (!ok) {
            ::dlclose(handle);
            s_api = ZstdApi{};
            return;
        }
        s_ok = true;
    });

    return s_ok ? &s_api : nullptr;
}

// ============================================================================
// .duopack format constants & helpers
// ============================================================================

constexpr char kPackMagic[8] = {'D', 'U', 'O', 'P', 'A', 'C', 'K', '1'};
constexpr std::uint32_t kPackVersion = 1;
constexpr std::uint64_t kPackHeaderSize = 24;
constexpr std::uint64_t kPackIndexEntryFixedSize = 36;

constexpr std::uint8_t kCodecRaw = 0;
constexpr std::uint8_t kCodecZstd = 1;
constexpr std::uint8_t kCodecZlib = 2;

struct RawPackRecord {
    QString key;
    std::uint8_t codec = kCodecRaw;
    QByteArray compressedBlob;
    std::uint64_t uncompressedSize = 0;
    std::uint32_t crc32 = 0;
};

RawPackRecord encodePackEntry(const QString &key, const QByteArray &data, int compressionLevel) {
    RawPackRecord rec;
    rec.key = key;
    rec.uncompressedSize = static_cast<std::uint64_t>(data.size());
    rec.crc32 = computeCrc32(data);

    if (data.size() < 48) {
        rec.codec = kCodecRaw;
        rec.compressedBlob = data;
        return rec;
    }

    if (const ZstdApi *api = zstdApi()) {
        const std::size_t bound = api->compressBound(static_cast<std::size_t>(data.size()));
        QByteArray out(static_cast<qsizetype>(bound), Qt::Uninitialized);
        const std::size_t res = api->compress(out.data(),
                                              bound,
                                              data.constData(),
                                              static_cast<std::size_t>(data.size()),
                                              std::clamp(compressionLevel, 1, 19));
        if (!api->isError(res) && res < static_cast<std::size_t>(data.size())) {
            out.resize(static_cast<qsizetype>(res));
            rec.codec = kCodecZstd;
            rec.compressedBlob = std::move(out);
            return rec;
        }
    } else {
        QByteArray out;
        if (compressZlibBlob(data, compressionLevel, out) && out.size() < data.size()) {
            rec.codec = kCodecZlib;
            rec.compressedBlob = std::move(out);
            return rec;
        }
    }

    rec.codec = kCodecRaw;
    rec.compressedBlob = data;
    return rec;
}

bool writeRawPackRecords(const QString &path,
                         const QVector<RawPackRecord> &records,
                         QString *errorOut) {
    const QFileInfo fi(path);
    if (!fi.dir().exists())
        fi.dir().mkpath(QStringLiteral("."));

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to open .duopack for writing: %1").arg(out.errorString());
        return false;
    }

    // Reserve 24-byte header; will fill after writing data region.
    QByteArray header(static_cast<qsizetype>(kPackHeaderSize), '\0');
    if (out.write(header) != static_cast<qint64>(kPackHeaderSize)) {
        out.cancelWriting();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to write .duopack header");
        return false;
    }

    QVector<std::uint64_t> dataOffsets;
    dataOffsets.reserve(records.size());
    std::uint64_t cursor = kPackHeaderSize;

    for (const RawPackRecord &rec : records) {
        dataOffsets.push_back(cursor);
        if (!rec.compressedBlob.isEmpty()) {
            const qint64 written = out.write(rec.compressedBlob);
            if (written != rec.compressedBlob.size()) {
                out.cancelWriting();
                if (errorOut)
                    *errorOut = QStringLiteral("Failed to write .duopack payload");
                return false;
            }
            cursor += static_cast<std::uint64_t>(written);
        }
    }

    const std::uint64_t indexOffset = cursor;
    QByteArray indexBuf;
    indexBuf.reserve(records.size() * 64);

    for (int i = 0; i < records.size(); ++i) {
        const RawPackRecord &rec = records[i];
        const QByteArray keyUtf8 = rec.key.toUtf8();
        appendU32(indexBuf, static_cast<std::uint32_t>(keyUtf8.size()));
        indexBuf.append(static_cast<char>(rec.codec));
        indexBuf.append('\0');
        indexBuf.append('\0');
        indexBuf.append('\0');
        appendU64(indexBuf, dataOffsets[i]);
        appendU64(indexBuf, static_cast<std::uint64_t>(rec.compressedBlob.size()));
        appendU64(indexBuf, rec.uncompressedSize);
        appendU32(indexBuf, rec.crc32);
        indexBuf.append(keyUtf8);
    }

    if (!indexBuf.isEmpty() && out.write(indexBuf) != indexBuf.size()) {
        out.cancelWriting();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to write .duopack index");
        return false;
    }

    // Rewrite header at offset 0.
    header.clear();
    header.append(kPackMagic, 8);
    appendU32(header, kPackVersion);
    appendU32(header, static_cast<std::uint32_t>(records.size()));
    appendU64(header, indexOffset);

    if (!out.seek(0) || out.write(header) != header.size()) {
        out.cancelWriting();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to finalize .duopack header");
        return false;
    }

    if (!out.commit()) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to commit .duopack: %1").arg(out.errorString());
        return false;
    }
    return true;
}

} // namespace

// ============================================================================
// DuoCbzReader & CBZ free functions
// ============================================================================

DuoCbzReader::~DuoCbzReader() {
    close();
}

void DuoCbzReader::close() {
    if (m_mapped) {
        m_file.unmap(m_mapped);
        m_mapped = nullptr;
    }
    if (m_file.isOpen())
        m_file.close();
    m_fileSize = 0;
    m_open = false;
    m_entries.clear();
    m_nameToIndex.clear();
}

bool DuoCbzReader::readSlice(std::uint64_t offset, std::uint64_t length, QByteArray &out) const {
    if (offset > m_fileSize || length > (m_fileSize - offset))
        return false;
    if (length == 0) {
        out.clear();
        return true;
    }
    if (m_mapped) {
        out = QByteArray(reinterpret_cast<const char *>(m_mapped + offset),
                         static_cast<qsizetype>(length));
        return true;
    }
    if (!m_file.seek(static_cast<qint64>(offset)))
        return false;
    out = m_file.read(static_cast<qint64>(length));
    return static_cast<std::uint64_t>(out.size()) == length;
}

bool DuoCbzReader::open(const QString &path, QString *errorOut) {
    close();

    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Cannot open CBZ: %1").arg(m_file.errorString());
        return false;
    }

    const qint64 sz = m_file.size();
    if (sz < 22) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("CBZ file too small");
        return false;
    }
    m_fileSize = static_cast<std::uint64_t>(sz);
    m_mapped = m_file.map(0, sz);

    // Search backwards for End of Central Directory (0x06054b50).
    const std::uint64_t searchLen = std::min<std::uint64_t>(m_fileSize, 22u + 65535u);
    const std::uint64_t searchStart = m_fileSize - searchLen;
    QByteArray tail;
    if (!readSlice(searchStart, searchLen, tail)) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to read CBZ tail");
        return false;
    }

    const auto *tailBytes = reinterpret_cast<const unsigned char *>(tail.constData());
    qint64 eocdRel = -1;
    for (qint64 i = static_cast<qint64>(searchLen) - 22; i >= 0; --i) {
        if (readU32(tailBytes + i) == 0x06054b50u) {
            const std::uint16_t commentLen = readU16(tailBytes + i + 20);
            if (static_cast<std::uint64_t>(i) + 22u + commentLen == searchLen) {
                eocdRel = i;
                break;
            }
        }
    }

    if (eocdRel < 0) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("CBZ EOCD signature not found");
        return false;
    }

    const unsigned char *eocd = tailBytes + eocdRel;
    const std::uint16_t totalEntries = readU16(eocd + 10);
    const std::uint32_t cdSize = readU32(eocd + 12);
    const std::uint32_t cdOffset = readU32(eocd + 16);

    if (static_cast<std::uint64_t>(cdOffset) + static_cast<std::uint64_t>(cdSize) > m_fileSize) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("CBZ Central Directory out of bounds");
        return false;
    }

    QByteArray cdBuf;
    if (!readSlice(cdOffset, cdSize, cdBuf)) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to read CBZ Central Directory");
        return false;
    }

    const auto *cdBytes = reinterpret_cast<const unsigned char *>(cdBuf.constData());
    std::uint64_t pos = 0;
    m_entries.reserve(totalEntries);

    for (std::uint16_t idx = 0; idx < totalEntries; ++idx) {
        if (pos + 46u > cdSize) {
            close();
            if (errorOut)
                *errorOut = QStringLiteral("Truncated CBZ Central Directory entry");
            return false;
        }
        if (readU32(cdBytes + pos) != 0x02014b50u) {
            close();
            if (errorOut)
                *errorOut = QStringLiteral("Invalid CBZ Central Directory signature");
            return false;
        }

        const std::uint16_t method = readU16(cdBytes + pos + 10);
        const std::uint32_t entryCrc = readU32(cdBytes + pos + 16);
        const std::uint32_t compSize = readU32(cdBytes + pos + 20);
        const std::uint32_t uncompSize = readU32(cdBytes + pos + 24);
        const std::uint16_t nameLen = readU16(cdBytes + pos + 28);
        const std::uint16_t extraLen = readU16(cdBytes + pos + 30);
        const std::uint16_t commentLen = readU16(cdBytes + pos + 32);
        const std::uint32_t localOff = readU32(cdBytes + pos + 42);

        const std::uint64_t entryTotal = 46u + nameLen + extraLen + commentLen;
        if (pos + entryTotal > cdSize) {
            close();
            if (errorOut)
                *errorOut = QStringLiteral("CBZ Central Directory entry overflows buffer");
            return false;
        }

        const QString name = QString::fromUtf8(
            reinterpret_cast<const char *>(cdBytes + pos + 46),
            static_cast<qsizetype>(nameLen));

        if (!name.endsWith(QLatin1Char('/'))) {
            ZipEntry entry;
            entry.name = name;
            entry.localHeaderOffset = localOff;
            entry.compressedSize = compSize;
            entry.uncompressedSize = uncompSize;
            entry.crc32 = entryCrc;
            entry.method = method;
            m_nameToIndex.insert(entry.name, static_cast<int>(m_entries.size()));
            m_entries.push_back(std::move(entry));
        }

        pos += entryTotal;
    }

    m_open = true;
    return true;
}

QStringList DuoCbzReader::pageNames() const {
    QStringList names;
    names.reserve(m_entries.size());
    for (const ZipEntry &e : m_entries)
        names.push_back(e.name);
    return names;
}

QByteArray DuoCbzReader::readPage(int index, QString *errorOut) const {
    if (!m_open || index < 0 || index >= m_entries.size()) {
        if (errorOut)
            *errorOut = QStringLiteral("CBZ page index out of range");
        return {};
    }

    const ZipEntry &e = m_entries[index];
    QByteArray lfh;
    if (!readSlice(e.localHeaderOffset, 30, lfh)) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to read CBZ local header");
        return {};
    }

    const auto *lh = reinterpret_cast<const unsigned char *>(lfh.constData());
    if (readU32(lh) != 0x04034b50u) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid CBZ local header signature");
        return {};
    }

    const std::uint16_t localNameLen = readU16(lh + 26);
    const std::uint16_t localExtraLen = readU16(lh + 28);
    const std::uint64_t dataOff = e.localHeaderOffset + 30u + localNameLen + localExtraLen;

    if (dataOff + e.compressedSize > m_fileSize) {
        if (errorOut)
            *errorOut = QStringLiteral("CBZ entry payload out of bounds");
        return {};
    }

    if (e.method == 0) {
        QByteArray out;
        if (!readSlice(dataOff, e.compressedSize, out)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to read CBZ stored page");
            return {};
        }
        return out;
    }

    if (e.method == 8) {
        QByteArray out;
        if (m_mapped) {
            if (!inflateRawDeflate(m_mapped + dataOff, e.compressedSize, e.uncompressedSize, out, errorOut))
                return {};
            return out;
        }
        QByteArray comp;
        if (!readSlice(dataOff, e.compressedSize, comp)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to read CBZ deflated page");
            return {};
        }
        if (!inflateRawDeflate(reinterpret_cast<const unsigned char *>(comp.constData()),
                               static_cast<std::size_t>(comp.size()),
                               e.uncompressedSize,
                               out,
                               errorOut)) {
            return {};
        }
        return out;
    }

    if (errorOut)
        *errorOut = QStringLiteral("Unsupported CBZ compression method: %1").arg(e.method);
    return {};
}

QByteArray DuoCbzReader::readPageByName(const QString &name, QString *errorOut) const {
    const auto it = m_nameToIndex.constFind(name);
    if (it == m_nameToIndex.constEnd()) {
        if (errorOut)
            *errorOut = QStringLiteral("CBZ page not found: %1").arg(name);
        return {};
    }
    return readPage(it.value(), errorOut);
}

bool writeCbz(const QString &path,
              const QStringList &pageNames,
              const QVector<QByteArray> &pageBlobs,
              QString *errorOut) {
    if (pageNames.size() != pageBlobs.size()) {
        if (errorOut)
            *errorOut = QStringLiteral("pageNames and pageBlobs size mismatch");
        return false;
    }
    if (pageNames.size() > 65535) {
        if (errorOut)
            *errorOut = QStringLiteral("Too many pages for standard ZIP32 CBZ");
        return false;
    }

    const QFileInfo fi(path);
    if (!fi.dir().exists())
        fi.dir().mkpath(QStringLiteral("."));

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Cannot open CBZ for writing: %1").arg(out.errorString());
        return false;
    }

    constexpr std::uint16_t kVersion = 20;
    constexpr std::uint16_t kUtf8Flag = 0x0800u;
    constexpr std::uint16_t kMethodStore = 0;
    constexpr std::uint16_t kDosTime = 0x0000u;
    constexpr std::uint16_t kDosDate = 0x5421u; // 2022-01-01

    QByteArray centralDir;
    centralDir.reserve(pageNames.size() * 64);

    std::uint64_t offset = 0;
    for (int i = 0; i < pageNames.size(); ++i) {
        const QByteArray nameUtf8 = pageNames[i].toUtf8();
        const QByteArray &blob = pageBlobs[i];

        if (nameUtf8.size() > 65535 || offset > 0xFFFFFFFFULL ||
            static_cast<std::uint64_t>(blob.size()) > 0xFFFFFFFFULL) {
            out.cancelWriting();
            if (errorOut)
                *errorOut = QStringLiteral("CBZ entry exceeds ZIP32 limits");
            return false;
        }

        const std::uint32_t entryCrc = computeCrc32(blob);
        const std::uint32_t sz32 = static_cast<std::uint32_t>(blob.size());
        const std::uint16_t nameLen16 = static_cast<std::uint16_t>(nameUtf8.size());

        QByteArray lfh;
        lfh.reserve(30 + nameUtf8.size());
        appendU32(lfh, 0x04034b50u);
        appendU16(lfh, kVersion);
        appendU16(lfh, kUtf8Flag);
        appendU16(lfh, kMethodStore);
        appendU16(lfh, kDosTime);
        appendU16(lfh, kDosDate);
        appendU32(lfh, entryCrc);
        appendU32(lfh, sz32);
        appendU32(lfh, sz32);
        appendU16(lfh, nameLen16);
        appendU16(lfh, 0);
        lfh.append(nameUtf8);

        if (out.write(lfh) != lfh.size() || (!blob.isEmpty() && out.write(blob) != blob.size())) {
            out.cancelWriting();
            if (errorOut)
                *errorOut = QStringLiteral("Failed writing CBZ page %1").arg(i);
            return false;
        }

        appendU32(centralDir, 0x02014b50u);
        appendU16(centralDir, kVersion);
        appendU16(centralDir, kVersion);
        appendU16(centralDir, kUtf8Flag);
        appendU16(centralDir, kMethodStore);
        appendU16(centralDir, kDosTime);
        appendU16(centralDir, kDosDate);
        appendU32(centralDir, entryCrc);
        appendU32(centralDir, sz32);
        appendU32(centralDir, sz32);
        appendU16(centralDir, nameLen16);
        appendU16(centralDir, 0); // extra len
        appendU16(centralDir, 0); // comment len
        appendU16(centralDir, 0); // disk start
        appendU16(centralDir, 0); // internal attr
        appendU32(centralDir, 0); // external attr
        appendU32(centralDir, static_cast<std::uint32_t>(offset));
        centralDir.append(nameUtf8);

        offset += static_cast<std::uint64_t>(lfh.size()) + static_cast<std::uint64_t>(blob.size());
    }

    if (offset > 0xFFFFFFFFULL || static_cast<std::uint64_t>(centralDir.size()) > 0xFFFFFFFFULL) {
        out.cancelWriting();
        if (errorOut)
            *errorOut = QStringLiteral("CBZ archive exceeds ZIP32 4 GiB limit");
        return false;
    }

    const std::uint32_t cdOffset = static_cast<std::uint32_t>(offset);
    const std::uint32_t cdSize = static_cast<std::uint32_t>(centralDir.size());
    const std::uint16_t count16 = static_cast<std::uint16_t>(pageNames.size());

    QByteArray eocd;
    eocd.reserve(22);
    appendU32(eocd, 0x06054b50u);
    appendU16(eocd, 0);
    appendU16(eocd, 0);
    appendU16(eocd, count16);
    appendU16(eocd, count16);
    appendU32(eocd, cdSize);
    appendU32(eocd, cdOffset);
    appendU16(eocd, 0);

    if ((!centralDir.isEmpty() && out.write(centralDir) != centralDir.size()) ||
        out.write(eocd) != eocd.size()) {
        out.cancelWriting();
        if (errorOut)
            *errorOut = QStringLiteral("Failed writing CBZ Central Directory/EOCD");
        return false;
    }

    if (!out.commit()) {
        if (errorOut)
            *errorOut = QStringLiteral("Failed to commit CBZ: %1").arg(out.errorString());
        return false;
    }
    return true;
}

QByteArray readCbzPage(const QString &path, int index, QString *errorOut) {
    DuoCbzReader reader;
    if (!reader.open(path, errorOut))
        return {};
    return reader.readPage(index, errorOut);
}

int cbzPageCount(const QString &path) {
    DuoCbzReader reader;
    if (!reader.open(path))
        return -1;
    return reader.pageCount();
}

QStringList listCbzPages(const QString &path) {
    DuoCbzReader reader;
    if (!reader.open(path))
        return {};
    return reader.pageNames();
}

// ============================================================================
// DuoZstdPackReader & .duopack free functions
// ============================================================================

bool isZstdAvailable() {
    return zstdApi() != nullptr;
}

DuoZstdPackReader::~DuoZstdPackReader() {
    close();
}

void DuoZstdPackReader::close() {
    if (m_mapped) {
        m_file.unmap(m_mapped);
        m_mapped = nullptr;
    }
    if (m_file.isOpen())
        m_file.close();
    m_fileSize = 0;
    m_open = false;
    m_entries.clear();
    m_keyToIndex.clear();
}

bool DuoZstdPackReader::readSlice(std::uint64_t offset, std::uint64_t length, QByteArray &out) const {
    if (offset > m_fileSize || length > (m_fileSize - offset))
        return false;
    if (length == 0) {
        out.clear();
        return true;
    }
    if (m_mapped) {
        out = QByteArray(reinterpret_cast<const char *>(m_mapped + offset),
                         static_cast<qsizetype>(length));
        return true;
    }
    if (!m_file.seek(static_cast<qint64>(offset)))
        return false;
    out = m_file.read(static_cast<qint64>(length));
    return static_cast<std::uint64_t>(out.size()) == length;
}

bool DuoZstdPackReader::open(const QString &path, QString *errorOut) {
    close();

    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = QStringLiteral("Cannot open .duopack: %1").arg(m_file.errorString());
        return false;
    }

    const qint64 sz = m_file.size();
    if (sz < static_cast<qint64>(kPackHeaderSize)) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral(".duopack file too small");
        return false;
    }
    m_fileSize = static_cast<std::uint64_t>(sz);
    m_mapped = m_file.map(0, sz);

    QByteArray hdr;
    if (!readSlice(0, kPackHeaderSize, hdr)) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to read .duopack header");
        return false;
    }

    const auto *h = reinterpret_cast<const unsigned char *>(hdr.constData());
    if (std::memcmp(h, kPackMagic, 8) != 0) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("Invalid .duopack magic");
        return false;
    }

    const std::uint32_t version = readU32(h + 8);
    if (version != kPackVersion) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("Unsupported .duopack version: %1").arg(version);
        return false;
    }

    const std::uint32_t count = readU32(h + 12);
    const std::uint64_t indexOffset = readU64(h + 16);
    if (indexOffset < kPackHeaderSize || indexOffset > m_fileSize) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral(".duopack index offset out of range");
        return false;
    }

    const std::uint64_t indexBytesLen = m_fileSize - indexOffset;
    QByteArray idxBuf;
    if (!readSlice(indexOffset, indexBytesLen, idxBuf)) {
        close();
        if (errorOut)
            *errorOut = QStringLiteral("Failed to read .duopack index");
        return false;
    }

    const auto *p = reinterpret_cast<const unsigned char *>(idxBuf.constData());
    std::uint64_t pos = 0;
    m_entries.reserve(static_cast<qsizetype>(count));
    m_keyToIndex.reserve(static_cast<qsizetype>(count));

    for (std::uint32_t i = 0; i < count; ++i) {
        if (pos + kPackIndexEntryFixedSize > indexBytesLen) {
            close();
            if (errorOut)
                *errorOut = QStringLiteral("Truncated .duopack index entry");
            return false;
        }

        const std::uint32_t keyLen = readU32(p + pos);
        const std::uint8_t codec = p[pos + 4];
        const std::uint64_t dataOffset = readU64(p + pos + 8);
        const std::uint64_t compSize = readU64(p + pos + 16);
        const std::uint64_t uncompSize = readU64(p + pos + 24);
        const std::uint32_t entryCrc = readU32(p + pos + 32);

        pos += kPackIndexEntryFixedSize;
        if (pos + keyLen > indexBytesLen) {
            close();
            if (errorOut)
                *errorOut = QStringLiteral("Truncated .duopack entry key");
            return false;
        }
        if (dataOffset < kPackHeaderSize || dataOffset > indexOffset ||
            compSize > (indexOffset - dataOffset)) {
            close();
            if (errorOut)
                *errorOut = QStringLiteral(".duopack entry payload out of bounds");
            return false;
        }

        IndexEntry e;
        e.key = QString::fromUtf8(reinterpret_cast<const char *>(p + pos),
                                  static_cast<qsizetype>(keyLen));
        e.codec = codec;
        e.dataOffset = dataOffset;
        e.compressedSize = compSize;
        e.uncompressedSize = uncompSize;
        e.crc32 = entryCrc;

        m_keyToIndex.insert(e.key, static_cast<int>(m_entries.size()));
        m_entries.push_back(std::move(e));
        pos += keyLen;
    }

    m_open = true;
    return true;
}

QStringList DuoZstdPackReader::entryKeys() const {
    QStringList keys;
    keys.reserve(m_entries.size());
    for (const IndexEntry &e : m_entries)
        keys.push_back(e.key);
    return keys;
}

QByteArray DuoZstdPackReader::readEntryAt(int index, QString *errorOut) const {
    if (!m_open || index < 0 || index >= m_entries.size()) {
        if (errorOut)
            *errorOut = QStringLiteral(".duopack entry index out of range");
        return {};
    }

    const IndexEntry &e = m_entries[index];
    if (e.uncompressedSize == 0)
        return {};
    if (e.uncompressedSize > (256u * 1024u * 1024u)) {
        if (errorOut)
            *errorOut = QStringLiteral(".duopack entry exceeds 256 MiB limit");
        return {};
    }

    QByteArray compBuf;
    const unsigned char *srcPtr = nullptr;
    if (m_mapped) {
        srcPtr = m_mapped + e.dataOffset;
    } else {
        if (!readSlice(e.dataOffset, e.compressedSize, compBuf)) {
            if (errorOut)
                *errorOut = QStringLiteral("Failed to read .duopack entry bytes");
            return {};
        }
        srcPtr = reinterpret_cast<const unsigned char *>(compBuf.constData());
    }

    QByteArray out;
    if (e.codec == kCodecRaw) {
        out = QByteArray(reinterpret_cast<const char *>(srcPtr),
                         static_cast<qsizetype>(e.compressedSize));
    } else if (e.codec == kCodecZstd) {
        const ZstdApi *api = zstdApi();
        if (!api) {
            if (errorOut)
                *errorOut = QStringLiteral("libzstd.so.1 required to read Zstd .duopack entry");
            return {};
        }
        out.resize(static_cast<qsizetype>(e.uncompressedSize));
        const std::size_t res = api->decompress(out.data(),
                                                static_cast<std::size_t>(e.uncompressedSize),
                                                srcPtr,
                                                static_cast<std::size_t>(e.compressedSize));
        if (api->isError(res)) {
            if (errorOut)
                *errorOut = QStringLiteral("ZSTD_decompress failed: %1")
                                .arg(QString::fromUtf8(api->getErrorName(res)));
            return {};
        }
        out.resize(static_cast<qsizetype>(res));
    } else if (e.codec == kCodecZlib) {
        if (!decompressZlibBlob(srcPtr,
                                static_cast<std::size_t>(e.compressedSize),
                                static_cast<std::size_t>(e.uncompressedSize),
                                out,
                                errorOut)) {
            return {};
        }
    } else {
        if (errorOut)
            *errorOut = QStringLiteral("Unknown .duopack codec: %1").arg(e.codec);
        return {};
    }

    if (computeCrc32(out) != e.crc32) {
        if (errorOut)
            *errorOut = QStringLiteral(".duopack CRC32 mismatch for entry '%1'").arg(e.key);
        return {};
    }
    return out;
}

QByteArray DuoZstdPackReader::readEntry(const QString &key, bool *foundOut, QString *errorOut) const {
    const auto it = m_keyToIndex.constFind(key);
    if (it == m_keyToIndex.constEnd()) {
        if (foundOut)
            *foundOut = false;
        return {};
    }
    if (foundOut)
        *foundOut = true;
    return readEntryAt(it.value(), errorOut);
}

bool writeZstdPack(const QString &path,
                   const QVector<PackEntry> &entries,
                   int compressionLevel,
                   QString *errorOut) {
    QVector<RawPackRecord> records;
    records.reserve(entries.size());
    QHash<QString, int> seen;

    for (const PackEntry &e : entries) {
        RawPackRecord rec = encodePackEntry(e.key, e.data, compressionLevel);
        const auto it = seen.constFind(e.key);
        if (it != seen.constEnd()) {
            records[it.value()] = std::move(rec);
        } else {
            seen.insert(e.key, static_cast<int>(records.size()));
            records.push_back(std::move(rec));
        }
    }

    return writeRawPackRecords(path, records, errorOut);
}

bool writeZstdPack(const QString &path,
                   const QStringList &keys,
                   const QVector<QByteArray> &blobs,
                   int compressionLevel,
                   QString *errorOut) {
    if (keys.size() != blobs.size()) {
        if (errorOut)
            *errorOut = QStringLiteral("keys and blobs size mismatch");
        return false;
    }
    QVector<PackEntry> entries;
    entries.reserve(keys.size());
    for (int i = 0; i < keys.size(); ++i)
        entries.push_back({keys[i], blobs[i]});
    return writeZstdPack(path, entries, compressionLevel, errorOut);
}

bool upsertZstdPackEntries(const QString &path,
                           const QVector<PackEntry> &updates,
                           int compressionLevel,
                           QString *errorOut) {
    QVector<RawPackRecord> records;
    QHash<QString, int> keyToIdx;

    // Preserve existing raw compressed entries without re-compressing untouched chapters.
    if (QFileInfo::exists(path)) {
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly)) {
            const qint64 sz = existing.size();
            if (sz >= static_cast<qint64>(kPackHeaderSize)) {
                const QByteArray hdr = existing.read(static_cast<qint64>(kPackHeaderSize));
                const auto *h = reinterpret_cast<const unsigned char *>(hdr.constData());
                if (hdr.size() == static_cast<qsizetype>(kPackHeaderSize) &&
                    std::memcmp(h, kPackMagic, 8) == 0 &&
                    readU32(h + 8) == kPackVersion) {
                    const std::uint32_t count = readU32(h + 12);
                    const std::uint64_t indexOffset = readU64(h + 16);
                    if (indexOffset >= kPackHeaderSize && indexOffset <= static_cast<std::uint64_t>(sz) &&
                        existing.seek(static_cast<qint64>(indexOffset))) {
                        const QByteArray idxBuf = existing.readAll();
                        const auto *p = reinterpret_cast<const unsigned char *>(idxBuf.constData());
                        const std::uint64_t idxLen = static_cast<std::uint64_t>(idxBuf.size());
                        std::uint64_t pos = 0;

                        records.reserve(static_cast<qsizetype>(count) + updates.size());
                        for (std::uint32_t i = 0; i < count; ++i) {
                            if (pos + kPackIndexEntryFixedSize > idxLen)
                                break;
                            const std::uint32_t keyLen = readU32(p + pos);
                            const std::uint8_t codec = p[pos + 4];
                            const std::uint64_t dataOffset = readU64(p + pos + 8);
                            const std::uint64_t compSize = readU64(p + pos + 16);
                            const std::uint64_t uncompSize = readU64(p + pos + 24);
                            const std::uint32_t entryCrc = readU32(p + pos + 32);
                            pos += kPackIndexEntryFixedSize;
                            if (pos + keyLen > idxLen)
                                break;
                            const QString key = QString::fromUtf8(
                                reinterpret_cast<const char *>(p + pos),
                                static_cast<qsizetype>(keyLen));
                            pos += keyLen;

                            if (dataOffset >= kPackHeaderSize && dataOffset + compSize <= indexOffset &&
                                existing.seek(static_cast<qint64>(dataOffset))) {
                                RawPackRecord rec;
                                rec.key = key;
                                rec.codec = codec;
                                rec.compressedBlob = existing.read(static_cast<qint64>(compSize));
                                rec.uncompressedSize = uncompSize;
                                rec.crc32 = entryCrc;
                                if (static_cast<std::uint64_t>(rec.compressedBlob.size()) == compSize) {
                                    keyToIdx.insert(rec.key, static_cast<int>(records.size()));
                                    records.push_back(std::move(rec));
                                }
                            }
                        }
                    }
                }
            }
            existing.close();
        }
    }

    for (const PackEntry &upd : updates) {
        RawPackRecord rec = encodePackEntry(upd.key, upd.data, compressionLevel);
        const auto it = keyToIdx.constFind(upd.key);
        if (it != keyToIdx.constEnd()) {
            records[it.value()] = std::move(rec);
        } else {
            keyToIdx.insert(upd.key, static_cast<int>(records.size()));
            records.push_back(std::move(rec));
        }
    }

    return writeRawPackRecords(path, records, errorOut);
}

QByteArray readZstdPackEntry(const QString &path,
                             const QString &key,
                             bool *foundOut,
                             QString *errorOut) {
    DuoZstdPackReader reader;
    if (!reader.open(path, errorOut)) {
        if (foundOut)
            *foundOut = false;
        return {};
    }
    return reader.readEntry(key, foundOut, errorOut);
}

QStringList listZstdPackEntries(const QString &path) {
    DuoZstdPackReader reader;
    if (!reader.open(path))
        return {};
    return reader.entryKeys();
}

} // namespace duoshared
