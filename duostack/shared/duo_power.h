#pragma once

#include <QObject>
#include <QString>

class QWidget;

namespace duoshared {

// Reads current bottom-screen hardware backlight (/sys/class/backlight/serial0-0/brightness).
// Returns -1 if the hardware backlight sysfs node is unavailable (e.g. desktop / single-screen).
int readBottomBacklight();

// Sets bottom-screen hardware backlight via `sudo -n /usr/local/bin/duo-bottom-backlight set <val>`.
// Safe no-op when duo-bottom-backlight is not present.
void setBottomBacklight(int value);

// Writes or removes `$XDG_RUNTIME_DIR/duo-audio-keepawake.pid` with PID ownership validation
// so `duo-lid` keeps low-power audio alive when the lid closes without clobbering other apps.
void syncAudioKeepAwakePid(bool active);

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
