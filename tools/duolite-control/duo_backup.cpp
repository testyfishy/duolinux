// duo-backup — Native C++20 / Qt6 unified storage migrator & Nextcloud WebDAV backup/restore engine
// for Retroid Pocket Duo Lite (DuoLinux / DuoStack).
// Zero resident daemon; runs on-demand from DuoLite Control or systemd --user timer.

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QSslError>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>
#include <QXmlStreamReader>

#include <algorithm>
#include <cstdio>

namespace {

QString xdgConfigHome() {
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    if (!env.isEmpty())
        return env;
    return QDir::homePath() + QStringLiteral("/.config");
}

QString xdgDataHome() {
    const QString env = qEnvironmentVariable("XDG_DATA_HOME").trimmed();
    if (!env.isEmpty())
        return env;
    return QDir::homePath() + QStringLiteral("/.local/share");
}

QString xdgCacheHome() {
    const QString env = qEnvironmentVariable("XDG_CACHE_HOME").trimmed();
    if (!env.isEmpty())
        return env;
    return QDir::homePath() + QStringLiteral("/.cache");
}

QString configRoot() {
    const QString d = xdgConfigHome() + QStringLiteral("/duostack");
    QDir().mkpath(d);
    return d;
}

QString globalSettingsPath() {
    return configRoot() + QStringLiteral("/global.json");
}

QString backupConfigPath() {
    return configRoot() + QStringLiteral("/backup.json");
}

QString backupStatusPath() {
    return configRoot() + QStringLiteral("/backup_status.json");
}

QJsonObject readJsonFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeJsonFile(const QString &path, const QJsonObject &obj, bool secret = false) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (f.write(bytes) != bytes.size() || !f.commit())
        return false;
    if (secret)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QString libraryRoot() {
    const QString env = qEnvironmentVariable("DUO_LIBRARY_DIR").trimmed();
    if (!env.isEmpty()) {
        QDir().mkpath(env);
        return env;
    }
    const QString custom = readJsonFile(globalSettingsPath()).value(QStringLiteral("libraryRoot")).toString().trimmed();
    const QString root = custom.isEmpty() ? (QDir::homePath() + QStringLiteral("/DuoLibrary")) : custom;
    QDir().mkpath(root);
    return root;
}

qint64 dirSizeBytes(const QString &path) {
    QFileInfo rootInfo(path);
    if (!rootInfo.exists())
        return 0;
    if (rootInfo.isFile())
        return rootInfo.size();
    qint64 total = 0;
    QDirIterator it(path, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

bool copyTreeRecursive(const QString &srcDir, const QString &dstDir, bool overwrite = false) {
    QDir src(srcDir);
    if (!src.exists())
        return false;
    QDir().mkpath(dstDir);
    bool allOk = true;
    const QFileInfoList entries = src.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
    for (const QFileInfo &fi : entries) {
        const QString dstPath = dstDir + QLatin1Char('/') + fi.fileName();
        if (fi.isSymLink()) {
            if (!QFileInfo::exists(dstPath))
                QFile::link(fi.symLinkTarget(), dstPath);
        } else if (fi.isDir()) {
            if (!copyTreeRecursive(fi.absoluteFilePath(), dstPath, overwrite))
                allOk = false;
        } else {
            if (overwrite && QFileInfo::exists(dstPath))
                QFile::remove(dstPath);
            if (!QFileInfo::exists(dstPath)) {
                if (!QFile::copy(fi.absoluteFilePath(), dstPath))
                    allOk = false;
            }
        }
    }
    return allOk;
}

bool moveTreeNonDestructive(const QString &srcDir, const QString &dstDir) {
    QDir src(srcDir);
    if (!src.exists())
        return true;
    QDir().mkpath(dstDir);
    bool allMoved = true;
    const QFileInfoList entries = src.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
    for (const QFileInfo &fi : entries) {
        const QString srcPath = fi.absoluteFilePath();
        const QString dstPath = dstDir + QLatin1Char('/') + fi.fileName();
        if (fi.isDir() && !fi.isSymLink()) {
            if (!QFileInfo::exists(dstPath)) {
                if (QDir().rename(srcPath, dstPath))
                    continue;
                if (copyTreeRecursive(srcPath, dstPath, false)) {
                    QDir(srcPath).removeRecursively();
                    continue;
                }
                allMoved = false;
            } else {
                if (!moveTreeNonDestructive(srcPath, dstPath))
                    allMoved = false;
                QDir(srcPath).rmdir(QStringLiteral("."));
            }
        } else {
            if (!QFileInfo::exists(dstPath)) {
                if (QFile::rename(srcPath, dstPath))
                    continue;
                if (QFile::copy(srcPath, dstPath)) {
                    QFile::remove(srcPath);
                    continue;
                }
                allMoved = false;
            }
        }
    }
    return allMoved;
}

bool migrateLegacyDir(const QString &legacyPath, const QString &targetPath, bool createSymlink = true) {
    const QFileInfo legacyInfo(legacyPath);
    if (!legacyInfo.exists() || legacyInfo.isSymLink() || !legacyInfo.isDir())
        return false;
    if (legacyInfo.canonicalFilePath() == QFileInfo(targetPath).canonicalFilePath())
        return false;
    QDir().mkpath(targetPath);
    const bool ok = moveTreeNonDestructive(legacyPath, targetPath);
    if (ok && createSymlink) {
        const QFileInfoList rem = QDir(legacyPath).entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
        if (rem.isEmpty() && QDir().rmdir(legacyPath))
            QFile::link(targetPath, legacyPath);
    }
    return ok;
}

int removeEmptySubdirs(const QString &dirPath) {
    QDir d(dirPath);
    if (!d.exists())
        return 0;
    int removed = 0;
    const QFileInfoList sub = d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const QFileInfo &fi : sub) {
        QDir child(fi.absoluteFilePath());
        if (child.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).isEmpty()) {
            if (d.rmdir(fi.fileName()))
                ++removed;
        }
    }
    return removed;
}

struct BackupConfig {
    QString provider = QStringLiteral("nextcloud"); // nextcloud | syncthing | local
    QString nextcloudUrl;
    QString nextcloudUser;
    QString nextcloudAppPassword;
    QString nextcloudRemoteFolder = QStringLiteral("DuoLinux");
    bool allowSelfSignedSsl = false;
    bool syncConfigs = true;
    bool syncBooks = true;
    bool syncNovels = true;
    bool syncAudiobooks = true;
    bool syncManga = true;
    bool syncGameSaves = true; // Lightweight ~/DuoLibrary/Games/{Saves,States} (ROMs excluded)
    bool syncMedia = false;
    QString schedule = QStringLiteral("manual"); // manual | daily | wifi_charging
    bool onlyOnWifi = true;
    bool onlyWhenCharging = false;
    int keepSnapshots = 5;

    bool hasNextcloud() const {
        return !nextcloudUrl.trimmed().isEmpty() &&
               !nextcloudUser.trimmed().isEmpty() &&
               !nextcloudAppPassword.isEmpty();
    }
};

BackupConfig loadBackupConfig() {
    BackupConfig cfg;
    const QJsonObject o = readJsonFile(backupConfigPath());
    if (o.isEmpty())
        return cfg;
    cfg.provider = o.value(QStringLiteral("provider")).toString(cfg.provider);
    cfg.nextcloudUrl = o.value(QStringLiteral("nextcloudUrl")).toString().trimmed();
    cfg.nextcloudUser = o.value(QStringLiteral("nextcloudUser")).toString().trimmed();
    cfg.nextcloudAppPassword = o.value(QStringLiteral("nextcloudAppPassword")).toString();
    cfg.nextcloudRemoteFolder = o.value(QStringLiteral("nextcloudRemoteFolder")).toString(cfg.nextcloudRemoteFolder).trimmed();
    if (cfg.nextcloudRemoteFolder.isEmpty())
        cfg.nextcloudRemoteFolder = QStringLiteral("DuoLinux");
    cfg.allowSelfSignedSsl = o.value(QStringLiteral("allowSelfSignedSsl")).toBool(false);
    cfg.syncConfigs = o.value(QStringLiteral("syncConfigs")).toBool(true);
    cfg.syncBooks = o.value(QStringLiteral("syncBooks")).toBool(true);
    cfg.syncNovels = o.value(QStringLiteral("syncNovels")).toBool(true);
    cfg.syncAudiobooks = o.value(QStringLiteral("syncAudiobooks")).toBool(true);
    cfg.syncManga = o.value(QStringLiteral("syncManga")).toBool(true);
    cfg.syncMedia = o.value(QStringLiteral("syncMedia")).toBool(false);
    cfg.schedule = o.value(QStringLiteral("schedule")).toString(cfg.schedule);
    cfg.onlyOnWifi = o.value(QStringLiteral("onlyOnWifi")).toBool(true);
    cfg.onlyWhenCharging = o.value(QStringLiteral("onlyWhenCharging")).toBool(false);
    cfg.keepSnapshots = std::clamp(o.value(QStringLiteral("keepSnapshots")).toInt(5), 1, 20);
    return cfg;
}

void saveStatus(const QString &action, bool ok, const QString &message,
                int uploaded = 0, int skipped = 0, int downloaded = 0, int failed = 0) {
    QJsonObject o = readJsonFile(backupStatusPath());
    o.insert(QStringLiteral("lastAction"), action);
    o.insert(QStringLiteral("lastEpochSec"), static_cast<double>(QDateTime::currentSecsSinceEpoch()));
    o.insert(QStringLiteral("lastIso"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    o.insert(QStringLiteral("lastOk"), ok);
    o.insert(QStringLiteral("lastMessage"), message);
    o.insert(QStringLiteral("uploadedFiles"), uploaded);
    o.insert(QStringLiteral("skippedFiles"), skipped);
    o.insert(QStringLiteral("downloadedFiles"), downloaded);
    o.insert(QStringLiteral("failedFiles"), failed);
    writeJsonFile(backupStatusPath(), o);
}

QString encodeRelPath(const QString &rel) {
    const QStringList parts = rel.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    QStringList enc;
    enc.reserve(parts.size());
    for (const QString &p : parts)
        enc.append(QString::fromUtf8(QUrl::toPercentEncoding(p)));
    return enc.join(QLatin1Char('/'));
}

struct DavEntry {
    QString name;     // decoded leaf filename
    bool isDir = false;
    qint64 size = -1;
};

class WebDavClient {
public:
    explicit WebDavClient(const BackupConfig &cfg) : m_cfg(cfg) {
        QObject::connect(&m_nam, &QNetworkAccessManager::sslErrors,
                         [this](QNetworkReply *reply, const QList<QSslError> &) {
                             if (m_cfg.allowSelfSignedSsl)
                                 reply->ignoreSslErrors();
                         });

        QString base = cfg.nextcloudUrl.trimmed();
        while (base.endsWith(QLatin1Char('/')))
            base.chop(1);
        if (!base.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) &&
            !base.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
            base.prepend(QStringLiteral("https://"));
        }
        if (base.contains(QLatin1String("/remote.php/dav/"))) {
            m_davRoot = base;
        } else {
            const QString encUser = QString::fromUtf8(QUrl::toPercentEncoding(cfg.nextcloudUser));
            m_davRoot = base + QStringLiteral("/remote.php/dav/files/") + encUser;
        }

        QString folder = cfg.nextcloudRemoteFolder.trimmed();
        while (folder.startsWith(QLatin1Char('/')))
            folder.remove(0, 1);
        while (folder.endsWith(QLatin1Char('/')))
            folder.chop(1);
        m_remoteFolder = folder;

        const QByteArray creds = (cfg.nextcloudUser + QLatin1Char(':') + cfg.nextcloudAppPassword).toUtf8().toBase64();
        m_authHeader = QByteArrayLiteral("Basic ") + creds;
    }

    QString remoteBaseRel() const { return m_remoteFolder; }

    QString buildUrl(const QString &relPath) const {
        const QString enc = encodeRelPath(relPath);
        return enc.isEmpty() ? m_davRoot : (m_davRoot + QLatin1Char('/') + enc);
    }

    bool ensureCollection(const QString &relPath, QString *errOut = nullptr) {
        const QStringList parts = relPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        QString cur;
        for (const QString &p : parts) {
            cur = cur.isEmpty() ? p : (cur + QLatin1Char('/') + p);
            if (m_ensuredDirs.contains(cur))
                continue;
            QNetworkRequest req(QUrl{buildUrl(cur)});
            prepareRequest(req, 15000);
            int code = 0;
            QByteArray body;
            QString netErr;
            runSync(m_nam.sendCustomRequest(req, "MKCOL"), &code, &body, &netErr);
            // 201 Created, 405 Method Not Allowed (already exists), 301/200 OK
            if (code == 201 || code == 405 || code == 200 || code == 204 || code == 301) {
                m_ensuredDirs.insert(cur);
            } else {
                if (errOut)
                    *errOut = QStringLiteral("MKCOL %1 failed (HTTP %2 %3)").arg(cur).arg(code).arg(netErr);
                return false;
            }
        }
        return true;
    }

    bool propfind(const QString &relPath, int depth, QVector<DavEntry> *entriesOut, QString *errOut = nullptr) {
        if (entriesOut)
            entriesOut->clear();
        QNetworkRequest req(QUrl{buildUrl(relPath)});
        prepareRequest(req, 20000);
        req.setRawHeader("Depth", QByteArray::number(depth));
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/xml; charset=utf-8"));

        static const QByteArray propBody = QByteArrayLiteral(
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
            "<d:propfind xmlns:d=\"DAV:\">"
            "  <d:prop><d:resourcetype/><d:getcontentlength/></d:prop>"
            "</d:propfind>");
        QBuffer buf;
        buf.setData(propBody);
        buf.open(QIODevice::ReadOnly);

        int code = 0;
        QByteArray resp;
        QString netErr;
        runSync(m_nam.sendCustomRequest(req, "PROPFIND", &buf), &code, &resp, &netErr);
        if (code != 207 && code != 200) {
            if (errOut) {
                if (code == 401 || code == 403)
                    *errOut = QStringLiteral("Authentication failed (HTTP %1 — check username & Nextcloud App Password)").arg(code);
                else if (code == 404)
                    *errOut = QStringLiteral("Remote path not found (HTTP 404)");
                else
                    *errOut = QStringLiteral("WebDAV PROPFIND failed (HTTP %1 %2)").arg(code).arg(netErr);
            }
            return false;
        }
        if (!entriesOut || depth == 0)
            return true;

        // Parse WebDAV multistatus XML cleanly
        QString reqPath = QUrl(buildUrl(relPath)).path();
        while (reqPath.endsWith(QLatin1Char('/')))
            reqPath.chop(1);

        QXmlStreamReader xr(resp);
        bool inResp = false;
        bool inResType = false;
        QString curHref;
        bool curIsDir = false;
        qint64 curSize = -1;

        while (!xr.atEnd()) {
            const auto tok = xr.readNext();
            if (tok == QXmlStreamReader::StartElement) {
                const QString local = xr.name().toString().toLower();
                if (local == QLatin1String("response")) {
                    inResp = true;
                    curHref.clear();
                    curIsDir = false;
                    curSize = -1;
                } else if (inResp && local == QLatin1String("href")) {
                    curHref = xr.readElementText().trimmed();
                } else if (inResp && local == QLatin1String("resourcetype")) {
                    inResType = true;
                } else if (inResType && local == QLatin1String("collection")) {
                    curIsDir = true;
                } else if (inResp && local == QLatin1String("getcontentlength")) {
                    bool okNum = false;
                    const qint64 sz = xr.readElementText().trimmed().toLongLong(&okNum);
                    if (okNum)
                        curSize = sz;
                }
            } else if (tok == QXmlStreamReader::EndElement) {
                const QString local = xr.name().toString().toLower();
                if (local == QLatin1String("resourcetype")) {
                    inResType = false;
                } else if (local == QLatin1String("response") && inResp) {
                    inResp = false;
                    QString p = curHref;
                    if (p.startsWith(QLatin1String("http://")) || p.startsWith(QLatin1String("https://")))
                        p = QUrl(p).path();
                    while (p.endsWith(QLatin1Char('/')))
                        p.chop(1);
                    if (p == reqPath)
                        continue; // Skip self entry
                    const int slash = p.lastIndexOf(QLatin1Char('/'));
                    const QString leafEnc = (slash >= 0) ? p.mid(slash + 1) : p;
                    const QString leaf = QUrl::fromPercentEncoding(leafEnc.toUtf8());
                    if (!leaf.isEmpty())
                        entriesOut->append(DavEntry{leaf, curIsDir, curSize});
                }
            }
        }
        return true;
    }

    bool putFile(const QString &localPath, const QString &remoteRelPath, QString *errOut = nullptr) {
        QFile f(localPath);
        if (!f.open(QIODevice::ReadOnly)) {
            if (errOut) *errOut = QStringLiteral("Cannot open local file: ") + localPath;
            return false;
        }
        QNetworkRequest req(QUrl{buildUrl(remoteRelPath)});
        prepareRequest(req, 120000);
        req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
        req.setHeader(QNetworkRequest::ContentLengthHeader, f.size());

        int code = 0;
        QByteArray resp;
        QString netErr;
        runSync(m_nam.put(req, &f), &code, &resp, &netErr);
        if (code >= 200 && code < 300)
            return true;
        if (errOut)
            *errOut = QStringLiteral("PUT %1 failed (HTTP %2 %3)").arg(remoteRelPath).arg(code).arg(netErr);
        return false;
    }

    bool getFile(const QString &remoteRelPath, const QString &localDestPath, QString *errOut = nullptr) {
        QNetworkRequest req(QUrl{buildUrl(remoteRelPath)});
        prepareRequest(req, 120000);

        int code = 0;
        QByteArray resp;
        QString netErr;
        runSync(m_nam.get(req), &code, &resp, &netErr);
        if (code < 200 || code >= 300) {
            if (errOut)
                *errOut = QStringLiteral("GET %1 failed (HTTP %2 %3)").arg(remoteRelPath).arg(code).arg(netErr);
            return false;
        }
        QDir().mkpath(QFileInfo(localDestPath).absolutePath());
        QSaveFile out(localDestPath);
        if (!out.open(QIODevice::WriteOnly) || out.write(resp) != resp.size() || !out.commit()) {
            if (errOut) *errOut = QStringLiteral("Failed writing local file: ") + localDestPath;
            return false;
        }
        return true;
    }

private:
    BackupConfig m_cfg;
    QNetworkAccessManager m_nam;
    QString m_davRoot;
    QString m_remoteFolder;
    QByteArray m_authHeader;
    QSet<QString> m_ensuredDirs;

    void prepareRequest(QNetworkRequest &req, int timeoutMs) const {
        req.setRawHeader("Authorization", m_authHeader);
        req.setRawHeader("User-Agent", "DuoBackup/1.0 (DuoLinux)");
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(timeoutMs);
    }

    void runSync(QNetworkReply *reply, int *codeOut, QByteArray *bodyOut, QString *errOut) {
        QEventLoop loop;
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        loop.exec();
        if (codeOut)
            *codeOut = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (bodyOut)
            *bodyOut = reply->readAll();
        if (errOut && reply->error() != QNetworkReply::NoError)
            *errOut = reply->errorString();
        reply->deleteLater();
    }
};

void snapshotSystemConfigsIntoConfigRoot() {
    const QString sysDir = configRoot() + QStringLiteral("/system");
    const QString userDuoDst = sysDir + QStringLiteral("/user-duo");
    const QString etcDuoDst = sysDir + QStringLiteral("/etc-duo");
    QDir().mkpath(userDuoDst);
    QDir().mkpath(etcDuoDst);

    // Mirror ~/.config/duo/*
    const QString userDuoSrc = xdgConfigHome() + QStringLiteral("/duo");
    if (QDir(userDuoSrc).exists())
        copyTreeRecursive(userDuoSrc, userDuoDst, true);

    // Read-only mirror of readable /etc/duo/* hardware settings (exclude example/keys)
    QDir etcDir(QStringLiteral("/etc/duo"));
    if (etcDir.exists()) {
        for (const QFileInfo &fi : etcDir.entryInfoList(QDir::Files | QDir::Readable)) {
            if (fi.fileName().contains(QLatin1String("authkey"), Qt::CaseInsensitive))
                continue;
            const QString dst = etcDuoDst + QLatin1Char('/') + fi.fileName();
            if (QFileInfo::exists(dst))
                QFile::remove(dst);
            QFile::copy(fi.absoluteFilePath(), dst);
        }
    }
}

bool createConfigTarball(const QString &tarPath, QString *errOut) {
    QDir().mkpath(QFileInfo(tarPath).absolutePath());
    const QString tmpTar = tarPath + QStringLiteral(".tmp");
    QFile::remove(tmpTar);

    QProcess p;
    p.start(QStringLiteral("tar"),
            {QStringLiteral("--zstd"),
             QStringLiteral("--exclude=backup_status.json"),
             QStringLiteral("-cf"), tmpTar,
             QStringLiteral("-C"), xdgConfigHome(),
             QStringLiteral("duostack")});
    if (!p.waitForFinished(60000) || p.exitCode() != 0) {
        if (errOut)
            *errOut = QStringLiteral("tar failed: ") + QString::fromUtf8(p.readAllStandardError()).trimmed();
        QFile::remove(tmpTar);
        return false;
    }
    QFile::remove(tarPath);
    if (!QFile::rename(tmpTar, tarPath)) {
        if (errOut) *errOut = QStringLiteral("Failed committing snapshot tarball");
        return false;
    }
    return true;
}

void pruneLocalSnapshots(const QString &backupsDir, int keep) {
    QDir d(backupsDir);
    const QFileInfoList files = d.entryInfoList(
        {QStringLiteral("duostack-config-2*.tar.zst")}, QDir::Files, QDir::Name | QDir::Reversed);
    for (int i = keep; i < files.size(); ++i)
        QFile::remove(files.at(i).absoluteFilePath());
}

bool isWifiConnected() {
    QDir netDir(QStringLiteral("/sys/class/net"));
    for (const QString &iface : netDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!iface.startsWith(QLatin1String("wl")))
            continue;
        QFile f(QStringLiteral("/sys/class/net/%1/operstate").arg(iface));
        if (f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()).trimmed() == QLatin1String("up"))
            return true;
    }
    return false;
}

bool isBatteryCharging() {
    QFile f(QStringLiteral("/sys/class/power_supply/battery/status"));
    if (!f.open(QIODevice::ReadOnly))
        return true; // Non-battery host / test environment
    const QString st = QString::fromUtf8(f.readAll()).trimmed().toLower();
    return st == QLatin1String("charging") || st == QLatin1String("full");
}

void syncDirUp(WebDavClient &dav,
               const QString &localDir,
               const QString &remoteRelDir,
               int *uploaded,
               int *skipped,
               int *failed) {
    QDir dir(localDir);
    if (!dir.exists())
        return;
    QString err;
    if (!dav.ensureCollection(remoteRelDir, &err)) {
        ++(*failed);
        std::fprintf(stderr, "WARN: %s\n", qPrintable(err));
        return;
    }

    QVector<DavEntry> remoteEntries;
    dav.propfind(remoteRelDir, 1, &remoteEntries, nullptr);
    QHash<QString, qint64> remoteFiles;
    for (const auto &re : remoteEntries) {
        if (!re.isDir)
            remoteFiles.insert(re.name, re.size);
    }

    const QFileInfoList items = dir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::NoSymLinks);
    for (const QFileInfo &fi : items) {
        const QString childRemote = remoteRelDir + QLatin1Char('/') + fi.fileName();
        if (fi.isDir()) {
            syncDirUp(dav, fi.absoluteFilePath(), childRemote, uploaded, skipped, failed);
        } else if (fi.isFile()) {
            if (remoteFiles.contains(fi.fileName()) && remoteFiles.value(fi.fileName()) == fi.size()) {
                ++(*skipped);
                continue;
            }
            QString putErr;
            if (dav.putFile(fi.absoluteFilePath(), childRemote, &putErr)) {
                ++(*uploaded);
            } else {
                ++(*failed);
                std::fprintf(stderr, "WARN: %s\n", qPrintable(putErr));
            }
        }
    }
}

void syncDirDown(WebDavClient &dav,
                 const QString &remoteRelDir,
                 const QString &localDir,
                 int *downloaded,
                 int *skipped,
                 int *failed) {
    QVector<DavEntry> entries;
    if (!dav.propfind(remoteRelDir, 1, &entries, nullptr))
        return;
    QDir().mkpath(localDir);
    for (const auto &e : entries) {
        const QString childRemote = remoteRelDir + QLatin1Char('/') + e.name;
        const QString childLocal = localDir + QLatin1Char('/') + e.name;
        if (e.isDir) {
            syncDirDown(dav, childRemote, childLocal, downloaded, skipped, failed);
        } else {
            const QFileInfo li(childLocal);
            if (li.exists() && e.size >= 0 && li.size() == e.size) {
                ++(*skipped);
                continue;
            }
            QString getErr;
            if (dav.getFile(childRemote, childLocal, &getErr)) {
                ++(*downloaded);
            } else {
                ++(*failed);
                std::fprintf(stderr, "WARN: %s\n", qPrintable(getErr));
            }
        }
    }
}

int cmdMigrate() {
    const QString cfgBase = xdgConfigHome();
    const QString cfgDst = configRoot();
    const QString dataBase = xdgDataHome();
    const QString libRoot = libraryRoot();

    int movedDirs = 0;
    const QStringList apps = {
        QStringLiteral("duofin"),
        QStringLiteral("duobooks"),
        QStringLiteral("duomanga"),
        QStringLiteral("duoread"),
        QStringLiteral("duotube"),
        QStringLiteral("duospot"),
        QStringLiteral("duosetup"),
        QStringLiteral("DuoGuac"),
    };
    for (const QString &app : apps) {
        if (migrateLegacyDir(cfgBase + QLatin1Char('/') + app, cfgDst + QLatin1Char('/') + app, true))
            ++movedDirs;
    }

    const QVector<QPair<QString, QString>> dataMoves = {
        {dataBase + QStringLiteral("/duoread/books"), libRoot + QStringLiteral("/Books")},
        {dataBase + QStringLiteral("/duoread/lnreader"), libRoot + QStringLiteral("/Novels")},
        {dataBase + QStringLiteral("/duobooks/offline"), libRoot + QStringLiteral("/Audiobooks")},
        {dataBase + QStringLiteral("/duomanga/offline"), libRoot + QStringLiteral("/Manga")},
        {dataBase + QStringLiteral("/duomanga/jsplugins"), libRoot + QStringLiteral("/Manga/Extensions")},
    };
    for (const auto &pair : dataMoves) {
        if (migrateLegacyDir(pair.first, pair.second, true))
            ++movedDirs;
    }
    QDir().mkpath(libRoot + QStringLiteral("/Books"));
    QDir().mkpath(libRoot + QStringLiteral("/Novels"));
    QDir().mkpath(libRoot + QStringLiteral("/Audiobooks"));
    QDir().mkpath(libRoot + QStringLiteral("/Manga"));
    QDir().mkpath(libRoot + QStringLiteral("/Media"));
    QDir().mkpath(libRoot + QStringLiteral("/Backups"));

    const int cleaned = removeEmptySubdirs(libRoot + QStringLiteral("/Novels/chapters"));
    std::printf("MIGRATED_DIRS=%d CLEANED_EMPTY=%d CONFIG_ROOT=%s LIBRARY_ROOT=%s\n",
                movedDirs, cleaned, qPrintable(cfgDst), qPrintable(libRoot));
    return 0;
}

int cmdStatus(bool asJson) {
    const QString lib = libraryRoot();
    const QString cfg = configRoot();
    const QString cache = xdgCacheHome() + QStringLiteral("/duostack");
    const BackupConfig bcfg = loadBackupConfig();
    const QJsonObject st = readJsonFile(backupStatusPath());

    qint64 cacheBytes = dirSizeBytes(cache);
    for (const QString &leg : {QStringLiteral("duofin"), QStringLiteral("duobooks"), QStringLiteral("duomanga"),
                               QStringLiteral("duoread"), QStringLiteral("duospot"), QStringLiteral("duotube")}) {
        cacheBytes += dirSizeBytes(xdgCacheHome() + QLatin1Char('/') + leg);
    }

    const bool syncInstalled = !QStandardPaths::findExecutable(QStringLiteral("syncthing")).isEmpty();
    bool syncActive = false;
    if (syncInstalled) {
        QProcess p;
        p.start(QStringLiteral("systemctl"), {QStringLiteral("--user"), QStringLiteral("is-active"), QStringLiteral("syncthing.service")});
        if (p.waitForFinished(2000) && p.exitCode() == 0)
            syncActive = true;
    }

    QJsonObject out;
    out.insert(QStringLiteral("configRoot"), cfg);
    out.insert(QStringLiteral("libraryRoot"), lib);
    out.insert(QStringLiteral("bytesConfigs"), static_cast<double>(dirSizeBytes(cfg)));
    out.insert(QStringLiteral("bytesBooks"), static_cast<double>(dirSizeBytes(lib + QStringLiteral("/Books"))));
    out.insert(QStringLiteral("bytesNovels"), static_cast<double>(dirSizeBytes(lib + QStringLiteral("/Novels"))));
    out.insert(QStringLiteral("bytesAudiobooks"), static_cast<double>(dirSizeBytes(lib + QStringLiteral("/Audiobooks"))));
    out.insert(QStringLiteral("bytesManga"), static_cast<double>(dirSizeBytes(lib + QStringLiteral("/Manga"))));
    out.insert(QStringLiteral("bytesMedia"), static_cast<double>(dirSizeBytes(lib + QStringLiteral("/Media"))));
    out.insert(QStringLiteral("bytesBackups"), static_cast<double>(dirSizeBytes(lib + QStringLiteral("/Backups"))));
    out.insert(QStringLiteral("bytesCache"), static_cast<double>(cacheBytes));
    out.insert(QStringLiteral("nextcloudConfigured"), bcfg.hasNextcloud());
    out.insert(QStringLiteral("syncthingInstalled"), syncInstalled);
    out.insert(QStringLiteral("syncthingActive"), syncActive);
    out.insert(QStringLiteral("lastAction"), st.value(QStringLiteral("lastAction")).toString());
    out.insert(QStringLiteral("lastIso"), st.value(QStringLiteral("lastIso")).toString());
    out.insert(QStringLiteral("lastOk"), st.value(QStringLiteral("lastOk")).toBool(false));
    out.insert(QStringLiteral("lastMessage"), st.value(QStringLiteral("lastMessage")).toString());
    out.insert(QStringLiteral("uploadedFiles"), st.value(QStringLiteral("uploadedFiles")).toInt(0));
    out.insert(QStringLiteral("skippedFiles"), st.value(QStringLiteral("skippedFiles")).toInt(0));

    if (asJson) {
        std::printf("%s\n", QJsonDocument(out).toJson(QJsonDocument::Compact).constData());
    } else {
        std::printf("Config Root : %s (%lld KB)\n", qPrintable(cfg), dirSizeBytes(cfg) / 1024);
        std::printf("Library Root: %s\n", qPrintable(lib));
        std::printf("  Books     : %lld KB\n", dirSizeBytes(lib + QStringLiteral("/Books")) / 1024);
        std::printf("  Novels    : %lld KB\n", dirSizeBytes(lib + QStringLiteral("/Novels")) / 1024);
        std::printf("  Audiobooks: %lld KB\n", dirSizeBytes(lib + QStringLiteral("/Audiobooks")) / 1024);
        std::printf("  Manga     : %lld KB\n", dirSizeBytes(lib + QStringLiteral("/Manga")) / 1024);
        std::printf("  Cache     : %lld KB\n", cacheBytes / 1024);
    }
    return 0;
}

int cmdClearCache() {
    qint64 freed = 0;
    const QString unified = xdgCacheHome() + QStringLiteral("/duostack");
    freed += dirSizeBytes(unified);
    QDir(unified).removeRecursively();
    for (const QString &leg : {QStringLiteral("duofin"), QStringLiteral("duobooks"), QStringLiteral("duomanga"),
                               QStringLiteral("duoread"), QStringLiteral("duospot"), QStringLiteral("duotube")}) {
        const QString p = xdgCacheHome() + QLatin1Char('/') + leg;
        freed += dirSizeBytes(p);
        QDir(p).removeRecursively();
    }
    std::printf("CLEARED_CACHE_BYTES=%lld\n", freed);
    return 0;
}

int cmdTestNextcloud() {
    const BackupConfig cfg = loadBackupConfig();
    if (!cfg.hasNextcloud()) {
        std::fprintf(stderr, "Nextcloud URL, username, and App Password are required.\n");
        return 1;
    }
    WebDavClient dav(cfg);
    QString err;
    if (!dav.propfind(QString(), 0, nullptr, &err)) {
        std::fprintf(stderr, "Nextcloud connection failed: %s\n", qPrintable(err));
        return 1;
    }
    if (!dav.ensureCollection(dav.remoteBaseRel(), &err) ||
        !dav.ensureCollection(dav.remoteBaseRel() + QStringLiteral("/Backups"), &err) ||
        !dav.ensureCollection(dav.remoteBaseRel() + QStringLiteral("/DuoLibrary"), &err)) {
        std::fprintf(stderr, "Nextcloud folder setup failed: %s\n", qPrintable(err));
        return 1;
    }
    std::printf("OK: Connected to Nextcloud WebDAV (%s)\n", qPrintable(dav.buildUrl(dav.remoteBaseRel())));
    return 0;
}

int cmdBackup(bool configsOnly, bool scheduled) {
    const BackupConfig cfg = loadBackupConfig();
    if (scheduled) {
        if (cfg.onlyOnWifi && !isWifiConnected()) {
            std::printf("SKIPPED: Wi-Fi not connected\n");
            return 0;
        }
        if (cfg.onlyWhenCharging && !isBatteryCharging()) {
            std::printf("SKIPPED: Device not charging\n");
            return 0;
        }
    }

    snapshotSystemConfigsIntoConfigRoot();
    const QString backupsDir = libraryRoot() + QStringLiteral("/Backups");
    const QString latestTar = backupsDir + QStringLiteral("/duostack-config-latest.tar.zst");
    const QString stampName = QStringLiteral("duostack-config-%1.tar.zst")
                                  .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd-HHmmss")));
    const QString stampTar = backupsDir + QLatin1Char('/') + stampName;

    QString err;
    if (!createConfigTarball(latestTar, &err)) {
        saveStatus(QStringLiteral("backup"), false, err);
        std::fprintf(stderr, "ERROR: %s\n", qPrintable(err));
        return 1;
    }
    QFile::remove(stampTar);
    QFile::copy(latestTar, stampTar);
    pruneLocalSnapshots(backupsDir, cfg.keepSnapshots);

    if (!cfg.hasNextcloud()) {
        const QString msg = QStringLiteral("Saved local config snapshot (%1)").arg(stampName);
        saveStatus(QStringLiteral("backup"), true, msg, 0, 0, 0, 0);
        std::printf("OK: %s\n", qPrintable(msg));
        return 0;
    }

    WebDavClient dav(cfg);
    int uploaded = 0;
    int skipped = 0;
    int failed = 0;

    if (!dav.ensureCollection(dav.remoteBaseRel() + QStringLiteral("/Backups"), &err)) {
        saveStatus(QStringLiteral("backup"), false, err);
        std::fprintf(stderr, "ERROR: %s\n", qPrintable(err));
        return 1;
    }

    if (cfg.syncConfigs) {
        if (dav.putFile(latestTar, dav.remoteBaseRel() + QStringLiteral("/Backups/duostack-config-latest.tar.zst"), &err))
            ++uploaded;
        else {
            ++failed;
            std::fprintf(stderr, "WARN: %s\n", qPrintable(err));
        }
        if (dav.putFile(stampTar, dav.remoteBaseRel() + QStringLiteral("/Backups/") + stampName, &err))
            ++uploaded;
        else {
            ++failed;
            std::fprintf(stderr, "WARN: %s\n", qPrintable(err));
        }
    }

    if (!configsOnly) {
        const QString lib = libraryRoot();
        const QString remoteLib = dav.remoteBaseRel() + QStringLiteral("/DuoLibrary");
        const QVector<QPair<bool, QString>> folders = {
            {cfg.syncBooks, QStringLiteral("Books")},
            {cfg.syncNovels, QStringLiteral("Novels")},
            {cfg.syncAudiobooks, QStringLiteral("Audiobooks")},
            {cfg.syncManga, QStringLiteral("Manga")},
            {cfg.syncGameSaves, QStringLiteral("Games/Saves")},
            {cfg.syncGameSaves, QStringLiteral("Games/States")},
            {cfg.syncMedia, QStringLiteral("Media")},
        };
        for (const auto &f : folders) {
            if (!f.first)
                continue;
            const QString localSub = lib + QLatin1Char('/') + f.second;
            if (QDir(localSub).exists())
                syncDirUp(dav, localSub, remoteLib + QLatin1Char('/') + f.second, &uploaded, &skipped, &failed);
        }
    }

    const bool ok = (failed == 0);
    const QString msg = ok
                            ? QStringLiteral("Backed up to Nextcloud (%1 uploaded, %2 unchanged)").arg(uploaded).arg(skipped)
                            : QStringLiteral("Backup finished with %1 errors (%2 uploaded, %3 unchanged)").arg(failed).arg(uploaded).arg(skipped);
    saveStatus(QStringLiteral("backup"), ok, msg, uploaded, skipped, 0, failed);
    std::printf("UPLOADED=%d SKIPPED=%d FAILED=%d\n%s\n", uploaded, skipped, failed, qPrintable(msg));
    return ok ? 0 : 1;
}

int cmdRestore(bool includeLibrary, bool localOnly) {
    const BackupConfig cfg = loadBackupConfig();
    const QString backupsDir = libraryRoot() + QStringLiteral("/Backups");
    const QString localLatest = backupsDir + QStringLiteral("/duostack-config-latest.tar.zst");

    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        std::fprintf(stderr, "ERROR: Failed to create temporary restore directory\n");
        return 1;
    }

    QString tarToExtract = localLatest;
    int downloaded = 0;
    int skipped = 0;
    int failed = 0;

    if (!localOnly && cfg.hasNextcloud()) {
        WebDavClient dav(cfg);
        const QString remoteTar = dav.remoteBaseRel() + QStringLiteral("/Backups/duostack-config-latest.tar.zst");
        const QString dlTar = tmp.filePath(QStringLiteral("duostack-config-latest.tar.zst"));
        QString err;
        if (!dav.getFile(remoteTar, dlTar, &err)) {
            saveStatus(QStringLiteral("restore"), false, err);
            std::fprintf(stderr, "ERROR: %s\n", qPrintable(err));
            return 1;
        }
        tarToExtract = dlTar;
        ++downloaded;
    } else if (!QFileInfo::exists(localLatest)) {
        const QString err = QStringLiteral("No local or Nextcloud config backup found.");
        saveStatus(QStringLiteral("restore"), false, err);
        std::fprintf(stderr, "ERROR: %s\n", qPrintable(err));
        return 1;
    }

    // Preserve active backup.json credentials before extracting
    const QByteArray existingBackupCfg = [&]() {
        QFile f(backupConfigPath());
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
    }();

    const QString stageDir = tmp.filePath(QStringLiteral("extract"));
    QDir().mkpath(stageDir);
    QProcess p;
    p.start(QStringLiteral("tar"), {QStringLiteral("--zstd"), QStringLiteral("-xf"), tarToExtract, QStringLiteral("-C"), stageDir});
    if (!p.waitForFinished(60000) || p.exitCode() != 0) {
        const QString err = QStringLiteral("Extract failed: ") + QString::fromUtf8(p.readAllStandardError()).trimmed();
        saveStatus(QStringLiteral("restore"), false, err);
        std::fprintf(stderr, "ERROR: %s\n", qPrintable(err));
        return 1;
    }

    const QString extractedRoot = stageDir + QStringLiteral("/duostack");
    if (!QDir(extractedRoot).exists()) {
        const QString err = QStringLiteral("Backup archive missing duostack/ root");
        saveStatus(QStringLiteral("restore"), false, err);
        std::fprintf(stderr, "ERROR: %s\n", qPrintable(err));
        return 1;
    }

    copyTreeRecursive(extractedRoot, configRoot(), true);
    if (!existingBackupCfg.isEmpty()) {
        QSaveFile bf(backupConfigPath());
        if (bf.open(QIODevice::WriteOnly)) {
            bf.write(existingBackupCfg);
            bf.commit();
            QFile::setPermissions(backupConfigPath(), QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        }
    }

    // Restore user ~/.config/duo/* toggles if present in system snapshot
    const QString restoredUserDuo = configRoot() + QStringLiteral("/system/user-duo");
    if (QDir(restoredUserDuo).exists())
        copyTreeRecursive(restoredUserDuo, xdgConfigHome() + QStringLiteral("/duo"), true);

    if (includeLibrary && !localOnly && cfg.hasNextcloud()) {
        WebDavClient dav(cfg);
        const QString lib = libraryRoot();
        const QString remoteLib = dav.remoteBaseRel() + QStringLiteral("/DuoLibrary");
        const QVector<QPair<bool, QString>> folders = {
            {cfg.syncBooks, QStringLiteral("Books")},
            {cfg.syncNovels, QStringLiteral("Novels")},
            {cfg.syncAudiobooks, QStringLiteral("Audiobooks")},
            {cfg.syncManga, QStringLiteral("Manga")},
            {cfg.syncGameSaves, QStringLiteral("Games/Saves")},
            {cfg.syncGameSaves, QStringLiteral("Games/States")},
            {cfg.syncMedia, QStringLiteral("Media")},
        };
        for (const auto &f : folders) {
            if (f.first)
                syncDirDown(dav, remoteLib + QLatin1Char('/') + f.second, lib + QLatin1Char('/') + f.second,
                            &downloaded, &skipped, &failed);
        }
    }

    const bool ok = (failed == 0);
    const QString msg = ok
                            ? QStringLiteral("Restored configs%1 (%2 downloaded, %3 already up-to-date)")
                                  .arg(includeLibrary ? QStringLiteral(" & offline library") : QString())
                                  .arg(downloaded)
                                  .arg(skipped)
                            : QStringLiteral("Restore completed with %1 errors (%2 downloaded)").arg(failed).arg(downloaded);
    saveStatus(QStringLiteral("restore"), ok, msg, 0, skipped, downloaded, failed);
    std::printf("DOWNLOADED=%d SKIPPED=%d FAILED=%d\n%s\n", downloaded, skipped, failed, qPrintable(msg));
    return ok ? 0 : 1;
}

} // namespace

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duo-backup"));

    const QStringList args = app.arguments();
    if (args.size() < 2) {
        std::fprintf(stderr,
                     "Usage: duo-backup <migrate|status [--json]|clear-cache|test-nextcloud|"
                     "backup [--configs-only] [--scheduled]|restore [--include-library] [--local-only]>\n");
        return 2;
    }

    const QString cmd = args.at(1);
    if (cmd == QLatin1String("migrate"))
        return cmdMigrate();
    if (cmd == QLatin1String("status"))
        return cmdStatus(args.contains(QLatin1String("--json")));
    if (cmd == QLatin1String("clear-cache"))
        return cmdClearCache();
    if (cmd == QLatin1String("test-nextcloud"))
        return cmdTestNextcloud();
    if (cmd == QLatin1String("backup"))
        return cmdBackup(args.contains(QLatin1String("--configs-only")),
                         args.contains(QLatin1String("--scheduled")));
    if (cmd == QLatin1String("restore"))
        return cmdRestore(args.contains(QLatin1String("--include-library")),
                          args.contains(QLatin1String("--local-only")));

    std::fprintf(stderr, "Unknown command: %s\n", qPrintable(cmd));
    return 2;
}
