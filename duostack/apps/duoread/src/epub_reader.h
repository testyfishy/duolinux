#pragma once

#include "calibre_models.h"

#include <QFont>
#include <QString>
#include <QVector>

namespace duoread {

struct EpubChapter {
    int index = 0;
    QString href;
    QString title;
    QString htmlBody;
    QString sanitizedHtmlBody;
};

struct EpubDocument {
    bool valid = false;
    QString error;
    QString filePath;
    QString title;
    QString author;
    QVector<EpubChapter> chapters;
};

class EpubReader {
public:
    static EpubDocument loadFromFile(const QString &filePath);
    static QString sanitizeWebChapterHtml(const QString &rawHtml);
    static QFont readerDefaultFont(const ReaderStyleOptions &style);
    static QString readerBackgroundHex(ReaderTheme theme);
    static QString readerStyleSheet(const ReaderStyleOptions &style);
    static QString readerStyleSheet(ReaderTheme theme, int fontSizePx, int lineHeightPct);
    static QString renderChapterFragment(const EpubChapter &chapter,
                                         const EpubDocument &doc,
                                         const ReaderStyleOptions &style,
                                         bool withTopDivider);
    static QString renderChapterFragment(const EpubChapter &chapter,
                                         const EpubDocument &doc,
                                         ReaderTheme theme,
                                         int fontSizePx,
                                         int lineHeightPct,
                                         bool withTopDivider);
    static QString renderChapterHtml(const EpubChapter &chapter,
                                     const EpubDocument &doc,
                                     const ReaderStyleOptions &style);
    static QString renderChapterHtml(const EpubChapter &chapter,
                                     const EpubDocument &doc,
                                     ReaderTheme theme,
                                     int fontSizePx,
                                     int lineHeightPct);
};

} // namespace duoread
