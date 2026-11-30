#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_osk.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QHttpPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslError>
#include <QTimer>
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
    static const QRegularExpression idRe(QStringLiteral("calibre:(?:book:)?(\\d+)$"));
    m = idRe.match(entryId);
    return m.hasMatch() ? m.captured(1) : QString();
}

QString stripHtmlSummary(const QString &raw) {
    QString s = raw;
    s.remove(QRegularExpression(QStringLiteral("<[^>]+>")));
    s.replace(QLatin1String("&nbsp;"), QLatin1String(" "));
    s.replace(QLatin1String("&amp;"), QLatin1String("&"));
    s.replace(QLatin1String("&lt;"), QLatin1String("<"));
    s.replace(QLatin1String("&gt;"), QLatin1String(">"));
    s.replace(QLatin1String("&quot;"), QLatin1String("\""));
    s.replace(QLatin1String("&#39;"), QLatin1String("'"));
    s.replace(QLatin1String("&apos;"), QLatin1String("'"));
    return s.simplified();
}

QString extractCsrfToken(const QByteArray &htmlBytes) {
    const QString html = QString::fromUtf8(htmlBytes);
    static const QRegularExpression metaRe(
        QStringLiteral("(?i)<meta[^>]+name=[\"']csrf-token[\"'][^>]+content=[\"']([^\"']+)[\"']"));
    auto m = metaRe.match(html);
    if (m.hasMatch())
        return m.captured(1);
    static const QRegularExpression inputRe1(
        QStringLiteral("(?i)<input[^>]+name=[\"']csrf_token[\"'][^>]+value=[\"']([^\"']+)[\"']"));
    m = inputRe1.match(html);
    if (m.hasMatch())
        return m.captured(1);
    static const QRegularExpression inputRe2(
        QStringLiteral("(?i)<input[^>]+value=[\"']([^\"']+)[\"'][^>]+name=[\"']csrf_token[\"']"));
    m = inputRe2.match(html);
    return m.hasMatch() ? m.captured(1) : QString();
}

bool isLoginRedirect(const QUrl &finalUrl, const QByteArray &body) {
    const QString path = finalUrl.path().toLower();
    if (path.endsWith(QLatin1String("/login")) || path.contains(QLatin1String("/login?")))
        return true;
    const QByteArray low = body.left(2048).toLower();
    return low.contains("<html") && low.contains("name=\"password\"");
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
      m_nam(new QNetworkAccessManager(this)),
      m_cfg(CalibreConfigStore::loadConfig()) {
    connect(m_nam, &QNetworkAccessManager::sslErrors, this,
            [this](QNetworkReply *reply, const QList<QSslError> &) {
                if (m_cfg.allowSelfSignedSsl)
                    reply->ignoreSslErrors();
            });
    refreshOfflineIndex();
}

void CalibreClient::setConfig(const CalibreConfig &cfg) {
    const QString nextUrl = normalizeUrl(cfg.serverUrl);
    if (nextUrl != m_cfg.serverUrl || cfg.username != m_cfg.username || cfg.password != m_cfg.password) {
        m_webSessionAuthed = false;
        m_webSessionBaseUrl.clear();
        m_lastCsrfToken.clear();
    }
    m_cfg = cfg;
    m_cfg.serverUrl = nextUrl;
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
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        const bool redirectedLogin = isLoginRedirect(finalUrl, body);
        const bool isFeed = body.contains("<feed");
        if ((code == 401 || code == 403 || redirectedLogin) && code > 0) {
            Q_EMIT serverProbed(true, candidate, QStringLiteral("Calibre-Web reachable (sign-in required)"));
            return;
        }
        if (err == QNetworkReply::NoError && code == 200 && isFeed) {
            Q_EMIT serverProbed(true, candidate, QStringLiteral("Calibre-Web OPDS reachable"));
            return;
        }

        const QString reason = (code == 200 && !isFeed)
                                   ? QStringLiteral("Not an OPDS Atom feed")
                                   : ((err == QNetworkReply::NoError) ? QStringLiteral("HTTP %1").arg(code) : errStr);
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
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300 &&
            !isLoginRedirect(finalUrl, body) && body.contains("<feed")) {
            m_cfg.serverUrl = base;
            m_cfg.username = username.trimmed();
            m_cfg.password = password;
            m_webSessionAuthed = false;
            m_lastCsrfToken.clear();
            CalibreConfigStore::saveConfig(m_cfg);
            Q_EMIT authenticated(true,
                                 m_cfg.username.isEmpty() ? QStringLiteral("Guest") : m_cfg.username,
                                 QStringLiteral("Connected to Calibre-Web"));
            return;
        }
        const QString msg = isLoginRedirect(finalUrl, body) || (code >= 200 && code < 300 && !body.contains("<feed"))
                                ? QStringLiteral("Server did not return a valid OPDS Atom feed (check OPDS settings / credentials)")
                                : (code > 0 ? QStringLiteral("Authentication failed (HTTP %1)").arg(code) : errStr);
        Q_EMIT authenticated(false, username, msg);
    });
}

void CalibreClient::fetchOpdsFeed(const QString &pathOrUrl) {
    if (m_cfg.serverUrl.isEmpty()) {
        Q_EMIT feedLoaded({}, false, {}, {}, QStringLiteral("No Calibre-Web server configured"));
        return;
    }
    const QString url = resolveUrl(m_cfg.serverUrl + QLatin1Char('/'),
                                   pathOrUrl.startsWith(QLatin1Char('/')) ? (m_cfg.serverUrl + pathOrUrl) : pathOrUrl);
    QNetworkReply *reply = m_nam->get(makeRequest(url, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, url]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code >= 400 || isLoginRedirect(finalUrl, bytes) || !bytes.contains("<feed")) {
            const QString reason = isLoginRedirect(finalUrl, bytes)
                                       ? QStringLiteral("OPDS redirected to login page (HTTP 401/Auth required)")
                                       : (!bytes.contains("<feed") && err == QNetworkReply::NoError
                                              ? QStringLiteral("Response is not an OPDS Atom feed")
                                              : errStr);
            Q_EMIT feedLoaded({}, false, {}, {}, reason);
            return;
        }
        QString title;
        QString nextUrl;
        QVector<CalibreBook> books = parseOpdsFeed(bytes, url, &title, &nextUrl);
        for (auto &b : books)
            annotateBook(b);
        Q_EMIT feedLoaded(title, true, books, nextUrl, {});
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
                                                  QString *titleOut,
                                                  QString *nextUrlOut) const {
    QVector<CalibreBook> books;
    QXmlStreamReader xr(xmlBytes);
    bool inEntry = false;
    bool inAuthor = false;
    bool sawEpub = false;
    CalibreBook cur;
    QString feedTitle;
    QString nextUrl;

    while (!xr.atEnd()) {
        const auto tok = xr.readNext();
        if (tok == QXmlStreamReader::StartElement) {
            const QString tag = xr.name().toString().toLower();
            if (tag == QLatin1String("entry")) {
                inEntry = true;
                sawEpub = false;
                cur = CalibreBook{};
            } else if (!inEntry && tag == QLatin1String("title") && feedTitle.isEmpty()) {
                feedTitle = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
            } else if (!inEntry && tag == QLatin1String("link")) {
                const QString rel = xr.attributes().value(QStringLiteral("rel")).toString().toLower();
                const QString href = resolveUrl(baseUrl, xr.attributes().value(QStringLiteral("href")).toString());
                if (rel == QLatin1String("next") && !href.isEmpty() && nextUrl.isEmpty())
                    nextUrl = href;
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
                        cur.summary = stripHtmlSummary(xr.readElementText(QXmlStreamReader::IncludeChildElements));
                } else if (tag == QLatin1String("updated")) {
                    cur.updatedAt = xr.readElementText(QXmlStreamReader::IncludeChildElements).trimmed();
                } else if (tag == QLatin1String("link")) {
                    const QString rel = xr.attributes().value(QStringLiteral("rel")).toString().toLower();
                    const QString type = xr.attributes().value(QStringLiteral("type")).toString().toLower();
                    const QString href = resolveUrl(baseUrl, xr.attributes().value(QStringLiteral("href")).toString());
                    if ((rel.contains(QLatin1String("image")) || rel.contains(QLatin1String("thumbnail"))) &&
                        cur.coverUrl.isEmpty()) {
                        cur.coverUrl = href;
                    } else if (type.contains(QLatin1String("epub")) ||
                               (rel.contains(QLatin1String("acquisition")) &&
                                !type.contains(QLatin1String("pdf")) &&
                                !type.contains(QLatin1String("mobi")) &&
                                !type.contains(QLatin1String("azw")) &&
                                !href.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive) &&
                                !href.endsWith(QLatin1String(".mobi"), Qt::CaseInsensitive))) {
                        if (!sawEpub || type.contains(QLatin1String("epub"))) {
                            cur.downloadUrl = href;
                            if (type.contains(QLatin1String("epub")))
                                sawEpub = true;
                        }
                    } else if ((rel.contains(QLatin1String("subsection")) || type.contains(QLatin1String("atom+xml"))) &&
                               !href.isEmpty() && cur.subsectionUrl.isEmpty()) {
                        cur.subsectionUrl = href;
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
                    cur.isSubsection = false;
                    cur.calibreId = extractCalibreIdFromHref(cur.downloadUrl, cur.id);
                    books.append(cur);
                } else if (!cur.subsectionUrl.isEmpty()) {
                    cur.isSubsection = true;
                    if (cur.id.isEmpty())
                        cur.id = QStringLiteral("nav_") + cur.subsectionUrl;
                    books.append(cur);
                }
            }
        }
    }
    if (titleOut)
        *titleOut = feedTitle;
    if (nextUrlOut)
        *nextUrlOut = nextUrl;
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
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString ctype = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code >= 400 || bytes.isEmpty()) {
            Q_EMIT bookDownloadFinished(target, openAfterDownload, false,
                                        errStr.isEmpty() ? QStringLiteral("EPUB download failed (HTTP %1)").arg(code) : errStr);
            return;
        }
        const bool looksZip = (bytes.size() >= 4 && bytes[0] == 'P' && bytes[1] == 'K');
        if (ctype.contains(QLatin1String("text/html")) || !looksZip) {
            Q_EMIT bookDownloadFinished(target, openAfterDownload, false,
                                        QStringLiteral("Server did not return a valid EPUB/ZIP file (check format/permissions)"));
            return;
        }
        const QString outPath = CalibreConfigStore::offlineEpubPath(target.uniqueKey());
        QDir().mkpath(QFileInfo(outPath).absolutePath());
        QSaveFile f(outPath);
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
            Q_EMIT bookDownloadFinished(target, openAfterDownload, false, QStringLiteral("Failed writing offline EPUB"));
            return;
        }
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

    if (m_webSessionAuthed && m_webSessionBaseUrl == m_cfg.serverUrl && !m_lastCsrfToken.isEmpty())
        performWebToggleRead(updated, markRead, false);
    else
        fetchWebLoginAndToggle(updated, markRead);
}

void CalibreClient::fetchWebLoginAndToggle(const CalibreBook &book, bool markRead) {
    const QString loginUrl = m_cfg.serverUrl + QStringLiteral("/login");
    QNetworkRequest getReq = makeRequest(loginUrl, false);
    getReq.setRawHeader("Accept", "text/html, */*");
    QNetworkReply *getReply = m_nam->get(getReq);
    connect(getReply, &QNetworkReply::finished, this, [this, getReply, book, markRead, loginUrl]() {
        const QByteArray html = getReply->readAll();
        const int code = getReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = getReply->errorString();
        getReply->deleteLater();
        const QString key = book.uniqueKey();
        if (code < 200 || code >= 400) {
            Q_EMIT readStatusSynced(key, markRead, false,
                                    QStringLiteral("Saved locally (web login unavailable: %1)").arg(errStr));
            return;
        }

        const QString csrf = extractCsrfToken(html);
        if (m_cfg.username.trimmed().isEmpty()) {
            Q_EMIT readStatusSynced(key, markRead, false,
                                    QStringLiteral("Saved locally (sign in with a Calibre-Web account to sync read state)"));
            return;
        }

        QUrlQuery form;
        if (!csrf.isEmpty())
            form.addQueryItem(QStringLiteral("csrf_token"), csrf);
        form.addQueryItem(QStringLiteral("username"), m_cfg.username.trimmed());
        form.addQueryItem(QStringLiteral("password"), m_cfg.password);
        form.addQueryItem(QStringLiteral("next"), QStringLiteral("/"));

        QNetworkRequest postReq(QUrl{loginUrl});
        postReq.setTransferTimeout(10000);
        postReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        postReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
        postReq.setRawHeader("Referer", loginUrl.toUtf8());
        if (!csrf.isEmpty())
            postReq.setRawHeader("X-CSRFToken", csrf.toUtf8());

        QNetworkReply *postReply = m_nam->post(postReq, form.toString(QUrl::FullyEncoded).toUtf8());
        connect(postReply, &QNetworkReply::finished, this, [this, postReply, book, markRead, csrf]() {
            const int pCode = postReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray pBody = postReply->readAll();
            const QUrl finalUrl = postReply->url();
            const bool netOk = (postReply->error() == QNetworkReply::NoError && pCode >= 200 && pCode < 400);
            postReply->deleteLater();

            if (!netOk || isLoginRedirect(finalUrl, pBody)) {
                m_webSessionAuthed = false;
                Q_EMIT readStatusSynced(book.uniqueKey(), markRead, false,
                                        QStringLiteral("Saved locally (Calibre-Web login failed for read sync)"));
                return;
            }
            const QString nextCsrf = extractCsrfToken(pBody);
            m_lastCsrfToken = nextCsrf.isEmpty() ? csrf : nextCsrf;
            m_webSessionAuthed = true;
            m_webSessionBaseUrl = m_cfg.serverUrl;
            performWebToggleRead(book, markRead, true);
        });
    });
}

void CalibreClient::performWebToggleRead(const CalibreBook &book, bool markRead, bool retriedLogin) {
    const QString key = book.uniqueKey();
    const QString url = QStringLiteral("%1/ajax/toggleread/%2").arg(m_cfg.serverUrl, book.calibreId);
    QNetworkRequest req(QUrl{url});
    req.setTransferTimeout(10000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json, */*");
    req.setRawHeader("X-Requested-With", "XMLHttpRequest");
    req.setRawHeader("Referer", (m_cfg.serverUrl + QLatin1Char('/')).toUtf8());
    if (!m_lastCsrfToken.isEmpty())
        req.setRawHeader("X-CSRFToken", m_lastCsrfToken.toUtf8());
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));

    QUrlQuery q;
    q.addQueryItem(QStringLiteral("read"), markRead ? QStringLiteral("true") : QStringLiteral("false"));
    if (!m_lastCsrfToken.isEmpty())
        q.addQueryItem(QStringLiteral("csrf_token"), m_lastCsrfToken);

    QNetworkReply *reply = m_nam->post(req, q.toString(QUrl::FullyEncoded).toUtf8());
    connect(reply, &QNetworkReply::finished, this, [this, reply, book, key, markRead, retriedLogin]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        const bool redirected = isLoginRedirect(finalUrl, body);
        if ((code == 400 || code == 401 || code == 403 || redirected) && !retriedLogin) {
            m_webSessionAuthed = false;
            fetchWebLoginAndToggle(book, markRead);
            return;
        }
        const bool ok = (err == QNetworkReply::NoError && code >= 200 && code < 300 && !redirected &&
                         !body.trimmed().startsWith('<'));
        Q_EMIT readStatusSynced(key, markRead, ok,
                                ok ? QStringLiteral("Synced to Calibre-Web")
                                   : QStringLiteral("Saved locally (server sync failed: %1)")
                                         .arg(redirected ? QStringLiteral("session expired") : errStr));
    });
}

void CalibreClient::uploadEpubToLibrary(const LibraryProfile &targetLibrary,
                                        const QString &epubPath,
                                        const QString &itemKey,
                                        bool markReadAfterUpload) {
    const QString base = normalizeUrl(targetLibrary.serverUrl);
    const QString libId = targetLibrary.id;
    const QString libName = targetLibrary.name.isEmpty() ? base : targetLibrary.name;
    if (base.isEmpty()) {
        Q_EMIT epubUploadFinished(itemKey, libId, libName, {}, false, QStringLiteral("Target Calibre library has no server URL"));
        return;
    }

    QFile f(epubPath);
    if (!f.open(QIODevice::ReadOnly)) {
        Q_EMIT epubUploadFinished(itemKey, libId, libName, {}, false, QStringLiteral("Could not open local EPUB: ") + epubPath);
        return;
    }
    const QByteArray epubBytes = f.readAll();
    f.close();
    if (epubBytes.size() < 4 || epubBytes[0] != 'P' || epubBytes[1] != 'K') {
        Q_EMIT epubUploadFinished(itemKey, libId, libName, {}, false, QStringLiteral("File is not a valid EPUB/ZIP archive"));
        return;
    }
    const QString fileName = QFileInfo(epubPath).fileName();
    const bool allowSsl = targetLibrary.allowSelfSignedSsl || m_cfg.allowSelfSignedSsl;

    auto *uploadNam = new QNetworkAccessManager(this);
    uploadNam->setCookieJar(new QNetworkCookieJar(uploadNam));
    connect(uploadNam, &QNetworkAccessManager::sslErrors, this, [allowSsl](QNetworkReply *reply, const QList<QSslError> &) {
        if (allowSsl)
            reply->ignoreSslErrors();
    });

    auto finish = [this, uploadNam, itemKey, libId, libName](const QString &bookId, bool ok, const QString &msg) {
        uploadNam->deleteLater();
        Q_EMIT epubUploadFinished(itemKey, libId, libName, bookId, ok, msg);
    };

    auto performUploadPost = [this, uploadNam, base, epubBytes, fileName, libName, markReadAfterUpload, finish](const QString &csrf) {
        auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);
        if (!csrf.isEmpty()) {
            QHttpPart csrfPart;
            csrfPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant(QStringLiteral("form-data; name=\"csrf_token\"")));
            csrfPart.setBody(csrf.toUtf8());
            multiPart->append(csrfPart);
        }

        QString safeName = fileName;
        safeName.replace(QLatin1Char('"'), QLatin1Char('_'));
        QHttpPart filePart;
        filePart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant(QStringLiteral("application/epub+zip")));
        filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                           QVariant(QStringLiteral("form-data; name=\"btn-upload\"; filename=\"%1\"").arg(safeName)));
        filePart.setBody(epubBytes);
        multiPart->append(filePart);

        QNetworkRequest req(QUrl{base + QStringLiteral("/upload")});
        req.setTransferTimeout(60000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setRawHeader("Accept", "application/json, text/html, */*");
        req.setRawHeader("X-Requested-With", "XMLHttpRequest");
        req.setRawHeader("Referer", (base + QLatin1Char('/')).toUtf8());
        if (!csrf.isEmpty())
            req.setRawHeader("X-CSRFToken", csrf.toUtf8());

        QNetworkReply *reply = uploadNam->post(req, multiPart);
        multiPart->setParent(reply);
        connect(reply, &QNetworkReply::finished, this, [this, uploadNam, reply, base, csrf, libName, markReadAfterUpload, finish]() {
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto err = reply->error();
            const QString errStr = reply->errorString();
            const QByteArray body = reply->readAll();
            const QUrl finalUrl = reply->url();
            reply->deleteLater();

            const bool redirected = isLoginRedirect(finalUrl, body);
            if (err != QNetworkReply::NoError || code >= 400 || redirected) {
                QString reason;
                if (redirected)
                    reason = QStringLiteral("Calibre-Web login required or upload permission disabled");
                else if (code == 403 || code == 404)
                    reason = QStringLiteral("Upload rejected (HTTP %1 — enable uploads in Calibre-Web Admin & user permissions)").arg(code);
                else
                    reason = errStr.isEmpty() ? QStringLiteral("Upload failed (HTTP %1)").arg(code) : errStr;
                finish({}, false, reason);
                return;
            }

            // Parse Calibre-Web JSON response: {"location": "/book/123"} or {"location": "/edit/123"}
            QString uploadedBookId;
            const QJsonDocument jdoc = QJsonDocument::fromJson(body);
            if (jdoc.isObject()) {
                const QJsonObject obj = jdoc.object();
                if (obj.contains(QStringLiteral("error")) && !obj.value(QStringLiteral("error")).toString().isEmpty()) {
                    finish({}, false, obj.value(QStringLiteral("error")).toString());
                    return;
                }
                const QString loc = obj.value(QStringLiteral("location")).toString();
                static const QRegularExpression idRe(QStringLiteral("/(?:book|edit|edit_book)/(\\d+)"));
                const auto m = idRe.match(loc);
                if (m.hasMatch())
                    uploadedBookId = m.captured(1);
                else if (obj.contains(QStringLiteral("book_id")))
                    uploadedBookId = QString::number(obj.value(QStringLiteral("book_id")).toInt());
            } else {
                static const QRegularExpression urlIdRe(QStringLiteral("/(?:book|edit|edit_book)/(\\d+)"));
                const auto m = urlIdRe.match(finalUrl.toString());
                if (m.hasMatch())
                    uploadedBookId = m.captured(1);
            }

            // If user already finished reading this novel, sync read status onto the new Calibre book too!
            if (markReadAfterUpload && !uploadedBookId.isEmpty()) {
                QNetworkRequest readReq(QUrl{QStringLiteral("%1/ajax/toggleread/%2").arg(base, uploadedBookId)});
                readReq.setTransferTimeout(10000);
                readReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
                readReq.setRawHeader("Accept", "application/json, */*");
                readReq.setRawHeader("X-Requested-With", "XMLHttpRequest");
                readReq.setRawHeader("Referer", (base + QLatin1Char('/')).toUtf8());
                if (!csrf.isEmpty())
                    readReq.setRawHeader("X-CSRFToken", csrf.toUtf8());
                readReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));

                QUrlQuery rq;
                rq.addQueryItem(QStringLiteral("read"), QStringLiteral("true"));
                if (!csrf.isEmpty())
                    rq.addQueryItem(QStringLiteral("csrf_token"), csrf);

                QNetworkReply *rRep = uploadNam->post(readReq, rq.toString(QUrl::FullyEncoded).toUtf8());
                connect(rRep, &QNetworkReply::finished, this, [rRep, uploadedBookId, libName, finish]() {
                    const bool readOk = (rRep->error() == QNetworkReply::NoError &&
                                         rRep->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() < 400);
                    rRep->deleteLater();
                    finish(uploadedBookId, true,
                           readOk ? QStringLiteral("Uploaded EPUB to %1 (#%2, marked Read)").arg(libName, uploadedBookId)
                                  : QStringLiteral("Uploaded EPUB to %1 (#%2)").arg(libName, uploadedBookId));
                });
                return;
            }

            finish(uploadedBookId, true,
                   uploadedBookId.isEmpty()
                       ? QStringLiteral("Uploaded EPUB to %1").arg(libName)
                       : QStringLiteral("Uploaded EPUB to %1 (#%2)").arg(libName, uploadedBookId));
        });
    };

    const QString user = targetLibrary.username.trimmed();
    const QString pass = targetLibrary.password;
    const QString entryUrl = user.isEmpty() ? (base + QLatin1Char('/')) : (base + QStringLiteral("/login"));
    QNetworkRequest getReq(QUrl{entryUrl});
    getReq.setTransferTimeout(10000);
    getReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    getReq.setRawHeader("Accept", "text/html, */*");

    QNetworkReply *getReply = uploadNam->get(getReq);
    connect(getReply, &QNetworkReply::finished, this, [this, uploadNam, getReply, base, user, pass, entryUrl, performUploadPost, finish]() {
        const QByteArray html = getReply->readAll();
        const int code = getReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = getReply->errorString();
        getReply->deleteLater();
        if (code < 200 || code >= 400) {
            finish({}, false, QStringLiteral("Could not reach Calibre-Web (%1)").arg(errStr.isEmpty() ? QString::number(code) : errStr));
            return;
        }
        const QString csrf = extractCsrfToken(html);
        if (user.isEmpty()) {
            performUploadPost(csrf);
            return;
        }

        QUrlQuery form;
        if (!csrf.isEmpty())
            form.addQueryItem(QStringLiteral("csrf_token"), csrf);
        form.addQueryItem(QStringLiteral("username"), user);
        form.addQueryItem(QStringLiteral("password"), pass);
        form.addQueryItem(QStringLiteral("next"), QStringLiteral("/"));

        QNetworkRequest postReq(QUrl{entryUrl});
        postReq.setTransferTimeout(10000);
        postReq.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        postReq.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
        postReq.setRawHeader("Referer", entryUrl.toUtf8());
        if (!csrf.isEmpty())
            postReq.setRawHeader("X-CSRFToken", csrf.toUtf8());

        QNetworkReply *loginReply = uploadNam->post(postReq, form.toString(QUrl::FullyEncoded).toUtf8());
        connect(loginReply, &QNetworkReply::finished, this, [loginReply, csrf, performUploadPost, finish]() {
            const int pCode = loginReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const QByteArray pBody = loginReply->readAll();
            const QUrl finalUrl = loginReply->url();
            const bool netOk = (loginReply->error() == QNetworkReply::NoError && pCode >= 200 && pCode < 400);
            loginReply->deleteLater();
            if (!netOk || isLoginRedirect(finalUrl, pBody)) {
                finish({}, false, QStringLiteral("Calibre-Web login failed (check account credentials)"));
                return;
            }
            const QString nextCsrf = extractCsrfToken(pBody);
            performUploadPost(nextCsrf.isEmpty() ? csrf : nextCsrf);
        });
    });
}

void CalibreClient::clearPendingCoverQueue() {
    m_coverQueue.clear();
    m_queuedCovers.clear();
}

void CalibreClient::requestCover(const QString &cacheKey, const QString &url) {
    if (cacheKey.isEmpty())
        return;
    if (m_inflightCovers.contains(cacheKey) || m_queuedCovers.contains(cacheKey))
        return;
    const QString path = safeCoverPath(cacheKey);
    if (QFileInfo::exists(path)) {
        m_queuedCovers.insert(cacheKey);
        QTimer::singleShot(0, this, [this, cacheKey, path]() {
            m_queuedCovers.remove(cacheKey);
            QPixmap px;
            if (px.load(path))
                Q_EMIT coverReady(cacheKey, px);
        });
        return;
    }
    if (url.isEmpty())
        return;
    m_queuedCovers.insert(cacheKey);
    m_coverQueue.enqueue(qMakePair(cacheKey, url));
    pumpCoverQueue();
}

void CalibreClient::pumpCoverQueue() {
    constexpr int kMaxConcurrentCovers = 4;
    while (m_inflightCovers.size() < kMaxConcurrentCovers && !m_coverQueue.isEmpty()) {
        const auto item = m_coverQueue.dequeue();
        const QString cacheKey = item.first;
        const QString url = item.second;
        m_queuedCovers.remove(cacheKey);
        if (m_inflightCovers.contains(cacheKey))
            continue;
        const QString path = safeCoverPath(cacheKey);
        if (QFileInfo::exists(path)) {
            QPixmap px;
            if (px.load(path))
                Q_EMIT coverReady(cacheKey, px);
            continue;
        }
        m_inflightCovers.insert(cacheKey);
        QNetworkReply *reply = m_nam->get(makeRequest(url, true));
        connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey, path]() {
            m_inflightCovers.remove(cacheKey);
            const QByteArray data = reply->readAll();
            const auto err = reply->error();
            reply->deleteLater();
            if (err == QNetworkReply::NoError && !data.isEmpty()) {
                QPixmap px;
                if (px.loadFromData(data)) {
                    QFile f(path);
                    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                        f.write(data);
                    Q_EMIT coverReady(cacheKey, px);
                }
            }
            pumpCoverQueue();
        });
    }
}

} // namespace duoread
