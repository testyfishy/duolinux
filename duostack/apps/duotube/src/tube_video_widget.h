#pragma once

#include <QOpenGLWidget>
#include <QString>
#include <QStringList>

struct mpv_handle;
struct mpv_render_context;

namespace duoshared {
struct MpvApi;
}

namespace duotube {

class TubeVideoWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit TubeVideoWidget(QWidget *parent = nullptr);
    ~TubeVideoWidget() override;

    void loadMedia(const QString &videoUrl,
                   const QString &separateAudioUrl = {},
                   double startSeconds = 0.0,
                   const QStringList &extraHeaders = {});
    void stop();

    void setPaused(bool paused);
    void togglePause();
    void seekAbsolute(double seconds);
    void seekRelative(double deltaSeconds);
    void setVolume(int volumePercent);
    void setSpeed(double speed);
    void setHwdec(const QString &mode);

    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool isPaused() const { return m_paused; }
    int videoWidth() const { return m_videoWidth; }
    int videoHeight() const { return m_videoHeight; }

Q_SIGNALS:
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void pauseChanged(bool paused);
    void speedChanged(double speed);
    void videoSizeChanged(int width, int height);
    void playbackEnded();
    void playbackError(const QString &message);

protected:
    void initializeGL() override;
    void paintGL() override;

private Q_SLOTS:
    void onMpvEvents();
    void onMpvFrameReady();

private:
    const duoshared::MpvApi *m_api = nullptr;
    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_mpvGl = nullptr;

    bool ensureMpvInitialized();
    void ensureRenderContext();

    QString m_hwdecMode = QStringLiteral("no");
    QString m_pendingAudioUrl;
    QString m_pendingVideoUrl;
    QStringList m_pendingHeaders;
    double m_pendingStartSec = 0.0;
    bool m_hasPendingLoad = false;
    quint64 m_loadGen = 0;
    quint64 m_pendingAudioGen = 0;
    bool m_eofEmittedForCurrent = false;
    bool m_stopped = true;

    double m_position = 0.0;
    double m_duration = 0.0;
    bool m_paused = false;
    int m_volume = 90;
    double m_speed = 1.0;
    int m_videoWidth = 0;
    int m_videoHeight = 0;

    static void *getProcAddress(void *ctx, const char *name);
    static void onWakeup(void *ctx);
    static void onRenderUpdate(void *ctx);

    void handlePropertyChange(const char *name, int format, void *data);
};

} // namespace duotube
