#include "kavita_client.h"
#include "duo_osk.h"
#include "kavita_config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>
#include <QXmlStreamReader>

namespace duomanga {

namespace {

QString safeCacheFile(const QString &cacheKey) {
    QString safe;
    safe.reserve(cacheKey.size());
    for (const QChar c : cacheKey) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            safe.append(c);
        else
            safe.append(QLatin1Char('_'));
    }
    return KavitaConfigStore::coverCacheDir() + QLatin1Char('/') + safe + QStringLiteral(".img");
}

QString resolveRelativeUrl(const QString &base, const QString &href) {
    if (href.isEmpty())
        return {};
    const QUrl h(href);
    if (!h.isRelative())
        return href;
    return QUrl(base).resolved(h).toString();
}

} // namespace

KavitaClient::KavitaClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_pageCache(48) {
    refreshOfflineIndex();
}

void KavitaClient::setConfig(const KavitaConfig &cfg) {
    m_cfg = cfg;
    m_cfg.serverUrl = normalizeUrl(m_cfg.serverUrl);
}

QString KavitaClient::normalizeUrl(const QString &raw) {
    QString s = raw.trimmed();
    if (s.isEmpty())
        return {};
    if (!s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        s.prepend(QStringLiteral("http://"));
    }
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

QNetworkRequest KavitaClient::makeRequest(const QString &url, bool withAuth, bool jsonBody) const {
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("Accept", "application/json, application/atom+xml, */*");
    if (jsonBody)
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (withAuth && !m_cfg.token.isEmpty())
        req.setRawHeader("Authorization", QByteArray("Bearer ") + m_cfg.token.toUtf8());
    return req;
}

QString KavitaClient::seriesCoverUrl(int seriesId) const {
    if (seriesId <= 0 || m_cfg.serverUrl.isEmpty())
        return {};
    QString u = QStringLiteral("%1/api/Image/series-cover?seriesId=%2").arg(m_cfg.serverUrl).arg(seriesId);
    if (!m_cfg.apiKey.isEmpty())
        u += QStringLiteral("&apiKey=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(m_cfg.apiKey)));
    return u;
}

QString KavitaClient::readerPageUrl(const KavitaChapter &ch, int pageIndex) const {
    if (ch.isExternal()) {
        if (pageIndex >= 0 && pageIndex < ch.externalPageUrls.size())
            return ch.externalPageUrls.at(pageIndex);
        return {};
    }
    if (!ch.opdsStreamTemplate.isEmpty()) {
        QString url = ch.opdsStreamTemplate;
        url.replace(QStringLiteral("{pageNumber}"), QString::number(pageIndex));
        url.replace(QStringLiteral("{maxWidth}"), QStringLiteral("1200"));
        return url;
    }
    QString u = QStringLiteral("%1/api/Reader/image?chapterId=%2&page=%3")
                    .arg(m_cfg.serverUrl)
                    .arg(ch.id)
                    .arg(pageIndex);
    if (!m_cfg.apiKey.isEmpty())
        u += QStringLiteral("&apiKey=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(m_cfg.apiKey)));
    if (ch.format == 4) // MangaFormat.Pdf
        u += QStringLiteral("&extractPdf=true");
    return u;
}

QNetworkRequest KavitaClient::makePageRequest(const KavitaChapter &ch, int pageIndex) const {
    const QString url = readerPageUrl(ch, pageIndex);
    const bool useKavitaAuth = !ch.isExternal() && ch.opdsStreamTemplate.isEmpty();
    QNetworkRequest req = makeRequest(url, useKavitaAuth, false);
    if (ch.isExternal()) {
        req.setRawHeader("User-Agent",
                         "Mozilla/5.0 (Linux; Android 14; DuoManga) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Mobile Safari/537.36");
        for (auto it = ch.pageHeaders.cbegin(); it != ch.pageHeaders.cend(); ++it)
            req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    }
    return req;
}

void KavitaClient::refreshOfflineIndex() {
    m_offlineByKey.clear();
    const QVector<KavitaChapter> list = KavitaConfigStore::loadOfflineChapters();
    for (const auto &ch : list)
        m_offlineByKey.insert(ch.uniqueKey(), ch);
}

void KavitaClient::annotateOfflineChapter(KavitaChapter &ch) const {
    const auto it = m_offlineByKey.constFind(ch.uniqueKey());
    if (it != m_offlineByKey.constEnd()) {
        ch.isDownloadedOffline = true;
        ch.offlineDir = it.value().offlineDir;
        if (it.value().pagesRead > ch.pagesRead)
            ch.pagesRead = it.value().pagesRead;
    }
}

void KavitaClient::pingServer(const QString &rawUrl, bool opdsMode) {
    const QStringList candidates = duoshared::buildServerUrlCandidates(rawUrl);
    if (candidates.isEmpty()) {
        Q_EMIT serverPinged(false, {}, QStringLiteral("Server URL is empty"));
        return;
    }
    pingCandidates(candidates, 0, opdsMode, {});
}

void KavitaClient::pingCandidates(const QStringList &candidates, int index, bool opdsMode, const QString &firstError) {
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverPinged(false, {}, firstError);
        return;
    }

    const QString candidate = candidates.at(index);
    const QString url = opdsMode ? candidate : (candidate + QStringLiteral("/api/Server/server-info"));
    QNetworkRequest req = makeRequest(url, !opdsMode, false);
    req.setTransferTimeout(6000);

    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, opdsMode, firstError]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray body = reply->readAll();
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        auto resolveBase = [&]() {
            QString resolved = finalUrl.toString();
            const QString suffix = QStringLiteral("/api/Server/server-info");
            if (!opdsMode && resolved.endsWith(suffix, Qt::CaseInsensitive))
                resolved.chop(suffix.size());
            resolved = normalizeUrl(resolved);
            return resolved.isEmpty() ? candidate : resolved;
        };

        if (!opdsMode && (code == 200 || code == 401 || code == 403)) {
            QString msg = QStringLiteral("Kavita server reachable");
            const QJsonObject obj = QJsonDocument::fromJson(body).object();
            const QString ver = obj.value(QStringLiteral("kavitaVersion")).toString();
            if (!ver.isEmpty())
                msg = QStringLiteral("Kavita %1 reachable").arg(ver);
            Q_EMIT serverPinged(true, resolveBase(), msg);
            return;
        }
        if (opdsMode && netErr == QNetworkReply::NoError && body.contains("<feed")) {
            Q_EMIT serverPinged(true, resolveBase(), QStringLiteral("OPDS feed reachable"));
            return;
        }

        const QString reason = (code > 0) ? QStringLiteral("HTTP %1").arg(code) : errStr;
        const QString primaryErr = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, reason) : firstError;
        if (index + 1 < candidates.size()) {
            pingCandidates(candidates, index + 1, opdsMode, primaryErr);
            return;
        }
        Q_EMIT serverPinged(false, candidate, primaryErr);
    });
}

void KavitaClient::login(const QString &rawUrl, const QString &username, const QString &password) {
    const QString norm = normalizeUrl(rawUrl);
    if (norm.isEmpty()) {
        Q_EMIT authenticated(false, {}, {}, {}, QStringLiteral("Server URL is required"));
        return;
    }
    m_cfg.serverUrl = norm;
    m_cfg.authMode = QStringLiteral("rest");

    QJsonObject body;
    body.insert(QStringLiteral("username"), username.trimmed());
    body.insert(QStringLiteral("password"), password);

    QNetworkReply *reply = m_nam->post(makeRequest(norm + QStringLiteral("/api/Account/login"), false, true),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, username]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = reply->errorString();
        const QByteArray raw = reply->readAll();
        reply->deleteLater();

        if (reply->error() != QNetworkReply::NoError || code >= 400) {
            const QString msg = (code == 401 || code == 400)
                                    ? QStringLiteral("Invalid username or password (HTTP %1)").arg(code)
                                    : (raw.isEmpty() ? errStr : QString::fromUtf8(raw));
            Q_EMIT authenticated(false, {}, {}, {}, msg);
            return;
        }

        const QJsonObject obj = QJsonDocument::fromJson(raw).object();
        const QString tok = obj.value(QStringLiteral("token")).toString();
        const QString key = obj.value(QStringLiteral("apiKey")).toString();
        const QString uname = obj.value(QStringLiteral("username")).toString(username.trimmed());
        if (tok.isEmpty()) {
            Q_EMIT authenticated(false, {}, {}, {}, QStringLiteral("Server response missing JWT token"));
            return;
        }
        m_cfg.username = uname;
        m_cfg.token = tok;
        m_cfg.apiKey = key;
        Q_EMIT authenticated(true, uname, tok, key, {});
    });
}

void KavitaClient::fetchLibraries() {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty())
        return;
    QNetworkReply *reply = m_nam->get(makeRequest(m_cfg.serverUrl + QStringLiteral("/api/Library/libraries")));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        QString errStr = reply->errorString();
        if (code == 401 || code == 403)
            errStr = QStringLiteral("HTTP %1 Unauthorized (%2)").arg(code).arg(errStr);
        reply->deleteLater();

        if (bad) {
            Q_EMIT librariesLoaded(false, {}, errStr);
            return;
        }

        QVector<KavitaLibrary> out;
        for (const QJsonValue &val : QJsonDocument::fromJson(body).array()) {
            const QJsonObject o = val.toObject();
            KavitaLibrary lib;
            lib.id = o.value(QStringLiteral("id")).toInt();
            lib.name = o.value(QStringLiteral("name")).toString();
            lib.type = o.value(QStringLiteral("type")).toInt();
            if (lib.id > 0)
                out.append(lib);
        }
        Q_EMIT librariesLoaded(true, out, {});
    });
}

QVector<KavitaSeries> KavitaClient::parseSeriesArray(const QByteArray &data) const {
    QVector<KavitaSeries> out;
    const QJsonDocument doc = QJsonDocument::fromJson(data);
    QJsonArray arr;
    if (doc.isArray())
        arr = doc.array();
    else if (doc.isObject())
        arr = doc.object().value(QStringLiteral("result")).toArray();

    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        KavitaSeries s;
        s.id = o.value(QStringLiteral("id")).toInt();
        s.libraryId = o.value(QStringLiteral("libraryId")).toInt();
        s.name = o.value(QStringLiteral("name")).toString();
        s.localizedName = o.value(QStringLiteral("localizedName")).toString();
        s.libraryName = o.value(QStringLiteral("libraryName")).toString();
        s.summary = o.value(QStringLiteral("summary")).toString();
        s.format = o.value(QStringLiteral("format")).toInt();
        s.pages = o.value(QStringLiteral("pages")).toInt();
        s.pagesRead = o.value(QStringLiteral("pagesRead")).toInt();
        s.coverUrl = seriesCoverUrl(s.id);
        if (s.id > 0)
            out.append(s);
    }
    return out;
}

void KavitaClient::fetchOnDeck() {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty())
        return;
    fetchOnDeckPage(1, {});
}

void KavitaClient::fetchOnDeckPage(int pageNumber, QVector<KavitaSeries> acc) {
    constexpr int kPageSize = 50;
    const QString url = QStringLiteral("%1/api/Series/on-deck?PageNumber=%2&PageSize=%3")
                            .arg(m_cfg.serverUrl)
                            .arg(pageNumber)
                            .arg(kPageSize);
    QNetworkReply *reply = m_nam->post(makeRequest(url, true, true), QByteArrayLiteral("{}"));
    connect(reply, &QNetworkReply::finished, this, [this, pageNumber, acc, reply]() mutable {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        QString errStr = reply->errorString();
        if (code == 401 || code == 403)
            errStr = QStringLiteral("HTTP %1 Unauthorized (%2)").arg(code).arg(errStr);
        reply->deleteLater();
        if (bad) {
            if (!acc.isEmpty())
                Q_EMIT onDeckLoaded(true, acc, {});
            else
                Q_EMIT onDeckLoaded(false, {}, errStr);
            return;
        }
        const QVector<KavitaSeries> batch = parseSeriesArray(body);
        acc += batch;
        if (batch.size() >= kPageSize && pageNumber < 20) {
            fetchOnDeckPage(pageNumber + 1, std::move(acc));
            return;
        }
        Q_EMIT onDeckLoaded(true, acc, {});
    });
}

void KavitaClient::fetchLibrarySeries(int libraryId) {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty())
        return;
    fetchLibrarySeriesPage(libraryId, 1, {});
}

void KavitaClient::fetchLibrarySeriesPage(int libraryId, int pageNumber, QVector<KavitaSeries> acc) {
    constexpr int kPageSize = 50;
    const QString url = QStringLiteral("%1/api/Series/all-v2?PageNumber=%2&PageSize=%3")
                            .arg(m_cfg.serverUrl)
                            .arg(pageNumber)
                            .arg(kPageSize);
    QJsonObject stmt;
    stmt.insert(QStringLiteral("comparison"), 0);
    stmt.insert(QStringLiteral("field"), 19); // Libraries
    stmt.insert(QStringLiteral("value"), QString::number(libraryId));
    QJsonArray stmts;
    stmts.append(stmt);
    QJsonObject filter;
    filter.insert(QStringLiteral("statements"), stmts);
    filter.insert(QStringLiteral("combination"), 0);
    filter.insert(QStringLiteral("limitTo"), 0);

    QNetworkReply *reply = m_nam->post(makeRequest(url, true, true), QJsonDocument(filter).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, libraryId, pageNumber, acc, reply]() mutable {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        QString errStr = reply->errorString();
        if (code == 401 || code == 403)
            errStr = QStringLiteral("HTTP %1 Unauthorized (%2)").arg(code).arg(errStr);
        reply->deleteLater();
        if (bad) {
            if (!acc.isEmpty())
                Q_EMIT librarySeriesLoaded(libraryId, true, acc, {});
            else
                Q_EMIT librarySeriesLoaded(libraryId, false, {}, errStr);
            return;
        }
        const QVector<KavitaSeries> batch = parseSeriesArray(body);
        acc += batch;
        if (batch.size() >= kPageSize && pageNumber < 20) {
            fetchLibrarySeriesPage(libraryId, pageNumber + 1, std::move(acc));
            return;
        }
        Q_EMIT librarySeriesLoaded(libraryId, true, acc, {});
    });
}

void KavitaClient::searchSeries(const QString &query) {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty() || query.trimmed().isEmpty())
        return;
    const QString url = QStringLiteral("%1/api/Search/search?queryString=%2")
                            .arg(m_cfg.serverUrl, QString::fromUtf8(QUrl::toPercentEncoding(query.trimmed())));
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        QString errStr = reply->errorString();
        if (code == 401 || code == 403)
            errStr = QStringLiteral("HTTP %1 Unauthorized (%2)").arg(code).arg(errStr);
        reply->deleteLater();
        if (bad) {
            Q_EMIT searchResultsLoaded(false, {}, errStr);
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(body).object();
        const QJsonArray arr = obj.value(QStringLiteral("series")).toArray();
        QVector<KavitaSeries> out;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            KavitaSeries s;
            s.id = o.value(QStringLiteral("seriesId")).toInt(o.value(QStringLiteral("id")).toInt());
            s.libraryId = o.value(QStringLiteral("libraryId")).toInt();
            s.name = o.value(QStringLiteral("name")).toString();
            s.localizedName = o.value(QStringLiteral("localizedName")).toString();
            s.libraryName = o.value(QStringLiteral("libraryName")).toString();
            s.format = o.value(QStringLiteral("format")).toInt();
            s.coverUrl = seriesCoverUrl(s.id);
            if (s.id > 0)
                out.append(s);
        }
        Q_EMIT searchResultsLoaded(true, out, {});
    });
}

void KavitaClient::fetchSeriesVolumes(int seriesId, const QString &seriesTitle, int seriesFormat) {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty() || seriesId <= 0)
        return;
    refreshOfflineIndex();
    const QString url = QStringLiteral("%1/api/Series/volumes?seriesId=%2").arg(m_cfg.serverUrl).arg(seriesId);
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, seriesId, seriesTitle, seriesFormat, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        QString errStr = reply->errorString();
        if (code == 401 || code == 403)
            errStr = QStringLiteral("HTTP %1 Unauthorized (%2)").arg(code).arg(errStr);
        reply->deleteLater();
        if (bad) {
            Q_EMIT seriesVolumesLoaded(seriesId, false, {}, errStr);
            return;
        }
        QVector<KavitaVolume> out;
        for (const QJsonValue &vv : QJsonDocument::fromJson(body).array()) {
            const QJsonObject vo = vv.toObject();
            KavitaVolume vol;
            vol.id = vo.value(QStringLiteral("id")).toInt();
            vol.number = vo.value(QStringLiteral("number")).toInt();
            vol.name = vo.value(QStringLiteral("name")).toString();
            for (const QJsonValue &cv : vo.value(QStringLiteral("chapters")).toArray()) {
                const QJsonObject co = cv.toObject();
                KavitaChapter ch;
                ch.id = co.value(QStringLiteral("id")).toInt();
                ch.volumeId = co.value(QStringLiteral("volumeId")).toInt(vol.id);
                ch.seriesId = seriesId;
                ch.libraryId = co.value(QStringLiteral("libraryId")).toInt();
                ch.seriesTitle = seriesTitle;
                ch.volumeName = vol.name;
                ch.number = co.value(QStringLiteral("range")).toString(co.value(QStringLiteral("number")).toString());
                ch.title = co.value(QStringLiteral("title")).toString();
                ch.pages = co.value(QStringLiteral("pages")).toInt();
                ch.pagesRead = co.value(QStringLiteral("pagesRead")).toInt();
                ch.format = co.value(QStringLiteral("format")).toInt(seriesFormat);
                ch.isSpecial = co.value(QStringLiteral("isSpecial")).toBool();
                ch.coverUrl = seriesCoverUrl(seriesId);
                ch.offlineKey = ch.uniqueKey();
                annotateOfflineChapter(ch);
                if (ch.id > 0)
                    vol.chapters.append(ch);
            }
            out.append(vol);
        }
        Q_EMIT seriesVolumesLoaded(seriesId, true, out, {});
    });
}

void KavitaClient::fetchOpdsCatalog(const QString &feedUrl) {
    const QString target = normalizeUrl(feedUrl);
    if (target.isEmpty())
        return;
    fetchOpdsCatalogPage(target, 0, {}, {});
}

void KavitaClient::fetchOpdsCatalogPage(const QString &target, int depth, QString firstTitle, QVector<KavitaSeries> acc) {
    QNetworkReply *reply = m_nam->get(makeRequest(target, false, false));
    connect(reply, &QNetworkReply::finished, this, [this, target, depth, firstTitle, acc, reply]() mutable {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        const QString errStr = (code == 401 || code == 403)
                                   ? QStringLiteral("HTTP %1 Unauthorized (%2)").arg(code).arg(reply->errorString())
                                   : reply->errorString();
        reply->deleteLater();
        if (bad) {
            if (!acc.isEmpty())
                Q_EMIT opdsCatalogLoaded(firstTitle, true, acc, {});
            else
                Q_EMIT opdsCatalogLoaded({}, false, {}, errStr);
            return;
        }

        QXmlStreamReader xml(raw);
        QString feedTitle;
        QString nextHref;
        QVector<KavitaSeries> items;
        bool sawFeedRoot = false;
        bool inEntry = false;
        KavitaSeries current;
        KavitaChapter opdsCh;

        while (!xml.atEnd()) {
            xml.readNext();
            if (xml.isStartElement()) {
                const QString tag = xml.name().toString();
                if (tag == QLatin1String("feed"))
                    sawFeedRoot = true;
                if (tag == QLatin1String("entry")) {
                    inEntry = true;
                    current = KavitaSeries{};
                    opdsCh = KavitaChapter{};
                } else if (!inEntry && tag == QLatin1String("title")) {
                    feedTitle = xml.readElementText();
                } else if (!inEntry && tag == QLatin1String("link")) {
                    const auto attrs = xml.attributes();
                    if (attrs.value(QLatin1String("rel")) == QLatin1String("next"))
                        nextHref = resolveRelativeUrl(target, attrs.value(QLatin1String("href")).toString());
                } else if (inEntry && tag == QLatin1String("title")) {
                    current.name = xml.readElementText();
                    opdsCh.title = current.name;
                    opdsCh.seriesTitle = feedTitle;
                } else if (inEntry && tag == QLatin1String("summary")) {
                    current.summary = xml.readElementText();
                } else if (inEntry && tag == QLatin1String("link")) {
                    const auto attrs = xml.attributes();
                    const QString rel = attrs.value(QLatin1String("rel")).toString();
                    const QString type = attrs.value(QLatin1String("type")).toString();
                    const QString href = resolveRelativeUrl(target, attrs.value(QLatin1String("href")).toString());
                    if (rel.contains(QLatin1String("opds-pse/stream"))) {
                        opdsCh.opdsStreamTemplate = href;
                        opdsCh.pages = attrs.value(QLatin1String("pse:count")).toInt();
                        for (const auto &a : attrs) {
                            const auto local = a.name();
                            if (local == QLatin1String("count") && opdsCh.pages <= 0)
                                opdsCh.pages = a.value().toInt();
                            else if (local == QLatin1String("lastRead"))
                                opdsCh.pagesRead = a.value().toInt();
                        }
                        opdsCh.offlineKey = opdsCh.uniqueKey();
                        annotateOfflineChapter(opdsCh);
                    } else if (rel.contains(QLatin1String("opds-spec.org/image"))) {
                        if (current.coverUrl.isEmpty() || rel.endsWith(QLatin1String("thumbnail")))
                            current.coverUrl = href;
                    } else if (type.contains(QLatin1String("atom+xml")) && !href.isEmpty()) {
                        if (current.opdsHref.isEmpty() || rel == QLatin1String("subsection"))
                            current.opdsHref = href;
                        current.isOpdsSubsection = true;
                    }
                }
            } else if (xml.isEndElement() && xml.name() == QLatin1String("entry") && inEntry) {
                if (!opdsCh.opdsStreamTemplate.isEmpty()) {
                    opdsCh.coverUrl = current.coverUrl;
                    current.pages = opdsCh.pages;
                    current.pagesRead = opdsCh.pagesRead;
                    current.isOpdsSubsection = false;
                    current.inlineChapters.append(opdsCh);
                }
                if (!current.name.isEmpty())
                    items.append(current);
                inEntry = false;
            }
        }

        if (xml.hasError() || !sawFeedRoot) {
            Q_EMIT opdsCatalogLoaded(feedTitle, false, {},
                                     xml.hasError() ? xml.errorString() : QStringLiteral("Invalid OPDS Atom feed"));
            return;
        }
        if (firstTitle.isEmpty())
            firstTitle = feedTitle;
        acc += items;
        if (!nextHref.isEmpty() && nextHref != target && depth < 10) {
            fetchOpdsCatalogPage(nextHref, depth + 1, std::move(firstTitle), std::move(acc));
            return;
        }
        Q_EMIT opdsCatalogLoaded(firstTitle, true, acc, {});
    });
}

void KavitaClient::fetchChapterInfo(int chapterId) {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty() || chapterId <= 0)
        return;
    const QString url = QStringLiteral("%1/api/Reader/chapter-info?chapterId=%2").arg(m_cfg.serverUrl).arg(chapterId);
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, chapterId, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = reply->readAll();
        const bool ok = (reply->error() == QNetworkReply::NoError && code < 400);
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (!ok) {
            Q_EMIT chapterInfoLoaded(chapterId, false, 0, 0, errStr);
            return;
        }
        const QJsonObject obj = QJsonDocument::fromJson(raw).object();
        const int pages = obj.value(QStringLiteral("pages")).toInt();
        const int fmt = obj.value(QStringLiteral("seriesFormat")).toInt();
        Q_EMIT chapterInfoLoaded(chapterId, true, pages, fmt, {});
    });
}

void KavitaClient::fetchChapterProgress(int chapterId) {
    if (m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty() || chapterId <= 0)
        return;
    const QString url = QStringLiteral("%1/api/Reader/get-progress?chapterId=%2").arg(m_cfg.serverUrl).arg(chapterId);
    QNetworkReply *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, chapterId, reply]() {
        const QByteArray raw = reply->readAll();
        const bool ok = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!ok)
            return;
        const QJsonObject obj = QJsonDocument::fromJson(raw).object();
        Q_EMIT chapterProgressLoaded(chapterId, obj.value(QStringLiteral("pageNum")).toInt());
    });
}

void KavitaClient::saveChapterProgress(const KavitaChapter &ch, int pageNum) {
    const int clampedPageNum = (ch.pages > 0) ? std::clamp(pageNum, 1, ch.pages) : std::max(1, pageNum);
    if (ch.isDownloadedOffline) {
        KavitaChapter updated = ch;
        updated.pagesRead = clampedPageNum;
        KavitaConfigStore::saveOfflineChapter(updated);
        m_offlineByKey.insert(updated.uniqueKey(), updated);
    }
    if (ch.isExternal() || m_cfg.serverUrl.isEmpty() || m_cfg.token.isEmpty() || ch.id <= 0)
        return;

    QJsonObject body;
    body.insert(QStringLiteral("volumeId"), ch.volumeId);
    body.insert(QStringLiteral("chapterId"), ch.id);
    body.insert(QStringLiteral("pageNum"), clampedPageNum);
    body.insert(QStringLiteral("seriesId"), ch.seriesId);
    body.insert(QStringLiteral("libraryId"), ch.libraryId);

    QNetworkReply *reply = m_nam->post(makeRequest(m_cfg.serverUrl + QStringLiteral("/api/Reader/progress"), true, true),
                                       QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

void KavitaClient::syncPendingOfflineProgress() {
    if (m_cfg.authMode == QLatin1String("opds") || !m_cfg.hasSession())
        return;
    for (const KavitaChapter &ch : std::as_const(m_offlineByKey)) {
        if (ch.id > 0 && ch.pagesRead > 0)
            saveChapterProgress(ch, ch.pagesRead);
    }
}

void KavitaClient::requestCover(const QString &cacheKey,
                                const QString &url,
                                const QMap<QString, QString> &extraHeaders) {
    if (cacheKey.isEmpty() || url.isEmpty())
        return;
    const QString diskPath = safeCacheFile(cacheKey);
    if (QFileInfo::exists(diskPath)) {
        QPixmap pm;
        if (pm.load(diskPath) && !pm.isNull()) {
            Q_EMIT coverReady(cacheKey, pm);
            return;
        }
    }
    if (m_inflightCovers.contains(cacheKey))
        return;
    m_inflightCovers.insert(cacheKey);

    const bool isKavitaHost = !m_cfg.serverUrl.isEmpty() && url.startsWith(m_cfg.serverUrl, Qt::CaseInsensitive) &&
                              extraHeaders.isEmpty();
    QNetworkRequest req = makeRequest(url, isKavitaHost, false);
    for (auto it = extraHeaders.cbegin(); it != extraHeaders.cend(); ++it)
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, cacheKey, diskPath, reply]() {
        m_inflightCovers.remove(cacheKey);
        const QByteArray bytes = reply->readAll();
        const bool ok = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!ok || bytes.isEmpty())
            return;
        QPixmap pm;
        if (pm.loadFromData(bytes) && !pm.isNull()) {
            QFile f(diskPath);
            if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                f.write(bytes);
            Q_EMIT coverReady(cacheKey, pm);
        }
    });
}

void KavitaClient::requestPageImage(const KavitaChapter &ch, int pageIndex) {
    if (pageIndex < 0 || (ch.pages > 0 && pageIndex >= ch.pages))
        return;

    const QString chKey = ch.uniqueKey();
    const QString cacheId = QStringLiteral("%1_%2").arg(chKey).arg(pageIndex);

    if (const QPixmap *cached = m_pageCache.object(cacheId)) {
        Q_EMIT pageReady(chKey, pageIndex, *cached, true, {});
        return;
    }

    if (ch.isDownloadedOffline && !ch.offlineDir.isEmpty()) {
        const QString diskPath = KavitaConfigStore::offlinePagePath(ch.offlineDir, pageIndex);
        QPixmap pm;
        if (QFileInfo::exists(diskPath) && pm.load(diskPath) && !pm.isNull()) {
            m_pageCache.insert(cacheId, new QPixmap(pm));
            Q_EMIT pageReady(chKey, pageIndex, pm, true, {});
            return;
        }
    }

    if (m_inflightPages.contains(cacheId))
        return;
    const QString url = readerPageUrl(ch, pageIndex);
    if (url.isEmpty()) {
        Q_EMIT pageReady(chKey, pageIndex, {}, false, QStringLiteral("Page URL not resolved yet"));
        return;
    }
    m_inflightPages.insert(cacheId);

    QNetworkReply *reply = m_nam->get(makePageRequest(ch, pageIndex));
    connect(reply, &QNetworkReply::finished, this, [this, chKey, cacheId, pageIndex, reply]() {
        m_inflightPages.remove(cacheId);
        const QByteArray bytes = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError);
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (bad || bytes.isEmpty()) {
            Q_EMIT pageReady(chKey, pageIndex, {}, false, errStr.isEmpty() ? QStringLiteral("Empty image") : errStr);
            return;
        }
        QPixmap pm;
        if (!pm.loadFromData(bytes) || pm.isNull()) {
            Q_EMIT pageReady(chKey, pageIndex, {}, false, QStringLiteral("Failed to decode image"));
            return;
        }
        m_pageCache.insert(cacheId, new QPixmap(pm));
        Q_EMIT pageReady(chKey, pageIndex, pm, true, {});
    });
}

void KavitaClient::clearCaches() {
    m_pageCache.clear();
    QDir(KavitaConfigStore::coverCacheDir()).removeRecursively();
}

void KavitaClient::downloadChapterOffline(const KavitaChapter &chapter) {
    const QString key = chapter.uniqueKey();
    if (chapter.format == 3) {
        Q_EMIT offlineDownloadFinished(key, false, QStringLiteral("EPUB format cannot be downloaded as manga images (use DuoRead)"));
        return;
    }
    if (chapter.pages <= 0) {
        Q_EMIT offlineDownloadFinished(key, false, QStringLiteral("Unknown chapter page count"));
        return;
    }
    if (!m_activeOfflineDownloadKey.isEmpty()) {
        Q_EMIT offlineDownloadFinished(key, false, QStringLiteral("Another offline chapter download is already in progress"));
        return;
    }
    m_activeOfflineDownloadKey = key;
    KavitaChapter target = chapter;
    target.offlineKey = key;
    target.isDownloadedOffline = true;
    target.offlineDir = KavitaConfigStore::chapterOfflineDir(target.offlineKey);
    QDir(target.offlineDir).removeRecursively();
    QDir().mkpath(target.offlineDir);
    downloadNextPage(target, 0);
}

void KavitaClient::downloadNextPage(const KavitaChapter &chapter, int pageIdx) {
    const QString key = chapter.uniqueKey();
    if (pageIdx >= chapter.pages) {
        if (!KavitaConfigStore::saveOfflineChapter(chapter)) {
            m_activeOfflineDownloadKey.clear();
            QDir(chapter.offlineDir).removeRecursively();
            Q_EMIT offlineDownloadFinished(key, false, QStringLiteral("Failed to write chapter metadata"));
            return;
        }
        m_activeOfflineDownloadKey.clear();
        refreshOfflineIndex();
        Q_EMIT offlineDownloadFinished(key, true, {});
        return;
    }

    QNetworkReply *reply = m_nam->get(makePageRequest(chapter, pageIdx));
    connect(reply, &QNetworkReply::finished, this, [this, chapter, key, pageIdx, reply]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray bytes = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError || code >= 400);
        const QString errStr = reply->errorString();
        reply->deleteLater();
        auto failDownload = [&](const QString &reason) {
            m_activeOfflineDownloadKey.clear();
            QDir(chapter.offlineDir).removeRecursively();
            refreshOfflineIndex();
            Q_EMIT offlineDownloadFinished(key, false, reason);
        };
        if (bad || bytes.isEmpty()) {
            failDownload(errStr.isEmpty() ? QStringLiteral("Page %1 download failed").arg(pageIdx + 1) : errStr);
            return;
        }
        const QImage img = QImage::fromData(bytes);
        if (img.isNull()) {
            failDownload(QStringLiteral("Page %1 returned invalid image data").arg(pageIdx + 1));
            return;
        }
        const QString dst = KavitaConfigStore::offlinePagePath(chapter.offlineDir, pageIdx);
        QFile f(dst);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(bytes) != bytes.size()) {
            f.close();
            failDownload(QStringLiteral("Disk write failed on page %1").arg(pageIdx + 1));
            return;
        }
        f.close();
        Q_EMIT offlineDownloadProgress(key, pageIdx + 1, chapter.pages);
        downloadNextPage(chapter, pageIdx + 1);
    });
}

} // namespace duomanga
