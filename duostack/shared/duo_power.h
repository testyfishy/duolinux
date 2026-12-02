#pragma once

#include <QObject>
#include <QString>

class QWidget;

namespace duoshared {

// Reads current bottom-screen hardware backlight (auto-discovers /sys/class/backlight/serial0-0
// on Duo Lite or secondary panel backlight on other dual-screen handhelds).
// Returns -1 if the hardware backlight sysfs node is unavailable (e.g. desktop / single-screen).
int readBottomBacklight();

// Sets bottom-screen hardware backlight via serialized `sudo -n /usr/local/bin/duo-bottom-backlight set <val>`.
// Safe no-op when duo-bottom-backlight is not present.
void setBottomBacklight(int value);

// Acquires a PID-leased temporary bottom-screen dim via `duo-bottom-backlight dim <pid> <level>`.
// Preserves the user's saved brightness in /run/duo-bottom-level and allows duo-brightness-guard
// to auto-recover if the app crashes or is force-killed.
void acquireBottomBacklightDim(int dimLevel = 2);

// Releases this process's PID-leased bottom-screen dim synchronously via `duo-bottom-backlight undim <pid>`,
// restoring the user's true brightness (or fallbackRestoreLevel on legacy helpers).
void releaseBottomBacklightDim(int fallbackRestoreLevel = -1);

// Writes or removes `$XDG_RUNTIME_DIR/duo-audio-keepawake.pid` with PID ownership validation
// so `duo-lid` keeps low-power audio alive when the lid closes without clobbering other apps.
void syncAudioKeepAwakePid(bool active);

// Keeps Wi-Fi chapter/novel/manga downloads alive with the clamshell lid closed via `duo-lid`
// without clobbering active audio keepawake in the same process or another running DuoStack app.
// Tracks `$XDG_RUNTIME_DIR/duo-download-keepawake.pid` and coordinates ownership of
// `$XDG_RUNTIME_DIR/duo-audio-keepawake.pid`.
void syncDownloadKeepAwakePid(bool active);

// In-process keepawake state inspection helpers.
bool isAudioKeepAwakeActive();
bool isDownloadKeepAwakeActive();

// Prompts (optional) and minimizes both Stage & Deck windows for low-power background audio play.
// Returns true if background play was entered.
bool enterBackgroundAudioPlay(const QString &appName,
                              const QString &nowPlaying,
                              QWidget *stageWindow,
                              QWidget *deckWindow,
                              bool promptConfirmation = true);

// RAII wrapper for org.freedesktop.ScreenSaver Inhibit/UnInhibit during active video playback.
class DuoScreenInhibitor : public QObject {
    Q_OBJECT
public:
    explicit DuoScreenInhibitor(QString appName, QObject *parent = nullptr);
    ~DuoScreenInhibitor() override;

    void setInhibited(bool inhibited, const QString &reason = QStringLiteral("Media playback active"));
    bool isInhibited() const { return m_cookie != 0; }

private:
    QString m_appName;
    quint32 m_cookie = 0;
};

} // namespace duoshared
