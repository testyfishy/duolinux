#pragma once

#include "models.h"

#include <QOpenGLWidget>
#include <QStringList>
#include <QVector>

struct mpv_handle;
struct mpv_render_context;
struct mpv_node;

namespace duoshared {
struct MpvApi;
}

namespace duofin {

class MpvWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit MpvWidget(QWidget *parent = nullptr);
    ~MpvWidget() override;

    void loadMedia(const QString &url,
                   double startSeconds = 0.0,
                   const QVector<duofin::StreamTrack> &externalSubtitles = {});
    void loadMedia(const QString &url,
                   double startSeconds,
                   const QStringList &externalSubtitleUrls);
    void stop();

    void setPaused(bool paused);
    void togglePause();
    void seekAbsolute(double seconds);
    void seekRelative(double deltaSeconds);
    void setVolume(int volumePercent);
    void setSpeed(double speed);
    void setAudioTrack(int trackId);
    void setSubtitleTrack(int trackId);
    void setSubDelay(double seconds);
    void setAudioDelay(double seconds);
    void setSubScale(double scale);
    void setAspectMode(const QString &mode);
    void setHwdec(const QString &mode);
    void setAudioOnly(bool audioOnly);
    void setHttpAuthHeader(const QString &headerValue);

    double position() const;
    double duration() const { return m_duration; }
    bool isPaused() const { return m_paused; }
    int volume() const { return m_volume; }

Q_SIGNALS:
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void pauseChanged(bool paused);
    void bufferingChanged(bool buffering, int percent);
    void volumeChanged(int volume);
    void speedChanged(double speed);
    void tracksChanged(const QVector<duofin::StreamTrack> &audioTracks,
                       const QVector<duofin::StreamTrack> &subtitleTracks,
                       int activeAudioId,
                       int activeSubtitleId);
    void chaptersChanged(const QVector<duofin::ChapterInfo> &chapters);
    void mediaStatsChanged(const QString &videoCodec,
                           const QString &hwdecCurrent,
                           int width,
                           int height);
    void delaysChanged(double subDelay, double audioDelay, double subScale);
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

    QString m_hwdecMode = QStringLiteral("no");
    QString m_aspectMode = QStringLiteral("fit");
    bool m_audioOnly = false;
    QString m_httpAuthHeader;
    QVector<StreamTrack> m_pendingExternalSubs;
    quint64 m_loadGeneration = 0;
    bool m_eofEmittedForCurrent = false;
    double m_pendingStartSec = 0.0;

    bool ensureMpvInitialized();
    void ensureRenderContext();
    void applyAspectModeLocked();
    void applyHttpAuthHeaderLocked();

    double m_position = 0.0;
    double m_duration = 0.0;
    bool m_paused = false;
    bool m_buffering = false;
    int m_bufferingPercent = 0;
    int m_volume = 100;
    double m_speed = 1.0;
    int m_aid = 1;
    int m_sid = 0;
    double m_subDelay = 0.0;
    double m_audioDelay = 0.0;
    double m_subScale = 1.0;
    QString m_videoCodec;
    QString m_hwdecCurrent;
    int m_videoWidth = 0;
    int m_videoHeight = 0;
    QVector<StreamTrack> m_audioTracks;
    QVector<StreamTrack> m_subtitleTracks;
    QVector<ChapterInfo> m_chapters;

    static void *getProcAddress(void *ctx, const char *name);
    static void onWakeup(void *ctx);
    static void onRenderUpdate(void *ctx);

    void handlePropertyChange(const char *name, int format, void *data);
    void parseTrackListNode(const mpv_node *node);
    void parseChapterListNode(const mpv_node *node);
    void emitMediaStats();
};

} // namespace duofin
