#include "steam_library.h"
#include "duo_paths.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QJsonDocument>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>

namespace duosteam {

namespace {

QString sanitizeFileId(const QString &id) {
    QString out;
    out.reserve(id.size());
    for (const QChar c : id) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out;
}

QString artCacheKey(const QString &gameId, bool hero, const QSize &sz) {
    return QStringLiteral("%1_%2_%3x%4")
        .arg(gameId, hero ? QStringLiteral("hero") : QStringLiteral("box"))
        .arg(sz.width())
        .arg(sz.height());
}

// Compute DCT-friendly scaled size preserving aspect ratio.
QSize scaledDecodeSize(const QSize &orig, const QSize &target) {
    if (!orig.isValid() || orig.isEmpty() || !target.isValid() || target.isEmpty())
        return target;
    if (orig.width() <= target.width() && orig.height() <= target.height())
        return orig;
    return orig.scaled(target, Qt::KeepAspectRatioByExpanding);
}

bool isIgnoredHelperExe(const QString &lowerName) {
    static const QStringList kSkip = {
        QStringLiteral("unins"),
        QStringLiteral("uninstall"),
        QStringLiteral("vcredist"),
        QStringLiteral("dxsetup"),
        QStringLiteral("crashhandler"),
        QStringLiteral("crashreport"),
        QStringLiteral("unitycrashhandler"),
        QStringLiteral("ue4prereq"),
        QStringLiteral("redist"),
        QStringLiteral("dotnet"),
        QStringLiteral("setup.exe"),
        QStringLiteral("helper"),
    };
    for (const QString &tok : kSkip) {
        if (lowerName.contains(tok))
            return true;
    }
    return false;
}

} // namespace

SteamLibrary::SteamLibrary(QObject *parent)
    : QObject(parent),
      m_nam(new QNetworkAccessManager(this)),
      m_artMemCache(64) {
    ensureDefaultFolders();
    openAndLoadDatabase();
}

SteamLibrary::~SteamLibrary() {
    m_db.close();
}

QString SteamLibrary::configDir() {
    return duoshared::DuoPaths::appConfigDir(QStringLiteral("duosteam"));
}

QString SteamLibrary::databasePath() {
    return configDir() + QStringLiteral("/duosteam.db");
}

QString SteamLibrary::artworkCacheDir() {
    return duoshared::DuoPaths::appCacheDir(QStringLiteral("duosteam")) + QStringLiteral("/art");
}

QString SteamLibrary::defaultInstallRoot() {
    return duoshared::DuoPaths::gamesDir() + QStringLiteral("/Steam");
}

QString SteamLibrary::defaultPrefixesRoot() {
    return defaultInstallRoot() + QStringLiteral("/prefixes");
}

void SteamLibrary::ensureDefaultFolders() {
    QDir().mkpath(configDir());
    QDir().mkpath(artworkCacheDir());
    QDir().mkpath(defaultInstallRoot());
    QDir().mkpath(defaultPrefixesRoot());
}

void SteamLibrary::openAndLoadDatabase() {
    m_cfg.libraryInstallRoot = defaultInstallRoot();
    m_cfg.prefixesRoot = defaultPrefixesRoot();

    if (!m_db.open(databasePath()))
        return;

    const QString cfgJson = m_db.getValue(QStringLiteral("config/global"));
    if (!cfgJson.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(cfgJson.toUtf8());
        if (doc.isObject()) {
            m_cfg = DuoSteamConfig::fromJson(doc.object());
            if (m_cfg.libraryInstallRoot.isEmpty())
                m_cfg.libraryInstallRoot = defaultInstallRoot();
            if (m_cfg.prefixesRoot.isEmpty())
                m_cfg.prefixesRoot = defaultPrefixesRoot();
        }
    } else {
        saveConfigLocked();
    }

    const QString accJson = m_db.getValue(QStringLiteral("account/state"));
    if (!accJson.isEmpty()) {
        const QJsonDocument doc = QJsonDocument::fromJson(accJson.toUtf8());
        if (doc.isObject())
            m_account = SteamAccountState::fromJson(doc.object());
    }

    const QMap<QString, QString> rows = m_db.listValuesByPrefix(QStringLiteral("game/"));
    for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
        const QJsonDocument doc = QJsonDocument::fromJson(it.value().toUtf8());
        if (!doc.isObject())
            continue;
        SteamGameEntry g = SteamGameEntry::fromJson(doc.object());
        if (g.id.isEmpty())
            continue;
        if (g.installed && !g.exePath.isEmpty()) {
            const QString fullExe = QFileInfo(g.exePath).isAbsolute()
                                        ? g.exePath
                                        : (g.installDir + QLatin1Char('/') + g.exePath);
            if (!QFileInfo::exists(fullExe) && !g.installDir.isEmpty() && !QDir(g.installDir).exists())
                g.installed = false;
        }
        m_games.insert(g.id, g);
    }
}

void SteamLibrary::saveConfigLocked() {
    if (!m_db.isOpen())
        return;
    const QString payload = QString::fromUtf8(QJsonDocument(m_cfg.toJson()).toJson(QJsonDocument::Compact));
    m_db.setValue(QStringLiteral("config/global"), payload);
}

void SteamLibrary::saveAccountLocked() {
    if (!m_db.isOpen())
        return;
    const QString payload = QString::fromUtf8(QJsonDocument(m_account.toJson()).toJson(QJsonDocument::Compact));
    m_db.setValue(QStringLiteral("account/state"), payload);
}

void SteamLibrary::indexGameFts(const SteamGameEntry &g) {
    if (!m_db.isOpen())
        return;
    const QString body = QStringLiteral("%1 appid %2 %3 %4 %5")
                             .arg(g.title)
                             .arg(g.appId)
                             .arg(compatTierLabel(g.compatTier),
                                  g.compatNotes,
                                  g.isLocalExe ? QStringLiteral("local exe drm-free") : QStringLiteral("steam"));
    m_db.indexChapterText(QStringLiteral("duosteam_games"), g.id, g.title, body);
}

void SteamLibrary::setConfig(const DuoSteamConfig &cfg) {
    m_cfg = cfg;
    if (m_cfg.libraryInstallRoot.isEmpty())
        m_cfg.libraryInstallRoot = defaultInstallRoot();
    if (m_cfg.prefixesRoot.isEmpty())
        m_cfg.prefixesRoot = defaultPrefixesRoot();
    QDir().mkpath(m_cfg.libraryInstallRoot);
    QDir().mkpath(m_cfg.prefixesRoot);
    saveConfigLocked();
    Q_EMIT configChanged();
}

void SteamLibrary::setAccount(const SteamAccountState &acc) {
    m_account = acc;
    saveAccountLocked();
    Q_EMIT accountChanged();
}

QVector<SteamGameEntry> SteamLibrary::allGames() const {
    QVector<SteamGameEntry> out;
    out.reserve(m_games.size());
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it)
        out.append(it.value());
    std::sort(out.begin(), out.end(), [](const SteamGameEntry &a, const SteamGameEntry &b) {
        if (a.installed != b.installed)
            return a.installed > b.installed;
        if (a.favorite != b.favorite)
            return a.favorite > b.favorite;
        if (a.lastPlayedEpoch != b.lastPlayedEpoch)
            return a.lastPlayedEpoch > b.lastPlayedEpoch;
        return a.title.compare(b.title, Qt::CaseInsensitive) < 0;
    });
    return out;
}

QVector<SteamGameEntry> SteamLibrary::filterGames(const QString &filterMode, const QString &searchQuery) const {
    const QString q = searchQuery.trimmed();
    QSet<QString> ftsMatches;
    bool useFts = false;
    if (!q.isEmpty() && m_db.isOpen() && m_db.hasFts5()) {
        const auto hits = m_db.searchBook(QStringLiteral("duosteam_games"), q, 200);
        if (!hits.isEmpty()) {
            useFts = true;
            for (const auto &h : hits)
                ftsMatches.insert(h.chapterKey);
        }
    }

    const QVector<SteamGameEntry> sorted = allGames();
    QVector<SteamGameEntry> out;
    out.reserve(sorted.size());
    for (const auto &g : sorted) {
        if (filterMode == QLatin1String("installed") && !g.installed)
            continue;
        if (filterMode == QLatin1String("favorites") && !g.favorite)
            continue;
        if (filterMode == QLatin1String("local") && !g.isLocalExe)
            continue;
        if (!q.isEmpty()) {
            const bool substrMatch = g.title.contains(q, Qt::CaseInsensitive) ||
                                     QString::number(g.appId).contains(q) ||
                                     g.compatNotes.contains(q, Qt::CaseInsensitive);
            if (!substrMatch && !(useFts && ftsMatches.contains(g.id)))
                continue;
        }
        out.append(g);
    }
    return out;
}

const SteamGameEntry *SteamLibrary::findById(const QString &id) const {
    auto it = m_games.constFind(id);
    return (it == m_games.constEnd()) ? nullptr : &it.value();
}

const SteamGameEntry *SteamLibrary::findByAppId(quint32 appId) const {
    if (appId == 0)
        return nullptr;
    for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
        if (it.value().appId == appId)
            return &it.value();
    }
    return nullptr;
}

bool SteamLibrary::upsertGame(const SteamGameEntry &game, bool emitChanged) {
    if (game.id.isEmpty())
        return false;
    SteamGameEntry copy = game;
    if (copy.appId > 0) {
        if (copy.boxArtUrl.isEmpty())
            copy.boxArtUrl = QStringLiteral("%1/%2/library_600x900.jpg").arg(m_cfg.steamCdnBaseUrl).arg(copy.appId);
        if (copy.heroArtUrl.isEmpty())
            copy.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(m_cfg.steamCdnBaseUrl).arg(copy.appId);
    }
    if (copy.launchCfg.prefixDir.isEmpty())
        copy.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + sanitizeFileId(copy.id);

    m_games.insert(copy.id, copy);
    if (m_db.isOpen()) {
        const QString payload = QString::fromUtf8(QJsonDocument(copy.toJson()).toJson(QJsonDocument::Compact));
        m_db.setValue(QStringLiteral("game/") + copy.id, payload);
        indexGameFts(copy);
    }
    if (emitChanged)
        Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::upsertGamesBulk(const QVector<SteamGameEntry> &games) {
    if (games.isEmpty())
        return true;
    const bool txn = m_db.isOpen() && m_db.beginTransaction();
    for (const auto &g : games) {
        SteamGameEntry merged = g;
        if (const SteamGameEntry *existing = findById(g.id)) {
            merged.favorite = existing->favorite;
            merged.launchCfg = existing->launchCfg;
            if (!existing->installDir.isEmpty() && merged.installDir.isEmpty())
                merged.installDir = existing->installDir;
            if (!existing->exePath.isEmpty() && merged.exePath.isEmpty())
                merged.exePath = existing->exePath;
            merged.installed = existing->installed || merged.installed;
            merged.installSizeBytes = std::max(existing->installSizeBytes, merged.installSizeBytes);
            merged.lastPlayedEpoch = std::max(existing->lastPlayedEpoch, merged.lastPlayedEpoch);
            merged.playtimeMinutes = std::max(existing->playtimeMinutes, merged.playtimeMinutes);
            if (!existing->boxArtPath.isEmpty())
                merged.boxArtPath = existing->boxArtPath;
            if (!existing->heroArtPath.isEmpty())
                merged.heroArtPath = existing->heroArtPath;
        } else {
            merged.launchCfg = m_cfg.globalDefaultLaunch;
        }
        upsertGame(merged, false);
    }
    if (txn)
        m_db.commit();
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::removeGame(const QString &id) {
    if (!m_games.contains(id))
        return false;
    m_games.remove(id);
    if (m_db.isOpen()) {
        m_db.removeValue(QStringLiteral("game/") + id);
        m_db.removeChapter(QStringLiteral("duosteam_games"), id);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::updateLaunchConfig(const QString &id, const GameLaunchConfig &cfg) {
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->launchCfg = cfg;
    if (m_db.isOpen()) {
        const QString payload = QString::fromUtf8(QJsonDocument(it->toJson()).toJson(QJsonDocument::Compact));
        m_db.setValue(QStringLiteral("game/") + id, payload);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::setFavorite(const QString &id, bool favorite) {
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->favorite = favorite;
    if (m_db.isOpen()) {
        const QString payload = QString::fromUtf8(QJsonDocument(it->toJson()).toJson(QJsonDocument::Compact));
        m_db.setValue(QStringLiteral("game/") + id, payload);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::recordPlaySession(const QString &id, qint64 elapsedSeconds) {
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->lastPlayedEpoch = QDateTime::currentSecsSinceEpoch();
    it->playtimeMinutes += std::max<qint64>(1, elapsedSeconds / 60);
    if (m_db.isOpen()) {
        const QString payload = QString::fromUtf8(QJsonDocument(it->toJson()).toJson(QJsonDocument::Compact));
        m_db.setValue(QStringLiteral("game/") + id, payload);
    }
    Q_EMIT libraryChanged();
    return true;
}

bool SteamLibrary::markGameInstalled(quint32 appId, const QString &installDir, const QString &exePath, qint64 sizeBytes) {
    const QString id = QStringLiteral("steam_%1").arg(appId);
    auto it = m_games.find(id);
    if (it == m_games.end())
        return false;
    it->installed = true;
    it->installDir = installDir;
    it->exePath = exePath.isEmpty() ? detectMainExecutable(installDir) : exePath;
    it->installSizeBytes = (sizeBytes > 0) ? sizeBytes : computeDirectorySizeBytes(installDir);
    if (m_db.isOpen()) {
        const QString payload = QString::fromUtf8(QJsonDocument(it->toJson()).toJson(QJsonDocument::Compact));
        m_db.setValue(QStringLiteral("game/") + id, payload);
    }
    Q_EMIT libraryChanged();
    return true;
}

SteamGameEntry SteamLibrary::addLocalExeGame(const QString &exePath, const QString &customTitle) {
    const QFileInfo fi(exePath);
    const QString absPath = fi.absoluteFilePath();
    const QByteArray hash = QCryptographicHash::hash(absPath.toUtf8(), QCryptographicHash::Sha1).toHex().left(12);

    SteamGameEntry g;
    g.id = QStringLiteral("local_") + QString::fromLatin1(hash);
    g.appId = 0;
    g.title = customTitle.trimmed().isEmpty() ? fi.completeBaseName() : customTitle.trimmed();
    g.installDir = fi.absolutePath();
    g.exePath = absPath;
    g.installed = fi.exists();
    g.isLocalExe = true;
    g.compatTier = CompatTier::LocalExe;
    g.compatNotes = QStringLiteral("DRM-Free / Local Windows executable");
    g.installSizeBytes = fi.exists() ? std::max<qint64>(fi.size(), computeDirectorySizeBytes(g.installDir)) : 0;
    g.launchCfg = m_cfg.globalDefaultLaunch;
    g.launchCfg.prefixDir = m_cfg.prefixesRoot + QLatin1Char('/') + g.id;
    upsertGame(g, true);
    return g;
}

int SteamLibrary::scanInstalledFolders() {
    const QDir root(m_cfg.libraryInstallRoot);
    if (!root.exists())
        return 0;

    int discovered = 0;
    const QFileInfoList subdirs = root.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &sub : subdirs) {
        if (sub.fileName().compare(QLatin1String("prefixes"), Qt::CaseInsensitive) == 0 ||
            sub.fileName().compare(QLatin1String("cache"), Qt::CaseInsensitive) == 0)
            continue;
        const QString mainExe = detectMainExecutable(sub.absoluteFilePath());
        if (mainExe.isEmpty())
            continue;

        bool alreadyKnown = false;
        for (auto it = m_games.cbegin(); it != m_games.cend(); ++it) {
            if (it.value().installDir == sub.absoluteFilePath() || it.value().exePath == mainExe) {
                alreadyKnown = true;
                break;
            }
        }
        if (!alreadyKnown) {
            addLocalExeGame(mainExe, sub.fileName());
            ++discovered;
        }
    }
    return discovered;
}

QString SteamLibrary::detectMainExecutable(const QString &dirPath) {
    QDirIterator it(dirPath, {QStringLiteral("*.exe"), QStringLiteral("*.EXE")},
                    QDir::Files, QDirIterator::Subdirectories);
    QString bestPath;
    qint64 bestScore = -1;
    const QString rootClean = QDir::cleanPath(dirPath);

    while (it.hasNext()) {
        const QString p = it.next();
        const QFileInfo fi(p);
        const QString lower = fi.fileName().toLower();
        if (isIgnoredHelperExe(lower))
            continue;
        // Prefer shallower depth and larger main binary
        const QString rel = QDir(rootClean).relativeFilePath(p);
        const int depth = rel.count(QLatin1Char('/'));
        const qint64 score = fi.size() + (depth == 0 ? 50LL * 1024LL * 1024LL : 0LL) - (depth * 4LL * 1024LL * 1024LL);
        if (score > bestScore) {
            bestScore = score;
            bestPath = p;
        }
    }
    return bestPath;
}

qint64 SteamLibrary::computeDirectorySizeBytes(const QString &dirPath) {
    qint64 total = 0;
    int filesCounted = 0;
    QDirIterator it(dirPath, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext() && filesCounted < 4000) {
        it.next();
        total += it.fileInfo().size();
        ++filesCounted;
    }
    return total;
}

QString SteamLibrary::artCachePath(const QString &gameId, bool hero) const {
    return artworkCacheDir() + QLatin1Char('/') + sanitizeFileId(gameId) +
           (hero ? QStringLiteral("_hero.img") : QStringLiteral("_box.img"));
}

QPixmap SteamLibrary::cachedArtwork(const QString &gameId, bool hero) const {
    const QString prefix = gameId + (hero ? QStringLiteral("_hero_") : QStringLiteral("_box_"));
    const QList<QString> keys = m_artMemCache.keys();
    for (const QString &k : keys) {
        if (k.startsWith(prefix)) {
            if (QPixmap *pm = m_artMemCache.object(k))
                return *pm;
        }
    }
    return {};
}

void SteamLibrary::decodeImageFileOffThread(const QString &gameId, bool hero,
                                            const QString &filePath, const QSize &targetSize) {
    const QString key = artCacheKey(gameId, hero, targetSize);
    if (m_artMemCache.contains(key)) {
        if (QPixmap *pm = m_artMemCache.object(key))
            Q_EMIT artworkReady(gameId, hero, *pm);
        return;
    }
    if (m_inFlightArt.contains(key))
        return;
    m_inFlightArt.insert(key);

    QPointer<SteamLibrary> self(this);
    QThreadPool::globalInstance()->start([self, gameId, hero, filePath, targetSize, key]() {
        QImageReader reader(filePath);
        reader.setAutoTransform(true);
        const QSize orig = reader.size();
        const QSize scaled = scaledDecodeSize(orig, targetSize);
        if (scaled.isValid() && !scaled.isEmpty())
            reader.setScaledSize(scaled); // Hardware/libjpeg DCT downscale off-thread!
        QImage img = reader.read();

        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, gameId, hero, img, key]() {
            if (!self)
                return;
            self->m_inFlightArt.remove(key);
            if (img.isNull())
                return;
            QPixmap pm = QPixmap::fromImage(img);
            self->m_artMemCache.insert(key, new QPixmap(pm));
            Q_EMIT self->artworkReady(gameId, hero, pm);
        }, Qt::QueuedConnection);
    });
}

void SteamLibrary::requestArtwork(const SteamGameEntry &game, bool hero, const QSize &targetSize) {
    const QString key = artCacheKey(game.id, hero, targetSize);
    if (QPixmap *pm = m_artMemCache.object(key)) {
        Q_EMIT artworkReady(game.id, hero, *pm);
        return;
    }

    const QString explicitPath = hero ? game.heroArtPath : game.boxArtPath;
    if (!explicitPath.isEmpty() && QFileInfo::exists(explicitPath)) {
        decodeImageFileOffThread(game.id, hero, explicitPath, targetSize);
        return;
    }

    const QString cacheFile = artCachePath(game.id, hero);
    if (QFileInfo::exists(cacheFile) && QFileInfo(cacheFile).size() > 64) {
        decodeImageFileOffThread(game.id, hero, cacheFile, targetSize);
        return;
    }

    const QString url = hero ? game.heroArtUrl : game.boxArtUrl;
    if (url.isEmpty() || m_inFlightArt.contains(key))
        return;

    m_inFlightArt.insert(key);
    QNetworkRequest req{QUrl(url)};
    req.setTransferTimeout(12000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "DuoSteam/1.0 (RetroidPocketDuoLite ARM64)");

    QNetworkReply *reply = m_nam->get(req);
    const QString gameId = game.id;
    QPointer<SteamLibrary> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, gameId, hero, cacheFile, targetSize, key]() {
        const QByteArray bytes = (reply->error() == QNetworkReply::NoError) ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (!self)
            return;
        self->m_inFlightArt.remove(key);
        if (bytes.size() < 64)
            return;

        QDir().mkpath(QFileInfo(cacheFile).absolutePath());
        QSaveFile sf(cacheFile);
        if (sf.open(QIODevice::WriteOnly)) {
            sf.write(bytes);
            sf.commit();
        }
        auto it = self->m_games.find(gameId);
        if (it != self->m_games.end()) {
            if (hero)
                it->heroArtPath = cacheFile;
            else
                it->boxArtPath = cacheFile;
        }
        self->decodeImageFileOffThread(gameId, hero, cacheFile, targetSize);
    });
}

} // namespace duosteam
