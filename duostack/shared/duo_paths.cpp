#include "duo_paths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QSet>
#include <QStandardPaths>

namespace duoshared {

namespace {

bool copyTreeRecursive(const QString &srcDir, const QString &dstDir) {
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
            if (!copyTreeRecursive(fi.absoluteFilePath(), dstPath))
                allOk = false;
        } else {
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
                if (copyTreeRecursive(srcPath, dstPath)) {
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

QSet<QString> &migratedKeys() {
    static QSet<QString> s;
    return s;
}

QMutex &migrationMutex() {
    static QMutex m;
    return m;
}

void migrateOnce(const QString &key, const QString &legacyPath, const QString &targetPath) {
    QMutexLocker lk(&migrationMutex());
    if (migratedKeys().contains(key))
        return;
    migratedKeys().insert(key);
    DuoPaths::migrateLegacyDir(legacyPath, targetPath, true);
}

QJsonObject readGlobalJson() {
    QFile f(DuoPaths::globalSettingsPath());
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

} // namespace

QString DuoPaths::xdgConfigHome() {
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    if (!env.isEmpty())
        return env;
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return base.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : base;
}

QString DuoPaths::xdgDataHome() {
    const QString env = qEnvironmentVariable("XDG_DATA_HOME").trimmed();
    if (!env.isEmpty())
        return env;
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    return base.isEmpty() ? (QDir::homePath() + QStringLiteral("/.local/share")) : base;
}

QString DuoPaths::xdgCacheHome() {
    const QString env = qEnvironmentVariable("XDG_CACHE_HOME").trimmed();
    if (!env.isEmpty())
        return env;
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    return base.isEmpty() ? (QDir::homePath() + QStringLiteral("/.cache")) : base;
}

QString DuoPaths::configRoot() {
    const QString root = xdgConfigHome() + QStringLiteral("/duostack");
    QDir().mkpath(root);
    return root;
}

QString DuoPaths::appConfigDir(const QString &appId) {
    const QString target = configRoot() + QLatin1Char('/') + appId;
    const QString legacy = xdgConfigHome() + QLatin1Char('/') + appId;
    migrateOnce(QStringLiteral("cfg:") + appId, legacy, target);
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::globalSettingsPath() {
    return configRoot() + QStringLiteral("/global.json");
}

QString DuoPaths::backupConfigPath() {
    return configRoot() + QStringLiteral("/backup.json");
}

QString DuoPaths::backupStatusPath() {
    return configRoot() + QStringLiteral("/backup_status.json");
}

QString DuoPaths::libraryRoot() {
    const QString env = qEnvironmentVariable("DUO_LIBRARY_DIR").trimmed();
    if (!env.isEmpty()) {
        QDir().mkpath(env);
        return env;
    }
    const QJsonObject g = readGlobalJson();
    const QString custom = g.value(QStringLiteral("libraryRoot")).toString().trimmed();
    const QString root = custom.isEmpty() ? (QDir::homePath() + QStringLiteral("/DuoLibrary")) : custom;
    QDir().mkpath(root);
    return root;
}

QString DuoPaths::booksDir() {
    const QString target = libraryRoot() + QStringLiteral("/Books");
    migrateOnce(QStringLiteral("lib:books"), xdgDataHome() + QStringLiteral("/duoread/books"), target);
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::novelsDir() {
    const QString target = libraryRoot() + QStringLiteral("/Novels");
    migrateOnce(QStringLiteral("lib:novels"), xdgDataHome() + QStringLiteral("/duoread/lnreader"), target);
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::audiobooksDir() {
    const QString target = libraryRoot() + QStringLiteral("/Audiobooks");
    migrateOnce(QStringLiteral("lib:audiobooks"), xdgDataHome() + QStringLiteral("/duobooks/offline"), target);
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::mangaDir() {
    const QString target = libraryRoot() + QStringLiteral("/Manga");
    migrateOnce(QStringLiteral("lib:manga"), xdgDataHome() + QStringLiteral("/duomanga/offline"), target);
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::mangaPluginsDir() {
    const QString target = libraryRoot() + QStringLiteral("/Manga/Extensions");
    migrateOnce(QStringLiteral("lib:mangaplugins"), xdgDataHome() + QStringLiteral("/duomanga/jsplugins"), target);
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::mediaDir() {
    const QString target = libraryRoot() + QStringLiteral("/Media");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::gamesDir() {
    const QString target = libraryRoot() + QStringLiteral("/Games");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::gamesRomsDir() {
    const QString target = gamesDir() + QStringLiteral("/ROMs");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::gamesBiosDir() {
    const QString target = gamesDir() + QStringLiteral("/BIOS");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::gamesSavesDir() {
    const QString target = gamesDir() + QStringLiteral("/Saves");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::gamesStatesDir() {
    const QString target = gamesDir() + QStringLiteral("/States");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::gamesMediaDir() {
    const QString target = gamesDir() + QStringLiteral("/Media");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::backupsDir() {
    const QString target = libraryRoot() + QStringLiteral("/Backups");
    QDir().mkpath(target);
    return target;
}

QString DuoPaths::cacheRoot() {
    const QString root = xdgCacheHome() + QStringLiteral("/duostack");
    QDir().mkpath(root);
    return root;
}

QString DuoPaths::appCacheDir(const QString &appId) {
    const QString d = cacheRoot() + QLatin1Char('/') + appId;
    QDir().mkpath(d);
    return d;
}

bool DuoPaths::migrateLegacyDir(const QString &legacyPath, const QString &targetPath, bool createSymlink) {
    const QFileInfo legacyInfo(legacyPath);
    if (!legacyInfo.exists() || legacyInfo.isSymLink() || !legacyInfo.isDir())
        return false;
    if (legacyInfo.canonicalFilePath() == QFileInfo(targetPath).canonicalFilePath())
        return false;

    QDir legacyDir(legacyPath);
    const QFileInfoList entries = legacyDir.entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
    QDir().mkpath(targetPath);

    if (entries.isEmpty()) {
        if (createSymlink && legacyDir.rmdir(legacyPath))
            QFile::link(targetPath, legacyPath);
        return true;
    }

    const bool ok = moveTreeNonDestructive(legacyPath, targetPath);
    if (ok && createSymlink) {
        const QFileInfoList rem = QDir(legacyPath).entryInfoList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden);
        if (rem.isEmpty() && QDir().rmdir(legacyPath))
            QFile::link(targetPath, legacyPath);
    }
    return ok;
}

QString DuoPaths::globalThemeMode(const QString &fallback) {
    const QString t = readGlobalJson().value(QStringLiteral("themeMode")).toString().trimmed().toLower();
    if (t == QLatin1String("soft_dark") || t == QLatin1String("softdark") ||
        t == QLatin1String("soft") || t == QLatin1String("antighost"))
        return QStringLiteral("soft_dark");
    if (t == QLatin1String("midnight") || t == QLatin1String("amoled") ||
        t == QLatin1String("pure_black") || t == QLatin1String("amoled_black") ||
        t == QLatin1String("black"))
        return QStringLiteral("midnight");
    const QString fb = fallback.trimmed().toLower();
    if (fb == QLatin1String("soft_dark") || fb == QLatin1String("softdark"))
        return QStringLiteral("soft_dark");
    return QStringLiteral("midnight");
}

bool DuoPaths::globalMirrorOskToTop(bool fallback) {
    const QJsonObject g = readGlobalJson();
    if (g.contains(QStringLiteral("mirrorOskToTop")))
        return g.value(QStringLiteral("mirrorOskToTop")).toBool(fallback);
    return fallback;
}

} // namespace duoshared
