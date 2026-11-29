#include "calibre_config.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace duoread {

namespace {

QString sanitizeKey(const QString &key) {
    QString out;
    out.reserve(key.size());
    for (const QChar c : key) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("book") : out;
}

QJsonObject readJsonFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeJsonFile(const QString &path, const QJsonObject &obj, bool secret = false) {
    const QString dir = QFileInfo(path).absolutePath();
    if (!QDir().mkpath(dir))
        return false;
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (f.write(payload) != payload.size() || !f.commit())
        return false;
    if (secret)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

} // namespace

QString CalibreConfigStore::configDir() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/duoread");
}

QString CalibreConfigStore::configPath() {
    return configDir() + QStringLiteral("/config.json");
}

QString CalibreConfigStore::statePath() {
    return configDir() + QStringLiteral("/reading_state.json");
}

QString CalibreConfigStore::coverCacheDir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/duoread/covers");
    QDir().mkpath(d);
    return d;
}

QString CalibreConfigStore::offlineBooksDir() {
    const QString d = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/duoread/books");
    QDir().mkpath(d);
    return d;
}

QString CalibreConfigStore::offlineEpubPath(const QString &bookKey) {
    return offlineBooksDir() + QLatin1Char('/') + sanitizeKey(bookKey) + QStringLiteral(".epub");
}

CalibreConfig CalibreConfigStore::loadConfig() {
    CalibreConfig cfg;
    const QJsonObject obj = readJsonFile(configPath());
    if (obj.isEmpty())
        return cfg;
    cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString();
    cfg.username = obj.value(QStringLiteral("username")).toString();
    cfg.password = obj.value(QStringLiteral("password")).toString();
    cfg.themeMode = obj.value(QStringLiteral("themeMode")).toString(cfg.themeMode);
    cfg.readerTheme = obj.value(QStringLiteral("readerTheme")).toString(cfg.readerTheme);
    cfg.scrollStick = obj.value(QStringLiteral("scrollStick")).toString(cfg.scrollStick);
    cfg.scrollSpeed = std::clamp(obj.value(QStringLiteral("scrollSpeed")).toInt(cfg.scrollSpeed), 1, 5);
    cfg.fontSizePx = std::clamp(obj.value(QStringLiteral("fontSizePx")).toInt(cfg.fontSizePx), 16, 36);
    cfg.lineHeightPct = std::clamp(obj.value(QStringLiteral("lineHeightPct")).toInt(cfg.lineHeightPct), 125, 200);
    cfg.allowSelfSignedSsl = obj.value(QStringLiteral("allowSelfSignedSsl")).toBool(false);
    cfg.mirrorOskToTop = obj.value(QStringLiteral("mirrorOskToTop")).toBool(true);
    cfg.autoSyncReadState = obj.value(QStringLiteral("autoSyncReadState")).toBool(true);
    cfg.lastBookKey = obj.value(QStringLiteral("lastBookKey")).toString();
    return cfg;
}

bool CalibreConfigStore::saveConfig(const CalibreConfig &cfg) {
    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("username"), cfg.username);
    obj.insert(QStringLiteral("password"), cfg.password);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("readerTheme"), cfg.readerTheme);
    obj.insert(QStringLiteral("scrollStick"), cfg.scrollStick);
    obj.insert(QStringLiteral("scrollSpeed"), cfg.scrollSpeed);
    obj.insert(QStringLiteral("fontSizePx"), cfg.fontSizePx);
    obj.insert(QStringLiteral("lineHeightPct"), cfg.lineHeightPct);
    obj.insert(QStringLiteral("allowSelfSignedSsl"), cfg.allowSelfSignedSsl);
    obj.insert(QStringLiteral("mirrorOskToTop"), cfg.mirrorOskToTop);
    obj.insert(QStringLiteral("autoSyncReadState"), cfg.autoSyncReadState);
    obj.insert(QStringLiteral("lastBookKey"), cfg.lastBookKey);
    return writeJsonFile(configPath(), obj, true);
}

QVector<CalibreBook> CalibreConfigStore::loadOfflineBooks() {
    QVector<CalibreBook> out;
    const QJsonObject root = readJsonFile(statePath());
    const QJsonArray arr = root.value(QStringLiteral("offlineBooks")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        CalibreBook b;
        b.id = o.value(QStringLiteral("id")).toString();
        b.calibreId = o.value(QStringLiteral("calibreId")).toString();
        b.title = o.value(QStringLiteral("title")).toString();
        b.author = o.value(QStringLiteral("author")).toString();
        b.summary = o.value(QStringLiteral("summary")).toString();
        b.coverUrl = o.value(QStringLiteral("coverUrl")).toString();
        b.downloadUrl = o.value(QStringLiteral("downloadUrl")).toString();
        b.offlineEpubPath = o.value(QStringLiteral("offlineEpubPath")).toString();
        b.isRead = o.value(QStringLiteral("isRead")).toBool(false);
        b.lastChapter = o.value(QStringLiteral("lastChapter")).toInt(0);
        b.lastScrollRatio = o.value(QStringLiteral("lastScrollRatio")).toDouble(0.0);
        b.isDownloadedOffline = !b.offlineEpubPath.isEmpty() && QFileInfo::exists(b.offlineEpubPath);
        if (b.isDownloadedOffline)
            out.append(b);
    }
    return out;
}

bool CalibreConfigStore::saveOfflineBook(const CalibreBook &book) {
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("offlineBooks")).toArray();
    QJsonArray next;
    const QString targetKey = book.uniqueKey();
    for (const QJsonValue &v : existing) {
        const QJsonObject o = v.toObject();
        CalibreBook cur;
        cur.id = o.value(QStringLiteral("id")).toString();
        cur.calibreId = o.value(QStringLiteral("calibreId")).toString();
        cur.title = o.value(QStringLiteral("title")).toString();
        cur.offlineEpubPath = o.value(QStringLiteral("offlineEpubPath")).toString();
        if (cur.uniqueKey() != targetKey)
            next.append(o);
    }
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), book.id);
    obj.insert(QStringLiteral("calibreId"), book.calibreId);
    obj.insert(QStringLiteral("title"), book.title);
    obj.insert(QStringLiteral("author"), book.author);
    obj.insert(QStringLiteral("summary"), book.summary);
    obj.insert(QStringLiteral("coverUrl"), book.coverUrl);
    obj.insert(QStringLiteral("downloadUrl"), book.downloadUrl);
    obj.insert(QStringLiteral("offlineEpubPath"), book.offlineEpubPath);
    obj.insert(QStringLiteral("isRead"), book.isRead);
    obj.insert(QStringLiteral("lastChapter"), book.lastChapter);
    obj.insert(QStringLiteral("lastScrollRatio"), book.lastScrollRatio);
    next.append(obj);
    root.insert(QStringLiteral("offlineBooks"), next);
    return writeJsonFile(statePath(), root);
}

bool CalibreConfigStore::removeOfflineBook(const QString &bookKey) {
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("offlineBooks")).toArray();
    QJsonArray next;
    for (const QJsonValue &v : existing) {
        const QJsonObject o = v.toObject();
        CalibreBook cur;
        cur.id = o.value(QStringLiteral("id")).toString();
        cur.calibreId = o.value(QStringLiteral("calibreId")).toString();
        cur.title = o.value(QStringLiteral("title")).toString();
        cur.offlineEpubPath = o.value(QStringLiteral("offlineEpubPath")).toString();
        if (cur.uniqueKey() == bookKey) {
            const QString epub = o.value(QStringLiteral("offlineEpubPath")).toString();
            if (!epub.isEmpty())
                QFile::remove(epub);
        } else {
            next.append(o);
        }
    }
    root.insert(QStringLiteral("offlineBooks"), next);
    return writeJsonFile(statePath(), root);
}

QVector<ReadBookmark> CalibreConfigStore::loadBookmarks(const QString &bookKey) {
    QVector<ReadBookmark> out;
    const QJsonObject root = readJsonFile(statePath());
    const QJsonArray arr = root.value(QStringLiteral("bookmarks")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        ReadBookmark bm;
        bm.id = o.value(QStringLiteral("id")).toString();
        bm.bookKey = o.value(QStringLiteral("bookKey")).toString();
        bm.chapterIndex = o.value(QStringLiteral("chapterIndex")).toInt(0);
        bm.chapterTitle = o.value(QStringLiteral("chapterTitle")).toString();
        bm.scrollRatio = o.value(QStringLiteral("scrollRatio")).toDouble(0.0);
        bm.note = o.value(QStringLiteral("note")).toString();
        bm.createdEpochMs = static_cast<qint64>(o.value(QStringLiteral("createdEpochMs")).toDouble(0));
        if (bookKey.isEmpty() || bm.bookKey == bookKey)
            out.append(bm);
    }
    return out;
}

bool CalibreConfigStore::addBookmark(const ReadBookmark &bm) {
    QJsonObject root = readJsonFile(statePath());
    QJsonArray arr = root.value(QStringLiteral("bookmarks")).toArray();
    QJsonObject obj;
    obj.insert(QStringLiteral("id"), bm.id);
    obj.insert(QStringLiteral("bookKey"), bm.bookKey);
    obj.insert(QStringLiteral("chapterIndex"), bm.chapterIndex);
    obj.insert(QStringLiteral("chapterTitle"), bm.chapterTitle);
    obj.insert(QStringLiteral("scrollRatio"), bm.scrollRatio);
    obj.insert(QStringLiteral("note"), bm.note);
    obj.insert(QStringLiteral("createdEpochMs"), static_cast<double>(bm.createdEpochMs));
    arr.append(obj);
    root.insert(QStringLiteral("bookmarks"), arr);
    return writeJsonFile(statePath(), root);
}

bool CalibreConfigStore::removeBookmark(const QString &bookmarkId) {
    QJsonObject root = readJsonFile(statePath());
    const QJsonArray existing = root.value(QStringLiteral("bookmarks")).toArray();
    QJsonArray next;
    for (const QJsonValue &v : existing) {
        if (v.toObject().value(QStringLiteral("id")).toString() != bookmarkId)
            next.append(v);
    }
    root.insert(QStringLiteral("bookmarks"), next);
    return writeJsonFile(statePath(), root);
}

void CalibreConfigStore::saveReadingProgress(const QString &bookKey, int chapterIndex, double scrollRatio, bool isRead) {
    if (bookKey.isEmpty())
        return;
    QJsonObject root = readJsonFile(statePath());
    QJsonObject progMap = root.value(QStringLiteral("progress")).toObject();
    QJsonObject item;
    item.insert(QStringLiteral("chapter"), chapterIndex);
    item.insert(QStringLiteral("scrollRatio"), scrollRatio);
    item.insert(QStringLiteral("isRead"), isRead);
    progMap.insert(bookKey, item);
    root.insert(QStringLiteral("progress"), progMap);
    writeJsonFile(statePath(), root);
}

bool CalibreConfigStore::loadReadingProgress(const QString &bookKey, int *chapterOut, double *scrollOut, bool *isReadOut) {
    const QJsonObject root = readJsonFile(statePath());
    const QJsonObject progMap = root.value(QStringLiteral("progress")).toObject();
    if (!progMap.contains(bookKey))
        return false;
    const QJsonObject item = progMap.value(bookKey).toObject();
    if (chapterOut)
        *chapterOut = item.value(QStringLiteral("chapter")).toInt(0);
    if (scrollOut)
        *scrollOut = item.value(QStringLiteral("scrollRatio")).toDouble(0.0);
    if (isReadOut)
        *isReadOut = item.value(QStringLiteral("isRead")).toBool(false);
    return true;
}

} // namespace duoread
