#pragma once

#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>

class QLocalSocket;
class QProcess;
class QTimer;

namespace duotube {

struct SinkLoadRequest {
    QString videoUrl;
    QString audioUrl;
    QStringList headers;
    double startSec = 0.0;
    bool paused = false;
    int volumePercent = 90;
    double speed = 1.0;
    bool audioOnly = false;
    QString videoCodec;
    QString audioCodec;
    int width = 0;
    int height = 0;
    double fps = 0.0;
};

struct SinkState {
    bool playing = false;
    bool paused = false;
    double pos = 0.0;
    double dur = 0.0;
    double volume = 0.9;
    double speed = 1.0;
    bool videoEnabled = true;
    QString codec;
    QString hwdec;
    QString drmFormat;
    int width = 0;
    int height = 0;
    double fps = 0.0;
    qint64 dropped = 0;
    qint64 staticSkipped = 0;
    QString burstState; // BURSTING | HIBERNATING | IDLE
    double bufferSec = 0.0;
    int bufferPct = 0;
    bool littleOnly = false;
};

class TubeSinkClient : public QObject {
    Q_OBJECT
public:
    explicit TubeSinkClient(QObject *parent = nullptr);
    ~TubeSinkClient() override;

    static QString locateSinkBinary();
    static QString defaultSocketPath();
    static bool isCodecHardwareSupported(const QString &codec);

    // Testing & configuration overrides
    void setSocketPathOverride(const QString &socketPath);
    void setBinaryPathOverride(const QString &binaryPath);
    void setExternalServerOnly(bool externalOnly);

    QString socketPath() const;
    bool isAvailable() const;
    bool isConnected() const;
    bool isReady() const { return m_ready; }
    bool isActive() const { return m_active; }
    bool isUiFrozen() const { return m_uiFrozen; }

    const SinkState &state() const { return m_state; }
    double position() const { return m_state.pos; }
    double duration() const { return m_state.dur; }
    bool isPaused() const { return m_state.paused; }
    int sinkPid() const { return m_sinkPid; }
    QStringList hwCodecs() const { return m_hwCodecs; }
    bool isDmabufCapable() const { return m_dmabufCapable; }

    QString telemetryBadge() const;
    QString detailedTelemetrySummary() const;

    // Lifecycle & IPC commands matching duotube-sink JSON-lines protocol
    void loadMedia(const SinkLoadRequest &req);
    void setPaused(bool paused);
    void togglePause();
    void seekAbsolute(double seconds);
    void seekRelative(double deltaSeconds);
    void setVolume(int volumePercent);
    void setSpeed(double speed);
    void setVideoEnabled(bool enabled);
    void setUiFrozen(bool frozen);
    void stop();
    void ping();
    void quitDaemon();
    void shutdown();

Q_SIGNALS:
    void sinkReady();
    void pongReceived(int pid);
    void stateUpdated(const duotube::SinkState &state);
    void positionChanged(double seconds);
    void durationChanged(double seconds);
    void pauseChanged(bool paused);
    void telemetryChanged();
    void playbackEnded();
    void playbackError(const QString &code, const QString &message);
    void fallbackRequired(const QString &reason);

private:
    void ensureConnected();
    void attemptSocketConnect();
    void launchSinkDaemon();
    void sendJsonLine(const QJsonObject &obj, bool queueIfDisconnected = true);
    void flushPendingCommands();
    void onSocketConnected();
    void onSocketDisconnected();
    void onSocketReadyRead();
    void handleEventObject(const QJsonObject &obj);
    void failAndRequestFallback(const QString &reason);

    QLocalSocket *m_socket = nullptr;
    QPointer<QProcess> m_proc;
    QTimer *m_connectRetryTimer = nullptr;
    QTimer *m_connectDeadlineTimer = nullptr;

    QString m_socketOverride;
    QString m_binaryOverride;
    bool m_externalServerOnly = false;
    bool m_spawnedThisAttempt = false;
    bool m_shuttingDown = false;

    bool m_ready = false;
    bool m_active = false;
    bool m_awaitingLoadPlayback = false;
    bool m_uiFrozen = false;
    int m_sinkPid = 0;
    QString m_sinkVersion;
    QStringList m_hwCodecs;
    bool m_dmabufCapable = false;

    SinkState m_state;
    QByteArray m_readBuf;
    QVector<QJsonObject> m_pendingCmds;
};

} // namespace duotube
