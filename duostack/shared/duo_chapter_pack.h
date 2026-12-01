#pragma once

#include <QByteArray>
#include <QFile>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstdint>

namespace duoshared {

// ============================================================================
// Standard uncompressed .cbz (ZIP STORE method 0) writer & random-access reader
// ============================================================================

class DuoCbzReader {
public:
    DuoCbzReader() = default;
    ~DuoCbzReader();

    DuoCbzReader(const DuoCbzReader &) = delete;
    DuoCbzReader &operator=(const DuoCbzReader &) = delete;

    bool open(const QString &path, QString *errorOut = nullptr);
    void close();
    bool isOpen() const { return m_open; }

    int pageCount() const { return static_cast<int>(m_entries.size()); }
    QStringList pageNames() const;
    QByteArray readPage(int index, QString *errorOut = nullptr) const;
    QByteArray readPageByName(const QString &name, QString *errorOut = nullptr) const;

private:
    struct ZipEntry {
        QString name;
        std::uint64_t localHeaderOffset = 0;
        std::uint32_t compressedSize = 0;
        std::uint32_t uncompressedSize = 0;
        std::uint32_t crc32 = 0;
        std::uint16_t method = 0;
    };

    bool readSlice(std::uint64_t offset, std::uint64_t length, QByteArray &out) const;

    mutable QFile m_file;
    unsigned char *m_mapped = nullptr;
    std::uint64_t m_fileSize = 0;
    bool m_open = false;
    QVector<ZipEntry> m_entries;
    QHash<QString, int> m_nameToIndex;
};

// Atomically writes a standard ZIP-STORE (method 0) .cbz archive with zlib CRC32.
bool writeCbz(const QString &path,
              const QStringList &pageNames,
              const QVector<QByteArray> &pageBlobs,
              QString *errorOut = nullptr);

// Random-access page read via mmap/QFile (supports both STORE method 0 and DEFLATE method 8).
QByteArray readCbzPage(const QString &path, int index, QString *errorOut = nullptr);

// Returns number of non-directory entries in a .cbz archive, or -1 on error.
int cbzPageCount(const QString &path);

// Returns ordered list of entry names inside a .cbz archive.
QStringList listCbzPages(const QString &path);

// ============================================================================
// Single-file Zstd novel chapter pack (.duopack) with zlib fallback
// ============================================================================

struct PackEntry {
    QString key;
    QByteArray data;
};

class DuoZstdPackReader {
public:
    DuoZstdPackReader() = default;
    ~DuoZstdPackReader();

    DuoZstdPackReader(const DuoZstdPackReader &) = delete;
    DuoZstdPackReader &operator=(const DuoZstdPackReader &) = delete;

    bool open(const QString &path, QString *errorOut = nullptr);
    void close();
    bool isOpen() const { return m_open; }

    int entryCount() const { return static_cast<int>(m_entries.size()); }
    QStringList entryKeys() const;
    bool contains(const QString &key) const { return m_keyToIndex.contains(key); }
    QByteArray readEntry(const QString &key, bool *foundOut = nullptr, QString *errorOut = nullptr) const;
    QByteArray readEntryAt(int index, QString *errorOut = nullptr) const;

private:
    struct IndexEntry {
        QString key;
        std::uint8_t codec = 0;
        std::uint64_t dataOffset = 0;
        std::uint64_t compressedSize = 0;
        std::uint64_t uncompressedSize = 0;
        std::uint32_t crc32 = 0;
    };

    bool readSlice(std::uint64_t offset, std::uint64_t length, QByteArray &out) const;

    mutable QFile m_file;
    unsigned char *m_mapped = nullptr;
    std::uint64_t m_fileSize = 0;
    bool m_open = false;
    QVector<IndexEntry> m_entries;
    QHash<QString, int> m_keyToIndex;
};

// Returns true if libzstd.so.1 (or libzstd.so) was loaded at runtime.
// When false, .duopack transparently falls back to zlib compression.
bool isZstdAvailable();

bool writeZstdPack(const QString &path,
                   const QVector<PackEntry> &entries,
                   int compressionLevel = 3,
                   QString *errorOut = nullptr);

bool writeZstdPack(const QString &path,
                   const QStringList &keys,
                   const QVector<QByteArray> &blobs,
                   int compressionLevel = 3,
                   QString *errorOut = nullptr);

// Atomically adds or updates chapters in an existing (or new) .duopack without
// re-compressing untouched entries.
bool upsertZstdPackEntries(const QString &path,
                           const QVector<PackEntry> &updates,
                           int compressionLevel = 3,
                           QString *errorOut = nullptr);

QByteArray readZstdPackEntry(const QString &path,
                             const QString &key,
                             bool *foundOut = nullptr,
                             QString *errorOut = nullptr);

QStringList listZstdPackEntries(const QString &path);

// Convenience namespace-like static facade matching DuoChapterPack::* style.
struct DuoChapterPack {
    static bool writeCbz(const QString &path,
                         const QStringList &pageNames,
                         const QVector<QByteArray> &pageBlobs,
                         QString *errorOut = nullptr) {
        return ::duoshared::writeCbz(path, pageNames, pageBlobs, errorOut);
    }
    static QByteArray readCbzPage(const QString &path, int index, QString *errorOut = nullptr) {
        return ::duoshared::readCbzPage(path, index, errorOut);
    }
    static int cbzPageCount(const QString &path) {
        return ::duoshared::cbzPageCount(path);
    }
    static QStringList listCbzPages(const QString &path) {
        return ::duoshared::listCbzPages(path);
    }
    static bool isZstdAvailable() {
        return ::duoshared::isZstdAvailable();
    }
    static bool writeZstdPack(const QString &path,
                              const QVector<PackEntry> &entries,
                              int compressionLevel = 3,
                              QString *errorOut = nullptr) {
        return ::duoshared::writeZstdPack(path, entries, compressionLevel, errorOut);
    }
    static bool writeZstdPack(const QString &path,
                              const QStringList &keys,
                              const QVector<QByteArray> &blobs,
                              int compressionLevel = 3,
                              QString *errorOut = nullptr) {
        return ::duoshared::writeZstdPack(path, keys, blobs, compressionLevel, errorOut);
    }
    static bool upsertZstdPackEntries(const QString &path,
                                      const QVector<PackEntry> &updates,
                                      int compressionLevel = 3,
                                      QString *errorOut = nullptr) {
        return ::duoshared::upsertZstdPackEntries(path, updates, compressionLevel, errorOut);
    }
    static QByteArray readZstdPackEntry(const QString &path,
                                        const QString &key,
                                        bool *foundOut = nullptr,
                                        QString *errorOut = nullptr) {
        return ::duoshared::readZstdPackEntry(path, key, foundOut, errorOut);
    }
    static QStringList listZstdPackEntries(const QString &path) {
        return ::duoshared::listZstdPackEntries(path);
    }
};

} // namespace duoshared
