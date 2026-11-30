#pragma once

#include "kavita_models.h"

#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QThread>
#include <QVector>

namespace duomanga {

class MangayomiWorker;

// Native C++ / QuickJS-NG Mangayomi JS manga extension engine.
// Runs all JS extension code and HTTP fetches on a dedicated QThread so the
// 60fps dual-screen manga reader UI never stalls. Zero third-party plugins bundled.
class MangayomiEngine : public QObject {
    Q_OBJECT
public:
    explicit MangayomiEngine(QObject *parent = nullptr);
    ~MangayomiEngine() override;

    void fetchRepository(const QString &libraryId, const QString &repoUrl);
    void installExtension(const QString &libraryId, const MangaExtensionMeta &meta);
    void uninstallExtension(const QString &libraryId, const QString &extId);

    void fetchMangaList(const QString &libraryId,
                        const QString &extId,
                        const QString &mode, // "popular" | "latest" | "search"
                        int page,
                        const QString &query = {});
    void globalSearch(const QString &libraryId, const QString &query);
    void fetchMangaDetail(const QString &libraryId,
                          const QString &extId,
                          const QString &mangaUrl);
    void fetchChapterPages(const QString &libraryId,
                           const QString &extId,
                           const QString &chapterUrl,
                           const QString &requestTag = {});

Q_SIGNALS:
    void repositoryLoaded(const QString &libraryId,
                          const QString &repoUrl,
                          bool ok,
                          const QVector<duomanga::MangaExtensionMeta> &extensions,
                          const QString &error);
    void extensionInstalled(const QString &libraryId,
                            bool ok,
                            const duomanga::MangaExtensionMeta &extension,
                            const QString &error);
    void extensionUninstalled(const QString &libraryId, const QString &extId);

    void mangaListLoaded(const QString &libraryId,
                         const QString &extId,
                         const QString &mode,
                         int page,
                         bool ok,
                         const QVector<duomanga::KavitaSeries> &mangas,
                         bool hasNextPage,
                         const QString &error);
    void globalSearchChunk(const QString &libraryId,
                           const QString &extId,
                           const QString &extName,
                           const QVector<duomanga::KavitaSeries> &mangas);
    void globalSearchFinished(const QString &libraryId, int totalMatches);

    void mangaDetailLoaded(const QString &libraryId,
                           const QString &extId,
                           bool ok,
                           const duomanga::KavitaSeries &series,
                           const QVector<duomanga::KavitaChapter> &chapters,
                           const QString &error);
    void chapterPagesLoaded(const QString &libraryId,
                            const QString &extId,
                            const QString &chapterUrl,
                            const QString &requestTag,
                            bool ok,
                            const QStringList &pageUrls,
                            const QMap<QString, QString> &headers,
                            const QString &error);

private:
    QThread m_thread;
    MangayomiWorker *m_worker = nullptr;
};

} // namespace duomanga
