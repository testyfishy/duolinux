#include "steam_cm_socket.h"
#include "steam_pb_wire.h"

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QSslError>
#include <QSslSocket>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>

#if defined(__linux__)
#include <dlfcn.h>
#endif

namespace duosteam {

namespace {

using namespace duosteam::pb;

constexpr quint32 kProtoMask = 0x80000000u;
constexpr quint32 kSteamProtocolVersion = 65580u;
constexpr quint32 kSteamClientPackageVersion = 1794536281u;
constexpr quint32 kSteamObfuscationMask = 0xBAADF00Du;
constexpr qint32 kSteamOsTypeLinux = -203;
constexpr quint32 kSteamGamingDeviceHandheld = 528u;
constexpr quint64 kAnonSteamId64 = (1ULL << 56) | (10ULL << 52);
constexpr quint64 kInvalidJobId = std::numeric_limits<quint64>::max();
constexpr int kMaxWsMessageBytes = 64 * 1024 * 1024;
constexpr qint64 kMaxDecompressedBytes = 256LL * 1024 * 1024;

template <typename FnPtr>
bool loadSym(void *handle, const char *name, FnPtr &out) {
#if defined(__linux__)
    void *sym = ::dlsym(handle, name);
    if (!sym) {
        out = nullptr;
        return false;
    }
    std::memcpy(&out, &sym, sizeof(out));
    return true;
#else
    Q_UNUSED(handle);
    Q_UNUSED(name);
    out = nullptr;
    return false;
#endif
}

void wipeString(QString &s) {
    if (!s.isEmpty()) {
        volatile ushort *p = reinterpret_cast<volatile ushort *>(s.data());
        for (int i = 0; i < s.size(); ++i)
            p[i] = 0;
    }
    s.clear();
}

quint32 readU32Le(const char *p) {
    const auto *b = reinterpret_cast<const unsigned char *>(p);
    return static_cast<quint32>(b[0]) |
           (static_cast<quint32>(b[1]) << 8) |
           (static_cast<quint32>(b[2]) << 16) |
           (static_cast<quint32>(b[3]) << 24);
}

quint16 readU16Le(const char *p) {
    const auto *b = reinterpret_cast<const unsigned char *>(p);
    return static_cast<quint16>(static_cast<quint16>(b[0]) | (static_cast<quint16>(b[1]) << 8));
}

void appendU32Le(QByteArray &out, quint32 v) {
    out.append(static_cast<char>(v & 0xFFu));
    out.append(static_cast<char>((v >> 8) & 0xFFu));
    out.append(static_cast<char>((v >> 16) & 0xFFu));
    out.append(static_cast<char>((v >> 24) & 0xFFu));
}

// ---------------------------------------------------------------------------
// Runtime dlopen("libz.so.1") Inflate ABI (raw deflate, zlib, gzip)
// ---------------------------------------------------------------------------
struct ZStreamCompat {
    const unsigned char *next_in;
    unsigned int avail_in;
    unsigned long total_in;
    unsigned char *next_out;
    unsigned int avail_out;
    unsigned long total_out;
    const char *msg;
    void *state;
    void *zalloc;
    void *zfree;
    void *opaque;
    int data_type;
    unsigned long adler;
    unsigned long reserved;
};

struct ZlibInflateApi {
    const char *(*zlibVersion)() = nullptr;
    int (*inflateInit2_)(ZStreamCompat *, int, const char *, int) = nullptr;
    int (*inflate)(ZStreamCompat *, int) = nullptr;
    int (*inflateEnd)(ZStreamCompat *) = nullptr;
};

const ZlibInflateApi *zlibInflateApi() {
    static std::once_flag s_once;
    static ZlibInflateApi s_api{};
    static bool s_ok = false;
    std::call_once(s_once, []() {
#if defined(__linux__)
        void *h = ::dlopen("libz.so.1", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            h = ::dlopen("libz.so", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            return;
        bool ok = true;
        ok &= loadSym(h, "zlibVersion", s_api.zlibVersion);
        ok &= loadSym(h, "inflateInit2_", s_api.inflateInit2_);
        ok &= loadSym(h, "inflate", s_api.inflate);
        ok &= loadSym(h, "inflateEnd", s_api.inflateEnd);
        if (!ok) {
            ::dlclose(h);
            s_api = ZlibInflateApi{};
            return;
        }
        s_ok = true;
#endif
    });
    return s_ok ? &s_api : nullptr;
}

bool inflateWithWindowBits(const QByteArray &inData, int windowBits, QByteArray &outRaw, QString *errorOut) {
    outRaw.clear();
    if (errorOut)
        errorOut->clear();
    const ZlibInflateApi *z = zlibInflateApi();
    if (!z) {
        if (errorOut)
            *errorOut = QStringLiteral("libz.so.1 unavailable");
        return false;
    }

    ZStreamCompat strm{};
    strm.next_in = reinterpret_cast<const unsigned char *>(inData.constData());
    strm.avail_in = static_cast<unsigned int>(inData.size());

    constexpr int kZOk = 0;
    constexpr int kZStreamEnd = 1;
    constexpr int kZNoFlush = 0;
    constexpr int kZBufError = -5;

    if (z->inflateInit2_(&strm, windowBits, z->zlibVersion(), static_cast<int>(sizeof(ZStreamCompat))) != kZOk) {
        if (errorOut)
            *errorOut = QStringLiteral("zlib inflateInit2 failed");
        return false;
    }

    unsigned char chunk[32768];
    int rc = kZOk;
    while (rc != kZStreamEnd) {
        strm.next_out = chunk;
        strm.avail_out = static_cast<unsigned int>(sizeof(chunk));
        rc = z->inflate(&strm, kZNoFlush);
        const int produced = static_cast<int>(sizeof(chunk) - strm.avail_out);
        if (produced > 0) {
            if (static_cast<qint64>(outRaw.size()) + produced > kMaxDecompressedBytes) {
                z->inflateEnd(&strm);
                outRaw.clear();
                if (errorOut)
                    *errorOut = QStringLiteral("Decompressed payload exceeds safety limit");
                return false;
            }
            outRaw.append(reinterpret_cast<const char *>(chunk), produced);
        }
        if (rc == kZStreamEnd)
            break;
        if (rc != kZOk) {
            if (rc == kZBufError && produced > 0)
                continue;
            z->inflateEnd(&strm);
            outRaw.clear();
            if (errorOut)
                *errorOut = QStringLiteral("zlib inflate failed (%1)").arg(rc);
            return false;
        }
        if (produced == 0 && strm.avail_in == 0) {
            z->inflateEnd(&strm);
            outRaw.clear();
            if (errorOut)
                *errorOut = QStringLiteral("Truncated compressed stream");
            return false;
        }
    }

    z->inflateEnd(&strm);
    return true;
}

// ---------------------------------------------------------------------------
// Runtime dlopen("libcrypto.so.3") OpenSSL 3 EVP AES-256-ECB/CBC ABI
// ---------------------------------------------------------------------------
struct EvpCipher;
struct EvpCipherCtx;

struct SteamCryptoApi {
    const EvpCipher *(*aes_256_ecb)() = nullptr;
    const EvpCipher *(*aes_256_cbc)() = nullptr;
    EvpCipherCtx *(*ctx_new)() = nullptr;
    void (*ctx_free)(EvpCipherCtx *) = nullptr;
    int (*ctx_set_padding)(EvpCipherCtx *, int) = nullptr;
    int (*decrypt_init)(EvpCipherCtx *, const EvpCipher *, void *, const unsigned char *, const unsigned char *) = nullptr;
    int (*decrypt_update)(EvpCipherCtx *, unsigned char *, int *, const unsigned char *, int) = nullptr;
    int (*decrypt_final)(EvpCipherCtx *, unsigned char *, int *) = nullptr;
};

const SteamCryptoApi *steamCryptoApi() {
    static std::once_flag s_once;
    static SteamCryptoApi s_api{};
    static bool s_ok = false;
    std::call_once(s_once, []() {
#if defined(__linux__)
        void *h = ::dlopen("libcrypto.so.3", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            h = ::dlopen("libcrypto.so", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            return;
        bool ok = true;
        ok &= loadSym(h, "EVP_aes_256_ecb", s_api.aes_256_ecb);
        ok &= loadSym(h, "EVP_aes_256_cbc", s_api.aes_256_cbc);
        ok &= loadSym(h, "EVP_CIPHER_CTX_new", s_api.ctx_new);
        ok &= loadSym(h, "EVP_CIPHER_CTX_free", s_api.ctx_free);
        ok &= loadSym(h, "EVP_CIPHER_CTX_set_padding", s_api.ctx_set_padding);
        ok &= loadSym(h, "EVP_DecryptInit_ex", s_api.decrypt_init);
        ok &= loadSym(h, "EVP_DecryptUpdate", s_api.decrypt_update);
        ok &= loadSym(h, "EVP_DecryptFinal_ex", s_api.decrypt_final);
        if (!ok) {
            ::dlclose(h);
            s_api = SteamCryptoApi{};
            return;
        }
        s_ok = true;
#endif
    });
    return s_ok ? &s_api : nullptr;
}

} // namespace

SteamCmSocket::SteamCmSocket(QObject *parent)
    : QObject(parent)
    , m_nam(new QNetworkAccessManager(this))
    , m_connectTimer(new QTimer(this))
    , m_heartbeatTimer(new QTimer(this)) {
    m_connectTimer->setSingleShot(true);
    connect(m_connectTimer, &QTimer::timeout, this, [this]() {
        if (m_state == State::Discovering) {
            if (m_discoveryReply) {
                m_discoveryReply->abort();
                m_discoveryReply->deleteLater();
                m_discoveryReply = nullptr;
            }
            m_state = State::Disconnected;
            Q_EMIT logonFailed(40, QStringLiteral("CM discovery timed out"));
            return;
        }
        if (m_state == State::Connecting || m_state == State::Handshaking || m_state == State::LoggingOn) {
            failConnectAttempt(QStringLiteral("Steam CM connection timed out"), true);
        }
    });

    connect(m_heartbeatTimer, &QTimer::timeout, this, [this]() {
        if (m_state == State::LoggedOn)
            sendHeartbeat();
    });
}

SteamCmSocket::~SteamCmSocket() {
    disconnectFromCm();
    wipeString(m_refreshToken);
}

void SteamCmSocket::connectAuthenticated(const QString &apiBaseUrl,
                                         const QString &cmWsUrlOverride,
                                         quint64 steamId64,
                                         const QString &accountName,
                                         const QString &refreshToken,
                                         int timeoutMs) {
    disconnectFromCm();
    m_anonymous = false;
    m_steamId64 = steamId64;
    m_accountName = accountName.trimmed();
    m_refreshToken = refreshToken;
    beginConnectFlow(apiBaseUrl, cmWsUrlOverride, timeoutMs);
}

void SteamCmSocket::connectAnonymous(const QString &apiBaseUrl,
                                     const QString &cmWsUrlOverride,
                                     int timeoutMs) {
    disconnectFromCm();
    m_anonymous = true;
    m_steamId64 = kAnonSteamId64;
    m_accountName.clear();
    wipeString(m_refreshToken);
    beginConnectFlow(apiBaseUrl, cmWsUrlOverride, timeoutMs);
}

void SteamCmSocket::beginConnectFlow(const QString &apiBaseUrl,
                                     const QString &cmWsUrlOverride,
                                     int timeoutMs) {
    m_connectTimeoutMs = std::clamp(timeoutMs, 1500, 60000);
    m_cmEndpoints.clear();
    m_cmEndpointIndex = 0;
    m_clientSessionId = 0;
    m_cellId = 0;
    m_clientInstanceId = 0;

    const QString overrideUrl = cmWsUrlOverride.trimmed();
    if (!overrideUrl.isEmpty()) {
        m_cmEndpoints.append(overrideUrl);
        tryNextCmEndpoint();
        return;
    }

    discoverCmEndpoints(apiBaseUrl);
}

void SteamCmSocket::discoverCmEndpoints(const QString &apiBaseUrl) {
    QString base = apiBaseUrl.trimmed();
    if (base.isEmpty())
        base = QStringLiteral("https://api.steampowered.com");
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);

    m_state = State::Discovering;
    m_connectTimer->start(m_connectTimeoutMs);

    const QUrl url(base + QStringLiteral("/ISteamDirectory/GetCMListForConnect/v1/?cmtype=websockets&maxcount=5"));
    QNetworkRequest req(url);
    req.setTransferTimeout(m_connectTimeoutMs);
    req.setRawHeader("User-Agent", "DuoSteam/2.0");

    QNetworkReply *reply = m_nam->get(req);
    m_discoveryReply = reply;
    QPointer<SteamCmSocket> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply]() {
        const auto netErr = reply->error();
        const QString errStr = reply->errorString();
        const QByteArray raw = reply->readAll();
        reply->deleteLater();
        if (!self)
            return;
        if (self->m_discoveryReply == reply)
            self->m_discoveryReply = nullptr;
        if (self->m_state != State::Discovering)
            return;

        if (netErr != QNetworkReply::NoError || raw.isEmpty()) {
            self->m_connectTimer->stop();
            self->m_state = State::Disconnected;
            Q_EMIT self->logonFailed(40, QStringLiteral("CM discovery failed: %1").arg(errStr));
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        const QJsonArray list = doc.object()
                                    .value(QStringLiteral("response"))
                                    .toObject()
                                    .value(QStringLiteral("serverlist"))
                                    .toArray();
        for (const QJsonValue &v : list) {
            const QJsonObject entry = v.toObject();
            const QString ep = entry.value(QStringLiteral("endpoint")).toString().trimmed();
            if (ep.isEmpty())
                continue;
            if (ep.startsWith(QLatin1String("ws://"), Qt::CaseInsensitive) ||
                ep.startsWith(QLatin1String("wss://"), Qt::CaseInsensitive)) {
                self->m_cmEndpoints.append(ep);
            } else {
                self->m_cmEndpoints.append(QStringLiteral("wss://%1/cmsocket/").arg(ep));
            }
        }

        if (self->m_cmEndpoints.isEmpty()) {
            self->m_connectTimer->stop();
            self->m_state = State::Disconnected;
            Q_EMIT self->logonFailed(40, QStringLiteral("Steam returned no WebSocket CM endpoints"));
            return;
        }

        self->m_cmEndpointIndex = 0;
        self->tryNextCmEndpoint();
    });
}

void SteamCmSocket::tryNextCmEndpoint() {
    teardownSocketOnly();

    if (m_cmEndpointIndex >= m_cmEndpoints.size()) {
        m_connectTimer->stop();
        m_state = State::Disconnected;
        Q_EMIT logonFailed(40, QStringLiteral("All Steam CM WebSocket endpoints failed"));
        return;
    }

    const QString endpoint = m_cmEndpoints.at(m_cmEndpointIndex++);
    QUrl url(endpoint);
    if (!url.isValid() || url.host().isEmpty()) {
        tryNextCmEndpoint();
        return;
    }

    const QString scheme = url.scheme().toLower();
    m_usingTls = (scheme != QLatin1String("ws"));
    m_activeWsHost = url.host();
    m_activeWsPort = static_cast<quint16>(url.port(m_usingTls ? 443 : 80));
    m_activeWsPath = url.path();
    if (m_activeWsPath.isEmpty())
        m_activeWsPath = QStringLiteral("/cmsocket/");
    if (url.hasQuery())
        m_activeWsPath += QLatin1Char('?') + url.query(QUrl::FullyEncoded);

    m_rxBuffer.clear();
    m_wsFragmentActive = false;
    m_wsFragmentOpcode = 0;
    m_wsFragmentBuffer.clear();
    m_state = State::Connecting;
    m_connectTimer->start(m_connectTimeoutMs);

    QPointer<SteamCmSocket> self(this);
    if (m_usingTls) {
        auto *ssl = new QSslSocket(this);
        m_socket = ssl;
        connect(ssl, &QSslSocket::encrypted, this, [self]() {
            if (self && self->m_state == State::Connecting)
                self->sendWebSocketHandshake();
        });
        connect(ssl, &QSslSocket::sslErrors, this, [self](const QList<QSslError> &errs) {
            if (!self)
                return;
            const QString msg = errs.isEmpty() ? QStringLiteral("TLS handshake error") : errs.first().errorString();
            self->failConnectAttempt(msg, true);
        });
        connect(ssl, &QIODevice::readyRead, this, [self]() {
            if (self)
                self->onSocketReadyRead();
        });
        connect(ssl, &QAbstractSocket::errorOccurred, this, [self, ssl](QAbstractSocket::SocketError) {
            if (!self || self->m_socket != ssl)
                return;
            const QString msg = ssl->errorString();
            if (self->m_state == State::LoggedOn) {
                self->teardownSocketOnly();
                self->m_state = State::Disconnected;
                self->failAllPendingCalls(40, msg);
                Q_EMIT self->disconnected(msg);
            } else if (self->m_state != State::Disconnected) {
                self->failConnectAttempt(msg, true);
            }
        });
        connect(ssl, &QAbstractSocket::disconnected, this, [self, ssl]() {
            if (!self || self->m_socket != ssl)
                return;
            if (self->m_state == State::LoggedOn) {
                self->teardownSocketOnly();
                self->m_state = State::Disconnected;
                self->failAllPendingCalls(40, QStringLiteral("Steam CM socket closed"));
                Q_EMIT self->disconnected(QStringLiteral("Steam CM socket closed"));
            } else if (self->m_state != State::Disconnected) {
                self->failConnectAttempt(QStringLiteral("Steam CM closed connection during handshake"), true);
            }
        });
        ssl->connectToHostEncrypted(m_activeWsHost, m_activeWsPort);
    } else {
        auto *tcp = new QTcpSocket(this);
        m_socket = tcp;
        connect(tcp, &QAbstractSocket::connected, this, [self]() {
            if (self && self->m_state == State::Connecting)
                self->sendWebSocketHandshake();
        });
        connect(tcp, &QIODevice::readyRead, this, [self]() {
            if (self)
                self->onSocketReadyRead();
        });
        connect(tcp, &QAbstractSocket::errorOccurred, this, [self, tcp](QAbstractSocket::SocketError) {
            if (!self || self->m_socket != tcp)
                return;
            const QString msg = tcp->errorString();
            if (self->m_state == State::LoggedOn) {
                self->teardownSocketOnly();
                self->m_state = State::Disconnected;
                self->failAllPendingCalls(40, msg);
                Q_EMIT self->disconnected(msg);
            } else if (self->m_state != State::Disconnected) {
                self->failConnectAttempt(msg, true);
            }
        });
        connect(tcp, &QAbstractSocket::disconnected, this, [self, tcp]() {
            if (!self || self->m_socket != tcp)
                return;
            if (self->m_state == State::LoggedOn) {
                self->teardownSocketOnly();
                self->m_state = State::Disconnected;
                self->failAllPendingCalls(40, QStringLiteral("Steam CM socket closed"));
                Q_EMIT self->disconnected(QStringLiteral("Steam CM socket closed"));
            } else if (self->m_state != State::Disconnected) {
                self->failConnectAttempt(QStringLiteral("Steam CM closed connection during handshake"), true);
            }
        });
        tcp->connectToHost(m_activeWsHost, m_activeWsPort);
    }
}

void SteamCmSocket::failConnectAttempt(const QString &reason, bool allowFailover) {
    teardownSocketOnly();
    if (allowFailover && m_cmEndpointIndex < m_cmEndpoints.size()) {
        tryNextCmEndpoint();
        return;
    }
    m_connectTimer->stop();
    m_state = State::Disconnected;
    Q_EMIT logonFailed(40, reason);
}

void SteamCmSocket::teardownSocketOnly() {
    m_heartbeatTimer->stop();
    if (m_socket) {
        QAbstractSocket *sock = m_socket.data();
        m_socket = nullptr;
        sock->disconnect(this);
        sock->abort();
        sock->deleteLater();
    }
    m_rxBuffer.clear();
    m_wsFragmentActive = false;
    m_wsFragmentOpcode = 0;
    m_wsFragmentBuffer.clear();
}

void SteamCmSocket::failAllPendingCalls(int eResult, const QString &reason) {
    auto svcCalls = std::move(m_pendingServiceCalls);
    m_pendingServiceCalls.clear();
    for (auto it = svcCalls.begin(); it != svcCalls.end(); ++it) {
        if (it->timer) {
            it->timer->stop();
            it->timer->deleteLater();
        }
        if (it->callback)
            it->callback(eResult, reason, {});
    }

    auto picsCalls = std::move(m_pendingPicsCalls);
    m_pendingPicsCalls.clear();
    for (auto it = picsCalls.begin(); it != picsCalls.end(); ++it) {
        if (it->timer) {
            it->timer->stop();
            it->timer->deleteLater();
        }
        if (it->callback)
            it->callback(false, reason, {});
    }
}

void SteamCmSocket::disconnectFromCm() {
    m_connectTimer->stop();
    m_heartbeatTimer->stop();

    if (m_discoveryReply) {
        m_discoveryReply->disconnect(this);
        m_discoveryReply->abort();
        m_discoveryReply->deleteLater();
        m_discoveryReply = nullptr;
    }

    if (m_state == State::LoggedOn && m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        sendCmProtoPacket(kEMsgClientLogOff, {});
        sendWebSocketFrame(0x08u, {});
        m_socket->flush();
    }

    teardownSocketOnly();
    m_state = State::Disconnected;
    m_clientSessionId = 0;
    m_cellId = 0;
    m_clientInstanceId = 0;
    wipeString(m_refreshToken);
    failAllPendingCalls(40, QStringLiteral("Disconnected from Steam CM"));
}

// ---------------------------------------------------------------------------
// RFC-6455 Binary WebSocket Handshake & Framing
// ---------------------------------------------------------------------------

void SteamCmSocket::sendWebSocketHandshake() {
    if (!m_socket)
        return;
    m_state = State::Handshaking;

    QByteArray nonce(16, Qt::Uninitialized);
    for (int i = 0; i < 16; i += 4) {
        const quint32 r = QRandomGenerator::global()->generate();
        std::memcpy(nonce.data() + i, &r, 4);
    }
    m_wsHandshakeKey = nonce.toBase64();

    QString hostHeader = m_activeWsHost;
    if ((m_usingTls && m_activeWsPort != 443) || (!m_usingTls && m_activeWsPort != 80))
        hostHeader += QStringLiteral(":%1").arg(m_activeWsPort);

    QByteArray req;
    req.append("GET ");
    req.append(m_activeWsPath.toUtf8());
    req.append(" HTTP/1.1\r\nHost: ");
    req.append(hostHeader.toUtf8());
    req.append("\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ");
    req.append(m_wsHandshakeKey);
    req.append("\r\nSec-WebSocket-Version: 13\r\nUser-Agent: DuoSteam/2.0\r\n\r\n");

    m_socket->write(req);
    m_socket->flush();
}

void SteamCmSocket::onSocketReadyRead() {
    if (!m_socket)
        return;
    m_rxBuffer.append(m_socket->readAll());
    if (m_state == State::Handshaking) {
        processWebSocketHandshake();
        if (m_state == State::LoggingOn || m_state == State::LoggedOn)
            processWebSocketFrames();
    } else if (m_state == State::LoggingOn || m_state == State::LoggedOn) {
        processWebSocketFrames();
    }
}

void SteamCmSocket::processWebSocketHandshake() {
    const int hdrEnd = m_rxBuffer.indexOf("\r\n\r\n");
    if (hdrEnd < 0) {
        if (m_rxBuffer.size() > 16384)
            failConnectAttempt(QStringLiteral("WebSocket upgrade response header too large"), true);
        return;
    }

    const QByteArray hdrBlock = m_rxBuffer.left(hdrEnd);
    m_rxBuffer.remove(0, hdrEnd + 4);

    const QList<QByteArray> lines = hdrBlock.split('\n');
    if (lines.isEmpty()) {
        failConnectAttempt(QStringLiteral("Empty WebSocket upgrade response"), true);
        return;
    }

    const QByteArray statusLine = lines.first().trimmed();
    if (!statusLine.startsWith("HTTP/1.") || !statusLine.contains(" 101")) {
        failConnectAttempt(QStringLiteral("WebSocket upgrade rejected: %1").arg(QString::fromLatin1(statusLine)), true);
        return;
    }

    // Verify Sec-WebSocket-Accept if present.
    const QByteArray expectedAccept =
        QCryptographicHash::hash(m_wsHandshakeKey + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11", QCryptographicHash::Sha1)
            .toBase64();
    for (int i = 1; i < lines.size(); ++i) {
        const QByteArray line = lines.at(i).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QByteArray k = line.left(colon).trimmed().toLower();
        if (k == "sec-websocket-accept") {
            const QByteArray v = line.mid(colon + 1).trimmed();
            if (v != expectedAccept) {
                failConnectAttempt(QStringLiteral("Invalid Sec-WebSocket-Accept from CM"), true);
                return;
            }
        }
    }

    m_state = State::LoggingOn;
    sendClientLogon();
}

void SteamCmSocket::sendWebSocketFrame(quint8 opcode, const QByteArray &payload) {
    if (!m_socket || m_socket->state() != QAbstractSocket::ConnectedState)
        return;

    QByteArray frame;
    const quint64 len = static_cast<quint64>(payload.size());
    frame.reserve(static_cast<int>(len) + 14);

    // FIN = 1, RSV = 0, opcode (low 4 bits)
    frame.append(static_cast<char>(0x80u | (opcode & 0x0Fu)));

    // Client-to-server frames MUST set MASK = 1 (bit 7).
    if (len <= 125u) {
        frame.append(static_cast<char>(0x80u | static_cast<quint8>(len)));
    } else if (len <= 65535u) {
        frame.append(static_cast<char>(0x80u | 126u));
        frame.append(static_cast<char>((len >> 8) & 0xFFu));
        frame.append(static_cast<char>(len & 0xFFu));
    } else {
        frame.append(static_cast<char>(0x80u | 127u));
        for (int shift = 56; shift >= 0; shift -= 8)
            frame.append(static_cast<char>((len >> shift) & 0xFFu));
    }

    const quint32 maskWord = QRandomGenerator::global()->generate();
    unsigned char maskKey[4];
    std::memcpy(maskKey, &maskWord, 4);
    frame.append(reinterpret_cast<const char *>(maskKey), 4);

    const int startPos = static_cast<int>(frame.size());
    frame.resize(startPos + static_cast<int>(len));
    const auto *src = reinterpret_cast<const unsigned char *>(payload.constData());
    auto *dst = reinterpret_cast<unsigned char *>(frame.data() + startPos);
    for (quint64 i = 0; i < len; ++i)
        dst[i] = src[i] ^ maskKey[i & 3u];

    m_socket->write(frame);
}

void SteamCmSocket::processWebSocketFrames() {
    while (m_rxBuffer.size() >= 2) {
        const auto *b = reinterpret_cast<const unsigned char *>(m_rxBuffer.constData());
        const bool fin = (b[0] & 0x80u) != 0;
        const quint8 opcode = static_cast<quint8>(b[0] & 0x0Fu);
        const bool masked = (b[1] & 0x80u) != 0;
        quint64 payloadLen = static_cast<quint64>(b[1] & 0x7Fu);

        int offset = 2;
        if (payloadLen == 126u) {
            if (m_rxBuffer.size() < offset + 2)
                return;
            payloadLen = (static_cast<quint64>(b[offset]) << 8) | static_cast<quint64>(b[offset + 1]);
            offset += 2;
        } else if (payloadLen == 127u) {
            if (m_rxBuffer.size() < offset + 8)
                return;
            payloadLen = 0;
            for (int i = 0; i < 8; ++i)
                payloadLen = (payloadLen << 8) | static_cast<quint64>(b[offset + i]);
            offset += 8;
        }

        if (payloadLen > static_cast<quint64>(kMaxWsMessageBytes)) {
            if (m_state == State::LoggedOn) {
                disconnectFromCm();
                Q_EMIT disconnected(QStringLiteral("WebSocket frame exceeded safety limit"));
            } else {
                failConnectAttempt(QStringLiteral("WebSocket frame exceeded safety limit"), true);
            }
            return;
        }

        unsigned char maskKey[4] = {0, 0, 0, 0};
        if (masked) {
            if (m_rxBuffer.size() < offset + 4)
                return;
            std::memcpy(maskKey, b + offset, 4);
            offset += 4;
        }

        const qint64 frameTotal = static_cast<qint64>(offset) + static_cast<qint64>(payloadLen);
        if (m_rxBuffer.size() < frameTotal)
            return;

        QByteArray payload = m_rxBuffer.mid(offset, static_cast<int>(payloadLen));
        m_rxBuffer.remove(0, static_cast<int>(frameTotal));

        if (masked) {
            auto *dst = reinterpret_cast<unsigned char *>(payload.data());
            for (int i = 0; i < payload.size(); ++i)
                dst[i] ^= maskKey[i & 3];
        }

        // Control frames (may appear interleaved between fragmented data frames).
        if (opcode == 0x08u) {
            // Close frame
            sendWebSocketFrame(0x08u, {});
            if (m_state == State::LoggedOn) {
                teardownSocketOnly();
                m_state = State::Disconnected;
                failAllPendingCalls(40, QStringLiteral("Steam CM closed session"));
                Q_EMIT disconnected(QStringLiteral("Steam CM closed session"));
            } else {
                failConnectAttempt(QStringLiteral("Steam CM sent WebSocket Close"), true);
            }
            return;
        }
        if (opcode == 0x09u) {
            // Ping -> reply with masked Pong echoing exact payload
            sendWebSocketFrame(0x0Au, payload);
            continue;
        }
        if (opcode == 0x0Au) {
            // Pong -> ignore
            continue;
        }

        // Data frames (Binary 0x02, Text 0x01, Continuation 0x00)
        if (opcode == 0x00u) {
            if (!m_wsFragmentActive)
                continue;
            if (m_wsFragmentBuffer.size() + payload.size() > kMaxWsMessageBytes) {
                m_wsFragmentBuffer.clear();
                m_wsFragmentActive = false;
                continue;
            }
            m_wsFragmentBuffer.append(payload);
            if (fin) {
                const QByteArray complete = std::move(m_wsFragmentBuffer);
                const quint8 origOp = m_wsFragmentOpcode;
                m_wsFragmentBuffer.clear();
                m_wsFragmentActive = false;
                m_wsFragmentOpcode = 0;
                if (origOp == 0x02u)
                    handleCmPacket(complete, 0);
            }
        } else if (opcode == 0x02u || opcode == 0x01u) {
            if (fin) {
                if (opcode == 0x02u)
                    handleCmPacket(payload, 0);
            } else {
                m_wsFragmentActive = true;
                m_wsFragmentOpcode = opcode;
                m_wsFragmentBuffer = std::move(payload);
            }
        }

        // Socket may have been closed inside a packet handler callback.
        if (m_state == State::Disconnected)
            return;
    }
}

// ---------------------------------------------------------------------------
// Steam CM Packet Framing & Protocol Handlers
// ---------------------------------------------------------------------------

void SteamCmSocket::sendCmProtoPacket(quint32 emsg,
                                      const QByteArray &body,
                                      quint64 jobIdSource,
                                      const QString &targetJobName) {
    QByteArray hdr;
    if (m_steamId64 != 0)
        pbAppendFixed64Field(hdr, 1, m_steamId64);
    if (m_clientSessionId != 0)
        pbAppendInt32Field(hdr, 2, m_clientSessionId);
    if (jobIdSource != 0)
        pbAppendFixed64Field(hdr, 10, jobIdSource);
    if (!targetJobName.isEmpty())
        pbAppendString(hdr, 12, targetJobName);

    QByteArray pkt;
    pkt.reserve(8 + hdr.size() + body.size());
    appendU32Le(pkt, emsg | kProtoMask);
    appendU32Le(pkt, static_cast<quint32>(hdr.size()));
    pkt.append(hdr);
    pkt.append(body);

    sendWebSocketFrame(0x02u, pkt);
}

QByteArray SteamCmSocket::buildDeviceMachineId() {
    static QByteArray s_cached;
    if (!s_cached.isEmpty())
        return s_cached;

    QByteArray seed;
    for (const QString &p : {QStringLiteral("/etc/machine-id"), QStringLiteral("/var/lib/dbus/machine-id")}) {
        QFile f(p);
        if (f.open(QIODevice::ReadOnly)) {
            seed = f.read(128).trimmed();
            if (!seed.isEmpty())
                break;
        }
    }
    if (seed.isEmpty())
        seed = "duosteam-sm6125-default-machine";

    auto appendVdfString = [](QByteArray &out, const char *key, const QByteArray &val) {
        out.append('\x01'); // Binary VDF Type::String
        out.append(key);
        out.append('\x00');
        out.append(val);
        out.append('\x00');
    };

    const QByteArray bb3 = QCryptographicHash::hash(seed + ":BB3", QCryptographicHash::Sha1).toHex();
    const QByteArray ff2 = QCryptographicHash::hash(seed + ":FF2", QCryptographicHash::Sha1).toHex();
    const QByteArray b33 = QCryptographicHash::hash(seed + ":3B3", QCryptographicHash::Sha1).toHex();

    QByteArray vdf;
    vdf.append('\x00'); // Binary VDF Type::None (nested MessageObject)
    vdf.append("MessageObject");
    vdf.append('\x00');
    appendVdfString(vdf, "BB3", bb3);
    appendVdfString(vdf, "FF2", ff2);
    appendVdfString(vdf, "3B3", b33);
    vdf.append('\x08'); // End MessageObject
    vdf.append('\x08'); // End root
    s_cached = vdf;
    return s_cached;
}

void SteamCmSocket::sendClientLogon() {
    QByteArray body;
    pbAppendVarintField(body, 1, kSteamProtocolVersion); // protocol_version = 65580
    if (!m_anonymous) {
        // Exact official SteamDatabase/Protobufs CMsgClientLogon field numbers & wire types:
        //   5   = uint32 client_package_version
        //   6   = string client_language
        //   7   = uint32 client_os_type (-203 = Linux)
        //   8   = bool   should_remember_password
        //   11  = CMsgIPAddress obfuscated_private_ip (field 1 = fixed32 v4)
        //   30  = bytes  machine_id (deterministic Valve binary VDF MessageObject)
        //   33  = uint32 chat_mode (2 = NewSteamChat)
        //   50  = string account_name
        //   96  = string machine_name
        //   102 = bool   supports_rate_limit_response
        //   108 = string access_token (SteamClient refresh_token JWT)
        //   111 = uint32 gaming_device_type (528 = Handheld)
        QByteArray obfIp;
        pbAppendFixed32Field(obfIp, 1, 0x0A000001u ^ kSteamObfuscationMask);
        pbAppendVarintField(body, 5, kSteamClientPackageVersion);
        pbAppendString(body, 6, QStringLiteral("english"));
        pbAppendVarintField(body, 7, static_cast<quint32>(kSteamOsTypeLinux));
        pbAppendBoolField(body, 8, true);
        pbAppendBytes(body, 11, obfIp);
        pbAppendBytes(body, 30, buildDeviceMachineId());
        pbAppendVarintField(body, 33, 2);
        if (!m_accountName.isEmpty())
            pbAppendString(body, 50, m_accountName);
        pbAppendString(body, 96, QStringLiteral("DuoSteam"));
        pbAppendBoolField(body, 102, true);
        pbAppendString(body, 108, m_refreshToken);
        pbAppendVarintField(body, 111, kSteamGamingDeviceHandheld);
    }
    sendCmProtoPacket(kEMsgClientLogon, body);
}

void SteamCmSocket::sendHeartbeat() {
    sendCmProtoPacket(kEMsgClientHeartBeat, {});
}

void SteamCmSocket::handleCmPacket(const QByteArray &pkt, int multiDepth) {
    if (pkt.size() < 8)
        return;

    const quint32 rawEmsg = readU32Le(pkt.constData());
    if ((rawEmsg & kProtoMask) == 0)
        return; // Non-protobuf legacy packet, ignore safely.
    const quint32 emsg = rawEmsg & ~kProtoMask;
    const quint32 hdrLen = readU32Le(pkt.constData() + 4);
    if (8u + hdrLen > static_cast<quint32>(pkt.size()))
        return;

    const QByteArray hdrBytes = pkt.mid(8, static_cast<int>(hdrLen));
    const QByteArray body = pkt.mid(8 + static_cast<int>(hdrLen));

    quint64 hdrSteamId = 0;
    qint32 hdrSessionId = 0;
    quint64 hdrJobIdTarget = 0;
    int hdrEResult = 1;
    QString hdrErrMsg;

    for (const PbField &f : pbDecodeMessage(hdrBytes)) {
        if (f.fieldNum == 1 && f.wireType == 1)
            hdrSteamId = f.fixed64Val;
        else if (f.fieldNum == 2 && f.wireType == 0)
            hdrSessionId = static_cast<qint32>(f.varintVal);
        else if (f.fieldNum == 11 && f.wireType == 1)
            hdrJobIdTarget = f.fixed64Val;
        else if (f.fieldNum == 13 && f.wireType == 0)
            hdrEResult = static_cast<int>(static_cast<qint32>(f.varintVal));
        else if (f.fieldNum == 14 && f.wireType == 2)
            hdrErrMsg = QString::fromUtf8(f.bytesVal).trimmed();
    }

    if (hdrSteamId != 0 && (emsg == kEMsgClientLogOnResponse || m_anonymous))
        m_steamId64 = hdrSteamId;
    if (hdrSessionId != 0)
        m_clientSessionId = hdrSessionId;

    switch (emsg) {
    case kEMsgMulti:
        handleMultiPacket(body, multiDepth);
        break;
    case kEMsgClientLogOnResponse:
        handleClientLogOnResponse(body);
        break;
    case kEMsgClientPICSProductInfoResponse:
        handlePicsProductInfoResponse(hdrJobIdTarget, body);
        break;
    case kEMsgServiceMethodResponse:
        handleServiceMethodResponse(hdrJobIdTarget, hdrEResult, hdrErrMsg, body);
        break;
    default:
        break;
    }
}

void SteamCmSocket::handleMultiPacket(const QByteArray &body, int multiDepth) {
    if (multiDepth >= 4)
        return;

    quint32 sizeUnzipped = 0;
    QByteArray msgBody;
    for (const PbField &f : pbDecodeMessage(body)) {
        if (f.fieldNum == 1 && f.wireType == 0)
            sizeUnzipped = static_cast<quint32>(f.varintVal);
        else if (f.fieldNum == 2 && f.wireType == 2)
            msgBody = f.bytesVal;
    }
    if (msgBody.isEmpty())
        return;

    QByteArray payload;
    if (sizeUnzipped > 0) {
        if (!gunzipBytes(msgBody, payload))
            return;
    } else {
        payload = msgBody;
    }

    int pos = 0;
    while (pos + 4 <= payload.size()) {
        const quint32 subLen = readU32Le(payload.constData() + pos);
        pos += 4;
        if (subLen == 0 || static_cast<qint64>(pos) + static_cast<qint64>(subLen) > payload.size())
            break;
        handleCmPacket(payload.mid(pos, static_cast<int>(subLen)), multiDepth + 1);
        pos += static_cast<int>(subLen);
        if (m_state == State::Disconnected)
            return;
    }
}

void SteamCmSocket::handleClientLogOnResponse(const QByteArray &body) {
    if (m_state != State::LoggingOn)
        return;

    int eResult = 2;
    int heartbeatSec = 30;
    quint32 cellId = 0;
    quint64 clientInstanceId = 0;

    for (const PbField &f : pbDecodeMessage(body)) {
        if (f.fieldNum == 1 && f.wireType == 0)
            eResult = static_cast<int>(static_cast<qint32>(f.varintVal));
        else if (f.fieldNum == 3 && f.wireType == 0)
            heartbeatSec = static_cast<int>(static_cast<qint32>(f.varintVal));
        else if (f.fieldNum == 7 && f.wireType == 0)
            cellId = static_cast<quint32>(f.varintVal);
        else if (f.fieldNum == 27 && f.wireType == 0)
            clientInstanceId = f.varintVal;
    }

    m_connectTimer->stop();
    if (eResult == 1) {
        m_state = State::LoggedOn;
        m_cellId = cellId;
        m_clientInstanceId = clientInstanceId;
        const int hbMs = std::clamp(heartbeatSec > 0 ? heartbeatSec : 30, 10, 60) * 1000;
        m_heartbeatTimer->start(hbMs);
        Q_EMIT loggedOn(eResult, m_cellId, m_clientInstanceId);
    } else {
        const bool transient = (eResult == 3 || eResult == 20 || eResult == 35 || eResult == 40);
        if (transient && m_cmEndpointIndex < m_cmEndpoints.size()) {
            tryNextCmEndpoint();
            return;
        }
        teardownSocketOnly();
        m_state = State::Disconnected;
        Q_EMIT logonFailed(eResult, QStringLiteral("Steam CM logon failed (EResult=%1)").arg(eResult));
    }
}

quint64 SteamCmSocket::callServiceMethod(const QString &targetJobName,
                                         const QByteArray &requestBody,
                                         ServiceCallback callback,
                                         int timeoutMs) {
    if (m_state != State::LoggedOn) {
        if (callback)
            callback(40, QStringLiteral("Not logged on to Steam CM"), {});
        return 0;
    }

    const quint64 jobId = m_nextJobId++;
    PendingServiceCall pending;
    pending.jobId = jobId;
    pending.method = targetJobName;
    pending.callback = std::move(callback);

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    pending.timer = timer;
    QPointer<SteamCmSocket> self(this);
    connect(timer, &QTimer::timeout, this, [self, jobId]() {
        if (!self)
            return;
        auto it = self->m_pendingServiceCalls.find(jobId);
        if (it == self->m_pendingServiceCalls.end())
            return;
        const QString method = it->method;
        ServiceCallback cb = std::move(it->callback);
        if (it->timer)
            it->timer->deleteLater();
        self->m_pendingServiceCalls.erase(it);
        if (cb)
            cb(40, QStringLiteral("Steam CM RPC timed out: %1").arg(method), {});
    });

    m_pendingServiceCalls.insert(jobId, std::move(pending));
    timer->start(std::clamp(timeoutMs, 1000, 60000));
    sendCmProtoPacket(kEMsgServiceMethodCallFromClient, requestBody, jobId, targetJobName);
    return jobId;
}

bool SteamCmSocket::sendServiceNotification(const QString &targetJobName, const QByteArray &requestBody) {
    if (m_state != State::LoggedOn)
        return false;
    sendCmProtoPacket(kEMsgServiceMethodCallFromClient, requestBody, kInvalidJobId, targetJobName);
    return true;
}

void SteamCmSocket::handleServiceMethodResponse(quint64 jobIdTarget,
                                                int eResult,
                                                const QString &errorMsg,
                                                const QByteArray &body) {
    auto it = m_pendingServiceCalls.find(jobIdTarget);
    if (it == m_pendingServiceCalls.end())
        return;

    ServiceCallback cb = std::move(it->callback);
    if (it->timer) {
        it->timer->stop();
        it->timer->deleteLater();
    }
    m_pendingServiceCalls.erase(it);

    if (cb)
        cb(eResult, errorMsg, body);
}

quint64 SteamCmSocket::requestPicsProductInfo(const QVector<quint32> &appIds,
                                              PicsCallback callback,
                                              int timeoutMs) {
    if (m_state != State::LoggedOn) {
        if (callback)
            callback(false, QStringLiteral("Not logged on to Steam CM"), {});
        return 0;
    }
    if (appIds.isEmpty()) {
        if (callback)
            callback(true, {}, {});
        return 0;
    }

    QByteArray reqBody;
    for (quint32 appId : appIds) {
        QByteArray appMsg;
        pbAppendVarintField(appMsg, 1, appId);
        pbAppendBytes(reqBody, 2, appMsg); // CMsgClientPICSProductInfoRequest.apps = field 2 (field 1 is packages!)
    }
    pbAppendBoolField(reqBody, 3, false); // meta_data_only = false

    const quint64 jobId = m_nextJobId++;
    PendingPicsCall pending;
    pending.jobId = jobId;
    pending.callback = std::move(callback);

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    pending.timer = timer;
    QPointer<SteamCmSocket> self(this);
    connect(timer, &QTimer::timeout, this, [self, jobId]() {
        if (!self)
            return;
        auto it = self->m_pendingPicsCalls.find(jobId);
        if (it == self->m_pendingPicsCalls.end())
            return;
        PicsCallback cb = std::move(it->callback);
        if (it->timer)
            it->timer->deleteLater();
        self->m_pendingPicsCalls.erase(it);
        if (cb)
            cb(false, QStringLiteral("PICS ProductInfo request timed out"), {});
    });

    m_pendingPicsCalls.insert(jobId, std::move(pending));
    timer->start(std::clamp(timeoutMs, 1000, 60000));
    sendCmProtoPacket(kEMsgClientPICSProductInfoRequest, reqBody, jobId);
    return jobId;
}

void SteamCmSocket::handlePicsProductInfoResponse(quint64 jobIdTarget, const QByteArray &body) {
    auto it = m_pendingPicsCalls.find(jobIdTarget);
    if (it == m_pendingPicsCalls.end()) {
        // Fallback: some CM servers/mocks omit jobid_target on PICS responses when only 1 request is active.
        if (m_pendingPicsCalls.size() == 1)
            it = m_pendingPicsCalls.begin();
        else
            return;
    }

    bool responsePending = false;
    for (const PbField &f : pbDecodeMessage(body)) {
        if (f.fieldNum == 1 && f.wireType == 2) {
            PicsAppInfoResult app;
            for (const PbField &af : pbDecodeMessage(f.bytesVal)) {
                if (af.fieldNum == 1 && af.wireType == 0)
                    app.appId = static_cast<quint32>(af.varintVal);
                else if (af.fieldNum == 2 && af.wireType == 0)
                    app.changeNumber = static_cast<quint32>(af.varintVal);
                else if (af.fieldNum == 3 && af.wireType == 0)
                    app.missingToken = (af.varintVal != 0);
                else if (af.fieldNum == 4 && af.wireType == 2)
                    app.sha = af.bytesVal;
                else if (af.fieldNum == 5 && af.wireType == 2)
                    app.vdfBuffer = af.bytesVal;
                else if (af.fieldNum == 6 && af.wireType == 0)
                    app.onlyPublic = (af.varintVal != 0);
            }
            if (app.appId > 0)
                it->accumulated.append(std::move(app));
        } else if (f.fieldNum == 6 && f.wireType == 0) {
            responsePending = (f.varintVal != 0);
        }
    }

    if (responsePending)
        return;

    QVector<PicsAppInfoResult> results = std::move(it->accumulated);
    PicsCallback cb = std::move(it->callback);
    if (it->timer) {
        it->timer->stop();
        it->timer->deleteLater();
    }
    m_pendingPicsCalls.erase(it);

    if (cb)
        cb(true, {}, results);
}

// ---------------------------------------------------------------------------
// Steam SymmetricDecrypt (AES-256-ECB IV + AES-256-CBC PKCS#7)
// ---------------------------------------------------------------------------

bool SteamCmSocket::steamSymmetricDecrypt(const QByteArray &ciphertext,
                                          const QByteArray &key32,
                                          QByteArray &outPlaintext,
                                          QString *errorOut) {
    outPlaintext.clear();
    if (errorOut)
        errorOut->clear();

    if (key32.size() != 32) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid AES-256 key size");
        return false;
    }
    if (ciphertext.size() < 32 || (ciphertext.size() % 16) != 0) {
        if (errorOut)
            *errorOut = QStringLiteral("Invalid Steam symmetric ciphertext length");
        return false;
    }

    const SteamCryptoApi *api = steamCryptoApi();
    if (!api) {
        if (errorOut)
            *errorOut = QStringLiteral("libcrypto.so.3 unavailable");
        return false;
    }

    const auto *keyPtr = reinterpret_cast<const unsigned char *>(key32.constData());
    const auto *ctPtr = reinterpret_cast<const unsigned char *>(ciphertext.constData());

    // Step 1: Decrypt first 16 bytes with AES-256-ECB (no padding) to recover the 16-byte CBC IV.
    unsigned char iv[16]{};
    {
        EvpCipherCtx *ctx = api->ctx_new();
        if (!ctx) {
            if (errorOut)
                *errorOut = QStringLiteral("EVP_CIPHER_CTX_new failed");
            return false;
        }
        int outLen = 0;
        int finLen = 0;
        const bool ok =
            api->decrypt_init(ctx, api->aes_256_ecb(), nullptr, keyPtr, nullptr) == 1 &&
            api->ctx_set_padding(ctx, 0) == 1 &&
            api->decrypt_update(ctx, iv, &outLen, ctPtr, 16) == 1 &&
            api->decrypt_final(ctx, iv + outLen, &finLen) == 1 &&
            (outLen + finLen) == 16;
        api->ctx_free(ctx);
        if (!ok) {
            if (errorOut)
                *errorOut = QStringLiteral("AES-256-ECB IV decryption failed");
            return false;
        }
    }

    // Step 2: Decrypt remaining blocks with AES-256-CBC (PKCS#7 padding enabled).
    const int bodyLen = static_cast<int>(ciphertext.size()) - 16;
    QByteArray plain(bodyLen + 16, Qt::Uninitialized);
    {
        EvpCipherCtx *ctx = api->ctx_new();
        if (!ctx) {
            if (errorOut)
                *errorOut = QStringLiteral("EVP_CIPHER_CTX_new failed");
            return false;
        }
        int outLen = 0;
        int finLen = 0;
        const bool ok =
            api->decrypt_init(ctx, api->aes_256_cbc(), nullptr, keyPtr, iv) == 1 &&
            api->ctx_set_padding(ctx, 1) == 1 &&
            api->decrypt_update(ctx, reinterpret_cast<unsigned char *>(plain.data()), &outLen, ctPtr + 16, bodyLen) == 1 &&
            api->decrypt_final(ctx, reinterpret_cast<unsigned char *>(plain.data()) + outLen, &finLen) == 1;
        api->ctx_free(ctx);
        if (!ok) {
            if (errorOut)
                *errorOut = QStringLiteral("AES-256-CBC payload decryption failed");
            return false;
        }
        plain.resize(outLen + finLen);
    }

    outPlaintext = std::move(plain);
    return true;
}

// ---------------------------------------------------------------------------
// Decompression Helpers (PKZIP / Gzip / Zlib / Raw Deflate)
// ---------------------------------------------------------------------------

bool SteamCmSocket::gunzipBytes(const QByteArray &gzData, QByteArray &outRaw, QString *errorOut) {
    return inflateWithWindowBits(gzData, 16 + 15, outRaw, errorOut);
}

bool SteamCmSocket::inflateRawDeflate(const QByteArray &deflateData, QByteArray &outRaw, QString *errorOut) {
    return inflateWithWindowBits(deflateData, -15, outRaw, errorOut);
}

bool SteamCmSocket::inflateZlib(const QByteArray &zlibData, QByteArray &outRaw, QString *errorOut) {
    return inflateWithWindowBits(zlibData, 15, outRaw, errorOut);
}

bool SteamCmSocket::decompressPayload(const QByteArray &compressed, QByteArray &outRaw, QString *errorOut) {
    outRaw.clear();
    if (errorOut)
        errorOut->clear();
    if (compressed.isEmpty())
        return true;

    // 1. PKZIP single-entry local file header ("PK\x03\x04")
    if (compressed.size() >= 30 &&
        compressed.at(0) == 'P' && compressed.at(1) == 'K' &&
        compressed.at(2) == 0x03 && compressed.at(3) == 0x04) {
        const quint16 method = readU16Le(compressed.constData() + 8);
        const quint32 compSize = readU32Le(compressed.constData() + 18);
        const quint16 nameLen = readU16Le(compressed.constData() + 26);
        const quint16 extraLen = readU16Le(compressed.constData() + 28);
        const qint64 dataOff = 30LL + nameLen + extraLen;
        if (dataOff > compressed.size()) {
            if (errorOut)
                *errorOut = QStringLiteral("Corrupt PKZIP local header");
            return false;
        }
        const qint64 avail = compressed.size() - dataOff;
        const qint64 sliceLen = (compSize > 0 && static_cast<qint64>(compSize) <= avail)
                                    ? static_cast<qint64>(compSize)
                                    : avail;
        const QByteArray entryData = compressed.mid(static_cast<int>(dataOff), static_cast<int>(sliceLen));
        if (method == 0u) {
            outRaw = entryData;
            return true;
        }
        if (method == 8u) {
            return inflateRawDeflate(entryData, outRaw, errorOut);
        }
        if (errorOut)
            *errorOut = QStringLiteral("Unsupported PKZIP compression method: %1").arg(method);
        return false;
    }

    // 2. Gzip header (\x1f\x8b)
    if (compressed.size() >= 2 &&
        static_cast<unsigned char>(compressed.at(0)) == 0x1Fu &&
        static_cast<unsigned char>(compressed.at(1)) == 0x8Bu) {
        return gunzipBytes(compressed, outRaw, errorOut);
    }

    // 3. Zlib header (CMF=0x78 and FCHECK passes mod 31)
    if (compressed.size() >= 2 &&
        static_cast<unsigned char>(compressed.at(0)) == 0x78u) {
        const unsigned int hdr =
            (static_cast<unsigned int>(static_cast<unsigned char>(compressed.at(0))) << 8) |
            static_cast<unsigned int>(static_cast<unsigned char>(compressed.at(1)));
        if ((hdr % 31u) == 0u)
            return inflateZlib(compressed, outRaw, errorOut);
    }

    // 4. Fallback: try raw deflate
    return inflateRawDeflate(compressed, outRaw, errorOut);
}

} // namespace duosteam
