#include "tube_video_widget.h"
#include "duo_mpv_dl.h"

#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFunctions>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace duotube {

namespace {
constexpr quint64 kAudioAddTagBase = 1000000ULL;
}

TubeVideoWidget::TubeVideoWidget(QWidget *parent) : QOpenGLWidget(parent) {
    // Defer dlopen("libmpv.so.2") + mpv_initialize() until first loadMedia() so
    // DuoTube launches instantly without loading FFmpeg/mpv before first paint.
}

TubeVideoWidget::~TubeVideoWidget() {
    if (m_mpvGl && m_api) {
        makeCurrent();
        m_api->render_context_set_update_callback(m_mpvGl, nullptr, nullptr);
        m_api->render_context_free(m_mpvGl);
        m_mpvGl = nullptr;
        doneCurrent();
    }
    if (m_mpv && m_api) {
        m_api->set_wakeup_callback(m_mpv, nullptr, nullptr);
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

bool TubeVideoWidget::ensureMpvInitialized() {
    if (m_mpv && m_api)
        return true;

    m_api = duoshared::mpvApi();
    if (!m_api)
        return false;

    m_mpv = m_api->create();
    if (!m_mpv)
        return false;

    m_api->set_option_string(m_mpv, "terminal", "yes");
    m_api->set_option_string(m_mpv, "msg-level", "all=warn");
    m_api->set_option_string(m_mpv, "vo", "libmpv");
    m_api->set_option_string(m_mpv, "gpu-api", "opengl");
    const QByteArray hw = m_hwdecMode.toUtf8();
    m_api->set_option_string(m_mpv, "hwdec", hw.isEmpty() ? "no" : hw.constData());
    m_api->set_option_string(m_mpv, "fbo-format", "rgba8");
    m_api->set_option_string(m_mpv, "ao", "pipewire,pulse,alsa");
    m_api->set_option_string(m_mpv, "keep-open", "no");
    m_api->set_option_string(m_mpv, "cache", "yes");
    m_api->set_option_string(m_mpv, "demuxer-max-bytes", "64MiB");
    m_api->set_option_string(m_mpv, "demuxer-max-back-bytes", "16MiB");
    m_api->set_option_string(m_mpv, "ytdl", "no");

    if (m_api->initialize(m_mpv) < 0) {
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return false;
    }

    m_api->observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "video-params/w", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "video-params/h", MPV_FORMAT_INT64);

    double vol = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &vol);
    double spd = m_speed;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &spd);

    m_api->set_wakeup_callback(m_mpv, &TubeVideoWidget::onWakeup, this);
    return true;
}

void TubeVideoWidget::ensureRenderContext() {
    if (m_mpvGl || !m_mpv || !m_api)
        return;

    mpv_opengl_init_params glInit{&TubeVideoWidget::getProcAddress, this};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    const int rc = m_api->render_context_create(&m_mpvGl, m_mpv, params);
    if (rc < 0) {
        Q_EMIT playbackError(QStringLiteral("libmpv OpenGL init failed: %1")
                                   .arg(QString::fromUtf8(m_api->error_string(rc))));
        return;
    }
    m_api->render_context_set_update_callback(m_mpvGl, &TubeVideoWidget::onRenderUpdate, this);
    if (QOpenGLContext *ctx = context()) {
        connect(ctx, &QOpenGLContext::aboutToBeDestroyed, this, [this]() {
            if (m_mpvGl && m_api) {
                makeCurrent();
                m_api->render_context_set_update_callback(m_mpvGl, nullptr, nullptr);
                m_api->render_context_free(m_mpvGl);
                m_mpvGl = nullptr;
                doneCurrent();
            }
        });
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
    if (!m_mpv)
        return;

    ensureRenderContext();
    if (m_mpvGl && m_hasPendingLoad && !m_pendingVideoUrl.isEmpty()) {
        const QString v = m_pendingVideoUrl;
        const QString a = m_pendingAudioUrl;
        const double st = m_pendingStartSec;
        const QStringList hdrs = m_pendingHeaders;
        m_hasPendingLoad = false;
        m_pendingVideoUrl.clear();
        loadMedia(v, a, st, hdrs);
    }
}

void TubeVideoWidget::paintGL() {
    if (!m_mpvGl || !m_api || m_stopped) {
        if (QOpenGLContext *ctx = QOpenGLContext::currentContext()) {
            if (QOpenGLFunctions *gl = ctx->functions()) {
                gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
                gl->glClear(GL_COLOR_BUFFER_BIT);
            }
        }
        return;
    }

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
    m_api->render_context_render(m_mpvGl, params);
}

void TubeVideoWidget::onMpvFrameReady() {
    if (m_mpvGl && m_api && isVisible()) {
        const uint64_t flags = m_api->render_context_update(m_mpvGl);
        if (flags & MPV_RENDER_UPDATE_FRAME)
            update();
    }
}

void TubeVideoWidget::loadMedia(const QString &videoUrl,
                                const QString &separateAudioUrl,
                                double startSeconds,
                                const QStringList &extraHeaders) {
    if (videoUrl.isEmpty())
        return;
    if (!ensureMpvInitialized()) {
        Q_EMIT playbackError(QStringLiteral("libmpv video backend unavailable"));
        return;
    }

    ++m_loadGen;
    m_stopped = false;
    m_eofEmittedForCurrent = false;
    m_pendingAudioUrl = separateAudioUrl.trimmed();
    m_pendingAudioGen = m_pendingAudioUrl.isEmpty() ? 0 : m_loadGen;
    m_pendingHeaders = extraHeaders;
    m_position = startSeconds;
    m_duration = 0.0;
    m_paused = false;
    m_videoWidth = 0;
    m_videoHeight = 0;

    if (!m_mpvGl && isValid()) {
        makeCurrent();
        ensureRenderContext();
        doneCurrent();
    }
    if (!m_mpvGl) {
        m_pendingVideoUrl = videoUrl;
        m_pendingStartSec = startSeconds;
        m_hasPendingLoad = true;
        update();
        return;
    }
    m_hasPendingLoad = false;
    m_pendingVideoUrl.clear();

    QString userAgent;
    std::vector<QByteArray> headerUtf8;
    std::vector<mpv_node> headerNodes;
    for (const QString &raw : extraHeaders) {
        const int colon = raw.indexOf(QLatin1Char(':'));
        if (colon <= 0)
            continue;
        const QString k = raw.left(colon).trimmed();
        const QString v = raw.mid(colon + 1).trimmed();
        if (k.compare(QLatin1String("user-agent"), Qt::CaseInsensitive) == 0) {
            userAgent = v;
        } else {
            headerUtf8.push_back(QStringLiteral("%1: %2").arg(k, v).toUtf8());
        }
    }
    m_api->set_property_string(m_mpv, "user-agent", userAgent.isEmpty() ? "" : userAgent.toUtf8().constData());
    for (const QByteArray &hb : headerUtf8) {
        mpv_node n{};
        n.format = MPV_FORMAT_STRING;
        n.u.string = const_cast<char *>(hb.constData());
        headerNodes.push_back(n);
    }
    mpv_node_list nl{};
    nl.num = static_cast<int>(headerNodes.size());
    nl.values = headerNodes.empty() ? nullptr : headerNodes.data();
    mpv_node arrNode{};
    arrNode.format = MPV_FORMAT_NODE_ARRAY;
    arrNode.u.list = &nl;
    m_api->set_property(m_mpv, "http-header-fields", MPV_FORMAT_NODE, &arrNode);

    if (startSeconds > 0.05) {
        const QByteArray startOpt = QByteArray::number(startSeconds, 'f', 2);
        m_api->set_property_string(m_mpv, "start", startOpt.constData());
    } else {
        m_api->set_property_string(m_mpv, "start", "none");
    }

    m_api->set_property_string(m_mpv, "pause", "no");

    const QByteArray utf8Url = videoUrl.toUtf8();
    const char *cmd[] = {"loadfile", utf8Url.constData(), "replace", nullptr};
    m_api->command_async(m_mpv, m_loadGen, cmd);
}

void TubeVideoWidget::stop() {
    ++m_loadGen;
    m_stopped = true;
    m_eofEmittedForCurrent = false;
    m_hasPendingLoad = false;
    m_pendingVideoUrl.clear();
    m_pendingAudioUrl.clear();
    m_pendingAudioGen = 0;
    m_position = 0.0;
    m_duration = 0.0;
    m_paused = false;
    m_videoWidth = 0;
    m_videoHeight = 0;
    update();
    if (!m_mpv || !m_api)
        return;
    const char *cmd[] = {"stop", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::setPaused(bool paused) {
    if (!m_mpv || !m_api)
        return;
    int flag = paused ? 1 : 0;
    m_api->set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
}

void TubeVideoWidget::togglePause() {
    if (!m_mpv || !m_api)
        return;
    const char *cmd[] = {"cycle", "pause", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::seekAbsolute(double seconds) {
    if (!m_mpv || !m_api)
        return;
    const QByteArray pos = QByteArray::number(std::max(0.0, seconds), 'f', 2);
    const char *cmd[] = {"seek", pos.constData(), "absolute", "exact", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::seekRelative(double deltaSeconds) {
    if (!m_mpv || !m_api)
        return;
    const QByteArray delta = QByteArray::number(deltaSeconds, 'f', 1);
    const char *cmd[] = {"seek", delta.constData(), "relative", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::setVolume(int volumePercent) {
    m_volume = std::clamp(volumePercent, 0, 100);
    if (!m_mpv || !m_api)
        return;
    double val = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &val);
}

void TubeVideoWidget::setSpeed(double speed) {
    m_speed = std::clamp(speed, 0.25, 4.0);
    if (!m_mpv || !m_api)
        return;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &m_speed);
}

void TubeVideoWidget::setHwdec(const QString &mode) {
    m_hwdecMode = mode;
    if (!m_mpv || !m_api)
        return;
    const QByteArray hw = mode.toUtf8();
    m_api->set_property_string(m_mpv, "hwdec", hw.constData());
}

void TubeVideoWidget::onMpvEvents() {
    while (m_mpv && m_api) {
        mpv_event *ev = m_api->wait_event(m_mpv, 0);
        if (!ev || ev->event_id == MPV_EVENT_NONE)
            break;

        switch (ev->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            auto *prop = static_cast<mpv_event_property *>(ev->data);
            handlePropertyChange(prop->name, prop->format, prop->data);
            break;
        }
        case MPV_EVENT_FILE_LOADED: {
            if (m_pendingAudioGen == m_loadGen && !m_pendingAudioUrl.isEmpty()) {
                const QByteArray aBytes = m_pendingAudioUrl.toUtf8();
                const char *cmd[] = {"audio-add", aBytes.constData(), "select", nullptr};
                m_api->command_async(m_mpv, kAudioAddTagBase + m_loadGen, cmd);
                m_pendingAudioUrl.clear();
                m_pendingAudioGen = 0;
            }
            break;
        }
        case MPV_EVENT_COMMAND_REPLY: {
            if (ev->error < 0 && ev->reply_userdata >= kAudioAddTagBase &&
                (ev->reply_userdata - kAudioAddTagBase) == m_loadGen) {
                Q_EMIT playbackError(QStringLiteral("Audio track error: %1")
                                           .arg(QString::fromUtf8(m_api->error_string(ev->error))));
            }
            break;
        }
        case MPV_EVENT_END_FILE: {
            auto *eef = static_cast<mpv_event_end_file *>(ev->data);
            if (eef && eef->reason == MPV_END_FILE_REASON_ERROR) {
                Q_EMIT playbackError(QStringLiteral("Video playback failed: %1")
                                           .arg(QString::fromUtf8(m_api->error_string(eef->error))));
            } else if (eef && eef->reason == MPV_END_FILE_REASON_EOF) {
                if (!m_eofEmittedForCurrent) {
                    m_eofEmittedForCurrent = true;
                    Q_EMIT playbackEnded();
                }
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
    } else if (std::strcmp(name, "eof-reached") == 0 && format == MPV_FORMAT_FLAG) {
        const bool eof = (*static_cast<int *>(data) != 0);
        if (eof && !m_eofEmittedForCurrent) {
            m_eofEmittedForCurrent = true;
            Q_EMIT playbackEnded();
        }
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
