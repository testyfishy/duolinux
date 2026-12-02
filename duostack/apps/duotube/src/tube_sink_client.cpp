#include "tube_sink_client.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cmath>

#ifdef __linux__
#include <unistd.h>
#endif

namespace duotube {

namespace {
constexpr int kConnectRetryIntervalMs = 40;
constexpr int kConnectDeadlineMs = 2600;
} // namespace

TubeSinkClient::TubeSinkClient(QObject *parent)
    : QObject(parent),
      m_socket(new QLocalSocket(this)),
      m_connectRetryTimer(new QTimer(this)),
      m_connectDeadlineTimer(new QTimer(this)) {
    m_connectRetryTimer->setSingleShot(true);
    m_connectRetryTimer->setInterval(kConnectRetryIntervalMs);
    connect(m_connectRetryTimer, &QTimer::timeout, this, &TubeSinkClient::attemptSocketConnect);

    m_connectDeadlineTimer->setSingleShot(true);
    m_connectDeadlineTimer->setInterval(kConnectDeadlineMs);
    connect(m_connectDeadlineTimer, &QTimer::timeout, this, [this]() {
        m_connectRetryTimer->stop();
        if (!isConnected()) {
            failAndRequestFallback(QStringLiteral("Timed out connecting to duotube-sink"));
        }
    });

    connect(m_socket, &QLocalSocket::connected, this, &TubeSinkClient::onSocketConnected);
    connect(m_socket, &QLocalSocket::disconnected, this, &TubeSinkClient::onSocketDisconnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &TubeSinkClient::onSocketReadyRead);
    connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        if (m_shuttingDown)
            return;
        if (m_connectDeadlineTimer->isActive()) {
            if (!m_spawnedThisAttempt && !m_externalServerOnly) {
                launchSinkDaemon();
            }
            if (!m_connectRetryTimer->isActive())
                m_connectRetryTimer->start();
        }
    });
}

TubeSinkClient::~TubeSinkClient() {
    shutdown();
}

QString TubeSinkClient::locateSinkBinary() {
    const QString envBin = qEnvironmentVariable("DUOTUBE_SINK_BIN").trimmed();
    if (!envBin.isEmpty()) {
        if (envBin.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0 ||
            envBin.compare(QLatin1String("disabled"), Qt::CaseInsensitive) == 0) {
            return {};
        }
        const QFileInfo fi(envBin);
        if (fi.exists() && fi.isFile() && fi.isExecutable())
            return fi.canonicalFilePath();
        return {};
    }

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList candidates = {
        QStringLiteral("/usr/local/bin/duotube-sink"),
        appDir + QStringLiteral("/duotube-sink"),
        appDir + QStringLiteral("/sink/duotube-sink"),
        QStringLiteral("/usr/bin/duotube-sink"),
    };
    for (const QString &cand : candidates) {
        const QFileInfo fi(cand);
        if (fi.exists() && fi.isFile() && fi.isExecutable())
            return fi.canonicalFilePath();
    }
    return {};
}

QString TubeSinkClient::defaultSocketPath() {
    const QString envSock = qEnvironmentVariable("DUOTUBE_SINK_SOCKET").trimmed();
    if (!envSock.isEmpty())
        return envSock;

    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (!runtimeDir.isEmpty())
        return runtimeDir + QStringLiteral("/duotube-sink.sock");

#ifdef __linux__
    return QStringLiteral("/tmp/duotube-sink-%1.sock").arg(static_cast<unsigned long>(::getuid()));
#else
    return QDir::tempPath() + QStringLiteral("/duotube-sink.sock");
#endif
}

bool TubeSinkClient::isCodecHardwareSupported(const QString &codec) {
    const QString c = codec.trimmed().toLower();
    if (c.isEmpty())
        return true; // Unknown/container hint: let duotube-sink inspect and emit UNSUPPORTED_CODEC if needed
    if (c.contains(QLatin1String("av01")) || c.contains(QLatin1String("av1")))
        return false; // SM6125 Qualcomm Venus AR50 has no AV1 HW decoder
    return true;
}

void TubeSinkClient::setSocketPathOverride(const QString &socketPath) {
    m_socketOverride = socketPath.trimmed();
}

void TubeSinkClient::setBinaryPathOverride(const QString &binaryPath) {
    m_binaryOverride = binaryPath.trimmed();
}

void TubeSinkClient::setExternalServerOnly(bool externalOnly) {
    m_externalServerOnly = externalOnly;
}

QString TubeSinkClient::socketPath() const {
    return m_socketOverride.isEmpty() ? defaultSocketPath() : m_socketOverride;
}

bool TubeSinkClient::isAvailable() const {
    if (m_externalServerOnly)
        return !socketPath().isEmpty();
    if (isConnected())
        return true;
    const QString bin = m_binaryOverride.isEmpty() ? locateSinkBinary() : m_binaryOverride;
    if (!bin.isEmpty()) {
        const QFileInfo fi(bin);
        if (fi.exists() && fi.isFile() && fi.isExecutable())
            return true;
    }
    return QFileInfo::exists(socketPath());
}

bool TubeSinkClient::isConnected() const {
    return m_socket && m_socket->state() == QLocalSocket::ConnectedState;
}

QString TubeSinkClient::telemetryBadge() const {
    if (!m_active)
        return {};

    if (!m_state.videoEnabled || m_state.codec.compare(QLatin1String("audio"), Qt::CaseInsensitive) == 0) {
        QStringList parts;
        parts.append(QStringLiteral("Opus 48kHz"));
        parts.append(QStringLiteral("Venus Sink"));
        if (m_state.littleOnly)
            parts.append(QStringLiteral("LITTLE-Only"));
        return parts.join(QStringLiteral(" · "));
    }

    QStringList parts;
    if (m_state.height > 0) {
        if (m_state.fps > 1.0)
            parts.append(QStringLiteral("%1p%2").arg(m_state.height).arg(static_cast<int>(std::lround(m_state.fps))));
        else
            parts.append(QStringLiteral("%1p").arg(m_state.height));
    }

    const QString c = m_state.codec.trimmed().toLower();
    if (c.contains(QLatin1String("vp9")) || c.contains(QLatin1String("vp09")))
        parts.append(QStringLiteral("VP9"));
    else if (c.contains(QLatin1String("h264")) || c.contains(QLatin1String("avc")))
        parts.append(QStringLiteral("H.264"));
    else if (c.contains(QLatin1String("h265")) || c.contains(QLatin1String("hevc")))
        parts.append(QStringLiteral("HEVC"));
    else if (!c.isEmpty())
        parts.append(m_state.codec.toUpper());

    const QString hw = m_state.hwdec.toLower();
    if (hw.contains(QLatin1String("dmabuf")) || (m_dmabufCapable && hw.contains(QLatin1String("v4l2"))))
        parts.append(QStringLiteral("Venus DMABUF"));
    else if (hw.contains(QLatin1String("v4l2")) || !hw.isEmpty())
        parts.append(QStringLiteral("Venus HW"));
    else
        parts.append(QStringLiteral("Venus DMABUF"));

    if (m_state.burstState.compare(QLatin1String("HIBERNATING"), Qt::CaseInsensitive) == 0)
        parts.append(QStringLiteral("Burst-Sleep"));
    else if (m_state.burstState.compare(QLatin1String("BURSTING"), Qt::CaseInsensitive) == 0)
        parts.append(QStringLiteral("Burst-Fill"));

    return parts.join(QStringLiteral(" · "));
}

QString TubeSinkClient::detailedTelemetrySummary() const {
    if (!m_active)
        return isAvailable() ? QStringLiteral("Hardware Sink ready (Zero-Copy Venus DMABUF)")
                             : QStringLiteral("Hardware Sink binary not installed (libmpv fallback)");

    QStringList parts;
    const QString base = telemetryBadge();
    if (!base.isEmpty())
        parts.append(base);
    if (m_state.videoEnabled && !m_state.drmFormat.isEmpty())
        parts.append(QStringLiteral("DRM:%1").arg(m_state.drmFormat));
    if (m_state.bufferSec > 0.1)
        parts.append(QStringLiteral("Buf:%1s").arg(m_state.bufferSec, 0, 'f', 1));
    if (m_state.videoEnabled && m_state.staticSkipped > 0)
        parts.append(QStringLiteral("Static-Skip:%1").arg(m_state.staticSkipped));
    if (m_state.littleOnly && !base.contains(QLatin1String("LITTLE-Only")))
        parts.append(QStringLiteral("LITTLE-Only"));
    return parts.join(QStringLiteral(" · "));
}

void TubeSinkClient::loadMedia(const SinkLoadRequest &req) {
    if (req.videoUrl.trimmed().isEmpty() && req.audioUrl.trimmed().isEmpty())
        return;

    if (!req.audioOnly && !isCodecHardwareSupported(req.videoCodec)) {
        failAndRequestFallback(QStringLiteral("Unsupported Venus hardware codec: %1").arg(req.videoCodec));
        return;
    }

    m_shuttingDown = false;
    m_active = true;
    m_awaitingLoadPlayback = true;
    m_uiFrozen = false;

    m_state = SinkState{};
    m_state.pos = std::max(0.0, req.startSec);
    m_state.paused = req.paused;
    m_state.volume = std::clamp(req.volumePercent, 0, 100) / 100.0;
    m_state.speed = std::clamp(req.speed, 0.25, 2.0);
    m_state.videoEnabled = !req.audioOnly;
    m_state.codec = req.audioOnly ? QStringLiteral("audio") : req.videoCodec;
    m_state.width = req.width;
    m_state.height = req.height;
    m_state.fps = req.fps;

    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("LOAD"));
    if (!req.videoUrl.isEmpty())
        obj.insert(QStringLiteral("videoUrl"), req.videoUrl);
    if (!req.audioUrl.isEmpty())
        obj.insert(QStringLiteral("audioUrl"), req.audioUrl);
    obj.insert(QStringLiteral("startSec"), std::max(0.0, req.startSec));
    obj.insert(QStringLiteral("paused"), req.paused);
    obj.insert(QStringLiteral("volume"), m_state.volume);
    obj.insert(QStringLiteral("speed"), m_state.speed);
    obj.insert(QStringLiteral("audioOnly"), req.audioOnly);
    if (!req.videoCodec.isEmpty())
        obj.insert(QStringLiteral("videoCodec"), req.videoCodec);
    if (!req.audioCodec.isEmpty())
        obj.insert(QStringLiteral("audioCodec"), req.audioCodec);
    if (req.width > 0)
        obj.insert(QStringLiteral("width"), req.width);
    if (req.height > 0)
        obj.insert(QStringLiteral("height"), req.height);
    if (req.fps > 0.0)
        obj.insert(QStringLiteral("fps"), req.fps);
    if (!req.headers.isEmpty()) {
        QJsonArray hdrs;
        for (const QString &h : req.headers)
            hdrs.append(h);
        obj.insert(QStringLiteral("headers"), hdrs);
    }

    // Clear stale queued commands before a fresh LOAD
    m_pendingCmds.clear();
    sendJsonLine(obj, true);
    ensureConnected();
}

void TubeSinkClient::setPaused(bool paused) {
    m_state.paused = paused;
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("PAUSE"));
    obj.insert(QStringLiteral("paused"), paused);
    sendJsonLine(obj, true);
}

void TubeSinkClient::togglePause() {
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("PAUSE"));
    sendJsonLine(obj, true);
}

void TubeSinkClient::seekAbsolute(double seconds) {
    const double target = std::max(0.0, seconds);
    m_state.pos = target;
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("SEEK"));
    obj.insert(QStringLiteral("pos"), target);
    sendJsonLine(obj, true);
}

void TubeSinkClient::seekRelative(double deltaSeconds) {
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("SEEK_REL"));
    obj.insert(QStringLiteral("delta"), deltaSeconds);
    sendJsonLine(obj, true);
}

void TubeSinkClient::setVolume(int volumePercent) {
    const double vol = std::clamp(volumePercent, 0, 100) / 100.0;
    m_state.volume = vol;
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("VOLUME"));
    obj.insert(QStringLiteral("value"), vol);
    sendJsonLine(obj, isConnected());
}

void TubeSinkClient::setSpeed(double speed) {
    const double spd = std::clamp(speed, 0.25, 2.0);
    m_state.speed = spd;
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("SPEED"));
    obj.insert(QStringLiteral("value"), spd);
    sendJsonLine(obj, isConnected());
}

void TubeSinkClient::setVideoEnabled(bool enabled) {
    m_state.videoEnabled = enabled;
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("VIDEO_ENABLE"));
    obj.insert(QStringLiteral("enabled"), enabled);
    sendJsonLine(obj, isConnected());
}

void TubeSinkClient::setUiFrozen(bool frozen) {
    if (m_uiFrozen == frozen && !isConnected())
        return;
    m_uiFrozen = frozen;
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("UI_FREEZE"));
    obj.insert(QStringLiteral("enabled"), frozen);
    sendJsonLine(obj, isConnected());
}

void TubeSinkClient::stop() {
    m_active = false;
    m_awaitingLoadPlayback = false;
    m_uiFrozen = false;
    m_pendingCmds.clear();
    m_connectRetryTimer->stop();
    m_connectDeadlineTimer->stop();
    m_state.playing = false;
    m_state.paused = false;
    m_state.pos = 0.0;
    m_state.dur = 0.0;
    if (isConnected()) {
        QJsonObject obj;
        obj.insert(QStringLiteral("cmd"), QStringLiteral("STOP"));
        sendJsonLine(obj, false);
    }
}

void TubeSinkClient::ping() {
    QJsonObject obj;
    obj.insert(QStringLiteral("cmd"), QStringLiteral("PING"));
    sendJsonLine(obj, true);
    ensureConnected();
}

void TubeSinkClient::quitDaemon() {
    m_active = false;
    m_awaitingLoadPlayback = false;
    m_uiFrozen = false;
    m_pendingCmds.clear();
    if (isConnected()) {
        QJsonObject obj;
        obj.insert(QStringLiteral("cmd"), QStringLiteral("QUIT"));
        sendJsonLine(obj, false);
        m_socket->flush();
        m_socket->waitForBytesWritten(150);
    }
}

void TubeSinkClient::shutdown() {
    if (m_shuttingDown)
        return;
    m_shuttingDown = true;
    m_connectRetryTimer->stop();
    m_connectDeadlineTimer->stop();
    m_active = false;
    m_awaitingLoadPlayback = false;
    m_pendingCmds.clear();

    if (m_socket) {
        if (m_socket->state() == QLocalSocket::ConnectedState) {
            QJsonObject obj;
            obj.insert(QStringLiteral("cmd"), QStringLiteral("QUIT"));
            const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
            m_socket->write(payload);
            m_socket->flush();
            m_socket->waitForBytesWritten(150);
        }
        m_socket->disconnectFromServer();
        m_socket->abort();
    }

    if (m_proc) {
        if (m_proc->state() != QProcess::NotRunning) {
            if (!m_proc->waitForFinished(400)) {
                m_proc->terminate();
                if (!m_proc->waitForFinished(300)) {
                    m_proc->kill();
                    m_proc->waitForFinished(200);
                }
            }
        }
        m_proc->deleteLater();
        m_proc = nullptr;
    }
    m_ready = false;
}

void TubeSinkClient::ensureConnected() {
    if (m_shuttingDown)
        return;
    if (isConnected()) {
        flushPendingCommands();
        return;
    }
    if (!m_connectDeadlineTimer->isActive()) {
        m_spawnedThisAttempt = false;
        m_connectDeadlineTimer->start();
    }
    attemptSocketConnect();
}

void TubeSinkClient::attemptSocketConnect() {
    if (m_shuttingDown || isConnected())
        return;
    if (m_socket->state() == QLocalSocket::ConnectingState)
        return;

    const QString sock = socketPath();
    if (sock.isEmpty()) {
        failAndRequestFallback(QStringLiteral("Invalid duotube-sink socket path"));
        return;
    }

    if (!QFileInfo::exists(sock) && !m_spawnedThisAttempt && !m_externalServerOnly) {
        launchSinkDaemon();
        if (m_shuttingDown || !m_connectDeadlineTimer->isActive())
            return;
        m_connectRetryTimer->start();
        return;
    }

    m_socket->connectToServer(sock);
}

void TubeSinkClient::launchSinkDaemon() {
    if (m_spawnedThisAttempt || m_externalServerOnly)
        return;
    m_spawnedThisAttempt = true;

    const QString bin = m_binaryOverride.isEmpty() ? locateSinkBinary() : m_binaryOverride;
    if (bin.isEmpty() || !QFileInfo::exists(bin)) {
        failAndRequestFallback(QStringLiteral("duotube-sink binary not found"));
        return;
    }

    if (m_proc && m_proc->state() != QProcess::NotRunning)
        return;

    // Remove stale dead socket before spawning fresh daemon
    const QString sock = socketPath();
    if (QFileInfo::exists(sock))
        QFile::remove(sock);

    auto *proc = new QProcess(this);
    m_proc = proc;
    proc->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    connect(proc, &QProcess::errorOccurred, this, [this, proc](QProcess::ProcessError) {
        if (m_shuttingDown || m_proc != proc)
            return;
        failAndRequestFallback(QStringLiteral("Failed to launch duotube-sink: %1").arg(proc->errorString()));
    });
    connect(proc, &QProcess::finished, this, [this, proc](int exitCode, QProcess::ExitStatus exitStatus) {
        if (m_proc == proc)
            m_proc = nullptr;
        proc->deleteLater();
        if (m_shuttingDown)
            return;
        m_ready = false;
        if (m_active && (exitStatus != QProcess::NormalExit || exitCode != 0)) {
            failAndRequestFallback(QStringLiteral("duotube-sink exited unexpectedly (code %1)").arg(exitCode));
        }
    });

    proc->start(bin, {QStringLiteral("--socket"), sock});
}

void TubeSinkClient::sendJsonLine(const QJsonObject &obj, bool queueIfDisconnected) {
    if (isConnected()) {
        const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
        m_socket->write(payload);
        m_socket->flush();
        return;
    }
    if (queueIfDisconnected)
        m_pendingCmds.append(obj);
}

void TubeSinkClient::flushPendingCommands() {
    if (!isConnected() || m_pendingCmds.isEmpty())
        return;
    const QVector<QJsonObject> pending = m_pendingCmds;
    m_pendingCmds.clear();
    for (const QJsonObject &obj : pending) {
        const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
        m_socket->write(payload);
    }
    m_socket->flush();
}

void TubeSinkClient::onSocketConnected() {
    m_connectRetryTimer->stop();
    m_connectDeadlineTimer->stop();
    m_readBuf.clear();
    flushPendingCommands();
}

void TubeSinkClient::onSocketDisconnected() {
    m_ready = false;
    if (m_shuttingDown)
        return;
    if (m_active && !m_connectDeadlineTimer->isActive()) {
        failAndRequestFallback(QStringLiteral("duotube-sink connection lost"));
    }
}

void TubeSinkClient::onSocketReadyRead() {
    m_readBuf.append(m_socket->readAll());
    while (true) {
        const int nl = m_readBuf.indexOf('\n');
        if (nl < 0)
            break;
        const QByteArray line = m_readBuf.left(nl).trimmed();
        m_readBuf.remove(0, nl + 1);
        if (line.isEmpty())
            continue;
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(line, &err);
        if (err.error == QJsonParseError::NoError && doc.isObject())
            handleEventObject(doc.object());
    }
}

void TubeSinkClient::handleEventObject(const QJsonObject &obj) {
    const QString ev = obj.value(QStringLiteral("event")).toString().trimmed().toUpper();
    if (ev == QLatin1String("READY")) {
        m_ready = true;
        m_sinkPid = obj.value(QStringLiteral("pid")).toInt(0);
        m_sinkVersion = obj.value(QStringLiteral("version")).toString();
        m_dmabufCapable = obj.value(QStringLiteral("dmabuf")).toBool(true);
        m_hwCodecs.clear();
        for (const QJsonValue &v : obj.value(QStringLiteral("hwCodecs")).toArray())
            m_hwCodecs.append(v.toString().trimmed().toLower());
        Q_EMIT sinkReady();
        return;
    }

    if (ev == QLatin1String("PONG")) {
        Q_EMIT pongReceived(obj.value(QStringLiteral("pid")).toInt(0));
        return;
    }

    if (ev == QLatin1String("EOF")) {
        m_awaitingLoadPlayback = false;
        m_state.playing = false;
        Q_EMIT playbackEnded();
        return;
    }

    if (ev == QLatin1String("ERROR")) {
        const QString code = obj.value(QStringLiteral("code")).toString(QStringLiteral("PIPELINE_ERROR"));
        const QString msg = obj.value(QStringLiteral("message")).toString(QStringLiteral("Hardware sink error"));
        Q_EMIT playbackError(code, msg);
        if (code == QLatin1String("UNSUPPORTED_CODEC") ||
            code == QLatin1String("LOAD_FAILED") ||
            m_awaitingLoadPlayback) {
            failAndRequestFallback(QStringLiteral("%1: %2").arg(code, msg));
        }
        return;
    }

    if (ev == QLatin1String("STATE")) {
        const double prevDur = m_state.dur;
        const bool prevPaused = m_state.paused;
        const QString prevBadge = telemetryBadge();
        const qint64 prevStatic = m_state.staticSkipped;
        const QString prevBurst = m_state.burstState;

        if (obj.contains(QStringLiteral("playing")))
            m_state.playing = obj.value(QStringLiteral("playing")).toBool(m_state.playing);
        if (obj.contains(QStringLiteral("paused")))
            m_state.paused = obj.value(QStringLiteral("paused")).toBool(m_state.paused);
        if (obj.contains(QStringLiteral("pos")))
            m_state.pos = obj.value(QStringLiteral("pos")).toDouble(m_state.pos);
        if (obj.contains(QStringLiteral("dur")))
            m_state.dur = obj.value(QStringLiteral("dur")).toDouble(m_state.dur);
        if (obj.contains(QStringLiteral("volume")))
            m_state.volume = obj.value(QStringLiteral("volume")).toDouble(m_state.volume);
        if (obj.contains(QStringLiteral("speed")))
            m_state.speed = obj.value(QStringLiteral("speed")).toDouble(m_state.speed);
        if (obj.contains(QStringLiteral("videoEnabled")))
            m_state.videoEnabled = obj.value(QStringLiteral("videoEnabled")).toBool(m_state.videoEnabled);
        if (obj.contains(QStringLiteral("codec")))
            m_state.codec = obj.value(QStringLiteral("codec")).toString(m_state.codec);
        if (obj.contains(QStringLiteral("hwdec")))
            m_state.hwdec = obj.value(QStringLiteral("hwdec")).toString(m_state.hwdec);
        if (obj.contains(QStringLiteral("drmFormat")))
            m_state.drmFormat = obj.value(QStringLiteral("drmFormat")).toString(m_state.drmFormat);
        if (obj.contains(QStringLiteral("width")))
            m_state.width = obj.value(QStringLiteral("width")).toInt(m_state.width);
        if (obj.contains(QStringLiteral("height")))
            m_state.height = obj.value(QStringLiteral("height")).toInt(m_state.height);
        if (obj.contains(QStringLiteral("fps")))
            m_state.fps = obj.value(QStringLiteral("fps")).toDouble(m_state.fps);
        if (obj.contains(QStringLiteral("dropped")))
            m_state.dropped = obj.value(QStringLiteral("dropped")).toInteger(m_state.dropped);
        if (obj.contains(QStringLiteral("staticSkipped")))
            m_state.staticSkipped = obj.value(QStringLiteral("staticSkipped")).toInteger(m_state.staticSkipped);
        if (obj.contains(QStringLiteral("burstState")))
            m_state.burstState = obj.value(QStringLiteral("burstState")).toString(m_state.burstState);
        if (obj.contains(QStringLiteral("bufferSec")))
            m_state.bufferSec = obj.value(QStringLiteral("bufferSec")).toDouble(m_state.bufferSec);
        if (obj.contains(QStringLiteral("bufferPct")))
            m_state.bufferPct = obj.value(QStringLiteral("bufferPct")).toInt(m_state.bufferPct);
        if (obj.contains(QStringLiteral("littleOnly")))
            m_state.littleOnly = obj.value(QStringLiteral("littleOnly")).toBool(m_state.littleOnly);

        if (m_state.playing || m_state.dur > 0.1 || m_state.pos > 0.05)
            m_awaitingLoadPlayback = false;

        Q_EMIT stateUpdated(m_state);
        Q_EMIT positionChanged(m_state.pos);
        if (std::abs(m_state.dur - prevDur) > 0.1 && m_state.dur > 0.0)
            Q_EMIT durationChanged(m_state.dur);
        if (m_state.paused != prevPaused)
            Q_EMIT pauseChanged(m_state.paused);
        if (telemetryBadge() != prevBadge ||
            m_state.staticSkipped != prevStatic ||
            m_state.burstState != prevBurst) {
            Q_EMIT telemetryChanged();
        }
    }
}

void TubeSinkClient::failAndRequestFallback(const QString &reason) {
    m_connectRetryTimer->stop();
    m_connectDeadlineTimer->stop();
    m_pendingCmds.clear();
    const bool wasActive = m_active;
    m_active = false;
    m_awaitingLoadPlayback = false;
    m_uiFrozen = false;
    if (wasActive)
        Q_EMIT fallbackRequired(reason);
}

} // namespace duotube
