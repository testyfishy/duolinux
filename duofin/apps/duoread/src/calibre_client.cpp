#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_osk.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>
#include <QXmlStreamReader>

namespace duoread {

namespace {

QString resolveUrl(const QString &base, const QString &href) {
    if (href.isEmpty())
        return {};
    const QUrl h(href);
    if (!h.isRelative())
        return href;
    return QUrl(base).resolved(h).toString();
}

QString extractCalibreIdFromHref(const QString &href, const QString &entryId) {
    static const QRegularExpression dlRe(QStringLiteral("/(?:opds/)?(?:download|book|toggleread)/(\\d+)"));
    QRegularExpressionMatch m = dlRe.match(href);
    if (m.hasMatch())
        return m.captured(1);
    static const QRegularExpression idRe(QStringLiteral("(\\d+)$"));
    m = idRe.match(entryId);
    return m.hasMatch() ? m.captured(1) : QString();
}

QString safeCoverPath(const QString &key) {
    QString s;
    for (const QChar c : key) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            s.append(c);
        else
            s.append(QLatin1Char('_'));
    }
    return CalibreConfigStore::coverCacheDir() + QLatin1Char('/') + s + QStringLiteral(".img");
}

} // namespace

CalibreClient::CalibreClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {
    refreshOfflineIndex();
}

void CalibreClient::setConfig(const CalibreConfig &cfg) {
    m_cfg = cfg;
    m_cfg.serverUrl = normalizeUrl(m_cfg.serverUrl);
}

QString CalibreClient::normalizeUrl(const QString &raw) {
    QString s = raw.trimmed();
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    if (s.isEmpty())
        return {};
    if (!s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        s.prepend(QStringLiteral("http://"));
    }
    return s;
}

QNetworkRequest CalibreClient::makeRequestWithCreds(const QString &url, const QString &user, const QString &pass) const {
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/atom+xml, application/xml, application/json, */*");
    if (!user.trimmed().isEmpty()) {
        const QByteArray token = (user.trimmed() + QLatin1Char(':') + pass).toUtf8().toBase64();
        req.setRawHeader("Authorization", QByteArray("Basic ") + token);
    }
    return req;
}

QNetworkRequest CalibreClient::makeRequest(const QString &url, bool withAuth) const {
    if (withAuth)
        return makeRequestWithCreds(url, m_cfg.username, m_cfg.password);
    return makeRequestWithCreds(url, {}, {});
}

void CalibreClient::refreshOfflineIndex() {
    m_offlineByKey.clear();
    const QVector<CalibreBook> list = CalibreConfigStore::loadOfflineBooks();
    for (const auto &b : list)
        m_offlineByKey.insert(b.uniqueKey(), b);
}

QVector<CalibreBook> CalibreClient::offlineBooks() const {
    QVector<CalibreBook> out = CalibreConfigStore::loadOfflineBooks();
    for (auto &b : out)
        annotateBook(b);
    return out;
}

void CalibreClient::annotateBook(CalibreBook &b) const {
    const QString key = b.uniqueKey();
    const auto it = m_offlineByKey.constFind(key);
    if (it != m_offlineByKey.constEnd() && QFileInfo::exists(it.value().offlineEpubPath)) {
        b.isDownloadedOffline = true;
        b.offlineEpubPath = it.value().offlineEpubPath;
    } else {
        const QString fallback = CalibreConfigStore::offlineEpubPath(key);
        if (QFileInfo::exists(fallback)) {
            b.isDownloadedOffline = true;
            b.offlineEpubPath = fallback;
        }
    }
    int ch = 0;
    double ratio = 0.0;
    bool isRead = b.isRead;
    if (CalibreConfigStore::loadReadingProgress(key, &ch, &ratio, &isRead)) {
        b.lastChapter = ch;
        b.lastScrollRatio = ratio;
        b.isRead = isRead;
    }
}

void CalibreClient::probeServer(const QString &rawUrl) {
    const QStringList candidates = duoshared::buildServerUrlCandidates(rawUrl);
    if (candidates.isEmpty()) {
        Q_EMIT serverProbed(false, {}, QStringLiteral("Enter a Calibre-Web address or host:port"));
        return;
    }
    probeCandidates(candidates, 0, {});
}

void CalibreClient::probeCandidates(const QStringList &candidates, int index, const QString &firstError) {
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverProbed(false, {}, firstError);
        return;
    }
    const QString candidate = candidates.at(index);
    const QString probeUrl = candidate + QStringLiteral("/opds");
    QNetworkRequest req = makeRequest(probeUrl, false);
    req.setTransferTimeout(6000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        reply->deleteLater();

        if (code == 200 || code == 401 || code == 403) {
            const bool needsAuth = (code == 401 || code == 403);
            const QString msg = needsAuth
                                    ? QStringLiteral("Calibre-Web OPDS reachable (sign-in required)")
                                    : (body.contains("<feed") ? QStringLiteral("Calibre-Web OPDS reachable")
                                                              : QStringLiteral("Server reachable (HTTP %1)").arg(code));
            Q_EMIT serverProbed(true, candidate, msg);
            return;
        }

        const QString reason = (err == QNetworkReply::NoError) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primary = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, reason) : firstError;
        if (index + 1 < candidates.size()) {
            probeCandidates(candidates, index + 1, primary);
            return;
        }
        Q_EMIT serverProbed(false, candidate, primary);
    });
}

void CalibreClient::verifyAuth(const QString &baseUrl, const QString &username, const QString &password) {
    const QString base = normalizeUrl(baseUrl);
    if (base.isEmpty()) {
        Q_EMIT authenticated(false, {}, QStringLiteral("Server URL is empty"));
        return;
    }
    QNetworkRequest req = makeRequestWithCreds(base + QStringLiteral("/opds"), username, password);
    req.setTransferTimeout(8000);
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, base, username, password]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            m_cfg.serverUrl = base;
            m_cfg.username = username.trimmed();
            m_cfg.password = password;
            CalibreConfigStore::saveConfig(m_cfg);
            Q_EMIT authenticated(true,
                                 m_cfg.username.isEmpty() ? QStringLiteral("Guest") : m_cfg.username,
                                 QStringLiteral("Connected to Calibre-Web"));
            return;
        }
        Q_EMIT authenticated(false, username,
                             code > 0 ? QStringLiteral("Authentication failed (HTTP %1)").arg(code) : errStr);
    });
}

void CalibreClient::fetchOpdsFeed(const QString &pathOrUrl) {
    if (m_cfg.serverUrl.isEmpty()) {
        Q_EMIT feedLoaded({}, false, {}, QStringLiteral("No Calibre-Web server configured"));
        return;
    }
    const QString url = resolveUrl(m_cfg.serverUrl + QLatin1Char('/'),
                                   pathOrUrl.startsWith(QLatin1Char('/')) ? (m_cfg.serverUrl + pathOrUrl) : pathOrUrl);
    QNetworkReply *reply = m_nam->get(makeRequest(url, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url]() {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError) {
            Q_EMIT feedLoaded({}, false, {}, errStr);
            return;
        }
        QString title;
        QVector<CalibreBook> books = parseOpdsFeed(bytes, url, &title);
        for (auto &b : books)
            annotateBook(b);
        Q_EMIT feedLoaded(title, true, books, {});
    });
}

void CalibreClient::searchOpds(const QString &query) {
    QUrl u(m_cfg.serverUrl + QStringLiteral("/opds/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), query.trimmed());
    u.setQuery(q);
    fetchOpdsFeed(u.toString());
}

QVector<CalibreBook> CalibreClient::parseOpdsFeed(const QByteArray &xmlBytes,
                                                  const QString &baseUrl,
                                                  QString *titleOut) const {
    QVector<CalibreBook> books;
    QXmlStreamReader xr(xmlBytes);
    bool inEntry = false;
    bool inAuthor = false;
    CalibreBook cur;
    QString feedTitle;

    while (!xr.atEnd()) {
        const auto tok = xr.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("entry")) {
                inEntry = true;
                cur = CalibreBook{};
            } else if (!inEntry && tag == QLatin1String("title") && feedTitle.isEmpty()) {
                feedTitle = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            } else if (inEntry) {
                if (tag == QLatin1String("id")) {
                    cur.id = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (tag == QLatin1String("title")) {
                    cur.title = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (tag == QLatin1String("author")) {
                    inAuthor = true;
                } else if (inAuthor && tag == QLatin1String("name")) {
                    const QString a = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                    if (!a.isEmpty())
                        cur.author = cur.author.isEmpty() ? a : (cur.author + QStringLiteral(", ") + a);
                } else if (tag == QLatin1String("summary") || tag == QLatin1String("content")) {
                    if (cur.summary.isEmpty())
                        cur.summary = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (tag == QLatin1String("updated")) {
                    cur.updatedAt = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (tag == QLatin1String("link")) {
                    const QString rel = xr.attributes().value(QStringLiteral("rel")).toString().toLower();
                    const QString type = xr.attributes().value(QStringLiteral("type")).toString().toLower();
                    const QString href = resolveUrl(baseUrl, xr.attributes().value(QStringLiteral("href")).toString());
                    if ((rel.contains(QLatin1String("image")) || rel.contains(QLatin1String("thumbnail"))) &&
                        cur.coverUrl.isEmpty()) {
                        cur.coverUrl = href;
                    } else if (rel.contains(QLatin1String("acquisition")) ||
                               type.contains(QLatin1String("epub"))) {
                        if (cur.downloadUrl.isEmpty() || type.contains(QLatin1String("epub")))
                            cur.downloadUrl = href;
                    }
                }
            }
        } else if (tok == QXmlStreamReader::EndElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("author")) {
                inAuthor = false;
            } else if (tag == QLatin1String("entry") && inEntry) {
                inEntry = false;
                if (!cur.downloadUrl.isEmpty()) {
                    cur.calibreId = extractCalibreIdFromHref(cur.downloadUrl, cur.id);
                    books.append(cur);
                }
            }
        }
    }
    if (titleOut)
        *titleOut = feedTitle;
    return books;
}

void CalibreClient::downloadBook(const CalibreBook &book, bool openAfterDownload) {
    CalibreBook target = book;
    annotateBook(target);
    if (target.isDownloadedOffline && QFileInfo::exists(target.offlineEpubPath)) {
        Q_EMIT bookDownloadFinished(target, openAfterDownload, true, {});
        return;
    }
    if (target.downloadUrl.isEmpty()) {
        Q_EMIT bookDownloadFinished(target, openAfterDownload, false, QStringLiteral("No EPUB download link"));
        return;
    }

    QNetworkReply *reply = m_nam->get(makeRequest(target.downloadUrl, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, target, openAfterDownload]() mutable {
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || bytes.isEmpty()) {
            Q_EMIT bookDownloadFinished(target, openAfterDownload, false,
                                        errStr.isEmpty() ? QStringLiteral("Empty EPUB download") : errStr);
            return;
        }
        const QString outPath = CalibreConfigStore::offlineEpubPath(target.uniqueKey());
        QFile f(outPath);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(bytes) != bytes.size()) {
            Q_EMIT bookDownloadFinished(target, openAfterDownload, false, QStringLiteral("Failed writing offline EPUB"));
            return;
        }
        f.close();
        target.offlineEpubPath = outPath;
        target.isDownloadedOffline = true;
        CalibreConfigStore::saveOfflineBook(target);
        refreshOfflineIndex();
        Q_EMIT bookDownloadFinished(target, openAfterDownload, true, {});
    });
}

void CalibreClient::toggleReadStatus(const CalibreBook &book, bool markRead) {
    const QString key = book.uniqueKey();
    CalibreConfigStore::saveReadingProgress(key, book.lastChapter, book.lastScrollRatio, markRead);
    CalibreBook updated = book;
    updated.isRead = markRead;
    if (updated.isDownloadedOffline)
        CalibreConfigStore::saveOfflineBook(updated);

    if (m_cfg.serverUrl.isEmpty() || book.calibreId.isEmpty()) {
        Q_EMIT readStatusSynced(key, markRead, true, QStringLiteral("Saved read state locally"));
        return;
    }

    const QString url = QStringLiteral("%1/ajax/toggleread/%2").arg(m_cfg.serverUrl, book.calibreId);
    QNetworkRequest req = makeRequest(url, true);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    const QByteArray payload = markRead ? QByteArray("read=true") : QByteArray("read=false");
    QNetworkReply *reply = m_nam->post(req, payload);
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, markRead]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();
        const bool ok = (err == QNetworkReply::NoError && code >= 200 && code < 400);
        Q_EMIT readStatusSynced(key, markRead, ok,
                                ok ? QStringLiteral("Synced to Calibre-Web")
                                   : QStringLiteral("Saved locally (server sync: %1)").arg(errStr));
    });
}

void CalibreClient::requestCover(const QString &cacheKey, const QString &url) {
    if (cacheKey.isEmpty())
        return;
    const QString path = safeCoverPath(cacheKey);
    if (QFileInfo::exists(path)) {
        QPixmap px;
        if (px.load(path)) {
            Q_EMIT coverReady(cacheKey, px);
            return;
        }
    }
    if (url.isEmpty() || m_inflightCovers.contains(cacheKey))
        return;
    m_inflightCovers.insert(cacheKey);

    QNetworkReply *reply = m_nam->get(makeRequest(url, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey, path]() {
        m_inflightCovers.remove(cacheKey);
        const QByteArray data = reply->readAll();
        const auto err = reply->error();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || data.isEmpty())
            return;
        QPixmap px;
        if (px.loadFromData(data)) {
            QFile f(path);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(data);
            Q_EMIT coverReady(cacheKey, px);
        }
    });
}

} // namespace duoread
