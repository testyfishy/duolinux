#pragma once

#include "calibre_models.h"

#include <QByteArray>
#include <QString>

namespace duoread {

class EpubExporter {
public:
    // Builds a standalone standards-compliant EPUB 3 (+ NCX) archive from all
    // permanently cached chapters of an LNReader novel and writes it atomically
    // to destPath. Returns true on success.
    static bool exportLnNovel(const LnNovel &novel,
                              const QString &destPath,
                              const QByteArray &coverBytes = {},
                              QString *errorOut = nullptr,
                              int *exportedChaptersOut = nullptr);
};

} // namespace duoread
