#include "suwayomi_client.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSslError>
#include <QUrl>

#include <algorithm>

namespace duomanga {

SuwayomiClient::SuwayomiClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {
    connect(m_nam, &QNetworkAccessManager::sslErrors, this,
            [this](QNetworkReply *reply, const QList<QSslError> &) {
                if (reply && m_allowSelfSignedSsl)
                    reply->ignoreSslErrors();
            });
}

QString SuwayomiClient::normalizeUrl(const QString &raw) {
    QString s = raw.trimmed();
    if (s.isEmpty())
        return {};
    if (!s.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !s.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        s.prepend(QStringLiteral("http://"));
    }
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    if (s.endsWith(QLatin1String("/api/graphql"), Qt::CaseInsensitive))
        s.chop(QStringLiteral("/api/graphql").size());
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

void SuwayomiClient::setProfile(const MangaLibraryProfile &profile) {
    m_profile = profile;
    m_serverUrl = normalizeUrl(profile.serverUrl);
    if (profile.allowSelfSignedSsl)
        m_allowSelfSignedSsl = true;
}

void SuwayomiClient::setAllowSelfSignedSsl(bool allow) {
    m_allowSelfSignedSsl = allow;
}

QMap<QString, QString> SuwayomiClient::authHeaders() const {
    QMap<QString, QString> out;
    if (!m_profile.username.trimmed().isEmpty() || !m_profile.password.isEmpty()) {
        const QByteArray creds = (m_profile.username.trimmed() + QLatin1Char(':') + m_profile.password).toUtf8();
        out.insert(QStringLiteral("Authorization"), QStringLiteral("Basic ") + QString::fromLatin1(creds.toBase64()));
    }
    return out;
}

QString SuwayomiClient::resolveAssetUrl(const QString &raw) const {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return {};
    if (trimmed.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
        trimmed.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        return trimmed;
    }
    if (m_serverUrl.isEmpty())
        return trimmed;
    if (trimmed.startsWith(QLatin1Char('/')))
        return m_serverUrl + trimmed;
    return m_serverUrl + QLatin1Char('/') + trimmed;
}

QNetworkRequest SuwayomiClient::makeGraphqlRequest(const QString &baseUrl,
                                                   const QString &username,
                                                   const QString &password) const {
    QNetworkRequest req{QUrl(baseUrl + QStringLiteral("/api/graphql"))};
    req.setTransferTimeout(20000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", "application/json");
    if (!username.trimmed().isEmpty() || !password.isEmpty()) {
        const QByteArray creds = (username.trimmed() + QLatin1Char(':') + password).toUtf8();
        req.setRawHeader("Authorization", QByteArrayLiteral("Basic ") + creds.toBase64());
    }
    return req;
}

void SuwayomiClient::postGraphql(const QString &query,
                                 const QJsonObject &variables,
                                 std::function<void(bool, const QJsonObject &, const QString &)> cb,
                                 const QString &overrideBaseUrl,
                                 const QString &overrideUser,
                                 const QString &overridePass) {
    const QString base = overrideBaseUrl.isEmpty() ? m_serverUrl : normalizeUrl(overrideBaseUrl);
    if (base.isEmpty()) {
        cb(false, {}, QStringLiteral("Suwayomi server URL is empty"));
        return;
    }
    const QString user = overrideBaseUrl.isEmpty() ? m_profile.username : overrideUser;
    const QString pass = overrideBaseUrl.isEmpty() ? m_profile.password : overridePass;

    QJsonObject payload;
    payload.insert(QStringLiteral("query"), query);
    if (!variables.isEmpty())
        payload.insert(QStringLiteral("variables"), variables);

    QNetworkReply *reply = m_nam->post(makeGraphqlRequest(base, user, pass),
                                       QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, cb = std::move(cb)]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();

        if (netErr != QNetworkReply::NoError || code >= 400) {
            QString msg = (code > 0) ? QStringLiteral("HTTP %1: %2").arg(code).arg(errStr) : errStr;
            const QJsonObject errObj = QJsonDocument::fromJson(body).object();
            const QJsonArray errs = errObj.value(QStringLiteral("errors")).toArray();
            if (!errs.isEmpty())
                msg = errs.first().toObject().value(QStringLiteral("message")).toString(msg);
            cb(false, {}, msg);
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            cb(false, {}, QStringLiteral("Invalid GraphQL JSON response from Suwayomi"));
            return;
        }
        const QJsonObject root = doc.object();
        const QJsonArray errors = root.value(QStringLiteral("errors")).toArray();
        if (!errors.isEmpty() && root.value(QStringLiteral("data")).isNull()) {
            const QString msg = errors.first().toObject().value(QStringLiteral("message")).toString(
                QStringLiteral("GraphQL query failed"));
            cb(false, {}, msg);
            return;
        }
        cb(true, root.value(QStringLiteral("data")).toObject(), {});
    });
}

MangaExtensionMeta SuwayomiClient::parseExtensionObject(const QJsonObject &o) const {
    MangaExtensionMeta e;
    e.id = o.value(QStringLiteral("pkgName")).toString();
    e.name = o.value(QStringLiteral("name")).toString(e.id);
    e.lang = o.value(QStringLiteral("lang")).toString();
    e.version = o.value(QStringLiteral("versionName")).toString();
    e.iconUrl = resolveAssetUrl(o.value(QStringLiteral("iconUrl")).toString());
    e.repoUrl = o.value(QStringLiteral("repo")).toString();
    e.installed = o.value(QStringLiteral("isInstalled")).toBool();
    e.hasUpdate = o.value(QStringLiteral("hasUpdate")).toBool();
    e.isNsfw = o.value(QStringLiteral("isNsfw")).toBool();
    e.isSuwayomi = true;
    return e;
}

KavitaSeries SuwayomiClient::parseMangaObject(const QJsonObject &o) const {
    KavitaSeries s;
    s.externalBackend = QStringLiteral("suwayomi");
    s.externalLibraryId = m_profile.id;
    s.suwayomiMangaId = o.value(QStringLiteral("id")).toInt();
    s.id = s.suwayomiMangaId;
    s.name = o.value(QStringLiteral("title")).toString();
    s.coverUrl = resolveAssetUrl(o.value(QStringLiteral("thumbnailUrl")).toString());
    s.author = o.value(QStringLiteral("author")).toString();
    s.summary = o.value(QStringLiteral("description")).toString();
    s.status = o.value(QStringLiteral("status")).toString();
    s.externalSourceId = o.value(QStringLiteral("sourceId")).toVariant().toString();
    if (o.value(QStringLiteral("source")).isObject()) {
        const QJsonObject src = o.value(QStringLiteral("source")).toObject();
        if (s.externalSourceId.isEmpty())
            s.externalSourceId = src.value(QStringLiteral("id")).toVariant().toString();
        s.externalSourceName = src.value(QStringLiteral("displayName")).toString(src.value(QStringLiteral("name")).toString());
    }
    s.inLibrary = o.value(QStringLiteral("inLibrary")).toBool();
    s.unreadCount = o.value(QStringLiteral("unreadCount")).toInt();
    QStringList genreList;
    for (const QJsonValue &gv : o.value(QStringLiteral("genre")).toArray())
        genreList.append(gv.toString());
    s.genres = genreList.join(QStringLiteral(", "));
    return s;
}

void SuwayomiClient::pingServer(const QString &rawUrl, const QString &username, const QString &password) {
    const QString norm = normalizeUrl(rawUrl);
    if (norm.isEmpty()) {
        Q_EMIT serverPinged(false, {}, QStringLiteral("Server URL is empty"));
        return;
    }
    const QString q = QStringLiteral("query { aboutServer { name version } }");
    postGraphql(
        q, {},
        [this, norm](bool ok, const QJsonObject &data, const QString &err) {
            if (!ok) {
                Q_EMIT serverPinged(false, norm, err);
                return;
            }
            const QJsonObject about = data.value(QStringLiteral("aboutServer")).toObject();
            const QString name = about.value(QStringLiteral("name")).toString(QStringLiteral("Suwayomi-Server"));
            const QString ver = about.value(QStringLiteral("version")).toString();
            const QString msg = ver.isEmpty() ? (name + QStringLiteral(" reachable"))
                                              : QStringLiteral("%1 %2 reachable").arg(name, ver);
            Q_EMIT serverPinged(true, norm, msg);
        },
        norm, username, password);
}

void SuwayomiClient::fetchExtensionRepos() {
    const QString q = QStringLiteral("query { settings { extensionRepos } }");
    postGraphql(q, {}, [this](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT extensionReposLoaded(false, {}, err);
            return;
        }
        QStringList repos;
        for (const QJsonValue &v : data.value(QStringLiteral("settings")).toObject().value(QStringLiteral("extensionRepos")).toArray()) {
            const QString r = v.toString().trimmed();
            if (!r.isEmpty())
                repos.append(r);
        }
        Q_EMIT extensionReposLoaded(true, repos, {});
    });
}

void SuwayomiClient::saveExtensionRepos(const QStringList &repos) {
    const QString q = QStringLiteral(
        "mutation SetRepos($repos: [String!]!) {"
        "  setSettings(input: { settings: { extensionRepos: $repos } }) {"
        "    settings { extensionRepos }"
        "  }"
        "}");
    QJsonArray arr;
    for (const QString &r : repos) {
        if (!r.trimmed().isEmpty())
            arr.append(r.trimmed());
    }
    QJsonObject vars;
    vars.insert(QStringLiteral("repos"), arr);
    postGraphql(q, vars, [this](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT extensionReposSaved(false, {}, err);
            return;
        }
        QStringList saved;
        const QJsonArray outArr = data.value(QStringLiteral("setSettings"))
                                      .toObject()
                                      .value(QStringLiteral("settings"))
                                      .toObject()
                                      .value(QStringLiteral("extensionRepos"))
                                      .toArray();
        for (const QJsonValue &v : outArr)
            saved.append(v.toString());
        Q_EMIT extensionReposSaved(true, saved, {});
    });
}

void SuwayomiClient::fetchExtensions() {
    const QString q = QStringLiteral(
        "mutation { fetchExtensions(input: {}) {"
        "  extensions { pkgName name lang versionName iconUrl isInstalled hasUpdate isNsfw repo }"
        "} }");
    postGraphql(q, {}, [this](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT extensionsLoaded(false, {}, err);
            return;
        }
        QVector<MangaExtensionMeta> out;
        const QJsonArray arr = data.value(QStringLiteral("fetchExtensions"))
                                   .toObject()
                                   .value(QStringLiteral("extensions"))
                                   .toArray();
        out.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            MangaExtensionMeta e = parseExtensionObject(v.toObject());
            if (!e.id.isEmpty())
                out.append(e);
        }
        std::sort(out.begin(), out.end(), [](const MangaExtensionMeta &a, const MangaExtensionMeta &b) {
            if (a.installed != b.installed)
                return a.installed > b.installed;
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        Q_EMIT extensionsLoaded(true, out, {});
    });
}

void SuwayomiClient::updateExtension(const QString &pkgName, bool install, bool update, bool uninstall) {
    const QString q = QStringLiteral(
        "mutation UpdateExt($id: String!, $install: Boolean, $update: Boolean, $uninstall: Boolean) {"
        "  updateExtension(input: { id: $id, patch: { install: $install, update: $update, uninstall: $uninstall } }) {"
        "    extension { pkgName name lang versionName iconUrl isInstalled hasUpdate isNsfw repo }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), pkgName);
    if (install)
        vars.insert(QStringLiteral("install"), true);
    if (update)
        vars.insert(QStringLiteral("update"), true);
    if (uninstall)
        vars.insert(QStringLiteral("uninstall"), true);
    postGraphql(q, vars, [this, pkgName](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            MangaExtensionMeta fallback;
            fallback.id = pkgName;
            fallback.isSuwayomi = true;
            Q_EMIT extensionUpdated(false, fallback, err);
            return;
        }
        const QJsonObject eo = data.value(QStringLiteral("updateExtension"))
                                   .toObject()
                                   .value(QStringLiteral("extension"))
                                   .toObject();
        Q_EMIT extensionUpdated(true, parseExtensionObject(eo), {});
    });
}

void SuwayomiClient::fetchSources() {
    const QString q = QStringLiteral(
        "query { sources { nodes { id name displayName lang iconUrl supportsLatest } } }");
    postGraphql(q, {}, [this](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT sourcesLoaded(false, {}, err);
            return;
        }
        QVector<MangaSourceMeta> out;
        const QJsonArray arr = data.value(QStringLiteral("sources"))
                                   .toObject()
                                   .value(QStringLiteral("nodes"))
                                   .toArray();
        out.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            MangaSourceMeta s;
            s.id = o.value(QStringLiteral("id")).toVariant().toString();
            s.name = o.value(QStringLiteral("displayName")).toString(o.value(QStringLiteral("name")).toString());
            s.lang = o.value(QStringLiteral("lang")).toString();
            s.iconUrl = resolveAssetUrl(o.value(QStringLiteral("iconUrl")).toString());
            s.supportsLatest = o.value(QStringLiteral("supportsLatest")).toBool(true);
            s.isSuwayomi = true;
            if (!s.id.isEmpty())
                out.append(s);
        }
        std::sort(out.begin(), out.end(), [](const MangaSourceMeta &a, const MangaSourceMeta &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        Q_EMIT sourcesLoaded(true, out, {});
    });
}

void SuwayomiClient::fetchSourceManga(const QString &sourceId, const QString &mode, int page, const QString &query) {
    const QString m = mode.toUpper();
    const QString typeEnum = (m == QLatin1String("LATEST"))
                                 ? QStringLiteral("LATEST")
                                 : ((m == QLatin1String("SEARCH")) ? QStringLiteral("SEARCH") : QStringLiteral("POPULAR"));
    const QString q = QStringLiteral(
        "mutation FetchSource($source: LongString!, $type: FetchSourceMangaType!, $page: Int!, $query: String) {"
        "  fetchSourceManga(input: { source: $source, type: $type, page: $page, query: $query }) {"
        "    hasNextPage"
        "    mangas { id title thumbnailUrl inLibrary sourceId }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("source"), sourceId);
    vars.insert(QStringLiteral("type"), typeEnum);
    vars.insert(QStringLiteral("page"), std::max(1, page));
    if (typeEnum == QLatin1String("SEARCH"))
        vars.insert(QStringLiteral("query"), query);

    postGraphql(q, vars, [this, sourceId, typeEnum, page](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT sourceMangaLoaded(sourceId, typeEnum, page, false, {}, false, err);
            return;
        }
        const QJsonObject box = data.value(QStringLiteral("fetchSourceManga")).toObject();
        const bool hasNext = box.value(QStringLiteral("hasNextPage")).toBool(false);
        QVector<KavitaSeries> out;
        for (const QJsonValue &v : box.value(QStringLiteral("mangas")).toArray()) {
            KavitaSeries s = parseMangaObject(v.toObject());
            if (s.externalSourceId.isEmpty())
                s.externalSourceId = sourceId;
            if (s.suwayomiMangaId > 0)
                out.append(s);
        }
        Q_EMIT sourceMangaLoaded(sourceId, typeEnum, page, true, out, hasNext, {});
    });
}

void SuwayomiClient::fetchLibraryMangas() {
    const QString q = QStringLiteral(
        "query { mangas(condition: { inLibrary: true }) {"
        "  nodes { id title thumbnailUrl author status description genre unreadCount sourceId inLibrary }"
        "} }");
    postGraphql(q, {}, [this](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT libraryMangasLoaded(false, {}, err);
            return;
        }
        QVector<KavitaSeries> out;
        const QJsonArray arr = data.value(QStringLiteral("mangas"))
                                   .toObject()
                                   .value(QStringLiteral("nodes"))
                                   .toArray();
        for (const QJsonValue &v : arr) {
            KavitaSeries s = parseMangaObject(v.toObject());
            if (s.suwayomiMangaId > 0)
                out.append(s);
        }
        Q_EMIT libraryMangasLoaded(true, out, {});
    });
}

void SuwayomiClient::fetchMangaDetailAndChapters(int mangaId) {
    if (mangaId <= 0) {
        Q_EMIT mangaDetailLoaded(mangaId, false, {}, {}, QStringLiteral("Invalid manga ID"));
        return;
    }
    const QString q = QStringLiteral(
        "mutation FetchManga($id: Int!) {"
        "  fetchManga(input: { id: $id }) {"
        "    manga { id title thumbnailUrl author status description genre inLibrary sourceId }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), mangaId);
    postGraphql(q, vars, [this, mangaId](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT mangaDetailLoaded(mangaId, false, {}, {}, err);
            return;
        }
        const KavitaSeries series = parseMangaObject(data.value(QStringLiteral("fetchManga"))
                                                         .toObject()
                                                         .value(QStringLiteral("manga"))
                                                         .toObject());
        fetchChaptersForManga(mangaId, series);
    });
}

void SuwayomiClient::fetchChaptersForManga(int mangaId, const KavitaSeries &series) {
    const QString q = QStringLiteral(
        "mutation FetchChapters($id: Int!) {"
        "  fetchChapters(input: { mangaId: $id }) {"
        "    chapters { id name chapterNumber pageCount isRead lastPageRead sourceOrder }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), mangaId);
    postGraphql(q, vars, [this, mangaId, series](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT mangaDetailLoaded(mangaId, false, series, {}, err);
            return;
        }
        struct Row {
            KavitaChapter ch;
            int sourceOrder = 0;
            double chNum = 0.0;
        };
        QVector<Row> rows;
        const QMap<QString, QString> hdrs = authHeaders();
        const QJsonArray arr = data.value(QStringLiteral("fetchChapters"))
                                   .toObject()
                                   .value(QStringLiteral("chapters"))
                                   .toArray();
        rows.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            Row r;
            r.ch.externalBackend = QStringLiteral("suwayomi");
            r.ch.externalLibraryId = m_profile.id;
            r.ch.externalSourceId = series.externalSourceId;
            r.ch.suwayomiChapterId = o.value(QStringLiteral("id")).toInt();
            r.ch.id = r.ch.suwayomiChapterId;
            r.ch.seriesId = mangaId;
            r.ch.seriesTitle = series.displayTitle();
            r.ch.title = o.value(QStringLiteral("name")).toString();
            r.chNum = o.value(QStringLiteral("chapterNumber")).toDouble(-1.0);
            if (r.chNum >= 0.0)
                r.ch.number = QString::number(r.chNum, 'g', 6);
            r.ch.pages = o.value(QStringLiteral("pageCount")).toInt();
            r.ch.pagesRead = o.value(QStringLiteral("isRead")).toBool()
                                 ? std::max(1, r.ch.pages)
                                 : o.value(QStringLiteral("lastPageRead")).toInt();
            r.ch.coverUrl = series.coverUrl;
            r.ch.pageHeaders = hdrs;
            r.ch.offlineKey = r.ch.uniqueKey();
            r.sourceOrder = o.value(QStringLiteral("sourceOrder")).toInt(rows.size());
            if (r.ch.suwayomiChapterId > 0)
                rows.append(r);
        }
        // Sort ascending (Ch. 1 -> Ch. 2 -> ...) for natural continuous multi-chapter reading
        std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
            if (a.sourceOrder != b.sourceOrder)
                return a.sourceOrder < b.sourceOrder;
            return a.chNum < b.chNum;
        });
        QVector<KavitaChapter> chapters;
        chapters.reserve(rows.size());
        for (const auto &r : rows)
            chapters.append(r.ch);
        Q_EMIT mangaDetailLoaded(mangaId, true, series, chapters, {});
    });
}

void SuwayomiClient::fetchMangaDetailForProbe(int mangaId, const QString &probeKey) {
    if (mangaId <= 0) {
        Q_EMIT mangaDetailProbed(probeKey, mangaId, false, 0, QStringLiteral("Invalid manga ID"));
        return;
    }
    const QString q = QStringLiteral(
        "mutation FetchChaptersProbe($id: Int!) {"
        "  fetchChapters(input: { mangaId: $id }) {"
        "    chapters { id }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), mangaId);
    postGraphql(q, vars, [this, mangaId, probeKey](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT mangaDetailProbed(probeKey, mangaId, false, 0,
                                     err.isEmpty() ? QStringLiteral("Probe failed") : err);
            return;
        }
        const QJsonArray arr = data.value(QStringLiteral("fetchChapters"))
                                   .toObject()
                                   .value(QStringLiteral("chapters"))
                                   .toArray();
        int validCount = 0;
        for (const QJsonValue &v : arr) {
            if (v.toObject().value(QStringLiteral("id")).toInt() > 0)
                ++validCount;
        }
        if (validCount <= 0) {
            Q_EMIT mangaDetailProbed(probeKey, mangaId, false, 0, QStringLiteral("No chapters"));
        } else {
            Q_EMIT mangaDetailProbed(probeKey, mangaId, true, validCount,
                                     QStringLiteral("%1 ch readable").arg(validCount));
        }
    });
}

void SuwayomiClient::setMangaInLibrary(int mangaId, bool inLibrary) {
    const QString q = QStringLiteral(
        "mutation UpdateManga($id: Int!, $inLib: Boolean!) {"
        "  updateManga(input: { id: $id, patch: { inLibrary: $inLib } }) {"
        "    manga { id inLibrary }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), mangaId);
    vars.insert(QStringLiteral("inLib"), inLibrary);
    postGraphql(q, vars, [this, mangaId, inLibrary](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT mangaLibraryToggled(mangaId, false, inLibrary, err);
            return;
        }
        const bool nowIn = data.value(QStringLiteral("updateManga"))
                               .toObject()
                               .value(QStringLiteral("manga"))
                               .toObject()
                               .value(QStringLiteral("inLibrary"))
                               .toBool(inLibrary);
        Q_EMIT mangaLibraryToggled(mangaId, true, nowIn, {});
    });
}

void SuwayomiClient::fetchChapterPages(int chapterId, const QString &requestTag) {
    const QString q = QStringLiteral(
        "mutation FetchPages($id: Int!) {"
        "  fetchChapterPages(input: { chapterId: $id }) { pages }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), chapterId);
    postGraphql(q, vars, [this, chapterId, requestTag](bool ok, const QJsonObject &data, const QString &err) {
        if (!ok) {
            Q_EMIT chapterPagesLoaded(chapterId, requestTag, false, {}, err);
            return;
        }
        QStringList urls;
        const QJsonArray arr = data.value(QStringLiteral("fetchChapterPages"))
                                   .toObject()
                                   .value(QStringLiteral("pages"))
                                   .toArray();
        urls.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QString resolved = resolveAssetUrl(v.toString());
            if (!resolved.isEmpty())
                urls.append(resolved);
        }
        Q_EMIT chapterPagesLoaded(chapterId, requestTag, !urls.isEmpty(), urls,
                                  urls.isEmpty() ? QStringLiteral("No pages returned for chapter") : QString());
    });
}

void SuwayomiClient::saveChapterProgress(int chapterId, int lastPageRead, bool isRead) {
    if (chapterId <= 0 || m_serverUrl.isEmpty())
        return;
    const QString q = QStringLiteral(
        "mutation UpdateChapter($id: Int!, $page: Int!, $read: Boolean!) {"
        "  updateChapter(input: { id: $id, patch: { lastPageRead: $page, isRead: $read } }) {"
        "    chapter { id }"
        "  }"
        "}");
    QJsonObject vars;
    vars.insert(QStringLiteral("id"), chapterId);
    vars.insert(QStringLiteral("page"), std::max(0, lastPageRead));
    vars.insert(QStringLiteral("read"), isRead);
    postGraphql(q, vars, [](bool, const QJsonObject &, const QString &) {});
}

} // namespace duomanga
