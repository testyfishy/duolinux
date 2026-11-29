#include "abs_client.h"
#include "abs_config.h"
#include "duo_osk.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace duobooks {

namespace {

constexpr int kCoverCacheMaxBytes = 48 * 1024 * 1024;

QString extForMimeOrUrl(const QString &mime, const QString &url) {
    const QString m = mime.toLower();
    if (m.contains(QLatin1String("mp4")) || m.contains(QLatin1String("m4a")) || m.contains(QLatin1String("aac")))
        return QStringLiteral(".m4a");
    if (m.contains(QLatin1String("mpeg")) || m.contains(QLatin1String("mp3")))
        return QStringLiteral(".mp3");
    if (m.contains(QLatin1String("ogg")) || m.contains(QLatin1String("opus")))
        return QStringLiteral(".ogg");
    if (m.contains(QLatin1String("flac")))
        return QStringLiteral(".flac");
    if (url.contains(QLatin1String(".m4b"), Qt::CaseInsensitive))
        return QStringLiteral(".m4b");
    if (url.contains(QLatin1String(".mp3"), Qt::CaseInsensitive))
        return QStringLiteral(".mp3");
    return QStringLiteral(".m4a");
}

} // namespace

AbsClient::AbsClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_coverCache(kCoverCacheMaxBytes) {}

void AbsClient::setConfig(const AbsConfig &cfg) {
    m_config = cfg;
    m_config.serverUrl = normalizeUrl(m_config.serverUrl);
}

QString AbsClient::normalizeUrl(const QString &rawUrl) {
    QString url = rawUrl.trimmed();
    if (url.isEmpty())
        return {};
    if (!url.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
        !url.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        url.prepend(QStringLiteral("http://"));
    }
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    return url;
}

QNetworkRequest AbsClient::makeRequest(const QString &urlStr,
                                       bool includeToken,
                                       bool sendJsonBody,
                                       bool isImage) const {
    QNetworkRequest req{QUrl(urlStr)};
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    if (includeToken && !m_config.token.isEmpty())
        req.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(m_config.token).toUtf8());
    if (sendJsonBody)
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setRawHeader("Accept", isImage ? "image/*, */*" : "application/json");
    return req;
}

QString AbsClient::replyError(QNetworkReply *reply, const QByteArray &body) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString trimmed = QString::fromUtf8(body).trimmed();
    if (status > 0) {
        if (!trimmed.isEmpty() && trimmed.size() < 200)
            return QStringLiteral("HTTP %1: %2").arg(status).arg(trimmed);
        return QStringLiteral("HTTP %1: %2").arg(status).arg(reply->errorString());
    }
    return reply->errorString();
}

void AbsClient::ingestUserObject(const QJsonObject &userObj) {
    m_progressByItem.clear();
    m_bookmarksByItem.clear();

    for (const auto &v : userObj.value(QStringLiteral("mediaProgress")).toArray()) {
        const auto o = v.toObject();
        const QString lid = o.value(QStringLiteral("libraryItemId")).toString();
        if (lid.isEmpty())
            continue;
        ProgressEntry pe;
        pe.currentTime = o.value(QStringLiteral("currentTime")).toDouble(0.0);
        pe.progress = o.value(QStringLiteral("progress")).toDouble(0.0);
        pe.isFinished = o.value(QStringLiteral("isFinished")).toBool(false);
        m_progressByItem.insert(lid, pe);
    }

    for (const auto &v : userObj.value(QStringLiteral("bookmarks")).toArray()) {
        const auto o = v.toObject();
        AbsBookmark bm;
        bm.libraryItemId = o.value(QStringLiteral("libraryItemId")).toString();
        bm.title = o.value(QStringLiteral("title")).toString();
        bm.timeSec = o.value(QStringLiteral("time")).toDouble(0.0);
        if (o.contains(QStringLiteral("time")))
            bm.rawTimeStr = o.value(QStringLiteral("time")).toVariant().toString();
        bm.createdAtMs = static_cast<qint64>(o.value(QStringLiteral("createdAt")).toDouble(0.0));
        if (!bm.libraryItemId.isEmpty())
            m_bookmarksByItem[bm.libraryItemId].append(bm);
    }
}

void AbsClient::pingServer(const QString &rawUrl) {
    const QStringList candidates = duoshared::buildServerUrlCandidates(rawUrl);
    if (candidates.isEmpty()) {
        Q_EMIT serverPinged(false, {}, QStringLiteral("Enter an Audiobookshelf server URL"));
        return;
    }
    pingCandidates(candidates, 0, {});
}

void AbsClient::pingCandidates(const QStringList &candidates, int index, const QString &firstError) {
    if (index < 0 || index >= candidates.size()) {
        Q_EMIT serverPinged(false, {}, firstError);
        return;
    }

    const QString candidate = candidates.at(index);
    QNetworkRequest req = makeRequest(candidate + QStringLiteral("/ping"), false);
    req.setTransferTimeout(6000);

    auto *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, candidates, index, candidate, firstError]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        const QUrl finalUrl = reply->url();
        reply->deleteLater();

        QString failReason = err;
        if (okNet) {
            const auto doc = QJsonDocument::fromJson(body);
            const bool success = doc.isObject() ? doc.object().value(QStringLiteral("success")).toBool(true) : true;
            if (success) {
                QString resolved = finalUrl.toString();
                const QString suffix = QStringLiteral("/ping");
                if (resolved.endsWith(suffix, Qt::CaseInsensitive))
                    resolved.chop(suffix.size());
                resolved = normalizeUrl(resolved);
                if (resolved.isEmpty())
                    resolved = candidate;
                Q_EMIT serverPinged(true, resolved, QStringLiteral("Audiobookshelf server reachable"));
                return;
            }
            failReason = QStringLiteral("Server ping returned success=false");
        }

        const QString primaryErr = firstError.isEmpty() ? QStringLiteral("%1 (%2)").arg(candidate, failReason) : firstError;
        if (index + 1 < candidates.size()) {
            pingCandidates(candidates, index + 1, primaryErr);
            return;
        }
        Q_EMIT serverPinged(false, candidate, primaryErr);
    });
}

void AbsClient::login(const QString &serverUrl, const QString &username, const QString &password) {
    const QString baseUrl = normalizeUrl(serverUrl);
    QJsonObject payload;
    payload.insert(QStringLiteral("username"), username);
    payload.insert(QStringLiteral("password"), password);

    auto *reply = m_nam->post(makeRequest(baseUrl + QStringLiteral("/login"), false, true),
                              QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, baseUrl]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();

        if (!okNet) {
            Q_EMIT authenticated(false, {}, {}, {}, err);
            return;
        }

        const auto root = QJsonDocument::fromJson(body).object();
        const auto userObj = root.value(QStringLiteral("user")).toObject();
        QString tok = userObj.value(QStringLiteral("token")).toString();
        if (tok.isEmpty())
            tok = userObj.value(QStringLiteral("accessToken")).toString();
        if (tok.isEmpty())
            tok = root.value(QStringLiteral("accessToken")).toString();
        const QString uid = userObj.value(QStringLiteral("id")).toString();
        const QString uname = userObj.value(QStringLiteral("username")).toString();
        if (tok.isEmpty() || uid.isEmpty()) {
            Q_EMIT authenticated(false, {}, {}, {}, QStringLiteral("Missing user token in /login response"));
            return;
        }

        m_config.serverUrl = baseUrl;
        m_config.token = tok;
        m_config.userId = uid;
        m_config.username = uname;
        if (m_config.deviceId.isEmpty())
            m_config.deviceId = QStringLiteral("duobooks-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12));
        ingestUserObject(userObj);
        Q_EMIT authenticated(true, uid, uname, tok, {});
    });
}

void AbsClient::refreshUserProgress() {
    if (!m_config.hasSession())
        return;

    auto *reply = m_nam->post(makeRequest(m_config.serverUrl + QStringLiteral("/api/authorize")), QByteArray{});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!okNet)
            return;
        const auto root = QJsonDocument::fromJson(body).object();
        const auto userObj = root.value(QStringLiteral("user")).toObject();
        if (!userObj.isEmpty())
            ingestUserObject(userObj);
    });
}

void AbsClient::authorize() {
    if (!m_config.hasSession())
        return;

    auto *reply = m_nam->post(makeRequest(m_config.serverUrl + QStringLiteral("/api/authorize")), QByteArray{});
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT authenticated(false, {}, {}, {}, err);
            return;
        }
        const auto root = QJsonDocument::fromJson(body).object();
        const auto userObj = root.value(QStringLiteral("user")).toObject();
        ingestUserObject(userObj);
        const QString uid = userObj.value(QStringLiteral("id")).toString(m_config.userId);
        const QString uname = userObj.value(QStringLiteral("username")).toString(m_config.username);
        Q_EMIT authenticated(true, uid, uname, m_config.token, {});
    });
}

void AbsClient::fetchLibraries() {
    if (!m_config.hasSession())
        return;

    auto *reply = m_nam->get(makeRequest(m_config.serverUrl + QStringLiteral("/api/libraries")));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT librariesLoaded(false, {}, err);
            return;
        }
        QVector<AbsLibrary> libs;
        const auto arr = QJsonDocument::fromJson(body).object().value(QStringLiteral("libraries")).toArray();
        for (const auto &v : arr) {
            const auto o = v.toObject();
            AbsLibrary lib;
            lib.id = o.value(QStringLiteral("id")).toString();
            lib.name = o.value(QStringLiteral("name")).toString();
            lib.mediaType = o.value(QStringLiteral("mediaType")).toString(QStringLiteral("book"));
            if (!lib.id.isEmpty())
                libs.append(lib);
        }
        Q_EMIT librariesLoaded(true, libs, {});
    });
}

void AbsClient::fetchInProgress() {
    if (!m_config.hasSession())
        return;

    auto *reply = m_nam->get(makeRequest(m_config.serverUrl + QStringLiteral("/api/me/items-in-progress")));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT inProgressLoaded(false, {}, err);
            return;
        }
        QVector<AbsBookItem> items;
        const auto arr = QJsonDocument::fromJson(body).object().value(QStringLiteral("libraryItems")).toArray();
        for (const auto &v : arr)
            items.append(parseBookObject(v.toObject()));
        Q_EMIT inProgressLoaded(true, items, {});
    });
}

void AbsClient::fetchLibraryItems(const QString &libraryId, int page) {
    if (!m_config.hasSession() || libraryId.isEmpty())
        return;
    fetchLibraryItemsPage(libraryId, std::max(0, page), {});
}

void AbsClient::fetchLibraryItemsPage(const QString &libraryId, int page, QVector<AbsBookItem> accumulated) {
    if (!m_config.hasSession() || libraryId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/api/libraries/%2/items?limit=200&page=%3&minified=0")
                            .arg(m_config.serverUrl, libraryId)
                            .arg(page);
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, libraryId, page, accumulated = std::move(accumulated)]() mutable {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            if (!accumulated.isEmpty()) {
                Q_EMIT libraryItemsLoaded(libraryId, true, accumulated, {});
                return;
            }
            Q_EMIT libraryItemsLoaded(libraryId, false, {}, err);
            return;
        }
        const auto obj = QJsonDocument::fromJson(body).object();
        const auto arr = obj.value(QStringLiteral("results")).toArray();
        const int total = obj.value(QStringLiteral("total")).toInt(arr.size());
        for (const auto &v : arr)
            accumulated.append(parseBookObject(v.toObject()));
        if (!arr.isEmpty() && accumulated.size() < total && page + 1 < 10) {
            fetchLibraryItemsPage(libraryId, page + 1, std::move(accumulated));
            return;
        }
        Q_EMIT libraryItemsLoaded(libraryId, true, accumulated, {});
    });
}

void AbsClient::searchLibrary(const QString &libraryId, const QString &query) {
    if (!m_config.hasSession() || libraryId.isEmpty() || query.trimmed().isEmpty())
        return;

    QUrl url(QStringLiteral("%1/api/libraries/%2/search").arg(m_config.serverUrl, libraryId));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("q"), query.trimmed());
    url.setQuery(q);

    auto *reply = m_nam->get(makeRequest(url.toString()));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT searchResultsLoaded(false, {}, err);
            return;
        }
        QVector<AbsBookItem> items;
        const auto bookArr = QJsonDocument::fromJson(body).object().value(QStringLiteral("book")).toArray();
        for (const auto &v : bookArr) {
            const auto entry = v.toObject();
            const auto li = entry.contains(QStringLiteral("libraryItem"))
                                ? entry.value(QStringLiteral("libraryItem")).toObject()
                                : entry;
            if (!li.isEmpty())
                items.append(parseBookObject(li));
        }
        Q_EMIT searchResultsLoaded(true, items, {});
    });
}

void AbsClient::fetchBookDetails(const QString &itemId) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString url = QStringLiteral("%1/api/items/%2?expanded=1&include=progress")
                            .arg(m_config.serverUrl, itemId);
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT bookDetailsLoaded(false, {}, err);
            return;
        }
        const auto book = parseBookObject(QJsonDocument::fromJson(body).object());
        Q_EMIT bookDetailsLoaded(true, book, {});
    });
}

void AbsClient::startPlaySession(const QString &itemId, const QString &episodeId) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const QString devId = m_config.deviceId.isEmpty()
                              ? QStringLiteral("duobooks-device")
                              : m_config.deviceId;
    QJsonObject devInfo;
    devInfo.insert(QStringLiteral("deviceId"), devId);
    devInfo.insert(QStringLiteral("clientName"), QStringLiteral("DuoBooks"));
    devInfo.insert(QStringLiteral("clientVersion"), QStringLiteral(DUOBOOKS_VERSION));
    devInfo.insert(QStringLiteral("deviceName"), QStringLiteral("Retroid Pocket Duo Lite"));
    devInfo.insert(QStringLiteral("manufacturer"), QStringLiteral("Retroid"));
    devInfo.insert(QStringLiteral("model"), QStringLiteral("Pocket Duo Lite"));

    QJsonArray mimes;
    for (const char *m : {"audio/mp4", "audio/mpeg", "audio/aac", "audio/flac", "audio/ogg", "audio/opus"})
        mimes.append(QString::fromLatin1(m));

    QJsonObject body;
    body.insert(QStringLiteral("deviceInfo"), devInfo);
    body.insert(QStringLiteral("forceDirectPlay"), true);
    body.insert(QStringLiteral("forceTranscode"), false);
    body.insert(QStringLiteral("supportedMimeTypes"), mimes);
    body.insert(QStringLiteral("mediaPlayer"), QStringLiteral("libmpv"));

    const QString url = episodeId.isEmpty()
                            ? QStringLiteral("%1/api/items/%2/play").arg(m_config.serverUrl, itemId)
                            : QStringLiteral("%1/api/items/%2/play/%3").arg(m_config.serverUrl, itemId, episodeId);
    auto *reply = m_nam->post(makeRequest(url, true, true), QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId, episodeId]() {
        const QByteArray raw = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, raw);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT playSessionStarted(false, {}, err);
            return;
        }

        const auto obj = QJsonDocument::fromJson(raw).object();
        const QString sessionId = obj.value(QStringLiteral("id")).toString();
        AbsBookItem book = parseBookObject(obj.value(QStringLiteral("libraryItem")).toObject());
        if (book.id.isEmpty())
            book.id = itemId;
        if (book.title.isEmpty())
            book.title = obj.value(QStringLiteral("displayTitle")).toString(itemId);
        if (book.author.isEmpty())
            book.author = obj.value(QStringLiteral("displayAuthor")).toString();
        if (obj.contains(QStringLiteral("duration")))
            book.durationSec = obj.value(QStringLiteral("duration")).toDouble(book.durationSec);

        // Parse chapters from session if libraryItem omitted them
        if (book.chapters.isEmpty()) {
            const auto chArr = obj.value(QStringLiteral("chapters")).toArray();
            for (int i = 0; i < chArr.size(); ++i) {
                const auto co = chArr[i].toObject();
                AbsChapter ch;
                ch.id = co.value(QStringLiteral("id")).toInt(i);
                ch.title = co.value(QStringLiteral("title")).toString();
                ch.startSec = co.value(QStringLiteral("start")).toDouble(0.0);
                ch.endSec = co.value(QStringLiteral("end")).toDouble(0.0);
                book.chapters.append(ch);
            }
        }

        const auto sessionTracks = parseTracksFromMediaOrSession(obj, book.id, sessionId);
        if (!sessionTracks.isEmpty())
            book.tracks = sessionTracks;

        if (book.tracks.isEmpty()) {
            Q_EMIT playSessionStarted(false, {}, QStringLiteral("No playable audio tracks returned by Audiobookshelf"));
            return;
        }

        AbsPlaybackSession sess;
        sess.sessionId = sessionId;
        sess.itemId = book.id;
        sess.episodeId = episodeId;
        sess.book = book;
        sess.startTimeSec = obj.contains(QStringLiteral("currentTime"))
                                ? obj.value(QStringLiteral("currentTime")).toDouble(0.0)
                                : book.currentTimeSec;
        sess.isOffline = false;
        sess.isLocalTest = false;
        Q_EMIT playSessionStarted(true, sess, {});
    });
}

void AbsClient::syncSession(const QString &sessionId,
                            double currentTimeSec,
                            double timeListenedSec,
                            double durationSec) {
    if (!m_config.hasSession() || sessionId.isEmpty())
        return;

    QJsonObject obj;
    obj.insert(QStringLiteral("currentTime"), std::max(0.0, currentTimeSec));
    obj.insert(QStringLiteral("timeListened"), std::max(0.0, timeListenedSec));
    if (durationSec > 0.0)
        obj.insert(QStringLiteral("duration"), durationSec);

    const QString url = QStringLiteral("%1/api/session/%2/sync").arg(m_config.serverUrl, sessionId);
    auto *reply = m_nam->post(makeRequest(url, true, true), QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void AbsClient::closeSession(const QString &sessionId,
                             double currentTimeSec,
                             double timeListenedSec,
                             double durationSec) {
    if (!m_config.hasSession() || sessionId.isEmpty())
        return;

    QJsonObject obj;
    obj.insert(QStringLiteral("currentTime"), std::max(0.0, currentTimeSec));
    obj.insert(QStringLiteral("timeListened"), std::max(0.0, timeListenedSec));
    if (durationSec > 0.0)
        obj.insert(QStringLiteral("duration"), durationSec);

    const QString url = QStringLiteral("%1/api/session/%2/close").arg(m_config.serverUrl, sessionId);
    auto *reply = m_nam->post(makeRequest(url, true, true), QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void AbsClient::updateProgressFallback(const QString &itemId, double currentTimeSec, double durationSec, bool isFinished) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    QJsonObject obj;
    obj.insert(QStringLiteral("currentTime"), std::max(0.0, currentTimeSec));
    if (durationSec > 0.0) {
        obj.insert(QStringLiteral("duration"), durationSec);
        obj.insert(QStringLiteral("progress"), std::clamp(currentTimeSec / durationSec, 0.0, 1.0));
    }
    if (isFinished)
        obj.insert(QStringLiteral("isFinished"), true);

    const QString url = QStringLiteral("%1/api/me/progress/%2").arg(m_config.serverUrl, itemId);
    auto *reply = m_nam->sendCustomRequest(makeRequest(url, true, true), "PATCH",
                                           QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
}

void AbsClient::createBookmark(const QString &itemId, double timeSec, const QString &title) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const double cleanTime = std::round(std::max(0.0, timeSec));
    const QString bmTitle = title.trimmed().isEmpty() ? QStringLiteral("Bookmark") : title.trimmed();
    QJsonObject obj;
    obj.insert(QStringLiteral("title"), bmTitle);
    obj.insert(QStringLiteral("time"), cleanTime);

    const QString url = QStringLiteral("%1/api/me/item/%2/bookmark").arg(m_config.serverUrl, itemId);
    auto *reply = m_nam->post(makeRequest(url, true, true), QJsonDocument(obj).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId, cleanTime, bmTitle]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT bookmarkCreated(false, {}, err);
            return;
        }
        const auto resObj = QJsonDocument::fromJson(body).object();
        AbsBookmark bm;
        bm.libraryItemId = itemId;
        bm.title = resObj.value(QStringLiteral("title")).toString(bmTitle);
        bm.timeSec = resObj.contains(QStringLiteral("time"))
                         ? resObj.value(QStringLiteral("time")).toDouble(cleanTime)
                         : cleanTime;
        bm.rawTimeStr = resObj.contains(QStringLiteral("time"))
                            ? resObj.value(QStringLiteral("time")).toVariant().toString()
                            : QString::number(static_cast<qint64>(cleanTime));
        bm.createdAtMs = static_cast<qint64>(resObj.value(QStringLiteral("createdAt")).toDouble(0.0));
        auto &vec = m_bookmarksByItem[itemId];
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [&bm](const AbsBookmark &existing) {
                                     return std::abs(existing.timeSec - bm.timeSec) < 0.5;
                                 }),
                  vec.end());
        vec.append(bm);
        Q_EMIT bookmarkCreated(true, bm, {});
    });
}

void AbsClient::deleteBookmark(const QString &itemId, double timeSec, const QString &rawTimeStr) {
    if (!m_config.hasSession() || itemId.isEmpty())
        return;

    const qint64 cleanInt = static_cast<qint64>(std::llround(std::max(0.0, timeSec)));
    const QString tsParam = !rawTimeStr.trimmed().isEmpty()
                                ? rawTimeStr.trimmed()
                                : QString::number(cleanInt);
    const QString url = QStringLiteral("%1/api/me/item/%2/bookmark/%3")
                            .arg(m_config.serverUrl, itemId, tsParam);
    auto *reply = m_nam->deleteResource(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, itemId, timeSec, cleanInt]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            Q_EMIT bookmarkDeleted(false, itemId, timeSec, err);
            return;
        }
        auto &vec = m_bookmarksByItem[itemId];
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [cleanInt](const AbsBookmark &b) {
                                     return static_cast<qint64>(std::llround(b.timeSec)) == cleanInt;
                                 }),
                  vec.end());
        Q_EMIT bookmarkDeleted(true, itemId, timeSec, {});
    });
}

void AbsClient::requestCover(const QString &itemId, int width) {
    if (itemId.isEmpty())
        return;

    const QString key = QStringLiteral("%1_cover_%2").arg(itemId).arg(width);
    if (QPixmap *cached = m_coverCache.object(key)) {
        Q_EMIT coverReady(key, *cached);
        return;
    }

    const QString offlineCover = AbsConfigStore::bookOfflineDir(itemId) + QStringLiteral("/cover.img");
    if (QFile::exists(offlineCover)) {
        QPixmap px(offlineCover);
        if (!px.isNull()) {
            const int cost = std::max(1, px.width() * px.height() * 4);
            m_coverCache.insert(key, new QPixmap(px), cost);
            Q_EMIT coverReady(key, px);
            return;
        }
    }

    const QString dirPath = AbsConfigStore::cacheDir();
    const QString diskPath = dirPath + QLatin1Char('/') + key + QStringLiteral(".img");
    if (QFile::exists(diskPath)) {
        QPixmap px(diskPath);
        if (!px.isNull()) {
            const int cost = std::max(1, px.width() * px.height() * 4);
            m_coverCache.insert(key, new QPixmap(px), cost);
            Q_EMIT coverReady(key, px);
            return;
        }
    }

    if (!m_config.hasSession() || m_inFlightCovers.contains(key))
        return;
    m_inFlightCovers.insert(key);

    const QString url = QStringLiteral("%1/api/items/%2/cover?width=%3")
                            .arg(m_config.serverUrl, itemId)
                            .arg(width);
    auto *reply = m_nam->get(makeRequest(url, true, false, true));
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, diskPath, dirPath]() {
        m_inFlightCovers.remove(key);
        const QByteArray bytes = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        reply->deleteLater();
        if (!okNet || bytes.isEmpty())
            return;

        QPixmap px;
        if (!px.loadFromData(bytes) || px.isNull())
            return;

        QDir().mkpath(dirPath);
        QSaveFile f(diskPath);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(bytes);
            f.commit();
        }
        const int cost = std::max(1, px.width() * px.height() * 4);
        m_coverCache.insert(key, new QPixmap(px), cost);
        Q_EMIT coverReady(key, px);
    });
}

void AbsClient::clearCoverCache() {
    m_coverCache.clear();
    QDir(AbsConfigStore::cacheDir()).removeRecursively();
}

void AbsClient::downloadBookOffline(const AbsBookItem &book) {
    if (!m_config.hasSession() || book.id.isEmpty()) {
        Q_EMIT offlineDownloadFinished(book.id, false, QStringLiteral("Offline download requires an active server session"));
        return;
    }
    if (!m_downloadingItemId.isEmpty()) {
        Q_EMIT offlineDownloadFinished(book.id, false, QStringLiteral("Another offline download is already active"));
        return;
    }
    m_downloadingItemId = book.id;

    // Expanded details fetch so we have exact track URLs and chapters
    const QString url = QStringLiteral("%1/api/items/%2?expanded=1&include=progress")
                            .arg(m_config.serverUrl, book.id);
    auto *reply = m_nam->get(makeRequest(url));
    connect(reply, &QNetworkReply::finished, this, [this, reply, book]() {
        const QByteArray body = reply->readAll();
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, body);
        reply->deleteLater();
        if (!okNet) {
            m_downloadingItemId.clear();
            Q_EMIT offlineDownloadFinished(book.id, false, err);
            return;
        }
        AbsBookItem full = parseBookObject(QJsonDocument::fromJson(body).object());
        if (full.tracks.isEmpty()) {
            m_downloadingItemId.clear();
            Q_EMIT offlineDownloadFinished(book.id, false, QStringLiteral("Book has no downloadable audio tracks"));
            return;
        }
        if (full.bookmarks.isEmpty())
            full.bookmarks = bookmarksForItem(full.id);

        const QString dirPath = AbsConfigStore::bookOfflineDir(full.id);
        QDir().mkpath(dirPath);

        const QString offlineCoverPath = dirPath + QStringLiteral("/cover.img");
        const QString coverCached = AbsConfigStore::cacheDir() + QStringLiteral("/%1_cover_400.img").arg(full.id);
        if (QFile::exists(coverCached)) {
            QFile::remove(offlineCoverPath);
            QFile::copy(coverCached, offlineCoverPath);
        } else {
            const QString coverUrl = QStringLiteral("%1/api/items/%2/cover?width=400").arg(m_config.serverUrl, full.id);
            auto *covReply = m_nam->get(makeRequest(coverUrl, true, false, true));
            connect(covReply, &QNetworkReply::finished, this, [covReply, offlineCoverPath]() {
                const QByteArray cBytes = covReply->readAll();
                const bool cOk = (covReply->error() == QNetworkReply::NoError && !cBytes.isEmpty());
                covReply->deleteLater();
                if (cOk) {
                    QSaveFile cf(offlineCoverPath);
                    if (cf.open(QIODevice::WriteOnly)) {
                        cf.write(cBytes);
                        cf.commit();
                    }
                }
            });
        }

        Q_EMIT offlineDownloadProgress(full.id, 0, full.tracks.size());
        downloadNextOfflineTrack(full, 0);
    });
}

void AbsClient::downloadNextOfflineTrack(const AbsBookItem &book, int idx) {
    if (idx >= book.tracks.size()) {
        AbsBookItem finalBook = book;
        finalBook.isDownloadedOffline = true;
        finalBook.offlineDir = AbsConfigStore::bookOfflineDir(book.id);
        m_downloadingItemId.clear();
        if (!AbsConfigStore::saveOfflineBook(finalBook)) {
            AbsConfigStore::removeOfflineBook(book.id);
            Q_EMIT offlineDownloadFinished(book.id, false, QStringLiteral("Failed to write offline metadata"));
            return;
        }
        Q_EMIT offlineDownloadFinished(book.id, true, {});
        return;
    }

    AbsBookItem updated = book;
    const auto &tr = book.tracks[idx];
    const QString ext = extForMimeOrUrl(tr.mimeType, tr.contentUrl);
    const QString dstPath = AbsConfigStore::bookOfflineDir(book.id) +
                            QStringLiteral("/track_%1%2").arg(idx, 3, 10, QLatin1Char('0')).arg(ext);
    updated.tracks[idx].localPath = dstPath;

    QString dlUrl = tr.contentUrl;
    if (dlUrl.isEmpty() && !tr.ino.isEmpty())
        dlUrl = QStringLiteral("%1/api/items/%2/file/%3").arg(m_config.serverUrl, book.id, tr.ino);
    else if (!dlUrl.startsWith(QLatin1String("http"), Qt::CaseInsensitive))
        dlUrl = m_config.serverUrl + (dlUrl.startsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) + dlUrl;

    auto *file = new QSaveFile(dstPath, this);
    if (!file->open(QIODevice::WriteOnly)) {
        delete file;
        m_downloadingItemId.clear();
        AbsConfigStore::removeOfflineBook(book.id);
        Q_EMIT offlineDownloadFinished(book.id, false, QStringLiteral("Cannot open %1 for writing").arg(dstPath));
        return;
    }

    auto *reply = m_nam->get(makeRequest(dlUrl, true, false, true));
    connect(reply, &QNetworkReply::readyRead, this, [reply, file]() {
        file->write(reply->readAll());
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, updated, idx]() {
        file->write(reply->readAll());
        const bool okNet = (reply->error() == QNetworkReply::NoError);
        const QString err = okNet ? QString() : replyError(reply, {});
        reply->deleteLater();
        if (!okNet || !file->commit()) {
            file->cancelWriting();
            delete file;
            m_downloadingItemId.clear();
            AbsConfigStore::removeOfflineBook(updated.id);
            Q_EMIT offlineDownloadFinished(updated.id, false, okNet ? QStringLiteral("Disk commit failed") : err);
            return;
        }
        delete file;
        Q_EMIT offlineDownloadProgress(updated.id, idx + 1, updated.tracks.size());
        downloadNextOfflineTrack(updated, idx + 1);
    });
}

QVector<AbsBookmark> AbsClient::bookmarksForItem(const QString &itemId) const {
    return m_bookmarksByItem.value(itemId);
}

QPair<double, bool> AbsClient::cachedProgressForItem(const QString &itemId) const {
    if (!m_progressByItem.contains(itemId))
        return {0.0, false};
    const auto &pe = m_progressByItem[itemId];
    return {pe.currentTime, pe.isFinished};
}

void AbsClient::setCachedProgress(const QString &itemId, double currentTimeSec, bool isFinished) {
    ProgressEntry &pe = m_progressByItem[itemId];
    pe.currentTime = std::max(0.0, currentTimeSec);
    pe.isFinished = isFinished;
}

QVector<AbsAudioTrack> AbsClient::parseTracksFromMediaOrSession(const QJsonObject &obj,
                                                                const QString &itemId,
                                                                const QString &sessionId) const {
    QVector<AbsAudioTrack> out;
    bool fromAudioFiles = false;
    QJsonArray arr = obj.value(QStringLiteral("audioTracks")).toArray();
    if (arr.isEmpty()) {
        const auto media = obj.value(QStringLiteral("media")).toObject();
        arr = media.value(QStringLiteral("tracks")).toArray();
        if (arr.isEmpty()) {
            arr = media.value(QStringLiteral("audioFiles")).toArray();
            fromAudioFiles = true;
        }
    }

    double cumulative = 0.0;
    for (int i = 0; i < arr.size(); ++i) {
        const auto to = arr[i].toObject();
        if (to.value(QStringLiteral("exclude")).toBool(false))
            continue;
        const int zeroIdx = out.size();
        AbsAudioTrack tr;
        tr.index = to.value(QStringLiteral("index")).toInt(zeroIdx);
        tr.title = to.value(QStringLiteral("title")).toString();
        if (tr.title.isEmpty())
            tr.title = to.value(QStringLiteral("metadata")).toObject().value(QStringLiteral("filename")).toString();
        if (tr.title.isEmpty())
            tr.title = QStringLiteral("Track %1").arg(zeroIdx + 1);
        tr.ino = to.value(QStringLiteral("ino")).toString();
        tr.mimeType = to.value(QStringLiteral("mimeType")).toString(QStringLiteral("audio/mp4"));
        tr.durationSec = to.value(QStringLiteral("duration")).toDouble(0.0);
        tr.startOffsetSec = to.contains(QStringLiteral("startOffset"))
                                ? to.value(QStringLiteral("startOffset")).toDouble(cumulative)
                                : cumulative;
        cumulative = std::max(cumulative + tr.durationSec, tr.startOffsetSec + tr.durationSec);

        QString cUrl = to.value(QStringLiteral("contentUrl")).toString();
        if (cUrl.isEmpty() && !tr.ino.isEmpty())
            cUrl = QStringLiteral("/api/items/%1/file/%2").arg(itemId, tr.ino);
        else if (cUrl.isEmpty() && !sessionId.isEmpty())
            cUrl = QStringLiteral("/public/session/%1/track/%2").arg(sessionId).arg(fromAudioFiles ? zeroIdx : tr.index);

        if (!cUrl.isEmpty()) {
            tr.contentUrl = cUrl.startsWith(QLatin1String("http"), Qt::CaseInsensitive)
                                ? cUrl
                                : (m_config.serverUrl +
                                   (cUrl.startsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) +
                                   cUrl);
        }
        out.append(tr);
    }
    return out;
}

AbsBookItem AbsClient::parseBookObject(const QJsonObject &obj) const {
    AbsBookItem book;
    book.id = obj.value(QStringLiteral("id")).toString();
    book.libraryId = obj.value(QStringLiteral("libraryId")).toString();
    const auto media = obj.value(QStringLiteral("media")).toObject();
    const auto meta = media.value(QStringLiteral("metadata")).toObject();

    book.title = meta.value(QStringLiteral("title")).toString();
    if (book.title.isEmpty())
        book.title = obj.value(QStringLiteral("name")).toString(book.id);

    book.author = meta.value(QStringLiteral("authorName")).toString();
    if (book.author.isEmpty()) {
        QStringList authors;
        for (const auto &av : meta.value(QStringLiteral("authors")).toArray()) {
            const QString an = av.toObject().value(QStringLiteral("name")).toString();
            if (!an.isEmpty())
                authors.append(an);
        }
        book.author = authors.join(QStringLiteral(", "));
    }
    book.narrator = meta.value(QStringLiteral("narratorName")).toString();
    if (book.narrator.isEmpty()) {
        QStringList narrs;
        for (const auto &nv : meta.value(QStringLiteral("narrators")).toArray())
            narrs.append(nv.toString());
        book.narrator = narrs.join(QStringLiteral(", "));
    }
    book.seriesName = meta.value(QStringLiteral("seriesName")).toString();
    book.description = meta.value(QStringLiteral("description")).toString();
    book.coverPath = media.value(QStringLiteral("coverPath")).toString();
    book.durationSec = media.value(QStringLiteral("duration")).toDouble(0.0);
    book.numAudioFiles = media.value(QStringLiteral("numAudioFiles")).toInt(media.value(QStringLiteral("audioFiles")).toArray().size());

    const auto up = obj.value(QStringLiteral("userMediaProgress")).toObject();
    if (!up.isEmpty()) {
        book.currentTimeSec = up.value(QStringLiteral("currentTime")).toDouble(0.0);
        book.isFinished = up.value(QStringLiteral("isFinished")).toBool(false);
        book.progressFraction = up.value(QStringLiteral("progress")).toDouble(
            book.durationSec > 0.0 ? std::clamp(book.currentTimeSec / book.durationSec, 0.0, 1.0) : 0.0);
    } else if (m_progressByItem.contains(book.id)) {
        const auto &pe = m_progressByItem[book.id];
        book.currentTimeSec = pe.currentTime;
        book.isFinished = pe.isFinished;
        book.progressFraction = (book.durationSec > 0.0) ? std::clamp(pe.currentTime / book.durationSec, 0.0, 1.0) : pe.progress;
    }

    for (const auto &cv : media.value(QStringLiteral("chapters")).toArray()) {
        const auto co = cv.toObject();
        AbsChapter ch;
        ch.id = co.value(QStringLiteral("id")).toInt();
        ch.title = co.value(QStringLiteral("title")).toString();
        if (ch.title.isEmpty())
            ch.title = QStringLiteral("Chapter %1").arg(book.chapters.size() + 1);
        ch.startSec = co.value(QStringLiteral("start")).toDouble(0.0);
        ch.endSec = co.value(QStringLiteral("end")).toDouble(0.0);
        book.chapters.append(ch);
    }

    const auto epArr = media.value(QStringLiteral("episodes")).toArray();
    if (!epArr.isEmpty() || obj.value(QStringLiteral("mediaType")).toString() == QLatin1String("podcast")) {
        book.isPodcast = true;
        double epDurSum = 0.0;
        for (const auto &ev : epArr) {
            const auto eo = ev.toObject();
            AbsPodcastEpisode ep;
            ep.id = eo.value(QStringLiteral("id")).toString();
            ep.title = eo.value(QStringLiteral("title")).toString(ep.id);
            const auto af = eo.value(QStringLiteral("audioFile")).toObject();
            const auto at = eo.value(QStringLiteral("audioTrack")).toObject();
            ep.durationSec = at.value(QStringLiteral("duration")).toDouble(
                af.value(QStringLiteral("duration")).toDouble(eo.value(QStringLiteral("duration")).toDouble(0.0)));
            ep.track.index = book.episodes.size();
            ep.track.title = ep.title;
            ep.track.ino = af.value(QStringLiteral("ino")).toString();
            ep.track.mimeType = at.value(QStringLiteral("mimeType")).toString(
                af.value(QStringLiteral("mimeType")).toString(QStringLiteral("audio/mpeg")));
            ep.track.durationSec = ep.durationSec;
            ep.track.startOffsetSec = 0.0;
            QString cUrl = at.value(QStringLiteral("contentUrl")).toString();
            if (cUrl.isEmpty() && !ep.track.ino.isEmpty())
                cUrl = QStringLiteral("/api/items/%1/file/%2").arg(book.id, ep.track.ino);
            if (!cUrl.isEmpty()) {
                ep.track.contentUrl = cUrl.startsWith(QLatin1String("http"), Qt::CaseInsensitive)
                                          ? cUrl
                                          : (m_config.serverUrl +
                                             (cUrl.startsWith(QLatin1Char('/')) ? QString() : QStringLiteral("/")) +
                                             cUrl);
            }
            epDurSum += ep.durationSec;
            if (!ep.id.isEmpty())
                book.episodes.append(ep);
        }
        if (book.durationSec <= 0.0 && epDurSum > 0.0)
            book.durationSec = epDurSum;
        if (book.numAudioFiles == 0)
            book.numAudioFiles = book.episodes.size();
        if (!book.episodes.isEmpty() && book.activeEpisodeId.isEmpty())
            book.activeEpisodeId = book.episodes.last().id;
    }

    book.tracks = parseTracksFromMediaOrSession(obj, book.id, {});
    if (book.tracks.isEmpty() && !book.episodes.isEmpty())
        book.tracks.append(book.episodes.last().track);
    if (book.numAudioFiles == 0)
        book.numAudioFiles = book.tracks.size();

    book.bookmarks = bookmarksForItem(book.id);
    if (AbsConfigStore::isOfflineBookComplete(book.id)) {
        book.isDownloadedOffline = true;
        book.offlineDir = AbsConfigStore::bookOfflineDir(book.id);
    }
    return book;
}

} // namespace duobooks
