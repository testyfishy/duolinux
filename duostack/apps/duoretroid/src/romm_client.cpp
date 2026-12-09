#include "romm_client.h"
#include "duo_paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSslError>
#include <QUrlQuery>

#include <algorithm>
#include <memory>

namespace duoretroid {

namespace {

QString urlPathSegmentEncode(const QString &segment) {
    return QString::fromUtf8(QUrl::toPercentEncoding(segment));
}

QString replyErrorSummary(QNetworkReply *reply, int httpCode) {
    if (httpCode >= 400)
        return QStringLiteral("HTTP %1").arg(httpCode);
    if (reply && reply->error() != QNetworkReply::NoError)
        return reply->errorString();
    return QStringLiteral("Request failed");
}

QStringList jsonStringArray(const QJsonValue &v) {
    QStringList out;
    for (const QJsonValue &elem : v.toArray()) {
        const QString s = elem.toString().trimmed();
        if (!s.isEmpty())
            out.append(s);
    }
    return out;
}

} // namespace

RommClient::RommClient(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)) {}

QString RommClient::normalizeBaseUrl(QString url) {
    url = url.trimmed();
    while (url.endsWith(QLatin1Char('/')))
        url.chop(1);
    return url;
}

QString RommClient::coverCacheDir() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoretroid")) + QStringLiteral("/covers/romm");
    QDir().mkpath(d);
    return d;
}

void RommClient::configure(const RommConfig &cfg, const QString &bearerToken) {
    m_cfg = cfg;
    m_cfg.serverUrl = normalizeBaseUrl(cfg.serverUrl);
    m_cfg.fallbackUrl = normalizeBaseUrl(cfg.fallbackUrl);
    m_token = bearerToken.trimmed();
    if (!m_cfg.serverUrl.isEmpty())
        m_activeBaseUrl = m_cfg.serverUrl;
    else
        m_activeBaseUrl = m_cfg.fallbackUrl;
}

QString RommClient::activeBaseUrl() const {
    if (!m_activeBaseUrl.isEmpty())
        return m_activeBaseUrl;
    if (!m_cfg.serverUrl.isEmpty())
        return m_cfg.serverUrl;
    return m_cfg.fallbackUrl;
}

void RommClient::setOnlineState(bool online) {
    if (m_online != online) {
        m_online = online;
        Q_EMIT onlineStateChanged(m_online, activeBaseUrl());
    }
}

bool RommClient::isSameOrigin(const QUrl &url) const {
    auto matchesBase = [&](const QString &base) -> bool {
        if (base.isEmpty())
            return false;
        const QUrl bu(base);
        if (!bu.isValid() || !url.isValid())
            return false;
        return bu.scheme().compare(url.scheme(), Qt::CaseInsensitive) == 0 &&
               bu.host().compare(url.host(), Qt::CaseInsensitive) == 0 &&
               bu.port(bu.scheme() == QLatin1String("https") ? 443 : 80) ==
                   url.port(url.scheme() == QLatin1String("https") ? 443 : 80);
    };
    return matchesBase(m_activeBaseUrl) || matchesBase(m_cfg.serverUrl) || matchesBase(m_cfg.fallbackUrl);
}

QUrl RommClient::buildApiUrl(const QString &pathAndQuery, const QString &overrideBase) const {
    const QString base = normalizeBaseUrl(overrideBase.isEmpty() ? activeBaseUrl() : overrideBase);
    if (base.isEmpty())
        return {};
    if (pathAndQuery.startsWith(QLatin1Char('/')))
        return QUrl(base + pathAndQuery);
    return QUrl(base + QLatin1Char('/') + pathAndQuery);
}

QUrl RommClient::buildSingleFileDownloadUrl(int romId, const QString &fileName) const {
    const QString path = QStringLiteral("/api/roms/%1/content/%2?purpose=download")
                             .arg(romId)
                             .arg(urlPathSegmentEncode(fileName));
    return buildApiUrl(path);
}

QUrl RommClient::buildMultiFileDownloadUrl(int romFileId, const QString &fileName) const {
    // CRITICAL: {id} is RomFileSchema.id, NOT rom.id!
    const QString path = QStringLiteral("/api/roms/%1/files/content/%2")
                             .arg(romFileId)
                             .arg(urlPathSegmentEncode(fileName));
    return buildApiUrl(path);
}

QNetworkRequest RommClient::makeAuthorizedRequest(const QUrl &url, int timeoutMs) const {
    QNetworkRequest req(url);
    req.setTransferTimeout(timeoutMs);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "DuoRetroid/" DUORETROID_VERSION " (+DuoLinux ARM64)");
    req.setRawHeader("Accept", "application/json");
    if (!m_token.isEmpty() && isSameOrigin(url)) {
        req.setRawHeader("Authorization", QByteArray("Bearer ") + m_token.toUtf8());
    }
    return req;
}

void RommClient::attachSslHandlerIfAllowed(QNetworkReply *reply, const QUrl &url) const {
    if (!reply || !m_cfg.allowSelfSignedSsl || !isSameOrigin(url))
        return;
    connect(reply, &QNetworkReply::sslErrors, reply, [reply](const QList<QSslError> &errors) {
        reply->ignoreSslErrors(errors);
    });
}

// ---------------------------------------------------------------------------
// JSON Parsers (RomM 5.4.1 OpenAPI)
// ---------------------------------------------------------------------------

RommPlatform RommClient::parsePlatform(const QJsonObject &o) {
    RommPlatform p;
    p.id = o.value(QStringLiteral("id")).toInt();
    p.slug = o.value(QStringLiteral("slug")).toString();
    p.fsSlug = o.value(QStringLiteral("fs_slug")).toString();
    p.name = o.value(QStringLiteral("name")).toString();
    p.displayName = o.value(QStringLiteral("display_name")).toString(p.name);
    if (const QString custom = o.value(QStringLiteral("custom_name")).toString().trimmed(); !custom.isEmpty())
        p.displayName = custom;
    p.duoSystemId = mapRommSlugToDuoSystem(p.slug, p.fsSlug, &p.playableOnSm6125);
    p.romCount = o.value(QStringLiteral("rom_count")).toInt();
    p.fsSizeBytes = static_cast<qint64>(o.value(QStringLiteral("fs_size_bytes")).toDouble());
    p.firmwareCount = o.value(QStringLiteral("firmware_count")).toInt();
    p.updatedAt = o.value(QStringLiteral("updated_at")).toString();
    return p;
}

RommFile RommClient::parseRomFile(const QJsonObject &o) {
    RommFile f;
    f.id = o.value(QStringLiteral("id")).toInt();
    f.romId = o.value(QStringLiteral("rom_id")).toInt();
    f.fileName = o.value(QStringLiteral("file_name")).toString();
    f.filePath = o.value(QStringLiteral("file_path")).toString();
    f.fileSizeBytes = static_cast<qint64>(o.value(QStringLiteral("file_size_bytes")).toDouble());
    const QJsonValue catVal = o.value(QStringLiteral("category"));
    f.category = catVal.isString() ? catVal.toString().trimmed().toLower() : QString{};
    f.crcHash = o.value(QStringLiteral("crc_hash")).toString().toLower();
    f.md5Hash = o.value(QStringLiteral("md5_hash")).toString().toLower();
    f.sha1Hash = o.value(QStringLiteral("sha1_hash")).toString().toLower();
    return f;
}

RommRomItem RommClient::parseRomItem(const QJsonObject &o) {
    RommRomItem r;
    r.id = o.value(QStringLiteral("id")).toInt();
    r.platformId = o.value(QStringLiteral("platform_id")).toInt();
    r.platformSlug = o.value(QStringLiteral("platform_slug")).toString();
    r.platformFsSlug = o.value(QStringLiteral("platform_fs_slug")).toString();
    r.platformDisplayName = o.value(QStringLiteral("platform_display_name")).toString();
    r.duoSystemId = mapRommSlugToDuoSystem(r.platformSlug, r.platformFsSlug, &r.playableOnSm6125);
    r.name = o.value(QStringLiteral("name")).toString();
    r.summary = o.value(QStringLiteral("summary")).toString();
    r.regions = jsonStringArray(o.value(QStringLiteral("regions")));
    r.languages = jsonStringArray(o.value(QStringLiteral("languages")));
    r.revision = o.value(QStringLiteral("revision")).toString();
    const QJsonObject meta = o.value(QStringLiteral("metadatum")).toObject();
    r.genres = jsonStringArray(meta.value(QStringLiteral("genres")));
    r.fsName = o.value(QStringLiteral("fs_name")).toString();
    r.fsNameNoTags = o.value(QStringLiteral("fs_name_no_tags")).toString();
    r.fsPath = o.value(QStringLiteral("fs_path")).toString();
    r.fsExtension = o.value(QStringLiteral("fs_extension")).toString();
    r.fsSizeBytes = static_cast<qint64>(o.value(QStringLiteral("fs_size_bytes")).toDouble());
    r.hasSimpleSingleFile = o.value(QStringLiteral("has_simple_single_file")).toBool(true);
    r.hasNestedSingleFile = o.value(QStringLiteral("has_nested_single_file")).toBool(false);
    r.hasMultipleFiles = o.value(QStringLiteral("has_multiple_files")).toBool(false);
    r.crcHash = o.value(QStringLiteral("crc_hash")).toString().toLower();
    r.md5Hash = o.value(QStringLiteral("md5_hash")).toString().toLower();
    r.sha1Hash = o.value(QStringLiteral("sha1_hash")).toString().toLower();
    r.raHash = o.value(QStringLiteral("ra_hash")).toString().toLower();
    r.pathCoverSmall = o.value(QStringLiteral("path_cover_small")).toString();
    r.pathCoverLarge = o.value(QStringLiteral("path_cover_large")).toString();
    r.urlCover = o.value(QStringLiteral("url_cover")).toString();
    r.updatedAt = o.value(QStringLiteral("updated_at")).toString();

    for (const QJsonValue &fv : o.value(QStringLiteral("files")).toArray()) {
        if (fv.isObject()) {
            const RommFile rf = parseRomFile(fv.toObject());
            if (!rf.fileName.isEmpty())
                r.files.append(rf);
        }
    }
    if (r.files.size() > 1)
        r.hasMultipleFiles = true;
    if (r.name.isEmpty())
        r.name = r.fsNameNoTags.isEmpty() ? r.fsName : r.fsNameNoTags;
    return r;
}

RommSaveItem RommClient::parseSaveItem(const QJsonObject &o) {
    RommSaveItem s;
    s.id = o.value(QStringLiteral("id")).toInt();
    s.romId = o.value(QStringLiteral("rom_id")).toInt();
    s.userId = o.value(QStringLiteral("user_id")).toInt();
    s.fileName = o.value(QStringLiteral("file_name")).toString();
    s.filePath = o.value(QStringLiteral("file_path")).toString();
    s.fileSizeBytes = static_cast<qint64>(o.value(QStringLiteral("file_size_bytes")).toDouble());
    s.emulator = o.value(QStringLiteral("emulator")).toString();
    s.slot = o.value(QStringLiteral("slot")).toString();
    s.contentHash = o.value(QStringLiteral("content_hash")).toString().toLower();
    s.updatedAt = o.value(QStringLiteral("updated_at")).toString();
    s.downloadPath = o.value(QStringLiteral("download_path")).toString();
    return s;
}

RommStateItem RommClient::parseStateItem(const QJsonObject &o) {
    RommStateItem s;
    s.id = o.value(QStringLiteral("id")).toInt();
    s.romId = o.value(QStringLiteral("rom_id")).toInt();
    s.userId = o.value(QStringLiteral("user_id")).toInt();
    s.fileName = o.value(QStringLiteral("file_name")).toString();
    s.fileSizeBytes = static_cast<qint64>(o.value(QStringLiteral("file_size_bytes")).toDouble());
    s.emulator = o.value(QStringLiteral("emulator")).toString();
    s.core = o.value(QStringLiteral("core")).toString();
    s.updatedAt = o.value(QStringLiteral("updated_at")).toString();
    s.downloadPath = o.value(QStringLiteral("download_path")).toString();
    return s;
}

RommFirmware RommClient::parseFirmwareItem(const QJsonObject &o) {
    RommFirmware fw;
    fw.id = o.value(QStringLiteral("id")).toInt();
    fw.platformId = o.value(QStringLiteral("platform_id")).toInt();
    fw.fileName = o.value(QStringLiteral("file_name")).toString();
    fw.fileSizeBytes = static_cast<qint64>(o.value(QStringLiteral("file_size_bytes")).toDouble());
    fw.md5Hash = o.value(QStringLiteral("md5_hash")).toString().toLower();
    fw.sha1Hash = o.value(QStringLiteral("sha1_hash")).toString().toLower();
    fw.isVerified = o.value(QStringLiteral("is_verified")).toBool();
    return fw;
}

// ---------------------------------------------------------------------------
// 1. Health & Auth
// ---------------------------------------------------------------------------

void RommClient::checkHeartbeat(std::function<void(const RommHeartbeatInfo &)> cb, int timeoutMs) {
    const QString primary = !m_cfg.serverUrl.isEmpty() ? m_cfg.serverUrl : m_cfg.fallbackUrl;
    if (primary.isEmpty()) {
        RommHeartbeatInfo info;
        info.errorMessage = QStringLiteral("RomM server URL not configured");
        setOnlineState(false);
        if (cb) cb(info);
        return;
    }
    const bool hasFallback = !m_cfg.fallbackUrl.isEmpty() && m_cfg.fallbackUrl != primary;
    checkHeartbeatOnBase(primary, hasFallback, timeoutMs, std::move(cb));
}

void RommClient::checkHeartbeatOnBase(const QString &baseUrl,
                                      bool allowFallback,
                                      int timeoutMs,
                                      std::function<void(const RommHeartbeatInfo &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/heartbeat"), baseUrl);
    QNetworkRequest req = makeAuthorizedRequest(url, timeoutMs);
    QNetworkReply *reply = m_nam->get(req);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, baseUrl, allowFallback, timeoutMs, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err == QNetworkReply::NoError && code >= 200 && code < 300) {
            const QJsonObject o = QJsonDocument::fromJson(body).object();
            RommHeartbeatInfo info;
            info.ok = true;
            info.activeBaseUrl = baseUrl;
            info.version = o.value(QStringLiteral("SYSTEM")).toObject().value(QStringLiteral("VERSION")).toString();
            info.fsPlatforms = jsonStringArray(o.value(QStringLiteral("FILESYSTEM")).toObject().value(QStringLiteral("FS_PLATFORMS")));
            info.deviceInstallEnabled = o.value(QStringLiteral("DEVICE_INSTALL")).toObject().value(QStringLiteral("ENABLED")).toBool();
            m_activeBaseUrl = baseUrl;
            setOnlineState(true);
            if (cb) cb(info);
            return;
        }

        if (allowFallback && !m_cfg.fallbackUrl.isEmpty() && m_cfg.fallbackUrl != baseUrl) {
            checkHeartbeatOnBase(m_cfg.fallbackUrl, false, timeoutMs, cb);
            return;
        }

        RommHeartbeatInfo info;
        info.ok = false;
        info.errorMessage = errStr;
        setOnlineState(false);
        if (cb) cb(info);
    });
}

void RommClient::verifyCurrentUser(std::function<void(bool, const RommUserInfo &, const QString &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/users/me"));
    if (!url.isValid()) {
        if (cb) cb(false, {}, QStringLiteral("Server URL missing"));
        return;
    }
    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, 8000));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        RommUserInfo u;
        u.id = o.value(QStringLiteral("id")).toInt();
        u.username = o.value(QStringLiteral("username")).toString();
        u.role = o.value(QStringLiteral("role")).toString();
        u.scopes = jsonStringArray(o.value(QStringLiteral("oauth_scopes")));
        u.currentDeviceId = o.value(QStringLiteral("current_device_id")).toString();
        u.enabled = o.value(QStringLiteral("enabled")).toBool(true);
        if (cb) cb(true, u, {});
    });
}

void RommClient::beginDevicePairing(const QString &deviceIdentifier,
                                    const QString &deviceName,
                                    std::function<void(bool, const RommDevicePairingInit &, const QString &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/auth/device/init"));
    if (!url.isValid()) {
        if (cb) cb(false, {}, QStringLiteral("Server URL missing"));
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("client_device_identifier"), deviceIdentifier);
    payload.insert(QStringLiteral("name"), deviceName);
    payload.insert(QStringLiteral("client"), QStringLiteral("duoretroid"));
    payload.insert(QStringLiteral("platform"), QStringLiteral("linux-arm64"));
    payload.insert(QStringLiteral("client_version"), QStringLiteral(DUORETROID_VERSION));
    payload.insert(QStringLiteral("requested_scopes"), QJsonArray{
        QStringLiteral("me.read"),
        QStringLiteral("platforms.read"),
        QStringLiteral("roms.read"),
        QStringLiteral("assets.read"),
        QStringLiteral("assets.write"),
        QStringLiteral("devices.read"),
        QStringLiteral("devices.write"),
        QStringLiteral("firmware.read"),
        QStringLiteral("roms.user.read"),
        QStringLiteral("roms.user.write"),
    });

    QNetworkRequest req = makeAuthorizedRequest(url, 10000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, errStr);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        RommDevicePairingInit init;
        init.deviceCode = o.value(QStringLiteral("device_code")).toString();
        init.userCode = o.value(QStringLiteral("user_code")).toString();
        init.verificationPath = o.value(QStringLiteral("verification_path")).toString();
        init.verificationPathComplete = o.value(QStringLiteral("verification_path_complete")).toString();
        init.expiresIn = o.value(QStringLiteral("expires_in")).toInt(300);
        init.interval = std::max(2, o.value(QStringLiteral("interval")).toInt(5));
        if (cb) cb(!init.deviceCode.isEmpty(), init, init.deviceCode.isEmpty() ? QStringLiteral("Invalid pairing payload") : QString{});
    });
}

void RommClient::pollDevicePairing(const QString &deviceCode,
                                   std::function<void(const RommDevicePairingToken &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/auth/device/token"));
    QJsonObject payload;
    payload.insert(QStringLiteral("device_code"), deviceCode);
    QNetworkRequest req = makeAuthorizedRequest(url, 10000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        RommDevicePairingToken tok;
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        if (code == 200) {
            tok.ok = true;
            tok.accessToken = o.value(QStringLiteral("access_token")).toString();
            tok.deviceId = o.value(QStringLiteral("device_id")).toString();
            tok.scopes = jsonStringArray(o.value(QStringLiteral("scopes")));
            tok.expiresAt = o.value(QStringLiteral("expires_at")).toString();
        } else if (code == 400 || code == 428) {
            const QString detail = o.value(QStringLiteral("detail")).toString().toLower();
            if (detail.contains(QLatin1String("pending")) || detail.contains(QLatin1String("slow_down")) || code == 428)
                tok.pending = true;
            else
                tok.errorMessage = detail.isEmpty() ? errStr : detail;
        } else {
            tok.errorMessage = errStr;
        }
        if (cb) cb(tok);
    });
}

void RommClient::exchangePairCode(const QString &codeStr,
                                  std::function<void(bool, const QString &, const QString &, const QString &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/client-tokens/exchange"));
    QJsonObject payload;
    payload.insert(QStringLiteral("code"), codeStr.trimmed());
    QNetworkRequest req = makeAuthorizedRequest(url, 10000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, {}, errStr);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        const QString raw = o.value(QStringLiteral("raw_token")).toString();
        const QString dev = o.value(QStringLiteral("device_id")).toString();
        if (cb) cb(!raw.isEmpty(), raw, dev, raw.isEmpty() ? QStringLiteral("Empty token") : QString{});
    });
}

// ---------------------------------------------------------------------------
// 2. Catalog & Metadata
// ---------------------------------------------------------------------------

void RommClient::fetchPlatforms(const QString &updatedAfter,
                                std::function<void(bool, const QVector<RommPlatform> &, const QString &)> cb) {
    QUrl url = buildApiUrl(QStringLiteral("/api/platforms"));
    if (!url.isValid()) {
        if (cb) cb(false, {}, QStringLiteral("Server URL missing"));
        return;
    }
    if (!updatedAfter.trimmed().isEmpty()) {
        QUrlQuery q(url);
        q.addQueryItem(QStringLiteral("updated_after"), updatedAfter.trimmed());
        url.setQuery(q);
    }
    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, 12000));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        QVector<RommPlatform> out;
        for (const QJsonValue &v : QJsonDocument::fromJson(body).array()) {
            if (v.isObject())
                out.append(parsePlatform(v.toObject()));
        }
        if (cb) cb(true, out, {});
    });
}

void RommClient::fetchRomsPage(const QVector<int> &platformIds,
                               int limit,
                               int offset,
                               const QString &searchTerm,
                               const QString &updatedAfter,
                               bool withFiles,
                               std::function<void(bool, const QVector<RommRomItem> &, int, const QString &)> cb) {
    QUrl url = buildApiUrl(QStringLiteral("/api/roms"));
    if (!url.isValid()) {
        if (cb) cb(false, {}, 0, QStringLiteral("Server URL missing"));
        return;
    }
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("limit"), QString::number(std::clamp(limit, 1, 1000)));
    q.addQueryItem(QStringLiteral("offset"), QString::number(std::max(0, offset)));
    q.addQueryItem(QStringLiteral("with_char_index"), QStringLiteral("false"));
    q.addQueryItem(QStringLiteral("with_filter_values"), QStringLiteral("false"));
    q.addQueryItem(QStringLiteral("with_rom_id_index"), QStringLiteral("false"));
    q.addQueryItem(QStringLiteral("with_total"), offset == 0 ? QStringLiteral("true") : QStringLiteral("false"));
    q.addQueryItem(QStringLiteral("with_files"), withFiles ? QStringLiteral("true") : QStringLiteral("false"));
    for (int pid : platformIds) {
        if (pid > 0)
            q.addQueryItem(QStringLiteral("platform_ids"), QString::number(pid));
    }
    if (!searchTerm.trimmed().isEmpty())
        q.addQueryItem(QStringLiteral("search_term"), searchTerm.trimmed());
    if (!updatedAfter.trimmed().isEmpty())
        q.addQueryItem(QStringLiteral("updated_after"), updatedAfter.trimmed());
    url.setQuery(q);

    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, 20000));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, 0, errStr);
            return;
        }
        setOnlineState(true);
        const QJsonDocument doc = QJsonDocument::fromJson(body);
        QVector<RommRomItem> items;
        int total = 0;
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            total = o.value(QStringLiteral("total")).toInt();
            const QJsonArray arr = o.value(QStringLiteral("items")).toArray();
            items.reserve(arr.size());
            for (const QJsonValue &v : arr) {
                if (v.isObject())
                    items.append(parseRomItem(v.toObject()));
            }
            if (total <= 0)
                total = items.size();
        } else if (doc.isArray()) {
            for (const QJsonValue &v : doc.array()) {
                if (v.isObject())
                    items.append(parseRomItem(v.toObject()));
            }
            total = items.size();
        }
        if (cb) cb(true, items, total, {});
    });
}

void RommClient::fetchAllRoms(const QVector<int> &platformIds,
                              const QString &updatedAfter,
                              std::function<void(int, int)> progressCb,
                              std::function<void(bool, const QVector<RommRomItem> &, const QString &)> doneCb) {
    struct State {
        QVector<RommRomItem> all;
        int total = 0;
        int limit = 200;
    };
    auto st = std::make_shared<State>();
    auto fetchPage = std::make_shared<std::function<void(int)>>();
    *fetchPage = [this, platformIds, updatedAfter, progressCb, doneCb, st, fetchPage](int offset) {
        fetchRomsPage(platformIds, st->limit, offset, {}, updatedAfter, false,
                      [st, progressCb, doneCb, fetchPage, offset](bool ok, const QVector<RommRomItem> &page, int total, const QString &err) {
                          if (!ok) {
                              if (doneCb) doneCb(false, st->all, err);
                              return;
                          }
                          if (offset == 0 && total > 0)
                              st->total = total;
                          st->all.append(page);
                          if (progressCb)
                              progressCb(st->all.size(), std::max(st->total, static_cast<int>(st->all.size())));
                          const bool hasMore = !page.isEmpty() && page.size() >= st->limit &&
                                               (st->total <= 0 || st->all.size() < st->total);
                          if (hasMore) {
                              (*fetchPage)(offset + page.size());
                          } else {
                              if (doneCb) doneCb(true, st->all, {});
                          }
                      });
    };
    (*fetchPage)(0);
}

void RommClient::fetchRomDetail(int romId,
                                std::function<void(bool, const RommRomItem &, const QString &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/roms/%1").arg(romId));
    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, 15000));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        if (cb) cb(true, parseRomItem(QJsonDocument::fromJson(body).object()), {});
    });
}

void RommClient::matchRomByHash(const QString &sha1,
                                const QString &md5,
                                const QString &crc,
                                std::function<void(bool, const RommRomItem &, const QString &)> cb) {
    QUrl url = buildApiUrl(QStringLiteral("/api/roms/by-hash"));
    QUrlQuery q;
    if (!sha1.isEmpty()) q.addQueryItem(QStringLiteral("sha1_hash"), sha1);
    if (!md5.isEmpty())  q.addQueryItem(QStringLiteral("md5_hash"), md5);
    if (!crc.isEmpty())  q.addQueryItem(QStringLiteral("crc_hash"), crc);
    url.setQuery(q);

    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, 10000));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, errStr);
            return;
        }
        if (cb) cb(true, parseRomItem(QJsonDocument::fromJson(body).object()), {});
    });
}

void RommClient::updateRomUserProps(int romId,
                                    bool updateLastPlayed,
                                    std::function<void(bool, const QString &)> cb) {
    QUrl url = buildApiUrl(QStringLiteral("/api/roms/%1/props").arg(romId));
    if (updateLastPlayed) {
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("update_last_played"), QStringLiteral("true"));
        url.setQuery(q);
    }
    QJsonObject body;
    QNetworkRequest req = makeAuthorizedRequest(url, 8000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->put(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = (reply->error() == QNetworkReply::NoError && code >= 200 && code < 300);
        const QString errStr = ok ? QString{} : replyErrorSummary(reply, code);
        reply->deleteLater();
        if (cb) cb(ok, errStr);
    });
}

// ---------------------------------------------------------------------------
// 3. Firmware / BIOS
// ---------------------------------------------------------------------------

void RommClient::fetchFirmware(int platformId,
                               std::function<void(bool, const QVector<RommFirmware> &, const QString &)> cb) {
    QUrl url = buildApiUrl(QStringLiteral("/api/firmware"));
    if (platformId > 0) {
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("platform_id"), QString::number(platformId));
        url.setQuery(q);
    }
    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, 12000));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, errStr);
            return;
        }
        QVector<RommFirmware> out;
        for (const QJsonValue &v : QJsonDocument::fromJson(body).array()) {
            if (v.isObject())
                out.append(parseFirmwareItem(v.toObject()));
        }
        if (cb) cb(true, out, {});
    });
}

void RommClient::downloadFirmware(int firmwareId,
                                  const QString &fileName,
                                  const QString &destPath,
                                  std::function<void(bool, const QString &, const QString &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/firmware/%1/content/%2")
                                     .arg(firmwareId)
                                     .arg(urlPathSegmentEncode(fileName)));
    QNetworkRequest req = makeAuthorizedRequest(url, 30000);
    req.setRawHeader("Accept", "*/*");
    QNetworkReply *reply = m_nam->get(req);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, destPath, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err != QNetworkReply::NoError || code < 200 || code >= 300 || bytes.isEmpty()) {
            if (cb) cb(false, {}, errStr);
            return;
        }
        QDir().mkpath(QFileInfo(destPath).absolutePath());
        QSaveFile sf(destPath);
        if (!sf.open(QIODevice::WriteOnly) || sf.write(bytes) != bytes.size() || !sf.commit()) {
            if (cb) cb(false, {}, QStringLiteral("Failed writing firmware file"));
            return;
        }
        if (cb) cb(true, destPath, {});
    });
}

// ---------------------------------------------------------------------------
// 4. Covers (Same-Origin Bearer Guard + Local Disk Cache)
// ---------------------------------------------------------------------------

void RommClient::downloadCover(int romId,
                               const QString &coverPathOrUrl,
                               bool isLarge,
                               std::function<void(bool, const QString &)> cb) {
    const QString trimmed = coverPathOrUrl.trimmed();
    if (romId <= 0 || trimmed.isEmpty()) {
        if (cb) cb(false, {});
        return;
    }

    const QString cacheKey = QStringLiteral("%1_%2").arg(romId).arg(isLarge ? QStringLiteral("l") : QStringLiteral("s"));
    const QString cachePath = coverCacheDir() + QLatin1Char('/') + cacheKey + QStringLiteral(".img");
    if (QFileInfo::exists(cachePath) && QFileInfo(cachePath).size() > 64) {
        if (cb) cb(true, cachePath);
        return;
    }
    if (m_inflightCovers.contains(cacheKey)) {
        if (cb)
            m_inflightCovers[cacheKey].append(std::move(cb));
        return;
    }

    QUrl url;
    if (trimmed.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
        trimmed.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        url = QUrl(trimmed);
    } else {
        url = buildApiUrl(trimmed);
    }
    if (!url.isValid()) {
        if (cb) cb(false, {});
        return;
    }

    QVector<std::function<void(bool, const QString &)>> waiters;
    if (cb)
        waiters.append(std::move(cb));
    m_inflightCovers.insert(cacheKey, std::move(waiters));
    QNetworkRequest req = makeAuthorizedRequest(url, 10000);
    req.setRawHeader("Accept", "image/*,*/*");
    // Extra defense-in-depth: strip Authorization if not same-origin with RomM server
    if (!isSameOrigin(url))
        req.setRawHeader("Authorization", QByteArray());

    QNetworkReply *reply = m_nam->get(req);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cacheKey, cachePath]() {
        const auto cbs = m_inflightCovers.take(cacheKey);
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        auto notifyAll = [&](bool ok, const QString &path) {
            for (const auto &fn : cbs) {
                if (fn) fn(ok, path);
            }
        };

        if (err != QNetworkReply::NoError || code < 200 || code >= 300 || bytes.size() < 64) {
            notifyAll(false, {});
            return;
        }
        QDir().mkpath(coverCacheDir());
        QSaveFile sf(cachePath);
        if (!sf.open(QIODevice::WriteOnly) || sf.write(bytes) != bytes.size() || !sf.commit()) {
            notifyAll(false, {});
            return;
        }
        notifyAll(true, cachePath);
    });
}

// ---------------------------------------------------------------------------
// 5. Devices, Saves, States & 3-Way Save Sync
// ---------------------------------------------------------------------------

void RommClient::registerDevice(const QString &deviceName,
                                std::function<void(bool, const QString &, const QString &)> cb) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/devices"));
    QJsonObject payload;
    payload.insert(QStringLiteral("name"), deviceName.isEmpty() ? QStringLiteral("Retroid Pocket Duo Lite") : deviceName);
    payload.insert(QStringLiteral("platform"), QStringLiteral("linux-arm64"));
    payload.insert(QStringLiteral("client"), QStringLiteral("duoretroid"));
    payload.insert(QStringLiteral("client_version"), QStringLiteral(DUORETROID_VERSION));
    payload.insert(QStringLiteral("sync_mode"), QStringLiteral("api"));
    payload.insert(QStringLiteral("allow_existing"), true);

    QNetworkRequest req = makeAuthorizedRequest(url, 10000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (cb) cb(false, {}, errStr);
            return;
        }
        const QString devId = QJsonDocument::fromJson(body).object().value(QStringLiteral("device_id")).toString();
        if (cb) cb(!devId.isEmpty(), devId, devId.isEmpty() ? QStringLiteral("Missing device_id") : QString{});
    });
}

void RommClient::negotiateSaveSync(const QString &deviceId,
                                   const QVector<int> &romIds,
                                   const QJsonArray &clientSaves,
                                   const QStringList &emulators,
                                   std::function<void(const RommSyncNegotiateResult &)> cb,
                                   int timeoutMs) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/sync/negotiate"));
    QJsonObject payload;
    if (!deviceId.isEmpty())
        payload.insert(QStringLiteral("device_id"), deviceId);
    payload.insert(QStringLiteral("saves"), clientSaves);
    QJsonArray rids;
    for (int id : romIds)
        rids.append(id);
    payload.insert(QStringLiteral("rom_ids"), rids);
    payload.insert(QStringLiteral("restore_unlisted"), false);
    if (!emulators.isEmpty()) {
        QJsonArray ems;
        for (const QString &e : emulators)
            ems.append(e);
        payload.insert(QStringLiteral("emulators"), ems);
    }

    QNetworkRequest req = makeAuthorizedRequest(url, timeoutMs);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        RommSyncNegotiateResult res;
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            res.errorMessage = errStr;
            if (cb) cb(res);
            return;
        }
        setOnlineState(true);
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        res.ok = true;
        const QJsonValue sidVal = o.value(QStringLiteral("session_id"));
        if (sidVal.isString())
            res.sessionId = sidVal.toString();
        else if (sidVal.isDouble())
            res.sessionId = QString::number(static_cast<qint64>(sidVal.toDouble()));
        res.totalUpload = o.value(QStringLiteral("total_upload")).toInt();
        res.totalDownload = o.value(QStringLiteral("total_download")).toInt();
        res.totalConflict = o.value(QStringLiteral("total_conflict")).toInt();
        res.totalNoOp = o.value(QStringLiteral("total_no_op")).toInt();
        res.totalDelete = o.value(QStringLiteral("total_delete")).toInt();
        for (const QJsonValue &ov : o.value(QStringLiteral("operations")).toArray()) {
            if (!ov.isObject())
                continue;
            const QJsonObject op = ov.toObject();
            RommSyncOperation s;
            s.action = op.value(QStringLiteral("action")).toString();
            s.romId = op.value(QStringLiteral("rom_id")).toInt();
            s.saveId = op.value(QStringLiteral("save_id")).toInt();
            s.fileName = op.value(QStringLiteral("file_name")).toString();
            s.slot = op.value(QStringLiteral("slot")).toString();
            s.emulator = op.value(QStringLiteral("emulator")).toString();
            s.reason = op.value(QStringLiteral("reason")).toString();
            s.serverUpdatedAt = op.value(QStringLiteral("server_updated_at")).toString();
            s.serverContentHash = op.value(QStringLiteral("server_content_hash")).toString().toLower();
            res.operations.append(s);
        }
        if (cb) cb(res);
    });
}

void RommClient::listSaves(int romId,
                           const QString &slot,
                           std::function<void(bool, const QVector<RommSaveItem> &, const QString &)> cb,
                           int timeoutMs) {
    QUrl url = buildApiUrl(QStringLiteral("/api/saves"));
    QUrlQuery q;
    if (romId > 0) q.addQueryItem(QStringLiteral("rom_id"), QString::number(romId));
    if (!slot.isEmpty()) q.addQueryItem(QStringLiteral("slot"), slot);
    url.setQuery(q);

    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, timeoutMs));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        QVector<RommSaveItem> out;
        for (const QJsonValue &v : QJsonDocument::fromJson(body).array()) {
            if (v.isObject())
                out.append(parseSaveItem(v.toObject()));
        }
        if (cb) cb(true, out, {});
    });
}

void RommClient::uploadSave(int romId,
                            const QString &localFilePath,
                            const QString &emulator,
                            const QString &slot,
                            const QString &deviceId,
                            const QString &contentHash,
                            const QString &sessionId,
                            const QString &screenshotPath,
                            bool overwrite,
                            std::function<void(bool, const RommSaveItem &, const QString &)> cb) {
    QFile *saveFile = new QFile(localFilePath);
    if (!saveFile->open(QIODevice::ReadOnly)) {
        delete saveFile;
        if (cb) cb(false, {}, QStringLiteral("Cannot open local save file"));
        return;
    }

    QUrl url = buildApiUrl(QStringLiteral("/api/saves"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("rom_id"), QString::number(romId));
    if (!emulator.isEmpty()) q.addQueryItem(QStringLiteral("emulator"), emulator);
    // CRITICAL: Always send non-null stable slot so RomM tracks (rom_id, slot) cleanly!
    q.addQueryItem(QStringLiteral("slot"), slot.isEmpty() ? QStringLiteral("default") : slot);
    if (!deviceId.isEmpty()) q.addQueryItem(QStringLiteral("device_id"), deviceId);
    if (!contentHash.isEmpty()) q.addQueryItem(QStringLiteral("content_hash"), contentHash);
    if (!sessionId.isEmpty()) q.addQueryItem(QStringLiteral("session_id"), sessionId);
    q.addQueryItem(QStringLiteral("overwrite"), overwrite ? QStringLiteral("true") : QStringLiteral("false"));
    url.setQuery(q);

    auto *mp = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    saveFile->setParent(mp);

    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"saveFile\"; filename=\"%1\"")
                           .arg(QFileInfo(localFilePath).fileName()));
    filePart.setBodyDevice(saveFile);
    mp->append(filePart);

    if (!screenshotPath.isEmpty() && QFileInfo::exists(screenshotPath)) {
        auto *ssFile = new QFile(screenshotPath, mp);
        if (ssFile->open(QIODevice::ReadOnly)) {
            QHttpPart ssPart;
            ssPart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("image/png"));
            ssPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                             QStringLiteral("form-data; name=\"screenshotFile\"; filename=\"%1\"")
                                 .arg(QFileInfo(screenshotPath).fileName()));
            ssPart.setBodyDevice(ssFile);
            mp->append(ssPart);
        }
    }

    QNetworkRequest req = makeAuthorizedRequest(url, 15000);
    QNetworkReply *reply = m_nam->post(req, mp);
    mp->setParent(reply);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();

        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        if (cb) cb(true, parseSaveItem(QJsonDocument::fromJson(body).object()), {});
    });
}

void RommClient::downloadSave(int saveId,
                              const QString &deviceId,
                              const QString &sessionId,
                              const QString &destPath,
                              std::function<void(bool, const QString &, const QString &)> cb,
                              int timeoutMs) {
    QUrl url = buildApiUrl(QStringLiteral("/api/saves/%1/content").arg(saveId));
    QUrlQuery q;
    if (!deviceId.isEmpty()) q.addQueryItem(QStringLiteral("device_id"), deviceId);
    if (!sessionId.isEmpty()) q.addQueryItem(QStringLiteral("session_id"), sessionId);
    q.addQueryItem(QStringLiteral("optimistic"), QStringLiteral("false"));
    url.setQuery(q);

    QNetworkRequest req = makeAuthorizedRequest(url, timeoutMs);
    req.setRawHeader("Accept", "*/*");
    QNetworkReply *reply = m_nam->get(req);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, destPath, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300 || bytes.isEmpty()) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        QDir().mkpath(QFileInfo(destPath).absolutePath());
        QSaveFile sf(destPath);
        if (!sf.open(QIODevice::WriteOnly) || sf.write(bytes) != bytes.size() || !sf.commit()) {
            if (cb) cb(false, {}, QStringLiteral("Failed writing save file"));
            return;
        }
        if (cb) cb(true, destPath, {});
    });
}

void RommClient::confirmSaveDownloaded(int saveId,
                                       const QString &deviceId,
                                       const QString &contentHash,
                                       std::function<void(bool, const QString &)> cb) {
    if (deviceId.isEmpty()) {
        if (cb) cb(true, {});
        return;
    }
    const QUrl url = buildApiUrl(QStringLiteral("/api/saves/%1/downloaded").arg(saveId));
    QJsonObject payload;
    payload.insert(QStringLiteral("device_id"), deviceId);
    if (!contentHash.isEmpty())
        payload.insert(QStringLiteral("content_hash"), contentHash);

    QNetworkRequest req = makeAuthorizedRequest(url, 8000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = (reply->error() == QNetworkReply::NoError && code >= 200 && code < 300);
        const QString errStr = ok ? QString{} : replyErrorSummary(reply, code);
        reply->deleteLater();
        if (cb) cb(ok, errStr);
    });
}

void RommClient::completeSyncSession(const QString &sessionId,
                                     int operationsCompleted,
                                     int operationsFailed,
                                     const QJsonArray &playSessions,
                                     std::function<void(bool, const QString &)> cb) {
    if (sessionId.isEmpty()) {
        if (cb) cb(true, {});
        return;
    }
    const QUrl url = buildApiUrl(QStringLiteral("/api/sync/sessions/%1/complete").arg(urlPathSegmentEncode(sessionId)));
    QJsonObject payload;
    payload.insert(QStringLiteral("operations_completed"), operationsCompleted);
    payload.insert(QStringLiteral("operations_failed"), operationsFailed);
    if (!playSessions.isEmpty())
        payload.insert(QStringLiteral("play_sessions"), playSessions);

    QNetworkRequest req = makeAuthorizedRequest(url, 8000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_nam->post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = (reply->error() == QNetworkReply::NoError && code >= 200 && code < 300);
        const QString errStr = ok ? QString{} : replyErrorSummary(reply, code);
        reply->deleteLater();
        if (cb) cb(ok, errStr);
    });
}

void RommClient::listStates(int romId,
                            std::function<void(bool, const QVector<RommStateItem> &, const QString &)> cb,
                            int timeoutMs) {
    QUrl url = buildApiUrl(QStringLiteral("/api/states"));
    if (romId > 0) {
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("rom_id"), QString::number(romId));
        url.setQuery(q);
    }
    QNetworkReply *reply = m_nam->get(makeAuthorizedRequest(url, timeoutMs));
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        QVector<RommStateItem> out;
        for (const QJsonValue &v : QJsonDocument::fromJson(body).array()) {
            if (v.isObject())
                out.append(parseStateItem(v.toObject()));
        }
        if (cb) cb(true, out, {});
    });
}

void RommClient::uploadState(int romId,
                             const QString &localFilePath,
                             const QString &emulator,
                             const QString &screenshotPath,
                             std::function<void(bool, const RommStateItem &, const QString &)> cb) {
    QFile *stateFile = new QFile(localFilePath);
    if (!stateFile->open(QIODevice::ReadOnly)) {
        delete stateFile;
        if (cb) cb(false, {}, QStringLiteral("Cannot open local state file"));
        return;
    }

    QUrl url = buildApiUrl(QStringLiteral("/api/states"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("rom_id"), QString::number(romId));
    if (!emulator.isEmpty()) q.addQueryItem(QStringLiteral("emulator"), emulator);
    url.setQuery(q);

    auto *mp = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    stateFile->setParent(mp);

    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"stateFile\"; filename=\"%1\"")
                           .arg(QFileInfo(localFilePath).fileName()));
    filePart.setBodyDevice(stateFile);
    mp->append(filePart);

    if (!screenshotPath.isEmpty() && QFileInfo::exists(screenshotPath)) {
        auto *ssFile = new QFile(screenshotPath, mp);
        if (ssFile->open(QIODevice::ReadOnly)) {
            QHttpPart ssPart;
            ssPart.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("image/png"));
            ssPart.setHeader(QNetworkRequest::ContentDispositionHeader,
                             QStringLiteral("form-data; name=\"screenshotFile\"; filename=\"%1\"")
                                 .arg(QFileInfo(screenshotPath).fileName()));
            ssPart.setBodyDevice(ssFile);
            mp->append(ssPart);
        }
    }

    QNetworkRequest req = makeAuthorizedRequest(url, 15000);
    QNetworkReply *reply = m_nam->post(req, mp);
    mp->setParent(reply);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray body = reply->isOpen() ? reply->readAll() : QByteArray();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        if (cb) cb(true, parseStateItem(QJsonDocument::fromJson(body).object()), {});
    });
}

void RommClient::downloadState(int stateId,
                               const QString &destPath,
                               std::function<void(bool, const QString &, const QString &)> cb,
                               int timeoutMs) {
    const QUrl url = buildApiUrl(QStringLiteral("/api/states/%1/content").arg(stateId));
    QNetworkRequest req = makeAuthorizedRequest(url, timeoutMs);
    req.setRawHeader("Accept", "*/*");
    QNetworkReply *reply = m_nam->get(req);
    attachSslHandlerIfAllowed(reply, url);
    connect(reply, &QNetworkReply::finished, this, [this, reply, destPath, cb]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QByteArray bytes = reply->readAll();
        const QString errStr = replyErrorSummary(reply, code);
        reply->deleteLater();
        if (err != QNetworkReply::NoError || code < 200 || code >= 300 || bytes.isEmpty()) {
            if (code == 0) setOnlineState(false);
            if (cb) cb(false, {}, errStr);
            return;
        }
        setOnlineState(true);
        QDir().mkpath(QFileInfo(destPath).absolutePath());
        QSaveFile sf(destPath);
        if (!sf.open(QIODevice::WriteOnly) || sf.write(bytes) != bytes.size() || !sf.commit()) {
            if (cb) cb(false, {}, QStringLiteral("Failed writing state file"));
            return;
        }
        if (cb) cb(true, destPath, {});
    });
}

} // namespace duoretroid
