#include "mangayomi_engine.h"
#include "duo_native_dom.h"
#include "kavita_config.h"
#include "mangayomi_shims.h"

extern "C" {
#include "quickjs.h"
}

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSslError>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <cstring>

namespace duomanga {

namespace {

constexpr const char *kDefaultUserAgent =
    "Mozilla/5.0 (Linux; Android 14; DuoManga) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Mobile Safari/537.36";

QString jsToQString(JSContext *ctx, JSValueConst val) {
    size_t len = 0;
    const char *cstr = JS_ToCStringLen(ctx, &len, val);
    if (!cstr)
        return {};
    QString out = QString::fromUtf8(cstr, static_cast<qsizetype>(len));
    JS_FreeCString(ctx, cstr);
    return out;
}

QString formatJsException(JSContext *ctx) {
    JSValue exc = JS_GetException(ctx);
    QString msg = jsToQString(ctx, exc);
    if (JS_IsError(exc)) {
        JSValue stack = JS_GetPropertyStr(ctx, exc, "stack");
        if (!JS_IsUndefined(stack) && !JS_IsNull(stack)) {
            const QString st = jsToQString(ctx, stack);
            if (!st.isEmpty() && !msg.contains(st))
                msg += QStringLiteral(" — ") + st.section(QLatin1Char('\n'), 0, 1).trimmed();
        }
        JS_FreeValue(ctx, stack);
    }
    JS_FreeValue(ctx, exc);
    return msg.isEmpty() ? QStringLiteral("JavaScript execution error") : msg;
}

QString resolveRelativeUrl(const QString &baseUrl, const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
        return {};
    if (trimmed.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
        trimmed.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        return trimmed;
    }
    const QUrl base(baseUrl);
    if (!base.isValid())
        return trimmed;
    return base.resolved(QUrl(trimmed)).toString();
}

double extractChapterNum(const QString &title) {
    static const QRegularExpression re(QStringLiteral("(?:ch(?:apter|\\.)?\\s*|#)(\\d+(?:\\.\\d+)?)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(title);
    if (m.hasMatch())
        return m.captured(1).toDouble();
    static const QRegularExpression anyNum(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    const auto m2 = anyNum.match(title);
    if (m2.hasMatch())
        return m2.captured(1).toDouble();
    return -1.0;
}

QString statusFromMangayomi(const QJsonValue &val) {
    if (val.isString())
        return val.toString();
    switch (val.toInt(-1)) {
    case 0: return QStringLiteral("Ongoing");
    case 1: return QStringLiteral("Completed");
    case 2: return QStringLiteral("Hiatus");
    case 3: return QStringLiteral("Cancelled");
    case 4: return QStringLiteral("Publishing Finished");
    default: return {};
    }
}

QString classifyProbeError(const QString &err) {
    const QString low = err.trimmed().toLower();
    if (low.isEmpty())
        return QStringLiteral("Unreadable");
    if (low.contains(QLatin1String("cloudflare")) || low.contains(QLatin1String("just a moment")))
        return QStringLiteral("Cloudflare");
    if (low.contains(QLatin1String("403")))
        return QStringLiteral("HTTP 403");
    if (low.contains(QLatin1String("404")))
        return QStringLiteral("HTTP 404");
    if (low.contains(QLatin1String("429")))
        return QStringLiteral("HTTP 429");
    if (low.contains(QLatin1String("502")) || low.contains(QLatin1String("503")) || low.contains(QLatin1String("504")))
        return QStringLiteral("Server 5xx");
    if (low.contains(QLatin1String("timeout")) || low.contains(QLatin1String("timed out")) ||
        low.contains(QLatin1String("operation canceled")))
        return QStringLiteral("Timeout");
    if (low.contains(QLatin1String("host")) && low.contains(QLatin1String("not found")))
        return QStringLiteral("DNS / Offline");
    if (low.contains(QLatin1String("ssl")) || low.contains(QLatin1String("tls")))
        return QStringLiteral("SSL error");
    const QString clean = err.trimmed().section(QLatin1Char('\n'), 0, 0).trimmed();
    return clean.size() > 48 ? (clean.left(45) + QStringLiteral("…")) : clean;
}

} // namespace

// ---------------------------------------------------------------------------
// Dedicated QuickJS-NG Worker Thread
// ---------------------------------------------------------------------------

class MangayomiWorker : public QObject {
    Q_OBJECT
public:
    explicit MangayomiWorker(QObject *parent = nullptr) : QObject(parent) {}
    ~MangayomiWorker() override {
        teardownVm();
    }

    void setAllowSelfSignedSslAtomic(bool allow) {
        m_allowSelfSignedSsl.store(allow, std::memory_order_relaxed);
    }

    quint64 nextProbeGeneration() {
        return m_probeGen.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    void cancelProbesAtomic() {
        m_probeGen.fetch_add(1, std::memory_order_relaxed);
    }

    QString performSyncHttpFetch(const QString &urlStr,
                                 const QString &method,
                                 const QString &headersJson,
                                 const QString &bodyStr) {
        ensureNetwork();
        QNetworkRequest req{QUrl(urlStr)};
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(20000);
        req.setRawHeader("User-Agent", kDefaultUserAgent);

        const QJsonObject hdrs = QJsonDocument::fromJson(headersJson.toUtf8()).object();
        for (auto it = hdrs.begin(); it != hdrs.end(); ++it)
            req.setRawHeader(it.key().toUtf8(), it.value().toString().toUtf8());

        QNetworkReply *reply = nullptr;
        const QByteArray payload = bodyStr.toUtf8();
        const QString m = method.toUpper();
        if (m == QLatin1String("POST"))
            reply = m_nam->post(req, payload);
        else if (m == QLatin1String("PUT"))
            reply = m_nam->put(req, payload);
        else if (m == QLatin1String("DELETE"))
            reply = m_nam->deleteResource(req);
        else if (m == QLatin1String("HEAD"))
            reply = m_nam->head(req);
        else
            reply = m_nam->get(req);

        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        timeout.setInterval(22000);
        QObject::connect(&timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        timeout.start();
        loop.exec();
        timeout.stop();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString statusText = reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);

        QJsonObject respHeaders;
        for (const auto &pair : reply->rawHeaderPairs())
            respHeaders.insert(QString::fromLatin1(pair.first).toLower(), QString::fromLatin1(pair.second));

        QJsonObject out;
        out.insert(QStringLiteral("ok"), okNet);
        out.insert(QStringLiteral("status"), status);
        out.insert(QStringLiteral("statusText"), statusText.isEmpty() ? reply->errorString() : statusText);
        out.insert(QStringLiteral("url"), reply->url().toString());
        out.insert(QStringLiteral("headers"), respHeaders);
        out.insert(QStringLiteral("body"), QString::fromUtf8(body));
        reply->deleteLater();
        return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
    }

    QString prefsGet(const QString &vmKey, const QString &key) {
        const QJsonObject obj = loadPrefsObj(vmKey);
        return obj.contains(key) ? obj.value(key).toString() : QString();
    }

    void prefsSet(const QString &vmKey, const QString &key, const QString &val) {
        QJsonObject obj = loadPrefsObj(vmKey);
        obj.insert(key, val);
        savePrefsObj(vmKey, obj);
    }

    void prefsDel(const QString &vmKey, const QString &key) {
        QJsonObject obj = loadPrefsObj(vmKey);
        obj.remove(key);
        savePrefsObj(vmKey, obj);
    }

public Q_SLOTS:
    void doFetchRepository(const QString &libraryId, const QString &repoUrl) {
        const QString rawJson = performSyncHttpFetch(repoUrl, QStringLiteral("GET"), QStringLiteral("{}"), {});
        const QJsonObject http = QJsonDocument::fromJson(rawJson.toUtf8()).object();
        if (!http.value(QStringLiteral("ok")).toBool()) {
            Q_EMIT repositoryLoaded(libraryId, repoUrl, false, {},
                                    QStringLiteral("HTTP %1: %2")
                                        .arg(http.value(QStringLiteral("status")).toInt())
                                        .arg(http.value(QStringLiteral("statusText")).toString()));
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(http.value(QStringLiteral("body")).toString().toUtf8());
        QJsonArray arr;
        if (doc.isArray())
            arr = doc.array();
        else if (doc.isObject() && doc.object().value(QStringLiteral("extensions")).isArray())
            arr = doc.object().value(QStringLiteral("extensions")).toArray();
        else if (doc.isObject() && doc.object().value(QStringLiteral("plugins")).isArray())
            arr = doc.object().value(QStringLiteral("plugins")).toArray();
        else {
            Q_EMIT repositoryLoaded(libraryId, repoUrl, false, {},
                                    QStringLiteral("Invalid Mangayomi index.json format (expected JSON array)"));
            return;
        }

        const QVector<MangaExtensionMeta> installed = KavitaConfigStore::loadInstalledJsPlugins(libraryId);
        QHash<QString, QString> installedVer;
        for (const auto &ip : installed)
            installedVer.insert(ip.id, ip.version);

        QVector<MangaExtensionMeta> out;
        out.reserve(arr.size());
        bool sawApkEntry = false;
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const QString rawCodeUrl = o.value(QStringLiteral("sourceCodeUrl")).toString(
                o.value(QStringLiteral("url")).toString());
            if (o.contains(QStringLiteral("apk")) || o.contains(QStringLiteral("pkg")) ||
                rawCodeUrl.endsWith(QLatin1String(".apk"), Qt::CaseInsensitive)) {
                sawApkEntry = true;
            }
            // Skip explicitly non-manga entries (Mangayomi itemType: 0=manga, 1=anime, 2=novel)
            if (o.contains(QStringLiteral("itemType")) && o.value(QStringLiteral("itemType")).toInt(0) != 0)
                continue;
            // Strict JavaScript-only filter (Mangayomi sourceCodeLanguage: 0=Dart, 1=JavaScript)
            const QJsonValue langVal = o.value(QStringLiteral("sourceCodeLanguage"));
            if (langVal.isDouble() && langVal.toInt(1) == 0)
                continue; // Dart source, not JavaScript
            if (langVal.isString()) {
                const QString srcLang = langVal.toString().trimmed().toLower();
                if (!srcLang.isEmpty() && srcLang != QLatin1String("javascript") &&
                    srcLang != QLatin1String("js") && srcLang != QLatin1String("1")) {
                    continue;
                }
            }
            if (rawCodeUrl.endsWith(QLatin1String(".dart"), Qt::CaseInsensitive))
                continue;

            MangaExtensionMeta e;
            e.id = o.value(QStringLiteral("id")).toVariant().toString().trimmed();
            e.name = o.value(QStringLiteral("name")).toString().trimmed();
            if (e.id.isEmpty())
                e.id = e.name.toLower().simplified().replace(QLatin1Char(' '), QLatin1Char('_'));
            e.lang = o.value(QStringLiteral("lang")).toString(QStringLiteral("en")).trimmed();
            e.version = o.value(QStringLiteral("version")).toString().trimmed();
            e.iconUrl = resolveRelativeUrl(repoUrl, o.value(QStringLiteral("iconUrl")).toString());
            e.sourceUrl = resolveRelativeUrl(repoUrl, rawCodeUrl);
            e.baseUrl = o.value(QStringLiteral("baseUrl")).toString().trimmed();
            e.repoUrl = repoUrl;
            e.isNsfw = o.value(QStringLiteral("isNsfw")).toBool();
            e.isSuwayomi = false;
            if (e.id.isEmpty() || e.sourceUrl.isEmpty())
                continue;
            if (e.name.isEmpty())
                e.name = e.id;
            if (installedVer.contains(e.id)) {
                e.installed = true;
                e.hasUpdate = (!e.version.isEmpty() && installedVer.value(e.id) != e.version);
                e.localPath = KavitaConfigStore::jsPluginFile(libraryId, e.id);
            }
            out.append(e);
        }
        if (out.isEmpty() && sawApkEntry) {
            Q_EMIT repositoryLoaded(
                libraryId, repoUrl, false, {},
                QStringLiteral("This looks like a Tachiyomi APK repository. Add a Suwayomi Server library to use APK repos, or paste a Mangayomi JS index.json URL here."));
            return;
        }
        std::sort(out.begin(), out.end(), [](const MangaExtensionMeta &a, const MangaExtensionMeta &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        Q_EMIT repositoryLoaded(libraryId, repoUrl, true, out, {});
    }

    void doInstallExtension(const QString &libraryId, const MangaExtensionMeta &meta) {
        if (meta.id.isEmpty() || meta.sourceUrl.isEmpty()) {
            Q_EMIT extensionInstalled(libraryId, false, meta, QStringLiteral("Invalid extension metadata"));
            return;
        }
        const QString rawJson = performSyncHttpFetch(meta.sourceUrl, QStringLiteral("GET"), QStringLiteral("{}"), {});
        const QJsonObject http = QJsonDocument::fromJson(rawJson.toUtf8()).object();
        if (!http.value(QStringLiteral("ok")).toBool()) {
            Q_EMIT extensionInstalled(libraryId, false, meta,
                                      QStringLiteral("Failed to download extension JS (HTTP %1)")
                                          .arg(http.value(QStringLiteral("status")).toInt()));
            return;
        }
        const QString jsCode = http.value(QStringLiteral("body")).toString();
        if (jsCode.trimmed().isEmpty()) {
            Q_EMIT extensionInstalled(libraryId, false, meta, QStringLiteral("Downloaded extension JS is empty"));
            return;
        }

        // Validate inside QuickJS-NG before saving to disk
        QString loadErr;
        if (!loadExtCodeIntoVm(libraryId, meta, jsCode, &loadErr)) {
            Q_EMIT extensionInstalled(libraryId, false, meta, QStringLiteral("Extension load failed: ") + loadErr);
            return;
        }

        const QString destPath = KavitaConfigStore::jsPluginFile(libraryId, meta.id);
        QSaveFile f(destPath);
        if (!f.open(QIODevice::WriteOnly)) {
            Q_EMIT extensionInstalled(libraryId, false, meta, QStringLiteral("Could not write extension file"));
            return;
        }
        const QByteArray bytes = jsCode.toUtf8();
        if (f.write(bytes) != bytes.size() || !f.commit()) {
            Q_EMIT extensionInstalled(libraryId, false, meta, QStringLiteral("Could not commit extension file"));
            return;
        }

        MangaExtensionMeta saved = meta;
        saved.installed = true;
        saved.hasUpdate = false;
        saved.localPath = destPath;
        saved.isSuwayomi = false;

        QVector<MangaExtensionMeta> all = KavitaConfigStore::loadInstalledJsPlugins(libraryId);
        bool updated = false;
        for (auto &it : all) {
            if (it.id == saved.id) {
                it = saved;
                updated = true;
                break;
            }
        }
        if (!updated)
            all.append(saved);
        KavitaConfigStore::saveInstalledJsPlugins(libraryId, all);
        Q_EMIT extensionInstalled(libraryId, true, saved, {});
    }

    void doUninstallExtension(const QString &libraryId, const QString &extId) {
        const QString vmKey = libraryId + QLatin1Char(':') + extId;
        if (m_loadedExts.contains(vmKey)) {
            unloadExtFromVm(vmKey);
            m_loadedExts.remove(vmKey);
        }
        QFile::remove(KavitaConfigStore::jsPluginFile(libraryId, extId));
        const QVector<MangaExtensionMeta> all = KavitaConfigStore::loadInstalledJsPlugins(libraryId);
        QVector<MangaExtensionMeta> next;
        for (const auto &it : all) {
            if (it.id != extId)
                next.append(it);
        }
        KavitaConfigStore::saveInstalledJsPlugins(libraryId, next);
        Q_EMIT extensionUninstalled(libraryId, extId);
    }

    void doFetchMangaList(const QString &libraryId,
                          const QString &extId,
                          const QString &mode,
                          int page,
                          const QString &query) {
        QString err;
        MangaExtensionMeta meta;
        const QString vmKey = ensureExtLoaded(libraryId, extId, &meta, &err);
        if (vmKey.isEmpty()) {
            Q_EMIT mangaListLoaded(libraryId, extId, mode, page, false, {}, false, err);
            return;
        }

        QString method = QStringLiteral("getPopular");
        QJsonArray args;
        const QString m = mode.toLower();
        if (m == QLatin1String("latest")) {
            method = QStringLiteral("getLatestUpdates");
            args.append(std::max(1, page));
        } else if (m == QLatin1String("search")) {
            method = QStringLiteral("search");
            args.append(query);
            args.append(std::max(1, page));
            args.append(QJsonArray{});
        } else {
            args.append(std::max(1, page));
        }

        const QString resJson = invokeExtMethod(vmKey, method, args, &err);
        if (!err.isEmpty()) {
            Q_EMIT mangaListLoaded(libraryId, extId, mode, page, false, {}, false, err);
            return;
        }

        bool hasNext = false;
        const QVector<KavitaSeries> list = parseMangaListJson(libraryId, meta, resJson, &hasNext);
        Q_EMIT mangaListLoaded(libraryId, extId, mode, page, true, list, hasNext, {});
    }

    void doGlobalBrowse(const QString &libraryId, int page, bool showLatest) {
        const QVector<MangaExtensionMeta> installed = KavitaConfigStore::loadInstalledJsPlugins(libraryId);
        const int effPage = std::max(1, page);
        const QString method = showLatest ? QStringLiteral("getLatestUpdates") : QStringLiteral("getPopular");
        int totalMangas = 0;
        int okSources = 0;
        int failedSources = 0;
        for (const auto &ext : installed) {
            QString err;
            MangaExtensionMeta meta;
            const QString vmKey = ensureExtLoaded(libraryId, ext.id, &meta, &err);
            if (vmKey.isEmpty()) {
                ++failedSources;
                continue;
            }
            QJsonArray args;
            args.append(effPage);
            const QString resJson = invokeExtMethod(vmKey, method, args, &err);
            if (!err.isEmpty()) {
                ++failedSources;
                continue;
            }
            bool hasNext = false;
            const QVector<KavitaSeries> mangas = parseMangaListJson(libraryId, meta, resJson, &hasNext);
            ++okSources;
            if (!mangas.isEmpty()) {
                totalMangas += mangas.size();
                Q_EMIT globalBrowseChunk(libraryId, meta.id, meta.name, effPage, showLatest, mangas);
            }
        }
        Q_EMIT globalBrowseFinished(libraryId, effPage, showLatest, totalMangas, okSources, failedSources);
    }

    void doGlobalSearch(const QString &libraryId, const QString &query) {
        const QVector<MangaExtensionMeta> installed = KavitaConfigStore::loadInstalledJsPlugins(libraryId);
        int total = 0;
        for (const auto &ext : installed) {
            QString err;
            MangaExtensionMeta meta;
            const QString vmKey = ensureExtLoaded(libraryId, ext.id, &meta, &err);
            if (vmKey.isEmpty())
                continue;
            QJsonArray args;
            args.append(query);
            args.append(1);
            args.append(QJsonArray{});
            const QString resJson = invokeExtMethod(vmKey, QStringLiteral("search"), args, &err);
            if (!err.isEmpty())
                continue;
            bool hasNext = false;
            const QVector<KavitaSeries> matches = parseMangaListJson(libraryId, meta, resJson, &hasNext);
            if (!matches.isEmpty()) {
                total += matches.size();
                Q_EMIT globalSearchChunk(libraryId, meta.id, meta.name, matches);
            }
        }
        Q_EMIT globalSearchFinished(libraryId, total);
    }

    void doFetchMangaDetail(const QString &libraryId,
                            const QString &extId,
                            const QString &mangaUrl) {
        QString err;
        MangaExtensionMeta meta;
        const QString vmKey = ensureExtLoaded(libraryId, extId, &meta, &err);
        if (vmKey.isEmpty()) {
            Q_EMIT mangaDetailLoaded(libraryId, extId, false, {}, {}, err);
            return;
        }
        QJsonArray args;
        args.append(mangaUrl);
        const QString resJson = invokeExtMethod(vmKey, QStringLiteral("getDetail"), args, &err);
        if (!err.isEmpty()) {
            Q_EMIT mangaDetailLoaded(libraryId, extId, false, {}, {}, err);
            return;
        }

        const QJsonObject o = QJsonDocument::fromJson(resJson.toUtf8()).object();
        KavitaSeries s;
        s.externalBackend = QStringLiteral("mangayomi_js");
        s.externalLibraryId = libraryId;
        s.externalSourceId = extId;
        s.externalSourceName = meta.name;
        s.externalUrl = resolveRelativeUrl(meta.baseUrl, o.value(QStringLiteral("link")).toString(mangaUrl));
        s.name = o.value(QStringLiteral("name")).toString(o.value(QStringLiteral("title")).toString());
        s.coverUrl = resolveRelativeUrl(meta.baseUrl, o.value(QStringLiteral("imageUrl")).toString(
                                                          o.value(QStringLiteral("cover")).toString()));
        s.author = o.value(QStringLiteral("author")).toString();
        s.summary = o.value(QStringLiteral("description")).toString(o.value(QStringLiteral("summary")).toString());
        s.status = statusFromMangayomi(o.value(QStringLiteral("status")));
        QStringList genres;
        for (const QJsonValue &gv : o.value(QStringLiteral("genre")).toArray())
            genres.append(gv.toString());
        s.genres = genres.join(QStringLiteral(", "));

        // Check saved library status & preserve user tags/favorites/reading metadata
        const QString sKey = s.externalUniqueKey();
        for (const auto &sv : KavitaConfigStore::loadSavedJsManga(libraryId)) {
            if (sv.externalUniqueKey() == sKey) {
                s.inLibrary = true;
                s.favorite = sv.favorite;
                s.tags = sv.tags;
                s.tagTimestamps = sv.tagTimestamps;
                s.lastReadEpochMs = sv.lastReadEpochMs;
                s.lastChapterIndex = sv.lastChapterIndex;
                s.lastPageRead = sv.lastPageRead;
                break;
            }
        }

        // Fetch optional extension headers
        QMap<QString, QString> defaultHdrs = fetchExtHeaders(vmKey, meta.baseUrl);

        QVector<KavitaChapter> chapters;
        const QJsonArray chArr = o.value(QStringLiteral("chapters")).toArray();
        chapters.reserve(chArr.size());
        for (const QJsonValue &cv : chArr) {
            const QJsonObject co = cv.toObject();
            KavitaChapter ch;
            ch.externalBackend = QStringLiteral("mangayomi_js");
            ch.externalLibraryId = libraryId;
            ch.externalSourceId = extId;
            ch.seriesTitle = s.displayTitle();
            ch.title = co.value(QStringLiteral("name")).toString();
            const double num = extractChapterNum(ch.title);
            if (num >= 0.0)
                ch.number = QString::number(num, 'g', 6);
            ch.externalChapterUrl = resolveRelativeUrl(meta.baseUrl, co.value(QStringLiteral("url")).toString());
            ch.coverUrl = s.coverUrl;
            ch.pageHeaders = defaultHdrs;
            ch.offlineKey = ch.uniqueKey();
            if (!ch.externalChapterUrl.isEmpty())
                chapters.append(ch);
        }

        // Normalize newest-first chapter lists to ascending (Ch. 1 -> Ch. 2 -> ...) for continuous scroll
        if (chapters.size() >= 2) {
            const double firstNum = extractChapterNum(chapters.first().title);
            const double lastNum = extractChapterNum(chapters.last().title);
            if (firstNum >= 0.0 && lastNum >= 0.0 && firstNum > lastNum) {
                std::reverse(chapters.begin(), chapters.end());
            }
        }

        s.totalChapters = chapters.size();
        Q_EMIT mangaDetailLoaded(libraryId, extId, true, s, chapters, {});
    }

    void doProbeDiscoverMangas(const QString &libraryId,
                               const QVector<KavitaSeries> &mangas,
                               quint64 probeGen) {
        const int total = mangas.size();
        int checked = 0;
        int brokenCount = 0;

        for (int i = 0; i < total; ++i) {
            if (m_probeGen.load(std::memory_order_relaxed) != probeGen) {
                Q_EMIT mangaHealthProbeFinished(checked, brokenCount, true);
                return;
            }
            const KavitaSeries &m = mangas.at(i);
            const QString key = KavitaConfigStore::readabilityKey(m);
            bool broken = false;
            QString reason;

            if (m.externalSourceId.trimmed().isEmpty() || m.externalUrl.trimmed().isEmpty()) {
                broken = true;
                reason = QStringLiteral("Invalid URL");
            } else {
                QString err;
                MangaExtensionMeta meta;
                const QString vmKey = ensureExtLoaded(libraryId, m.externalSourceId, &meta, &err);
                if (vmKey.isEmpty()) {
                    broken = true;
                    reason = classifyProbeError(err);
                } else {
                    QJsonArray args;
                    args.append(m.externalUrl);
                    const QString resJson = invokeExtMethod(vmKey, QStringLiteral("getDetail"), args, &err);
                    if (m_probeGen.load(std::memory_order_relaxed) != probeGen) {
                        Q_EMIT mangaHealthProbeFinished(checked, brokenCount, true);
                        return;
                    }
                    if (!err.isEmpty()) {
                        broken = true;
                        reason = classifyProbeError(err);
                    } else {
                        const QJsonObject o = QJsonDocument::fromJson(resJson.toUtf8()).object();
                        const QJsonArray chArr = o.value(QStringLiteral("chapters")).toArray();
                        int validChapters = 0;
                        for (const QJsonValue &cv : chArr) {
                            const QJsonObject co = cv.toObject();
                            const QString chUrl = co.value(QStringLiteral("url")).toString(
                                co.value(QStringLiteral("link")).toString()).trimmed();
                            if (!chUrl.isEmpty())
                                ++validChapters;
                        }
                        if (validChapters <= 0) {
                            broken = true;
                            reason = QStringLiteral("No chapters");
                        } else {
                            broken = false;
                            reason = QStringLiteral("%1 ch readable").arg(validChapters);
                        }
                    }
                }
            }

            ++checked;
            if (broken)
                ++brokenCount;
            Q_EMIT mangaHealthProbed(key, m.externalSourceId, m.externalUrl, broken, reason);
            Q_EMIT mangaHealthProbeProgress(checked, total, brokenCount);

            if (i + 1 < total && m_probeGen.load(std::memory_order_relaxed) == probeGen)
                QThread::msleep(50);
        }

        Q_EMIT mangaHealthProbeFinished(checked, brokenCount, false);
    }

    void doFetchChapterPages(const QString &libraryId,
                             const QString &extId,
                             const QString &chapterUrl,
                             const QString &requestTag) {
        QString err;
        MangaExtensionMeta meta;
        const QString vmKey = ensureExtLoaded(libraryId, extId, &meta, &err);
        if (vmKey.isEmpty()) {
            Q_EMIT chapterPagesLoaded(libraryId, extId, chapterUrl, requestTag, false, {}, {}, err);
            return;
        }
        QJsonArray args;
        args.append(chapterUrl);
        const QString resJson = invokeExtMethod(vmKey, QStringLiteral("getPageList"), args, &err);
        if (!err.isEmpty()) {
            Q_EMIT chapterPagesLoaded(libraryId, extId, chapterUrl, requestTag, false, {}, {}, err);
            return;
        }

        QMap<QString, QString> headers = fetchExtHeaders(vmKey, meta.baseUrl.isEmpty() ? chapterUrl : meta.baseUrl);
        QStringList urls;
        const QJsonArray arr = QJsonDocument::fromJson(resJson.toUtf8()).array();
        urls.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            if (v.isString()) {
                const QString u = resolveRelativeUrl(meta.baseUrl.isEmpty() ? chapterUrl : meta.baseUrl, v.toString());
                if (!u.isEmpty())
                    urls.append(u);
            } else if (v.isObject()) {
                const QJsonObject po = v.toObject();
                const QString u = resolveRelativeUrl(meta.baseUrl.isEmpty() ? chapterUrl : meta.baseUrl,
                                                     po.value(QStringLiteral("url")).toString());
                if (!u.isEmpty())
                    urls.append(u);
                const QJsonObject ph = po.value(QStringLiteral("headers")).toObject();
                for (auto it = ph.begin(); it != ph.end(); ++it)
                    headers.insert(it.key(), it.value().toString());
            }
        }
        Q_EMIT chapterPagesLoaded(libraryId, extId, chapterUrl, requestTag, !urls.isEmpty(), urls, headers,
                                  urls.isEmpty() ? QStringLiteral("Extension returned no page images") : QString());
    }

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
    void globalBrowseChunk(const QString &libraryId,
                           const QString &extId,
                           const QString &extName,
                           int page,
                           bool showLatest,
                           const QVector<duomanga::KavitaSeries> &mangas);
    void globalBrowseFinished(const QString &libraryId,
                              int page,
                              bool showLatest,
                              int totalMangas,
                              int okSources,
                              int failedSources);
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
    void mangaHealthProbed(const QString &mangaKey,
                           const QString &sourceId,
                           const QString &url,
                           bool broken,
                           const QString &reason);
    void mangaHealthProbeProgress(int doneCount, int totalCount, int brokenCount);
    void mangaHealthProbeFinished(int checkedCount, int brokenCount, bool cancelled);

private:
    QNetworkAccessManager *m_nam = nullptr;
    JSRuntime *m_rt = nullptr;
    JSContext *m_ctx = nullptr;
    QSet<QString> m_loadedExts;
    std::atomic<bool> m_allowSelfSignedSsl{false};
    std::atomic<quint64> m_probeGen{0};

    void ensureNetwork() {
        if (!m_nam) {
            m_nam = new QNetworkAccessManager(this);
            m_nam->setCookieJar(new QNetworkCookieJar(m_nam));
            connect(m_nam, &QNetworkAccessManager::sslErrors, this,
                    [this](QNetworkReply *reply, const QList<QSslError> &) {
                        if (reply && m_allowSelfSignedSsl.load(std::memory_order_relaxed))
                            reply->ignoreSslErrors();
                    });
        }
    }

    static QPair<QString, QString> splitVmKey(const QString &vmKey) {
        const int sep = vmKey.indexOf(QLatin1Char(':'));
        if (sep < 0)
            return {QStringLiteral("default"), vmKey};
        return {vmKey.left(sep), vmKey.mid(sep + 1)};
    }

    static QJsonObject loadPrefsObj(const QString &vmKey) {
        const auto [libId, extId] = splitVmKey(vmKey);
        QFile f(KavitaConfigStore::jsPluginPrefsFile(libId, extId));
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

    static void savePrefsObj(const QString &vmKey, const QJsonObject &obj) {
        const auto [libId, extId] = splitVmKey(vmKey);
        QSaveFile f(KavitaConfigStore::jsPluginPrefsFile(libId, extId));
        if (!f.open(QIODevice::WriteOnly))
            return;
        f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        f.commit();
    }

    static JSValue jsHttpFetch(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<MangayomiWorker *>(JS_GetContextOpaque(ctx));
        if (!self || argc < 1)
            return JS_NewString(ctx, "{\"ok\":false,\"status\":0,\"body\":\"\"}");
        const QString url = jsToQString(ctx, argv[0]);
        const QString method = (argc >= 2) ? jsToQString(ctx, argv[1]) : QStringLiteral("GET");
        const QString headersJson = (argc >= 3) ? jsToQString(ctx, argv[2]) : QStringLiteral("{}");
        const QString bodyStr = (argc >= 4) ? jsToQString(ctx, argv[3]) : QString();
        const QString res = self->performSyncHttpFetch(url, method, headersJson, bodyStr);
        const QByteArray utf8 = res.toUtf8();
        return JS_NewStringLen(ctx, utf8.constData(), static_cast<size_t>(utf8.size()));
    }

    static JSValue jsPrefsGet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<MangayomiWorker *>(JS_GetContextOpaque(ctx));
        if (!self || argc < 2)
            return JS_NULL;
        const QString val = self->prefsGet(jsToQString(ctx, argv[0]), jsToQString(ctx, argv[1]));
        if (val.isEmpty())
            return JS_NULL;
        const QByteArray u = val.toUtf8();
        return JS_NewStringLen(ctx, u.constData(), static_cast<size_t>(u.size()));
    }

    static JSValue jsPrefsSet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<MangayomiWorker *>(JS_GetContextOpaque(ctx));
        if (self && argc >= 3)
            self->prefsSet(jsToQString(ctx, argv[0]), jsToQString(ctx, argv[1]), jsToQString(ctx, argv[2]));
        return JS_UNDEFINED;
    }

    static JSValue jsPrefsDel(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<MangayomiWorker *>(JS_GetContextOpaque(ctx));
        if (self && argc >= 2)
            self->prefsDel(jsToQString(ctx, argv[0]), jsToQString(ctx, argv[1]));
        return JS_UNDEFINED;
    }

    bool ensureVm(QString *errOut) {
        if (m_ctx)
            return true;
        m_rt = JS_NewRuntime();
        if (!m_rt) {
            if (errOut) *errOut = QStringLiteral("Failed to initialize QuickJS runtime");
            return false;
        }
        JS_SetMemoryLimit(m_rt, 64 * 1024 * 1024); // 64 MiB safe sandbox ceiling
        JS_SetMaxStackSize(m_rt, 2 * 1024 * 1024);
        m_ctx = JS_NewContext(m_rt);
        if (!m_ctx) {
            teardownVm();
            if (errOut) *errOut = QStringLiteral("Failed to create QuickJS context");
            return false;
        }
        JS_SetContextOpaque(m_ctx, this);

        JSValue global = JS_GetGlobalObject(m_ctx);
        JS_SetPropertyStr(m_ctx, global, "__duoHttpFetch",
                          JS_NewCFunction(m_ctx, &MangayomiWorker::jsHttpFetch, "__duoHttpFetch", 4));
        JS_SetPropertyStr(m_ctx, global, "__duoPrefsGet",
                          JS_NewCFunction(m_ctx, &MangayomiWorker::jsPrefsGet, "__duoPrefsGet", 2));
        JS_SetPropertyStr(m_ctx, global, "__duoPrefsSet",
                          JS_NewCFunction(m_ctx, &MangayomiWorker::jsPrefsSet, "__duoPrefsSet", 3));
        JS_SetPropertyStr(m_ctx, global, "__duoPrefsDel",
                          JS_NewCFunction(m_ctx, &MangayomiWorker::jsPrefsDel, "__duoPrefsDel", 2));
        JS_FreeValue(m_ctx, global);

        // Register native C++20 HTML5 DOM + CSS selector engine into QuickJS-NG (automatic JS fallback if unavailable)
        duoshared::registerNativeDomToQuickJs(m_ctx);

        const char *shims = mangayomiRuntimeShimsJs();
        JSValue r = JS_Eval(m_ctx, shims, std::strlen(shims), "<mangayomi-shims>", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(r)) {
            if (errOut) *errOut = QStringLiteral("Mangayomi shims init failed: ") + formatJsException(m_ctx);
            JS_FreeValue(m_ctx, r);
            teardownVm();
            return false;
        }
        JS_FreeValue(m_ctx, r);
        return true;
    }

    void teardownVm() {
        m_loadedExts.clear();
        if (m_ctx) {
            JS_FreeContext(m_ctx);
            m_ctx = nullptr;
        }
        if (m_rt) {
            JS_FreeRuntime(m_rt);
            m_rt = nullptr;
        }
    }

    void pumpJobs() {
        JSContext *jobCtx = nullptr;
        int guard = 0;
        while (guard++ < 10000) {
            const int rc = JS_ExecutePendingJob(m_rt, &jobCtx);
            if (rc <= 0)
                break;
        }
    }

    bool loadExtCodeIntoVm(const QString &libraryId,
                           const MangaExtensionMeta &meta,
                           const QString &rawCode,
                           QString *errOut) {
        if (!ensureVm(errOut))
            return false;
        const QString vmKey = libraryId + QLatin1Char(':') + meta.id;

        QJsonObject srcMeta;
        srcMeta.insert(QStringLiteral("id"), meta.id);
        srcMeta.insert(QStringLiteral("name"), meta.name);
        srcMeta.insert(QStringLiteral("lang"), meta.lang);
        srcMeta.insert(QStringLiteral("baseUrl"), meta.baseUrl);
        srcMeta.insert(QStringLiteral("iconUrl"), meta.iconUrl);
        srcMeta.insert(QStringLiteral("isNsfw"), meta.isNsfw);

        const QByteArray kUtf8 = vmKey.toUtf8();
        const QByteArray cUtf8 = rawCode.toUtf8();
        const QByteArray mUtf8 = QJsonDocument(srcMeta).toJson(QJsonDocument::Compact);

        JSValue global = JS_GetGlobalObject(m_ctx);
        JSValue loadFn = JS_GetPropertyStr(m_ctx, global, "__duoLoadMangaExt");
        JSValue args[3] = {
            JS_NewStringLen(m_ctx, kUtf8.constData(), static_cast<size_t>(kUtf8.size())),
            JS_NewStringLen(m_ctx, cUtf8.constData(), static_cast<size_t>(cUtf8.size())),
            JS_NewStringLen(m_ctx, mUtf8.constData(), static_cast<size_t>(mUtf8.size()))
        };
        JSValue res = JS_Call(m_ctx, loadFn, global, 3, args);
        for (int i = 0; i < 3; ++i)
            JS_FreeValue(m_ctx, args[i]);
        JS_FreeValue(m_ctx, loadFn);
        JS_FreeValue(m_ctx, global);

        if (JS_IsException(res)) {
            if (errOut) *errOut = formatJsException(m_ctx);
            JS_FreeValue(m_ctx, res);
            return false;
        }
        JS_FreeValue(m_ctx, res);
        m_loadedExts.insert(vmKey);
        return true;
    }

    void unloadExtFromVm(const QString &vmKey) {
        if (!m_ctx)
            return;
        JSValue global = JS_GetGlobalObject(m_ctx);
        JSValue fn = JS_GetPropertyStr(m_ctx, global, "__duoUnloadMangaExt");
        const QByteArray k = vmKey.toUtf8();
        JSValue arg = JS_NewStringLen(m_ctx, k.constData(), static_cast<size_t>(k.size()));
        JSValue r = JS_Call(m_ctx, fn, global, 1, &arg);
        JS_FreeValue(m_ctx, arg);
        JS_FreeValue(m_ctx, r);
        JS_FreeValue(m_ctx, fn);
        JS_FreeValue(m_ctx, global);
    }

    QString ensureExtLoaded(const QString &libraryId,
                            const QString &extId,
                            MangaExtensionMeta *metaOut,
                            QString *errOut) {
        MangaExtensionMeta meta;
        meta.id = extId;
        meta.name = extId;
        for (const auto &e : KavitaConfigStore::loadInstalledJsPlugins(libraryId)) {
            if (e.id == extId) {
                meta = e;
                break;
            }
        }
        if (metaOut)
            *metaOut = meta;

        const QString vmKey = libraryId + QLatin1Char(':') + extId;
        if (m_loadedExts.contains(vmKey) && m_ctx)
            return vmKey;

        QFile f(KavitaConfigStore::jsPluginFile(libraryId, extId));
        if (!f.open(QIODevice::ReadOnly)) {
            if (errOut) *errOut = QStringLiteral("Extension '%1' is not installed").arg(extId);
            return {};
        }
        const QString code = QString::fromUtf8(f.readAll());
        if (!loadExtCodeIntoVm(libraryId, meta, code, errOut))
            return {};
        return vmKey;
    }

    QString invokeExtMethod(const QString &vmKey,
                            const QString &method,
                            const QJsonArray &argsArr,
                            QString *errOut) {
        if (!ensureVm(errOut))
            return {};
        JSValue global = JS_GetGlobalObject(m_ctx);
        JSValue fn = JS_GetPropertyStr(m_ctx, global, "__duoInvokeMangaExt");
        const QByteArray kUtf8 = vmKey.toUtf8();
        const QByteArray mUtf8 = method.toUtf8();
        const QByteArray aUtf8 = QJsonDocument(argsArr).toJson(QJsonDocument::Compact);

        JSValue args[3] = {
            JS_NewStringLen(m_ctx, kUtf8.constData(), static_cast<size_t>(kUtf8.size())),
            JS_NewStringLen(m_ctx, mUtf8.constData(), static_cast<size_t>(mUtf8.size())),
            JS_NewStringLen(m_ctx, aUtf8.constData(), static_cast<size_t>(aUtf8.size()))
        };
        JSValue r = JS_Call(m_ctx, fn, global, 3, args);
        for (int i = 0; i < 3; ++i)
            JS_FreeValue(m_ctx, args[i]);
        JS_FreeValue(m_ctx, fn);

        if (JS_IsException(r)) {
            if (errOut) *errOut = formatJsException(m_ctx);
            JS_FreeValue(m_ctx, r);
            JS_FreeValue(m_ctx, global);
            return {};
        }
        JS_FreeValue(m_ctx, r);

        pumpJobs();

        JSValue doneVal = JS_GetPropertyStr(m_ctx, global, "__duoPendingDone");
        const bool done = JS_ToBool(m_ctx, doneVal) != 0;
        JS_FreeValue(m_ctx, doneVal);

        JSValue errVal = JS_GetPropertyStr(m_ctx, global, "__duoPendingError");
        const QString jsErr = jsToQString(m_ctx, errVal);
        JS_FreeValue(m_ctx, errVal);

        JSValue resVal = JS_GetPropertyStr(m_ctx, global, "__duoPendingResult");
        const QString jsRes = jsToQString(m_ctx, resVal);
        JS_FreeValue(m_ctx, resVal);
        JS_FreeValue(m_ctx, global);

        if (!done) {
            if (errOut) *errOut = QStringLiteral("Extension method '%1' did not settle").arg(method);
            return {};
        }
        if (!jsErr.isEmpty()) {
            if (errOut) *errOut = jsErr;
            return {};
        }
        return jsRes;
    }

    QMap<QString, QString> fetchExtHeaders(const QString &vmKey, const QString &url) {
        QMap<QString, QString> out;
        QString ignoredErr;
        QJsonArray args;
        args.append(url);
        const QString raw = invokeExtMethod(vmKey, QStringLiteral("getHeaders"), args, &ignoredErr);
        const QJsonObject obj = QJsonDocument::fromJson(raw.toUtf8()).object();
        for (auto it = obj.begin(); it != obj.end(); ++it)
            out.insert(it.key(), it.value().toString());
        return out;
    }

    QVector<KavitaSeries> parseMangaListJson(const QString &libraryId,
                                             const MangaExtensionMeta &meta,
                                             const QString &rawJson,
                                             bool *hasNextOut) const {
        QVector<KavitaSeries> out;
        const QJsonDocument doc = QJsonDocument::fromJson(rawJson.toUtf8());
        QJsonArray arr;
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            if (hasNextOut)
                *hasNextOut = o.value(QStringLiteral("hasNextPage")).toBool(false);
            arr = o.value(QStringLiteral("list")).toArray();
        } else if (doc.isArray()) {
            arr = doc.array();
            if (hasNextOut)
                *hasNextOut = false;
        }
        out.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            KavitaSeries s;
            s.externalBackend = QStringLiteral("mangayomi_js");
            s.externalLibraryId = libraryId;
            s.externalSourceId = meta.id;
            s.externalSourceName = meta.name;
            s.name = o.value(QStringLiteral("name")).toString(o.value(QStringLiteral("title")).toString());
            s.externalUrl = resolveRelativeUrl(meta.baseUrl, o.value(QStringLiteral("link")).toString(
                                                                 o.value(QStringLiteral("url")).toString()));
            s.coverUrl = resolveRelativeUrl(meta.baseUrl, o.value(QStringLiteral("imageUrl")).toString(
                                                              o.value(QStringLiteral("cover")).toString()));
            if (!s.name.isEmpty() && !s.externalUrl.isEmpty())
                out.append(s);
        }
        return out;
    }
};

// ---------------------------------------------------------------------------
// MangayomiEngine public thread-safe facade
// ---------------------------------------------------------------------------

MangayomiEngine::MangayomiEngine(QObject *parent)
    : QObject(parent),
      m_worker(new MangayomiWorker()) {
    qRegisterMetaType<duomanga::MangaExtensionMeta>("duomanga::MangaExtensionMeta");
    qRegisterMetaType<QVector<duomanga::MangaExtensionMeta>>("QVector<duomanga::MangaExtensionMeta>");
    qRegisterMetaType<duomanga::KavitaSeries>("duomanga::KavitaSeries");
    qRegisterMetaType<QVector<duomanga::KavitaSeries>>("QVector<duomanga::KavitaSeries>");
    qRegisterMetaType<duomanga::KavitaChapter>("duomanga::KavitaChapter");
    qRegisterMetaType<QVector<duomanga::KavitaChapter>>("QVector<duomanga::KavitaChapter>");
    qRegisterMetaType<QMap<QString, QString>>("QMap<QString,QString>");

    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);

    connect(m_worker, &MangayomiWorker::repositoryLoaded, this, &MangayomiEngine::repositoryLoaded);
    connect(m_worker, &MangayomiWorker::extensionInstalled, this, &MangayomiEngine::extensionInstalled);
    connect(m_worker, &MangayomiWorker::extensionUninstalled, this, &MangayomiEngine::extensionUninstalled);
    connect(m_worker, &MangayomiWorker::mangaListLoaded, this, &MangayomiEngine::mangaListLoaded);
    connect(m_worker, &MangayomiWorker::globalBrowseChunk, this, &MangayomiEngine::globalBrowseChunk);
    connect(m_worker, &MangayomiWorker::globalBrowseFinished, this, &MangayomiEngine::globalBrowseFinished);
    connect(m_worker, &MangayomiWorker::globalSearchChunk, this, &MangayomiEngine::globalSearchChunk);
    connect(m_worker, &MangayomiWorker::globalSearchFinished, this, &MangayomiEngine::globalSearchFinished);
    connect(m_worker, &MangayomiWorker::mangaDetailLoaded, this, &MangayomiEngine::mangaDetailLoaded);
    connect(m_worker, &MangayomiWorker::chapterPagesLoaded, this, &MangayomiEngine::chapterPagesLoaded);
    connect(m_worker, &MangayomiWorker::mangaHealthProbed, this, &MangayomiEngine::mangaHealthProbed);
    connect(m_worker, &MangayomiWorker::mangaHealthProbeProgress, this, &MangayomiEngine::mangaHealthProbeProgress);
    connect(m_worker, &MangayomiWorker::mangaHealthProbeFinished, this, &MangayomiEngine::mangaHealthProbeFinished);

    m_thread.setObjectName(QStringLiteral("DuoMangaJsWorker"));
    m_thread.start();
}

MangayomiEngine::~MangayomiEngine() {
    if (m_worker)
        m_worker->cancelProbesAtomic();
    m_thread.quit();
    m_thread.wait(5000);
}

void MangayomiEngine::setAllowSelfSignedSsl(bool allow) {
    if (m_worker)
        m_worker->setAllowSelfSignedSslAtomic(allow);
}

void MangayomiEngine::fetchRepository(const QString &libraryId, const QString &repoUrl) {
    QMetaObject::invokeMethod(m_worker, "doFetchRepository", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, repoUrl));
}

void MangayomiEngine::installExtension(const QString &libraryId, const MangaExtensionMeta &meta) {
    QMetaObject::invokeMethod(m_worker, "doInstallExtension", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(duomanga::MangaExtensionMeta, meta));
}

void MangayomiEngine::uninstallExtension(const QString &libraryId, const QString &extId) {
    QMetaObject::invokeMethod(m_worker, "doUninstallExtension", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, extId));
}

void MangayomiEngine::fetchMangaList(const QString &libraryId,
                                     const QString &extId,
                                     const QString &mode,
                                     int page,
                                     const QString &query) {
    QMetaObject::invokeMethod(m_worker, "doFetchMangaList", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, extId),
                              Q_ARG(QString, mode), Q_ARG(int, page), Q_ARG(QString, query));
}

void MangayomiEngine::globalBrowse(const QString &libraryId, int page, bool showLatest) {
    QMetaObject::invokeMethod(m_worker, "doGlobalBrowse", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(int, page), Q_ARG(bool, showLatest));
}

void MangayomiEngine::globalSearch(const QString &libraryId, const QString &query) {
    QMetaObject::invokeMethod(m_worker, "doGlobalSearch", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, query));
}

void MangayomiEngine::fetchMangaDetail(const QString &libraryId,
                                       const QString &extId,
                                       const QString &mangaUrl) {
    QMetaObject::invokeMethod(m_worker, "doFetchMangaDetail", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, extId),
                              Q_ARG(QString, mangaUrl));
}

void MangayomiEngine::fetchChapterPages(const QString &libraryId,
                                        const QString &extId,
                                        const QString &chapterUrl,
                                        const QString &requestTag) {
    QMetaObject::invokeMethod(m_worker, "doFetchChapterPages", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, extId),
                              Q_ARG(QString, chapterUrl), Q_ARG(QString, requestTag));
}

void MangayomiEngine::probeDiscoverMangas(const QString &libraryId, const QVector<KavitaSeries> &mangas) {
    if (!m_worker)
        return;
    const quint64 gen = m_worker->nextProbeGeneration();
    QMetaObject::invokeMethod(m_worker, "doProbeDiscoverMangas", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId),
                              Q_ARG(QVector<duomanga::KavitaSeries>, mangas),
                              Q_ARG(quint64, gen));
}

void MangayomiEngine::cancelDiscoverProbes() {
    if (m_worker)
        m_worker->cancelProbesAtomic();
}

} // namespace duomanga

#include "mangayomi_engine.moc"
