#include "abs_config.h"

#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

namespace duobooks {

namespace {

QString sanitizeId(const QString &id) {
    QString out;
    out.reserve(id.size());
    for (const QChar c : id) {
        if (c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
    }
    return out.isEmpty() ? QStringLiteral("item") : out;
}

} // namespace

QString AbsConfigStore::configPath() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.config");
    return base + QStringLiteral("/duobooks/config.json");
}

QString AbsConfigStore::cacheDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.cache");
    return base + QStringLiteral("/duobooks/covers");
}

QString AbsConfigStore::offlineBaseDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    return base + QStringLiteral("/duobooks/offline");
}

QString AbsConfigStore::bookOfflineDir(const QString &itemId) {
    return offlineBaseDir() + QLatin1Char('/') + sanitizeId(itemId);
}

AbsConfig AbsConfigStore::load() {
    AbsConfig cfg;
    QFile f(configPath());
    if (f.open(QIODevice::ReadOnly)) {
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (doc.isObject()) {
            const auto obj = doc.object();
            cfg.serverUrl = obj.value(QStringLiteral("serverUrl")).toString().trimmed();
            cfg.token = obj.value(QStringLiteral("token")).toString().trimmed();
            cfg.userId = obj.value(QStringLiteral("userId")).toString().trimmed();
            cfg.username = obj.value(QStringLiteral("username")).toString().trimmed();
            cfg.deviceId = obj.value(QStringLiteral("deviceId")).toString().trimmed();
            const QString tm = obj.value(QStringLiteral("themeMode")).toString().trimmed();
            if (tm == QLatin1String("amoled") || tm == QLatin1String("midnight"))
                cfg.themeMode = tm;
            cfg.defaultSpeed = std::clamp(obj.value(QStringLiteral("defaultSpeed")).toDouble(1.0), 0.5, 3.0);
            cfg.defaultVolume = std::clamp(obj.value(QStringLiteral("defaultVolume")).toInt(100), 0, 100);
            cfg.skipBackSec = std::clamp(obj.value(QStringLiteral("skipBackSec")).toInt(15), 5, 60);
            cfg.skipFwdSec = std::clamp(obj.value(QStringLiteral("skipFwdSec")).toInt(30), 5, 120);
            cfg.mirrorTopOnKeyboard = obj.value(QStringLiteral("mirrorTopOnKeyboard")).toBool(true);
        }
    }
    if (cfg.deviceId.isEmpty())
        cfg.deviceId = QStringLiteral("duobooks-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12));
    return cfg;
}

bool AbsConfigStore::save(const AbsConfig &cfg) {
    const QString path = configPath();
    QDir().mkpath(QFileInfo(path).absolutePath());

    QJsonObject obj;
    obj.insert(QStringLiteral("serverUrl"), cfg.serverUrl);
    obj.insert(QStringLiteral("token"), cfg.token);
    obj.insert(QStringLiteral("userId"), cfg.userId);
    obj.insert(QStringLiteral("username"), cfg.username);
    obj.insert(QStringLiteral("deviceId"), cfg.deviceId.isEmpty()
                                                ? QStringLiteral("duobooks-%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces).left(12))
                                                : cfg.deviceId);
    obj.insert(QStringLiteral("themeMode"), cfg.themeMode);
    obj.insert(QStringLiteral("defaultSpeed"), cfg.defaultSpeed);
    obj.insert(QStringLiteral("defaultVolume"), cfg.defaultVolume);
    obj.insert(QStringLiteral("skipBackSec"), cfg.skipBackSec);
    obj.insert(QStringLiteral("skipFwdSec"), cfg.skipFwdSec);
    obj.insert(QStringLiteral("mirrorTopOnKeyboard"), cfg.mirrorTopOnKeyboard);

    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly))
        return false;
    out.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    if (!out.commit())
        return false;

    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

bool AbsConfigStore::saveOfflineBook(const AbsBookItem &book) {
    const QString dirPath = bookOfflineDir(book.id);
    QDir().mkpath(dirPath);

    QJsonObject obj;
    obj.insert(QStringLiteral("id"), book.id);
    obj.insert(QStringLiteral("libraryId"), book.libraryId);
    obj.insert(QStringLiteral("title"), book.title);
    obj.insert(QStringLiteral("author"), book.author);
    obj.insert(QStringLiteral("narrator"), book.narrator);
    obj.insert(QStringLiteral("seriesName"), book.seriesName);
    obj.insert(QStringLiteral("description"), book.description);
    obj.insert(QStringLiteral("durationSec"), book.durationSec);
    obj.insert(QStringLiteral("currentTimeSec"), book.currentTimeSec);
    obj.insert(QStringLiteral("isFinished"), book.isFinished);

    QJsonArray chArr;
    for (const auto &ch : book.chapters) {
        QJsonObject co;
        co.insert(QStringLiteral("id"), ch.id);
        co.insert(QStringLiteral("title"), ch.title);
        co.insert(QStringLiteral("start"), ch.startSec);
        co.insert(QStringLiteral("end"), ch.endSec);
        chArr.append(co);
    }
    obj.insert(QStringLiteral("chapters"), chArr);

    QJsonArray trArr;
    for (const auto &tr : book.tracks) {
        QJsonObject to;
        to.insert(QStringLiteral("index"), tr.index);
        to.insert(QStringLiteral("title"), tr.title);
        to.insert(QStringLiteral("ino"), tr.ino);
        to.insert(QStringLiteral("localPath"), tr.localPath);
        to.insert(QStringLiteral("mimeType"), tr.mimeType);
        to.insert(QStringLiteral("durationSec"), tr.durationSec);
        to.insert(QStringLiteral("startOffsetSec"), tr.startOffsetSec);
        trArr.append(to);
    }
    obj.insert(QStringLiteral("tracks"), trArr);

    QJsonArray bmArr;
    for (const auto &bm : book.bookmarks) {
        QJsonObject bo;
        bo.insert(QStringLiteral("title"), bm.title);
        bo.insert(QStringLiteral("time"), bm.timeSec);
        bo.insert(QStringLiteral("createdAt"), bm.createdAtMs);
        bmArr.append(bo);
    }
    obj.insert(QStringLiteral("bookmarks"), bmArr);

    QSaveFile f(dirPath + QStringLiteral("/metadata.json"));
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
    return f.commit();
}

QVector<AbsBookItem> AbsConfigStore::loadOfflineBooks() {
    QVector<AbsBookItem> out;
    const QDir base(offlineBaseDir());
    if (!base.exists())
        return out;

    const auto dirs = base.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &di : dirs) {
        QFile f(di.absoluteFilePath() + QStringLiteral("/metadata.json"));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const auto doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject())
            continue;
        const auto obj = doc.object();
        AbsBookItem b;
        b.id = obj.value(QStringLiteral("id")).toString();
        b.libraryId = obj.value(QStringLiteral("libraryId")).toString();
        b.title = obj.value(QStringLiteral("title")).toString();
        b.author = obj.value(QStringLiteral("author")).toString();
        b.narrator = obj.value(QStringLiteral("narrator")).toString();
        b.seriesName = obj.value(QStringLiteral("seriesName")).toString();
        b.description = obj.value(QStringLiteral("description")).toString();
        b.durationSec = obj.value(QStringLiteral("durationSec")).toDouble(0.0);
        b.currentTimeSec = obj.value(QStringLiteral("currentTimeSec")).toDouble(0.0);
        b.isFinished = obj.value(QStringLiteral("isFinished")).toBool(false);
        b.progressFraction = (b.durationSec > 0.0) ? std::clamp(b.currentTimeSec / b.durationSec, 0.0, 1.0) : 0.0;
        b.isDownloadedOffline = true;
        b.offlineDir = di.absoluteFilePath();

        for (const auto &v : obj.value(QStringLiteral("chapters")).toArray()) {
            const auto co = v.toObject();
            AbsChapter ch;
            ch.id = co.value(QStringLiteral("id")).toInt();
            ch.title = co.value(QStringLiteral("title")).toString();
            ch.startSec = co.value(QStringLiteral("start")).toDouble(0.0);
            ch.endSec = co.value(QStringLiteral("end")).toDouble(0.0);
            b.chapters.append(ch);
        }
        bool allFilesPresent = true;
        for (const auto &v : obj.value(QStringLiteral("tracks")).toArray()) {
            const auto to = v.toObject();
            AbsAudioTrack tr;
            tr.index = to.value(QStringLiteral("index")).toInt();
            tr.title = to.value(QStringLiteral("title")).toString();
            tr.ino = to.value(QStringLiteral("ino")).toString();
            tr.localPath = to.value(QStringLiteral("localPath")).toString();
            tr.mimeType = to.value(QStringLiteral("mimeType")).toString();
            tr.durationSec = to.value(QStringLiteral("durationSec")).toDouble(0.0);
            tr.startOffsetSec = to.value(QStringLiteral("startOffsetSec")).toDouble(0.0);
            if (tr.localPath.isEmpty() || !QFile::exists(tr.localPath))
                allFilesPresent = false;
            b.tracks.append(tr);
        }
        b.numAudioFiles = b.tracks.size();
        for (const auto &v : obj.value(QStringLiteral("bookmarks")).toArray()) {
            const auto bo = v.toObject();
            AbsBookmark bm;
            bm.libraryItemId = b.id;
            bm.title = bo.value(QStringLiteral("title")).toString();
            bm.timeSec = bo.value(QStringLiteral("time")).toDouble(0.0);
            bm.createdAtMs = static_cast<qint64>(bo.value(QStringLiteral("createdAt")).toDouble(0.0));
            b.bookmarks.append(bm);
        }

        if (!b.id.isEmpty() && !b.tracks.isEmpty() && allFilesPresent)
            out.append(b);
    }
    return out;
}

bool AbsConfigStore::isOfflineBookComplete(const QString &itemId) {
    if (itemId.isEmpty())
        return false;
    QFile f(bookOfflineDir(itemId) + QStringLiteral("/metadata.json"));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const auto doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return false;
    const auto trArr = doc.object().value(QStringLiteral("tracks")).toArray();
    if (trArr.isEmpty())
        return false;
    for (const auto &v : trArr) {
        const QString lp = v.toObject().value(QStringLiteral("localPath")).toString();
        if (lp.isEmpty() || !QFile::exists(lp))
            return false;
    }
    return true;
}

bool AbsConfigStore::removeOfflineBook(const QString &itemId) {
    return QDir(bookOfflineDir(itemId)).removeRecursively();
}

} // namespace duobooks
