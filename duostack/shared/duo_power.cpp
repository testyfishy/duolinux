#include "duo_power.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QWidget>

#include <algorithm>
#include <unistd.h>

namespace duoshared {

namespace {

constexpr const char *kBottomBacklightSysfs = "/sys/class/backlight/serial0-0/brightness";
constexpr const char *kBottomBacklightBin = "/usr/local/bin/duo-bottom-backlight";

QString keepAwakePidPath() {
    QString xdg = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (xdg.isEmpty())
        xdg = QStringLiteral("/run/user/%1").arg(static_cast<qulonglong>(::getuid()));
    return xdg + QStringLiteral("/duo-audio-keepawake.pid");
}

} // namespace

int readBottomBacklight() {
    QFile f(QString::fromLatin1(kBottomBacklightSysfs));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    bool ok = false;
    const int val = QString::fromUtf8(f.readAll()).trimmed().toInt(&ok);
    return ok ? val : -1;
}

void setBottomBacklight(int value) {
    const QFileInfo bin(QString::fromLatin1(kBottomBacklightBin));
    if (!bin.exists() || !bin.isExecutable())
        return;
    const int clamped = std::clamp(value, 0, 255);
    QProcess::startDetached(QStringLiteral("sudo"),
                            {QStringLiteral("-n"),
                             QString::fromLatin1(kBottomBacklightBin),
                             QStringLiteral("set"),
                             QString::number(clamped)});
}

void syncAudioKeepAwakePid(bool active) {
    const QString path = keepAwakePidPath();
    const qint64 myPid = QCoreApplication::applicationPid();

    if (active) {
        QSaveFile f(path);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            f.write(QByteArray::number(myPid));
            f.write("\n");
            f.commit();
        }
        return;
    }

    QFile f(path);
    if (!f.exists())
        return;
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        bool ok = false;
        const qint64 ownerPid = QString::fromUtf8(f.readAll()).trimmed().toLongLong(&ok);
        f.close();
        if (ok && ownerPid != myPid)
            return; // Owned by another active audio app; don't remove it.
    }
    QFile::remove(path);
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
