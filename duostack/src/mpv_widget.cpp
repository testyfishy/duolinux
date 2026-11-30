#include "mpv_widget.h"
#include "duo_mpv_dl.h"

#include <QMetaObject>
#include <QOpenGLContext>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace duofin {

namespace {

QString nodeMapString(const mpv_node_list *list, const char *key) {
    if (!list)
        return {};
    for (int i = 0; i < list->num; ++i) {
        if (list->keys[i] && std::strcmp(list->keys[i], key) == 0 &&
            list->values[i].format == MPV_FORMAT_STRING && list->values[i].u.string) {
            return QString::fromUtf8(list->values[i].u.string);
        }
    }
    return {};
}

int nodeMapInt(const mpv_node_list *list, const char *key, int fallback = 0) {
    if (!list)
        return fallback;
    for (int i = 0; i < list->num; ++i) {
        if (list->keys[i] && std::strcmp(list->keys[i], key) == 0 &&
            list->values[i].format == MPV_FORMAT_INT64) {
            return static_cast<int>(list->values[i].u.int64);
        }
    }
    return fallback;
}

double nodeMapDouble(const mpv_node_list *list, const char *key, double fallback = 0.0) {
    if (!list)
        return fallback;
    for (int i = 0; i < list->num; ++i) {
        if (list->keys[i] && std::strcmp(list->keys[i], key) == 0) {
            if (list->values[i].format == MPV_FORMAT_DOUBLE)
                return list->values[i].u.double_;
            if (list->values[i].format == MPV_FORMAT_INT64)
                return static_cast<double>(list->values[i].u.int64);
        }
    }
    return fallback;
}

bool nodeMapBool(const mpv_node_list *list, const char *key, bool fallback = false) {
    if (!list)
        return fallback;
    for (int i = 0; i < list->num; ++i) {
        if (list->keys[i] && std::strcmp(list->keys[i], key) == 0 &&
            list->values[i].format == MPV_FORMAT_FLAG) {
            return list->values[i].u.flag != 0;
        }
    }
    return fallback;
}

} // namespace

MpvWidget::MpvWidget(QWidget *parent) : QOpenGLWidget(parent) {
    // Defer dlopen("libmpv.so.2") + mpv_initialize() until first loadMedia() so
    // DuoFin launches without loading ~255 FFmpeg/media libraries before first paint.
}

MpvWidget::~MpvWidget() {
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

bool MpvWidget::ensureMpvInitialized() {
    if (m_mpv && m_api)
        return true;

    m_api = duoshared::mpvApi();
    if (!m_api) {
        qWarning("duofin: libmpv.so.2 unavailable");
        Q_EMIT playbackError(QStringLiteral("libmpv.so.2 unavailable"));
        return false;
    }

    m_mpv = m_api->create();
    if (!m_mpv) {
        qWarning("duofin: failed to create mpv handle");
        Q_EMIT playbackError(QStringLiteral("Failed to create libmpv handle"));
        return false;
    }

    m_api->set_option_string(m_mpv, "terminal", "yes");
    m_api->set_option_string(m_mpv, "msg-level", "all=warn,vo/libmpv=info,vd=info");
    m_api->set_option_string(m_mpv, "vo", "libmpv");
    m_api->set_option_string(m_mpv, "gpu-api", "opengl");
    const QByteArray hw = m_hwdecMode.toUtf8();
    m_api->set_option_string(m_mpv, "hwdec", hw.isEmpty() ? "no" : hw.constData());
    m_api->set_option_string(m_mpv, "ao", "pipewire,pulse,alsa");
    m_api->set_option_string(m_mpv, "keep-open", "yes");
    m_api->set_option_string(m_mpv, "cache", "yes");
    m_api->set_option_string(m_mpv, "demuxer-max-bytes", "64MiB");
    m_api->set_option_string(m_mpv, "demuxer-max-back-bytes", "16MiB");
    m_api->set_option_string(m_mpv, "network-timeout", "15");
    m_api->set_option_string(m_mpv, "ytdl", "no");

    if (m_api->initialize(m_mpv) < 0) {
        qWarning("duofin: mpv_initialize failed");
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
        Q_EMIT playbackError(QStringLiteral("libmpv initialization failed"));
        return false;
    }

    m_api->observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "core-idle", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "cache-buffering-state", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "aid", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "sid", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "sub-delay", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "audio-delay", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "sub-scale", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "video-codec", MPV_FORMAT_STRING);
    m_api->observe_property(m_mpv, 0, "hwdec-current", MPV_FORMAT_STRING);
    m_api->observe_property(m_mpv, 0, "video-params/w", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "video-params/h", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "track-list", MPV_FORMAT_NODE);
    m_api->observe_property(m_mpv, 0, "chapter-list", MPV_FORMAT_NODE);

    // Replay any settings configured before lazy initialization
    double vol = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &vol);
    double spd = m_speed;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &spd);
    double sc = m_subScale;
    m_api->set_property_async(m_mpv, 0, "sub-scale", MPV_FORMAT_DOUBLE, &sc);
    m_api->set_property_string(m_mpv, "vid", m_audioOnly ? "no" : "auto");
    m_api->set_property_string(m_mpv, "audio-display", m_audioOnly ? "no" : "embedded-first");
    applyAspectModeLocked();
    applyHttpAuthHeaderLocked();

    m_api->set_wakeup_callback(m_mpv, &MpvWidget::onWakeup, this);
    return true;
}

void MpvWidget::ensureRenderContext() {
    if (m_mpvGl || !m_mpv || !m_api)
        return;

    mpv_opengl_init_params glInit{&MpvWidget::getProcAddress, this};
    mpv_render_param params[] = {
        {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
        {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &glInit},
        {MPV_RENDER_PARAM_INVALID, nullptr},
    };

    const int rc = m_api->render_context_create(&m_mpvGl, m_mpv, params);
    if (rc < 0) {
        qWarning("duofin: mpv_render_context_create failed: %s", m_api->error_string(rc));
        Q_EMIT playbackError(QStringLiteral("libmpv OpenGL init failed: %1")
                                   .arg(QString::fromUtf8(m_api->error_string(rc))));
        return;
    }
    m_api->render_context_set_update_callback(m_mpvGl, &MpvWidget::onRenderUpdate, this);
    if (auto *ctx = QOpenGLContext::currentContext()) {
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

void *MpvWidget::getProcAddress(void *ctx, const char *name) {
    Q_UNUSED(ctx);
    auto *glCtx = QOpenGLContext::currentContext();
    if (!glCtx)
        return nullptr;
    return reinterpret_cast<void *>(glCtx->getProcAddress(QByteArray(name)));
}

void MpvWidget::onWakeup(void *ctx) {
    auto *self = static_cast<MpvWidget *>(ctx);
    QMetaObject::invokeMethod(self, "onMpvEvents", Qt::QueuedConnection);
}

void MpvWidget::onRenderUpdate(void *ctx) {
    auto *self = static_cast<MpvWidget *>(ctx);
    QMetaObject::invokeMethod(self, "onMpvFrameReady", Qt::QueuedConnection);
}

void MpvWidget::initializeGL() {
    if (!m_mpv)
        return;
    ensureRenderContext();
}

void MpvWidget::paintGL() {
    if (!m_mpvGl || !m_api)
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
    m_api->render_context_render(m_mpvGl, params);
}

void MpvWidget::onMpvFrameReady() {
    if (!m_mpvGl || !m_api)
        return;
    const uint64_t flags = m_api->render_context_update(m_mpvGl);
    if ((flags & MPV_RENDER_UPDATE_FRAME) && isVisible())
        update();
}

void MpvWidget::loadMedia(const QString &url, double startSeconds, const QStringList &externalSubtitleUrls) {
    QVector<StreamTrack> subs;
    subs.reserve(externalSubtitleUrls.size());
    for (int i = 0; i < externalSubtitleUrls.size(); ++i) {
        StreamTrack st;
        st.isExternal = true;
        st.deliveryUrl = externalSubtitleUrls[i];
        st.title = QStringLiteral("External %1").arg(i + 1);
        subs.append(st);
    }
    loadMedia(url, startSeconds, subs);
}

void MpvWidget::loadMedia(const QString &url, double startSeconds, const QVector<StreamTrack> &externalSubtitles) {
    if (url.isEmpty())
        return;
    if (!ensureMpvInitialized())
        return;
    if (!m_mpvGl && isValid()) {
        makeCurrent();
        ensureRenderContext();
        doneCurrent();
    }

    ++m_loadGeneration;
    m_eofEmittedForCurrent = false;
    m_pendingExternalSubs = externalSubtitles;
    m_pendingStartSec = startSeconds;
    m_position = startSeconds;
    m_duration = 0.0;
    m_paused = false;
    m_buffering = false;
    m_bufferingPercent = 0;
    m_audioTracks.clear();
    m_subtitleTracks.clear();
    m_chapters.clear();
    m_aid = 0;
    m_sid = 0;
    m_videoCodec.clear();
    m_hwdecCurrent.clear();
    m_videoWidth = 0;
    m_videoHeight = 0;
    m_subDelay = 0.0;
    m_audioDelay = 0.0;
    Q_EMIT tracksChanged(m_audioTracks, m_subtitleTracks, m_aid, m_sid);
    Q_EMIT chaptersChanged(m_chapters);
    Q_EMIT delaysChanged(0.0, 0.0, m_subScale);

    double zero = 0.0;
    m_api->set_property_async(m_mpv, 0, "sub-delay", MPV_FORMAT_DOUBLE, &zero);
    m_api->set_property_async(m_mpv, 0, "audio-delay", MPV_FORMAT_DOUBLE, &zero);
    m_api->set_property_string(m_mpv, "pause", "no");

    if (startSeconds > 0.5) {
        const QByteArray startOpt = QByteArray::number(startSeconds, 'f', 2);
        m_api->set_property_string(m_mpv, "start", startOpt.constData());
    } else {
        m_api->set_property_string(m_mpv, "start", "none");
    }

    const QByteArray utf8Url = url.toUtf8();
    const char *cmd[] = {"loadfile", utf8Url.constData(), "replace", nullptr};
    m_api->command_async(m_mpv, m_loadGeneration, cmd);
}

void MpvWidget::stop() {
    ++m_loadGeneration;
    m_eofEmittedForCurrent = false;
    m_pendingExternalSubs.clear();
    m_audioTracks.clear();
    m_subtitleTracks.clear();
    m_chapters.clear();
    m_aid = 0;
    m_sid = 0;
    m_position = 0.0;
    m_duration = 0.0;
    m_paused = false;
    m_buffering = false;
    m_bufferingPercent = 0;
    m_videoCodec.clear();
    m_hwdecCurrent.clear();
    m_videoWidth = 0;
    m_videoHeight = 0;
    if (!m_mpv || !m_api)
        return;
    const char *cmd[] = {"stop", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void MpvWidget::setPaused(bool paused) {
    if (!m_mpv || !m_api)
        return;
    int flag = paused ? 1 : 0;
    m_api->set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
}

void MpvWidget::togglePause() {
    if (!m_mpv || !m_api)
        return;
    const char *cmd[] = {"cycle", "pause", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

double MpvWidget::position() const {
    if (m_mpv && m_api) {
        double livePos = -1.0;
        if (m_api->get_property(m_mpv, "time-pos", MPV_FORMAT_DOUBLE, &livePos) >= 0 && livePos >= 0.0)
            return livePos;
    }
    return m_position;
}

void MpvWidget::seekAbsolute(double seconds) {
    if (!m_mpv || !m_api)
        return;
    const double clamped = std::max(0.0, seconds);
    m_position = clamped;
    const QByteArray pos = QByteArray::number(clamped, 'f', 2);
    const char *cmd[] = {"seek", pos.constData(), "absolute", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void MpvWidget::seekRelative(double deltaSeconds) {
    if (!m_mpv || !m_api)
        return;
    const double cur = position();
    const double maxDur = (m_duration > 0.0) ? m_duration : (cur + std::max(0.0, deltaSeconds));
    m_position = std::clamp(cur + deltaSeconds, 0.0, maxDur);
    const QByteArray delta = QByteArray::number(deltaSeconds, 'f', 1);
    const char *cmd[] = {"seek", delta.constData(), "relative", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void MpvWidget::setVolume(int volumePercent) {
    m_volume = std::clamp(volumePercent, 0, 100);
    if (!m_mpv || !m_api)
        return;
    double val = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &val);
}

void MpvWidget::setSpeed(double speed) {
    m_speed = std::clamp(speed, 0.25, 4.0);
    if (!m_mpv || !m_api)
        return;
    double val = m_speed;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &val);
}

void MpvWidget::setAudioTrack(int trackId) {
    if (!m_mpv || !m_api || trackId <= 0)
        return;
    int64_t val = trackId;
    m_api->set_property_async(m_mpv, 0, "aid", MPV_FORMAT_INT64, &val);
}

void MpvWidget::setSubtitleTrack(int trackId) {
    if (!m_mpv || !m_api)
        return;
    if (trackId <= 0) {
        m_api->set_property_string(m_mpv, "sid", "no");
    } else {
        int64_t val = trackId;
        m_api->set_property_async(m_mpv, 0, "sid", MPV_FORMAT_INT64, &val);
    }
}

void MpvWidget::setSubDelay(double seconds) {
    if (!m_mpv || !m_api)
        return;
    m_api->set_property_async(m_mpv, 0, "sub-delay", MPV_FORMAT_DOUBLE, &seconds);
}

void MpvWidget::setAudioDelay(double seconds) {
    if (!m_mpv || !m_api)
        return;
    m_api->set_property_async(m_mpv, 0, "audio-delay", MPV_FORMAT_DOUBLE, &seconds);
}

void MpvWidget::setSubScale(double scale) {
    m_subScale = std::clamp(scale, 0.3, 3.0);
    if (!m_mpv || !m_api)
        return;
    double val = m_subScale;
    m_api->set_property_async(m_mpv, 0, "sub-scale", MPV_FORMAT_DOUBLE, &val);
}

void MpvWidget::applyAspectModeLocked() {
    if (!m_mpv || !m_api)
        return;
    if (m_aspectMode == QLatin1String("fill")) {
        m_api->set_property_string(m_mpv, "video-aspect-override", "no");
        double ps = 1.0;
        m_api->set_property_async(m_mpv, 0, "panscan", MPV_FORMAT_DOUBLE, &ps);
    } else if (m_aspectMode == QLatin1String("16:9") || m_aspectMode == QLatin1String("4:3")) {
        const QByteArray ratio = m_aspectMode.toUtf8();
        m_api->set_property_string(m_mpv, "video-aspect-override", ratio.constData());
        double ps = 0.0;
        m_api->set_property_async(m_mpv, 0, "panscan", MPV_FORMAT_DOUBLE, &ps);
    } else {
        m_api->set_property_string(m_mpv, "video-aspect-override", "no");
        double ps = 0.0;
        m_api->set_property_async(m_mpv, 0, "panscan", MPV_FORMAT_DOUBLE, &ps);
    }
}

void MpvWidget::setAspectMode(const QString &mode) {
    m_aspectMode = mode;
    applyAspectModeLocked();
}

void MpvWidget::setHwdec(const QString &mode) {
    m_hwdecMode = mode;
    if (!m_mpv || !m_api)
        return;
    const QByteArray hw = mode.toUtf8();
    m_api->set_property_string(m_mpv, "hwdec", hw.constData());
}

void MpvWidget::setAudioOnly(bool audioOnly) {
    m_audioOnly = audioOnly;
    if (!m_mpv || !m_api)
        return;
    m_api->set_property_string(m_mpv, "vid", audioOnly ? "no" : "auto");
    m_api->set_property_string(m_mpv, "audio-display", audioOnly ? "no" : "embedded-first");
}

void MpvWidget::applyHttpAuthHeaderLocked() {
    if (!m_mpv || !m_api)
        return;
    if (m_httpAuthHeader.trimmed().isEmpty()) {
        m_api->set_property_string(m_mpv, "http-header-fields", "");
        return;
    }
    // Pass as a 1-element MPV_FORMAT_NODE_ARRAY so commas inside MediaBrowser auth values
    // are NEVER split by mpv's string-list parser!
    const QByteArray line = QStringLiteral("Authorization: %1").arg(m_httpAuthHeader.trimmed()).toUtf8();
    mpv_node elem{};
    elem.format = MPV_FORMAT_STRING;
    elem.u.string = const_cast<char *>(line.constData());
    mpv_node_list list{};
    list.num = 1;
    list.values = &elem;
    list.keys = nullptr;
    mpv_node arr{};
    arr.format = MPV_FORMAT_NODE_ARRAY;
    arr.u.list = &list;
    m_api->set_property(m_mpv, "http-header-fields", MPV_FORMAT_NODE, &arr);
}

void MpvWidget::setHttpAuthHeader(const QString &headerValue) {
    m_httpAuthHeader = headerValue;
    applyHttpAuthHeaderLocked();
}

void MpvWidget::onMpvEvents() {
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
            for (const auto &st : std::as_const(m_pendingExternalSubs)) {
                if (st.deliveryUrl.isEmpty())
                    continue;
                const QByteArray subBytes = st.deliveryUrl.toUtf8();
                const QByteArray titleBytes = st.title.toUtf8();
                const QByteArray langBytes = st.language.toUtf8();
                const char *cmd[] = {
                    "sub-add",
                    subBytes.constData(),
                    "cached",
                    titleBytes.isEmpty() ? nullptr : titleBytes.constData(),
                    (titleBytes.isEmpty() || langBytes.isEmpty()) ? nullptr : langBytes.constData(),
                    nullptr
                };
                m_api->command_async(m_mpv, 0, cmd);
            }
            m_pendingExternalSubs.clear();
            break;
        }
        case MPV_EVENT_END_FILE: {
            auto *eef = static_cast<mpv_event_end_file *>(ev->data);
            if (eef && eef->reason == MPV_END_FILE_REASON_ERROR) {
                Q_EMIT playbackError(QStringLiteral("Playback failed: %1")
                                           .arg(QString::fromUtf8(m_api->error_string(eef->error))));
            } else if (eef && eef->reason == MPV_END_FILE_REASON_EOF && !m_eofEmittedForCurrent) {
                m_eofEmittedForCurrent = true;
                Q_EMIT playbackEnded();
            }
            break;
        }
        default:
            break;
        }
    }
}

void MpvWidget::handlePropertyChange(const char *name, int format, void *data) {
    if (!name)
        return;

    if (format == MPV_FORMAT_NONE || !data) {
        if (std::strcmp(name, "sid") == 0 && m_sid != 0) {
            m_sid = 0;
            Q_EMIT tracksChanged(m_audioTracks, m_subtitleTracks, m_aid, m_sid);
        } else if (std::strcmp(name, "aid") == 0 && m_aid != 0) {
            m_aid = 0;
            Q_EMIT tracksChanged(m_audioTracks, m_subtitleTracks, m_aid, m_sid);
        }
        return;
    }

    if (std::strcmp(name, "time-pos") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_position = *static_cast<double *>(data);
        Q_EMIT positionChanged(m_position);
    } else if (std::strcmp(name, "duration") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_duration = *static_cast<double *>(data);
        Q_EMIT durationChanged(m_duration);
    } else if (std::strcmp(name, "pause") == 0 && format == MPV_FORMAT_FLAG) {
        m_paused = (*static_cast<int *>(data) != 0);
        if (m_paused) {
            m_buffering = false;
            m_bufferingPercent = 0;
        }
        Q_EMIT pauseChanged(m_paused);
    } else if (std::strcmp(name, "eof-reached") == 0 && format == MPV_FORMAT_FLAG) {
        const bool eof = (*static_cast<int *>(data) != 0);
        if (eof && m_duration > 0.0 && !m_eofEmittedForCurrent) {
            m_eofEmittedForCurrent = true;
            Q_EMIT playbackEnded();
        }
    } else if (std::strcmp(name, "cache-buffering-state") == 0 && format == MPV_FORMAT_INT64) {
        m_bufferingPercent = static_cast<int>(*static_cast<int64_t *>(data));
        m_buffering = (m_bufferingPercent > 0 && m_bufferingPercent < 100);
        Q_EMIT bufferingChanged(m_buffering, m_bufferingPercent);
    } else if (std::strcmp(name, "core-idle") == 0 && format == MPV_FORMAT_FLAG) {
        const bool idle = (*static_cast<int *>(data) != 0);
        const bool activelyBuffering = idle && !m_paused && m_duration > 0.0;
        if (!activelyBuffering)
            m_bufferingPercent = 0;
        Q_EMIT bufferingChanged(activelyBuffering, m_bufferingPercent);
    } else if (std::strcmp(name, "volume") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_volume = static_cast<int>(std::lround(*static_cast<double *>(data)));
        Q_EMIT volumeChanged(m_volume);
    } else if (std::strcmp(name, "speed") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_speed = *static_cast<double *>(data);
        Q_EMIT speedChanged(m_speed);
    } else if (std::strcmp(name, "aid") == 0 && format == MPV_FORMAT_INT64) {
        m_aid = static_cast<int>(*static_cast<int64_t *>(data));
        Q_EMIT tracksChanged(m_audioTracks, m_subtitleTracks, m_aid, m_sid);
    } else if (std::strcmp(name, "sid") == 0 && format == MPV_FORMAT_INT64) {
        m_sid = static_cast<int>(*static_cast<int64_t *>(data));
        Q_EMIT tracksChanged(m_audioTracks, m_subtitleTracks, m_aid, m_sid);
    } else if (std::strcmp(name, "sub-delay") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_subDelay = *static_cast<double *>(data);
        Q_EMIT delaysChanged(m_subDelay, m_audioDelay, m_subScale);
    } else if (std::strcmp(name, "audio-delay") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_audioDelay = *static_cast<double *>(data);
        Q_EMIT delaysChanged(m_subDelay, m_audioDelay, m_subScale);
    } else if (std::strcmp(name, "sub-scale") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_subScale = *static_cast<double *>(data);
        Q_EMIT delaysChanged(m_subDelay, m_audioDelay, m_subScale);
    } else if (std::strcmp(name, "video-codec") == 0 && format == MPV_FORMAT_STRING) {
        m_videoCodec = QString::fromUtf8(*static_cast<char **>(data));
        emitMediaStats();
    } else if (std::strcmp(name, "hwdec-current") == 0 && format == MPV_FORMAT_STRING) {
        m_hwdecCurrent = QString::fromUtf8(*static_cast<char **>(data));
        emitMediaStats();
    } else if (std::strcmp(name, "video-params/w") == 0 && format == MPV_FORMAT_INT64) {
        m_videoWidth = static_cast<int>(*static_cast<int64_t *>(data));
        emitMediaStats();
    } else if (std::strcmp(name, "video-params/h") == 0 && format == MPV_FORMAT_INT64) {
        m_videoHeight = static_cast<int>(*static_cast<int64_t *>(data));
        emitMediaStats();
    } else if (std::strcmp(name, "track-list") == 0 && format == MPV_FORMAT_NODE) {
        parseTrackListNode(static_cast<mpv_node *>(data));
    } else if (std::strcmp(name, "chapter-list") == 0 && format == MPV_FORMAT_NODE) {
        parseChapterListNode(static_cast<mpv_node *>(data));
    }
}

void MpvWidget::emitMediaStats() {
    Q_EMIT mediaStatsChanged(m_videoCodec, m_hwdecCurrent, m_videoWidth, m_videoHeight);
}

void MpvWidget::parseTrackListNode(const mpv_node *node) {
    if (!node || node->format != MPV_FORMAT_NODE_ARRAY || !node->u.list)
        return;

    m_audioTracks.clear();
    m_subtitleTracks.clear();

    const mpv_node_list *arr = node->u.list;
    for (int i = 0; i < arr->num; ++i) {
        const mpv_node &entry = arr->values[i];
        if (entry.format != MPV_FORMAT_NODE_MAP || !entry.u.list)
            continue;
        const mpv_node_list *m = entry.u.list;
        const QString t = nodeMapString(m, "type");
        if (t != QLatin1String("audio") && t != QLatin1String("sub"))
            continue;

        StreamTrack tr;
        tr.id = nodeMapInt(m, "id", -1);
        tr.type = (t == QLatin1String("audio")) ? QStringLiteral("Audio") : QStringLiteral("Subtitle");
        tr.title = nodeMapString(m, "title");
        tr.language = nodeMapString(m, "lang");
        tr.codec = nodeMapString(m, "codec");
        tr.isDefault = nodeMapBool(m, "default", false);
        tr.isForced = nodeMapBool(m, "forced", false);
        tr.isSelected = nodeMapBool(m, "selected", false);
        tr.isExternal = nodeMapBool(m, "external", false);

        if (tr.title.isEmpty()) {
            tr.title = tr.language.isEmpty() ? QStringLiteral("Track %1").arg(tr.id)
                                             : tr.language.toUpper();
        } else if (!tr.language.isEmpty() && !tr.title.contains(tr.language, Qt::CaseInsensitive)) {
            tr.title = QStringLiteral("%1 (%2)").arg(tr.title, tr.language.toUpper());
        }
        if (!tr.codec.isEmpty())
            tr.title += QStringLiteral(" [%1]").arg(tr.codec.toUpper());

        if (t == QLatin1String("audio")) {
            if (tr.isSelected)
                m_aid = tr.id;
            m_audioTracks.append(tr);
        } else {
            if (tr.isSelected)
                m_sid = tr.id;
            m_subtitleTracks.append(tr);
        }
    }
    Q_EMIT tracksChanged(m_audioTracks, m_subtitleTracks, m_aid, m_sid);
}

void MpvWidget::parseChapterListNode(const mpv_node *node) {
    if (!node || node->format != MPV_FORMAT_NODE_ARRAY || !node->u.list)
        return;

    m_chapters.clear();
    const mpv_node_list *arr = node->u.list;
    for (int i = 0; i < arr->num; ++i) {
        const mpv_node &entry = arr->values[i];
        if (entry.format != MPV_FORMAT_NODE_MAP || !entry.u.list)
            continue;
        ChapterInfo ch;
        ch.name = nodeMapString(entry.u.list, "title");
        if (ch.name.isEmpty())
            ch.name = QStringLiteral("Chapter %1").arg(i + 1);
        ch.startSeconds = nodeMapDouble(entry.u.list, "time", 0.0);
        m_chapters.append(ch);
    }
    Q_EMIT chaptersChanged(m_chapters);
}

} // namespace duofin
