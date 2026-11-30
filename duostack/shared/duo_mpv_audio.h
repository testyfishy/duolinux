#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

struct mpv_handle;

namespace duoshared {

struct MpvApi;

class DuoMpvAudio : public QObject {
    Q_OBJECT
public:
    explicit DuoMpvAudio(QObject *parent = nullptr);
    ~DuoMpvAudio() override;

    bool isAvailable() const { return m_initError.isEmpty(); }
    void loadTrack(const QString &urlOrPath,
                   double startSeconds = 0.0,
                   const QString &authBearerToken = {},
                   const QStringList &extraHeaders = {});
    void stop();
    void setPaused(bool paused);
    void togglePause();
    void seekAbsolute(double seconds);
    void seekRelative(double deltaSeconds);
    void setVolume(int volumePercent);
    void setMuted(bool muted);
    void toggleMute();
    void setSpeed(double speed);

    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool isPaused() const { return m_paused; }
    int volume() const { return m_volume; }
    bool isMuted() const { return m_muted; }
    double speed() const { return m_speed; }

Q_SIGNALS:
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void pauseChanged(bool paused);
    void bufferingChanged(bool buffering, int percent);
    void volumeChanged(int volume);
    void mutedChanged(bool muted);
    void speedChanged(double speed);
    void trackEnded();
    void playbackError(const QString &message);

private Q_SLOTS:
    void onMpvEvents();

private:
    const MpvApi *m_api = nullptr;
    mpv_handle *m_mpv = nullptr;
    QString m_initError;
    double m_position = 0.0;
    double m_duration = 0.0;
    bool m_paused = false;
    bool m_buffering = false;
    int m_bufferingPercent = 0;
    int m_volume = 100;
    bool m_muted = false;
    double m_speed = 1.0;

    bool ensureInitialized();
    static void onWakeup(void *ctx);
    void handlePropertyChange(const char *name, int format, void *data);
};

} // namespace duoshared
