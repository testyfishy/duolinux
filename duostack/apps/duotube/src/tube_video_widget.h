#pragma once

#include <QImage>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>

struct mpv_handle;
struct mpv_render_context;

namespace duoshared {
struct MpvApi;
}

namespace duotube {

class TubeVideoWindow;

class TubeVideoWidget : public QWidget {
    Q_OBJECT
public:
    explicit TubeVideoWidget(QWidget *parent = nullptr);
    ~TubeVideoWidget() override;

    static bool isSm6125VenusHardware();

    static QString resolveEffectiveHwdec(const QString &configuredMode,
                                         int width,
                                         int height,
                                         double fps,
                                         const QString &codec,
                                         bool enforceSm6125Ceiling = isSm6125VenusHardware());

    void loadMedia(const QString &videoUrl,
                   const QString &separateAudioUrl = {},
                   double startSeconds = 0.0,
                   const QStringList &extraHeaders = {},
                   int hintWidth = 0,
                   int hintHeight = 0,
                   double hintFps = 0.0,
                   const QString &hintCodec = {});
    void stop();
    void releaseSurfaceResources();
    void ensureSurfaceResources();
    bool hasActiveGlWindow() const { return !m_glWindow.isNull(); }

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
    double containerFps() const { return m_containerFps; }
    QString hwdecCurrent() const { return m_hwdecCurrent; }
    QString videoCodec() const { return m_videoCodec; }
    qint64 droppedFrames() const { return m_droppedFrames; }
    QString telemetryBadge() const;
    QImage grabVideoFrame() const;

Q_SIGNALS:
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void pauseChanged(bool paused);
    void speedChanged(double speed);
    void videoSizeChanged(int width, int height);
    void telemetryChanged();
    void playbackEnded();
    void playbackError(const QString &message);

private Q_SLOTS:
    void onMpvEvents();
    void onMpvFrameReady();

private:
    friend class TubeVideoWindow;

    void onWindowInitializeGL();
    void onWindowPaintGL();
    void destroyRenderContext();
    bool ensureMpvInitialized();
    void ensureRenderContext();

    QPointer<TubeVideoWindow> m_glWindow;
    QPointer<QWidget> m_container;

    const duoshared::MpvApi *m_api = nullptr;
    mpv_handle *m_mpv = nullptr;
    mpv_render_context *m_mpvGl = nullptr;

    QString m_hwdecMode = QStringLiteral("auto");
    QString m_activeHwdec = QStringLiteral("v4l2m2m-copy");
    QString m_pendingAudioUrl;
    QString m_pendingVideoUrl;
    QStringList m_pendingHeaders;
    double m_pendingStartSec = 0.0;
    int m_pendingHintW = 0;
    int m_pendingHintH = 0;
    double m_pendingHintFps = 0.0;
    QString m_pendingHintCodec;
    bool m_hasPendingLoad = false;
    quint64 m_loadGen = 0;
    quint64 m_pendingAudioGen = 0;
    bool m_eofEmittedForCurrent = false;
    bool m_stopped = true;

    double m_position = 0.0;
    double m_lastEmittedPos = -10.0;
    double m_duration = 0.0;
    bool m_paused = false;
    int m_volume = 90;
    double m_speed = 1.0;
    int m_videoWidth = 0;
    int m_videoHeight = 0;
    double m_containerFps = 0.0;
    QString m_hwdecCurrent;
    QString m_videoCodec;
    qint64 m_droppedFrames = 0;

    static void *getProcAddress(void *ctx, const char *name);
    static void onWakeup(void *ctx);
    static void onRenderUpdate(void *ctx);

    void handlePropertyChange(const char *name, int format, void *data);
};

} // namespace duotube
