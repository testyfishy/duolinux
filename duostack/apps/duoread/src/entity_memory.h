#pragma once

#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

namespace duoread {

struct EntityRecord {
    QString name;
    QString category; // "Character", "Sect / Org", "Technique / Skill", "Place / Realm", "Title / Rank", "Term"
    int firstChapter = 0;
    int lastChapter = 0;
    int mentions = 0;
    QStringList snippets; // Up to 2 concise context snippets
};

struct ManualQuickNote {
    QString id;
    QString label;
    QString note;
    int chapterIndex = 0;
    qint64 createdEpochMs = 0;
};

struct ChapterIllustration {
    QString src;
    QString alt;
    int chapterIndex = 0;
};

// 100% deterministic, zero-LLM, zero-cloud C++ proper-noun / domain-term extractor
// & chapter illustration extractor + per-novel manual quick-note persistence.
class EntityMemoryEngine {
public:
    // Fast single-pass HTML-to-plain-text converter (also reusable for FTS5 indexing).
    static QString htmlToPlainText(const QString &html);

    // Scans chapters ({chapterIdx, htmlOrPlainText}) and extracts recurring proper nouns,
    // sects, skills/techniques, places/realms, and titles/ranks deterministically.
    static QVector<EntityRecord> extractFromChapters(const QVector<QPair<int, QString>> &chapters,
                                                     bool isHtml = true,
                                                     int maxEntities = 64);

    // Extracts <img src=...> illustrations from chapter HTML (supporting data: URIs and http/https URLs).
    static QVector<ChapterIllustration> extractIllustrations(const QString &html, int chapterIndex);

    // Per-novel quick-note pinning persistence.
    static QString manualNotesFilePath(const QString &bookKey);
    static QVector<ManualQuickNote> loadManualNotes(const QString &bookKey);
    static bool saveManualNotes(const QString &bookKey, const QVector<ManualQuickNote> &notes);
    static bool addManualNote(const QString &bookKey, const ManualQuickNote &note);
    static bool removeManualNote(const QString &bookKey, const QString &noteId);
    static bool migrateManualNotes(const QString &oldBookKey, const QString &newBookKey);
};

} // namespace duoread
