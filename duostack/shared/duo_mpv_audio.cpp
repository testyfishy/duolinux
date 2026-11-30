#include "duo_mpv_audio.h"
#include "duo_mpv_dl.h"

#include <QByteArray>
#include <QMetaObject>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace duoshared {

DuoMpvAudio::DuoMpvAudio(QObject *parent) : QObject(parent) {
    // Defer dlopen("libmpv.so.2") + mpv_initialize() until first loadTrack() so
    // DuoStack apps launch without pulling ~255 FFmpeg/media libraries before main().
}

DuoMpvAudio::~DuoMpvAudio() {
    if (m_mpv && m_api) {
        m_api->set_wakeup_callback(m_mpv, nullptr, nullptr);
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
    }
}

bool DuoMpvAudio::ensureInitialized() {
    if (m_mpv && m_api)
        return true;

    m_api = mpvApi();
    if (!m_api) {
        m_initError = QStringLiteral("libmpv.so.2 unavailable");
        qWarning("duoshared: %s", qPrintable(m_initError));
        return false;
    }

    m_mpv = m_api->create();
    if (!m_mpv) {
        m_initError = QStringLiteral("libmpv failed to allocate audio handle");
        qWarning("duoshared: %s", qPrintable(m_initError));
        return false;
    }

    m_api->set_option_string(m_mpv, "terminal", "no");
    m_api->set_option_string(m_mpv, "msg-level", "all=warn");
    m_api->set_option_string(m_mpv, "vo", "null");
    m_api->set_option_string(m_mpv, "vid", "no");
    m_api->set_option_string(m_mpv, "ao", "pipewire,pulse,alsa");
    m_api->set_option_string(m_mpv, "audio-pitch-correction", "yes");
    m_api->set_option_string(m_mpv, "keep-open", "no");
    m_api->set_option_string(m_mpv, "cache", "yes");
    m_api->set_option_string(m_mpv, "demuxer-max-bytes", "32MiB");
    m_api->set_option_string(m_mpv, "demuxer-max-back-bytes", "16MiB");
    m_api->set_option_string(m_mpv, "ytdl", "no");

    if (m_api->initialize(m_mpv) < 0) {
        m_initError = QStringLiteral("libmpv audio initialization failed");
        qWarning("duoshared: %s", qPrintable(m_initError));
        m_api->terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return false;
    }

    m_initError.clear();
    m_api->observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "core-idle", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "cache-buffering-state", MPV_FORMAT_INT64);
    m_api->observe_property(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE);
    m_api->observe_property(m_mpv, 0, "mute", MPV_FORMAT_FLAG);
    m_api->observe_property(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE);

    // Apply any settings configured before lazy initialization
    double vol = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &vol);
    int muteFlag = m_muted ? 1 : 0;
    m_api->set_property_async(m_mpv, 0, "mute", MPV_FORMAT_FLAG, &muteFlag);
    double spd = m_speed;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &spd);

    m_api->set_wakeup_callback(m_mpv, &DuoMpvAudio::onWakeup, this);
    return true;
}

void DuoMpvAudio::onWakeup(void *ctx) {
    auto *self = static_cast<DuoMpvAudio *>(ctx);
    QMetaObject::invokeMethod(self, "onMpvEvents", Qt::QueuedConnection);
}

void DuoMpvAudio::loadTrack(const QString &urlOrPath,
                            double startSeconds,
                            const QString &authBearerToken,
                            const QStringList &extraHeaders) {
    if (urlOrPath.isEmpty())
        return;
    if (!ensureInitialized()) {
        Q_EMIT playbackError(m_initError.isEmpty() ? QStringLiteral("Audio engine unavailable") : m_initError);
        return;
    }

    m_position = std::max(0.0, startSeconds);
    m_duration = 0.0;
    m_paused = false;
    m_buffering = false;
    m_bufferingPercent = 0;

    QStringList headers;
    QString userAgent;
    if (urlOrPath.startsWith(QLatin1String("http"), Qt::CaseInsensitive)) {
        for (const QString &h : extraHeaders) {
            const QString trimmed = h.trimmed();
            if (trimmed.isEmpty())
                continue;
            if (trimmed.startsWith(QLatin1String("User-Agent:"), Qt::CaseInsensitive))
                userAgent = trimmed.mid(11).trimmed();
            else
                headers.append(trimmed);
        }
        if (!authBearerToken.isEmpty())
            headers.append(QStringLiteral("Authorization: Bearer %1").arg(authBearerToken));
    }

    const QByteArray uaUtf8 = userAgent.toUtf8();
    m_api->set_property_string(m_mpv, "user-agent", userAgent.isEmpty() ? "" : uaUtf8.constData());

    if (!headers.isEmpty()) {
        QVector<QByteArray> utf8Bufs;
        QVector<mpv_node> nodes;
        utf8Bufs.reserve(headers.size());
        nodes.reserve(headers.size());
        for (const QString &h : headers)
            utf8Bufs.append(h.toUtf8());
        for (const QByteArray &b : utf8Bufs) {
            mpv_node n{};
            n.format = MPV_FORMAT_STRING;
            n.u.string = const_cast<char *>(b.constData());
            nodes.append(n);
        }
        mpv_node_list list{};
        list.num = nodes.size();
        list.values = nodes.data();
        mpv_node arr{};
        arr.format = MPV_FORMAT_NODE_ARRAY;
        arr.u.list = &list;
        m_api->set_property(m_mpv, "http-header-fields", MPV_FORMAT_NODE, &arr);
    } else {
        mpv_node_list emptyList{};
        mpv_node emptyArr{};
        emptyArr.format = MPV_FORMAT_NODE_ARRAY;
        emptyArr.u.list = &emptyList;
        m_api->set_property(m_mpv, "http-header-fields", MPV_FORMAT_NODE, &emptyArr);
    }

    if (startSeconds > 0.05) {
        const QByteArray startOpt = QByteArray::number(startSeconds, 'f', 2);
        m_api->set_property_string(m_mpv, "start", startOpt.constData());
    } else {
        m_api->set_property_string(m_mpv, "start", "none");
    }

    m_api->set_property_string(m_mpv, "pause", "no");

    const QByteArray utf8Url = urlOrPath.toUtf8();
    const char *cmd[] = {"loadfile", utf8Url.constData(), "replace", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void DuoMpvAudio::stop() {
    m_position = 0.0;
    m_duration = 0.0;
    m_paused = false;
    m_buffering = false;
    m_bufferingPercent = 0;
    if (!m_mpv || !m_api)
        return;
    const char *cmd[] = {"stop", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void DuoMpvAudio::setPaused(bool paused) {
    if (!m_mpv || !m_api)
        return;
    int flag = paused ? 1 : 0;
    m_api->set_property_async(m_mpv, 0, "pause", MPV_FORMAT_FLAG, &flag);
}

void DuoMpvAudio::togglePause() {
    if (!m_mpv || !m_api)
        return;
    const char *cmd[] = {"cycle", "pause", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void DuoMpvAudio::seekAbsolute(double seconds) {
    if (!m_mpv || !m_api)
        return;
    const QByteArray pos = QByteArray::number(std::max(0.0, seconds), 'f', 2);
    const char *cmd[] = {"seek", pos.constData(), "absolute", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void DuoMpvAudio::seekRelative(double deltaSeconds) {
    if (!m_mpv || !m_api)
        return;
    const QByteArray delta = QByteArray::number(deltaSeconds, 'f', 1);
    const char *cmd[] = {"seek", delta.constData(), "relative", nullptr};
    m_api->command_async(m_mpv, 0, cmd);
}

void DuoMpvAudio::setVolume(int volumePercent) {
    m_volume = std::clamp(volumePercent, 0, 100);
    if (!m_mpv || !m_api) {
        Q_EMIT volumeChanged(m_volume);
        return;
    }
    double val = static_cast<double>(m_volume);
    m_api->set_property_async(m_mpv, 0, "volume", MPV_FORMAT_DOUBLE, &val);
}

void DuoMpvAudio::setMuted(bool muted) {
    m_muted = muted;
    if (!m_mpv || !m_api) {
        Q_EMIT mutedChanged(m_muted);
        return;
    }
    int flag = muted ? 1 : 0;
    m_api->set_property_async(m_mpv, 0, "mute", MPV_FORMAT_FLAG, &flag);
}

void DuoMpvAudio::toggleMute() {
    setMuted(!m_muted);
}

void DuoMpvAudio::setSpeed(double speed) {
    m_speed = std::clamp(speed, 0.25, 3.5);
    if (!m_mpv || !m_api) {
        Q_EMIT speedChanged(m_speed);
        return;
    }
    double val = m_speed;
    m_api->set_property_async(m_mpv, 0, "speed", MPV_FORMAT_DOUBLE, &val);
}

void DuoMpvAudio::onMpvEvents() {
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
        case MPV_EVENT_COMMAND_REPLY: {
            if (ev->error < 0) {
                Q_EMIT playbackError(QStringLiteral("Audio command error: %1")
                                           .arg(QString::fromUtf8(m_api->error_string(ev->error))));
            }
            break;
        }
        case MPV_EVENT_END_FILE: {
            auto *eef = static_cast<mpv_event_end_file *>(ev->data);
            if (eef && eef->reason == MPV_END_FILE_REASON_ERROR) {
                Q_EMIT playbackError(QStringLiteral("Audio error: %1")
                                           .arg(QString::fromUtf8(m_api->error_string(eef->error))));
            } else if (eef && eef->reason == MPV_END_FILE_REASON_EOF) {
                Q_EMIT trackEnded();
            }
            break;
        }
        default:
            break;
        }
    }
}

void DuoMpvAudio::handlePropertyChange(const char *name, int format, void *data) {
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
        if (m_paused) {
            m_buffering = false;
            m_bufferingPercent = 0;
        }
        Q_EMIT pauseChanged(m_paused);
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
    } else if (std::strcmp(name, "mute") == 0 && format == MPV_FORMAT_FLAG) {
        m_muted = (*static_cast<int *>(data) != 0);
        Q_EMIT mutedChanged(m_muted);
    } else if (std::strcmp(name, "speed") == 0 && format == MPV_FORMAT_DOUBLE) {
        m_speed = *static_cast<double *>(data);
        Q_EMIT speedChanged(m_speed);
    }
}

} // namespace duoshared
