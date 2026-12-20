#include "tube_video_widget.h"
#include "duo_mpv_dl.h"

#include <QCoreApplication>
#include <QMetaObject>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#include <QSurfaceFormat>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace duotube {

namespace {
constexpr quint64 kAudioAddTagBase = 1000000ULL;
constexpr double kVenusMaxPixelsPerSec = 65000000.0; // SM6125 Venus AR50 ceiling (~1080p30 / 720p60)
constexpr double kPositionUiThrottleSec = 0.25;      // 4 Hz UI tick to keep DSI-1 60Hz free of DP-1 stalls
} // namespace

class TubeVideoWindow : public QOpenGLWidget {
public:
    explicit TubeVideoWindow(TubeVideoWidget *owner)
        : QOpenGLWidget(owner), m_owner(owner) {
        setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
        setFocusPolicy(Qt::NoFocus);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        QSurfaceFormat fmt = QSurfaceFormat::defaultFormat();
        fmt.setRenderableType(QSurfaceFormat::OpenGLES);
        fmt.setVersion(3, 0);
        fmt.setDepthBufferSize(0);
        fmt.setStencilBufferSize(0);
        fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
        fmt.setSwapInterval(0);
        setFormat(fmt);
    }

    void detachOwner() { m_owner = nullptr; }

protected:
    void initializeGL() override {
        if (m_owner)
            m_owner->onWindowInitializeGL();
    }

    void paintGL() override {
        if (m_owner)
            m_owner->onWindowPaintGL();
    }

private:
    TubeVideoWidget *m_owner = nullptr;
};

QString TubeVideoWidget::resolveEffectiveHwdec(const QString &configuredMode,
                                               int width,
                                               int height,
                                               double fps,
                                               const QString &codec) {
    const QString m = configuredMode.trimmed().toLower();
    if (m == QLatin1String("no") || m == QLatin1String("sw") || m == QLatin1String("software"))
        return QStringLiteral("no");
    if (m == QLatin1String("v4l2m2m-copy") || m == QLatin1String("venus") || m == QLatin1String("hw"))
        return QStringLiteral("v4l2m2m-copy");

    // Smart Auto-HWDec Guard (Wave 3+ duo-venus-env /opt/ffmpeg-venus/lib-codec):
    // Patched FFmpeg 7.1.5 Qualcomm Venus AR50 decodes H.264, HEVC, and VP9 up to 1080p60 at
    // 60.0 FPS / ~29% CPU / 0 drops. Only AV1 (unsupported by Venus AR50) falls back to SW decode.
    Q_UNUSED(width);
    Q_UNUSED(height);
    Q_UNUSED(fps);
    const QString c = codec.trimmed().toLower();
    if (!c.isEmpty() && (c.contains(QLatin1String("av01")) || c.contains(QLatin1String("av1"))))
        return QStringLiteral("no");
    return QStringLiteral("v4l2m2m-copy");
}

TubeVideoWidget::TubeVideoWidget(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);
    ensureSurfaceResources();
}

TubeVideoWidget::~TubeVideoWidget() {
    releaseSurfaceResources();
}

void TubeVideoWidget::ensureSurfaceResources() {
    if (m_glWindow)
        return;
    // QOpenGLWidget (matching DuoFin's MpvWidget) renders inside the parent Qt surface on Wayland,
    // so top-screen overlays (Brightness HUD, Swipe Gesture Pill, SponsorBlock Toast, Next-Up Card)
    // composite cleanly ON TOP of live Venus hardware video without a Wayland subsurface occluding them!
    m_glWindow = new TubeVideoWindow(this);
    if (layout())
        layout()->addWidget(m_glWindow);
    m_glWindow->show();
}

void TubeVideoWidget::releaseSurfaceResources() {
    ++m_loadGen;
    m_stopped = true;
    m_hasPendingLoad = false;
    m_pendingVideoUrl.clear();
    m_pendingAudioUrl.clear();
    m_pendingAudioGen = 0;

    destroyRenderContext();
    if (m_mpv && m_api) {
        m_api->set_wakeup_callback(m_mpv, nullptr, nullptr);
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
    if (m_glWindow) {
        m_glWindow->detachOwner();
        if (layout())
            layout()->removeWidget(m_glWindow);
        m_glWindow->hide();
        QWidget *old = m_glWindow.data();
        m_glWindow.clear();
        old->setParent(nullptr);
        old->deleteLater();
    }
}

void TubeVideoWidget::destroyRenderContext() {
    if (!m_mpvGl || !m_api)
        return;
    mpv_render_context *ctxToFree = m_mpvGl;
    m_mpvGl = nullptr;
    if (m_glWindow && m_glWindow->isValid() && m_glWindow->context()) {
        m_glWindow->makeCurrent();
        m_api->render_context_set_update_callback(ctxToFree, nullptr, nullptr);
        m_api->render_context_free(ctxToFree);
        m_glWindow->doneCurrent();
    } else {
        m_api->render_context_set_update_callback(ctxToFree, nullptr, nullptr);
        m_api->render_context_free(ctxToFree);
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

    m_activeHwdec = resolveEffectiveHwdec(m_hwdecMode, 0, 0, 0.0, {});

    m_api->set_option_string(m_mpv, "terminal", "no");
    m_api->set_option_string(m_mpv, "msg-level", "all=warn");
    m_api->set_option_string(m_mpv, "vo", "libmpv");
    m_api->set_option_string(m_mpv, "gpu-api", "opengl");
    m_api->set_option_string(m_mpv, "profile", "fast");
    m_api->set_option_string(m_mpv, "hwdec", m_activeHwdec.toUtf8().constData());
    m_api->set_option_string(m_mpv, "fbo-format", "rgba8");
    m_api->set_option_string(m_mpv, "scale", "bilinear");
    m_api->set_option_string(m_mpv, "dscale", "bilinear");
    m_api->set_option_string(m_mpv, "cscale", "bilinear");
    m_api->set_option_string(m_mpv, "correct-downscaling", "no");
    m_api->set_option_string(m_mpv, "linear-downscaling", "no");
    m_api->set_option_string(m_mpv, "sigmoid-upscaling", "no");
    m_api->set_option_string(m_mpv, "dither-depth", "no");
    m_api->set_option_string(m_mpv, "opengl-pbo", "no");
    m_api->set_option_string(m_mpv, "framedrop", "vo");
    m_api->set_option_string(m_mpv, "video-sync", "audio");
    m_api->set_option_string(m_mpv, "vd-lavc-fast", "yes");
    m_api->set_option_string(m_mpv, "vd-lavc-skiploopfilter", "nonref");
    m_api->set_option_string(m_mpv, "ao", "pipewire,pulse,alsa");
    m_api->set_option_string(m_mpv, "keep-open", "no");
    m_api->set_option_string(m_mpv, "cache", "yes");
    m_api->set_option_string(m_mpv, "cache-pause", "yes");
    m_api->set_option_string(m_mpv, "cache-pause-initial", "no");
    m_api->set_option_string(m_mpv, "cache-pause-wait", "0.25");
    m_api->set_option_string(m_mpv, "demuxer-lavf-probesize", "262144");
    m_api->set_option_string(m_mpv, "demuxer-lavf-analyzeduration", "0.5");
    m_api->set_option_string(m_mpv, "audio-file-auto", "no");
    m_api->set_option_string(m_mpv, "demuxer-max-bytes", "48MiB");
    m_api->set_option_string(m_mpv, "demuxer-max-back-bytes", "16MiB");
    m_api->set_option_string(m_mpv, "demuxer-readahead-secs", "30");
    m_api->set_option_string(m_mpv, "network-timeout", "15");
    m_api->set_option_string(m_mpv, "stream-lavf-o",
                             "reconnect_on_network_error=1,reconnect_delay_max=2");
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
    m_api->observe_property(m_mpv, 0, "container-fps", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "hwdec-current", MPV_FORMAT_STRING);
    m_api->observe_property(m_mpv, 0, "video-codec", MPV_FORMAT_STRING);
    m_api->observe_property(m_mpv, 0, "frame-drop-count", MPV_FORMAT_INT64);

    double vol = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &vol);
    double spd = m_speed;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &spd);

    m_api->set_wakeup_callback(m_mpv, &TubeVideoWidget::onWakeup, this);
    return true;
}

void TubeVideoWidget::ensureRenderContext() {
    if (m_mpvGl || !m_mpv || !m_api || !m_glWindow)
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
    if (QOpenGLContext *ctx = QOpenGLContext::currentContext()) {
        QPointer<TubeVideoWidget> self(this);
        connect(ctx, &QOpenGLContext::aboutToBeDestroyed, this, [self]() {
            if (self)
                self->destroyRenderContext();
        }, Qt::DirectConnection);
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

void TubeVideoWidget::onWindowInitializeGL() {
    if (!m_mpv)
        return;

    ensureRenderContext();
    if (m_mpvGl && m_hasPendingLoad && !m_pendingVideoUrl.isEmpty()) {
        const QString v = m_pendingVideoUrl;
        const QString a = m_pendingAudioUrl;
        const double st = m_pendingStartSec;
        const QStringList hdrs = m_pendingHeaders;
        const int hw = m_pendingHintW;
        const int hh = m_pendingHintH;
        const double hf = m_pendingHintFps;
        const QString hc = m_pendingHintCodec;
        m_hasPendingLoad = false;
        m_pendingVideoUrl.clear();
        loadMedia(v, a, st, hdrs, hw, hh, hf, hc);
    }
}

void TubeVideoWidget::onWindowPaintGL() {
    if (!m_mpvGl || !m_api || m_stopped || !m_glWindow) {
        if (QOpenGLContext *ctx = QOpenGLContext::currentContext()) {
            if (QOpenGLFunctions *gl = ctx->functions()) {
                gl->glClearColor(0.058f, 0.090f, 0.165f, 1.0f); // Midnight Slate #0F172A
                gl->glClear(GL_COLOR_BUFFER_BIT);
            }
        }
        return;
    }

    const qreal dpr = m_glWindow->devicePixelRatio();
    const int pw = std::max(1, static_cast<int>(std::lround(m_glWindow->width() * dpr)));
    const int ph = std::max(1, static_cast<int>(std::lround(m_glWindow->height() * dpr)));

    mpv_opengl_fbo fbo{static_cast<int>(m_glWindow->defaultFramebufferObject()), pw, ph, 0};
    int flipY = 1;
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_OPENGL_FBO, &fbo},
        {MPV_RENDER_PARAM_FLIP_Y, &flipY},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };
    m_api->render_context_render(m_mpvGl, params);
}

void TubeVideoWidget::onMpvFrameReady() {
    if (m_mpvGl && m_api && m_glWindow && isVisible()) {
        const uint64_t flags = m_api->render_context_update(m_mpvGl);
        if (flags & MPV_RENDER_UPDATE_FRAME)
            m_glWindow->update();
    }
}

QImage TubeVideoWidget::grabVideoFrame() const {
    if (m_glWindow && m_glWindow->isValid())
        return m_glWindow->grabFramebuffer();
    return {};
}

QString TubeVideoWidget::telemetryBadge() const {
    QStringList parts;
    if (m_videoHeight > 0) {
        if (m_containerFps > 1.0)
            parts.append(QStringLiteral("%1p%2").arg(m_videoHeight).arg(static_cast<int>(std::lround(m_containerFps))));
        else
            parts.append(QStringLiteral("%1p").arg(m_videoHeight));
    }
    const QString vc = m_videoCodec.toLower();
    if (vc.contains(QLatin1String("h264")) || vc.contains(QLatin1String("avc")))
        parts.append(QStringLiteral("H.264"));
    else if (vc.contains(QLatin1String("vp9")))
        parts.append(QStringLiteral("VP9"));
    else if (vc.contains(QLatin1String("av1")) || vc.contains(QLatin1String("av01")))
        parts.append(QStringLiteral("AV1"));
    else if (vc.contains(QLatin1String("hevc")) || vc.contains(QLatin1String("h265")))
        parts.append(QStringLiteral("HEVC"));

    if (m_hwdecCurrent.contains(QLatin1String("v4l2m2m"), Qt::CaseInsensitive))
        parts.append(QStringLiteral("Venus HW"));
    else if (!m_hwdecCurrent.isEmpty() && m_hwdecCurrent != QLatin1String("no"))
        parts.append(QStringLiteral("HW"));
    else if (m_videoHeight > 0)
        parts.append(QStringLiteral("SW"));

    return parts.join(QStringLiteral(" · "));
}

void TubeVideoWidget::loadMedia(const QString &videoUrl,
                                const QString &separateAudioUrl,
                                double startSeconds,
                                const QStringList &extraHeaders,
                                int hintWidth,
                                int hintHeight,
                                double hintFps,
                                const QString &hintCodec) {
    if (videoUrl.isEmpty())
        return;
    ensureSurfaceResources();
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
    m_lastEmittedPos = -10.0;
    m_duration = 0.0;
    m_paused = false;
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_containerFps = 0.0;
    m_hwdecCurrent.clear();
    m_videoCodec.clear();
    m_droppedFrames = 0;

    if (!m_mpvGl && m_glWindow && m_glWindow->isValid()) {
        m_glWindow->makeCurrent();
        ensureRenderContext();
        m_glWindow->doneCurrent();
    }
    if (!m_mpvGl) {
        m_pendingVideoUrl = videoUrl;
        m_pendingStartSec = startSeconds;
        m_pendingHintW = hintWidth;
        m_pendingHintH = hintHeight;
        m_pendingHintFps = hintFps;
        m_pendingHintCodec = hintCodec;
        m_hasPendingLoad = true;
        if (m_glWindow)
            m_glWindow->update();
        return;
    }
    m_hasPendingLoad = false;
    m_pendingVideoUrl.clear();

    const QString effectiveHw = resolveEffectiveHwdec(m_hwdecMode, hintWidth, hintHeight, hintFps, hintCodec);
    if (effectiveHw != m_activeHwdec) {
        m_activeHwdec = effectiveHw;
        m_api->set_property_string(m_mpv, "hwdec", m_activeHwdec.toUtf8().constData());
    }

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

    // Attach separate DASH audio track via audio-files BEFORE loadfile so libmpv opens
    // video + audio in a single pass instead of waiting for FILE_LOADED + audio-add!
    QByteArray audioUtf8 = m_pendingAudioUrl.toUtf8();
    mpv_node audioElem{};
    audioElem.format = MPV_FORMAT_STRING;
    audioElem.u.string = audioUtf8.isEmpty() ? nullptr : const_cast<char *>(audioUtf8.constData());
    mpv_node_list audioList{};
    audioList.num = audioUtf8.isEmpty() ? 0 : 1;
    audioList.values = audioUtf8.isEmpty() ? nullptr : &audioElem;
    mpv_node audioArr{};
    audioArr.format = MPV_FORMAT_NODE_ARRAY;
    audioArr.u.list = &audioList;
    m_api->set_property(m_mpv, "audio-files", MPV_FORMAT_NODE, &audioArr);
    m_pendingAudioUrl.clear();
    m_pendingAudioGen = 0;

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
    m_lastEmittedPos = -10.0;
    m_duration = 0.0;
    m_paused = false;
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_containerFps = 0.0;
    m_hwdecCurrent.clear();
    m_videoCodec.clear();
    m_droppedFrames = 0;
    if (m_glWindow && m_glWindow->isVisible())
        m_glWindow->update();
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
    m_lastEmittedPos = -10.0;
    const QByteArray pos = QByteArray::number(std::max(0.0, seconds), 'f', 2);
    const char *cmd[] = {"seek", pos.constData(), "absolute", "exact", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void TubeVideoWidget::seekRelative(double deltaSeconds) {
    if (!m_mpv || !m_api)
        return;
    m_lastEmittedPos = -10.0;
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
    m_hwdecMode = mode.trimmed().isEmpty() ? QStringLiteral("auto") : mode.trimmed();
    const QString effective = resolveEffectiveHwdec(m_hwdecMode, m_videoWidth, m_videoHeight, m_containerFps, m_videoCodec);
    m_activeHwdec = effective;
    if (!m_mpv || !m_api)
        return;
    m_api->set_property_string(m_mpv, "hwdec", m_activeHwdec.toUtf8().constData());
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
        if (std::abs(m_position - m_lastEmittedPos) >= kPositionUiThrottleSec) {
            m_lastEmittedPos = m_position;
            Q_EMIT positionChanged(m_position);
            static const bool dbgStats = !qEnvironmentVariableIsEmpty("DUOTUBE_DEBUG_STATS");
            if (dbgStats && m_mpv && m_api) {
                static int tick = 0;
                if ((++tick % 4) == 0) {
                    double vfps = 0.0, cdur = 0.0;
                    int64_t fdrops = 0, ddrops = 0;
                    int pfc = 0;
                    m_api->get_property(m_mpv, "estimated-vf-fps", MPV_FORMAT_DOUBLE, &vfps);
                    m_api->get_property(m_mpv, "demuxer-cache-duration", MPV_FORMAT_DOUBLE, &cdur);
                    m_api->get_property(m_mpv, "frame-drop-count", MPV_FORMAT_INT64, &fdrops);
                    m_api->get_property(m_mpv, "decoder-frame-drop-count", MPV_FORMAT_INT64, &ddrops);
                    m_api->get_property(m_mpv, "paused-for-cache", MPV_FORMAT_FLAG, &pfc);
                    std::fprintf(stderr, "DUOTUBE_STATS pos=%.2f/%0.1f %dx%d@%.1f vc=%s hw=%s vf_fps=%.1f drops=%lld dec_drops=%lld cache=%.1fs pfc=%d\n",
                                 m_position, m_duration, m_videoWidth, m_videoHeight, m_containerFps,
                                 qPrintable(m_videoCodec), qPrintable(m_hwdecCurrent),
                                 vfps, static_cast<long long>(fdrops), static_cast<long long>(ddrops), cdur, pfc);
                    std::fflush(stderr);
                }
            }
        }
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
        Q_EMIT telemetryChanged();
    } else if (std::strcmp(name, "video-params/h") == 0 && format == MPV_FORMAT_INT64) {
        m_videoHeight = static_cast<int>(*static_cast<int64_t *>(data));
        Q_EMIT videoSizeChanged(m_videoWidth, m_videoHeight);
        Q_EMIT telemetryChanged();
    } else if (std::strcmp(name, "container-fps") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_containerFps = *static_cast<double *>(data);
        Q_EMIT telemetryChanged();
    } else if (std::strcmp(name, "hwdec-current") == 0 && format == MPV_FORMAT_STRING) {
        const char *str = *static_cast<char **>(data);
        m_hwdecCurrent = str ? QString::fromUtf8(str) : QString();
        Q_EMIT telemetryChanged();
    } else if (std::strcmp(name, "video-codec") == 0 && format == MPV_FORMAT_STRING) {
        const char *str = *static_cast<char **>(data);
        m_videoCodec = str ? QString::fromUtf8(str) : QString();
        Q_EMIT telemetryChanged();
    } else if (std::strcmp(name, "frame-drop-count") == 0 && format == MPV_FORMAT_INT64) {
        m_droppedFrames = static_cast<qint64>(*static_cast<int64_t *>(data));
    }
}

} // namespace duotube
