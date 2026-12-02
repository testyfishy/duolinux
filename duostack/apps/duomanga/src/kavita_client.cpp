#include "kavita_client.h"
#include "duo_chapter_pack.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "kavita_config.h"
#include "smooth_manga_canvas.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSslError>
#include <QThreadPool>
#include <QTimer>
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
    connect(m_nam, &QNetworkAccessManager::sslErrors, this,
            [this](QNetworkReply *reply, const QList<QSslError> &) {
                if (reply && m_allowSelfSignedSsl)
                    reply->ignoreSslErrors();
            });
    refreshOfflineIndex();
}

KavitaClient::~KavitaClient() {
    duoshared::syncDownloadKeepAwakePid(false);
}

void KavitaClient::setConfig(const KavitaConfig &cfg) {
    m_cfg = cfg;
    m_cfg.serverUrl = normalizeUrl(m_cfg.serverUrl);
    m_allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
    m_dlConcurrency = parseDownloadConcurrencyMode(m_cfg.downloadConcurrency);
}

void KavitaClient::setAllowSelfSignedSsl(bool allow) {
    m_allowSelfSignedSsl = allow;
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
    m_offlineCountBySeries.clear();
    m_offlineBytesBySeries.clear();
    const QVector<KavitaChapter> list = KavitaConfigStore::loadOfflineChapters();
    for (const auto &ch : list) {
        m_offlineByKey.insert(ch.uniqueKey(), ch);
        const QString titleKey = ch.seriesTitle.trimmed().toLower();
        if (!titleKey.isEmpty()) {
            m_offlineCountBySeries[titleKey] = m_offlineCountBySeries.value(titleKey, 0) + 1;
            qint64 bytes = 0;
            if (!ch.offlineCbzPath.isEmpty()) {
                const QFileInfo fi(ch.offlineCbzPath);
                if (fi.exists())
                    bytes += fi.size();
            }
            if (bytes == 0 && !ch.offlineDir.isEmpty()) {
                const QFileInfoList files = QDir(ch.offlineDir).entryInfoList(QDir::Files | QDir::Readable);
                for (const QFileInfo &fi : files)
                    bytes += fi.size();
            }
            m_offlineBytesBySeries[titleKey] = m_offlineBytesBySeries.value(titleKey, 0) + bytes;
        }
    }
}

int KavitaClient::offlineCountForSeries(const QString &seriesTitle) const {
    const QString key = seriesTitle.trimmed().toLower();
    if (key.isEmpty())
        return 0;
    return m_offlineCountBySeries.value(key, 0);
}

qint64 KavitaClient::offlineBytesForSeries(const QString &seriesTitle) const {
    const QString key = seriesTitle.trimmed().toLower();
    if (key.isEmpty())
        return 0;
    return m_offlineBytesBySeries.value(key, 0);
}

bool KavitaClient::isChapterOffline(const QString &chapterKey) const {
    return !chapterKey.isEmpty() && m_offlineByKey.contains(chapterKey);
}

QVector<KavitaChapter> KavitaClient::offlineChaptersSnapshot() const {
    QVector<KavitaChapter> out;
    out.reserve(m_offlineByKey.size());
    for (auto it = m_offlineByKey.cbegin(); it != m_offlineByKey.cend(); ++it)
        out.append(it.value());
    return out;
}

void KavitaClient::annotateOfflineChapter(KavitaChapter &ch) const {
    const auto it = m_offlineByKey.constFind(ch.uniqueKey());
    if (it != m_offlineByKey.constEnd()) {
        ch.isDownloadedOffline = true;
        ch.offlineDir = it.value().offlineDir;
        ch.offlineCbzPath = it.value().offlineCbzPath;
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

namespace {

QImage decodeCoverScaledDct(const QByteArray &bytes, const QSize &maxBox = QSize(240, 340)) {
    QBuffer buf;
    buf.setData(bytes);
    buf.open(QIODevice::ReadOnly);
    QImageReader reader(&buf);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid() && (orig.width() > maxBox.width() || orig.height() > maxBox.height()))
        reader.setScaledSize(orig.scaled(maxBox, Qt::KeepAspectRatio));
    return reader.read();
}

bool looksLikeHtmlOrChallenge(const QByteArray &bytes) {
    if (bytes.size() < 32)
        return true;
    const QByteArray head = bytes.left(256).trimmed().toLower();
    return head.startsWith("<!doctype") || head.startsWith("<html") || head.contains("cloudflare") ||
           head.contains("just a moment");
}

} // namespace

void KavitaClient::requestCover(const QString &cacheKey,
                                const QString &url,
                                const QMap<QString, QString> &extraHeaders) {
    if (cacheKey.isEmpty() || url.isEmpty())
        return;
    const QString diskPath = safeCacheFile(cacheKey);
    if (QFileInfo::exists(diskPath)) {
        if (m_inflightCovers.contains(cacheKey))
            return;
        m_inflightCovers.insert(cacheKey);
        QPointer<KavitaClient> self(this);
        QThreadPool::globalInstance()->start([self, cacheKey, diskPath]() {
            QImageReader reader(diskPath);
            reader.setAutoTransform(true);
            const QSize orig = reader.size();
            if (orig.isValid() && (orig.width() > 240 || orig.height() > 340))
                reader.setScaledSize(orig.scaled(QSize(240, 340), Qt::KeepAspectRatio));
            const QImage img = reader.read();
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, cacheKey, img]() {
                if (!self)
                    return;
                self->m_inflightCovers.remove(cacheKey);
                if (!img.isNull())
                    Q_EMIT self->coverReady(cacheKey, QPixmap::fromImage(img));
            }, Qt::QueuedConnection);
        });
        return;
    }
    if (m_inflightCovers.contains(cacheKey))
        return;
    m_inflightCovers.insert(cacheKey);

    // Local CBZ / ZIP cover fast path: extract page 0 off-thread via DuoChapterPack!
    if (url.startsWith(QLatin1String("cbz://"), Qt::CaseInsensitive)) {
        const QString cbzPath = url.mid(6);
        QPointer<KavitaClient> self(this);
        QThreadPool::globalInstance()->start([self, cacheKey, diskPath, cbzPath]() {
            const QByteArray bytes = duoshared::DuoChapterPack::readCbzPage(cbzPath, 0);
            const QImage img = bytes.isEmpty() ? QImage{} : decodeCoverScaledDct(bytes, QSize(240, 340));
            if (!img.isNull() && !bytes.isEmpty()) {
                QFile f(diskPath);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    f.write(bytes);
            }
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, cacheKey, img]() {
                if (!self)
                    return;
                self->m_inflightCovers.remove(cacheKey);
                if (!img.isNull())
                    Q_EMIT self->coverReady(cacheKey, QPixmap::fromImage(img));
            }, Qt::QueuedConnection);
        });
        return;
    }

    const bool isKavitaHost = !m_cfg.serverUrl.isEmpty() && url.startsWith(m_cfg.serverUrl, Qt::CaseInsensitive) &&
                              extraHeaders.isEmpty();
    QNetworkRequest req = makeRequest(url, isKavitaHost, false);
    for (auto it = extraHeaders.cbegin(); it != extraHeaders.cend(); ++it)
        req.setRawHeader(it.key().toUtf8(), it.value().toUtf8());
    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, cacheKey, diskPath, reply]() {
        const QByteArray bytes = reply->readAll();
        const bool ok = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!ok || bytes.isEmpty()) {
            m_inflightCovers.remove(cacheKey);
            return;
        }
        QPointer<KavitaClient> self(this);
        QThreadPool::globalInstance()->start([self, cacheKey, diskPath, bytes]() {
            const QImage img = decodeCoverScaledDct(bytes, QSize(240, 340));
            if (!img.isNull()) {
                QFile f(diskPath);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
                    f.write(bytes);
            }
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, cacheKey, img]() {
                if (!self)
                    return;
                self->m_inflightCovers.remove(cacheKey);
                if (!img.isNull())
                    Q_EMIT self->coverReady(cacheKey, QPixmap::fromImage(img));
            }, Qt::QueuedConnection);
        });
    });
}

void KavitaClient::requestPageImage(const KavitaChapter &ch, int pageIndex) {
    if (pageIndex < 0 || (ch.pages > 0 && pageIndex >= ch.pages))
        return;

    const QString chKey = ch.uniqueKey();
    const QString cacheId = QStringLiteral("%1_%2").arg(chKey).arg(pageIndex);

    if (const DecodedMangaPage *cached = m_pageCache.object(cacheId)) {
        Q_EMIT pageDecodedReady(chKey, pageIndex, *cached, true, {});
        return;
    }

    if (m_inflightPages.contains(cacheId))
        return;

    const bool allowGray = m_cfg.grayscaleFastPath;
    const bool allowCrop = m_cfg.autoCropMargins;

    // Offline chapter load: completely off-thread (prefers single-file .cbz archive, seamless fallback to legacy loose PNGs!)
    if (ch.isDownloadedOffline) {
        const QString cbzPath = !ch.offlineCbzPath.isEmpty()
                                    ? ch.offlineCbzPath
                                    : KavitaConfigStore::chapterCbzPath(chKey);
        if (!cbzPath.isEmpty() && QFileInfo::exists(cbzPath)) {
            m_inflightPages.insert(cacheId);
            QPointer<KavitaClient> self(this);
            QThreadPool::globalInstance()->start([self, chKey, cacheId, pageIndex, cbzPath, allowGray, allowCrop]() {
                QString readErr;
                const QByteArray blob = duoshared::DuoChapterPack::readCbzPage(cbzPath, pageIndex, &readErr);
                const DecodedMangaPage decoded =
                    blob.isEmpty() ? DecodedMangaPage{}
                                   : SmoothMangaCanvas::decodePageBytesOffThread(blob, allowGray, allowCrop);
                if (!self)
                    return;
                QMetaObject::invokeMethod(self, [self, chKey, cacheId, pageIndex, decoded, readErr]() {
                    if (!self)
                        return;
                    self->m_inflightPages.remove(cacheId);
                    if (decoded.isValid()) {
                        self->m_pageCache.insert(cacheId, new DecodedMangaPage(decoded));
                        Q_EMIT self->pageDecodedReady(chKey, pageIndex, decoded, true, {});
                    } else {
                        Q_EMIT self->pageDecodedReady(chKey, pageIndex, {}, false,
                                                      readErr.isEmpty() ? QStringLiteral("Failed to decode CBZ page") : readErr);
                    }
                }, Qt::QueuedConnection);
            });
            return;
        }

        const QString diskPath = ch.offlineDir.isEmpty()
                                     ? QString()
                                     : KavitaConfigStore::offlinePagePath(ch.offlineDir, pageIndex);
        if (!diskPath.isEmpty() && QFileInfo::exists(diskPath)) {
            m_inflightPages.insert(cacheId);
            QPointer<KavitaClient> self(this);
            QThreadPool::globalInstance()->start([self, chKey, cacheId, pageIndex, diskPath, allowGray, allowCrop]() {
                const DecodedMangaPage decoded =
                    SmoothMangaCanvas::decodePageFileOffThread(diskPath, allowGray, allowCrop);
                if (!self)
                    return;
                QMetaObject::invokeMethod(self, [self, chKey, cacheId, pageIndex, decoded]() {
                    if (!self)
                        return;
                    self->m_inflightPages.remove(cacheId);
                    if (decoded.isValid()) {
                        self->m_pageCache.insert(cacheId, new DecodedMangaPage(decoded));
                        Q_EMIT self->pageDecodedReady(chKey, pageIndex, decoded, true, {});
                    } else {
                        Q_EMIT self->pageDecodedReady(chKey, pageIndex, {}, false, QStringLiteral("Failed to decode offline page"));
                    }
                }, Qt::QueuedConnection);
            });
            return;
        }
    }

    const QString url = readerPageUrl(ch, pageIndex);
    if (url.isEmpty()) {
        Q_EMIT pageDecodedReady(chKey, pageIndex, {}, false, QStringLiteral("Page URL not resolved yet"));
        return;
    }
    m_inflightPages.insert(cacheId);

    QNetworkReply *reply = m_nam->get(makePageRequest(ch, pageIndex));
    connect(reply, &QNetworkReply::finished, this, [this, chKey, cacheId, pageIndex, allowGray, allowCrop, reply]() {
        const QByteArray bytes = reply->readAll();
        const bool bad = (reply->error() != QNetworkReply::NoError);
        const QString errStr = reply->errorString();
        reply->deleteLater();
        if (bad || bytes.isEmpty()) {
            m_inflightPages.remove(cacheId);
            Q_EMIT pageDecodedReady(chKey, pageIndex, {}, false, errStr.isEmpty() ? QStringLiteral("Empty image") : errStr);
            return;
        }
        // Off-thread JPEG/PNG/WebP decode + NEON GL_R8 extraction + zero-alloc crop on QThreadPool!
        QPointer<KavitaClient> self(this);
        QThreadPool::globalInstance()->start([self, chKey, cacheId, pageIndex, bytes, allowGray, allowCrop]() {
            const DecodedMangaPage decoded =
                SmoothMangaCanvas::decodePageBytesOffThread(bytes, allowGray, allowCrop);
            if (!self)
                return;
            QMetaObject::invokeMethod(self, [self, chKey, cacheId, pageIndex, decoded]() {
                if (!self)
                    return;
                self->m_inflightPages.remove(cacheId);
                if (!decoded.isValid()) {
                    Q_EMIT self->pageDecodedReady(chKey, pageIndex, {}, false, QStringLiteral("Failed to decode image"));
                    return;
                }
                self->m_pageCache.insert(cacheId, new DecodedMangaPage(decoded));
                Q_EMIT self->pageDecodedReady(chKey, pageIndex, decoded, true, {});
            }, Qt::QueuedConnection);
        });
    });
}

void KavitaClient::clearCaches() {
    m_pageCache.clear();
    QDir(KavitaConfigStore::coverCacheDir()).removeRecursively();
}

void KavitaClient::setDownloadConcurrency(DownloadConcurrencyMode mode) {
    m_dlConcurrency = mode;
    if (m_activeJobIdx >= 0 && !m_dlPaused && !m_jobThrottledTo1x)
        dispatchNextDownloadPages();
    Q_EMIT downloadQueueChanged();
}

int KavitaClient::pendingDownloadCount() const {
    int n = 0;
    for (const auto &j : m_dlQueue) {
        if (j.status == QLatin1String("Queued") || j.status == QLatin1String("Downloading") ||
            j.status == QLatin1String("Paused")) {
            ++n;
        }
    }
    return n;
}

bool KavitaClient::isChapterQueuedOrActive(const QString &chapterKey) const {
    for (const auto &j : m_dlQueue) {
        if (j.chapterKey == chapterKey &&
            (j.status == QLatin1String("Queued") || j.status == QLatin1String("Downloading") ||
             j.status == QLatin1String("Paused"))) {
            return true;
        }
    }
    return false;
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
    if (isChapterQueuedOrActive(key))
        return;

    KavitaChapter target = chapter;
    target.offlineKey = key;
    target.isDownloadedOffline = true;
    target.offlineDir = KavitaConfigStore::chapterOfflineDir(target.offlineKey);

    MangaDownloadJob job;
    job.chapterKey = key;
    job.seriesTitle = target.seriesTitle.isEmpty() ? QStringLiteral("Manga") : target.seriesTitle;
    job.chapterTitle = target.displayTitle();
    job.chapter = target;
    job.status = m_dlPaused ? QStringLiteral("Paused") : QStringLiteral("Queued");
    job.donePages = 0;
    job.totalPages = target.pages;
    m_dlQueue.append(job);
    Q_EMIT downloadQueueChanged();
    pumpDownloadQueue();
}

void KavitaClient::syncKeepAwakeState() const {
    duoshared::syncDownloadKeepAwakePid(m_activeJobIdx >= 0 && !m_dlPaused);
}

void KavitaClient::pauseDownloads() {
    m_dlPaused = true;
    const auto replies = m_activeDlReplies.values();
    m_activeDlReplies.clear();
    for (QNetworkReply *r : replies) {
        if (r) r->abort();
    }
    m_activePageWorkers = 0;
    for (auto &j : m_dlQueue) {
        if (j.status == QLatin1String("Downloading") || j.status == QLatin1String("Queued")) {
            j.status = QStringLiteral("Paused");
            j.activeWorkers = 0;
        }
    }
    m_activeJobIdx = -1;
    syncKeepAwakeState();
    Q_EMIT downloadQueueChanged();
}

void KavitaClient::resumeDownloads() {
    m_dlPaused = false;
    for (auto &j : m_dlQueue) {
        if (j.status == QLatin1String("Paused"))
            j.status = QStringLiteral("Queued");
    }
    Q_EMIT downloadQueueChanged();
    pumpDownloadQueue();
}

void KavitaClient::cancelDownload(const QString &chapterKey) {
    for (int i = 0; i < m_dlQueue.size(); ++i) {
        if (m_dlQueue[i].chapterKey != chapterKey)
            continue;
        if (i == m_activeJobIdx) {
            const auto replies = m_activeDlReplies.values();
            m_activeDlReplies.clear();
            for (QNetworkReply *r : replies) {
                if (r) r->abort();
            }
            m_activePageWorkers = 0;
            m_dlQueue[i].status = QStringLiteral("Cancelled");
            m_dlQueue[i].activeWorkers = 0;
            QDir(m_dlQueue[i].chapter.offlineDir).removeRecursively();
            m_activeJobIdx = -1;
            syncKeepAwakeState();
            Q_EMIT offlineDownloadFinished(chapterKey, false, QStringLiteral("Cancelled"));
            Q_EMIT downloadQueueChanged();
            pumpDownloadQueue();
            return;
        }
        if (m_dlQueue[i].status == QLatin1String("Queued") || m_dlQueue[i].status == QLatin1String("Paused")) {
            m_dlQueue[i].status = QStringLiteral("Cancelled");
            Q_EMIT downloadQueueChanged();
            return;
        }
    }
}

void KavitaClient::cancelAllDownloads() {
    const auto replies = m_activeDlReplies.values();
    m_activeDlReplies.clear();
    for (QNetworkReply *r : replies) {
        if (r) r->abort();
    }
    m_activePageWorkers = 0;
    for (auto &j : m_dlQueue) {
        if (j.status == QLatin1String("Downloading") || j.status == QLatin1String("Queued") ||
            j.status == QLatin1String("Paused")) {
            j.status = QStringLiteral("Cancelled");
            j.activeWorkers = 0;
            QDir(j.chapter.offlineDir).removeRecursively();
        }
    }
    m_activeJobIdx = -1;
    syncKeepAwakeState();
    Q_EMIT downloadQueueChanged();
}

void KavitaClient::retryFailedDownloads() {
    bool any = false;
    for (auto &j : m_dlQueue) {
        if (j.status == QLatin1String("Failed") || j.status == QLatin1String("Cancelled")) {
            j.status = QStringLiteral("Queued");
            j.error.clear();
            j.donePages = 0;
            j.throttled = false;
            any = true;
        }
    }
    if (any) {
        m_dlPaused = false;
        Q_EMIT downloadQueueChanged();
        pumpDownloadQueue();
    }
}

void KavitaClient::pumpDownloadQueue() {
    if (m_dlPaused || m_activeJobIdx >= 0)
        return;

    int nextIdx = -1;
    for (int i = 0; i < m_dlQueue.size(); ++i) {
        if (m_dlQueue[i].status == QLatin1String("Queued")) {
            nextIdx = i;
            break;
        }
    }
    if (nextIdx < 0) {
        syncKeepAwakeState();
        return;
    }

    m_activeJobIdx = nextIdx;
    auto &job = m_dlQueue[m_activeJobIdx];
    job.status = QStringLiteral("Downloading");
    job.error.clear();
    job.throttled = false;
    syncKeepAwakeState();

    QDir().mkpath(job.chapter.offlineDir);
    m_donePagesSet.clear();
    m_pageRetries.clear();
    m_jobFailedAny = false;
    m_jobFirstError.clear();
    m_jobThrottledTo1x = false;
    m_activePageWorkers = 0;
    m_nextPageToDispatch = 0;

    // Resume-friendly: skip pages already validly saved on disk!
    for (int p = 0; p < job.totalPages; ++p) {
        const QString pth = KavitaConfigStore::offlinePagePath(job.chapter.offlineDir, p);
        if (QFileInfo::exists(pth) && QFileInfo(pth).size() > 64)
            m_donePagesSet.insert(p);
    }
    job.donePages = m_donePagesSet.size();
    Q_EMIT downloadQueueChanged();
    dispatchNextDownloadPages();
}

void KavitaClient::dispatchNextDownloadPages() {
    if (m_dlPaused || m_activeJobIdx < 0 || m_activeJobIdx >= m_dlQueue.size())
        return;
    auto &job = m_dlQueue[m_activeJobIdx];

    if (m_donePagesSet.size() >= job.totalPages) {
        finishActiveDownloadJob(true, {});
        return;
    }

    int maxWorkers = 1;
    if (!m_jobThrottledTo1x) {
        if (m_dlConcurrency == DownloadConcurrencyMode::Fast3x) maxWorkers = 3;
        else if (m_dlConcurrency == DownloadConcurrencyMode::Smart2x) maxWorkers = 2;
    }

    int launchedThisWave = 0;
    while (m_activePageWorkers < maxWorkers && m_nextPageToDispatch < job.totalPages) {
        const int pageIdx = m_nextPageToDispatch++;
        if (m_donePagesSet.contains(pageIdx))
            continue;
        ++m_activePageWorkers;
        job.activeWorkers = m_activePageWorkers;
        const int staggerMs = launchedThisWave * 110;
        ++launchedThisWave;
        const int jobIdxSnapshot = m_activeJobIdx;
        if (staggerMs <= 0) {
            startDownloadPageWorker(jobIdxSnapshot, pageIdx);
        } else {
            QTimer::singleShot(staggerMs, this, [this, jobIdxSnapshot, pageIdx]() {
                if (m_dlPaused || m_activeJobIdx != jobIdxSnapshot) {
                    if (m_activePageWorkers > 0) --m_activePageWorkers;
                    return;
                }
                startDownloadPageWorker(jobIdxSnapshot, pageIdx);
            });
        }
    }

    if (m_activePageWorkers == 0 && m_nextPageToDispatch >= job.totalPages) {
        finishActiveDownloadJob(!m_jobFailedAny && m_donePagesSet.size() >= job.totalPages,
                                m_jobFirstError.isEmpty() ? QStringLiteral("Some pages failed") : m_jobFirstError);
    }
}

void KavitaClient::startDownloadPageWorker(int jobIdx, int pageIdx) {
    if (m_dlPaused || m_activeJobIdx != jobIdx || jobIdx < 0 || jobIdx >= m_dlQueue.size()) {
        if (m_activePageWorkers > 0) --m_activePageWorkers;
        return;
    }
    const KavitaChapter chapter = m_dlQueue[jobIdx].chapter;
    const QString key = chapter.uniqueKey();

    QNetworkReply *reply = m_nam->get(makePageRequest(chapter, pageIdx));
    m_activeDlReplies.insert(reply);

    connect(reply, &QNetworkReply::finished, this, [this, jobIdx, pageIdx, chapter, key, reply]() {
        m_activeDlReplies.remove(reply);
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray retryAfterRaw = reply->rawHeader("Retry-After");
        const QByteArray bytes = reply->readAll();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();

        if (m_dlPaused || m_activeJobIdx != jobIdx || jobIdx < 0 || jobIdx >= m_dlQueue.size())
            return;

        if (m_activePageWorkers > 0)
            --m_activePageWorkers;
        auto &job = m_dlQueue[jobIdx];
        job.activeWorkers = m_activePageWorkers;

        const bool rateLimited = (code == 429 || code == 503 || looksLikeHtmlOrChallenge(bytes));
        const bool bad = (netErr != QNetworkReply::NoError || code >= 400 || bytes.isEmpty() || looksLikeHtmlOrChallenge(bytes));

        if (rateLimited && !m_jobThrottledTo1x) {
            // Anti-block guard: immediately drop concurrency to polite 1x on any 429/503/Cloudflare stub!
            m_jobThrottledTo1x = true;
            job.throttled = true;
            Q_EMIT downloadQueueChanged();
        }

        if (!bad) {
            const QImage img = QImage::fromData(bytes);
            if (!img.isNull()) {
                const QString dst = KavitaConfigStore::offlinePagePath(chapter.offlineDir, pageIdx);
                QFile f(dst);
                if (f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(bytes) == bytes.size()) {
                    f.close();
                    m_donePagesSet.insert(pageIdx);
                    job.donePages = m_donePagesSet.size();
                    Q_EMIT offlineDownloadProgress(key, job.donePages, job.totalPages);
                    Q_EMIT downloadQueueChanged();
                    dispatchNextDownloadPages();
                    return;
                }
            }
        }

        // Smart 3x retry with exponential backoff + Retry-After support!
        const int attempt = m_pageRetries.value(pageIdx, 0) + 1;
        if (attempt <= 3) {
            m_pageRetries.insert(pageIdx, attempt);
            int backoffMs = (attempt == 1) ? 450 : (attempt == 2 ? 1100 : 2200);
            bool okRa = false;
            const int raSec = retryAfterRaw.trimmed().toInt(&okRa);
            if (okRa && raSec > 0)
                backoffMs = std::clamp(raSec * 1000, 300, 8000);
            ++m_activePageWorkers;
            job.activeWorkers = m_activePageWorkers;
            QTimer::singleShot(backoffMs, this, [this, jobIdx, pageIdx]() {
                startDownloadPageWorker(jobIdx, pageIdx);
            });
            return;
        }

        m_jobFailedAny = true;
        if (m_jobFirstError.isEmpty()) {
            m_jobFirstError = (code == 429 || code == 503)
                                  ? QStringLiteral("HTTP %1 rate-limited on page %2").arg(code).arg(pageIdx + 1)
                                  : (errStr.isEmpty() ? QStringLiteral("Page %1 invalid image").arg(pageIdx + 1) : errStr);
        }
        dispatchNextDownloadPages();
    });
}

void KavitaClient::finishActiveDownloadJob(bool ok, const QString &err) {
    if (m_activeJobIdx < 0 || m_activeJobIdx >= m_dlQueue.size())
        return;
    auto &job = m_dlQueue[m_activeJobIdx];
    const QString key = job.chapterKey;
    job.activeWorkers = 0;

    bool packedOk = false;
    QString packErr = err;
    if (ok) {
        // Pack downloaded pages into a standard single-file .cbz archive via DuoChapterPack!
        QStringList pageNames;
        QVector<QByteArray> pageBlobs;
        pageNames.reserve(job.totalPages);
        pageBlobs.reserve(job.totalPages);
        bool allRead = true;
        for (int p = 0; p < job.totalPages; ++p) {
            const QString srcPath = KavitaConfigStore::offlinePagePath(job.chapter.offlineDir, p);
            QFile pf(srcPath);
            if (!pf.open(QIODevice::ReadOnly)) {
                allRead = false;
                break;
            }
            const QByteArray blob = pf.readAll();
            pf.close();
            if (blob.isEmpty()) {
                allRead = false;
                break;
            }
            QString ext = QStringLiteral(".img");
            if (blob.startsWith("\x89PNG"))
                ext = QStringLiteral(".png");
            else if (blob.startsWith("\xFF\xD8\xFF"))
                ext = QStringLiteral(".jpg");
            else if (blob.size() >= 12 && blob.startsWith("RIFF") && blob.mid(8, 4) == "WEBP")
                ext = QStringLiteral(".webp");
            pageNames.append(QStringLiteral("page_%1%2").arg(p, 4, 10, QLatin1Char('0')).arg(ext));
            pageBlobs.append(blob);
        }

        const QString cbzPath = KavitaConfigStore::chapterCbzPath(key);
        if (allRead && duoshared::DuoChapterPack::writeCbz(cbzPath, pageNames, pageBlobs, &packErr)) {
            const QString tempDir = job.chapter.offlineDir;
            job.chapter.offlineCbzPath = cbzPath;
            job.chapter.offlineDir.clear();
            packedOk = KavitaConfigStore::saveOfflineChapter(job.chapter);
            if (packedOk && !tempDir.isEmpty())
                QDir(tempDir).removeRecursively();
        } else if (allRead) {
            // Safe fallback to loose folder if CBZ write somehow failed
            packedOk = KavitaConfigStore::saveOfflineChapter(job.chapter);
        }
    }

    if (ok && packedOk) {
        job.status = QStringLiteral("Done");
        job.donePages = job.totalPages;
        job.error.clear();
        m_activeJobIdx = -1;
        syncKeepAwakeState();
        refreshOfflineIndex();
        Q_EMIT offlineDownloadFinished(key, true, {});
    } else {
        job.status = QStringLiteral("Failed");
        job.error = packErr.isEmpty() ? QStringLiteral("Download failed") : packErr;
        m_activeJobIdx = -1;
        syncKeepAwakeState();
        refreshOfflineIndex();
        Q_EMIT offlineDownloadFinished(key, false, job.error);
    }
    Q_EMIT downloadQueueChanged();
    pumpDownloadQueue();
}

} // namespace duomanga
