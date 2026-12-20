#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

#include <functional>

class QAbstractSocket;
class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace duosteam {

struct PicsAppInfoResult {
    quint32 appId = 0;
    quint32 changeNumber = 0;
    bool missingToken = false;
    bool onlyPublic = false;
    QByteArray sha;
    QByteArray vdfBuffer;
};

// Self-contained RFC-6455 Binary WebSocket + Steam CM Protocol client over Qt6::Network
// (QSslSocket for wss:// live Steam CM, QTcpSocket for ws:// local mock_steam_server.py).
// Zero external WebSocket, protobuf, OpenSSL header, or zlib header dependencies.
class SteamCmSocket : public QObject {
    Q_OBJECT
public:
    enum class State {
        Disconnected = 0,
        Discovering = 1,
        Connecting = 2,
        Handshaking = 3,
        LoggingOn = 4,
        LoggedOn = 5,
    };

    static constexpr quint32 kEMsgMulti = 1u;
    static constexpr quint32 kEMsgServiceMethodResponse = 147u;
    static constexpr quint32 kEMsgServiceMethodCallFromClient = 151u;
    static constexpr quint32 kEMsgClientHeartBeat = 703u;
    static constexpr quint32 kEMsgClientLogOff = 706u;
    static constexpr quint32 kEMsgClientLogOnResponse = 751u;
    static constexpr quint32 kEMsgClientLogon = 5514u;
    static constexpr quint32 kEMsgClientPICSProductInfoRequest = 8903u;
    static constexpr quint32 kEMsgClientPICSProductInfoResponse = 8904u;

    using ServiceCallback = std::function<void(int eResult, const QString &errorMsg, const QByteArray &responseBody)>;
    using PicsCallback = std::function<void(bool ok, const QString &errorMsg, const QVector<PicsAppInfoResult> &apps)>;

    explicit SteamCmSocket(QObject *parent = nullptr);
    ~SteamCmSocket() override;

    // Deterministic Valve binary-VDF hardware MachineID (MessageObject { BB3, FF2, 3B3 })
    // shared consistently across BeginAuthSessionViaQR, ClientLogon, and Steam Cloud sync.
    static QByteArray buildDeviceMachineId();

    State state() const { return m_state; }
    bool isLoggedOn() const { return m_state == State::LoggedOn; }
    bool isAnonymous() const { return m_anonymous; }

    quint64 steamId64() const { return m_steamId64; }
    qint32 clientSessionId() const { return m_clientSessionId; }
    quint32 cellId() const { return m_cellId; }
    quint64 clientInstanceId() const { return m_clientInstanceId; }

    // Connect and authenticate using SteamClient refresh_token JWT (field 108 of CMsgClientLogon).
    // If cmWsUrlOverride is non-empty, connects directly (e.g. ws://127.0.0.1:<port>/cmsocket/);
    // otherwise queries <apiBaseUrl>/ISteamDirectory/GetCMListForConnect/v1/?cmtype=websockets&maxcount=5
    // and fails over automatically across returned endpoints.
    void connectAuthenticated(const QString &apiBaseUrl,
                              const QString &cmWsUrlOverride,
                              quint64 steamId64,
                              const QString &accountName,
                              const QString &refreshToken,
                              int timeoutMs = 10000);

    // Connect anonymously for PICS-only AppInfo queries.
    void connectAnonymous(const QString &apiBaseUrl,
                          const QString &cmWsUrlOverride,
                          int timeoutMs = 10000);

    // Gracefully sends EMsg::ClientLogOff (706) if logged on, cancels pending RPCs, and closes socket.
    void disconnectFromCm();

    // Unified Service RPC: EMsg 151 (ServiceMethodCallFromClient) -> EMsg 147 (ServiceMethodResponse).
    quint64 callServiceMethod(const QString &targetJobName,
                              const QByteArray &requestBody,
                              ServiceCallback callback,
                              int timeoutMs = 10000);

    // Fire-and-forget Unified Service notification (e.g. Cloud.SignalAppExitSyncDone#1).
    bool sendServiceNotification(const QString &targetJobName, const QByteArray &requestBody);

    // Batch PICS ProductInfo query: EMsg 8903 -> EMsg 8904 (accumulates response_pending chunks).
    quint64 requestPicsProductInfo(const QVector<quint32> &appIds,
                                   PicsCallback callback,
                                   int timeoutMs = 10000);

    // Steam SymmetricDecrypt via runtime dlopen("libcrypto.so.3"):
    // First 16B AES-256-ECB decrypted with key32 -> 16B IV; remainder AES-256-CBC decrypted + PKCS#7 unpad.
    static bool steamSymmetricDecrypt(const QByteArray &ciphertext,
                                      const QByteArray &key32,
                                      QByteArray &outPlaintext,
                                      QString *errorOut = nullptr);

    // Decompresses PKZIP (local file header + Stored/Deflate), gzip (\x1f\x8b), or zlib (0x78) via dlopen("libz.so.1").
    static bool decompressPayload(const QByteArray &compressed,
                                  QByteArray &outRaw,
                                  QString *errorOut = nullptr);
    static bool gunzipBytes(const QByteArray &gzData, QByteArray &outRaw, QString *errorOut = nullptr);
    static bool inflateRawDeflate(const QByteArray &deflateData, QByteArray &outRaw, QString *errorOut = nullptr);
    static bool inflateZlib(const QByteArray &zlibData, QByteArray &outRaw, QString *errorOut = nullptr);

Q_SIGNALS:
    void loggedOn(int eResult, quint32 cellId, quint64 clientInstanceId);
    void logonFailed(int eResult, const QString &errorMsg);
    void disconnected(const QString &reason);

private:
    struct PendingServiceCall {
        quint64 jobId = 0;
        QString method;
        ServiceCallback callback;
        QPointer<QTimer> timer;
    };

    struct PendingPicsCall {
        quint64 jobId = 0;
        QVector<PicsAppInfoResult> accumulated;
        PicsCallback callback;
        QPointer<QTimer> timer;
    };

    void beginConnectFlow(const QString &apiBaseUrl, const QString &cmWsUrlOverride, int timeoutMs);
    void discoverCmEndpoints(const QString &apiBaseUrl);
    void tryNextCmEndpoint();
    void teardownSocketOnly();
    void failAllPendingCalls(int eResult, const QString &reason);
    void failConnectAttempt(const QString &reason, bool allowFailover);

    // RFC-6455 WebSocket framing
    void sendWebSocketHandshake();
    void onSocketReadyRead();
    void processWebSocketHandshake();
    void processWebSocketFrames();
    void sendWebSocketFrame(quint8 opcode, const QByteArray &payload);

    // Steam CM protocol framing
    void sendCmProtoPacket(quint32 emsg,
                           const QByteArray &body,
                           quint64 jobIdSource = 0,
                           const QString &targetJobName = {});
    void sendClientLogon();
    void sendHeartbeat();
    void handleCmPacket(const QByteArray &pkt, int multiDepth = 0);
    void handleMultiPacket(const QByteArray &body, int multiDepth);
    void handleClientLogOnResponse(const QByteArray &body);
    void handlePicsProductInfoResponse(quint64 jobIdTarget, const QByteArray &body);
    void handleServiceMethodResponse(quint64 jobIdTarget, int eResult, const QString &errorMsg, const QByteArray &body);

    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_discoveryReply;
    QPointer<QAbstractSocket> m_socket;
    QTimer *m_connectTimer = nullptr;
    QTimer *m_heartbeatTimer = nullptr;

    State m_state = State::Disconnected;
    bool m_anonymous = false;
    bool m_usingTls = false;
    int m_connectTimeoutMs = 10000;

    // Credentials held only while connected; wiped on disconnect/destruction.
    quint64 m_steamId64 = 0;
    QString m_accountName;
    QString m_refreshToken;

    // Session state from CMsgClientLogOnResponse
    qint32 m_clientSessionId = 0;
    quint32 m_cellId = 0;
    quint64 m_clientInstanceId = 0;
    quint64 m_nextJobId = 1;

    // CM endpoint failover queue
    QStringList m_cmEndpoints;
    int m_cmEndpointIndex = 0;
    QString m_activeWsHost;
    quint16 m_activeWsPort = 443;
    QString m_activeWsPath;
    QByteArray m_wsHandshakeKey;

    // WebSocket receive / fragment reassembly buffers
    QByteArray m_rxBuffer;
    bool m_wsFragmentActive = false;
    quint8 m_wsFragmentOpcode = 0;
    QByteArray m_wsFragmentBuffer;

    QHash<quint64, PendingServiceCall> m_pendingServiceCalls;
    QHash<quint64, PendingPicsCall> m_pendingPicsCalls;
};

} // namespace duosteam
