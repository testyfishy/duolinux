#include "kavita_config.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace duomanga {

namespace {

QString sanitizeKey(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("chapter") : out;
}

} // namespace

QString KavitaConfigStore::configPath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
                        + QStringLiteral("/duomanga");
    QDir().mkpath(dir);
    return dir + QStringLiteral("/config.json");
}

QString KavitaConfigStore::coverCacheDir() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)
                        + QStringLiteral("/duomanga/covers");
    QDir().mkpath(dir);
    return dir;
}

QString KavitaConfigStore::offlineRootDir() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)
                        + QStringLiteral("/duomanga/offline");
    QDir().mkpath(dir);
    return dir;
}

QString KavitaConfigStore::chapterOfflineDir(const QString &offlineKey) {
    return offlineRootDir() + QLatin1Char('/') + sanitizeKey(offlineKey);
}

QString KavitaConfigStore::offlinePagePath(const QString &offlineDir, int pageIdx) {
    if (offlineDir.isEmpty() || pageIdx < 0)
        return {};
    const QString padded = QStringLiteral("%1").arg(pageIdx, 4, 10, QLatin1Char('0'));
    for (const char *ext : {".img", ".png", ".jpg", ".webp"}) {
        const QString p = offlineDir + QStringLiteral("/page_") + padded + QLatin1String(ext);
        if (QFileInfo::exists(p))
            return p;
    }
    return offlineDir + QStringLiteral("/page_") + padded + QStringLiteral(".img");
}

KavitaConfig KavitaConfigStore::load() {
    KavitaConfig cfg;
    QFile f(configPath());
    if (!f.open(QIODevice::ReadOnly))
        return cfg;

    const QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    cfg.authMode = obj.value(QStringLiteral("authMode")).toString(QStringLiteral("rest"));
    cfg.opdsUrl = obj.value(QStringLiteral("opdsUrl")).toString();
    cfg.username = obj.value(QStringLiteral("username")).toString();
    cfg.token = obj.value(QStringLiteral("token")).toString();
    cfg.apiKey = obj.value(QStringLiteral("apiKey")).toString();
    cfg.themeMode = obj.value(QStringLiteral("themeMode")).toString(QStringLiteral("amoled"));
    cfg.viewMode = obj.value(QStringLiteral("viewMode")).toString(QStringLiteral("continuous"));
    cfg.readingDirection = obj.value(QStringLiteral("readingDirection")).toString(QStringLiteral("rtl"));
    cfg.scrollSpeed = std::clamp(obj.value(QStringLiteral("scrollSpeed")).toInt(3), 1, 5);
    cfg.zoomPercent = std::clamp(obj.value(QStringLiteral("zoomPercent")).toInt(100), 100, 175);
    cfg.mirrorTopOnKeyboard = obj.value(QStringLiteral("mirrorTopOnKeyboard")).toBool(true);
    return cfg;
}

bool KavitaConfigStore::save(const KavitaConfig &cfg) {
    const QString path = configPath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("authMode"), cfg.authMode);
    obj.insert(QStringLiteral("opdsUrl"), cfg.opdsUrl);
    obj.insert(QStringLiteral("username"), cfg.username);
    obj.insert(QStringLiteral("token"), cfg.token);
    obj.insert(QStringLiteral("apiKey"), cfg.apiKey);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("viewMode"), cfg.viewMode);
    obj.insert(QStringLiteral("readingDirection"), cfg.readingDirection);
    obj.insert(QStringLiteral("scrollSpeed"), std::clamp(cfg.scrollSpeed, 1, 5));
    obj.insert(QStringLiteral("zoomPercent"), std::clamp(cfg.zoomPercent, 100, 175));
    obj.insert(QStringLiteral("mirrorTopOnKeyboard"), cfg.mirrorTopOnKeyboard);

    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!f.commit())
        return false;
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QVector<KavitaChapter> KavitaConfigStore::loadOfflineChapters() {
    QVector<KavitaChapter> out;
    QDir root(offlineRootDir());
    const QStringList dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Time);
    for (const QString &d : dirs) {
        const QString chDir = root.filePath(d);
        QFile mf(chDir + QStringLiteral("/meta.json"));
        if (!mf.open(QIODevice::ReadOnly))
            continue;
        const QJsonObject obj = QJsonDocument::fromJson(mf.readAll()).object();
        KavitaChapter ch;
        ch.id = obj.value(QStringLiteral("id")).toInt();
        ch.volumeId = obj.value(QStringLiteral("volumeId")).toInt();
        ch.seriesId = obj.value(QStringLiteral("seriesId")).toInt();
        ch.libraryId = obj.value(QStringLiteral("libraryId")).toInt();
        ch.seriesTitle = obj.value(QStringLiteral("seriesTitle")).toString();
        ch.volumeName = obj.value(QStringLiteral("volumeName")).toString();
        ch.number = obj.value(QStringLiteral("number")).toString();
        ch.title = obj.value(QStringLiteral("title")).toString();
        ch.pages = obj.value(QStringLiteral("pages")).toInt();
        ch.pagesRead = obj.value(QStringLiteral("pagesRead")).toInt();
        ch.format = obj.value(QStringLiteral("format")).toInt();
        ch.offlineKey = obj.value(QStringLiteral("offlineKey")).toString(d);
        if (ch.pages <= 0)
            continue;
        ch.isDownloadedOffline = true;
        ch.offlineDir = chDir;
        out.append(ch);
    }
    return out;
}

bool KavitaConfigStore::saveOfflineChapter(const KavitaChapter &chapter) {
    const QString key = chapter.uniqueKey();
    const QString dir = chapterOfflineDir(key);
    QDir().mkpath(dir);

    QJsonObject obj;
    obj.insert(QStringLiteral("id"), chapter.id);
    obj.insert(QStringLiteral("volumeId"), chapter.volumeId);
    obj.insert(QStringLiteral("seriesId"), chapter.seriesId);
    obj.insert(QStringLiteral("libraryId"), chapter.libraryId);
    obj.insert(QStringLiteral("seriesTitle"), chapter.seriesTitle);
    obj.insert(QStringLiteral("volumeName"), chapter.volumeName);
    obj.insert(QStringLiteral("number"), chapter.number);
    obj.insert(QStringLiteral("title"), chapter.title);
    obj.insert(QStringLiteral("pages"), chapter.pages);
    obj.insert(QStringLiteral("pagesRead"), chapter.pagesRead);
    obj.insert(QStringLiteral("format"), chapter.format);
    obj.insert(QStringLiteral("offlineKey"), key);

    const QString metaPath = dir + QStringLiteral("/meta.json");
    QSaveFile mf(metaPath);
    if (!mf.open(QIODevice::WriteOnly))
        return false;
    mf.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return mf.commit();
}

bool KavitaConfigStore::removeOfflineChapter(const QString &offlineKey) {
    if (offlineKey.isEmpty())
        return false;
    QDir dir(chapterOfflineDir(offlineKey));
    return !dir.exists() || dir.removeRecursively();
}

} // namespace duomanga
