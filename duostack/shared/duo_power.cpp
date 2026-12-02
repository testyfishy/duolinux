#include "duo_power.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QWidget>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <mutex>
#include <unistd.h>

namespace duoshared {

namespace {

constexpr const char *kBottomBacklightBin = "/usr/local/bin/duo-bottom-backlight";

QString detectBottomBacklightBrightnessPath() {
    const QString root = QStringLiteral("/sys/class/backlight");
    const QByteArray envBot = qgetenv("DUO_BOTTOM_BACKLIGHT");
    if (!envBot.isEmpty()) {
        const QString p = root + QLatin1Char('/') + QString::fromUtf8(envBot) + QStringLiteral("/brightness");
        if (QFileInfo::exists(p))
            return p;
    }

    // Exact Duo Lite (SM6125) fast-path
    const QString duoLitePath = root + QStringLiteral("/serial0-0/brightness");
    if (QFileInfo::exists(duoLitePath))
        return duoLitePath;

    QDir dir(root);
    if (!dir.exists())
        return {};

    QStringList entries = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    if (entries.size() < 2)
        return {};

    // Heuristic match for secondary/bottom panel backlight on non-Lite dual-screen devices
    for (const QString &name : entries) {
        const QString lc = name.toLower();
        if (lc.contains(QLatin1String("wl818")) || lc.contains(QLatin1String("bottom")) ||
            lc.contains(QLatin1String("secondary")) || lc.contains(QLatin1String("dsi1")) ||
            lc.contains(QLatin1String("dsi-2")) || lc.contains(QLatin1String("panel1")) ||
            lc.contains(QLatin1String("dp"))) {
            return root + QLatin1Char('/') + name + QStringLiteral("/brightness");
        }
    }
    return root + QLatin1Char('/') + entries.at(1) + QStringLiteral("/brightness");
}

std::mutex g_keepAwakeMutex;
std::mutex g_bottomBacklightMutex;
bool g_audioKeepAwakeActive = false;
bool g_downloadKeepAwakeActive = false;

int runBottomBacklightSync(const QStringList &args) {
    const QFileInfo bin(QString::fromLatin1(kBottomBacklightBin));
    if (!bin.exists() || !bin.isExecutable())
        return -1;
    std::lock_guard<std::mutex> lock(g_bottomBacklightMutex);
    QProcess proc;
    QStringList fullArgs;
    fullArgs << QStringLiteral("-n") << QString::fromLatin1(kBottomBacklightBin);
    fullArgs << args;
    proc.start(QStringLiteral("sudo"), fullArgs);
    if (!proc.waitForStarted(300))
        return -1;
    if (!proc.waitForFinished(700)) {
        proc.kill();
        proc.waitForFinished(100);
        return -1;
    }
    return (proc.exitStatus() == QProcess::NormalExit) ? proc.exitCode() : -1;
}

QString runtimeDirPath() {
    QString xdg = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (xdg.isEmpty())
        xdg = QStringLiteral("/run/user/%1").arg(static_cast<qulonglong>(::getuid()));
    return xdg;
}

QString keepAwakePidPath() {
    return runtimeDirPath() + QStringLiteral("/duo-audio-keepawake.pid");
}

QString downloadKeepAwakePidPath() {
    return runtimeDirPath() + QStringLiteral("/duo-download-keepawake.pid");
}

bool isPidAlive(qint64 pid) {
    if (pid <= 1)
        return false;
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
}

qint64 readPidFile(const QString &path) {
    QFile f(path);
    if (!f.exists() || !f.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    bool ok = false;
    const qint64 pid = QString::fromUtf8(f.readAll()).trimmed().toLongLong(&ok);
    return ok ? pid : -1;
}

void writePidFile(const QString &path, qint64 pid) {
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
        f.write(QByteArray::number(pid));
        f.write("\n");
        f.commit();
    }
}

void removePidFileIfOwned(const QString &path, qint64 myPid) {
    QFile f(path);
    if (!f.exists())
        return;
    const qint64 ownerPid = readPidFile(path);
    if (ownerPid > 1 && ownerPid != myPid && isPidAlive(ownerPid))
        return;
    QFile::remove(path);
}

} // namespace

int readBottomBacklight() {
    const QString path = detectBottomBacklightBrightnessPath();
    if (path.isEmpty())
        return -1;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    bool ok = false;
    const int val = QString::fromUtf8(f.readAll()).trimmed().toInt(&ok);
    return ok ? val : -1;
}

void setBottomBacklight(int value) {
    const int clamped = std::clamp(value, 0, 255);
    runBottomBacklightSync({QStringLiteral("set"), QString::number(clamped)});
}

void acquireBottomBacklightDim(int dimLevel) {
    const int clamped = std::clamp(dimLevel, 0, 255);
    const qint64 pid = QCoreApplication::applicationPid();
    if (pid <= 1) {
        setBottomBacklight(clamped);
        return;
    }
    const int rc = runBottomBacklightSync(
        {QStringLiteral("dim"), QString::number(pid), QString::number(clamped)});
    if (rc == 2) {
        // Fallback only for legacy duo-bottom-backlight without `dim` subcommand.
        setBottomBacklight(clamped);
    }
}

void releaseBottomBacklightDim(int fallbackRestoreLevel) {
    const qint64 pid = QCoreApplication::applicationPid();
    QStringList args{QStringLiteral("undim")};
    if (pid > 1)
        args << QString::number(pid);
    const int rc = runBottomBacklightSync(args);
    if (rc == 2 && fallbackRestoreLevel > 0) {
        // Fallback only for legacy duo-bottom-backlight without `undim` subcommand.
        setBottomBacklight(std::clamp(fallbackRestoreLevel, 30, 255));
    }
}

void syncAudioKeepAwakePid(bool active) {
    std::lock_guard<std::mutex> lock(g_keepAwakeMutex);
    g_audioKeepAwakeActive = active;

    const QString audioPath = keepAwakePidPath();
    const QString dlPath = downloadKeepAwakePidPath();
    const qint64 myPid = QCoreApplication::applicationPid();

    if (active) {
        writePidFile(audioPath, myPid);
        return;
    }

    // If this same process is still actively downloading, keep duo-lid awake.
    if (g_downloadKeepAwakeActive) {
        const qint64 curOwner = readPidFile(audioPath);
        if (!isPidAlive(curOwner))
            writePidFile(audioPath, myPid);
        return;
    }

    const qint64 ownerPid = readPidFile(audioPath);
    if (ownerPid > 1 && ownerPid != myPid && isPidAlive(ownerPid))
        return; // Owned by another active app; don't remove it.

    // If another live DuoStack app has an active download keepawake, hand off to it
    // instead of removing the file that duo-lid watches.
    const qint64 dlOwner = readPidFile(dlPath);
    if (dlOwner > 1 && dlOwner != myPid && isPidAlive(dlOwner)) {
        writePidFile(audioPath, dlOwner);
        return;
    }

    QFile::remove(audioPath);
}

void syncDownloadKeepAwakePid(bool active) {
    std::lock_guard<std::mutex> lock(g_keepAwakeMutex);
    g_downloadKeepAwakeActive = active;

    const QString audioPath = keepAwakePidPath();
    const QString dlPath = downloadKeepAwakePidPath();
    const qint64 myPid = QCoreApplication::applicationPid();

    if (active) {
        writePidFile(dlPath, myPid);
        const qint64 audioOwner = readPidFile(audioPath);
        // Only claim duo-audio-keepawake.pid if nobody else (alive) currently owns it,
        // so we never clobber an active audio app's ownership.
        if (audioOwner <= 1 || audioOwner == myPid || !isPidAlive(audioOwner))
            writePidFile(audioPath, myPid);
        return;
    }

    removePidFileIfOwned(dlPath, myPid);

    // If this same process still has active audio keepawake, preserve duo-audio-keepawake.pid.
    if (g_audioKeepAwakeActive)
        return;

    const qint64 audioOwner = readPidFile(audioPath);
    if (audioOwner > 1 && audioOwner != myPid && isPidAlive(audioOwner))
        return; // Owned by another live audio or downloader app.

    QFile::remove(audioPath);
}

bool isAudioKeepAwakeActive() {
    std::lock_guard<std::mutex> lock(g_keepAwakeMutex);
    return g_audioKeepAwakeActive;
}

bool isDownloadKeepAwakeActive() {
    std::lock_guard<std::mutex> lock(g_keepAwakeMutex);
    return g_downloadKeepAwakeActive;
}

bool enterBackgroundAudioPlay(const QString &appName,
                              const QString &nowPlaying,
                              QWidget *stageWindow,
                              QWidget *deckWindow,
                              bool promptConfirmation) {
    if (promptConfirmation) {
        QWidget *parentWin = deckWindow ? deckWindow : stageWindow;
        const QString msg = nowPlaying.isEmpty()
                                ? QStringLiteral("Do you want to do background play?\n\n%1 will minimize and continue playing audio in low-power mode.").arg(appName)
                                : QStringLiteral("Do you want to do background play?\n\n%1 will minimize and keep playing \"%2\" in low-power mode.").arg(appName, nowPlaying);
        const auto reply = QMessageBox::question(
            parentWin,
            QStringLiteral("Background Play"),
            msg,
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::Yes);
        if (reply != QMessageBox::Yes)
            return false;
    }

    if (stageWindow)
        stageWindow->showMinimized();
    if (deckWindow)
        deckWindow->showMinimized();

    const QString body = nowPlaying.isEmpty()
                             ? QStringLiteral("Playing audio in the background")
                             : QStringLiteral("Playing: %1").arg(nowPlaying);
    QProcess::startDetached(QStringLiteral("notify-send"),
                            {QStringLiteral("-a"), appName,
                             QStringLiteral("%1 · Background Play").arg(appName),
                             body});
    return true;
}

DuoScreenInhibitor::DuoScreenInhibitor(QString appName, QObject *parent)
    : QObject(parent), m_appName(std::move(appName)) {}

DuoScreenInhibitor::~DuoScreenInhibitor() {
    setInhibited(false);
}

void DuoScreenInhibitor::setInhibited(bool inhibited, const QString &reason) {
    if (inhibited) {
        if (m_cookie != 0)
            return;
        QDBusInterface iface(QStringLiteral("org.freedesktop.ScreenSaver"),
                             QStringLiteral("/ScreenSaver"),
                             QStringLiteral("org.freedesktop.ScreenSaver"),
                             QDBusConnection::sessionBus());
        if (!iface.isValid())
            return;
        QDBusReply<quint32> reply = iface.call(QStringLiteral("Inhibit"), m_appName, reason);
        if (reply.isValid())
            m_cookie = reply.value();
    } else if (m_cookie != 0) {
        QDBusInterface iface(QStringLiteral("org.freedesktop.ScreenSaver"),
                             QStringLiteral("/ScreenSaver"),
                             QStringLiteral("org.freedesktop.ScreenSaver"),
                             QDBusConnection::sessionBus());
        if (iface.isValid())
            iface.call(QStringLiteral("UnInhibit"), m_cookie);
        m_cookie = 0;
    }
}

} // namespace duoshared
