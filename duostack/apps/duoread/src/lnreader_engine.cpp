#include "lnreader_engine.h"
#include "calibre_config.h"
#include "duo_native_dom.h"
#include "lnreader_shims.h"

extern "C" {
#include "quickjs.h"
}

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSslConfiguration>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace duoread {

namespace {

constexpr const char *kDefaultUserAgent =
    "Mozilla/5.0 (Linux; Android 14; DuoRead) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/126.0.0.0 Mobile Safari/537.36";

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

} // namespace

// Shared thread-safe state for a coordinated novel batch download (1..3 polite workers
// with instant anti-block auto-throttling to 1x on any HTTP 429/503 or Cloudflare stub!)
struct BatchCoordinator {
    QString libraryId;
    QString pluginId;
    QString novelKey;
    QVector<LnChapterItem> chapters;
    int total = 0;

    std::atomic<int> nextIndex{0};
    std::atomic<int> doneCount{0};
    std::atomic<int> okCount{0};
    std::atomic<int> skippedCached{0};
    std::atomic<int> failedCount{0};
    std::atomic<int> retriesUsed{0};
    std::atomic<int> consecutiveOk{0};
    std::atomic<int> consecutiveNetErrors{0};
    std::atomic<int> adaptiveDelayMs{160};
    std::atomic<bool> throttledToSingle{false};
    std::atomic<bool> cancelFlag{false};
    std::atomic<bool> pauseFlag{false};
    std::atomic<int> remainingWorkers{0};

    QMutex mutex;
    QVector<LnChapterItem> failedItems;
    QVector<int> transientFailIndices;
    QString pauseReason;
};

// ---------------------------------------------------------------------------
// Dedicated Worker Thread (owns QNetworkAccessManager + QuickJS-NG VM)
// ---------------------------------------------------------------------------

class LnReaderWorker : public QObject {
    Q_OBJECT
public:
    explicit LnReaderWorker(QObject *parent = nullptr) : QObject(parent) {}
    ~LnReaderWorker() override {
        teardownVm();
    }

    QString activeLibraryId() const { return m_activeStorageLibId; }

    QString performSyncHttpFetch(const QString &urlStr,
                                 const QString &method,
                                 const QString &headersJson,
                                 const QString &bodyStr) {
        ensureNetwork();
        m_lastHttpStatus = 0;
        m_lastRetryAfterSec = 0;
        m_lastNetError = QNetworkReply::NoError;
        m_lastNetErrorStr.clear();

        QUrl url(urlStr);
        QNetworkRequest req(url);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
        const int transferMs = m_inBatchDownload ? 15000 : 20000;
        req.setTransferTimeout(transferMs);
        req.setRawHeader("User-Agent", kDefaultUserAgent);

        if (m_allowSelfSignedSsl) {
            QSslConfiguration ssl = QSslConfiguration::defaultConfiguration();
            ssl.setPeerVerifyMode(QSslSocket::VerifyNone);
            req.setSslConfiguration(ssl);
        }

        const QJsonObject hdrs = QJsonDocument::fromJson(headersJson.toUtf8()).object();
        for (auto it = hdrs.begin(); it != hdrs.end(); ++it) {
            req.setRawHeader(it.key().toUtf8(), it.value().toString().toUtf8());
        }

        QNetworkReply *reply = nullptr;
        const QByteArray payload = bodyStr.toUtf8();
        const QString m = method.toUpper();
        if (m == QLatin1String("POST")) {
            reply = m_nam->post(req, payload);
        } else if (m == QLatin1String("PUT")) {
            reply = m_nam->put(req, payload);
        } else if (m == QLatin1String("DELETE")) {
            reply = m_nam->deleteResource(req);
        } else if (m == QLatin1String("HEAD")) {
            reply = m_nam->head(req);
        } else {
            reply = m_nam->get(req);
        }

        QEventLoop loop;
        QTimer timeout;
        timeout.setSingleShot(true);
        timeout.setInterval(transferMs + 2500);
        QObject::connect(&timeout, &QTimer::timeout, reply, &QNetworkReply::abort);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

        // Interrupt hung sockets promptly if user taps Pause or Cancel during batch download
        QTimer abortWatch;
        if (m_inBatchDownload) {
            abortWatch.setInterval(150);
            QObject::connect(&abortWatch, &QTimer::timeout, reply, [this, reply]() {
                if (isBatchStopped())
                    reply->abort();
            });
            abortWatch.start();
        }

        timeout.start();
        loop.exec();
        timeout.stop();
        if (abortWatch.isActive())
            abortWatch.stop();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString statusText = reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError) && (status >= 200 && status < 300);

        m_lastHttpStatus = status;
        m_lastNetError = reply->error();
        m_lastNetErrorStr = reply->errorString();

        QJsonObject respHeaders;
        for (const auto &pair : reply->rawHeaderPairs()) {
            const QString hk = QString::fromLatin1(pair.first).toLower();
            const QString hv = QString::fromLatin1(pair.second).trimmed();
            respHeaders.insert(hk, hv);
            if (hk == QLatin1String("retry-after")) {
                bool okSec = false;
                const int sec = hv.toInt(&okSec);
                if (okSec && sec > 0)
                    m_lastRetryAfterSec = std::clamp(sec, 1, 15);
            }
        }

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

    QString storageGet(const QString &pluginId, const QString &key) {
        const QJsonObject obj = loadPluginStorageObj(m_activeStorageLibId, pluginId);
        if (!obj.contains(key))
            return {};
        return obj.value(key).toString();
    }

    void storageSet(const QString &pluginId, const QString &key, const QString &val) {
        QJsonObject obj = loadPluginStorageObj(m_activeStorageLibId, pluginId);
        obj.insert(key, val);
        savePluginStorageObj(m_activeStorageLibId, pluginId, obj);
    }

    void storageDel(const QString &pluginId, const QString &key) {
        QJsonObject obj = loadPluginStorageObj(m_activeStorageLibId, pluginId);
        obj.remove(key);
        savePluginStorageObj(m_activeStorageLibId, pluginId, obj);
    }

    void storageClear(const QString &pluginId) {
        savePluginStorageObj(m_activeStorageLibId, pluginId, {});
    }

    QString storageKeys(const QString &pluginId) {
        const QJsonObject obj = loadPluginStorageObj(m_activeStorageLibId, pluginId);
        QJsonArray arr;
        for (const QString &k : obj.keys())
            arr.append(k);
        return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    }

public Q_SLOTS:
    void setAllowSelfSignedSsl(bool allow) { m_allowSelfSignedSsl = allow; }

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
        const QByteArray body = http.value(QStringLiteral("body")).toString().toUtf8();
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        QJsonArray arr;
        if (doc.isArray()) {
            arr = doc.array();
        } else if (doc.isObject() && doc.object().value(QStringLiteral("plugins")).isArray()) {
            arr = doc.object().value(QStringLiteral("plugins")).toArray();
        } else {
            Q_EMIT repositoryLoaded(libraryId, repoUrl, false, {},
                                    QStringLiteral("Invalid plugins.min.json format (expected JSON array)"));
            return;
        }

        const QVector<LnPluginMeta> installed = CalibreConfigStore::loadInstalledPlugins(libraryId);
        QHash<QString, QString> installedVer;
        for (const auto &ip : installed)
            installedVer.insert(ip.id, ip.version);

        QVector<LnPluginMeta> out;
        out.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            LnPluginMeta p;
            p.id = o.value(QStringLiteral("id")).toString().trimmed();
            p.name = o.value(QStringLiteral("name")).toString().trimmed();
            p.site = o.value(QStringLiteral("site")).toString().trimmed();
            p.lang = o.value(QStringLiteral("lang")).toString().trimmed();
            p.version = o.value(QStringLiteral("version")).toString().trimmed();
            p.url = resolveRelativeUrl(repoUrl, o.value(QStringLiteral("url")).toString());
            p.iconUrl = resolveRelativeUrl(repoUrl, o.value(QStringLiteral("iconUrl")).toString());
            p.customJs = o.value(QStringLiteral("customJS")).toString();
            p.customCss = o.value(QStringLiteral("customCSS")).toString();
            p.repoUrl = repoUrl;
            if (p.id.isEmpty() || p.url.isEmpty())
                continue;
            if (p.name.isEmpty())
                p.name = p.id;
            if (installedVer.contains(p.id)) {
                p.installed = true;
                p.hasUpdate = (!p.version.isEmpty() && installedVer.value(p.id) != p.version);
                p.localPath = CalibreConfigStore::lnReaderPluginFile(libraryId, p.id);
            }
            out.append(p);
        }
        std::sort(out.begin(), out.end(), [](const LnPluginMeta &a, const LnPluginMeta &b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        Q_EMIT repositoryLoaded(libraryId, repoUrl, true, out, {});
    }

    void doInstallPlugin(const QString &libraryId, const LnPluginMeta &meta) {
        if (meta.id.isEmpty() || meta.url.isEmpty()) {
            Q_EMIT pluginInstalled(libraryId, false, meta, QStringLiteral("Invalid plugin metadata"));
            return;
        }
        const QString rawJson = performSyncHttpFetch(meta.url, QStringLiteral("GET"), QStringLiteral("{}"), {});
        const QJsonObject http = QJsonDocument::fromJson(rawJson.toUtf8()).object();
        if (!http.value(QStringLiteral("ok")).toBool()) {
            Q_EMIT pluginInstalled(libraryId, false, meta,
                                   QStringLiteral("Failed to download plugin JS (HTTP %1)")
                                       .arg(http.value(QStringLiteral("status")).toInt()));
            return;
        }
        const QString jsCode = http.value(QStringLiteral("body")).toString();
        if (jsCode.trimmed().isEmpty()) {
            Q_EMIT pluginInstalled(libraryId, false, meta, QStringLiteral("Downloaded plugin JS is empty"));
            return;
        }

        // Validate inside QuickJS before saving so broken plugins never poison the library
        QString loadErr;
        if (!loadPluginCodeIntoVm(libraryId, meta.id, jsCode, &loadErr)) {
            Q_EMIT pluginInstalled(libraryId, false, meta, QStringLiteral("Plugin load failed: ") + loadErr);
            return;
        }

        const QString destPath = CalibreConfigStore::lnReaderPluginFile(libraryId, meta.id);
        QSaveFile f(destPath);
        if (!f.open(QIODevice::WriteOnly)) {
            Q_EMIT pluginInstalled(libraryId, false, meta, QStringLiteral("Could not write plugin file"));
            return;
        }
        const QByteArray bytes = jsCode.toUtf8();
        if (f.write(bytes) != bytes.size() || !f.commit()) {
            Q_EMIT pluginInstalled(libraryId, false, meta, QStringLiteral("Could not commit plugin file"));
            return;
        }

        LnPluginMeta saved = meta;
        saved.installed = true;
        saved.hasUpdate = false;
        saved.localPath = destPath;

        QVector<LnPluginMeta> all = CalibreConfigStore::loadInstalledPlugins(libraryId);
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
        CalibreConfigStore::saveInstalledPlugins(libraryId, all);
        Q_EMIT pluginInstalled(libraryId, true, saved, {});
    }

    void doUninstallPlugin(const QString &libraryId, const QString &pluginId) {
        const QString key = libraryId + QLatin1Char(':') + pluginId;
        if (m_loadedPlugins.contains(key)) {
            unloadPluginFromVm(key);
            m_loadedPlugins.remove(key);
        }
        QFile::remove(CalibreConfigStore::lnReaderPluginFile(libraryId, pluginId));
        QVector<LnPluginMeta> all = CalibreConfigStore::loadInstalledPlugins(libraryId);
        QVector<LnPluginMeta> next;
        for (const auto &it : all) {
            if (it.id != pluginId)
                next.append(it);
        }
        CalibreConfigStore::saveInstalledPlugins(libraryId, next);
        Q_EMIT pluginUninstalled(libraryId, pluginId);
    }

    void doFetchPopularNovels(const QString &libraryId,
                              const QString &pluginId,
                              int pageNo,
                              bool showLatest) {
        QString err;
        const QString vmKey = ensurePluginLoaded(libraryId, pluginId, &err);
        if (vmKey.isEmpty()) {
            Q_EMIT novelsListed(libraryId, pluginId,
                                showLatest ? QStringLiteral("latest") : QStringLiteral("popular"),
                                pageNo, false, {}, err);
            return;
        }
        QJsonObject opts;
        opts.insert(QStringLiteral("showLatestNovels"), showLatest);
        QJsonArray args;
        args.append(std::max(1, pageNo));
        args.append(opts);

        const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("popularNovels"), args, &err);
        if (!err.isEmpty()) {
            Q_EMIT novelsListed(libraryId, pluginId,
                                showLatest ? QStringLiteral("latest") : QStringLiteral("popular"),
                                pageNo, false, {}, err);
            return;
        }
        const QVector<LnNovel> novels = parseNovelListJson(libraryId, pluginId, resJson);
        Q_EMIT novelsListed(libraryId, pluginId,
                            showLatest ? QStringLiteral("latest") : QStringLiteral("popular"),
                            pageNo, true, novels, {});
    }

    void doGlobalBrowse(const QString &libraryId, int pageNo, bool showLatest) {
        const QVector<LnPluginMeta> installed = CalibreConfigStore::loadInstalledPlugins(libraryId);
        const int effPage = std::max(1, pageNo);
        int total = 0;
        int okSources = 0;
        int failedSources = 0;
        for (const auto &p : installed) {
            QString err;
            const QString vmKey = ensurePluginLoaded(libraryId, p.id, &err);
            if (vmKey.isEmpty()) {
                ++failedSources;
                continue;
            }
            QJsonObject opts;
            opts.insert(QStringLiteral("showLatestNovels"), showLatest);
            QJsonArray args;
            args.append(effPage);
            args.append(opts);
            const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("popularNovels"), args, &err);
            if (!err.isEmpty()) {
                ++failedSources;
                continue;
            }
            const QVector<LnNovel> novels = parseNovelListJson(libraryId, p.id, resJson);
            ++okSources;
            if (!novels.isEmpty()) {
                total += novels.size();
                Q_EMIT globalBrowseChunk(libraryId, p.id, p.name, effPage, showLatest, novels);
            }
        }
        Q_EMIT globalBrowseFinished(libraryId, effPage, showLatest, total, okSources, failedSources);
    }

    void doSearchNovels(const QString &libraryId,
                        const QString &pluginId,
                        const QString &query,
                        int pageNo) {
        QString err;
        const QString vmKey = ensurePluginLoaded(libraryId, pluginId, &err);
        if (vmKey.isEmpty()) {
            Q_EMIT novelsListed(libraryId, pluginId, QStringLiteral("search"), pageNo, false, {}, err);
            return;
        }
        QJsonArray args;
        args.append(query);
        args.append(std::max(1, pageNo));
        const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("searchNovels"), args, &err);
        if (!err.isEmpty()) {
            Q_EMIT novelsListed(libraryId, pluginId, QStringLiteral("search"), pageNo, false, {}, err);
            return;
        }
        const QVector<LnNovel> novels = parseNovelListJson(libraryId, pluginId, resJson);
        Q_EMIT novelsListed(libraryId, pluginId, QStringLiteral("search"), pageNo, true, novels, {});
    }

    void doGlobalSearch(const QString &libraryId, const QString &query) {
        const QVector<LnPluginMeta> installed = CalibreConfigStore::loadInstalledPlugins(libraryId);
        int total = 0;
        for (const auto &p : installed) {
            QString err;
            const QString vmKey = ensurePluginLoaded(libraryId, p.id, &err);
            if (vmKey.isEmpty())
                continue;
            QJsonArray args;
            args.append(query);
            args.append(1);
            const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("searchNovels"), args, &err);
            if (!err.isEmpty())
                continue;
            const QVector<LnNovel> matches = parseNovelListJson(libraryId, p.id, resJson);
            if (!matches.isEmpty()) {
                total += matches.size();
                Q_EMIT globalSearchChunk(libraryId, p.id, p.name, matches);
            }
        }
        Q_EMIT globalSearchFinished(libraryId, total);
    }

    void doSearchMigrationCandidates(const QString &libraryId,
                                     const QString &excludePluginId,
                                     const QString &titleQuery) {
        const QVector<LnPluginMeta> installed = CalibreConfigStore::loadInstalledPlugins(libraryId);
        const QString cleanQuery = titleQuery.trimmed();
        auto normalizeTitle = [](const QString &s) -> QString {
            QString out;
            out.reserve(s.size());
            bool prevSp = true;
            for (const QChar c : s.toLower()) {
                if (c.isLetterOrNumber()) {
                    out.append(c);
                    prevSp = false;
                } else if (!prevSp) {
                    out.append(QLatin1Char(' '));
                    prevSp = true;
                }
            }
            return out.trimmed();
        };
        const QString normQuery = normalizeTitle(cleanQuery);
        const QStringList queryWords = normQuery.split(QLatin1Char(' '), Qt::SkipEmptyParts);

        auto scoreCandidate = [&](const LnNovel &cand) -> double {
            const QString normCand = normalizeTitle(cand.displayTitle());
            if (normCand.isEmpty() || normQuery.isEmpty())
                return 0.0;
            if (normCand == normQuery)
                return 100.0;
            double score = 0.0;
            if (normCand.contains(normQuery) || normQuery.contains(normCand))
                score += 60.0;
            const QStringList candWords = normCand.split(QLatin1Char(' '), Qt::SkipEmptyParts);
            if (!queryWords.isEmpty() && !candWords.isEmpty()) {
                int overlap = 0;
                for (const QString &w : queryWords) {
                    if (candWords.contains(w))
                        ++overlap;
                }
                score += 40.0 * (static_cast<double>(overlap) / static_cast<double>(std::max(queryWords.size(), candWords.size())));
            }
            return score;
        };

        QVector<QPair<double, LnNovel>> scored;
        for (const auto &p : installed) {
            if (p.id == excludePluginId)
                continue;
            QString err;
            const QString vmKey = ensurePluginLoaded(libraryId, p.id, &err);
            if (vmKey.isEmpty())
                continue;
            QJsonArray args;
            args.append(cleanQuery);
            args.append(1);
            const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("searchNovels"), args, &err);
            if (!err.isEmpty())
                continue;
            QVector<LnNovel> matches = parseNovelListJson(libraryId, p.id, resJson);
            // Fallback: if exact search returned empty, try first 2-3 significant words
            if (matches.isEmpty() && queryWords.size() > 2) {
                QJsonArray fallbackArgs;
                fallbackArgs.append(queryWords.mid(0, 2).join(QLatin1Char(' ')));
                fallbackArgs.append(1);
                QString fbErr;
                const QString fbJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("searchNovels"), fallbackArgs, &fbErr);
                if (fbErr.isEmpty())
                    matches = parseNovelListJson(libraryId, p.id, fbJson);
            }
            for (const auto &m : matches)
                scored.append({scoreCandidate(m), m});
        }

        std::sort(scored.begin(), scored.end(), [](const QPair<double, LnNovel> &a, const QPair<double, LnNovel> &b) {
            if (std::fabs(a.first - b.first) > 0.01)
                return a.first > b.first;
            return a.second.displayTitle().compare(b.second.displayTitle(), Qt::CaseInsensitive) < 0;
        });

        QVector<LnNovel> candidates;
        candidates.reserve(std::min<int>(scored.size(), 24));
        for (int i = 0; i < scored.size() && i < 24; ++i)
            candidates.append(scored.at(i).second);

        Q_EMIT migrationCandidatesLoaded(libraryId, titleQuery, candidates);
    }

    void doFetchNovelDetails(const QString &libraryId,
                             const QString &pluginId,
                             const QString &novelPath) {
        QString err;
        const QString vmKey = ensurePluginLoaded(libraryId, pluginId, &err);
        if (vmKey.isEmpty()) {
            Q_EMIT novelDetailsLoaded(libraryId, pluginId, false, {}, err);
            return;
        }
        QJsonArray args;
        args.append(novelPath);
        const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parseNovel"), args, &err);
        if (!err.isEmpty()) {
            Q_EMIT novelDetailsLoaded(libraryId, pluginId, false, {}, err);
            return;
        }

        const QJsonObject o = QJsonDocument::fromJson(resJson.toUtf8()).object();
        LnNovel n;
        n.libraryId = libraryId;
        n.pluginId = pluginId;
        n.pluginName = CalibreConfigStore::cleanScrapedText(pluginDisplayName(libraryId, pluginId));
        n.path = o.value(QStringLiteral("path")).toString(novelPath);
        n.name = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("name")).toString());
        n.cover = o.value(QStringLiteral("cover")).toString();
        n.summary = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("summary")).toString());
        n.author = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("author")).toString());
        n.artist = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("artist")).toString());
        n.status = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("status")).toString());
        n.genres = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("genres")).toString());
        n.totalPages = o.value(QStringLiteral("totalPages")).toInt(0);

        auto appendChaptersFromArray = [&](const QJsonArray &chArr) {
            for (const QJsonValue &cv : chArr) {
                const QJsonObject co = cv.toObject();
                LnChapterItem ch;
                ch.name = CalibreConfigStore::cleanScrapedText(co.value(QStringLiteral("name")).toString());
                ch.path = co.value(QStringLiteral("path")).toString();
                ch.releaseTime = CalibreConfigStore::cleanScrapedText(co.value(QStringLiteral("releaseTime")).toString());
                ch.chapterNumber = co.value(QStringLiteral("chapterNumber")).toDouble(0.0);
                ch.page = co.value(QStringLiteral("page")).toString();
                if (!ch.path.isEmpty())
                    n.chapters.append(ch);
            }
        };
        appendChaptersFromArray(o.value(QStringLiteral("chapters")).toArray());

        // Support PagePlugin (totalPages > 1 with parsePage)
        if (n.chapters.isEmpty() && n.totalPages > 0) {
            const int maxPages = std::min(n.totalPages, 25);
            for (int pg = 1; pg <= maxPages; ++pg) {
                QJsonArray pArgs;
                pArgs.append(n.path);
                pArgs.append(QString::number(pg));
                QString pgErr;
                const QString pgJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parsePage"), pArgs, &pgErr);
                if (!pgErr.isEmpty())
                    break;
                const QJsonObject pObj = QJsonDocument::fromJson(pgJson.toUtf8()).object();
                appendChaptersFromArray(pObj.value(QStringLiteral("chapters")).toArray());
            }
        }

        // Merge saved library state (inLibrary, favorite, read flags, lastChapter,
        // exported EPUB path, and permanently downloaded chapters that must NEVER vanish!)
        const QString key = n.uniqueKey();
        const QVector<LnNovel> savedList = CalibreConfigStore::loadLnNovels(libraryId);
        for (const auto &sv : savedList) {
            if (sv.uniqueKey() == key) {
                n.inLibrary = sv.inLibrary;
                n.favorite = sv.favorite;
                n.lastChapter = sv.lastChapter;
                n.lastScrollRatio = sv.lastScrollRatio;
                n.lastReadEpochMs = sv.lastReadEpochMs;
                n.downloadedAtEpochMs = sv.downloadedAtEpochMs;
                n.exportedEpubPath = sv.exportedEpubPath;
                n.uploadedCalibreLibraryId = sv.uploadedCalibreLibraryId;
                n.uploadedCalibreBookId = sv.uploadedCalibreBookId;
                n.uploadedAtEpochMs = sv.uploadedAtEpochMs;
                n.tags = sv.tags;
                n.tagTimestamps = sv.tagTimestamps;
                if (n.name.trimmed().isEmpty()) n.name = sv.name;
                if (n.author.trimmed().isEmpty()) n.author = sv.author;
                if (n.summary.trimmed().isEmpty()) n.summary = sv.summary;
                if (n.status.trimmed().isEmpty()) n.status = sv.status;
                if (n.cover.trimmed().isEmpty()) n.cover = sv.cover;
                if (n.chapters.isEmpty() && !sv.chapters.isEmpty()) {
                    // Remote returned empty chapter list (site glitch/takedown) -> preserve archive!
                    n.chapters = sv.chapters;
                } else {
                    QHash<QString, bool> readMap;
                    QSet<QString> newPaths;
                    for (const auto &ch : n.chapters)
                        newPaths.insert(ch.path);
                    for (const auto &sc : sv.chapters)
                        readMap.insert(sc.path, sc.read);
                    for (auto &ch : n.chapters)
                        ch.read = readMap.value(ch.path, false);
                    // Preserve any previously downloaded chapter even if the remote site deleted it!
                    for (const auto &sc : sv.chapters) {
                        if (!newPaths.contains(sc.path) && CalibreConfigStore::hasCachedChapterHtml(key, sc.path)) {
                            LnChapterItem preserved = sc;
                            preserved.downloaded = true;
                            n.chapters.append(preserved);
                        }
                    }
                }
                break;
            }
        }
        for (auto &ch : n.chapters)
            ch.downloaded = CalibreConfigStore::hasCachedChapterHtml(key, ch.path);

        if (n.inLibrary)
            CalibreConfigStore::saveLnNovel(n);

        Q_EMIT novelDetailsLoaded(libraryId, pluginId, true, n, {});
    }

    void requestCancelBatch() {
        m_cancelBatch.store(true, std::memory_order_relaxed);
    }

    void requestPauseBatch() {
        m_pauseBatch.store(true, std::memory_order_relaxed);
    }

    void requestCancelProbes() {
        m_cancelProbes.store(true, std::memory_order_relaxed);
    }

    void doProbeNovelsHealth(const QString &libraryId, const QVector<duoread::LnNovel> &novels) {
        m_cancelProbes.store(false, std::memory_order_relaxed);
        ensureNetwork();

        const int total = static_cast<int>(novels.size());
        int checked = 0;
        int brokenCount = 0;

        auto stripToPlainText = [](const QString &html) -> QString {
            QString t = html;
            static const QRegularExpression scriptStyleRe(QStringLiteral("(?is)<(script|style)\\b[^>]*>.*?</\\1>"));
            t.remove(scriptStyleRe);
            static const QRegularExpression tagRe(QStringLiteral("(?is)<[^>]+>"));
            t.replace(tagRe, QStringLiteral(" "));
            t.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
            return t.simplified();
        };

        auto classifyError = [](const QString &err) -> QString {
            if (err.contains(QLatin1String("404"))) return QStringLiteral("HTTP 404");
            if (err.contains(QLatin1String("403"))) return QStringLiteral("HTTP 403 Blocked");
            if (err.contains(QLatin1String("410"))) return QStringLiteral("HTTP 410 Removed");
            if (err.contains(QLatin1String("401"))) return QStringLiteral("HTTP 401 Restricted");
            if (err.contains(QLatin1String("500")) || err.contains(QLatin1String("502")) ||
                err.contains(QLatin1String("503")) || err.contains(QLatin1String("504"))) {
                return QStringLiteral("Server 5xx");
            }
            if (err.contains(QLatin1String("timeout"), Qt::CaseInsensitive))
                return QStringLiteral("Timed out");
            return err.isEmpty() ? QStringLiteral("Unreachable") : err.left(28);
        };

        for (int i = 0; i < total; ++i) {
            if (m_cancelProbes.load(std::memory_order_relaxed)) {
                Q_EMIT novelHealthProbeFinished(checked, brokenCount, true);
                return;
            }
            const auto &n = novels.at(i);
            const QString key = n.uniqueKey();
            bool broken = false;
            QString reason;

            // Fast path: if chapters are already cached locally on disk, it is definitely readable!
            const int cachedLocal = CalibreConfigStore::countCachedChaptersForNovel(key);
            if (cachedLocal > 0) {
                broken = false;
                reason = QStringLiteral("%1 ch offline").arg(cachedLocal);
            } else {
                QString err;
                const QString vmKey = ensurePluginLoaded(libraryId, n.pluginId, &err);
                if (vmKey.isEmpty()) {
                    broken = true;
                    reason = QStringLiteral("Plugin missing");
                } else {
                    QJsonArray nArgs;
                    nArgs.append(n.path);
                    const QString novelJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parseNovel"), nArgs, &err);
                    if (m_cancelProbes.load(std::memory_order_relaxed)) {
                        Q_EMIT novelHealthProbeFinished(checked, brokenCount, true);
                        return;
                    }
                    if (!err.isEmpty()) {
                        broken = true;
                        reason = classifyError(err);
                    } else {
                        const QJsonObject o = QJsonDocument::fromJson(novelJson.toUtf8()).object();
                        QJsonArray chArr = o.value(QStringLiteral("chapters")).toArray();
                        if (chArr.isEmpty() && o.value(QStringLiteral("totalPages")).toInt(0) > 0) {
                            QJsonArray pArgs;
                            pArgs.append(n.path);
                            pArgs.append(QStringLiteral("1"));
                            QString pgErr;
                            const QString pgJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parsePage"), pArgs, &pgErr);
                            if (pgErr.isEmpty())
                                chArr = QJsonDocument::fromJson(pgJson.toUtf8()).object().value(QStringLiteral("chapters")).toArray();
                        }
                        if (chArr.isEmpty()) {
                            broken = true;
                            reason = QStringLiteral("No chapters");
                        } else {
                            // Verify the first chapter actually loads readable text!
                            QString firstChPath;
                            for (const QJsonValue &cv : chArr) {
                                const QString p = cv.toObject().value(QStringLiteral("path")).toString().trimmed();
                                if (!p.isEmpty()) {
                                    firstChPath = p;
                                    break;
                                }
                            }
                            if (firstChPath.isEmpty()) {
                                broken = true;
                                reason = QStringLiteral("No chapter URL");
                            } else {
                                QJsonArray cArgs;
                                cArgs.append(firstChPath);
                                QString chErr;
                                const QString chJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parseChapter"), cArgs, &chErr);
                                if (m_cancelProbes.load(std::memory_order_relaxed)) {
                                    Q_EMIT novelHealthProbeFinished(checked, brokenCount, true);
                                    return;
                                }
                                if (!chErr.isEmpty()) {
                                    broken = true;
                                    reason = QStringLiteral("Ch 1: ") + classifyError(chErr);
                                } else {
                                    const QJsonDocument chDoc = QJsonDocument::fromJson(
                                        QByteArrayLiteral("{\"v\":") + chJson.toUtf8() + QByteArrayLiteral("}"));
                                    const QString html = chDoc.object().value(QStringLiteral("v")).toString();
                                    const QString plain = stripToPlainText(html);
                                    const QString low = plain.toLower();
                                    if (plain.size() < 24 ||
                                        (plain.size() < 160 && (low.contains(QLatin1String("404")) ||
                                                                low.contains(QLatin1String("page not found")) ||
                                                                low.contains(QLatin1String("access denied"))))) {
                                        broken = true;
                                        reason = QStringLiteral("Empty / 404 chapter");
                                    } else {
                                        broken = false;
                                        reason = QStringLiteral("%1 ch readable").arg(chArr.size());
                                    }
                                }
                            }
                        }
                    }
                }
            }

            ++checked;
            if (broken)
                ++brokenCount;
            Q_EMIT novelHealthProbed(key, broken, reason);
            Q_EMIT novelHealthProbeProgress(checked, total, brokenCount);
            if (i + 1 < total && !m_cancelProbes.load(std::memory_order_relaxed))
                QThread::msleep(65);
        }

        Q_EMIT novelHealthProbeFinished(checked, brokenCount, false);
    }

    bool isBatchCancelled() const {
        return m_cancelBatch.load(std::memory_order_relaxed) ||
               (m_activeCoord && m_activeCoord->cancelFlag.load(std::memory_order_relaxed));
    }

    bool isBatchPaused() const {
        return m_pauseBatch.load(std::memory_order_relaxed) ||
               (m_activeCoord && m_activeCoord->pauseFlag.load(std::memory_order_relaxed));
    }

    bool isBatchStopped() const {
        return isBatchCancelled() || isBatchPaused();
    }

    bool interruptibleBatchSleepMs(int totalMs) const {
        int remaining = totalMs;
        while (remaining > 0) {
            if (isBatchStopped())
                return false;
            const int slice = std::min(50, remaining);
            QThread::msleep(static_cast<unsigned long>(slice));
            remaining -= slice;
        }
        return !isBatchStopped();
    }

    static bool isValidChapterHtml(const QString &html, QString *reasonOut = nullptr) {
        const QString trimmed = html.trimmed();
        if (trimmed.isEmpty()) {
            if (reasonOut) *reasonOut = QStringLiteral("Empty chapter response");
            return false;
        }
        QString plain = trimmed;
        static const QRegularExpression scriptStyleRe(QStringLiteral("(?is)<(script|style)\\b[^>]*>.*?</\\1>"));
        plain.remove(scriptStyleRe);
        static const QRegularExpression tagRe(QStringLiteral("(?is)<[^>]+>"));
        plain.replace(tagRe, QStringLiteral(" "));
        plain.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
        plain = plain.simplified();
        if (plain.size() < 20) {
            if (reasonOut) *reasonOut = QStringLiteral("Stub/empty chapter");
            return false;
        }
        if (plain.size() < 500) {
            const QString low = plain.toLower();
            if (low.contains(QLatin1String("just a moment")) ||
                low.contains(QLatin1String("checking your browser")) ||
                low.contains(QLatin1String("cloudflare ray id")) ||
                low.contains(QLatin1String("attention required! | cloudflare")) ||
                low.contains(QLatin1String("502 bad gateway")) ||
                low.contains(QLatin1String("503 service temporarily unavailable")) ||
                low.contains(QLatin1String("504 gateway timeout")) ||
                low.contains(QLatin1String("429 too many requests")) ||
                low.contains(QLatin1String("page not found")) ||
                low.contains(QLatin1String("404 not found")) ||
                low.contains(QLatin1String("access denied"))) {
                if (reasonOut) *reasonOut = QStringLiteral("Error/challenge page");
                return false;
            }
        }
        return true;
    }

    void runCoordinatedBatch(std::shared_ptr<BatchCoordinator> coord, int workerRank, int slotIdx) {
        if (!coord) {
            Q_EMIT slotReleased(slotIdx, {});
            return;
        }
        m_cancelBatch.store(false, std::memory_order_relaxed);
        m_pauseBatch.store(false, std::memory_order_relaxed);
        m_activeCoord = coord;
        m_inBatchDownload = true;

        const QString libraryId = coord->libraryId;
        const QString pluginId = coord->pluginId;
        const QString novelKey = coord->novelKey;
        const int total = coord->total;
        QString vmKey;

        auto emitProg = [&](const QString &note) {
            const int actW = std::max(1, coord->remainingWorkers.load(std::memory_order_relaxed));
            const bool thr = coord->throttledToSingle.load(std::memory_order_relaxed);
            Q_EMIT novelDownloadProgress(
                novelKey,
                coord->doneCount.load(std::memory_order_relaxed),
                total,
                coord->skippedCached.load(std::memory_order_relaxed),
                coord->failedCount.load(std::memory_order_relaxed),
                coord->retriesUsed.load(std::memory_order_relaxed),
                actW,
                thr,
                note);
        };

        auto tryFetchSingleChapter = [&](int chIdx, const LnChapterItem &ch, int maxAttempts,
                                         bool *permanentOut, bool *networkDropOut, QString *errSummaryOut) -> bool {
            if (permanentOut) *permanentOut = false;
            if (networkDropOut) *networkDropOut = false;
            for (int attempt = 1; attempt <= maxAttempts; ++attempt) {
                if (isBatchStopped())
                    return false;
                m_lastHttpStatus = 0;
                m_lastRetryAfterSec = 0;
                m_lastNetError = QNetworkReply::NoError;
                m_lastNetErrorStr.clear();

                QJsonArray args;
                args.append(ch.path);
                QString err;
                const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parseChapter"), args, &err);
                if (isBatchStopped())
                    return false;

                QString reason;
                bool ok = false;
                if (err.isEmpty()) {
                    const QJsonDocument doc = QJsonDocument::fromJson(
                        QByteArrayLiteral("{\"v\":") + resJson.toUtf8() + QByteArrayLiteral("}"));
                    const QString html = doc.object().value(QStringLiteral("v")).toString();
                    if (isValidChapterHtml(html, &reason)) {
                        if (CalibreConfigStore::saveCachedChapterHtml(novelKey, ch.path, html, ch.name)) {
                            ok = true;
                            Q_EMIT chapterPrefetched(novelKey, chIdx, ch.path, true, html);
                        } else {
                            reason = QStringLiteral("Disk write failed");
                        }
                    }
                } else {
                    reason = err.left(60);
                }

                if (ok)
                    return true;

                // Classify failure to decide retry strategy & anti-block auto-throttling!
                const int httpStatus = m_lastHttpStatus;
                const bool isPermanent4xx = (httpStatus == 404 || httpStatus == 410);
                const bool isChallengeStub = (reason == QLatin1String("Error/challenge page"));
                const bool isRateLimit = (httpStatus == 429 || httpStatus == 503 || isChallengeStub);
                const bool isNetError = (httpStatus == 0 && m_lastNetError != QNetworkReply::NoError);

                if (isRateLimit) {
                    const bool wasThrottled = coord->throttledToSingle.exchange(true, std::memory_order_relaxed);
                    const int curD = coord->adaptiveDelayMs.load(std::memory_order_relaxed);
                    coord->adaptiveDelayMs.store(std::min(2400, curD * 2 + 250), std::memory_order_relaxed);
                    coord->consecutiveOk.store(0, std::memory_order_relaxed);
                    if (!wasThrottled) {
                        emitProg(QStringLiteral("⚡ Site busy (%1) — auto-throttled to 1× polite speed")
                                     .arg(httpStatus > 0 ? QStringLiteral("HTTP %1").arg(httpStatus) : reason));
                    }
                } else if (httpStatus >= 500) {
                    const int curD = coord->adaptiveDelayMs.load(std::memory_order_relaxed);
                    coord->adaptiveDelayMs.store(std::min(1600, curD + 200), std::memory_order_relaxed);
                    coord->consecutiveOk.store(0, std::memory_order_relaxed);
                }

                if (errSummaryOut) {
                    if (httpStatus > 0)
                        *errSummaryOut = QStringLiteral("HTTP %1").arg(httpStatus);
                    else if (isNetError)
                        *errSummaryOut = QStringLiteral("Network timeout/drop");
                    else
                        *errSummaryOut = reason.isEmpty() ? QStringLiteral("Fetch failed") : reason;
                }

                if (isPermanent4xx) {
                    if (permanentOut) *permanentOut = true;
                    return false;
                }
                if (isNetError && networkDropOut)
                    *networkDropOut = true;

                if (attempt < maxAttempts) {
                    coord->retriesUsed.fetch_add(1, std::memory_order_relaxed);
                    int backoffMs = (attempt == 1) ? 700 : (attempt == 2 ? 1800 : 3800);
                    if (m_lastRetryAfterSec > 0)
                        backoffMs = m_lastRetryAfterSec * 1000;
                    else if (isRateLimit)
                        backoffMs = std::max(backoffMs, 1500 * attempt);
                    backoffMs += ((chIdx * 137 + attempt * 97) % 300);

                    const QString note = QStringLiteral("↻ Retrying Ch %1 (attempt %2/%3 · %4)…")
                                             .arg(chIdx + 1)
                                             .arg(attempt + 1)
                                             .arg(maxAttempts)
                                             .arg(errSummaryOut ? *errSummaryOut : QStringLiteral("retrying"));
                    emitProg(note);
                    if (!interruptibleBatchSleepMs(backoffMs))
                        return false;
                }
            }
            return false;
        };

        // Politely stagger helper workers so requests never collide at the exact same millisecond
        if (workerRank > 0) {
            if (!interruptibleBatchSleepMs(workerRank * 220)) {
                // Stopped during stagger
            }
        }

        while (!isBatchStopped()) {
            // Instant anti-block guard: if rate-limited, helper workers exit so ONLY Worker 0 continues 1×!
            if (workerRank > 0 && coord->throttledToSingle.load(std::memory_order_relaxed))
                break;

            const int i = coord->nextIndex.fetch_add(1, std::memory_order_relaxed);
            if (i >= total)
                break;

            const auto &ch = coord->chapters.at(i);
            if (ch.path.isEmpty()) {
                coord->doneCount.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            if (CalibreConfigStore::hasCachedChapterHtml(novelKey, ch.path)) {
                const int d = coord->doneCount.fetch_add(1, std::memory_order_relaxed) + 1;
                coord->okCount.fetch_add(1, std::memory_order_relaxed);
                coord->skippedCached.fetch_add(1, std::memory_order_relaxed);
                if (d == total || (d % 10) == 0)
                    emitProg({});
                continue;
            }
            if (vmKey.isEmpty()) {
                QString loadErr;
                vmKey = ensurePluginLoaded(libraryId, pluginId, &loadErr);
                if (vmKey.isEmpty()) {
                    QMutexLocker lock(&coord->mutex);
                    coord->failedItems.append(ch);
                    coord->failedCount.fetch_add(1, std::memory_order_relaxed);
                    coord->doneCount.fetch_add(1, std::memory_order_relaxed);
                    if (coord->pauseReason.isEmpty())
                        coord->pauseReason = loadErr;
                    coord->cancelFlag.store(true, std::memory_order_relaxed);
                    break;
                }
            }

            bool permanent = false;
            bool netDrop = false;
            QString errSummary;
            const bool saved = tryFetchSingleChapter(i, ch, 3, &permanent, &netDrop, &errSummary);
            if (isBatchStopped())
                break;

            if (saved) {
                coord->doneCount.fetch_add(1, std::memory_order_relaxed);
                coord->okCount.fetch_add(1, std::memory_order_relaxed);
                coord->consecutiveNetErrors.store(0, std::memory_order_relaxed);
                const int okStreak = coord->consecutiveOk.fetch_add(1, std::memory_order_relaxed) + 1;
                const int curD = coord->adaptiveDelayMs.load(std::memory_order_relaxed);
                if (okStreak >= 8 && curD > 160) {
                    coord->adaptiveDelayMs.store(std::max(160, curD - 80), std::memory_order_relaxed);
                    coord->consecutiveOk.store(0, std::memory_order_relaxed);
                }
                emitProg({});
            } else {
                const int netStreak = netDrop
                                          ? (coord->consecutiveNetErrors.fetch_add(1, std::memory_order_relaxed) + 1)
                                          : 0;
                if (!netDrop)
                    coord->consecutiveNetErrors.store(0, std::memory_order_relaxed);

                // Smart Network Outage Guard: if 3 consecutive chapters drop, wait for connectivity recovery!
                if (netStreak >= 3 && workerRank == 0) {
                    coord->throttledToSingle.store(true, std::memory_order_relaxed);
                    bool recovered = false;
                    for (int wave = 1; wave <= 3; ++wave) {
                        const int waitSec = wave * 5;
                        for (int s = waitSec; s > 0; --s) {
                            emitProg(QStringLiteral("⚠ Network unstable — auto-reconnecting in %1s (wave %2/3)…").arg(s).arg(wave));
                            if (!interruptibleBatchSleepMs(1000))
                                break;
                        }
                        if (isBatchStopped())
                            break;
                        coord->retriesUsed.fetch_add(1, std::memory_order_relaxed);
                        bool p2 = false, n2 = false;
                        QString e2;
                        if (tryFetchSingleChapter(i, ch, 1, &p2, &n2, &e2)) {
                            recovered = true;
                            break;
                        }
                        if (isBatchStopped())
                            break;
                    }
                    if (isBatchStopped())
                        break;
                    if (recovered) {
                        coord->doneCount.fetch_add(1, std::memory_order_relaxed);
                        coord->okCount.fetch_add(1, std::memory_order_relaxed);
                        coord->consecutiveNetErrors.store(0, std::memory_order_relaxed);
                        emitProg(QStringLiteral("✓ Connection restored — resuming downloads!"));
                    } else {
                        {
                            QMutexLocker lock(&coord->mutex);
                            coord->pauseReason = QStringLiteral("Auto-paused: network unreachable (%1/%2 saved) — tap ▶ Resume when online")
                                                     .arg(coord->okCount.load(std::memory_order_relaxed))
                                                     .arg(total);
                        }
                        coord->pauseFlag.store(true, std::memory_order_relaxed);
                        break;
                    }
                } else {
                    coord->doneCount.fetch_add(1, std::memory_order_relaxed);
                    coord->failedCount.fetch_add(1, std::memory_order_relaxed);
                    {
                        QMutexLocker lock(&coord->mutex);
                        coord->failedItems.append(ch);
                        if (!permanent)
                            coord->transientFailIndices.append(i);
                    }
                    emitProg(QStringLiteral("Ch %1 skipped (%2) — continuing…").arg(i + 1).arg(errSummary));
                }
            }

            if (coord->nextIndex.load(std::memory_order_relaxed) < total) {
                const int delay = coord->adaptiveDelayMs.load(std::memory_order_relaxed);
                if (!interruptibleBatchSleepMs(delay))
                    break;
            }
        }

        // Only the VERY LAST exiting worker runs the 1× cool-down recovery pass and emits Finished!
        const int stillActive = coord->remainingWorkers.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (stillActive == 0) {
            QVector<int> retryIndices;
            {
                QMutexLocker lock(&coord->mutex);
                retryIndices = coord->transientFailIndices;
            }
            if (!retryIndices.isEmpty() && coord->okCount.load(std::memory_order_relaxed) > 0 && !isBatchStopped()) {
                if (vmKey.isEmpty()) {
                    QString loadErr;
                    vmKey = ensurePluginLoaded(libraryId, pluginId, &loadErr);
                }
                if (!vmKey.isEmpty()) {
                    emitProg(QStringLiteral("↻ Final recovery pass for %1 missed chapters…").arg(retryIndices.size()));
                    if (interruptibleBatchSleepMs(1200)) {
                        QSet<QString> recoveredPaths;
                        for (int chIdx : retryIndices) {
                            if (isBatchStopped())
                                break;
                            const auto &ch = coord->chapters.at(chIdx);
                            coord->retriesUsed.fetch_add(1, std::memory_order_relaxed);
                            bool perm = false, nd = false;
                            QString es;
                            if (tryFetchSingleChapter(chIdx, ch, 2, &perm, &nd, &es)) {
                                recoveredPaths.insert(ch.path);
                                coord->okCount.fetch_add(1, std::memory_order_relaxed);
                                const int prevF = coord->failedCount.load(std::memory_order_relaxed);
                                if (prevF > 0)
                                    coord->failedCount.store(prevF - 1, std::memory_order_relaxed);
                                emitProg(QStringLiteral("✓ Recovered Ch %1 on final pass!").arg(chIdx + 1));
                            }
                            interruptibleBatchSleepMs(std::max(250, coord->adaptiveDelayMs.load(std::memory_order_relaxed)));
                        }
                        if (!recoveredPaths.isEmpty()) {
                            QMutexLocker lock(&coord->mutex);
                            QVector<LnChapterItem> rem;
                            for (const auto &fi : coord->failedItems) {
                                if (!recoveredPaths.contains(fi.path))
                                    rem.append(fi);
                            }
                            coord->failedItems = rem;
                        }
                    }
                }
            }

            const bool cancelled = coord->cancelFlag.load(std::memory_order_relaxed);
            const bool paused = !cancelled && coord->pauseFlag.load(std::memory_order_relaxed);
            QString finalReason;
            QVector<LnChapterItem> finalFailed;
            {
                QMutexLocker lock(&coord->mutex);
                finalReason = coord->pauseReason;
                finalFailed = coord->failedItems;
            }
            if (paused && finalReason.isEmpty())
                finalReason = QStringLiteral("Paused by user — tap ▶ Resume anytime");

            Q_EMIT novelDownloadFinished(
                novelKey,
                coord->okCount.load(std::memory_order_relaxed),
                total,
                coord->failedCount.load(std::memory_order_relaxed),
                cancelled,
                paused,
                finalReason,
                finalFailed);
        }

        m_activeCoord.reset();
        m_inBatchDownload = false;
        Q_EMIT slotReleased(slotIdx, novelKey);
    }

    void doFetchChapterContent(const QString &libraryId,
                               const QString &pluginId,
                               const QString &novelKey,
                               const QString &chapterPath,
                               int chapterIndex,
                               const QString &requestTag,
                               bool isPrefetch) {
        // Instant 0ms offline cache hit!
        if (CalibreConfigStore::hasCachedChapterHtml(novelKey, chapterPath)) {
            const QString cached = CalibreConfigStore::loadCachedChapterHtml(novelKey, chapterPath);
            if (!cached.isEmpty()) {
                if (isPrefetch)
                    Q_EMIT chapterPrefetched(novelKey, chapterIndex, chapterPath, true, cached);
                else
                    Q_EMIT chapterContentLoaded(novelKey, chapterIndex, chapterPath, requestTag, true, cached, {});
                return;
            }
        }

        QString err;
        const QString vmKey = ensurePluginLoaded(libraryId, pluginId, &err);
        if (vmKey.isEmpty()) {
            if (isPrefetch)
                Q_EMIT chapterPrefetched(novelKey, chapterIndex, chapterPath, false, {});
            else
                Q_EMIT chapterContentLoaded(novelKey, chapterIndex, chapterPath, requestTag, false, {}, err);
            return;
        }

        QJsonArray args;
        args.append(chapterPath);
        const QString resJson = invokePluginMethod(libraryId, vmKey, QStringLiteral("parseChapter"), args, &err);
        if (!err.isEmpty()) {
            if (isPrefetch)
                Q_EMIT chapterPrefetched(novelKey, chapterIndex, chapterPath, false, {});
            else
                Q_EMIT chapterContentLoaded(novelKey, chapterIndex, chapterPath, requestTag, false, {}, err);
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(QByteArrayLiteral("{\"v\":") + resJson.toUtf8() + QByteArrayLiteral("}"));
        const QString html = doc.object().value(QStringLiteral("v")).toString();
        if (!html.isEmpty())
            CalibreConfigStore::saveCachedChapterHtml(novelKey, chapterPath, html);

        if (isPrefetch)
            Q_EMIT chapterPrefetched(novelKey, chapterIndex, chapterPath, !html.isEmpty(), html);
        else
            Q_EMIT chapterContentLoaded(novelKey, chapterIndex, chapterPath, requestTag, !html.isEmpty(), html,
                                        html.isEmpty() ? QStringLiteral("Plugin returned empty chapter HTML") : QString());
    }

Q_SIGNALS:
    void repositoryLoaded(const QString &libraryId,
                          const QString &repoUrl,
                          bool ok,
                          const QVector<duoread::LnPluginMeta> &plugins,
                          const QString &error);
    void pluginInstalled(const QString &libraryId,
                         bool ok,
                         const duoread::LnPluginMeta &plugin,
                         const QString &error);
    void pluginUninstalled(const QString &libraryId, const QString &pluginId);
    void novelsListed(const QString &libraryId,
                      const QString &pluginId,
                      const QString &mode,
                      int pageNo,
                      bool ok,
                      const QVector<duoread::LnNovel> &novels,
                      const QString &error);
    void globalBrowseChunk(const QString &libraryId,
                           const QString &pluginId,
                           const QString &pluginName,
                           int pageNo,
                           bool showLatest,
                           const QVector<duoread::LnNovel> &novels);
    void globalBrowseFinished(const QString &libraryId,
                              int pageNo,
                              bool showLatest,
                              int totalNovels,
                              int okSources,
                              int failedSources);
    void globalSearchChunk(const QString &libraryId,
                           const QString &pluginId,
                           const QString &pluginName,
                           const QVector<duoread::LnNovel> &novels);
    void globalSearchFinished(const QString &libraryId, int totalMatches);
    void novelDetailsLoaded(const QString &libraryId,
                            const QString &pluginId,
                            bool ok,
                            const duoread::LnNovel &novel,
                            const QString &error);
    void chapterContentLoaded(const QString &novelKey,
                              int chapterIndex,
                              const QString &chapterPath,
                              const QString &requestTag,
                              bool ok,
                              const QString &html,
                              const QString &error);
    void chapterPrefetched(const QString &novelKey,
                           int chapterIndex,
                           const QString &chapterPath,
                           bool ok,
                           const QString &html);
    void novelDownloadProgress(const QString &novelKey,
                               int doneCount,
                               int totalCount,
                               int skippedCached,
                               int failedCount,
                               int retriesUsed,
                               int activeWorkers,
                               bool throttled,
                               const QString &statusNote);
    void novelDownloadFinished(const QString &novelKey,
                               int okCount,
                               int totalCount,
                               int failedCount,
                               bool cancelled,
                               bool paused,
                               const QString &pauseReason,
                               const QVector<duoread::LnChapterItem> &failedChapters);
    void slotReleased(int slotIndex, const QString &novelKey);
    void novelHealthProbed(const QString &novelKey,
                           bool broken,
                           const QString &reason);
    void novelHealthProbeProgress(int doneCount,
                                  int totalCount,
                                  int brokenCount);
    void novelHealthProbeFinished(int checkedCount,
                                  int brokenCount,
                                  bool cancelled);
    void migrationCandidatesLoaded(const QString &libraryId,
                                   const QString &titleQuery,
                                   const QVector<duoread::LnNovel> &candidates);

private:
    QNetworkAccessManager *m_nam = nullptr;
    JSRuntime *m_rt = nullptr;
    JSContext *m_ctx = nullptr;
    QSet<QString> m_loadedPlugins;
    QString m_activeStorageLibId;
    bool m_allowSelfSignedSsl = false;
    bool m_inBatchDownload = false;
    std::shared_ptr<BatchCoordinator> m_activeCoord;
    int m_lastHttpStatus = 0;
    int m_lastRetryAfterSec = 0;
    QNetworkReply::NetworkError m_lastNetError = QNetworkReply::NoError;
    QString m_lastNetErrorStr;
    std::atomic<bool> m_cancelBatch{false};
    std::atomic<bool> m_pauseBatch{false};
    std::atomic<bool> m_cancelProbes{false};

    void ensureNetwork() {
        if (!m_nam) {
            m_nam = new QNetworkAccessManager(this);
            m_nam->setCookieJar(new QNetworkCookieJar(m_nam));
        }
    }

    static JSValue jsHttpFetch(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<LnReaderWorker *>(JS_GetContextOpaque(ctx));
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

    static JSValue jsStorageGet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<LnReaderWorker *>(JS_GetContextOpaque(ctx));
        if (!self || argc < 2)
            return JS_NULL;
        const QString val = self->storageGet(jsToQString(ctx, argv[0]), jsToQString(ctx, argv[1]));
        if (val.isEmpty())
            return JS_NULL;
        const QByteArray u = val.toUtf8();
        return JS_NewStringLen(ctx, u.constData(), static_cast<size_t>(u.size()));
    }

    static JSValue jsStorageSet(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<LnReaderWorker *>(JS_GetContextOpaque(ctx));
        if (self && argc >= 3)
            self->storageSet(jsToQString(ctx, argv[0]), jsToQString(ctx, argv[1]), jsToQString(ctx, argv[2]));
        return JS_UNDEFINED;
    }

    static JSValue jsStorageDel(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<LnReaderWorker *>(JS_GetContextOpaque(ctx));
        if (self && argc >= 2)
            self->storageDel(jsToQString(ctx, argv[0]), jsToQString(ctx, argv[1]));
        return JS_UNDEFINED;
    }

    static JSValue jsStorageClear(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<LnReaderWorker *>(JS_GetContextOpaque(ctx));
        if (self && argc >= 1)
            self->storageClear(jsToQString(ctx, argv[0]));
        return JS_UNDEFINED;
    }

    static JSValue jsStorageKeys(JSContext *ctx, JSValueConst, int argc, JSValueConst *argv) {
        auto *self = static_cast<LnReaderWorker *>(JS_GetContextOpaque(ctx));
        if (!self || argc < 1)
            return JS_NewString(ctx, "[]");
        const QByteArray u = self->storageKeys(jsToQString(ctx, argv[0])).toUtf8();
        return JS_NewStringLen(ctx, u.constData(), static_cast<size_t>(u.size()));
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
                          JS_NewCFunction(m_ctx, &LnReaderWorker::jsHttpFetch, "__duoHttpFetch", 4));
        JS_SetPropertyStr(m_ctx, global, "__duoStorageGet",
                          JS_NewCFunction(m_ctx, &LnReaderWorker::jsStorageGet, "__duoStorageGet", 2));
        JS_SetPropertyStr(m_ctx, global, "__duoStorageSet",
                          JS_NewCFunction(m_ctx, &LnReaderWorker::jsStorageSet, "__duoStorageSet", 3));
        JS_SetPropertyStr(m_ctx, global, "__duoStorageDel",
                          JS_NewCFunction(m_ctx, &LnReaderWorker::jsStorageDel, "__duoStorageDel", 2));
        JS_SetPropertyStr(m_ctx, global, "__duoStorageClear",
                          JS_NewCFunction(m_ctx, &LnReaderWorker::jsStorageClear, "__duoStorageClear", 1));
        JS_SetPropertyStr(m_ctx, global, "__duoStorageKeys",
                          JS_NewCFunction(m_ctx, &LnReaderWorker::jsStorageKeys, "__duoStorageKeys", 1));
        JS_FreeValue(m_ctx, global);

        // Register fast pure-C++ HTML tokenizer & CSS selector engine (__duoDomQuery)
        duoshared::registerNativeDomToQuickJs(m_ctx);

        const char *shims = lnReaderRuntimeShimsJs();
        JSValue r = JS_Eval(m_ctx, shims, std::strlen(shims), "<lnreader-shims>", JS_EVAL_TYPE_GLOBAL);
        if (JS_IsException(r)) {
            if (errOut) *errOut = QStringLiteral("Shims init failed: ") + formatJsException(m_ctx);
            JS_FreeValue(m_ctx, r);
            teardownVm();
            return false;
        }
        JS_FreeValue(m_ctx, r);
        return true;
    }

    void teardownVm() {
        m_loadedPlugins.clear();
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

    bool loadPluginCodeIntoVm(const QString &libraryId,
                              const QString &pluginId,
                              const QString &rawCode,
                              QString *errOut) {
        if (!ensureVm(errOut))
            return false;
        m_activeStorageLibId = libraryId;
        const QString vmKey = libraryId + QLatin1Char(':') + pluginId;

        JSValue global = JS_GetGlobalObject(m_ctx);
        JSValue loadFn = JS_GetPropertyStr(m_ctx, global, "__duoLoadPlugin");
        const QByteArray idUtf8 = vmKey.toUtf8();
        const QByteArray codeUtf8 = rawCode.toUtf8();
        JSValue args[2] = {
            JS_NewStringLen(m_ctx, idUtf8.constData(), static_cast<size_t>(idUtf8.size())),
            JS_NewStringLen(m_ctx, codeUtf8.constData(), static_cast<size_t>(codeUtf8.size()))
        };
        JSValue res = JS_Call(m_ctx, loadFn, global, 2, args);
        JS_FreeValue(m_ctx, args[0]);
        JS_FreeValue(m_ctx, args[1]);
        JS_FreeValue(m_ctx, loadFn);
        JS_FreeValue(m_ctx, global);

        if (JS_IsException(res)) {
            if (errOut) *errOut = formatJsException(m_ctx);
            JS_FreeValue(m_ctx, res);
            return false;
        }
        JS_FreeValue(m_ctx, res);
        m_loadedPlugins.insert(vmKey);
        return true;
    }

    void unloadPluginFromVm(const QString &vmKey) {
        if (!m_ctx)
            return;
        JSValue global = JS_GetGlobalObject(m_ctx);
        JSValue fn = JS_GetPropertyStr(m_ctx, global, "__duoUnloadPlugin");
        const QByteArray k = vmKey.toUtf8();
        JSValue arg = JS_NewStringLen(m_ctx, k.constData(), static_cast<size_t>(k.size()));
        JSValue r = JS_Call(m_ctx, fn, global, 1, &arg);
        JS_FreeValue(m_ctx, arg);
        JS_FreeValue(m_ctx, r);
        JS_FreeValue(m_ctx, fn);
        JS_FreeValue(m_ctx, global);
    }

    QString ensurePluginLoaded(const QString &libraryId, const QString &pluginId, QString *errOut) {
        const QString vmKey = libraryId + QLatin1Char(':') + pluginId;
        if (m_loadedPlugins.contains(vmKey) && m_ctx)
            return vmKey;
        const QString path = CalibreConfigStore::lnReaderPluginFile(libraryId, pluginId);
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errOut) *errOut = QStringLiteral("Plugin '%1' is not installed").arg(pluginId);
            return {};
        }
        const QString code = QString::fromUtf8(f.readAll());
        if (!loadPluginCodeIntoVm(libraryId, pluginId, code, errOut))
            return {};
        return vmKey;
    }

    QString invokePluginMethod(const QString &libraryId,
                               const QString &vmKey,
                               const QString &method,
                               const QJsonArray &argsArr,
                               QString *errOut) {
        if (!ensureVm(errOut))
            return {};
        m_activeStorageLibId = libraryId;

        JSValue global = JS_GetGlobalObject(m_ctx);
        JSValue fn = JS_GetPropertyStr(m_ctx, global, "__duoInvokePlugin");
        const QByteArray kUtf8 = vmKey.toUtf8();
        const QByteArray mUtf8 = method.toUtf8();
        const QByteArray aUtf8 = QJsonDocument(argsArr).toJson(QJsonDocument::Compact);

        JSValue args[3] = {
            JS_NewStringLen(m_ctx, kUtf8.constData(), static_cast<size_t>(kUtf8.size())),
            JS_NewStringLen(m_ctx, mUtf8.constData(), static_cast<size_t>(mUtf8.size())),
            JS_NewStringLen(m_ctx, aUtf8.constData(), static_cast<size_t>(aUtf8.size()))
        };
        JSValue promise = JS_Call(m_ctx, fn, global, 3, args);
        JS_FreeValue(m_ctx, args[0]);
        JS_FreeValue(m_ctx, args[1]);
        JS_FreeValue(m_ctx, args[2]);
        JS_FreeValue(m_ctx, fn);
        JS_FreeValue(m_ctx, global);

        if (JS_IsException(promise)) {
            if (errOut) *errOut = formatJsException(m_ctx);
            JS_FreeValue(m_ctx, promise);
            return {};
        }

        pumpJobs();

        const JSPromiseStateEnum state = JS_PromiseState(m_ctx, promise);
        QString out;
        if (state == JS_PROMISE_FULFILLED) {
            JSValue val = JS_PromiseResult(m_ctx, promise);
            out = jsToQString(m_ctx, val);
            JS_FreeValue(m_ctx, val);
        } else if (state == JS_PROMISE_REJECTED) {
            JSValue rej = JS_PromiseResult(m_ctx, promise);
            if (errOut) *errOut = jsToQString(m_ctx, rej);
            JS_FreeValue(m_ctx, rej);
        } else if (state == JS_PROMISE_PENDING) {
            if (errOut) *errOut = QStringLiteral("Plugin promise did not settle for ") + method;
        } else {
            out = jsToQString(m_ctx, promise);
        }
        JS_FreeValue(m_ctx, promise);
        return out;
    }

    mutable QString m_cachedPluginsLibId;
    mutable qint64 m_cachedPluginsMtime = -1;
    mutable QHash<QString, QString> m_cachedPluginNames;
    mutable QString m_cachedSavedLibId;
    mutable qint64 m_cachedSavedMtime = -1;
    mutable QSet<QString> m_cachedSavedKeys;

    QString pluginDisplayName(const QString &libraryId, const QString &pluginId) const {
        const QString pFile = CalibreConfigStore::lnReaderInstalledPluginsFile(libraryId);
        const qint64 mtime = QFileInfo(pFile).lastModified().toMSecsSinceEpoch();
        if (m_cachedPluginsLibId != libraryId || m_cachedPluginsMtime != mtime) {
            m_cachedPluginsLibId = libraryId;
            m_cachedPluginsMtime = mtime;
            m_cachedPluginNames.clear();
            for (const auto &p : CalibreConfigStore::loadInstalledPlugins(libraryId))
                m_cachedPluginNames.insert(p.id, p.name);
        }
        return m_cachedPluginNames.value(pluginId, pluginId);
    }

    QVector<LnNovel> parseNovelListJson(const QString &libraryId,
                                        const QString &pluginId,
                                        const QString &jsonStr) const {
        QVector<LnNovel> out;
        const QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8());
        QJsonArray arr;
        if (doc.isArray())
            arr = doc.array();
        else if (doc.isObject() && doc.object().value(QStringLiteral("novels")).isArray())
            arr = doc.object().value(QStringLiteral("novels")).toArray();

        const QString pName = pluginDisplayName(libraryId, pluginId);
        const QString nFile = CalibreConfigStore::lnReaderLibraryNovelsFile(libraryId);
        const qint64 nMtime = QFileInfo(nFile).lastModified().toMSecsSinceEpoch();
        if (m_cachedSavedLibId != libraryId || m_cachedSavedMtime != nMtime) {
            m_cachedSavedLibId = libraryId;
            m_cachedSavedMtime = nMtime;
            m_cachedSavedKeys.clear();
            for (const auto &s : CalibreConfigStore::loadLnNovels(libraryId))
                m_cachedSavedKeys.insert(s.uniqueKey());
        }

        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            LnNovel n;
            n.libraryId = libraryId;
            n.pluginId = pluginId;
            n.pluginName = CalibreConfigStore::cleanScrapedText(pName);
            n.name = CalibreConfigStore::cleanScrapedText(o.value(QStringLiteral("name")).toString());
            n.path = o.value(QStringLiteral("path")).toString().trimmed();
            if (n.path.isEmpty())
                n.path = o.value(QStringLiteral("url")).toString().trimmed();
            n.cover = o.value(QStringLiteral("cover")).toString().trimmed();
            if (n.path.isEmpty())
                continue;
            n.inLibrary = m_cachedSavedKeys.contains(n.uniqueKey());
            out.append(n);
        }
        return out;
    }

    QJsonObject loadPluginStorageObj(const QString &libraryId, const QString &pluginId) const {
        QFile f(CalibreConfigStore::lnReaderPluginStorageFile(libraryId, pluginId));
        if (!f.open(QIODevice::ReadOnly))
            return {};
        return QJsonDocument::fromJson(f.readAll()).object();
    }

    void savePluginStorageObj(const QString &libraryId, const QString &pluginId, const QJsonObject &obj) const {
        const QString p = CalibreConfigStore::lnReaderPluginStorageFile(libraryId, pluginId);
        QSaveFile f(p);
        if (f.open(QIODevice::WriteOnly)) {
            const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
            if (f.write(bytes) == bytes.size())
                f.commit();
        }
    }
};

// ---------------------------------------------------------------------------
// Public UI-Thread Facade
// ---------------------------------------------------------------------------

LnReaderEngine::LnReaderEngine(QObject *parent) : QObject(parent) {
    qRegisterMetaType<duoread::LnPluginMeta>("duoread::LnPluginMeta");
    qRegisterMetaType<QVector<duoread::LnPluginMeta>>("QVector<duoread::LnPluginMeta>");
    qRegisterMetaType<duoread::LnNovel>("duoread::LnNovel");
    qRegisterMetaType<QVector<duoread::LnNovel>>("QVector<duoread::LnNovel>");
    qRegisterMetaType<duoread::LnChapterItem>("duoread::LnChapterItem");
    qRegisterMetaType<QVector<duoread::LnChapterItem>>("QVector<duoread::LnChapterItem>");

    m_worker = new LnReaderWorker();
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);

    connect(m_worker, &LnReaderWorker::repositoryLoaded, this, &LnReaderEngine::repositoryLoaded);
    connect(m_worker, &LnReaderWorker::pluginInstalled, this, &LnReaderEngine::pluginInstalled);
    connect(m_worker, &LnReaderWorker::pluginUninstalled, this, &LnReaderEngine::pluginUninstalled);
    connect(m_worker, &LnReaderWorker::novelsListed, this, &LnReaderEngine::novelsListed);
    connect(m_worker, &LnReaderWorker::globalBrowseChunk, this, &LnReaderEngine::globalBrowseChunk);
    connect(m_worker, &LnReaderWorker::globalBrowseFinished, this, &LnReaderEngine::globalBrowseFinished);
    connect(m_worker, &LnReaderWorker::globalSearchChunk, this, &LnReaderEngine::globalSearchChunk);
    connect(m_worker, &LnReaderWorker::globalSearchFinished, this, &LnReaderEngine::globalSearchFinished);
    connect(m_worker, &LnReaderWorker::novelDetailsLoaded, this, &LnReaderEngine::novelDetailsLoaded);
    connect(m_worker, &LnReaderWorker::chapterContentLoaded, this, &LnReaderEngine::chapterContentLoaded);
    connect(m_worker, &LnReaderWorker::chapterPrefetched, this, &LnReaderEngine::chapterPrefetched);
    connect(m_worker, &LnReaderWorker::novelDownloadProgress, this, &LnReaderEngine::novelDownloadProgress);
    connect(m_worker, &LnReaderWorker::novelDownloadFinished, this, &LnReaderEngine::novelDownloadFinished);
    connect(m_worker, &LnReaderWorker::novelHealthProbed, this, &LnReaderEngine::novelHealthProbed);
    connect(m_worker, &LnReaderWorker::novelHealthProbeProgress, this, &LnReaderEngine::novelHealthProbeProgress);
    connect(m_worker, &LnReaderWorker::novelHealthProbeFinished, this, &LnReaderEngine::novelHealthProbeFinished);
    connect(m_worker, &LnReaderWorker::migrationCandidatesLoaded, this, &LnReaderEngine::migrationCandidatesLoaded);

    m_dlSlots.resize(kMaxDownloadSlots);
    m_thread.start();
}

LnReaderEngine::~LnReaderEngine() {
    cancelDownloadAll();
    if (m_worker) {
        m_worker->requestCancelBatch();
        m_worker->requestCancelProbes();
    }
    for (auto &slot : m_dlSlots) {
        if (slot.worker)
            slot.worker->requestCancelBatch();
    }
    for (auto &slot : m_dlSlots) {
        if (slot.thread) {
            slot.thread->quit();
            slot.thread->wait(3000);
            delete slot.thread;
            slot.thread = nullptr;
            slot.worker = nullptr;
        }
    }
    m_thread.quit();
    m_thread.wait(3000);
}

void LnReaderEngine::ensureDownloadSlot(int idx) {
    if (idx < 0 || idx >= m_dlSlots.size())
        return;
    DownloadSlot &slot = m_dlSlots[idx];
    if (slot.thread && slot.worker)
        return;

    slot.thread = new QThread();
    slot.worker = new LnReaderWorker();
    slot.worker->moveToThread(slot.thread);
    connect(slot.thread, &QThread::finished, slot.worker, &QObject::deleteLater);
    connect(slot.worker, &LnReaderWorker::chapterPrefetched, this, &LnReaderEngine::chapterPrefetched);
    connect(slot.worker, &LnReaderWorker::novelDownloadProgress, this, &LnReaderEngine::novelDownloadProgress);
    connect(slot.worker, &LnReaderWorker::novelDownloadFinished, this,
            [this](const QString &novelKey, int okCount, int totalCount, int failedCount,
                   bool cancelled, bool paused, const QString &pauseReason,
                   const QVector<duoread::LnChapterItem> &failedChapters) {
                m_activeBatches.remove(novelKey);
                Q_EMIT novelDownloadFinished(novelKey, okCount, totalCount, failedCount,
                                             cancelled, paused, pauseReason, failedChapters);
            });
    connect(slot.worker, &LnReaderWorker::slotReleased, this, [this](int slotIdx, const QString &) {
        if (slotIdx >= 0 && slotIdx < m_dlSlots.size()) {
            m_dlSlots[slotIdx].busy = false;
            m_dlSlots[slotIdx].activeNovelKey.clear();
        }
    });
    slot.thread->start();
    if (m_allowSelfSignedSsl)
        QMetaObject::invokeMethod(slot.worker, "setAllowSelfSignedSsl", Qt::QueuedConnection, Q_ARG(bool, true));
}

void LnReaderEngine::setAllowSelfSignedSsl(bool allow) {
    m_allowSelfSignedSsl = allow;
    QMetaObject::invokeMethod(m_worker, "setAllowSelfSignedSsl", Qt::QueuedConnection, Q_ARG(bool, allow));
    for (const auto &slot : m_dlSlots) {
        if (slot.worker)
            QMetaObject::invokeMethod(slot.worker, "setAllowSelfSignedSsl", Qt::QueuedConnection, Q_ARG(bool, allow));
    }
}

void LnReaderEngine::fetchRepository(const QString &libraryId, const QString &repoUrl) {
    QMetaObject::invokeMethod(m_worker, "doFetchRepository", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, repoUrl));
}

void LnReaderEngine::installPlugin(const QString &libraryId, const LnPluginMeta &meta) {
    QMetaObject::invokeMethod(m_worker, "doInstallPlugin", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(duoread::LnPluginMeta, meta));
}

void LnReaderEngine::uninstallPlugin(const QString &libraryId, const QString &pluginId) {
    QMetaObject::invokeMethod(m_worker, "doUninstallPlugin", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, pluginId));
}

void LnReaderEngine::fetchPopularNovels(const QString &libraryId,
                                        const QString &pluginId,
                                        int pageNo,
                                        bool showLatest) {
    if (m_worker) m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doFetchPopularNovels", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, pluginId),
                              Q_ARG(int, pageNo), Q_ARG(bool, showLatest));
}

void LnReaderEngine::globalBrowse(const QString &libraryId, int pageNo, bool showLatest) {
    if (m_worker) m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doGlobalBrowse", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(int, pageNo),
                              Q_ARG(bool, showLatest));
}

void LnReaderEngine::searchNovels(const QString &libraryId,
                                  const QString &pluginId,
                                  const QString &query,
                                  int pageNo) {
    if (m_worker) m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doSearchNovels", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, pluginId),
                              Q_ARG(QString, query), Q_ARG(int, pageNo));
}

void LnReaderEngine::globalSearch(const QString &libraryId, const QString &query) {
    if (m_worker) m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doGlobalSearch", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, query));
}

void LnReaderEngine::fetchNovelDetails(const QString &libraryId,
                                       const QString &pluginId,
                                       const QString &novelPath) {
    if (m_worker) m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doFetchNovelDetails", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, pluginId),
                              Q_ARG(QString, novelPath));
}

void LnReaderEngine::fetchChapterContent(const QString &libraryId,
                                         const QString &pluginId,
                                         const QString &novelKey,
                                         const QString &chapterPath,
                                         int chapterIndex,
                                         const QString &requestTag) {
    if (m_worker) m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doFetchChapterContent", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, pluginId),
                              Q_ARG(QString, novelKey), Q_ARG(QString, chapterPath),
                              Q_ARG(int, chapterIndex), Q_ARG(QString, requestTag),
                              Q_ARG(bool, false));
}

void LnReaderEngine::prefetchChapter(const QString &libraryId,
                                     const QString &pluginId,
                                     const QString &novelKey,
                                     const QString &chapterPath,
                                     int chapterIndex) {
    QMetaObject::invokeMethod(m_worker, "doFetchChapterContent", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId), Q_ARG(QString, pluginId),
                              Q_ARG(QString, novelKey), Q_ARG(QString, chapterPath),
                              Q_ARG(int, chapterIndex), Q_ARG(QString, QStringLiteral("prefetch")),
                              Q_ARG(bool, true));
}

int LnReaderEngine::activeDownloadSlotCount() const {
    int n = 0;
    for (const auto &s : m_dlSlots) {
        if (s.busy)
            ++n;
    }
    return n;
}

int LnReaderEngine::freeDownloadSlotCount() const {
    return std::max(0, static_cast<int>(m_dlSlots.size()) - activeDownloadSlotCount());
}

void LnReaderEngine::downloadAllChapters(const QString &libraryId,
                                         const QString &pluginId,
                                         const QString &novelKey,
                                         const QVector<LnChapterItem> &chapters,
                                         int maxWorkers) {
    if (chapters.isEmpty() || novelKey.isEmpty() || m_activeBatches.contains(novelKey))
        return;

    QVector<int> chosenSlots;
    const int desired = std::clamp(maxWorkers, 1, std::min(kMaxDownloadSlots, static_cast<int>(chapters.size())));
    for (int i = 0; i < m_dlSlots.size() && chosenSlots.size() < desired; ++i) {
        if (!m_dlSlots.at(i).busy)
            chosenSlots.append(i);
    }
    if (chosenSlots.isEmpty())
        return;

    auto coord = std::make_shared<BatchCoordinator>();
    coord->libraryId = libraryId;
    coord->pluginId = pluginId;
    coord->novelKey = novelKey;
    coord->chapters = chapters;
    coord->total = chapters.size();
    coord->remainingWorkers.store(chosenSlots.size(), std::memory_order_relaxed);
    coord->adaptiveDelayMs.store(chosenSlots.size() > 1 ? 180 : 120, std::memory_order_relaxed);
    m_activeBatches.insert(novelKey, coord);

    for (int rank = 0; rank < chosenSlots.size(); ++rank) {
        const int sIdx = chosenSlots.at(rank);
        ensureDownloadSlot(sIdx);
        DownloadSlot &slot = m_dlSlots[sIdx];
        slot.busy = true;
        slot.activeNovelKey = novelKey;
        LnReaderWorker *w = slot.worker;
        QMetaObject::invokeMethod(
            w,
            [w, coord, rank, sIdx]() { w->runCoordinatedBatch(coord, rank, sIdx); },
            Qt::QueuedConnection);
    }
}

void LnReaderEngine::pauseDownload(const QString &novelKey) {
    if (novelKey.isEmpty()) {
        for (auto it = m_activeBatches.begin(); it != m_activeBatches.end(); ++it) {
            if (it.value())
                it.value()->pauseFlag.store(true, std::memory_order_relaxed);
        }
        return;
    }
    if (auto coord = m_activeBatches.value(novelKey))
        coord->pauseFlag.store(true, std::memory_order_relaxed);
}

void LnReaderEngine::cancelDownload(const QString &novelKey) {
    if (novelKey.isEmpty()) {
        for (auto it = m_activeBatches.begin(); it != m_activeBatches.end(); ++it) {
            if (it.value())
                it.value()->cancelFlag.store(true, std::memory_order_relaxed);
        }
        return;
    }
    if (auto coord = m_activeBatches.value(novelKey))
        coord->cancelFlag.store(true, std::memory_order_relaxed);
}

void LnReaderEngine::pauseDownloadAll() {
    pauseDownload({});
}

void LnReaderEngine::cancelDownloadAll() {
    cancelDownload({});
}

void LnReaderEngine::probeDiscoverNovels(const QString &libraryId, const QVector<LnNovel> &novels) {
    if (novels.isEmpty())
        return;
    if (m_worker)
        m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doProbeNovelsHealth", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId),
                              Q_ARG(QVector<duoread::LnNovel>, novels));
}

void LnReaderEngine::cancelDiscoverProbes() {
    if (m_worker)
        m_worker->requestCancelProbes();
}

void LnReaderEngine::searchMigrationCandidates(const QString &libraryId,
                                               const QString &excludePluginId,
                                               const QString &titleQuery) {
    if (m_worker)
        m_worker->requestCancelProbes();
    QMetaObject::invokeMethod(m_worker, "doSearchMigrationCandidates", Qt::QueuedConnection,
                              Q_ARG(QString, libraryId),
                              Q_ARG(QString, excludePluginId),
                              Q_ARG(QString, titleQuery));
}

double LnReaderEngine::extractChapterNumber(const QString &chapterTitle, double explicitNumber) {
    if (explicitNumber > 0.0)
        return explicitNumber;
    const QString s = chapterTitle.trimmed();
    if (s.isEmpty())
        return -1.0;

    // Prefer explicit chapter markers: "Chapter 42.5", "Ch. 42", "Ch 42", "Ep. 12", "Episode 12", "#42"
    static const QRegularExpression chMarkerRe(
        QStringLiteral("(?:chapter|chap|ch\\.?|episode|ep\\.?|#)\\s*(\\d+(?:\\.\\d+)?)"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m1 = chMarkerRe.match(s);
    if (m1.hasMatch()) {
        bool ok = false;
        const double v = m1.captured(1).toDouble(&ok);
        if (ok)
            return v;
    }

    // Fallback: leading number like "42 - Dawn" or "042: Title"
    static const QRegularExpression leadNumRe(QStringLiteral("^\\s*(\\d+(?:\\.\\d+)?)\\b"));
    const QRegularExpressionMatch m2 = leadNumRe.match(s);
    if (m2.hasMatch()) {
        bool ok = false;
        const double v = m2.captured(1).toDouble(&ok);
        if (ok)
            return v;
    }

    // Last numeric token in title (ignoring "Book 1" / "Vol 2" when another number exists)
    static const QRegularExpression anyNumRe(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    auto it = anyNumRe.globalMatch(s);
    double lastNum = -1.0;
    while (it.hasNext()) {
        const auto m = it.next();
        bool ok = false;
        const double v = m.captured(1).toDouble(&ok);
        if (ok)
            lastNum = v;
    }
    return lastNum;
}

int LnReaderEngine::fuzzyMatchChapterIndex(const QVector<LnChapterItem> &targetChapters,
                                           const LnChapterItem &sourceChapter,
                                           int fallbackIndex) {
    if (targetChapters.isEmpty())
        return 0;

    const double srcNum = extractChapterNumber(sourceChapter.name, sourceChapter.chapterNumber);
    if (srcNum >= 0.0) {
        int bestExact = -1;
        int bestClose = -1;
        double bestDelta = 1e9;
        for (int i = 0; i < targetChapters.size(); ++i) {
            const double tNum = extractChapterNumber(targetChapters.at(i).name, targetChapters.at(i).chapterNumber);
            if (tNum < 0.0)
                continue;
            const double d = std::fabs(tNum - srcNum);
            if (d < 0.001) {
                bestExact = i;
                break;
            }
            if (d < bestDelta) {
                bestDelta = d;
                bestClose = i;
            }
        }
        if (bestExact >= 0)
            return bestExact;
        if (bestClose >= 0 && bestDelta <= 2.0)
            return bestClose;
    }

    // Fallback: normalized title similarity
    const QString srcName = sourceChapter.name.trimmed().toLower();
    if (!srcName.isEmpty()) {
        for (int i = 0; i < targetChapters.size(); ++i) {
            const QString tName = targetChapters.at(i).name.trimmed().toLower();
            if (!tName.isEmpty() && (tName == srcName || tName.contains(srcName) || srcName.contains(tName)))
                return i;
        }
    }

    return std::clamp(fallbackIndex, 0, static_cast<int>(targetChapters.size()) - 1);
}

} // namespace duoread

#include "lnreader_engine.moc"
