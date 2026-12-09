#include "retroid_library.h"
#include "duo_paths.h"
#include "port_manager.h"

#include <QCborArray>
#include <QCborMap>
#include <QCborValue>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cstring>
#include <sys/stat.h>
#include <zlib.h>

namespace duoretroid {

namespace {

QString sanitizeFileKey(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out;
}

QString sanitizeThumbnailName(QString name) {
    // Libretro thumbnails replace &, *, /, :, `, <, >, ?, \, | with _
    static const QRegularExpression badRe(QStringLiteral("[&*/:`<>?\\\\|]"));
    name.replace(badRe, QStringLiteral("_"));
    return name.trimmed();
}

QString stableRomId(const QString &systemId, const QString &canonicalPath) {
    const QByteArray digest = QCryptographicHash::hash(
        (systemId + QLatin1Char('|') + canonicalPath).toUtf8(),
        QCryptographicHash::Sha1);
    return QString::fromLatin1(digest.toHex().left(16));
}

QString computeFileMd5(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Md5);
    if (!hash.addData(&f))
        return {};
    return QString::fromLatin1(hash.result().toHex()).toLower();
}

uint16_t readLe16(const uchar *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readLe32(const uchar *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool inflateRawDeflate(const uchar *src, size_t srcLen, size_t expectedOut, QByteArray &out) {
    out.resize(static_cast<qsizetype>(expectedOut));
    z_stream zs{};
    zs.next_in = const_cast<Bytef *>(reinterpret_cast<const Bytef *>(src));
    zs.avail_in = static_cast<uInt>(srcLen);
    zs.next_out = reinterpret_cast<Bytef *>(out.data());
    zs.avail_out = static_cast<uInt>(expectedOut);
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK)
        return false;
    const int rc = inflate(&zs, Z_FINISH);
    inflateEnd(&zs);
    if (rc != Z_STREAM_END)
        return false;
    out.resize(static_cast<qsizetype>(zs.total_out));
    return true;
}

} // namespace

RetroidLibrary::RetroidLibrary(QObject *parent)
    : QObject(parent),
      m_systems(defaultSystemSpecs()),
      m_nam(new QNetworkAccessManager(this)) {
    ensureDefaultFolders();
    m_cfg = loadConfig();
    loadIndex();
    loadRommCatalogCache();
    rebuildUnifiedRoms();
}

QString RetroidLibrary::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duoretroid"));
}

QString RetroidLibrary::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString RetroidLibrary::indexPath() {
    return configDir() + QStringLiteral("/library.cbor");
}

QString RetroidLibrary::userCoresDir() {
    const QString d = duoshared::DuoPaths::xdgDataHome() + QStringLiteral("/duostack/duoretroid/cores");
    QDir().mkpath(d);
    return d;
}

QString RetroidLibrary::romsRootDir() {
    return duoshared::DuoPaths::gamesRomsDir();
}

QString RetroidLibrary::biosDir() {
    return duoshared::DuoPaths::gamesBiosDir();
}

QString RetroidLibrary::savesDir() {
    return duoshared::DuoPaths::gamesSavesDir();
}

QString RetroidLibrary::statesDir() {
    return duoshared::DuoPaths::gamesStatesDir();
}

QString RetroidLibrary::mediaDir() {
    return duoshared::DuoPaths::gamesMediaDir();
}

QString RetroidLibrary::thumbCacheDir() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoretroid")) + QStringLiteral("/thumbs");
    QDir().mkpath(d);
    return d;
}

QString RetroidLibrary::rommAuthPath() {
    return configDir() + QStringLiteral("/romm_auth.json");
}

QString RetroidLibrary::rommCatalogCachePath() {
    const QString d = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoretroid"));
    QDir().mkpath(d);
    return d + QStringLiteral("/romm_catalog.cbor");
}

QString RetroidLibrary::rommStateDbPath() {
    QDir().mkpath(configDir());
    return configDir() + QStringLiteral("/romm_state.db");
}

QString RetroidLibrary::loadRommToken() {
    QFile f(rommAuthPath());
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    return o.value(QStringLiteral("token")).toString().trimmed();
}

bool RetroidLibrary::saveRommToken(const QString &token) {
    QDir().mkpath(configDir());
    const QString path = rommAuthPath();
    if (token.trimmed().isEmpty()) {
        if (QFileInfo::exists(path))
            QFile::remove(path);
        return true;
    }
    QJsonObject o;
    o.insert(QStringLiteral("token"), token.trimmed());
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
    if (sf.write(bytes) != bytes.size() || !sf.commit())
        return false;
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    ::chmod(QFile::encodeName(path).constData(), 0600);
    return true;
}

void RetroidLibrary::ensureDefaultFolders() {
    const QString romsRoot = romsRootDir();
    QDir().mkpath(biosDir());
    QDir().mkpath(savesDir());
    QDir().mkpath(statesDir());
    QDir().mkpath(mediaDir());
    QDir().mkpath(userCoresDir());
    for (const SystemSpec &sys : defaultSystemSpecs()) {
        if (!sys.browseOnly)
            QDir().mkpath(romsRoot + QLatin1Char('/') + sys.id);
    }
}

QString RetroidLibrary::cleanRomTitle(const QString &fileName) {
    QString base = QFileInfo(fileName).completeBaseName();
    // Strip standard No-Intro / Redump region & revision tags like (USA), [Rev 1], [!], (En,Fr,De)
    static const QRegularExpression tagRe(QStringLiteral("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
    QString cleaned = base;
    cleaned.replace(tagRe, QString{});
    cleaned.replace(QLatin1Char('_'), QLatin1Char(' '));
    cleaned = cleaned.simplified();
    return cleaned.isEmpty() ? base : cleaned;
}

RetroidConfig RetroidLibrary::loadConfig() {
    RetroidConfig cfg;
    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return cfg;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    if (o.isEmpty())
        return cfg;

    cfg.frontendTheme = o.value(QStringLiteral("frontendTheme")).toString(cfg.frontendTheme);
    {
        const QString rawTheme = o.value(QStringLiteral("colorTheme")).toString(cfg.colorTheme).trimmed().toLower();
        if (rawTheme == QLatin1String("midnight") || rawTheme == QLatin1String("dark")) {
            cfg.colorTheme = QStringLiteral("midnight");
        } else {
            cfg.colorTheme = QStringLiteral("softdark");
        }
    }
    cfg.defaultShader = o.value(QStringLiteral("defaultShader")).toString(cfg.defaultShader);
    for (const QJsonValue &v : o.value(QStringLiteral("extraRomRoots")).toArray()) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty() && !cfg.extraRomRoots.contains(s))
            cfg.extraRomRoots.append(s);
    }
    // v2 default OFF: never inherit legacy autoDimBottomInGame:true
    cfg.autoDimBottomInGame = o.contains(QStringLiteral("autoDimBottomV2"))
                                  ? o.value(QStringLiteral("autoDimBottomV2")).toBool(false)
                                  : false;
    cfg.autoDimSeconds = std::clamp(o.value(QStringLiteral("autoDimSeconds")).toInt(cfg.autoDimSeconds), 5, 300);
    if (o.contains(QStringLiteral("performanceMode"))) {
        cfg.performanceMode = performanceModeKey(parsePerformanceMode(o.value(QStringLiteral("performanceMode")).toString()));
        cfg.useDuoGamemode = (parsePerformanceMode(cfg.performanceMode) != PerformanceMode::Balanced);
    } else {
        cfg.useDuoGamemode = o.value(QStringLiteral("useDuoGamemode")).toBool(true);
        cfg.performanceMode = cfg.useDuoGamemode ? QStringLiteral("auto") : QStringLiteral("balanced");
    }
    cfg.showFrameTimeGraph = o.value(QStringLiteral("showFrameTimeGraph")).toBool(true);
    cfg.showHardwareMetrics = o.value(QStringLiteral("showHardwareMetrics")).toBool(true);
    cfg.uiHaptics = o.value(QStringLiteral("uiHaptics")).toBool(cfg.uiHaptics);
    cfg.menuSfx = o.value(QStringLiteral("menuSfx")).toBool(cfg.menuSfx);
    cfg.rewindEnabled = o.value(QStringLiteral("rewindEnabled")).toBool(cfg.rewindEnabled);
    cfg.runAhead2D = o.value(QStringLiteral("runAhead2D")).toBool(cfg.runAhead2D);
    cfg.fastForwardRate = std::clamp(o.value(QStringLiteral("fastForwardRate")).toInt(cfg.fastForwardRate), 2, 4);
    cfg.audioVolume = std::clamp(o.value(QStringLiteral("audioVolume")).toInt(cfg.audioVolume), 0, 100);
    cfg.retroAchievementsEnabled = o.value(QStringLiteral("retroAchievementsEnabled")).toBool(false);
    cfg.raUsername = o.value(QStringLiteral("raUsername")).toString();
    cfg.raToken = o.value(QStringLiteral("raToken")).toString();
    cfg.screenScraperUser = o.value(QStringLiteral("screenScraperUser")).toString();
    cfg.screenScraperPass = o.value(QStringLiteral("screenScraperPass")).toString();
    const QString tb = o.value(QStringLiteral("thumbnailBaseUrl")).toString().trimmed();
    if (!tb.isEmpty())
        cfg.thumbnailBaseUrl = tb;
    const QString bb = o.value(QStringLiteral("buildbotBaseUrl")).toString().trimmed();
    if (!bb.isEmpty() && !bb.contains(QLatin1String("armv8-neon-hf-abi")))
        cfg.buildbotBaseUrl = bb;
    const QJsonObject ov = o.value(QStringLiteral("systemCoreOverrides")).toObject();
    for (auto it = ov.begin(); it != ov.end(); ++it)
        cfg.systemCoreOverrides.insert(it.key(), it.value().toString());
    if (o.contains(QStringLiteral("romm")) && o.value(QStringLiteral("romm")).isObject()) {
        const QJsonObject ro = o.value(QStringLiteral("romm")).toObject();
        cfg.romm.enabled = ro.value(QStringLiteral("enabled")).toBool(false);
        cfg.romm.serverUrl = ro.value(QStringLiteral("serverUrl")).toString().trimmed();
        cfg.romm.fallbackUrl = ro.value(QStringLiteral("fallbackUrl")).toString().trimmed();
        cfg.romm.allowSelfSignedSsl = ro.value(QStringLiteral("allowSelfSignedSsl")).toBool(false);
        cfg.romm.username = ro.value(QStringLiteral("username")).toString().trimmed();
        cfg.romm.deviceId = ro.value(QStringLiteral("deviceId")).toString().trimmed();
        cfg.romm.saveSyncMode = rommSaveSyncModeKey(parseRommSaveSyncMode(ro.value(QStringLiteral("saveSyncMode")).toString()));
        cfg.romm.periodicSyncMinutes = std::clamp(ro.value(QStringLiteral("periodicSyncMinutes")).toInt(5), 0, 120);
        cfg.romm.lastCatalogSyncIso = ro.value(QStringLiteral("lastCatalogSyncIso")).toString().trimmed();
        const QJsonObject pdo = ro.value(QStringLiteral("platformLocalDirOverrides")).toObject();
        for (auto it = pdo.begin(); it != pdo.end(); ++it) {
            const QString val = it.value().toString().trimmed();
            if (!val.isEmpty())
                cfg.romm.platformLocalDirOverrides.insert(it.key(), val);
        }
    }
    if (o.contains(QStringLiteral("ports")) && o.value(QStringLiteral("ports")).isObject()) {
        const QJsonObject po = o.value(QStringLiteral("ports")).toObject();
        for (auto it = po.begin(); it != po.end(); ++it) {
            if (!it.value().isObject())
                continue;
            const QJsonObject psObj = it.value().toObject();
            PortSettings ps;
            ps.renderScalePercent = std::clamp(psObj.value(QStringLiteral("renderScalePercent")).toInt(ps.renderScalePercent), 25, 100);
            ps.fpsCap = (psObj.value(QStringLiteral("fpsCap")).toInt(ps.fpsCap) <= 30) ? 30 : 60;
            const QString gb = psObj.value(QStringLiteral("graphicsBackend")).toString(ps.graphicsBackend).trimmed().toLower();
            if (gb == QLatin1String("gles32") || gb == QLatin1String("gles20") || gb == QLatin1String("vulkan"))
                ps.graphicsBackend = gb;
            const QString gq = psObj.value(QStringLiteral("graphicsQuality")).toString(ps.graphicsQuality).trimmed().toLower();
            if (gq == QLatin1String("performance") || gq == QLatin1String("balanced") || gq == QLatin1String("quality"))
                ps.graphicsQuality = gq;
            const int dd = psObj.value(QStringLiteral("drawDistanceMeters")).toInt(ps.drawDistanceMeters);
            ps.drawDistanceMeters = (dd <= 0) ? 0 : std::clamp(dd, 100, 400);
            const QString lang = psObj.value(QStringLiteral("language")).toString(ps.language).trimmed();
            if (!lang.isEmpty())
                ps.language = lang;
            ps.widescreen = psObj.value(QStringLiteral("widescreen")).toBool(ps.widescreen);
            ps.showOnScreenFps = psObj.value(QStringLiteral("showOnScreenFps")).toBool(ps.showOnScreenFps);
            ps.nintendoFaceLayout = psObj.value(QStringLiteral("nintendoFaceLayout")).toBool(ps.nintendoFaceLayout);
            ps.downloadScope = rommDownloadScopeKey(parseRommDownloadScope(psObj.value(QStringLiteral("downloadScope")).toString(ps.downloadScope)));
            cfg.portSettings.insert(it.key().trimmed().toLower(), ps);
        }
    }
    return cfg;
}

bool RetroidLibrary::saveConfig(const RetroidConfig &cfg) {
    QDir().mkpath(configDir());
    QJsonObject o;
    o.insert(QStringLiteral("frontendTheme"), cfg.frontendTheme);
    o.insert(QStringLiteral("colorTheme"), cfg.colorTheme);
    o.insert(QStringLiteral("defaultShader"), cfg.defaultShader);
    QJsonArray roots;
    for (const QString &r : cfg.extraRomRoots) {
        if (!r.trimmed().isEmpty())
            roots.append(r.trimmed());
    }
    o.insert(QStringLiteral("extraRomRoots"), roots);
    o.insert(QStringLiteral("autoDimBottomV2"), cfg.autoDimBottomInGame);
    o.insert(QStringLiteral("autoDimBottomInGame"), cfg.autoDimBottomInGame);
    o.insert(QStringLiteral("autoDimSeconds"), cfg.autoDimSeconds);
    const PerformanceMode perfMode = parsePerformanceMode(cfg.performanceMode);
    o.insert(QStringLiteral("performanceMode"), performanceModeKey(perfMode));
    o.insert(QStringLiteral("useDuoGamemode"), perfMode != PerformanceMode::Balanced);
    o.insert(QStringLiteral("showFrameTimeGraph"), cfg.showFrameTimeGraph);
    o.insert(QStringLiteral("showHardwareMetrics"), cfg.showHardwareMetrics);
    o.insert(QStringLiteral("uiHaptics"), cfg.uiHaptics);
    o.insert(QStringLiteral("menuSfx"), cfg.menuSfx);
    o.insert(QStringLiteral("rewindEnabled"), cfg.rewindEnabled);
    o.insert(QStringLiteral("runAhead2D"), cfg.runAhead2D);
    o.insert(QStringLiteral("fastForwardRate"), cfg.fastForwardRate);
    o.insert(QStringLiteral("audioVolume"), cfg.audioVolume);
    o.insert(QStringLiteral("retroAchievementsEnabled"), cfg.retroAchievementsEnabled);
    if (!cfg.raUsername.isEmpty()) o.insert(QStringLiteral("raUsername"), cfg.raUsername);
    if (!cfg.raToken.isEmpty()) o.insert(QStringLiteral("raToken"), cfg.raToken);
    if (!cfg.screenScraperUser.isEmpty()) o.insert(QStringLiteral("screenScraperUser"), cfg.screenScraperUser);
    if (!cfg.screenScraperPass.isEmpty()) o.insert(QStringLiteral("screenScraperPass"), cfg.screenScraperPass);
    o.insert(QStringLiteral("thumbnailBaseUrl"), cfg.thumbnailBaseUrl);
    o.insert(QStringLiteral("buildbotBaseUrl"), cfg.buildbotBaseUrl);
    QJsonObject ov;
    for (auto it = cfg.systemCoreOverrides.cbegin(); it != cfg.systemCoreOverrides.cend(); ++it)
        ov.insert(it.key(), it.value());
    o.insert(QStringLiteral("systemCoreOverrides"), ov);

    // Non-secret RomM settings only (API token is NEVER written to config.json!)
    QJsonObject ro;
    ro.insert(QStringLiteral("enabled"), cfg.romm.enabled);
    if (!cfg.romm.serverUrl.isEmpty()) ro.insert(QStringLiteral("serverUrl"), cfg.romm.serverUrl);
    if (!cfg.romm.fallbackUrl.isEmpty()) ro.insert(QStringLiteral("fallbackUrl"), cfg.romm.fallbackUrl);
    ro.insert(QStringLiteral("allowSelfSignedSsl"), cfg.romm.allowSelfSignedSsl);
    if (!cfg.romm.username.isEmpty()) ro.insert(QStringLiteral("username"), cfg.romm.username);
    if (!cfg.romm.deviceId.isEmpty()) ro.insert(QStringLiteral("deviceId"), cfg.romm.deviceId);
    ro.insert(QStringLiteral("saveSyncMode"), rommSaveSyncModeKey(parseRommSaveSyncMode(cfg.romm.saveSyncMode)));
    ro.insert(QStringLiteral("periodicSyncMinutes"), cfg.romm.periodicSyncMinutes);
    if (!cfg.romm.lastCatalogSyncIso.isEmpty()) ro.insert(QStringLiteral("lastCatalogSyncIso"), cfg.romm.lastCatalogSyncIso);
    if (!cfg.romm.platformLocalDirOverrides.isEmpty()) {
        QJsonObject pdo;
        for (auto it = cfg.romm.platformLocalDirOverrides.cbegin(); it != cfg.romm.platformLocalDirOverrides.cend(); ++it)
            pdo.insert(it.key(), it.value());
        ro.insert(QStringLiteral("platformLocalDirOverrides"), pdo);
    }
    o.insert(QStringLiteral("romm"), ro);

    if (!cfg.portSettings.isEmpty()) {
        QJsonObject po;
        for (auto it = cfg.portSettings.cbegin(); it != cfg.portSettings.cend(); ++it) {
            const PortSettings &ps = it.value();
            QJsonObject psObj;
            psObj.insert(QStringLiteral("renderScalePercent"), std::clamp(ps.renderScalePercent, 25, 100));
            psObj.insert(QStringLiteral("fpsCap"), (ps.fpsCap <= 30) ? 30 : 60);
            psObj.insert(QStringLiteral("graphicsBackend"), ps.graphicsBackend);
            psObj.insert(QStringLiteral("graphicsQuality"), ps.graphicsQuality);
            psObj.insert(QStringLiteral("drawDistanceMeters"), ps.drawDistanceMeters);
            psObj.insert(QStringLiteral("language"), ps.language);
            psObj.insert(QStringLiteral("widescreen"), ps.widescreen);
            psObj.insert(QStringLiteral("showOnScreenFps"), ps.showOnScreenFps);
            psObj.insert(QStringLiteral("nintendoFaceLayout"), ps.nintendoFaceLayout);
            psObj.insert(QStringLiteral("downloadScope"), rommDownloadScopeKey(parseRommDownloadScope(ps.downloadScope)));
            po.insert(it.key().trimmed().toLower(), psObj);
        }
        o.insert(QStringLiteral("ports"), po);
    }

    QSaveFile f(configPath());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = QJsonDocument(o).toJson(QJsonDocument::Indented);
    return f.write(bytes) == bytes.size() && f.commit();
}

void RetroidLibrary::setConfig(const RetroidConfig &cfg) {
    m_cfg = cfg;
    saveConfig(m_cfg);
}

const SystemSpec *RetroidLibrary::findSystem(const QString &systemId) const {
    for (const auto &s : m_systems) {
        if (s.id == systemId)
            return &s;
    }
    return nullptr;
}

void RetroidLibrary::loadIndex() {
    m_localRoms.clear();
    m_roms.clear();
    QFile f(indexPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QCborValue root = QCborValue::fromCbor(f.readAll());
    if (!root.isMap())
        return;
    const QCborArray arr = root.toMap().value(QStringLiteral("roms")).toArray();
    m_localRoms.reserve(arr.size());
    for (const QCborValue &v : arr) {
        const QCborMap m = v.toMap();
        RomEntry r;
        r.id = m.value(QStringLiteral("id")).toString();
        r.systemId = m.value(QStringLiteral("sys")).toString();
        r.title = m.value(QStringLiteral("title")).toString();
        r.fileName = m.value(QStringLiteral("fn")).toString();
        r.filePath = m.value(QStringLiteral("path")).toString();
        r.boxArtPath = m.value(QStringLiteral("box")).toString();
        r.snapPath = m.value(QStringLiteral("snap")).toString();
        r.preferredCoreOverride = m.value(QStringLiteral("core")).toString();
        r.shaderOverride = m.value(QStringLiteral("shader")).toString();
        r.favorite = m.value(QStringLiteral("fav")).toBool();
        r.lastPlayedEpochMs = m.value(QStringLiteral("last")).toInteger();
        r.playTimeSeconds = m.value(QStringLiteral("secs")).toInteger();
        r.fileSizeBytes = m.value(QStringLiteral("size")).toInteger();
        r.rommId = static_cast<int>(m.value(QStringLiteral("rommId")).toInteger());
        r.rommSlug = m.value(QStringLiteral("rommSlug")).toString();
        r.coverUrlSmall = m.value(QStringLiteral("covS")).toString();
        r.coverUrlLarge = m.value(QStringLiteral("covL")).toString();
        r.summary = m.value(QStringLiteral("sum")).toString();
        r.installedLocally = true;
        r.playableOnDevice = isPlayableOnSm6125(r.systemId);
        if (!r.id.isEmpty() && !r.filePath.isEmpty())
            m_localRoms.append(r);
    }
    m_roms = m_localRoms;
}

bool RetroidLibrary::saveIndex() const {
    QDir().mkpath(configDir());
    QCborArray arr;
    for (const RomEntry &r : m_localRoms) {
        QCborMap m;
        m.insert(QStringLiteral("id"), r.id);
        m.insert(QStringLiteral("sys"), r.systemId);
        m.insert(QStringLiteral("title"), r.title);
        m.insert(QStringLiteral("fn"), r.fileName);
        m.insert(QStringLiteral("path"), r.filePath);
        if (!r.boxArtPath.isEmpty()) m.insert(QStringLiteral("box"), r.boxArtPath);
        if (!r.snapPath.isEmpty()) m.insert(QStringLiteral("snap"), r.snapPath);
        if (!r.preferredCoreOverride.isEmpty()) m.insert(QStringLiteral("core"), r.preferredCoreOverride);
        if (!r.shaderOverride.isEmpty()) m.insert(QStringLiteral("shader"), r.shaderOverride);
        if (r.favorite) m.insert(QStringLiteral("fav"), true);
        if (r.lastPlayedEpochMs > 0) m.insert(QStringLiteral("last"), r.lastPlayedEpochMs);
        if (r.playTimeSeconds > 0) m.insert(QStringLiteral("secs"), r.playTimeSeconds);
        m.insert(QStringLiteral("size"), r.fileSizeBytes);
        if (r.rommId > 0) m.insert(QStringLiteral("rommId"), r.rommId);
        if (!r.rommSlug.isEmpty()) m.insert(QStringLiteral("rommSlug"), r.rommSlug);
        if (!r.coverUrlSmall.isEmpty()) m.insert(QStringLiteral("covS"), r.coverUrlSmall);
        if (!r.coverUrlLarge.isEmpty()) m.insert(QStringLiteral("covL"), r.coverUrlLarge);
        if (!r.summary.isEmpty()) m.insert(QStringLiteral("sum"), r.summary);
        arr.append(m);
    }
    QCborMap root;
    root.insert(QStringLiteral("version"), 2);
    root.insert(QStringLiteral("roms"), arr);
    QSaveFile f(indexPath());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = QCborValue(root).toCbor();
    return f.write(bytes) == bytes.size() && f.commit();
}

bool RetroidLibrary::loadRommCatalogCache() {
    m_rommCatalog.clear();
    QFile f(rommCatalogCachePath());
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QCborValue root = QCborValue::fromCbor(f.readAll());
    if (!root.isMap())
        return false;
    const QCborArray arr = root.toMap().value(QStringLiteral("items")).toArray();
    m_rommCatalog.reserve(arr.size());
    for (const QCborValue &v : arr) {
        const QCborMap m = v.toMap();
        RommRomItem r;
        r.id = static_cast<int>(m.value(QStringLiteral("id")).toInteger());
        r.platformId = static_cast<int>(m.value(QStringLiteral("pid")).toInteger());
        r.platformSlug = m.value(QStringLiteral("pslug")).toString();
        r.platformFsSlug = m.value(QStringLiteral("pfslug")).toString();
        r.platformDisplayName = m.value(QStringLiteral("pname")).toString();
        r.duoSystemId = m.value(QStringLiteral("sys")).toString();
        if (r.duoSystemId.isEmpty())
            r.duoSystemId = mapRommSlugToDuoSystem(r.platformSlug, r.platformFsSlug, &r.playableOnSm6125);
        else
            r.playableOnSm6125 = isPlayableOnSm6125(r.duoSystemId);
        r.name = m.value(QStringLiteral("name")).toString();
        r.summary = m.value(QStringLiteral("sum")).toString();
        for (const QCborValue &rv : m.value(QStringLiteral("reg")).toArray())
            r.regions.append(rv.toString());
        for (const QCborValue &gv : m.value(QStringLiteral("gen")).toArray())
            r.genres.append(gv.toString());
        r.fsName = m.value(QStringLiteral("fsn")).toString();
        r.fsNameNoTags = m.value(QStringLiteral("fsnt")).toString();
        r.fsPath = m.value(QStringLiteral("fsp")).toString();
        r.fsExtension = m.value(QStringLiteral("ext")).toString();
        r.fsSizeBytes = m.value(QStringLiteral("sz")).toInteger();
        r.hasSimpleSingleFile = m.value(QStringLiteral("sf")).toBool(true);
        r.hasMultipleFiles = m.value(QStringLiteral("mf")).toBool(false);
        r.crcHash = m.value(QStringLiteral("crc")).toString();
        r.md5Hash = m.value(QStringLiteral("md5")).toString();
        r.sha1Hash = m.value(QStringLiteral("sha1")).toString();
        r.pathCoverSmall = m.value(QStringLiteral("covS")).toString();
        r.pathCoverLarge = m.value(QStringLiteral("covL")).toString();
        r.urlCover = m.value(QStringLiteral("urlC")).toString();
        r.updatedAt = m.value(QStringLiteral("upd")).toString();
        if (r.id > 0)
            m_rommCatalog.append(r);
    }
    return !m_rommCatalog.isEmpty();
}

bool RetroidLibrary::saveRommCatalogCache() const {
    QCborArray arr;
    for (const RommRomItem &r : m_rommCatalog) {
        QCborMap m;
        m.insert(QStringLiteral("id"), r.id);
        m.insert(QStringLiteral("pid"), r.platformId);
        if (!r.platformSlug.isEmpty()) m.insert(QStringLiteral("pslug"), r.platformSlug);
        if (!r.platformFsSlug.isEmpty()) m.insert(QStringLiteral("pfslug"), r.platformFsSlug);
        if (!r.platformDisplayName.isEmpty()) m.insert(QStringLiteral("pname"), r.platformDisplayName);
        if (!r.duoSystemId.isEmpty()) m.insert(QStringLiteral("sys"), r.duoSystemId);
        m.insert(QStringLiteral("name"), r.name);
        if (!r.summary.isEmpty()) m.insert(QStringLiteral("sum"), r.summary);
        if (!r.regions.isEmpty()) {
            QCborArray ra;
            for (const QString &s : r.regions) ra.append(s);
            m.insert(QStringLiteral("reg"), ra);
        }
        if (!r.genres.isEmpty()) {
            QCborArray ga;
            for (const QString &s : r.genres) ga.append(s);
            m.insert(QStringLiteral("gen"), ga);
        }
        if (!r.fsName.isEmpty()) m.insert(QStringLiteral("fsn"), r.fsName);
        if (!r.fsNameNoTags.isEmpty()) m.insert(QStringLiteral("fsnt"), r.fsNameNoTags);
        if (!r.fsPath.isEmpty()) m.insert(QStringLiteral("fsp"), r.fsPath);
        if (!r.fsExtension.isEmpty()) m.insert(QStringLiteral("ext"), r.fsExtension);
        m.insert(QStringLiteral("sz"), r.fsSizeBytes);
        m.insert(QStringLiteral("sf"), r.hasSimpleSingleFile);
        if (r.hasMultipleFiles) m.insert(QStringLiteral("mf"), true);
        if (!r.crcHash.isEmpty()) m.insert(QStringLiteral("crc"), r.crcHash);
        if (!r.md5Hash.isEmpty()) m.insert(QStringLiteral("md5"), r.md5Hash);
        if (!r.sha1Hash.isEmpty()) m.insert(QStringLiteral("sha1"), r.sha1Hash);
        if (!r.pathCoverSmall.isEmpty()) m.insert(QStringLiteral("covS"), r.pathCoverSmall);
        if (!r.pathCoverLarge.isEmpty()) m.insert(QStringLiteral("covL"), r.pathCoverLarge);
        if (!r.urlCover.isEmpty()) m.insert(QStringLiteral("urlC"), r.urlCover);
        if (!r.updatedAt.isEmpty()) m.insert(QStringLiteral("upd"), r.updatedAt);
        arr.append(m);
    }
    QCborMap root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("items"), arr);
    QSaveFile f(rommCatalogCachePath());
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = QCborValue(root).toCbor();
    return f.write(bytes) == bytes.size() && f.commit();
}

void RetroidLibrary::mergeRommCatalog(const QVector<RommRomItem> &remoteRoms, bool deltaMode) {
    if (!deltaMode) {
        m_rommCatalog = remoteRoms;
    } else {
        QHash<int, int> indexById;
        for (int i = 0; i < m_rommCatalog.size(); ++i)
            indexById.insert(m_rommCatalog.at(i).id, i);
        for (const RommRomItem &r : remoteRoms) {
            if (indexById.contains(r.id))
                m_rommCatalog[indexById.value(r.id)] = r;
            else {
                indexById.insert(r.id, m_rommCatalog.size());
                m_rommCatalog.append(r);
            }
        }
    }
    saveRommCatalogCache();
    rebuildUnifiedRoms();
    saveIndex();
    Q_EMIT libraryUpdated();
}

const RommRomItem *RetroidLibrary::findRommCatalogItem(int rommId) const {
    for (const RommRomItem &r : m_rommCatalog) {
        if (r.id == rommId)
            return &r;
    }
    return nullptr;
}

void RetroidLibrary::setBoxArtForRommId(int rommId, const QString &localPath) {
    if (rommId <= 0 || localPath.isEmpty())
        return;
    QString updatedId;
    for (RomEntry &r : m_localRoms) {
        if (r.rommId == rommId) {
            r.boxArtPath = localPath;
            updatedId = r.id;
        }
    }
    for (RomEntry &r : m_roms) {
        if (r.rommId == rommId) {
            r.boxArtPath = localPath;
            if (updatedId.isEmpty())
                updatedId = r.id;
        }
    }
    if (!updatedId.isEmpty()) {
        saveIndex();
        Q_EMIT boxArtUpdated(updatedId, localPath);
    }
}

void RetroidLibrary::linkLocalRomToRommId(const QString &localRomId, int rommId) {
    if (localRomId.isEmpty() || rommId <= 0)
        return;
    for (RomEntry &r : m_localRoms) {
        if (r.id == localRomId) {
            r.rommId = rommId;
            break;
        }
    }
    rebuildUnifiedRoms();
    saveIndex();
    Q_EMIT libraryUpdated();
}

void RetroidLibrary::rebuildUnifiedRoms() {
    QVector<RomEntry> unified = m_localRoms;
    QSet<int> matchedRommIds;

    // Build lookup maps for matching local ROMs to RomM items cleanly
    QHash<int, int> localByRommId;
    QHash<QString, int> localBySysAndFile;
    QHash<QString, int> localBySysAndBase;
    QHash<QString, int> localBySysAndCleanTitle;
    QHash<QString, int> localByPortSlug;
    for (int i = 0; i < unified.size(); ++i) {
        RomEntry &lr = unified[i];
        lr.installedLocally = true;
        lr.playableOnDevice = isPlayableOnSm6125(lr.systemId);
        if (lr.systemId == QLatin1String("ports") && lr.portSlug.isEmpty())
            lr.portSlug = PortManager::resolvePortSlug(lr);
        if (lr.rommId > 0)
            localByRommId.insert(lr.rommId, i);
        localBySysAndFile.insert(lr.systemId + QLatin1Char('|') + lr.fileName.toLower(), i);
        localBySysAndBase.insert(lr.systemId + QLatin1Char('|') + QFileInfo(lr.fileName).completeBaseName().toLower(), i);
        localBySysAndCleanTitle.insert(lr.systemId + QLatin1Char('|') + lr.title.toLower(), i);
        if (!lr.portSlug.isEmpty())
            localByPortSlug.insert(lr.portSlug.toLower(), i);
    }

    const QString rommCoverDir = duoshared::DuoPaths::appCacheDir(QStringLiteral("duoretroid")) + QStringLiteral("/covers/romm");
    QSet<int> claimedLocalIndices;

    // Two-pass matching so an exact rommId / exact filename match is NEVER overwritten by a duplicate title on RomM!
    QHash<int, int> rommToLocal;
    for (int i = 0; i < m_rommCatalog.size(); ++i) {
        const RommRomItem &rr = m_rommCatalog.at(i);
        if (rr.id <= 0)
            continue;
        bool playable = true;
        const QString sysId = rr.duoSystemId.isEmpty()
                                  ? mapRommSlugToDuoSystem(rr.platformSlug, rr.platformFsSlug, &playable)
                                  : rr.duoSystemId;
        int localIdx = -1;
        if (localByRommId.contains(rr.id)) {
            localIdx = localByRommId.value(rr.id);
        } else {
            const QString fk = sysId + QLatin1Char('|') + rr.fsName.toLower();
            const QString bk = sysId + QLatin1Char('|') + QFileInfo(rr.fsName).completeBaseName().toLower();
            if (localBySysAndFile.contains(fk))
                localIdx = localBySysAndFile.value(fk);
            else if (localBySysAndBase.contains(bk))
                localIdx = localBySysAndBase.value(bk);
        }
        if (localIdx >= 0 && !claimedLocalIndices.contains(localIdx)) {
            const int existingId = unified.at(localIdx).rommId;
            if (existingId <= 0 || existingId == rr.id) {
                rommToLocal.insert(i, localIdx);
                claimedLocalIndices.insert(localIdx);
            }
        }
    }

    for (int i = 0; i < m_rommCatalog.size(); ++i) {
        const RommRomItem &rr = m_rommCatalog.at(i);
        if (rr.id <= 0)
            continue;
        bool playable = true;
        const QString sysId = rr.duoSystemId.isEmpty()
                                  ? mapRommSlugToDuoSystem(rr.platformSlug, rr.platformFsSlug, &playable)
                                  : rr.duoSystemId;
        playable = isPlayableOnSm6125(sysId);

        int localIdx = rommToLocal.value(i, -1);
        if (localIdx < 0) {
            const QString cleanRemote = cleanRomTitle(rr.fsName.isEmpty() ? rr.name : rr.fsName).toLower();
            const QString tk = sysId + QLatin1Char('|') + rr.name.toLower();
            const QString ctk = sysId + QLatin1Char('|') + cleanRemote;
            QString noColonName = rr.name.toLower();
            noColonName.remove(QLatin1Char(':'));
            const QString nck = sysId + QLatin1Char('|') + noColonName.simplified();
            int cand = -1;
            if (localBySysAndCleanTitle.contains(tk))
                cand = localBySysAndCleanTitle.value(tk);
            else if (localBySysAndCleanTitle.contains(ctk))
                cand = localBySysAndCleanTitle.value(ctk);
            else if (localBySysAndCleanTitle.contains(nck))
                cand = localBySysAndCleanTitle.value(nck);
            else if (sysId == QLatin1String("ports")) {
                RomEntry probe;
                probe.rommId = rr.id;
                probe.title = rr.name;
                probe.fileName = rr.fsName;
                const QString ps = PortManager::resolvePortSlug(probe);
                if (localByPortSlug.contains(ps))
                    cand = localByPortSlug.value(ps);
            }
            if (cand >= 0 && !claimedLocalIndices.contains(cand)) {
                const int existingId = unified.at(cand).rommId;
                if (existingId <= 0 || existingId == rr.id) {
                    localIdx = cand;
                    claimedLocalIndices.insert(cand);
                }
            }
        }

        const QString cachedLarge = QStringLiteral("%1/%2_l.img").arg(rommCoverDir).arg(rr.id);
        const QString cachedSmall = QStringLiteral("%1/%2_s.img").arg(rommCoverDir).arg(rr.id);
        const QString cachedArt = QFileInfo::exists(cachedLarge)
                                      ? cachedLarge
                                      : (QFileInfo::exists(cachedSmall) ? cachedSmall : QString{});

        if (localIdx >= 0) {
            RomEntry &lr = unified[localIdx];
            lr.rommId = rr.id;
            lr.rommSlug = rr.platformSlug;
            lr.hasMultipleFiles = rr.hasMultipleFiles;
            if (!rr.name.isEmpty() && (lr.title.isEmpty() || lr.title == cleanRomTitle(lr.fileName)))
                lr.title = rr.name;
            lr.coverUrlSmall = !rr.pathCoverSmall.isEmpty() ? rr.pathCoverSmall : rr.urlCover;
            lr.coverUrlLarge = !rr.pathCoverLarge.isEmpty() ? rr.pathCoverLarge : lr.coverUrlSmall;
            if (!rr.summary.isEmpty()) lr.summary = rr.summary;
            if (!rr.regions.isEmpty()) lr.regions = rr.regions;
            if (!rr.genres.isEmpty()) lr.genres = rr.genres;
            if ((lr.boxArtPath.isEmpty() || !QFileInfo::exists(lr.boxArtPath)) && !cachedArt.isEmpty())
                lr.boxArtPath = cachedArt;
            if (localIdx < m_localRoms.size()) {
                m_localRoms[localIdx].rommId = lr.rommId;
                m_localRoms[localIdx].rommSlug = lr.rommSlug;
                m_localRoms[localIdx].title = lr.title;
                m_localRoms[localIdx].coverUrlSmall = lr.coverUrlSmall;
                m_localRoms[localIdx].coverUrlLarge = lr.coverUrlLarge;
                m_localRoms[localIdx].summary = lr.summary;
            }
            matchedRommIds.insert(rr.id);
        } else {
            RomEntry cloud;
            cloud.id = QStringLiteral("romm_%1").arg(rr.id);
            cloud.systemId = sysId;
            cloud.title = rr.name.isEmpty() ? cleanRomTitle(rr.fsName) : rr.name;
            cloud.fileName = rr.fsName.isEmpty() ? (cloud.title + QStringLiteral(".rom")) : rr.fsName;
            cloud.fileSizeBytes = rr.fsSizeBytes;
            cloud.rommId = rr.id;
            cloud.rommSlug = rr.platformSlug;
            cloud.installedLocally = false;
            cloud.playableOnDevice = playable;
            cloud.hasMultipleFiles = rr.hasMultipleFiles;
            cloud.coverUrlSmall = !rr.pathCoverSmall.isEmpty() ? rr.pathCoverSmall : rr.urlCover;
            cloud.coverUrlLarge = !rr.pathCoverLarge.isEmpty() ? rr.pathCoverLarge : cloud.coverUrlSmall;
            cloud.summary = rr.summary;
            cloud.regions = rr.regions;
            cloud.genres = rr.genres;
            if (sysId == QLatin1String("ports"))
                cloud.portSlug = PortManager::resolvePortSlug(cloud);
            if (!cachedArt.isEmpty())
                cloud.boxArtPath = cachedArt;
            unified.append(cloud);
        }
    }

    std::sort(unified.begin(), unified.end(), [](const RomEntry &a, const RomEntry &b) {
        if (a.systemId != b.systemId)
            return a.systemId < b.systemId;
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });
    m_roms = std::move(unified);
}

int RetroidLibrary::rescanRoms() {
    // Preserve user favorites, playtimes, overrides, RomM links, and local boxart paths across rescans
    QHash<QString, RomEntry> existing;
    for (const RomEntry &r : m_localRoms)
        existing.insert(r.id, r);

    QStringList roots;
    roots.append(romsRootDir());
    for (const QString &extra : m_cfg.extraRomRoots) {
        const QString trimmed = extra.trimmed();
        if (!trimmed.isEmpty() && QDir(trimmed).exists() && !roots.contains(trimmed))
            roots.append(trimmed);
    }

    QVector<RomEntry> scanned;
    QSet<QString> seenIds;

    auto scanSysDir = [&](const SystemSpec &sys, const QString &sysDir) {
        if (!QDir(sysDir).exists())
            return;

        QSet<QString> extSet;
        for (const QString &e : sys.extensions)
            extSet.insert(e.toLower());

        QDirIterator it(sysDir, QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            const QString ext = fi.suffix().toLower();
            if (!extSet.contains(ext))
                continue;
            // Skip multi-track .bin files if a matching .cue exists OR if inside a per-game subfolder with any .cue/.m3u
            if (ext == QLatin1String("bin") &&
                (sys.id == QLatin1String("psx") || sys.id == QLatin1String("saturn") || sys.id == QLatin1String("megadrive"))) {
                const QString cuePath = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".cue");
                if (QFileInfo::exists(cuePath))
                    continue;
                if (fi.absolutePath() != QDir(sysDir).absolutePath()) {
                    const QDir subDir(fi.absolutePath());
                    if (!subDir.entryList({QStringLiteral("*.cue"), QStringLiteral("*.m3u")}, QDir::Files).isEmpty())
                        continue;
                }
            }
            // Skip individual disc files when an .m3u playlist exists in the same per-game subfolder
            if ((ext == QLatin1String("chd") || ext == QLatin1String("cue") || ext == QLatin1String("iso") || ext == QLatin1String("rvz")) &&
                fi.absolutePath() != QDir(sysDir).absolutePath()) {
                if (!QDir(fi.absolutePath()).entryList({QStringLiteral("*.m3u")}, QDir::Files).isEmpty())
                    continue;
            }
            // For Recompiled Ports, skip executables inside runtime/AppData/memcard helper trees
            if (sys.id == QLatin1String("ports")) {
                const QString relFromSys = QDir(sysDir).relativeFilePath(fi.absoluteFilePath());
                const QString lowRel = relFromSys.toLower();
                if (lowRel.contains(QLatin1String("/runtime/")) || lowRel.startsWith(QLatin1String("runtime/")) ||
                    lowRel.contains(QLatin1String("/appdata/")) || lowRel.contains(QLatin1String("/memcard/"))) {
                    continue;
                }
            }

            const QString canon = fi.canonicalFilePath().isEmpty() ? fi.absoluteFilePath() : fi.canonicalFilePath();
            const QString id = stableRomId(sys.id, canon);
            if (seenIds.contains(id))
                continue;
            seenIds.insert(id);

            RomEntry r;
            if (existing.contains(id)) {
                r = existing.value(id);
            } else {
                r.id = id;
                r.systemId = sys.id;
            }
            r.fileName = fi.fileName();
            r.filePath = canon;
            r.fileSizeBytes = fi.size();
            r.installedLocally = true;
            r.playableOnDevice = !sys.browseOnly && isPlayableOnSm6125(sys.id);
            if (sys.id == QLatin1String("ports")) {
                QDir pDir = fi.dir();
                if (pDir.dirName().compare(QStringLiteral("gamedata"), Qt::CaseInsensitive) == 0)
                    pDir.cdUp();
                if (r.title.isEmpty() || r.title.compare(QStringLiteral("SPEED2"), Qt::CaseInsensitive) == 0)
                    r.title = pDir.dirName();
                r.portSlug = PortManager::resolvePortSlug(r);
                if (r.portSlug == QLatin1String("nfsu2") && r.title.compare(QStringLiteral("Need for Speed Underground 2"), Qt::CaseInsensitive) == 0)
                    r.title = QStringLiteral("Need for Speed: Underground 2");
            } else if (r.title.isEmpty()) {
                r.title = cleanRomTitle(fi.fileName());
            }

            // Auto-attach pre-existing local box art if present in ~/DuoLibrary/Games/Media/<sys>/boxart/
            if (r.boxArtPath.isEmpty() || !QFileInfo::exists(r.boxArtPath)) {
                const QString artDir = mediaDir() + QLatin1Char('/') + sys.id + QStringLiteral("/boxart");
                const QStringList artCands = {
                    artDir + QLatin1Char('/') + r.id + QStringLiteral(".png"),
                    artDir + QLatin1Char('/') + r.id + QStringLiteral(".jpg"),
                    artDir + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".png"),
                    artDir + QLatin1Char('/') + r.title + QStringLiteral(".png"),
                };
                for (const QString &ac : artCands) {
                    if (QFileInfo::exists(ac)) {
                        r.boxArtPath = ac;
                        break;
                    }
                }
            }
            scanned.append(r);
        }
    };

    for (const SystemSpec &sys : m_systems) {
        for (const QString &root : roots)
            scanSysDir(sys, root + QLatin1Char('/') + sys.id);
        const QString customSysDir = m_cfg.romm.platformLocalDirOverrides.value(sys.id).trimmed();
        if (!customSysDir.isEmpty())
            scanSysDir(sys, customSysDir);
    }

    std::sort(scanned.begin(), scanned.end(), [](const RomEntry &a, const RomEntry &b) {
        if (a.systemId != b.systemId)
            return a.systemId < b.systemId;
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });

    m_localRoms = std::move(scanned);
    rebuildUnifiedRoms();
    saveIndex();
    Q_EMIT libraryUpdated();
    return m_roms.size();
}

QVector<RomEntry> RetroidLibrary::romsForSystem(const QString &systemId,
                                                const QString &searchFilter,
                                                bool favoritesOnly,
                                                LibrarySourceFilter sourceFilter) const {
    const QString q = searchFilter.trimmed().toLower();
    QVector<RomEntry> out;
    for (const RomEntry &r : m_roms) {
        if (!systemId.isEmpty() && systemId != QLatin1String("all") && systemId != QLatin1String("recent") &&
            r.systemId != systemId) {
            continue;
        }
        if (favoritesOnly && !r.favorite)
            continue;
        if (sourceFilter == LibrarySourceFilter::Local && !r.installedLocally)
            continue;
        if (sourceFilter == LibrarySourceFilter::RomM && r.rommId <= 0)
            continue;
        if (sourceFilter == LibrarySourceFilter::Ports && r.systemId != QLatin1String("ports"))
            continue;
        if (!q.isEmpty() &&
            !r.title.toLower().contains(q) &&
            !r.fileName.toLower().contains(q) &&
            !r.systemId.toLower().contains(q)) {
            continue;
        }
        out.append(r);
    }
    if (systemId == QLatin1String("recent")) {
        std::sort(out.begin(), out.end(), [](const RomEntry &a, const RomEntry &b) {
            if (a.lastPlayedEpochMs != b.lastPlayedEpochMs)
                return a.lastPlayedEpochMs > b.lastPlayedEpochMs;
            return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
        });
    }
    return out;
}

QVector<RomEntry> RetroidLibrary::recentRoms(int maxCount) const {
    QVector<RomEntry> out;
    for (const RomEntry &r : m_roms) {
        if (r.lastPlayedEpochMs > 0)
            out.append(r);
    }
    std::sort(out.begin(), out.end(), [](const RomEntry &a, const RomEntry &b) {
        return a.lastPlayedEpochMs > b.lastPlayedEpochMs;
    });
    if (out.size() > maxCount)
        out.resize(maxCount);
    return out;
}

RomEntry *RetroidLibrary::findRomById(const QString &romId) {
    for (RomEntry &r : m_roms) {
        if (r.id == romId)
            return &r;
    }
    return nullptr;
}

RomEntry *RetroidLibrary::findRomByRommId(int rommId) {
    if (rommId <= 0)
        return nullptr;
    for (RomEntry &r : m_roms) {
        if (r.rommId == rommId)
            return &r;
    }
    return nullptr;
}

void RetroidLibrary::toggleFavorite(const QString &romId) {
    for (RomEntry &r : m_localRoms) {
        if (r.id == romId) {
            r.favorite = !r.favorite;
            break;
        }
    }
    if (RomEntry *r = findRomById(romId)) {
        r->favorite = !r->favorite;
        saveIndex();
        Q_EMIT libraryUpdated();
    }
}

void RetroidLibrary::recordPlaySession(const QString &romId, qint64 addedSeconds) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (RomEntry &r : m_localRoms) {
        if (r.id == romId) {
            r.lastPlayedEpochMs = now;
            if (addedSeconds > 0)
                r.playTimeSeconds += addedSeconds;
            break;
        }
    }
    if (RomEntry *r = findRomById(romId)) {
        r->lastPlayedEpochMs = now;
        if (addedSeconds > 0)
            r->playTimeSeconds += addedSeconds;
        saveIndex();
        Q_EMIT libraryUpdated();
    }
}

QString RetroidLibrary::saveRamPathForRom(const RomEntry &rom) {
    if (rom.systemId == QLatin1String("ports"))
        return PortManager::portSaveZipPath(rom);
    const QString d = savesDir() + QLatin1Char('/') + rom.systemId;
    QDir().mkpath(d);
    const QString stem = sanitizeFileKey(QFileInfo(rom.fileName).completeBaseName());
    return d + QLatin1Char('/') + (stem.isEmpty() ? rom.id : stem) + QStringLiteral(".srm");
}

QVector<SaveSlotInfo> RetroidLibrary::saveSlotsForRom(const RomEntry &rom) {
    const QString d = statesDir() + QLatin1Char('/') + rom.systemId;
    QDir().mkpath(d);
    const QString stem = sanitizeFileKey(QFileInfo(rom.fileName).completeBaseName());
    const QString base = d + QLatin1Char('/') + (stem.isEmpty() ? rom.id : stem);

    QVector<SaveSlotInfo> slots;
    slots.reserve(6);
    for (int i = 0; i < 6; ++i) {
        SaveSlotInfo info;
        info.slot = i;
        info.statePath = QStringLiteral("%1.slot%2.state").arg(base).arg(i);
        info.thumbPath = QStringLiteral("%1.slot%2.png").arg(base).arg(i);
        const QFileInfo fi(info.statePath);
        info.exists = fi.exists() && fi.size() > 0;
        if (info.exists)
            info.modifiedEpochMs = fi.lastModified().toMSecsSinceEpoch();
        slots.append(info);
    }
    return slots;
}

QVector<BiosStatus> RetroidLibrary::verifyBiosFiles() const {
    const QString dir = biosDir();
    QVector<BiosStatus> out;
    for (const BiosRequirement &req : defaultBiosRequirements()) {
        BiosStatus st;
        st.req = req;
        // Case-insensitive search in ~/DuoLibrary/Games/BIOS and ~/DuoLibrary/Games/BIOS/<systemId>
        const QStringList searchDirs = {dir, dir + QLatin1Char('/') + req.systemId};
        for (const QString &sd : searchDirs) {
            const QString exact = sd + QLatin1Char('/') + req.fileName;
            if (QFileInfo::exists(exact)) {
                st.found = true;
                st.resolvedPath = exact;
                break;
            }
            const QFileInfoList entries = QDir(sd).entryInfoList(QDir::Files | QDir::Readable);
            for (const QFileInfo &fi : entries) {
                if (fi.fileName().compare(req.fileName, Qt::CaseInsensitive) == 0) {
                    st.found = true;
                    st.resolvedPath = fi.absoluteFilePath();
                    break;
                }
            }
            if (st.found)
                break;
        }
        if (!st.found && req.systemId == QLatin1String("ps2")) {
            // Accept any genuine >= 4 MiB PS2 BIOS dump (e.g. Redump ps2-0230a-*.bin or SCPH-*.bin) in BIOS/ps2/
            const QString ps2Dir = dir + QStringLiteral("/ps2");
            const QFileInfoList entries = QDir(ps2Dir).entryInfoList(QDir::Files | QDir::Readable);
            QFileInfo best;
            auto rankPs2 = [](const QString &name) -> int {
                const QString l = name.toLower();
                if (l.startsWith(QLatin1String("ps2-0230a"))) return 100;
                if (l.startsWith(QLatin1String("ps2-0220a")) || l.contains(QLatin1String("39001"))) return 90;
                if (l.startsWith(QLatin1String("ps2-")) && l.contains(QLatin1String("a-"))) return 80;
                return 50;
            };
            int bestRank = -1;
            for (const QFileInfo &fi : entries) {
                const QString ext = fi.suffix().toLower();
                if ((ext == QLatin1String("bin") || ext == QLatin1String("rom")) && fi.size() >= 4000000) {
                    const int r = rankPs2(fi.fileName());
                    if (r > bestRank) {
                        bestRank = r;
                        best = fi;
                    }
                }
            }
            if (best.exists()) {
                st.found = true;
                st.resolvedPath = best.absoluteFilePath();
                st.actualMd5 = computeFileMd5(st.resolvedPath);
                st.md5Match = true;
            }
        } else if (st.found) {
            st.actualMd5 = computeFileMd5(st.resolvedPath);
            st.md5Match = req.expectedMd5.isEmpty() ||
                          (st.actualMd5.compare(req.expectedMd5, Qt::CaseInsensitive) == 0);
        }
        out.append(st);
    }
    return out;
}

QVector<CoreInfo> RetroidLibrary::listKnownCores() const {
    struct Def { const char *name; const char *label; const char *sys; };
    static const Def kDefs[] = {
        {"mgba", "mGBA", "GBA / GB / GBC"},
        {"gambatte", "Gambatte", "GB / GBC"},
        {"nestopia", "Nestopia UE", "NES"},
        {"fceumm", "FCEUmm", "NES"},
        {"snes9x", "Snes9x", "SNES"},
        {"bsnes_mercury_performance", "bsnes Performance", "SNES"},
        {"bsnes_mercury_balanced", "bsnes Balanced", "SNES"},
        {"melonds", "melonDS", "NDS"},
        {"melondsds", "melonDS DS", "NDS"},
        {"desmume", "DeSmuME", "NDS"},
        {"genesis_plus_gx", "Genesis Plus GX", "Genesis / MD / CD / SMS / GG"},
        {"picodrive", "PicoDrive", "Sega 32X / Genesis / SMS"},
        {"yabasanshiro", "YabaSanshiro", "Sega Saturn"},
        {"yabause", "Yabause (HLE)", "Sega Saturn"},
        {"kronos", "Kronos", "Sega Saturn"},
        {"mednafen_saturn", "Beetle Saturn", "Sega Saturn"},
        {"swanstation", "SwanStation", "PS1"},
        {"pcsx_rearmed", "PCSX ReARMed", "PS1"},
        {"mupen64plus_next", "Mupen64Plus-Next", "N64"},
        {"flycast", "Flycast", "Dreamcast"},
        {"ppsspp", "PPSSPP", "PSP"},
        {"citra", "Citra", "3DS"},
        {"fbneo", "FinalBurn Neo", "Arcade"},
    };

    const QString userDir = userCoresDir();
    const QStringList sysDirs = {
        QStringLiteral("/usr/lib/aarch64-linux-gnu/libretro"),
        QStringLiteral("/usr/lib/libretro"),
        QStringLiteral("/usr/local/lib/libretro"),
    };

    QVector<CoreInfo> out;
    for (const auto &d : kDefs) {
        CoreInfo ci;
        ci.coreName = QString::fromLatin1(d.name);
        ci.displayName = QString::fromLatin1(d.label);
        ci.systemIds = QString::fromLatin1(d.sys);
        ci.buildbotZipName = ci.coreName + QStringLiteral("_libretro.so.zip");
        const QString soName = ci.coreName + QStringLiteral("_libretro.so");

        const QString userPath = userDir + QLatin1Char('/') + soName;
        if (QFileInfo::exists(userPath)) {
            ci.installedPath = userPath;
            ci.sourceKind = QStringLiteral("user-buildbot");
        } else {
            for (const QString &sd : sysDirs) {
                const QString p = sd + QLatin1Char('/') + soName;
                if (QFileInfo::exists(p)) {
                    ci.installedPath = p;
                    ci.sourceKind = QStringLiteral("system-apt");
                    break;
                }
            }
        }
        if (ci.installedPath.isEmpty())
            ci.sourceKind = QStringLiteral("missing");
        out.append(ci);
    }
    return out;
}

QString RetroidLibrary::resolveCorePathForRom(const RomEntry &rom) const {
    auto findByName = [](const QString &coreName) -> QString {
        if (coreName.isEmpty())
            return {};
        if (QFileInfo::exists(coreName))
            return coreName;
        const QString so = coreName.endsWith(QLatin1String(".so"))
                               ? coreName
                               : (coreName + QStringLiteral("_libretro.so"));
        const QStringList dirs = {
            userCoresDir(),
            QStringLiteral("/usr/lib/aarch64-linux-gnu/libretro"),
            QStringLiteral("/usr/lib/libretro"),
            QStringLiteral("/usr/local/lib/libretro"),
        };
        for (const QString &d : dirs) {
            const QString p = d + QLatin1Char('/') + so;
            if (QFileInfo::exists(p))
                return p;
        }
        return {};
    };

    if (!rom.preferredCoreOverride.isEmpty()) {
        if (const QString p = findByName(rom.preferredCoreOverride); !p.isEmpty())
            return p;
    }
    if (m_cfg.systemCoreOverrides.contains(rom.systemId)) {
        const QString ov = m_cfg.systemCoreOverrides.value(rom.systemId);
        if (!ov.startsWith(QLatin1String("standalone:"))) {
            if (const QString p = findByName(ov); !p.isEmpty())
                return p;
        }
    }
    if (const SystemSpec *sys = findSystem(rom.systemId)) {
        for (const QString &core : sys->preferredCores) {
            if (const QString p = findByName(core); !p.isEmpty())
                return p;
        }
    }
    return {};
}

QString RetroidLibrary::resolveStandaloneBinaryForSystem(const QString &systemId) const {
    if (m_cfg.systemCoreOverrides.contains(systemId)) {
        const QString ov = m_cfg.systemCoreOverrides.value(systemId);
        if (ov.startsWith(QLatin1String("standalone:"))) {
            const QString bin = ov.mid(11).trimmed();
            const QString found = QStandardPaths::findExecutable(bin);
            if (!found.isEmpty())
                return found;
        }
    }
    if (const SystemSpec *sys = findSystem(systemId)) {
        for (const QString &bin : sys->standaloneBins) {
            const QString found = QStandardPaths::findExecutable(bin);
            if (!found.isEmpty())
                return found;
        }
    }
    return {};
}

bool RetroidLibrary::extractSoFromZipBytes(const QByteArray &zipBytes,
                                           const QString &destDir,
                                           QString &outSoPath,
                                           QString &errMsg) {
    const uchar *buf = reinterpret_cast<const uchar *>(zipBytes.constData());
    const size_t len = static_cast<size_t>(zipBytes.size());
    if (len < 22) {
        errMsg = QStringLiteral("ZIP payload too small");
        return false;
    }

    // Locate End-of-Central-Directory (PK\x05\x06)
    size_t eocd = len - 22;
    const size_t minSearch = (len > 65557) ? (len - 65557) : 0;
    bool foundEocd = false;
    while (true) {
        if (buf[eocd] == 0x50 && buf[eocd + 1] == 0x4b && buf[eocd + 2] == 0x05 && buf[eocd + 3] == 0x06) {
            foundEocd = true;
            break;
        }
        if (eocd == minSearch)
            break;
        --eocd;
    }
    if (!foundEocd) {
        errMsg = QStringLiteral("Invalid ZIP archive (no EOCD)");
        return false;
    }

    const uint16_t entries = readLe16(buf + eocd + 10);
    const uint32_t cdOffset = readLe32(buf + eocd + 16);
    size_t pos = cdOffset;

    for (uint16_t i = 0; i < entries && pos + 46 <= len; ++i) {
        if (buf[pos] != 0x50 || buf[pos + 1] != 0x4b || buf[pos + 2] != 0x01 || buf[pos + 3] != 0x02)
            break;
        const uint16_t method = readLe16(buf + pos + 10);
        const uint32_t compSize = readLe32(buf + pos + 20);
        const uint32_t uncompSize = readLe32(buf + pos + 24);
        const uint16_t nameLen = readLe16(buf + pos + 28);
        const uint16_t extraLen = readLe16(buf + pos + 30);
        const uint16_t commentLen = readLe16(buf + pos + 32);
        const uint32_t localOff = readLe32(buf + pos + 42);
        if (pos + 46 + nameLen > len)
            break;
        const QString entryName = QString::fromUtf8(reinterpret_cast<const char *>(buf + pos + 46), nameLen);
        pos += 46 + nameLen + extraLen + commentLen;

        if (!entryName.endsWith(QLatin1String(".so"), Qt::CaseInsensitive))
            continue;
        if (localOff + 30 > len)
            continue;
        const uint16_t lNameLen = readLe16(buf + localOff + 26);
        const uint16_t lExtraLen = readLe16(buf + localOff + 28);
        const size_t dataOff = localOff + 30 + lNameLen + lExtraLen;
        if (dataOff + compSize > len) {
            errMsg = QStringLiteral("Truncated ZIP entry data");
            return false;
        }

        QByteArray rawSo;
        if (method == 0) {
            rawSo = QByteArray(reinterpret_cast<const char *>(buf + dataOff), static_cast<qsizetype>(compSize));
        } else if (method == 8) {
            if (!inflateRawDeflate(buf + dataOff, compSize, uncompSize, rawSo)) {
                errMsg = QStringLiteral("zlib inflate failed for %1").arg(entryName);
                return false;
            }
        } else {
            errMsg = QStringLiteral("Unsupported ZIP compression method %1").arg(method);
            return false;
        }

        QDir().mkpath(destDir);
        const QString baseName = QFileInfo(entryName).fileName();
        outSoPath = destDir + QLatin1Char('/') + baseName;
        QSaveFile sf(outSoPath);
        if (!sf.open(QIODevice::WriteOnly) || sf.write(rawSo) != rawSo.size() || !sf.commit()) {
            errMsg = QStringLiteral("Failed writing %1").arg(outSoPath);
            return false;
        }
        QFile::setPermissions(outSoPath,
                              QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                              QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                              QFileDevice::ReadOther | QFileDevice::ExeOther);
        return true;
    }

    errMsg = QStringLiteral("ZIP archive did not contain a .so libretro core");
    return false;
}

void RetroidLibrary::downloadCoreFromBuildbot(const QString &coreName) {
    QString base = m_cfg.buildbotBaseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    const QString zipName = coreName.endsWith(QLatin1String(".zip"))
                                ? coreName
                                : (coreName + QStringLiteral("_libretro.so.zip"));
    const QString url = base + QLatin1Char('/') + zipName;

    Q_EMIT coreDownloadProgress(coreName, QStringLiteral("Downloading %1...").arg(coreName));
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(30000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "DuoRetroid/1.0 (+DuoLinux ARM64)");

    QNetworkReply *reply = m_nam->get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, coreName]() {
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray bytes = reply->readAll();
        reply->deleteLater();

        if (err != QNetworkReply::NoError || (code > 0 && code >= 400) || bytes.isEmpty()) {
            Q_EMIT coreDownloadFinished(coreName, false,
                                        (code > 0) ? QStringLiteral("HTTP %1 downloading %2").arg(code).arg(coreName)
                                                   : errStr);
            return;
        }
        QString outSo;
        QString zipErr;
        if (!extractSoFromZipBytes(bytes, userCoresDir(), outSo, zipErr)) {
            Q_EMIT coreDownloadFinished(coreName, false, zipErr);
            return;
        }
        Q_EMIT coreDownloadFinished(coreName, true, QStringLiteral("Installed %1").arg(coreName));
    });
}

void RetroidLibrary::scrapeBoxArtForRom(const RomEntry &rom) {
    if (rom.id.isEmpty() || m_inflightScrape.contains(rom.id))
        return;
    const SystemSpec *sys = findSystem(rom.systemId);
    if (!sys || sys->thumbnailRepoName.isEmpty())
        return;

    QString base = m_cfg.thumbnailBaseUrl.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);

    const QString repoEnc = QString::fromUtf8(QUrl::toPercentEncoding(sys->thumbnailRepoName));
    const QString stem = sanitizeThumbnailName(QFileInfo(rom.fileName).completeBaseName());
    const QString clean = sanitizeThumbnailName(rom.title);
    QStringList names;
    if (!stem.isEmpty()) names.append(stem);
    if (!clean.isEmpty() && !names.contains(clean)) names.append(clean);
    if (names.isEmpty())
        return;

    m_inflightScrape.insert(rom.id);

    auto tryNext = std::make_shared<std::function<void(int)>>();
    *tryNext = [this, rom, base, repoEnc, names, tryNext](int idx) {
        if (idx >= names.size()) {
            m_inflightScrape.remove(rom.id);
            if (m_scrapingBatch)
                pumpScrapeQueue();
            return;
        }
        const QString fileEnc = QString::fromUtf8(QUrl::toPercentEncoding(names.at(idx) + QStringLiteral(".png")));
        const QString url = QStringLiteral("%1/%2/Named_Boxarts/%3").arg(base, repoEnc, fileEnc);
        QNetworkRequest req{QUrl(url)};
        req.setTransferTimeout(8000);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        QNetworkReply *reply = m_nam->get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, rom, idx, tryNext]() {
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            const auto err = reply->error();
            const QByteArray bytes = reply->readAll();
            reply->deleteLater();

            if (err == QNetworkReply::NoError && code >= 200 && code < 300 && bytes.size() > 64) {
                const QString artDir = mediaDir() + QLatin1Char('/') + rom.systemId + QStringLiteral("/boxart");
                QDir().mkpath(artDir);
                const QString dstPath = artDir + QLatin1Char('/') + rom.id + QStringLiteral(".png");
                QSaveFile sf(dstPath);
                if (sf.open(QIODevice::WriteOnly) && sf.write(bytes) == bytes.size() && sf.commit()) {
                    for (RomEntry &lr : m_localRoms) {
                        if (lr.id == rom.id) {
                            lr.boxArtPath = dstPath;
                            break;
                        }
                    }
                    if (RomEntry *entry = findRomById(rom.id)) {
                        entry->boxArtPath = dstPath;
                        saveIndex();
                    }
                    m_inflightScrape.remove(rom.id);
                    Q_EMIT boxArtUpdated(rom.id, dstPath);
                    if (m_scrapingBatch)
                        pumpScrapeQueue();
                    return;
                }
            }
            (*tryNext)(idx + 1);
        });
    };
    (*tryNext)(0);
}

void RetroidLibrary::scrapeMissingForSystem(const QString &systemId) {
    m_scrapeQueue.clear();
    for (const RomEntry &r : m_roms) {
        if (!systemId.isEmpty() && systemId != QLatin1String("all") && r.systemId != systemId)
            continue;
        if (r.boxArtPath.isEmpty() || !QFileInfo::exists(r.boxArtPath))
            m_scrapeQueue.append(r.id);
    }
    if (m_scrapeQueue.isEmpty()) {
        Q_EMIT scrapeProgress(QStringLiteral("Artwork up to date"));
        return;
    }
    m_scrapingBatch = true;
    Q_EMIT scrapeProgress(QStringLiteral("Fetching art (%1 left)...").arg(m_scrapeQueue.size()));
    pumpScrapeQueue();
}

void RetroidLibrary::cancelScraping() {
    m_scrapingBatch = false;
    m_scrapeQueue.clear();
}

void RetroidLibrary::pumpScrapeQueue() {
    if (!m_scrapingBatch)
        return;
    while (!m_scrapeQueue.isEmpty() && m_inflightScrape.size() < 2) {
        const QString id = m_scrapeQueue.takeFirst();
        if (const RomEntry *r = findRomById(id)) {
            Q_EMIT scrapeProgress(QStringLiteral("Fetching %1 (%2 left)...").arg(r->title).arg(m_scrapeQueue.size()));
            scrapeBoxArtForRom(*r);
        }
    }
    if (m_scrapeQueue.isEmpty() && m_inflightScrape.isEmpty()) {
        m_scrapingBatch = false;
        Q_EMIT scrapeProgress(QStringLiteral("Artwork updated"));
    }
}

QPixmap RetroidLibrary::loadScaledBoxArt(const RomEntry &rom, const QSize &targetSize) const {
    if (rom.boxArtPath.isEmpty() || !QFileInfo::exists(rom.boxArtPath))
        return {};
    if (targetSize.width() <= 0 || targetSize.height() <= 0)
        return {};

    // Check pre-scaled disk cache first
    const QString cachePath = QStringLiteral("%1/%2_%3x%4.png")
                                  .arg(thumbCacheDir(), rom.id)
                                  .arg(targetSize.width())
                                  .arg(targetSize.height());
    if (QFileInfo::exists(cachePath)) {
        QPixmap cached;
        if (cached.load(cachePath))
            return cached;
    }

    // Use QImageReader::setScaledSize() for fast low-memory DCT downscaling
    QImageReader reader(rom.boxArtPath);
    reader.setAutoTransform(true);
    const QSize orig = reader.size();
    if (orig.isValid()) {
        const QSize scaled = orig.scaled(targetSize, Qt::KeepAspectRatio);
        reader.setScaledSize(scaled);
    }
    const QImage img = reader.read();
    if (img.isNull())
        return {};
    img.save(cachePath, "PNG");
    return QPixmap::fromImage(img);
}

} // namespace duoretroid
