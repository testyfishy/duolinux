#pragma once

#include "calibre_models.h"

#include <QHash>
#include <QObject>
#include <QPair>
#include <QPixmap>
#include <QQueue>
#include <QSet>

class QNetworkAccessManager;
class QNetworkRequest;

namespace duoread {

class CalibreClient : public QObject {
    Q_OBJECT
public:
    explicit CalibreClient(QObject *parent = nullptr);

    void setConfig(const CalibreConfig &cfg);
    const CalibreConfig &config() const { return m_cfg; }

    static QString normalizeUrl(const QString &raw);

    void probeServer(const QString &rawUrl);
    void verifyAuth(const QString &baseUrl, const QString &username, const QString &password);
    void fetchOpdsFeed(const QString &pathOrUrl = QStringLiteral("/opds"));
    void searchOpds(const QString &query);
    void downloadBook(const CalibreBook &book, bool openAfterDownload);
    void toggleReadStatus(const CalibreBook &book, bool markRead);
    void uploadEpubToLibrary(const LibraryProfile &targetLibrary,
                             const QString &epubPath,
                             const QString &itemKey,
                             bool markReadAfterUpload = false);
    void requestCover(const QString &cacheKey, const QString &url);
    void clearPendingCoverQueue();

    QVector<CalibreBook> offlineBooks() const;
    void refreshOfflineIndex();

Q_SIGNALS:
    void serverProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void authenticated(bool ok, const QString &username, const QString &message);
    void feedLoaded(const QString &feedTitle, bool ok, const QVector<duoread::CalibreBook> &books, const QString &nextPageUrl, const QString &error);
    void coverReady(const QString &cacheKey, const QPixmap &pixmap);
    void bookDownloadFinished(const duoread::CalibreBook &book, bool openAfterDownload, bool ok, const QString &error);
    void readStatusSynced(const QString &bookKey, bool isRead, bool ok, const QString &message);
    void epubUploadFinished(const QString &itemKey,
                            const QString &targetLibraryId,
                            const QString &targetLibraryName,
                            const QString &uploadedBookId,
                            bool ok,
                            const QString &message);

private:
    QNetworkAccessManager *m_nam = nullptr;
    CalibreConfig m_cfg;
    QSet<QString> m_inflightCovers;
    QQueue<QPair<QString, QString>> m_coverQueue;
    QSet<QString> m_queuedCovers;
    QHash<QString, CalibreBook> m_offlineByKey;
    bool m_webSessionAuthed = false;
    QString m_webSessionBaseUrl;
    QString m_lastCsrfToken;

    void pumpCoverQueue();

    QNetworkRequest makeRequest(const QString &url, bool withAuth = true) const;
    QNetworkRequest makeRequestWithCreds(const QString &url, const QString &user, const QString &pass) const;
    void probeCandidates(const QStringList &candidates, int index, const QString &firstError);
    void annotateBook(CalibreBook &b) const;
    void performWebToggleRead(const CalibreBook &book, bool markRead, bool retriedLogin);
    void fetchWebLoginAndToggle(const CalibreBook &book, bool markRead);
    QVector<CalibreBook> parseOpdsFeed(const QByteArray &xmlBytes, const QString &baseUrl, QString *titleOut, QString *nextUrlOut) const;
};

} // namespace duoread
