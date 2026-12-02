#pragma once

#include "kavita_models.h"

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class QNetworkAccessManager;
class QNetworkRequest;

namespace duomanga {

// Native Qt GraphQL client for Suwayomi-Server (Tachiyomi / Mihon .apk extension engine).
// Connects to POST /api/graphql and exposes extension repo management, .apk extension
// install/update/uninstall, source browsing, library sync, and chapter page fetching.
class SuwayomiClient : public QObject {
    Q_OBJECT
public:
    explicit SuwayomiClient(QObject *parent = nullptr);

    void setProfile(const MangaLibraryProfile &profile);
    const MangaLibraryProfile &profile() const { return m_profile; }
    void setAllowSelfSignedSsl(bool allow);
    bool allowSelfSignedSsl() const { return m_allowSelfSignedSsl; }
    QString serverUrl() const { return m_serverUrl; }
    QMap<QString, QString> authHeaders() const;

    static QString normalizeUrl(const QString &raw);
    QString resolveAssetUrl(const QString &raw) const;

    void pingServer(const QString &rawUrl, const QString &username = {}, const QString &password = {});
    void fetchExtensionRepos();
    void saveExtensionRepos(const QStringList &repos);
    void fetchExtensions();
    void updateExtension(const QString &pkgName, bool install, bool update, bool uninstall);
    void fetchSources();
    void fetchSourceManga(const QString &sourceId, const QString &mode, int page, const QString &query = {});
    void fetchLibraryMangas();
    void fetchMangaDetailAndChapters(int mangaId);
    void fetchMangaDetailForProbe(int mangaId, const QString &probeKey);
    void setMangaInLibrary(int mangaId, bool inLibrary);
    void fetchChapterPages(int chapterId, const QString &requestTag = {});
    void saveChapterProgress(int chapterId, int lastPageRead, bool isRead);

Q_SIGNALS:
    void serverPinged(bool ok, const QString &normalizedUrl, const QString &message);
    void extensionReposLoaded(bool ok, const QStringList &repos, const QString &error);
    void extensionReposSaved(bool ok, const QStringList &repos, const QString &error);
    void extensionsLoaded(bool ok, const QVector<duomanga::MangaExtensionMeta> &extensions, const QString &error);
    void extensionUpdated(bool ok, const duomanga::MangaExtensionMeta &extension, const QString &error);
    void sourcesLoaded(bool ok, const QVector<duomanga::MangaSourceMeta> &sources, const QString &error);
    void sourceMangaLoaded(const QString &sourceId,
                           const QString &mode,
                           int page,
                           bool ok,
                           const QVector<duomanga::KavitaSeries> &mangas,
                           bool hasNextPage,
                           const QString &error);
    void libraryMangasLoaded(bool ok, const QVector<duomanga::KavitaSeries> &mangas, const QString &error);
    void mangaDetailLoaded(int mangaId,
                           bool ok,
                           const duomanga::KavitaSeries &series,
                           const QVector<duomanga::KavitaChapter> &chapters,
                           const QString &error);
    void mangaDetailProbed(const QString &probeKey,
                           int mangaId,
                           bool readable,
                           int chapterCount,
                           const QString &reason);
    void mangaLibraryToggled(int mangaId, bool ok, bool inLibrary, const QString &error);
    void chapterPagesLoaded(int chapterId,
                            const QString &requestTag,
                            bool ok,
                            const QStringList &pageUrls,
                            const QString &error);

private:
    QNetworkAccessManager *m_nam = nullptr;
    MangaLibraryProfile m_profile;
    QString m_serverUrl;
    bool m_allowSelfSignedSsl = false;

    QNetworkRequest makeGraphqlRequest(const QString &baseUrl,
                                       const QString &username,
                                       const QString &password) const;
    void postGraphql(const QString &query,
                     const QJsonObject &variables,
                     std::function<void(bool ok, const QJsonObject &data, const QString &error)> cb,
                     const QString &overrideBaseUrl = {},
                     const QString &overrideUser = {},
                     const QString &overridePass = {});

    KavitaSeries parseMangaObject(const QJsonObject &o) const;
    MangaExtensionMeta parseExtensionObject(const QJsonObject &o) const;
    void fetchChaptersForManga(int mangaId, const KavitaSeries &series);
};

} // namespace duomanga
