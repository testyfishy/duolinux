#include "duo_system_audio.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace duoshared {

int SystemAudio::readVolumePercent(int fallbackPct, bool *mutedOut) {
    QProcess proc;
    proc.start(QStringLiteral("wpctl"),
               {QStringLiteral("get-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@")});
    if (!proc.waitForFinished(250) || proc.exitCode() != 0) {
        if (mutedOut)
            *mutedOut = false;
        return std::clamp(fallbackPct, 0, kBoostMaxPercent);
    }

    const QString out = QString::fromUtf8(proc.readAllStandardOutput()).trimmed();
    const bool muted = out.contains(QStringLiteral("[MUTED]"), Qt::CaseInsensitive);
    if (mutedOut)
        *mutedOut = muted;

    static const QRegularExpression re(QStringLiteral(R"(Volume:\s*([0-9]+(?:\.[0-9]+)?))"));
    const QRegularExpressionMatch m = re.match(out);
    if (!m.hasMatch())
        return std::clamp(fallbackPct, 0, kBoostMaxPercent);

    const double linear = m.captured(1).toDouble();
    const int pct = static_cast<int>(std::lround(linear * 100.0));
    return muted ? 0 : std::clamp(pct, 0, kBoostMaxPercent);
}

void SystemAudio::writeVolumePercent(int percent, bool triggerPlasmaOsd) {
    const int clamped = std::clamp(percent, 0, kBoostMaxPercent);
    const QString valStr = QString::number(static_cast<double>(clamped) / 100.0, 'f', 2);
    if (clamped > 0) {
        QProcess::startDetached(
            QStringLiteral("wpctl"),
            {QStringLiteral("set-mute"), QStringLiteral("@DEFAULT_AUDIO_SINK@"), QStringLiteral("0")});
    }
    QProcess::startDetached(
        QStringLiteral("wpctl"),
        {QStringLiteral("set-volume"), QStringLiteral("-l"), QStringLiteral("1.25"),
         QStringLiteral("@DEFAULT_AUDIO_SINK@"), valStr});

    if (triggerPlasmaOsd)
        showPlasmaVolumeOsd(clamped);
}

void SystemAudio::showPlasmaVolumeOsd(int percent) {
    const int clamped = std::clamp(percent, 0, kBoostMaxPercent);
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.plasmashell"),
        QStringLiteral("/org/kde/osdService"),
        QStringLiteral("org.kde.osdService"),
        QStringLiteral("volumeChanged"));
    // Always pass 125 so Plasma's unified 0..100% blue + 100..125% orange OSD bar never rescales.
    msg << clamped << kBoostMaxPercent;
    QDBusConnection::sessionBus().send(msg);
}

} // namespace duoshared
