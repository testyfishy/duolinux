#include "tube_video_widget.h"

#include <QMetaObject>
#include <QOpenGLContext>
#include <mpv/client.h>
#include <mpv/render_gl.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace duotube {

TubeVideoWidget::TubeVideoWidget(QWidget *parent) : QOpenGLWidget(parent) {
    m_mpv = mpv_create();
    if (!m_mpv) {
        qFatal("duotube: failed to create mpv handle");
        return;
    }

    mpv_set_option_string(m_mpv, "terminal", "yes");
    mpv_set_option_string(m_mpv, "msg-level", "all=warn");
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "gpu-api", "opengl");
    mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
    mpv_set_option_string(m_mpv, "ao", "pipewire,pulse,alsa");
    mpv_set_option_string(m_mpv, "keep-open", "yes");
    mpv_set_option_string(m_mpv, "cache", "yes");
    mpv_set_option_string(m_mpv, "demuxer-max-bytes", "64MiB");
    mpv_set_option_string(m_mpv, "demuxer-max-back-bytes", "16MiB");
    mpv_set_option_string(m_mpv, "ytdl", "no");

    if (mpv_initialize(m_mpv) < 0) {
        qFatal("duotube: mpv_initialize failed");
        return;
    }

    mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "video-params/w", MPV_FORMAT_INT64);
    mpv_observe_property(m_mpv, 0, "video-params/h", MPV_FORMAT_INT64);

    mpv_set_wakeup_callback(m_mpv, &TubeVideoWidget::onWakeup, this);
}

TubeVideoWidget::~TubeVideoWidget() {
    if (m_mpvGl) {
        makeCurrent();
        mpv_render_context_set_update_callback(m_mpvGl, nullptr, nullptr);
        mpv_render_context_free(m_mpvGl);
        m_mpvGl = nullptr;
        doneCurrent();
    }
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

void *TubeVideoWidget::getProcAddress(void *ctx, const char *name) {
    Q_UNUSED(ctx);
    auto *glCtx = QOpenGLContext::currentContext();
    if (!glCtx)
        return nullptr;
    return reinterpret_cast<void *>(glCtx->getProcAddress(QByteArray(name)));
}

void TubeVideoWidget::onWakeup(void *ctx) {
    auto *self = static_cast<TubeVideoWidget *>(ctx);
    QMetaObject::invokeMethod(self, "onMpvEvents", Qt::QueuedConnection);
}

void TubeVideoWidget::onRenderUpdate(void *ctx) {
    auto *self = static_cast<TubeVideoWidget *>(ctx);
    QMetaObject::invokeMethod(self, "onMpvFrameReady", Qt::QueuedConnection);
}

void TubeVideoWidget::initializeGL() {
    if (m_mpvGl || !m_mpv)
        return;

    mpv_opengl_init_params glInit{&TubeVideoWidget::getProcAddress, this};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    const int rc = mpv_render_context_create(&m_mpvGl, m_mpv, params);
    if (rc < 0) {
        Q_EMIT playbackError(QStringLiteral("libmpv OpenGL init failed: %1")
                                   .arg(QString::fromUtf8(mpv_error_string(rc))));
        return;
    }
    mpv_render_context_set_update_callback(m_mpvGl, &TubeVideoWidget::onRenderUpdate, this);
    if (m_hasPendingLoad && !m_pendingVideoUrl.isEmpty()) {
        const QString v = m_pendingVideoUrl;
        const QString a = m_pendingAudioUrl;
        const double st = m_pendingStartSec;
        m_hasPendingLoad = false;
        m_pendingVideoUrl.clear();
        loadMedia(v, a, st);
    }
}

void TubeVideoWidget::paintGL() {
    if (!m_mpvGl)
        return;

    const qreal dpr = devicePixelRatioF();
    const int pw = std::max(1, static_cast<int>(std::lround(width() * dpr)));
    const int ph = std::max(1, static_cast<int>(std::lround(height() * dpr)));

    mpv_opengl_fbo fbo{static_cast<int>(defaultFramebufferObject()), pw, ph, 0};
    int flipY = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    mpv_render_context_render(m_mpvGl, params);
}

void TubeVideoWidget::onMpvFrameReady() {
    if (m_mpvGl && isVisible())
        update();
}

void TubeVideoWidget::loadMedia(const QString &videoUrl, const QString &separateAudioUrl, double startSeconds) {
    if (!m_mpv || videoUrl.isEmpty())
        return;

    m_pendingAudioUrl = separateAudioUrl.trimmed();
    m_position = startSeconds;
    m_duration = 0.0;
    m_paused = false;
    m_videoWidth = 0;
    m_videoHeight = 0;

    if (!m_mpvGl) {
        m_pendingVideoUrl = videoUrl;
        m_pendingStartSec = startSeconds;
        m_hasPendingLoad = true;
        update();
        return;
    }
    m_hasPendingLoad = false;
    m_pendingVideoUrl.clear();

    if (startSeconds > 0.5) {
        const QByteArray startOpt = QByteArray::number(startSeconds, 'f', 2);
        mpv_set_option_string(m_mpv, "start", startOpt.constData());
    } else {
        mpv_set_option_string(m_mpv, "start", "none");
    }

    int flag = 0;
    mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);

    const QByteArray utf8Url = videoUrl.toUtf8();
    const char *cmd[] = {"loadfile", utf8Url.constData(), "replace", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::stop() {
    if (!m_mpv)
        return;
    m_hasPendingLoad = false;
    m_pendingVideoUrl.clear();
    m_pendingAudioUrl.clear();
    m_position = 0.0;
    m_duration = 0.0;
    m_paused = false;
    m_videoWidth = 0;
    m_videoHeight = 0;
    const char *cmd[] = {"stop", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::setPaused(bool paused) {
    if (!m_mpv)
        return;
    int flag = paused ? 1 : 0;
    mpv_set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
}

void TubeVideoWidget::togglePause() {
    if (!m_mpv)
        return;
    const char *cmd[] = {"cycle", "pause", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::seekAbsolute(double seconds) {
    if (!m_mpv)
        return;
    const QByteArray pos = QByteArray::number(std::max(0.0, seconds), 'f', 2);
    const char *cmd[] = {"seek", pos.constData(), "absolute", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::seekRelative(double deltaSeconds) {
    if (!m_mpv)
        return;
    const QByteArray delta = QByteArray::number(deltaSeconds, 'f', 1);
    const char *cmd[] = {"seek", delta.constData(), "relative", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::setVolume(int volumePercent) {
    m_volume = std::clamp(volumePercent, 0, 100);
    if (!m_mpv)
        return;
    double val = static_cast<double>(m_volume);
    mpv_set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &val);
}

void TubeVideoWidget::setSpeed(double speed) {
    m_speed = std::clamp(speed, 0.25, 4.0);
    if (!m_mpv)
        return;
    mpv_set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &m_speed);
}

void TubeVideoWidget::setHwdec(const QString &mode) {
    m_hwdecMode = mode;
    if (!m_mpv)
        return;
    const QByteArray hw = mode.toUtf8();
    mpv_set_property_string(m_mpv, "hwdec", hw.constData());
}

void TubeVideoWidget::onMpvEvents() {
    while (m_mpv) {
        mpv_event *ev = mpv_wait_event(m_mpv, 0);
        if (!ev || ev->event_id == MPV_EVENT_NONE)
            break;

        switch (ev->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *prop = static_cast<mpv_event_property *>(ev->data);
            handlePropertyChange(prop->name, prop->format, prop->data);
            break;
        }
        case MPV_EVENT_FILE_LOADED: {
            if (!m_pendingAudioUrl.isEmpty()) {
                const QByteArray aBytes = m_pendingAudioUrl.toUtf8();
                const char *cmd[] = {"audio-add", aBytes.constData(), "select", nullptr};
                mpv_command_async(m_mpv, 0, cmd);
                m_pendingAudioUrl.clear();
            }
            break;
        }
        case MPV_EVENT_END_FILE: {
            auto *eef = static_cast<mpv_event_end_file *>(ev->data);
            if (eef && eef->reason == MPV_END_FILE_REASON_ERROR) {
                Q_EMIT playbackError(QStringLiteral("Video playback failed: %1")
                                           .arg(QString::fromUtf8(mpv_error_string(eef->error))));
            } else if (eef && eef->reason == MPV_END_FILE_REASON_EOF) {
                Q_EMIT playbackEnded();
            }
            break;
        }
        default:
            break;
        }
    }
}

void TubeVideoWidget::handlePropertyChange(const char *name, int format, void *data) {
    if (!name || !data)
        return;

    if (std::strcmp(name, "time-pos") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_position = *static_cast<double *>(data);
        Q_EMIT positionChanged(m_position);
    } else if (std::strcmp(name, "duration") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_duration = *static_cast<double *>(data);
        Q_EMIT durationChanged(m_duration);
    } else if (std::strcmp(name, "pause") == 0 && format == MPV_FORMAT_FLAG) {
        m_paused = (*static_cast<int *>(data) != 0);
        Q_EMIT pauseChanged(m_paused);
    } else if (std::strcmp(name, "speed") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_speed = *static_cast<double *>(data);
        Q_EMIT speedChanged(m_speed);
    } else if (std::strcmp(name, "video-params/w") == 0 && format == MPV_FORMAT_INT64) {
        m_videoWidth = static_cast<int>(*static_cast<int64_t *>(data));
        Q_EMIT videoSizeChanged(m_videoWidth, m_videoHeight);
    } else if (std::strcmp(name, "video-params/h") == 0 && format == MPV_FORMAT_INT64) {
        m_videoHeight = static_cast<int>(*static_cast<int64_t *>(data));
        Q_EMIT videoSizeChanged(m_videoWidth, m_videoHeight);
    }
}

} // namespace duotube
