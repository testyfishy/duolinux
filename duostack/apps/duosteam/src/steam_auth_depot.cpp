#include "steam_auth_depot.h"
#include "duo_power.h"
#include "pe_inspector.h"
#include "steam_cm_socket.h"
#include "steam_pb_wire.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcessEnvironment>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <mutex>

#if defined(__linux__)
#include <dlfcn.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#endif

namespace duosteam {

namespace {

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

using namespace duosteam::pb;

// ---------------------------------------------------------------------------
// Runtime dlopen("libqrencode.so.4") ABI
// ---------------------------------------------------------------------------
struct QrCodeRaw {
    int version;
    int width;
    unsigned char *data;
};

struct QrEncodeApi {
    QrCodeRaw *(*encodeString)(const char *string, int version, int level, int hint, int casesensitive) = nullptr;
    void (*freeCode)(QrCodeRaw *qrcode) = nullptr;
};

const QrEncodeApi *qrencodeApi() {
    static std::once_flag s_once;
    static QrEncodeApi s_api{};
    static bool s_ok = false;
    std::call_once(s_once, []() {
#if defined(__linux__)
        void *h = ::dlopen("libqrencode.so.4", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            h = ::dlopen("libqrencode.so", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            return;
        bool ok = true;
        ok &= loadSym(h, "QRcode_encodeString", s_api.encodeString);
        ok &= loadSym(h, "QRcode_free", s_api.freeCode);
        if (!ok) {
            ::dlclose(h);
            s_api = QrEncodeApi{};
            return;
        }
        s_ok = true;
#endif
    });
    return s_ok ? &s_api : nullptr;
}

// ---------------------------------------------------------------------------
// Runtime dlopen("libcrypto.so.3") OpenSSL 3 EVP AES-256-GCM ABI
// ---------------------------------------------------------------------------
struct EvpCipher;
struct EvpCipherCtx;
struct EvpMd;

constexpr int kEvpCtrlGcmSetIvlen = 0x09;
constexpr int kEvpCtrlGcmGetTag = 0x10;
constexpr int kEvpCtrlGcmSetTag = 0x11;

struct CryptoApi {
    const EvpCipher *(*aes_256_gcm)() = nullptr;
    const EvpMd *(*sha256)() = nullptr;
    EvpCipherCtx *(*ctx_new)() = nullptr;
    void (*ctx_free)(EvpCipherCtx *) = nullptr;
    int (*encrypt_init)(EvpCipherCtx *, const EvpCipher *, void *, const unsigned char *, const unsigned char *) = nullptr;
    int (*encrypt_update)(EvpCipherCtx *, unsigned char *, int *, const unsigned char *, int) = nullptr;
    int (*encrypt_final)(EvpCipherCtx *, unsigned char *, int *) = nullptr;
    int (*decrypt_init)(EvpCipherCtx *, const EvpCipher *, void *, const unsigned char *, const unsigned char *) = nullptr;
    int (*decrypt_update)(EvpCipherCtx *, unsigned char *, int *, const unsigned char *, int) = nullptr;
    int (*decrypt_final)(EvpCipherCtx *, unsigned char *, int *) = nullptr;
    int (*ctx_ctrl)(EvpCipherCtx *, int, int, void *) = nullptr;
    int (*pbkdf2_hmac)(const char *, int, const unsigned char *, int, int, const EvpMd *, int, unsigned char *) = nullptr;
    int (*rand_bytes)(unsigned char *, int) = nullptr;
};

const CryptoApi *cryptoApi() {
    static std::once_flag s_once;
    static CryptoApi s_api{};
    static bool s_ok = false;
    std::call_once(s_once, []() {
#if defined(__linux__)
        void *h = ::dlopen("libcrypto.so.3", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            h = ::dlopen("libcrypto.so", RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            return;
        bool ok = true;
        ok &= loadSym(h, "EVP_aes_256_gcm", s_api.aes_256_gcm);
        ok &= loadSym(h, "EVP_sha256", s_api.sha256);
        ok &= loadSym(h, "EVP_CIPHER_CTX_new", s_api.ctx_new);
        ok &= loadSym(h, "EVP_CIPHER_CTX_free", s_api.ctx_free);
        ok &= loadSym(h, "EVP_EncryptInit_ex", s_api.encrypt_init);
        ok &= loadSym(h, "EVP_EncryptUpdate", s_api.encrypt_update);
        ok &= loadSym(h, "EVP_EncryptFinal_ex", s_api.encrypt_final);
        ok &= loadSym(h, "EVP_DecryptInit_ex", s_api.decrypt_init);
        ok &= loadSym(h, "EVP_DecryptUpdate", s_api.decrypt_update);
        ok &= loadSym(h, "EVP_DecryptFinal_ex", s_api.decrypt_final);
        ok &= loadSym(h, "EVP_CIPHER_CTX_ctrl", s_api.ctx_ctrl);
        ok &= loadSym(h, "PKCS5_PBKDF2_HMAC", s_api.pbkdf2_hmac);
        ok &= loadSym(h, "RAND_bytes", s_api.rand_bytes);
        if (!ok) {
            ::dlclose(h);
            s_api = CryptoApi{};
            return;
        }
        s_ok = true;
#endif
    });
    return s_ok ? &s_api : nullptr;
}

// ---------------------------------------------------------------------------
// Runtime dlopen("libz.so.1") Raw RFC-1951 Deflate ABI (wbits = -15)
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

struct ZlibApi {
    const char *(*zlibVersion)() = nullptr;
    int (*deflateInit2_)(ZStreamCompat *, int, int, int, int, int, const char *, int) = nullptr;
    int (*deflate)(ZStreamCompat *, int) = nullptr;
    int (*deflateEnd)(ZStreamCompat *) = nullptr;
};

const ZlibApi *zlibApi() {
    static std::once_flag s_once;
    static ZlibApi s_api{};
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
        ok &= loadSym(h, "deflateInit2_", s_api.deflateInit2_);
        ok &= loadSym(h, "deflate", s_api.deflate);
        ok &= loadSym(h, "deflateEnd", s_api.deflateEnd);
        if (!ok) {
            ::dlclose(h);
            s_api = ZlibApi{};
            return;
        }
        s_ok = true;
#endif
    });
    return s_ok ? &s_api : nullptr;
}

QByteArray deviceMachineSeed() {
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
        seed = "duosteam-sm6125-fallback-id";
#if defined(__linux__)
    seed.append(":uid=");
    seed.append(QByteArray::number(static_cast<qulonglong>(::getuid())));
#endif
    seed.append(":DuoSteam-SessionVault-v2");
    return seed;
}

void secureWipeByteArray(QByteArray &ba) {
    if (!ba.isEmpty()) {
        volatile char *p = ba.data();
        for (int i = 0; i < ba.size(); ++i)
            p[i] = 0;
    }
    ba.clear();
}

void secureWipeString(QString &s) {
    if (!s.isEmpty()) {
        volatile ushort *p = reinterpret_cast<volatile ushort *>(s.data());
        for (int i = 0; i < s.size(); ++i)
            p[i] = 0;
    }
    s.clear();
}

struct JwtClaims {
    QString sub;
    QStringList aud;
    qint64 exp = 0;
    qint64 iat = 0;
};

JwtClaims decodeJwtPayload(const QString &jwt) {
    JwtClaims out;
    const QStringList parts = jwt.split(QLatin1Char('.'));
    if (parts.size() < 2)
        return out;
    QByteArray payloadB64 = parts.at(1).toLatin1();
    const QByteArray decoded = QByteArray::fromBase64(payloadB64, QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    const QJsonDocument doc = QJsonDocument::fromJson(decoded);
    if (!doc.isObject())
        return out;
    const QJsonObject o = doc.object();
    out.sub = o.value(QStringLiteral("sub")).toString().trimmed();
    if (out.sub.isEmpty() && o.value(QStringLiteral("sub")).isDouble())
        out.sub = QString::number(o.value(QStringLiteral("sub")).toVariant().toULongLong());
    const QJsonValue audVal = o.value(QStringLiteral("aud"));
    if (audVal.isArray()) {
        for (const QJsonValue &v : audVal.toArray()) {
            const QString s = v.toString().trimmed();
            if (!s.isEmpty())
                out.aud.append(s);
        }
    } else if (audVal.isString()) {
        const QString s = audVal.toString().trimmed();
        if (!s.isEmpty())
            out.aud.append(s);
    }
    out.exp = o.value(QStringLiteral("exp")).toVariant().toLongLong();
    out.iat = o.value(QStringLiteral("iat")).toVariant().toLongLong();
    return out;
}

QString sanitizeDirName(const QString &title, quint32 appId) {
    QString out;
    out.reserve(title.size());
    for (const QChar c : title) {
        if (c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_'))
            out.append(c);
    }
    out = out.trimmed().simplified();
    if (out.isEmpty())
        out = QStringLiteral("app_%1").arg(appId);
    return out;
}

QString runtimeTmpfsDir() {
    QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (base.isEmpty())
        base = QStringLiteral("/tmp");
#if defined(__linux__)
    return base + QStringLiteral("/duosteam-dd-%1").arg(static_cast<qulonglong>(::getuid()));
#else
    return base + QStringLiteral("/duosteam-dd");
#endif
}

bool setProcessCpuAffinity(qint64 pid, bool throttleToA53) {
#if defined(__linux__)
    if (pid <= 0)
        return false;
    cpu_set_t set;
    CPU_ZERO(&set);
    if (throttleToA53) {
        // Pin to Cortex-A53 little cores (0-3) while a game runs on A73 (4-7)
        for (int cpu = 0; cpu < 4; ++cpu)
            CPU_SET(cpu, &set);
    } else {
        // Unpin across all 8 cores (0-7) when idle -> 2.07x faster DepotDownloader!
        for (int cpu = 0; cpu < 8; ++cpu)
            CPU_SET(cpu, &set);
    }
    return ::sched_setaffinity(static_cast<pid_t>(pid), sizeof(set), &set) == 0;
#else
    Q_UNUSED(pid);
    Q_UNUSED(throttleToA53);
    return false;
#endif
}

} // namespace

SteamAuthDepotManager::SteamAuthDepotManager(SteamLibrary *lib, QObject *parent)
    : QObject(parent),
      m_lib(lib),
      m_nam(new QNetworkAccessManager(this)),
      m_qrPollTimer(new QTimer(this)),
      m_speedTimer(new QTimer(this)) {
    m_qrPollTimer->setSingleShot(false);
    connect(m_qrPollTimer, &QTimer::timeout, this, &SteamAuthDepotManager::pollQrAuthStatus);

    m_speedTimer->setInterval(500);
    connect(m_speedTimer, &QTimer::timeout, this, &SteamAuthDepotManager::sampleActiveDownloadSpeed);

    loadPersistedQueue();
    restoreOrValidateSession();
}

SteamAuthDepotManager::~SteamAuthDepotManager() {
    m_qrPollTimer->stop();
    m_speedTimer->stop();
    m_refreshInFlight = false;
    m_pendingRefreshCallbacks.clear();
    if (m_authCm) {
        m_authCm->disconnect(this);
        m_authCm->disconnectFromCm();
    }
    if (m_dlProc) {
        m_dlProc->disconnect(this);
        m_dlProc->terminate();
        if (!m_dlProc->waitForFinished(400))
            m_dlProc->kill();
    }
    secureWipeString(m_refreshToken);
    secureWipeString(m_accessToken);
    cleanupTmpfsAccountConfigDir();
    duoshared::syncDownloadKeepAwakePid(false);
}

QString SteamAuthDepotManager::sessionVaultPath() {
    return SteamLibrary::configDir() + QStringLiteral("/session.vault");
}

qint64 SteamAuthDepotManager::freeBytesForPath(const QString &dirPath) {
#if defined(__linux__)
    QString probe = QDir::cleanPath(dirPath);
    while (!probe.isEmpty() && !QFileInfo::exists(probe)) {
        const QString parent = QFileInfo(probe).absolutePath();
        if (parent == probe)
            break;
        probe = parent;
    }
    if (probe.isEmpty())
        probe = QStringLiteral("/");
    struct statvfs st {};
    if (::statvfs(probe.toUtf8().constData(), &st) == 0)
        return static_cast<qint64>(st.f_bavail) * static_cast<qint64>(st.f_frsize);
    return -1;
#else
    Q_UNUSED(dirPath);
    return -1;
#endif
}

void SteamAuthDepotManager::setAuthApiBaseUrl(const QString &baseUrl) {
    m_authApiBaseOverride = baseUrl.trimmed();
    while (m_authApiBaseOverride.endsWith(QLatin1Char('/')))
        m_authApiBaseOverride.chop(1);
}

void SteamAuthDepotManager::setCmWsUrlOverride(const QString &wsUrl) {
    m_cmWsUrlOverride = wsUrl.trimmed();
}

QString SteamAuthDepotManager::authApiBaseUrl() const {
    if (!m_authApiBaseOverride.isEmpty())
        return m_authApiBaseOverride;
    QString base = m_lib ? m_lib->config().steamApiBaseUrl.trimmed() : QStringLiteral("https://api.steampowered.com");
    if (base.isEmpty())
        base = QStringLiteral("https://api.steampowered.com");
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    return base;
}

QString SteamAuthDepotManager::resolveDepotDownloaderBinary() const {
    const QString configured = m_lib ? m_lib->config().depotDownloaderCmd.trimmed() : QString();
    if (!configured.isEmpty()) {
        if (QFileInfo::exists(configured))
            return configured;
        const QString found = QStandardPaths::findExecutable(configured);
        if (!found.isEmpty())
            return found;
        return configured;
    }
    static const QStringList kCandidates = {
        QStringLiteral("/usr/local/bin/DepotDownloader"),
        QStringLiteral("/usr/local/bin/depotdownloader"),
        QStringLiteral("/opt/duosteam/DepotDownloader/DepotDownloader"),
    };
    for (const QString &c : kCandidates) {
        if (QFileInfo::exists(c))
            return c;
    }
    return QStandardPaths::findExecutable(QStringLiteral("DepotDownloader"));
}

bool SteamAuthDepotManager::isDepotDownloaderAvailable() const {
    const QString bin = resolveDepotDownloaderBinary();
    return !bin.isEmpty() && QFileInfo::exists(bin);
}

bool SteamAuthDepotManager::isSignedIn() const {
    return m_signedIn && !m_refreshToken.isEmpty() && m_lib && m_lib->account().authenticated;
}

bool SteamAuthDepotManager::isOfflineCachedSession() const {
    return isSignedIn() && m_lib && m_lib->account().offlineCachedSession;
}

bool SteamAuthDepotManager::cmCredentials(QString &outSteamId64,
                                          QString &outAccountName,
                                          QString &outRefreshToken) const {
    outSteamId64.clear();
    outAccountName.clear();
    outRefreshToken.clear();
    if (!isSignedIn() || m_refreshToken.isEmpty() || !m_lib)
        return false;
    const SteamAccountState acc = m_lib->account();
    if (acc.steamId64.trimmed().isEmpty())
        return false;
    outSteamId64 = acc.steamId64.trimmed();
    outAccountName = acc.accountName.trimmed();
    outRefreshToken = m_refreshToken;
    return true;
}

bool SteamAuthDepotManager::isSteamClientRefreshToken(const QString &jwt) {
    const JwtClaims claims = decodeJwtPayload(jwt);
    return claims.aud.contains(QStringLiteral("client"));
}

QString SteamAuthDepotManager::sanitizeDownloaderLogLine(const QString &line) {
    QString out = line.trimmed();
    if (out.isEmpty())
        return out;
    // Redact JWTs (header.payload.signature) so refresh/access tokens never reach logs or UI
    static const QRegularExpression jwtRe(
        QStringLiteral(R"(\beyJ[A-Za-z0-9_-]{6,}\.[A-Za-z0-9_-]{6,}(?:\.[A-Za-z0-9_-]{4,})?\b)"));
    out.replace(jwtRe, QStringLiteral("<redacted-token>"));
    static const QRegularExpression secretKvRe(
        QStringLiteral(R"((access_token|refresh_token|password|guard_data)\s*([:=])\s*\S+)"),
        QRegularExpression::CaseInsensitiveOption);
    out.replace(secretKvRe, QStringLiteral("\\1\\2<redacted>"));
    return out;
}

// ---------------------------------------------------------------------------
// P1A: Native libqrencode.so.4 QR Matrix Encoder
// ---------------------------------------------------------------------------
bool SteamAuthDepotManager::encodeQrMatrix(const QString &text, int &outWidth, QByteArray &outModules) {
    outWidth = 0;
    outModules.clear();
    if (text.isEmpty())
        return false;

    const QrEncodeApi *api = qrencodeApi();
    if (!api)
        return false;

    const QByteArray utf8 = text.toUtf8();
    // level=1 (QR_ECLEVEL_M), hint=2 (QR_MODE_8), casesensitive=1
    QrCodeRaw *qr = api->encodeString(utf8.constData(), 0, 1, 2, 1);
    if (!qr || qr->width <= 0 || !qr->data) {
        if (qr)
            api->freeCode(qr);
        return false;
    }

    const int n = qr->width * qr->width;
    outWidth = qr->width;
    outModules.resize(n);
    for (int i = 0; i < n; ++i)
        outModules[i] = (qr->data[i] & 0x01u) ? 1 : 0;

    api->freeCode(qr);
    return true;
}

QByteArray SteamAuthDepotManager::encodeProtobufFormBody(const QByteArray &pbBytes) {
    // Qt6 QUrlQuery::toString(QUrl::FullyEncoded) leaves '+' unencoded (sub-delim),
    // which Steam's application/x-www-form-urlencoded parser decodes as SPACE (0x20),
    // corrupting Base64 into HTTP 400 "Invalid input_protobuf_encoded parameter"!
    // QUrl::toPercentEncoding encodes '+', '/', and '=' into %2B, %2F, and %3D.
    return QByteArrayLiteral("input_protobuf_encoded=") + QUrl::toPercentEncoding(pbBytes.toBase64());
}

// ---------------------------------------------------------------------------
// P1B: 0600 AES-256-GCM Encrypted Session Vault (libcrypto.so.3)
// ---------------------------------------------------------------------------
bool SteamAuthDepotManager::saveSessionVault() const {
    if (!m_lib || m_refreshToken.isEmpty())
        return false;
    const CryptoApi *api = cryptoApi();
    if (!api)
        return false;

    const SteamAccountState acc = m_lib->account();
    QJsonObject payload;
    payload.insert(QStringLiteral("refreshToken"), m_refreshToken);
    payload.insert(QStringLiteral("accessToken"), m_accessToken);
    payload.insert(QStringLiteral("accountName"), acc.accountName);
    payload.insert(QStringLiteral("steamId64"), acc.steamId64);
    payload.insert(QStringLiteral("personaName"), acc.personaName);
    payload.insert(QStringLiteral("avatarUrl"), acc.avatarUrl);
    payload.insert(QStringLiteral("lastValidatedEpochMs"), acc.lastValidatedEpochMs);
    payload.insert(QStringLiteral("refreshTokenExpiresEpoch"), acc.refreshTokenExpiresEpoch);
    payload.insert(QStringLiteral("accessTokenExpiresEpoch"), acc.accessTokenExpiresEpoch);

    QByteArray plain = QJsonDocument(payload).toJson(QJsonDocument::Compact);

    unsigned char salt[16]{};
    unsigned char iv[12]{};
    unsigned char key[32]{};
    unsigned char tag[16]{};

    if (api->rand_bytes(salt, sizeof(salt)) != 1 || api->rand_bytes(iv, sizeof(iv)) != 1) {
        // Fallback CSPRNG from QRandomGenerator::system()
        for (unsigned char &b : salt)
            b = static_cast<unsigned char>(QRandomGenerator::system()->generate() & 0xFFu);
        for (unsigned char &b : iv)
            b = static_cast<unsigned char>(QRandomGenerator::system()->generate() & 0xFFu);
    }

    const QByteArray seed = deviceMachineSeed();
    if (api->pbkdf2_hmac(seed.constData(), static_cast<int>(seed.size()),
                         salt, sizeof(salt), 100000, api->sha256(), sizeof(key), key) != 1) {
        secureWipeByteArray(plain);
        return false;
    }

    EvpCipherCtx *ctx = api->ctx_new();
    if (!ctx) {
        std::memset(key, 0, sizeof(key));
        secureWipeByteArray(plain);
        return false;
    }

    QByteArray cipher(plain.size() + 16, Qt::Uninitialized);
    int len1 = 0;
    int len2 = 0;
    bool ok = (api->encrypt_init(ctx, api->aes_256_gcm(), nullptr, nullptr, nullptr) == 1) &&
              (api->ctx_ctrl(ctx, kEvpCtrlGcmSetIvlen, sizeof(iv), nullptr) == 1) &&
              (api->encrypt_init(ctx, nullptr, nullptr, key, iv) == 1) &&
              (api->encrypt_update(ctx, reinterpret_cast<unsigned char *>(cipher.data()), &len1,
                                   reinterpret_cast<const unsigned char *>(plain.constData()),
                                   static_cast<int>(plain.size())) == 1) &&
              (api->encrypt_final(ctx, reinterpret_cast<unsigned char *>(cipher.data()) + len1, &len2) == 1) &&
              (api->ctx_ctrl(ctx, kEvpCtrlGcmGetTag, sizeof(tag), tag) == 1);

    api->ctx_free(ctx);
    std::memset(key, 0, sizeof(key));
    secureWipeByteArray(plain);

    if (!ok)
        return false;
    cipher.resize(len1 + len2);

    QByteArray blob;
    blob.reserve(4 + 16 + 12 + 16 + cipher.size());
    blob.append("DSV2", 4);
    blob.append(reinterpret_cast<const char *>(salt), sizeof(salt));
    blob.append(reinterpret_cast<const char *>(iv), sizeof(iv));
    blob.append(reinterpret_cast<const char *>(tag), sizeof(tag));
    blob.append(cipher);

    const QString path = sessionVaultPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
#if defined(__linux__)
    ::chmod(QFileInfo(path).absolutePath().toUtf8().constData(), 0700);
#endif
    QSaveFile sf(path);
    if (!sf.open(QIODevice::WriteOnly))
        return false;
    sf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (sf.write(blob) != blob.size() || !sf.commit())
        return false;
#if defined(__linux__)
    ::chmod(path.toUtf8().constData(), 0600);
#endif
    return true;
}

void SteamAuthDepotManager::waitForTokenRefreshIfNeeded(std::function<void()> onReady) {
    if (!onReady)
        return;
    if (!m_refreshInFlight) {
        onReady();
        return;
    }
    // Serialize SteamCloudManager CM logon behind any active token refresh so DuoSteam never
    // opens two competing authenticated CM sessions with the same refresh_token simultaneously.
    m_pendingRefreshCallbacks.append([cb = std::move(onReady)](bool) { cb(); });
}

void SteamAuthDepotManager::triggerRealSteamAuthBridgeAsync() const {
    // Do NOT replay DuoSteam's Linux SteamClient refresh_token into Windows Wine steam.exe on
    // routine vault saves — cross-OS token replay (Linux -203 vs Win10 16 with differing machine_id)
    // triggers Valve's Steam Guard session revocation (EResult=15 AccessDenied).
    // Real-Steam DRM bridging is invoked strictly on demand by duosteam-run when explicitly needed.
    if (!qEnvironmentVariableIsSet("DUOSTEAM_FORCE_EAGER_REAL_BRIDGE"))
        return;
    if (qEnvironmentVariableIsSet("DUOSTEAM_DISABLE_REAL_BRIDGE"))
        return;
    const QString ctlBin = QStringLiteral("/usr/local/libexec/duosteam-real-ctl");
    if (!QFileInfo::exists(ctlBin))
        return;
    const QString vaultPath = sessionVaultPath();
    if (!QFileInfo::exists(vaultPath))
        return;
    QString realPrefix = qEnvironmentVariable("DUOSTEAM_REAL_PREFIX").trimmed();
    if (realPrefix.isEmpty())
        realPrefix = QDir::homePath() + QStringLiteral("/.local/share/duosteam/steam-real-prefix");
    const QString steamDir = realPrefix + QStringLiteral("/drive_c/Program Files (x86)/Steam");
    if (!QFileInfo::exists(steamDir + QStringLiteral("/steam.exe")) &&
        !QFileInfo::exists(steamDir + QStringLiteral("/Steam.exe"))) {
        return;
    }
    // Zero secrets in argv/env: duosteam-real-ctl reads session.vault and seals via stdin-only DPAPI helper.
    QProcess::startDetached(ctlBin, {
        QStringLiteral("bridge-auth"),
        QStringLiteral("--prefix"), realPrefix,
        QStringLiteral("--vault"), vaultPath,
        QStringLiteral("--force"),
    });
}

bool SteamAuthDepotManager::loadSessionVault(QString &outRefreshToken,
                                             QString &outAccessToken,
                                             SteamAccountState &outAccount) const {
    outRefreshToken.clear();
    outAccessToken.clear();
    outAccount = SteamAccountState{};

    const QString path = sessionVaultPath();
    QFile f(path);
    if (!f.exists() || !f.open(QIODevice::ReadOnly))
        return false;
    const QByteArray blob = f.readAll();
    f.close();

    // Format: "DSV2" (4) + salt (16) + iv (12) + tag (16) + ciphertext (>= 2)
    if (blob.size() < 4 + 16 + 12 + 16 + 2 || blob.left(4) != QByteArrayLiteral("DSV2"))
        return false;

    const CryptoApi *api = cryptoApi();
    if (!api)
        return false;

    const auto *raw = reinterpret_cast<const unsigned char *>(blob.constData());
    const unsigned char *salt = raw + 4;
    const unsigned char *iv = raw + 20;
    unsigned char tag[16]{};
    std::memcpy(tag, raw + 32, 16);
    const unsigned char *cipher = raw + 48;
    const int cipherLen = static_cast<int>(blob.size()) - 48;

    unsigned char key[32]{};
    const QByteArray seed = deviceMachineSeed();
    if (api->pbkdf2_hmac(seed.constData(), static_cast<int>(seed.size()),
                         salt, 16, 100000, api->sha256(), sizeof(key), key) != 1) {
        return false;
    }

    EvpCipherCtx *ctx = api->ctx_new();
    if (!ctx) {
        std::memset(key, 0, sizeof(key));
        return false;
    }

    QByteArray plain(cipherLen + 16, Qt::Uninitialized);
    int len1 = 0;
    int len2 = 0;
    bool ok = (api->decrypt_init(ctx, api->aes_256_gcm(), nullptr, nullptr, nullptr) == 1) &&
              (api->ctx_ctrl(ctx, kEvpCtrlGcmSetIvlen, 12, nullptr) == 1) &&
              (api->decrypt_init(ctx, nullptr, nullptr, key, iv) == 1) &&
              (api->decrypt_update(ctx, reinterpret_cast<unsigned char *>(plain.data()), &len1, cipher, cipherLen) == 1) &&
              (api->ctx_ctrl(ctx, kEvpCtrlGcmSetTag, 16, tag) == 1) &&
              (api->decrypt_final(ctx, reinterpret_cast<unsigned char *>(plain.data()) + len1, &len2) == 1);

    api->ctx_free(ctx);
    std::memset(key, 0, sizeof(key));
    if (!ok) {
        secureWipeByteArray(plain);
        return false;
    }

    plain.resize(len1 + len2);
    const QJsonDocument doc = QJsonDocument::fromJson(plain);
    secureWipeByteArray(plain);
    if (!doc.isObject())
        return false;

    const QJsonObject o = doc.object();
    outRefreshToken = o.value(QStringLiteral("refreshToken")).toString().trimmed();
    outAccessToken = o.value(QStringLiteral("accessToken")).toString().trimmed();
    if (outRefreshToken.isEmpty())
        return false;

    outAccount.accountName = o.value(QStringLiteral("accountName")).toString();
    outAccount.steamId64 = o.value(QStringLiteral("steamId64")).toString();
    outAccount.personaName = o.value(QStringLiteral("personaName")).toString();
    outAccount.avatarUrl = o.value(QStringLiteral("avatarUrl")).toString();
    outAccount.lastValidatedEpochMs = o.value(QStringLiteral("lastValidatedEpochMs")).toVariant().toLongLong();
    outAccount.refreshTokenExpiresEpoch = o.value(QStringLiteral("refreshTokenExpiresEpoch")).toVariant().toLongLong();
    outAccount.accessTokenExpiresEpoch = o.value(QStringLiteral("accessTokenExpiresEpoch")).toVariant().toLongLong();
    outAccount.authenticated = true;
    return true;
}

void SteamAuthDepotManager::wipeSessionVaultAndMemory() {
    secureWipeString(m_refreshToken);
    secureWipeString(m_accessToken);
    m_signedIn = false;

    const QString path = sessionVaultPath();
    if (QFileInfo::exists(path)) {
        QFile f(path);
        const qint64 sz = f.size();
        if (sz > 0 && f.open(QIODevice::ReadWrite)) {
            f.write(QByteArray(static_cast<int>(std::min<qint64>(sz, 65536)), '\0'));
            f.flush();
            f.close();
        }
        QFile::remove(path);
    }
    cleanupTmpfsAccountConfigDir();
}

void SteamAuthDepotManager::handleGenuineSessionRevocation(const QString &reason) {
    m_refreshInFlight = false;
    if (m_authCm)
        m_authCm->disconnectFromCm();
    m_sessionNotice = reason;
    wipeSessionVaultAndMemory();
    if (m_lib) {
        SteamAccountState empty;
        m_lib->setAccount(empty);
    }
    // Emit signedOut() BEFORE sessionExpired() so cleanup runs first and never hides m_gateStatusLabel.
    Q_EMIT signedOut();
    Q_EMIT sessionExpired(m_sessionNotice);
    Q_EMIT authStatusChanged(false, m_sessionNotice);
}

void SteamAuthDepotManager::completeTokenRefreshCallbacks(bool ok) {
    auto callbacks = std::move(m_pendingRefreshCallbacks);
    m_pendingRefreshCallbacks.clear();
    for (auto &cb : callbacks) {
        if (cb)
            cb(ok);
    }
}

void SteamAuthDepotManager::restoreOrValidateSession() {
    if (!m_lib)
        return;

    QString rt;
    QString at;
    SteamAccountState vaultAcc;
    if (!loadSessionVault(rt, at, vaultAcc)) {
        m_signedIn = false;
        SteamAccountState cur = m_lib->account();
        if (cur.authenticated) {
            cur.authenticated = false;
            cur.offlineCachedSession = false;
            m_lib->setAccount(cur);
        }
        return;
    }

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const JwtClaims rtClaims = decodeJwtPayload(rt);
    const JwtClaims atClaims = decodeJwtPayload(at);
    const qint64 rtExp = (rtClaims.exp > 0) ? rtClaims.exp : vaultAcc.refreshTokenExpiresEpoch;
    const qint64 atExp = (atClaims.exp > 0) ? atClaims.exp : vaultAcc.accessTokenExpiresEpoch;

    if (rtExp > 0 && rtExp <= nowSec) {
        handleGenuineSessionRevocation(QStringLiteral("Session expired. Sign in again."));
        return;
    }

    // Steam CM / DepotDownloader requires k_EAuthTokenPlatformType_SteamClient (aud contains "client").
    // Automatically invalidate legacy web-only ("web") tokens so the user gets a fresh SteamClient QR session.
    if (!isSteamClientRefreshToken(rt)) {
        qWarning() << "[DuoSteam] Existing session.vault refresh token lacks 'client' audience; requiring fresh QR sign-in.";
        handleGenuineSessionRevocation(QStringLiteral("Please sign in again with QR code"));
        return;
    }

    m_sessionNotice.clear();
    m_refreshToken = rt;
    m_accessToken = at;
    m_signedIn = true;

    const bool accessTokenFresh = !m_accessToken.isEmpty() && (atExp > nowSec + 3600);

    SteamAccountState merged = m_lib->account();
    merged.accountName = vaultAcc.accountName;
    merged.steamId64 = !vaultAcc.steamId64.isEmpty() ? vaultAcc.steamId64 : rtClaims.sub;
    if (!vaultAcc.personaName.isEmpty())
        merged.personaName = vaultAcc.personaName;
    if (!vaultAcc.avatarUrl.isEmpty())
        merged.avatarUrl = vaultAcc.avatarUrl;
    merged.authenticated = true;
    merged.offlineCachedSession = !accessTokenFresh;
    merged.lastValidatedEpochMs = vaultAcc.lastValidatedEpochMs;
    merged.refreshTokenExpiresEpoch = rtExp;
    merged.accessTokenExpiresEpoch = atExp;
    m_lib->setAccount(merged);

    if (accessTokenFresh) {
        // Fresh access_token (> 1h left): mark signed in immediately without hammering Steam APIs on launch!
        return;
    }

    // Access token is empty, expired, or nearing expiry (<= 1h left): defer silent Steam CM refresh to the
    // next event-loop tick so UI signal connections and any test overrides finish wiring first.
    QPointer<SteamAuthDepotManager> self(this);
    QTimer::singleShot(0, this, [self]() {
        if (self && self->m_signedIn && !self->m_refreshToken.isEmpty())
            self->refreshAccessTokenAsync(true);
    });
}

// ---------------------------------------------------------------------------
// P1A: Native Steam IAuthenticationService QR Auth Flow
// ---------------------------------------------------------------------------
void SteamAuthDepotManager::beginQrAuth() {
    cancelQrAuth();
    m_sessionNotice.clear();

    m_qrAuthActive = true;
    m_qrPollInFlight = false;
    m_qrConsecutiveErrors = 0;
    m_qrRemoteInteractionSeen = false;
    m_activeChallenge = QrAuthChallenge{};

    // CAuthentication_BeginAuthSessionViaQR_Request (steammessages_auth.steamclient.proto):
    //   EAuthTokenPlatformType: 1 = k_EAuthTokenPlatformType_SteamClient (REQUIRED for Steam CM / DepotDownloader!)
    //                           2 = k_EAuthTokenPlatformType_WebBrowser (rejected by Steam CM with InvalidPassword!)
    constexpr quint64 kPlatformSteamClient = 1;

    QByteArray devDetails;
    pbAppendString(devDetails, 1, QStringLiteral("DuoSteam (Retroid Pocket Duo)"));
    pbAppendVarintField(devDetails, 2, kPlatformSteamClient); // CAuthentication_DeviceDetails.platform_type = SteamClient
    pbAppendVarintField(devDetails, 3, static_cast<quint64>(static_cast<qint64>(-203))); // Linux
    pbAppendVarintField(devDetails, 4, 528); // Handheld
    pbAppendBytes(devDetails, 6, SteamCmSocket::buildDeviceMachineId()); // Deterministic Valve binary VDF machine_id
    pbAppendVarintField(devDetails, 7, 1); // EAuthTokenAppType = SteamClient

    QByteArray reqPb;
    pbAppendString(reqPb, 1, QStringLiteral("DuoSteam (Retroid Pocket Duo)"));
    pbAppendVarintField(reqPb, 2, kPlatformSteamClient); // CAuthentication_BeginAuthSessionViaQR_Request.platform_type = SteamClient
    pbAppendBytes(reqPb, 3, devDetails);
    pbAppendString(reqPb, 4, QStringLiteral("Client"));

    QUrl url(authApiBaseUrl() + QStringLiteral("/IAuthenticationService/BeginAuthSessionViaQR/v1/"));
    QNetworkRequest req(url);
    req.setTransferTimeout(12000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    req.setRawHeader("User-Agent", "DuoSteam/2.0");

    const QByteArray postData = encodeProtobufFormBody(reqPb);

    Q_EMIT authStatusChanged(false, QStringLiteral("Connecting..."));

    QNetworkReply *reply = m_nam->post(req, postData);
    QPointer<SteamAuthDepotManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply]() {
        const auto netErr = reply->error();
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const int eresult = reply->rawHeader("X-eresult").toInt();
        const QString errStr = reply->errorString();
        const QByteArray raw = reply->readAll();
        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        reply->deleteLater();
        if (!self || !self->m_qrAuthActive)
            return;

        if (netErr != QNetworkReply::NoError || httpCode >= 400 || raw.isEmpty()) {
            qWarning() << "[DuoSteam] BeginAuthSessionViaQR failed:"
                       << "http=" << httpCode << "eresult=" << eresult
                       << "err=" << errStr << "body=" << raw.left(200);
            self->m_qrAuthActive = false;
            Q_EMIT self->authStatusChanged(false, QStringLiteral("Sign-in failed: %1").arg(errStr));
            return;
        }

        QrAuthChallenge ch;
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        ch.createdAtEpochMs = nowMs;
        ch.expiresAtEpochMs = nowMs + 120000; // Steam QR TTL ~120s
        ch.pollIntervalSec = 5.0;

        if (contentType.contains(QLatin1String("json")) || raw.trimmed().startsWith('{')) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            const QJsonObject resp = doc.object().contains(QStringLiteral("response"))
                                         ? doc.object().value(QStringLiteral("response")).toObject()
                                         : doc.object();
            ch.clientId = resp.value(QStringLiteral("client_id")).toVariant().toULongLong();
            if (ch.clientId == 0)
                ch.clientId = resp.value(QStringLiteral("client_id")).toString().toULongLong();
            ch.challengeUrl = resp.value(QStringLiteral("challenge_url")).toString().trimmed();
            ch.requestId = QByteArray::fromBase64(resp.value(QStringLiteral("request_id")).toString().toLatin1());
            const double iv = resp.value(QStringLiteral("interval")).toDouble(5.0);
            if (iv > 0.2)
                ch.pollIntervalSec = std::clamp(iv, 0.5, 10.0);
        } else {
            const QVector<PbField> fields = pbDecodeMessage(raw);
            for (const PbField &f : fields) {
                if (f.fieldNum == 1 && f.wireType == 0)
                    ch.clientId = f.varintVal;
                else if (f.fieldNum == 2 && f.wireType == 2)
                    ch.challengeUrl = QString::fromUtf8(f.bytesVal).trimmed();
                else if (f.fieldNum == 3 && f.wireType == 2)
                    ch.requestId = f.bytesVal;
                else if (f.fieldNum == 4 && f.wireType == 5) {
                    const float iv = fixed32ToFloat(f.fixed32Val);
                    if (iv > 0.2f)
                        ch.pollIntervalSec = std::clamp(static_cast<double>(iv), 0.5, 10.0);
                }
            }
        }

        if (ch.challengeUrl.isEmpty() || ch.clientId == 0) {
            self->m_qrAuthActive = false;
            Q_EMIT self->authStatusChanged(false, QStringLiteral("Invalid QR response."));
            return;
        }

        encodeQrMatrix(ch.challengeUrl, ch.qrWidth, ch.qrModules);
        self->m_activeChallenge = ch;
        self->m_qrPollTimer->start(static_cast<int>(std::round(ch.pollIntervalSec * 1000.0)));
        Q_EMIT self->qrChallengeReady(ch);
        Q_EMIT self->authStatusChanged(false, QString());
    });
}

void SteamAuthDepotManager::cancelQrAuth() {
    m_qrAuthActive = false;
    m_qrPollInFlight = false;
    m_qrAutoRefreshCount = 0;
    m_qrConsecutiveErrors = 0;
    m_qrRemoteInteractionSeen = false;
    m_qrPollTimer->stop();
    m_activeChallenge = QrAuthChallenge{};
}

void SteamAuthDepotManager::pollQrAuthStatus() {
    if (!m_qrAuthActive || m_qrPollInFlight || m_activeChallenge.clientId == 0)
        return;

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (m_activeChallenge.expiresAtEpochMs > 0 && nowMs >= m_activeChallenge.expiresAtEpochMs) {
        if (m_qrAutoRefreshCount < 3) {
            ++m_qrAutoRefreshCount;
            const int savedCount = m_qrAutoRefreshCount;
            beginQrAuth();
            m_qrAutoRefreshCount = savedCount;
            return;
        }
        cancelQrAuth();
        Q_EMIT qrChallengeExpired();
        Q_EMIT authStatusChanged(false, QStringLiteral("QR code expired"));
        return;
    }

    m_qrPollInFlight = true;
    QByteArray reqPb;
    pbAppendVarintField(reqPb, 1, m_activeChallenge.clientId);
    pbAppendBytes(reqPb, 2, m_activeChallenge.requestId);

    QUrl url(authApiBaseUrl() + QStringLiteral("/IAuthenticationService/PollAuthSessionStatus/v1/"));
    QNetworkRequest req(url);
    req.setTransferTimeout(10000);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    req.setRawHeader("User-Agent", "DuoSteam/2.0");

    const QByteArray postData = encodeProtobufFormBody(reqPb);

    QNetworkReply *reply = m_nam->post(req, postData);
    QPointer<SteamAuthDepotManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply]() {
        const auto netErr = reply->error();
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = reply->errorString();
        const QByteArray raw = reply->readAll();
        const QString contentType = reply->header(QNetworkRequest::ContentTypeHeader).toString().toLower();
        const int eresult = reply->rawHeader("X-eresult").toInt();
        const QString steamErrMsg = QString::fromUtf8(reply->rawHeader("X-error_message")).trimmed();
        reply->deleteLater();
        if (!self)
            return;
        self->m_qrPollInFlight = false;
        if (!self->m_qrAuthActive)
            return;

        if (netErr != QNetworkReply::NoError || httpCode >= 400) {
            qWarning() << "[DuoSteam] PollAuthSessionStatus error:"
                       << "http=" << httpCode << "netErr=" << netErr
                       << "eresult=" << eresult << "msg=" << errStr
                       << "body=" << raw.left(200);
            ++self->m_qrConsecutiveErrors;
            Q_EMIT self->qrPollCompleted(httpCode, eresult, false);
            if (self->m_qrConsecutiveErrors >= 3) {
                Q_EMIT self->authStatusChanged(false, QStringLiteral("Connection error — tap Refresh"));
            }
            return;
        }

        // EResult 27 = Expired, 42 = NoMatch
        if (eresult == 27 || eresult == 42) {
            qWarning() << "[DuoSteam] PollAuthSessionStatus session expired/no-match (eresult=" << eresult << "), refreshing QR";
            Q_EMIT self->qrPollCompleted(httpCode, eresult, false);
            if (self->m_qrAutoRefreshCount < 3) {
                ++self->m_qrAutoRefreshCount;
                const int savedCount = self->m_qrAutoRefreshCount;
                self->beginQrAuth();
                self->m_qrAutoRefreshCount = savedCount;
            } else {
                self->cancelQrAuth();
                Q_EMIT self->qrChallengeExpired();
                Q_EMIT self->authStatusChanged(false, QStringLiteral("QR code expired — tap Refresh"));
            }
            return;
        }

        if (eresult != 0 && eresult != 1) {
            qWarning() << "[DuoSteam] PollAuthSessionStatus Steam eresult failure:"
                       << eresult << steamErrMsg;
            ++self->m_qrConsecutiveErrors;
            Q_EMIT self->qrPollCompleted(httpCode, eresult, false);
            if (self->m_qrConsecutiveErrors >= 3) {
                Q_EMIT self->authStatusChanged(false, QStringLiteral("Connection error — tap Refresh"));
            }
            return;
        }

        const bool hadErrorBanner = (self->m_qrConsecutiveErrors >= 3);
        self->m_qrConsecutiveErrors = 0;

        quint64 newClientId = 0;
        QString newChallengeUrl;
        QString refreshToken;
        QString accessToken;
        QString accountName;
        bool hadRemoteInteraction = false;

        if (contentType.contains(QLatin1String("json")) || raw.trimmed().startsWith('{')) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw);
            const QJsonObject resp = doc.object().contains(QStringLiteral("response"))
                                         ? doc.object().value(QStringLiteral("response")).toObject()
                                         : doc.object();
            newClientId = resp.value(QStringLiteral("new_client_id")).toVariant().toULongLong();
            if (newClientId == 0)
                newClientId = resp.value(QStringLiteral("new_client_id")).toString().toULongLong();
            newChallengeUrl = resp.value(QStringLiteral("new_challenge_url")).toString().trimmed();
            refreshToken = resp.value(QStringLiteral("refresh_token")).toString().trimmed();
            accessToken = resp.value(QStringLiteral("access_token")).toString().trimmed();
            hadRemoteInteraction = resp.value(QStringLiteral("had_remote_interaction")).toBool(false);
            accountName = resp.value(QStringLiteral("account_name")).toString().trimmed();
        } else {
            const QVector<PbField> fields = pbDecodeMessage(raw);
            for (const PbField &f : fields) {
                if (f.fieldNum == 1 && f.wireType == 0)
                    newClientId = f.varintVal;
                else if (f.fieldNum == 2 && f.wireType == 2)
                    newChallengeUrl = QString::fromUtf8(f.bytesVal).trimmed();
                else if (f.fieldNum == 3 && f.wireType == 2)
                    refreshToken = QString::fromUtf8(f.bytesVal).trimmed();
                else if (f.fieldNum == 4 && f.wireType == 2)
                    accessToken = QString::fromUtf8(f.bytesVal).trimmed();
                else if (f.fieldNum == 5 && f.wireType == 0)
                    hadRemoteInteraction = (f.varintVal != 0);
                else if (f.fieldNum == 6 && f.wireType == 2)
                    accountName = QString::fromUtf8(f.bytesVal).trimmed();
            }
        }

        Q_EMIT self->qrPollCompleted(httpCode, eresult, hadRemoteInteraction);

        if (!refreshToken.isEmpty()) {
            self->completeSignIn(accountName, refreshToken, accessToken);
            return;
        }

        if (hadRemoteInteraction && !self->m_qrRemoteInteractionSeen) {
            self->m_qrRemoteInteractionSeen = true;
            // Speed up polling while user taps Approve on their phone so unlock feels instant!
            if (self->m_qrPollTimer->interval() > 1500)
                self->m_qrPollTimer->setInterval(1500);
            Q_EMIT self->authStatusChanged(false, QStringLiteral("Approve in Steam App..."));
        } else if (hadErrorBanner && !self->m_qrRemoteInteractionSeen) {
            Q_EMIT self->authStatusChanged(false, QString());
        }

        if (!newChallengeUrl.isEmpty() && newChallengeUrl != self->m_activeChallenge.challengeUrl) {
            if (newClientId != 0)
                self->m_activeChallenge.clientId = newClientId;
            self->m_activeChallenge.challengeUrl = newChallengeUrl;
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            self->m_activeChallenge.createdAtEpochMs = nowMs;
            self->m_activeChallenge.expiresAtEpochMs = nowMs + 120000;
            encodeQrMatrix(newChallengeUrl, self->m_activeChallenge.qrWidth, self->m_activeChallenge.qrModules);
            Q_EMIT self->qrChallengeReady(self->m_activeChallenge);
        }
    });
}

void SteamAuthDepotManager::completeSignIn(const QString &accountName,
                                           const QString &refreshToken,
                                           const QString &accessToken) {
    cancelQrAuth();
    m_sessionNotice.clear();
    m_refreshToken = refreshToken;
    m_accessToken = accessToken;
    m_signedIn = true;

    const JwtClaims rtClaims = decodeJwtPayload(refreshToken);
    const JwtClaims atClaims = decodeJwtPayload(accessToken);
    const QString steamId = !rtClaims.sub.isEmpty() ? rtClaims.sub : atClaims.sub;

    if (m_lib) {
        SteamAccountState acc = m_lib->account();
        if (!steamId.isEmpty() && acc.steamId64 != steamId) {
            acc.personaName.clear();
            acc.avatarUrl.clear();
        }
        acc.accountName = accountName.isEmpty() ? steamId : accountName;
        acc.steamId64 = steamId;
        if (acc.personaName.isEmpty())
            acc.personaName = acc.accountName;
        acc.authenticated = true;
        acc.offlineCachedSession = false;
        acc.lastValidatedEpochMs = QDateTime::currentMSecsSinceEpoch();
        acc.refreshTokenExpiresEpoch = rtClaims.exp;
        acc.accessTokenExpiresEpoch = atClaims.exp;
        m_lib->setAccount(acc);
    }

    if (!saveSessionVault()) {
        qWarning() << "[DuoSteam] Failed to save encrypted session vault:" << sessionVaultPath();
    } else {
        triggerRealSteamAuthBridgeAsync();
    }
    const QString label = m_lib ? m_lib->account().displayName() : accountName;
    Q_EMIT authStatusChanged(true, QStringLiteral("Signed in as %1").arg(label));

    if (m_accessToken.isEmpty())
        refreshAccessTokenAsync(false);
    fetchPlayerSummaryAsync();
    syncOwnedLibrary();
}

void SteamAuthDepotManager::refreshAccessTokenAsync(bool isStartupValidation,
                                                    std::function<void(bool)> onFinished) {
    if (!m_lib || !m_signedIn || m_refreshToken.isEmpty()) {
        if (onFinished)
            onFinished(false);
        return;
    }

    const SteamAccountState acc = m_lib->account();
    quint64 steamIdNum = acc.steamId64.toULongLong();
    if (steamIdNum == 0)
        steamIdNum = decodeJwtPayload(m_refreshToken).sub.toULongLong();
    if (steamIdNum == 0) {
        if (onFinished)
            onFinished(false);
        return;
    }

    if (onFinished)
        m_pendingRefreshCallbacks.append(std::move(onFinished));

    if (m_refreshInFlight)
        return;

    m_refreshInFlight = true;
    m_refreshIsStartup = isStartupValidation;

    if (!m_authCm) {
        m_authCm = new SteamCmSocket(this);
        connect(m_authCm, &SteamCmSocket::loggedOn, this, [this](int, quint32, quint64) {
            onAuthCmLoggedOn();
        });
        connect(m_authCm, &SteamCmSocket::logonFailed, this, &SteamAuthDepotManager::onAuthCmLogonFailed);
        connect(m_authCm, &SteamCmSocket::disconnected, this, &SteamAuthDepotManager::onAuthCmDisconnected);
    }

    // SteamClient (platform_type=1) refresh tokens MUST refresh via Authentication.GenerateAccessTokenForApp#1
    // over an authenticated Steam CM session (Valve rejects SteamClient tokens on unauthenticated HTTP WebAPI
    // with X-eresult: 15 AccessDenied).
    m_authCm->connectAuthenticated(authApiBaseUrl(),
                                   m_cmWsUrlOverride,
                                   steamIdNum,
                                   acc.accountName,
                                   m_refreshToken,
                                   12000);
}

void SteamAuthDepotManager::onAuthCmLoggedOn() {
    if (!m_refreshInFlight)
        return;
    if (!m_lib || !m_signedIn || m_refreshToken.isEmpty() || !m_authCm) {
        m_refreshInFlight = false;
        if (m_authCm)
            m_authCm->disconnectFromCm();
        completeTokenRefreshCallbacks(false);
        return;
    }

    const SteamAccountState acc = m_lib->account();
    quint64 steamIdNum = acc.steamId64.toULongLong();
    if (steamIdNum == 0)
        steamIdNum = decodeJwtPayload(m_refreshToken).sub.toULongLong();
    // Always pass k_ETokenRenewalType_Allow (1) — matching official Steam & node-steam-user
    // renewRefreshTokens — so Valve can proactively roll/extend the refresh token seamlessly
    // on authenticated CM refreshes instead of letting it go stale.
    const quint64 renewalType = 1ULL;

    QByteArray reqPb;
    pbAppendString(reqPb, 1, m_refreshToken);
    pbAppendFixed64Field(reqPb, 2, steamIdNum);
    pbAppendVarintField(reqPb, 3, renewalType);

    QPointer<SteamAuthDepotManager> self(this);
    m_authCm->callServiceMethod(
        QStringLiteral("Authentication.GenerateAccessTokenForApp#1"),
        reqPb,
        [self](int rpcEResult, const QString &rpcErr, const QByteArray &respBody) {
            if (!self || !self->m_refreshInFlight)
                return;

            self->m_refreshInFlight = false;
            if (self->m_authCm)
                self->m_authCm->disconnectFromCm();

            if (!self->m_lib || !self->m_signedIn) {
                self->completeTokenRefreshCallbacks(false);
                return;
            }

            if (rpcEResult != 1) {
                // NEVER wipe session.vault on RPC AccessDenied (15), RateLimitExceeded (84),
                // LimitedUserAccount (112), timeouts (40), or transient errors!
                qWarning() << "[DuoSteam] CM Authentication.GenerateAccessTokenForApp#1 failed:"
                           << "EResult=" << rpcEResult << rpcErr << "(preserving session.vault)";
                SteamAccountState a = self->m_lib->account();
                const qint64 nowS = QDateTime::currentSecsSinceEpoch();
                const qint64 curAtExp = (a.accessTokenExpiresEpoch > 0)
                                            ? a.accessTokenExpiresEpoch
                                            : decodeJwtPayload(self->m_accessToken).exp;
                if (self->m_accessToken.isEmpty() || (curAtExp > 0 && curAtExp <= nowS))
                    a.offlineCachedSession = true;
                self->m_lib->setAccount(a);
                self->completeTokenRefreshCallbacks(false);
                return;
            }

            QString newAccess;
            QString newRefresh;
            for (const PbField &f : pbDecodeMessage(respBody)) {
                if (f.fieldNum == 1 && f.wireType == 2)
                    newAccess = QString::fromUtf8(f.bytesVal).trimmed();
                else if (f.fieldNum == 2 && f.wireType == 2)
                    newRefresh = QString::fromUtf8(f.bytesVal).trimmed();
            }

            if (newAccess.isEmpty()) {
                qWarning() << "[DuoSteam] CM Authentication.GenerateAccessTokenForApp#1 returned empty access_token";
                self->completeTokenRefreshCallbacks(false);
                return;
            }

            self->m_accessToken = newAccess;
            if (!newRefresh.isEmpty() && isSteamClientRefreshToken(newRefresh))
                self->m_refreshToken = newRefresh;

            const JwtClaims atClaims = decodeJwtPayload(self->m_accessToken);
            const JwtClaims rtClaims = decodeJwtPayload(self->m_refreshToken);
            SteamAccountState a = self->m_lib->account();
            a.authenticated = true;
            a.offlineCachedSession = false;
            a.lastValidatedEpochMs = QDateTime::currentMSecsSinceEpoch();
            if (atClaims.exp > 0)
                a.accessTokenExpiresEpoch = atClaims.exp;
            if (rtClaims.exp > 0)
                a.refreshTokenExpiresEpoch = rtClaims.exp;
            self->m_lib->setAccount(a);
            if (self->saveSessionVault())
                self->triggerRealSteamAuthBridgeAsync();
            self->completeTokenRefreshCallbacks(true);
        },
        10000);
}

void SteamAuthDepotManager::notifyCmAuthRejected(int eResult, const QString &reason) {
    if (!m_lib || !m_signedIn)
        return;
    const bool genuineCredentialRejection = (eResult == 5 || eResult == 15 || eResult == 27 || eResult == 63);
    if (!genuineCredentialRejection)
        return;
    qWarning() << "[DuoSteam] Steam Cloud CM rejected stored session token (EResult=" << eResult << "):" << reason;
    handleGenuineSessionRevocation(
        QStringLiteral("Steam session expired or revoked (EResult=%1). Scan QR code to reconnect Steam Cloud.").arg(eResult));
}

void SteamAuthDepotManager::onAuthCmLogonFailed(int eResult, const QString &errorMsg) {
    if (!m_refreshInFlight)
        return;

    m_refreshInFlight = false;
    if (!m_lib || !m_signedIn) {
        completeTokenRefreshCallbacks(false);
        return;
    }

    // ONLY wipe session.vault on genuine CM ClientLogon credential rejection:
    //   5  = EResult::InvalidPassword
    //   15 = EResult::AccessDenied (revoked/invalidated refresh_token on ClientLogon!)
    //   27 = EResult::Expired
    //   63 = EResult::AccountLogonDenied
    // NEVER wipe on 84 (RateLimitExceeded), 112 (LimitedUserAccount),
    // 40 (Timeout/Network/DNS), 3 (NoConnection), 20 (ServiceUnavailable), or 35 (TryAnotherCM)!
    // (Note: RPC-level EResult=15 on GenerateAccessTokenForApp#1 is handled separately above and never wipes.)
    const bool genuineCredentialRejection = (eResult == 5 || eResult == 15 || eResult == 27 || eResult == 63);
    if (genuineCredentialRejection) {
        qWarning() << "[DuoSteam] Steam CM rejected stored session token (EResult=" << eResult << "):" << errorMsg;
        handleGenuineSessionRevocation(
            QStringLiteral("Steam session expired or revoked (EResult=%1). Sign in again with QR code.").arg(eResult));
        completeTokenRefreshCallbacks(false);
        return;
    }

    qWarning() << "[DuoSteam] Steam CM unavailable for token refresh (EResult=" << eResult
               << ", preserving cached session):" << errorMsg;
    SteamAccountState a = m_lib->account();
    a.offlineCachedSession = true;
    m_lib->setAccount(a);
    completeTokenRefreshCallbacks(false);
}

void SteamAuthDepotManager::onAuthCmDisconnected(const QString &reason) {
    if (!m_refreshInFlight)
        return;
    qWarning() << "[DuoSteam] Steam CM disconnected during token refresh (preserving cached session):" << reason;
    m_refreshInFlight = false;
    if (m_lib && m_signedIn) {
        SteamAccountState a = m_lib->account();
        a.offlineCachedSession = true;
        m_lib->setAccount(a);
    }
    completeTokenRefreshCallbacks(false);
}

void SteamAuthDepotManager::fetchPlayerSummaryAsync(bool refreshedAfter401) {
    if (!m_lib || !m_signedIn)
        return;
    const SteamAccountState acc = m_lib->account();
    if (acc.steamId64.isEmpty())
        return;

    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const qint64 atExp = (acc.accessTokenExpiresEpoch > 0)
                             ? acc.accessTokenExpiresEpoch
                             : decodeJwtPayload(m_accessToken).exp;
    if (!refreshedAfter401 && (m_accessToken.isEmpty() || (atExp > 0 && atExp <= nowSec + 7200))) {
        QPointer<SteamAuthDepotManager> self(this);
        refreshAccessTokenAsync(false, [self](bool ok) {
            if (self && ok && self->isSignedIn())
                self->fetchPlayerSummaryAsync(true);
        });
        return;
    }
    if (m_accessToken.isEmpty())
        return;

    // ISteamUser/GetPlayerSummaries/v2 rejects access_token (requires WebAPI key=).
    // IPlayerService/GetPlayerLinkDetails/v1 accepts Steam QR access_token with zero WebAPI key!
    const QByteArray inputJson = QStringLiteral("{\"steamids\":[\"%1\"]}").arg(acc.steamId64.trimmed()).toUtf8();
    const QString urlStr = authApiBaseUrl() +
                           QStringLiteral("/IPlayerService/GetPlayerLinkDetails/v1/?access_token=") +
                           QString::fromLatin1(QUrl::toPercentEncoding(m_accessToken.toUtf8())) +
                           QStringLiteral("&input_json=") +
                           QString::fromLatin1(QUrl::toPercentEncoding(inputJson));
    QUrl url(urlStr);

    QNetworkRequest req(url);
    req.setTransferTimeout(10000);
    req.setRawHeader("User-Agent", "DuoSteam/2.0");

    QNetworkReply *reply = m_nam->get(req);
    QPointer<SteamAuthDepotManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, refreshedAfter401]() {
        const bool ok = (reply->error() == QNetworkReply::NoError);
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray raw = ok ? reply->readAll() : QByteArray();
        if (!ok) {
            qWarning() << "[DuoSteam] GetPlayerLinkDetails failed: http=" << httpCode << reply->errorString();
        }
        reply->deleteLater();
        if (!self || !self->m_lib || !self->m_signedIn)
            return;

        if (httpCode == 401 && !refreshedAfter401) {
            qWarning() << "[DuoSteam] GetPlayerLinkDetails returned HTTP 401; refreshing token via Steam CM and retrying once.";
            self->refreshAccessTokenAsync(false, [self](bool refreshed) {
                if (self && refreshed && self->isSignedIn())
                    self->fetchPlayerSummaryAsync(true);
            });
            return;
        }
        if (raw.isEmpty())
            return;

        const QJsonDocument doc = QJsonDocument::fromJson(raw);
        const QJsonObject respObj = doc.object().value(QStringLiteral("response")).toObject();
        QString persona;
        QString avatar;

        // Primary: IPlayerService/GetPlayerLinkDetails/v1 response shape
        const QJsonArray accounts = respObj.value(QStringLiteral("accounts")).toArray();
        if (!accounts.isEmpty()) {
            const QJsonObject pub = accounts.first().toObject().value(QStringLiteral("public_data")).toObject();
            persona = pub.value(QStringLiteral("persona_name")).toString().trimmed();
            const QString shaAvatar = pub.value(QStringLiteral("sha_digest_avatar")).toString().trimmed();
            if (!shaAvatar.isEmpty())
                avatar = QStringLiteral("https://avatars.steamstatic.com/%1_medium.jpg").arg(shaAvatar);
        }
        // Fallback: legacy players[] shape
        if (persona.isEmpty()) {
            const QJsonArray players = respObj.value(QStringLiteral("players")).toArray();
            if (!players.isEmpty()) {
                const QJsonObject p = players.first().toObject();
                persona = p.value(QStringLiteral("personaname")).toString().trimmed();
                if (avatar.isEmpty())
                    avatar = p.value(QStringLiteral("avatarmedium")).toString().trimmed();
            }
        }

        if (!persona.isEmpty() || !avatar.isEmpty()) {
            SteamAccountState a = self->m_lib->account();
            if (!persona.isEmpty())
                a.personaName = persona;
            if (!avatar.isEmpty())
                a.avatarUrl = avatar;
            self->m_lib->setAccount(a);
            if (self->saveSessionVault())
                self->triggerRealSteamAuthBridgeAsync();
        }
    });
}

void SteamAuthDepotManager::signOut() {
    cancelQrAuth();
    m_sessionNotice.clear();
    m_refreshInFlight = false;
    if (m_authCm)
        m_authCm->disconnectFromCm();
    completeTokenRefreshCallbacks(false);

    // Cancel any active or queued downloads cleanly before wiping tokens
    if (!m_activeJobId.isEmpty() || m_dlProc)
        stopActiveDownloadProcessAsync(QStringLiteral("cancelled"), false);
    for (DownloadQueueItem &it : m_queue) {
        if (it.status == QLatin1String("queued") || it.status == QLatin1String("downloading") ||
            it.status == QLatin1String("verifying")) {
            it.status = QStringLiteral("cancelled");
            it.speedMBps = 0.0;
            persistJob(it);
        }
    }
    updateKeepAwakeState();
    Q_EMIT queueChanged();

    wipeSessionVaultAndMemory();
    if (m_lib) {
        SteamAccountState empty;
        m_lib->setAccount(empty);
    }
    Q_EMIT signedOut();
    Q_EMIT authStatusChanged(false, QStringLiteral("Signed out"));
}

// ---------------------------------------------------------------------------
// Owned Library Sync via QR access_token (Zero WebAPI Key!)
// ---------------------------------------------------------------------------
void SteamAuthDepotManager::syncOwnedLibrary() {
    if (!m_lib || m_syncInFlight)
        return;
    if (!isSignedIn()) {
        Q_EMIT librarySyncFinished(false, 0, QStringLiteral("Sign in to sync library."));
        return;
    }
    const SteamAccountState acc = m_lib->account();
    if (acc.steamId64.trimmed().isEmpty()) {
        Q_EMIT librarySyncFinished(false, 0, QStringLiteral("Session incomplete."));
        return;
    }
    m_syncInFlight = true;
    performLibrarySyncRequest(0, false);
}

void SteamAuthDepotManager::performLibrarySyncRequest(int retryAttempt, bool refreshedAfter401) {
    if (!m_lib) {
        m_syncInFlight = false;
        return;
    }
    const SteamAccountState acc = m_lib->account();
    const qint64 nowSec = QDateTime::currentSecsSinceEpoch();
    const qint64 atExp = (acc.accessTokenExpiresEpoch > 0)
                             ? acc.accessTokenExpiresEpoch
                             : decodeJwtPayload(m_accessToken).exp;

    if (retryAttempt == 0 && !refreshedAfter401 &&
        (m_accessToken.isEmpty() || (atExp > 0 && atExp <= nowSec + 7200))) {
        QPointer<SteamAuthDepotManager> self(this);
        refreshAccessTokenAsync(false, [self](bool refreshed) {
            if (!self)
                return;
            if (refreshed && self->isSignedIn()) {
                self->performLibrarySyncRequest(0, true);
            } else {
                self->m_syncInFlight = false;
                Q_EMIT self->librarySyncFinished(false, 0, QStringLiteral("Offline — could not refresh Steam session."));
            }
        });
        return;
    }

    QUrl url(authApiBaseUrl() + QStringLiteral("/IPlayerService/GetOwnedGames/v1/"));
    QUrlQuery q;
    if (!m_accessToken.isEmpty())
        q.addQueryItem(QStringLiteral("access_token"), m_accessToken);
    q.addQueryItem(QStringLiteral("steamid"), acc.steamId64.trimmed());
    q.addQueryItem(QStringLiteral("include_appinfo"), QStringLiteral("1"));
    q.addQueryItem(QStringLiteral("include_played_free_games"), QStringLiteral("1"));
    q.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setTransferTimeout(15000);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setRawHeader("User-Agent", "DuoSteam/2.0");

    QNetworkReply *reply = m_nam->get(req);
    QPointer<SteamAuthDepotManager> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, retryAttempt, refreshedAfter401]() {
        const auto netErr = reply->error();
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = reply->errorString();
        const QByteArray payload = (netErr == QNetworkReply::NoError) ? reply->readAll() : QByteArray();
        reply->deleteLater();
        if (!self || !self->m_lib)
            return;

        // On-demand CM refresh + single retry if Steam returns HTTP 401 for an expired/rejected access_token
        if (httpCode == 401 && !refreshedAfter401 && self->isSignedIn()) {
            qWarning() << "[DuoSteam] GetOwnedGames returned HTTP 401; refreshing token via Steam CM and retrying once.";
            self->refreshAccessTokenAsync(false, [self](bool refreshed) {
                if (!self)
                    return;
                if (refreshed && self->isSignedIn()) {
                    self->performLibrarySyncRequest(0, true);
                } else {
                    self->m_syncInFlight = false;
                    Q_EMIT self->librarySyncFinished(false, 0, QStringLiteral("Sync failed: Steam session refresh failed."));
                }
            });
            return;
        }

        // Retry with exponential backoff on HTTP 429 or 5xx
        if ((httpCode == 429 || httpCode >= 500) && retryAttempt < 2) {
            const int delayMs = (retryAttempt == 0) ? 2000 : 5000;
            QTimer::singleShot(delayMs, self.data(), [self, retryAttempt, refreshedAfter401]() {
                if (self)
                    self->performLibrarySyncRequest(retryAttempt + 1, refreshedAfter401);
            });
            return;
        }

        self->m_syncInFlight = false;

        if (netErr != QNetworkReply::NoError || (httpCode >= 400)) {
            qWarning() << "[DuoSteam] GetOwnedGames sync failed: http=" << httpCode << errStr;
            Q_EMIT self->librarySyncFinished(false, 0, QStringLiteral("Sync failed: %1").arg(errStr));
            return;
        }

        const QJsonDocument doc = QJsonDocument::fromJson(payload);
        if (!doc.isObject()) {
            Q_EMIT self->librarySyncFinished(false, 0, QStringLiteral("Invalid response."));
            return;
        }

        const QJsonObject resp = doc.object().value(QStringLiteral("response")).toObject();
        const QJsonArray arr = resp.value(QStringLiteral("games")).toArray();
        const QString cdnBase = self->m_lib->config().steamCdnBaseUrl;

        QVector<SteamGameEntry> parsed;
        parsed.reserve(arr.size());
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const quint32 appId = static_cast<quint32>(o.value(QStringLiteral("appid")).toVariant().toULongLong());
            const QString name = o.value(QStringLiteral("name")).toString().trimmed();
            if (appId == 0 || name.isEmpty())
                continue;

            SteamGameEntry g;
            g.id = QStringLiteral("steam_%1").arg(appId);
            g.appId = appId;
            g.title = name;
            g.playtimeMinutes = o.value(QStringLiteral("playtime_forever")).toVariant().toLongLong();
            g.lastPlayedEpoch = o.value(QStringLiteral("rtime_last_played")).toVariant().toLongLong();
            g.compatStatus = CompatTestStatus::Untested;
            g.compatNotes.clear();
            g.boxArtUrl = QStringLiteral("%1/%2/library_600x900_2x.jpg").arg(cdnBase).arg(appId);
            g.heroArtUrl = QStringLiteral("%1/%2/library_hero.jpg").arg(cdnBase).arg(appId);
            parsed.append(g);
        }

        self->finishLibrarySync(parsed, QStringLiteral("Steam Cloud"));
    });
}

void SteamAuthDepotManager::finishLibrarySync(const QVector<SteamGameEntry> &parsedGames,
                                              const QString &sourceLabel) {
    if (!m_lib)
        return;
    m_lib->syncGamesDelta(parsedGames);
    SteamAccountState acc = m_lib->account();
    acc.lastSyncEpoch = QDateTime::currentSecsSinceEpoch();
    acc.offlineCachedSession = false;
    m_lib->setAccount(acc);
    Q_EMIT librarySyncFinished(true, static_cast<int>(parsedGames.size()),
                               QStringLiteral("Synced %1 games via %2").arg(parsedGames.size()).arg(sourceLabel));
}

// ---------------------------------------------------------------------------
// P1C: Zero-Secret DepotDownloader v3.4.0 tmpfs account.config Bridge
// ---------------------------------------------------------------------------
QByteArray SteamAuthDepotManager::buildRawDeflateLoginTokensPayload(const QString &accountName,
                                                                    const QString &refreshToken) {
    // protobuf-net AccountSettingsStore:
    //   [ProtoMember(4)] Dictionary<string, string> LoginTokens
    // Wire format: field 4 (wire 2) -> { field 1 (wire 2): key, field 2 (wire 2): value }
    QByteArray entry;
    pbAppendString(entry, 1, accountName);
    pbAppendString(entry, 2, refreshToken);

    QByteArray msg;
    pbAppendBytes(msg, 4, entry);

    const ZlibApi *z = zlibApi();
    if (!z)
        return {};

    ZStreamCompat zs{};
    std::memset(&zs, 0, sizeof(zs));
    // Z_DEFAULT_COMPRESSION=-1, Z_DEFLATED=8, windowBits=-15 (raw RFC-1951 Deflate!), memLevel=8, Z_DEFAULT_STRATEGY=0
    if (z->deflateInit2_(&zs, -1, 8, -15, 8, 0, z->zlibVersion(), static_cast<int>(sizeof(ZStreamCompat))) != 0)
        return {};

    QByteArray out(msg.size() + 64, Qt::Uninitialized);
    zs.next_in = reinterpret_cast<const unsigned char *>(msg.constData());
    zs.avail_in = static_cast<unsigned int>(msg.size());
    zs.next_out = reinterpret_cast<unsigned char *>(out.data());
    zs.avail_out = static_cast<unsigned int>(out.size());

    // Z_FINISH = 4, Z_STREAM_END = 1
    const int rc = z->deflate(&zs, 4);
    const unsigned long outLen = zs.total_out;
    z->deflateEnd(&zs);
    secureWipeByteArray(entry);
    secureWipeByteArray(msg);

    if (rc != 1)
        return {};
    out.resize(static_cast<int>(outLen));
    return out;
}

QString SteamAuthDepotManager::prepareTmpfsAccountConfigDir() const {
    if (!m_lib || m_refreshToken.isEmpty())
        return {};
    const QString accountName = m_lib->account().accountName.trimmed();
    if (accountName.isEmpty())
        return {};

    const QByteArray compressed = buildRawDeflateLoginTokensPayload(accountName, m_refreshToken);
    if (compressed.isEmpty())
        return {};

    const QString root = runtimeTmpfsDir();
    // Empirically verified on 10.55.0.1: .NET 9 IsolatedStorage reuses existing <dir1>/<dir2>/Url.<hash>/AssemFiles
    // under XDG_DATA_HOME/IsolatedStorage. Seed known hash for /usr/local/bin/DepotDownloader plus any discovered Url.*!
    QStringList urlHashes = {QStringLiteral("Url.joqclffwnsbkmuhpgepib5hcamhtnrgj")};
    const QDir userIso(QDir::homePath() + QStringLiteral("/.local/share/IsolatedStorage"));
    if (userIso.exists()) {
        for (const QFileInfo &d1 : userIso.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            for (const QFileInfo &d2 : QDir(d1.absoluteFilePath()).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                for (const QFileInfo &u : QDir(d2.absoluteFilePath()).entryInfoList({QStringLiteral("Url.*")}, QDir::Dirs)) {
                    if (!urlHashes.contains(u.fileName()))
                        urlHashes.append(u.fileName());
                }
            }
        }
    }

    QDir().mkpath(root);
#if defined(__linux__)
    ::chmod(root.toUtf8().constData(), 0700);
#endif

    for (const QString &uh : urlHashes) {
        const QString assemDir = root + QStringLiteral("/IsolatedStorage/aaaaaaaa.aaa/bbbbbbbb.bbb/") +
                                 uh + QStringLiteral("/AssemFiles");
        QDir().mkpath(assemDir);
        const QString cfgPath = assemDir + QStringLiteral("/account.config");
        QSaveFile sf(cfgPath);
        if (sf.open(QIODevice::WriteOnly)) {
            sf.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
            sf.write(compressed);
            sf.commit();
#if defined(__linux__)
            ::chmod(cfgPath.toUtf8().constData(), 0600);
#endif
        }
    }
    return root;
}

void SteamAuthDepotManager::cleanupTmpfsAccountConfigDir() const {
    const QString root = runtimeTmpfsDir();
    if (!QDir(root).exists())
        return;
    // Shred account.config files before removing directory tree
    QDirIterator it(root, {QStringLiteral("account.config")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString p = it.next();
        QFile f(p);
        const qint64 sz = f.size();
        if (sz > 0 && f.open(QIODevice::ReadWrite)) {
            f.write(QByteArray(static_cast<int>(std::min<qint64>(sz, 16384)), '\0'));
            f.flush();
            f.close();
        }
        QFile::remove(p);
    }
    QDir(root).removeRecursively();
}

// ---------------------------------------------------------------------------
// P4A + P4B: Persistent Smart Download Queue
// ---------------------------------------------------------------------------
void SteamAuthDepotManager::loadPersistedQueue() {
    if (!m_lib)
        return;
    m_queue = m_lib->loadDownloadQueue();
    for (DownloadQueueItem &it : m_queue) {
        if (it.status == QLatin1String("downloading") || it.status == QLatin1String("verifying")) {
            it.status = QStringLiteral("paused");
            it.speedMBps = 0.0;
            it.etaSeconds = -1;
            persistJob(it);
        }
    }
}

void SteamAuthDepotManager::persistJob(const DownloadQueueItem &item) {
    if (m_lib)
        m_lib->upsertDownloadQueueItem(item);
}

QStringList SteamAuthDepotManager::buildDownloaderArgs(const DownloadQueueItem &item) const {
    const SteamAccountState acc = m_lib ? m_lib->account() : SteamAccountState{};
    // Native ARM64 DepotDownloader v3.4.0 CLI (ZERO passwords or tokens on command line!)
    QStringList args;
    args << QStringLiteral("-app") << QString::number(item.appId)
         << QStringLiteral("-os") << QStringLiteral("windows")
         << QStringLiteral("-all-archs")
         << QStringLiteral("-dir") << item.targetDir
         << QStringLiteral("-max-downloads") << QStringLiteral("4");
    if (item.validateMode)
        args << QStringLiteral("-validate");
    if (!acc.accountName.trimmed().isEmpty()) {
        args << QStringLiteral("-username") << acc.accountName.trimmed()
             << QStringLiteral("-remember-password");
    }
    return args;
}

QString SteamAuthDepotManager::enqueueDownload(quint32 appId,
                                               const QString &title,
                                               const QString &customTargetDir) {
    if (appId == 0 || !m_lib)
        return {};

    for (const auto &existing : m_queue) {
        if (existing.appId == appId && !existing.validateMode &&
            (existing.status == QLatin1String("queued") ||
             existing.status == QLatin1String("downloading") ||
             existing.status == QLatin1String("paused"))) {
            return existing.jobId;
        }
    }

    DownloadQueueItem item;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    item.jobId = QStringLiteral("dl_%1_%2").arg(appId).arg(nowMs);
    item.appId = appId;
    item.title = title.isEmpty() ? QStringLiteral("Steam App %1").arg(appId) : title;
    item.targetDir = customTargetDir.trimmed().isEmpty()
                         ? (m_lib->config().activeInstallRoot() + QLatin1Char('/') + sanitizeDirName(item.title, appId))
                         : customTargetDir.trimmed();
    item.status = QStringLiteral("queued");
    item.validateMode = false;
    item.createdEpochMs = nowMs;
    item.updatedEpochMs = nowMs;
    m_queue.append(item);
    persistJob(item);
    Q_EMIT queueChanged();

    startNextQueuedDownload();
    updateKeepAwakeState();
    return item.jobId;
}

QString SteamAuthDepotManager::verifyGame(quint32 appId,
                                          const QString &title,
                                          const QString &customTargetDir) {
    if (appId == 0 || !m_lib)
        return {};

    QString dir = customTargetDir.trimmed();
    QString gameTitle = title.trimmed();
    if (const SteamGameEntry *g = m_lib->findByAppId(appId)) {
        if (dir.isEmpty())
            dir = g->installDir;
        if (gameTitle.isEmpty())
            gameTitle = g->title;
    }
    if (dir.isEmpty())
        dir = m_lib->config().activeInstallRoot() + QLatin1Char('/') + sanitizeDirName(gameTitle, appId);

    DownloadQueueItem item;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    item.jobId = QStringLiteral("verify_%1_%2").arg(appId).arg(nowMs);
    item.appId = appId;
    item.title = (gameTitle.isEmpty() ? QStringLiteral("Steam App %1").arg(appId) : gameTitle) + QStringLiteral(" (Verify)");
    item.targetDir = dir;
    item.status = QStringLiteral("queued");
    item.validateMode = true;
    item.createdEpochMs = nowMs;
    item.updatedEpochMs = nowMs;
    m_queue.append(item);
    persistJob(item);
    Q_EMIT queueChanged();

    startNextQueuedDownload();
    updateKeepAwakeState();
    return item.jobId;
}

bool SteamAuthDepotManager::pauseDownload(const QString &jobId) {
    const int idx = indexOfJob(jobId);
    if (idx < 0)
        return false;

    if ((m_queue[idx].status == QLatin1String("downloading") || m_queue[idx].status == QLatin1String("verifying")) &&
        m_activeJobId == jobId) {
        stopActiveDownloadProcessAsync(QStringLiteral("paused"), false);
        startNextQueuedDownload();
        updateKeepAwakeState();
        return true;
    }
    if (m_queue[idx].status == QLatin1String("queued")) {
        m_queue[idx].status = QStringLiteral("paused");
        m_queue[idx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
        persistJob(m_queue[idx]);
        Q_EMIT queueChanged();
        updateKeepAwakeState();
        return true;
    }
    return false;
}

bool SteamAuthDepotManager::resumeDownload(const QString &jobId) {
    const int idx = indexOfJob(jobId);
    if (idx < 0)
        return false;
    if (m_queue[idx].status != QLatin1String("paused") && m_queue[idx].status != QLatin1String("failed"))
        return false;

    m_queue[idx].status = QStringLiteral("queued");
    m_queue[idx].errorMsg.clear();
    m_queue[idx].errorCode.clear();
    m_queue[idx].retryCount = 0;
    m_queue[idx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
    persistJob(m_queue[idx]);
    Q_EMIT queueChanged();
    startNextQueuedDownload();
    updateKeepAwakeState();
    return true;
}

bool SteamAuthDepotManager::cancelDownload(const QString &jobId) {
    const int idx = indexOfJob(jobId);
    if (idx < 0)
        return false;

    const QString targetDir = m_queue[idx].targetDir;
    const bool wasValidate = m_queue[idx].validateMode;

    if (m_activeJobId == jobId && m_dlProc) {
        stopActiveDownloadProcessAsync(QStringLiteral("cancelled"), !wasValidate);
        startNextQueuedDownload();
    } else {
        m_queue[idx].status = QStringLiteral("cancelled");
        m_queue[idx].speedMBps = 0.0;
        m_queue[idx].etaSeconds = -1;
        m_queue[idx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
        persistJob(m_queue[idx]);
        Q_EMIT queueChanged();
        if (!wasValidate && !targetDir.isEmpty()) {
            const QString staging = targetDir + QStringLiteral("/.DepotDownloader");
            QThreadPool::globalInstance()->start([staging]() {
                if (QDir(staging).exists())
                    QDir(staging).removeRecursively();
            });
        }
    }
    updateKeepAwakeState();
    return true;
}

void SteamAuthDepotManager::clearFinishedDownloads() {
    QVector<DownloadQueueItem> kept;
    for (const auto &it : m_queue) {
        if (it.status == QLatin1String("queued") ||
            it.status == QLatin1String("downloading") ||
            it.status == QLatin1String("verifying") ||
            it.status == QLatin1String("paused")) {
            kept.append(it);
        }
    }
    m_queue = kept;
    if (m_lib)
        m_lib->clearFinishedDownloadQueueItems();
    Q_EMIT queueChanged();
    updateKeepAwakeState();
}

void SteamAuthDepotManager::setGameRunning(bool running) {
    if (m_gameRunning == running)
        return;
    m_gameRunning = running;
    applyDynamicAffinityToActiveProcess();
}

void SteamAuthDepotManager::applyDynamicAffinityToActiveProcess() {
    if (!m_dlProc || m_dlProc->state() != QProcess::Running)
        return;
    const qint64 pid = m_dlProc->processId();
    if (pid > 0)
        setProcessCpuAffinity(pid, m_gameRunning);
}

bool SteamAuthDepotManager::hasActiveDownload() const {
    for (const auto &it : m_queue) {
        if (it.status == QLatin1String("downloading") ||
            it.status == QLatin1String("verifying") ||
            it.status == QLatin1String("queued")) {
            return true;
        }
    }
    return false;
}

int SteamAuthDepotManager::indexOfJob(const QString &jobId) const {
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].jobId == jobId)
            return i;
    }
    return -1;
}

int SteamAuthDepotManager::indexOfActiveJob() const {
    return m_activeJobId.isEmpty() ? -1 : indexOfJob(m_activeJobId);
}

void SteamAuthDepotManager::updateKeepAwakeState() {
    const bool active = hasActiveDownload();
    if (active != m_keepAwakeActive) {
        m_keepAwakeActive = active;
        duoshared::syncDownloadKeepAwakePid(active);
        Q_EMIT keepAwakeStateChanged(active);
    }
}

void SteamAuthDepotManager::stopActiveDownloadProcessAsync(const QString &newStatus, bool cleanupPartialFiles) {
    const int idx = indexOfActiveJob();
    QString targetDir;
    bool wasInstalledAlready = false;
    if (idx >= 0) {
        targetDir = m_queue[idx].targetDir;
        if (m_lib) {
            if (const SteamGameEntry *g = m_lib->findByAppId(m_queue[idx].appId))
                wasInstalledAlready = g->installed;
        }
    }

    m_speedTimer->stop();
    if (m_dlProc) {
        QProcess *proc = m_dlProc;
        m_dlProc = nullptr;
        proc->disconnect(this);
        proc->terminate();
        // Non-blocking 1.5s grace timer -> SIGKILL (zero GUI-thread stall!)
        QPointer<QProcess> pGuard(proc);
        QTimer::singleShot(1500, this, [pGuard, cleanupPartialFiles, targetDir, wasInstalledAlready]() {
            if (pGuard && pGuard->state() != QProcess::NotRunning)
                pGuard->kill();
            if (pGuard)
                pGuard->deleteLater();
            if (cleanupPartialFiles && !targetDir.isEmpty()) {
                QThreadPool::globalInstance()->start([targetDir, wasInstalledAlready]() {
                    const QString staging = targetDir + QStringLiteral("/.DepotDownloader");
                    if (QDir(staging).exists())
                        QDir(staging).removeRecursively();
                    if (!wasInstalledAlready && QDir(targetDir).exists())
                        QDir(targetDir).removeRecursively();
                });
            }
        });
    } else if (cleanupPartialFiles && !targetDir.isEmpty()) {
        QThreadPool::globalInstance()->start([targetDir, wasInstalledAlready]() {
            const QString staging = targetDir + QStringLiteral("/.DepotDownloader");
            if (QDir(staging).exists())
                QDir(staging).removeRecursively();
            if (!wasInstalledAlready && QDir(targetDir).exists())
                QDir(targetDir).removeRecursively();
        });
    }

    m_activeJobId.clear();
    if (idx >= 0) {
        m_queue[idx].status = newStatus;
        m_queue[idx].speedMBps = 0.0;
        m_queue[idx].etaSeconds = -1;
        m_queue[idx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
        persistJob(m_queue[idx]);
    }
    Q_EMIT queueChanged();
}

void SteamAuthDepotManager::startNextQueuedDownload() {
    if (m_dlProc && m_dlProc->state() != QProcess::NotRunning)
        return;

    int nextIdx = -1;
    for (int i = 0; i < m_queue.size(); ++i) {
        if (m_queue[i].status == QLatin1String("queued")) {
            nextIdx = i;
            break;
        }
    }
    if (nextIdx < 0) {
        m_activeJobId.clear();
        m_speedTimer->stop();
        cleanupTmpfsAccountConfigDir();
        updateKeepAwakeState();
        return;
    }

    const QString bin = resolveDepotDownloaderBinary();
    if (bin.isEmpty() || !QFileInfo::exists(bin)) {
        m_queue[nextIdx].status = QStringLiteral("failed");
        m_queue[nextIdx].errorCode = QStringLiteral("binary_missing");
        m_queue[nextIdx].errorMsg = QStringLiteral("Downloader not available.");
        persistJob(m_queue[nextIdx]);
        const quint32 appId = m_queue[nextIdx].appId;
        const QString err = m_queue[nextIdx].errorMsg;
        Q_EMIT queueChanged();
        Q_EMIT downloadFailed(appId, err);
        updateKeepAwakeState();
        return;
    }

    // P4A: statvfs disk-space preflight (require >= 512 MB free unless validating an existing install)
    if (!m_queue[nextIdx].validateMode) {
        const qint64 freeB = freeBytesForPath(m_queue[nextIdx].targetDir);
        constexpr qint64 kMinFreeBytes = 512LL * 1024LL * 1024LL;
        if (freeB >= 0 && freeB < kMinFreeBytes) {
            m_queue[nextIdx].status = QStringLiteral("failed");
            m_queue[nextIdx].errorCode = QStringLiteral("disk_full");
            m_queue[nextIdx].errorMsg = QStringLiteral("Not enough free storage.");
            persistJob(m_queue[nextIdx]);
            const quint32 appId = m_queue[nextIdx].appId;
            const QString err = m_queue[nextIdx].errorMsg;
            Q_EMIT queueChanged();
            Q_EMIT downloadFailed(appId, err);
            updateKeepAwakeState();
            return;
        }
    }

    QDir().mkpath(m_queue[nextIdx].targetDir);
    // Write a tiny AppID marker inside .DepotDownloader so P3C folder scans always recognize the Steam AppID
    {
        const QString ddDir = m_queue[nextIdx].targetDir + QStringLiteral("/.DepotDownloader");
        QDir().mkpath(ddDir);
        QFile mf(ddDir + QStringLiteral("/duosteam_appid.txt"));
        if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate))
            mf.write(QByteArray::number(m_queue[nextIdx].appId) + "\n");
    }

    m_queue[nextIdx].status = m_queue[nextIdx].validateMode ? QStringLiteral("verifying") : QStringLiteral("downloading");
    m_queue[nextIdx].errorMsg.clear();
    m_queue[nextIdx].errorCode.clear();
    m_queue[nextIdx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
    persistJob(m_queue[nextIdx]);

    m_activeJobId = m_queue[nextIdx].jobId;
    m_activeJobLogTail.clear();
    m_activeJobLastErrorLine.clear();
    m_lastSpeedSampleMs = QDateTime::currentMSecsSinceEpoch();
    m_lastSampleBytes = m_queue[nextIdx].downloadedBytes;
    Q_EMIT queueChanged();
    updateKeepAwakeState();

    // P1C: Seed zero-secret tmpfs IsolatedStorage account.config
    const QString tmpfsDataHome = prepareTmpfsAccountConfigDir();
    if (tmpfsDataHome.isEmpty() && isSignedIn()) {
        qWarning() << "[DuoSteam] Failed to prepare tmpfs IsolatedStorage account.config for DepotDownloader";
    }

    auto *proc = new QProcess(this);
    m_dlProc = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);
    if (!tmpfsDataHome.isEmpty()) {
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("XDG_DATA_HOME"), tmpfsDataHome);
        proc->setProcessEnvironment(env);
    }

    const QString jobId = m_activeJobId;
    QPointer<SteamAuthDepotManager> self(this);
    connect(proc, &QProcess::started, this, [self]() {
        if (self)
            self->applyDynamicAffinityToActiveProcess();
    });

    connect(proc, &QProcess::readyReadStandardOutput, this, [self, proc]() {
        if (!self)
            return;
        const QString chunk = QString::fromUtf8(proc->readAllStandardOutput());
        const QStringList lines = chunk.split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts);
        for (const QString &line : lines)
            self->parseDownloaderOutputLine(line.trimmed());
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [self, proc, jobId](int exitCode, QProcess::ExitStatus status) {
                proc->deleteLater();
                if (!self)
                    return;
                if (self->m_dlProc == proc)
                    self->m_dlProc = nullptr;
                if (self->m_activeJobId == jobId)
                    self->m_activeJobId.clear();
                self->m_speedTimer->stop();

                const int idx = self->indexOfJob(jobId);
                if (idx >= 0 && (self->m_queue[idx].status == QLatin1String("downloading") ||
                                 self->m_queue[idx].status == QLatin1String("verifying"))) {
                    if (status == QProcess::NormalExit && exitCode == 0) {
                        self->m_queue[idx].status = QStringLiteral("completed");
                        self->m_queue[idx].progressPct = 100.0;
                        self->m_queue[idx].speedMBps = 0.0;
                        self->m_queue[idx].etaSeconds = 0;
                        self->m_queue[idx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
                        self->persistJob(self->m_queue[idx]);

                        const QString targetDir = self->m_queue[idx].targetDir;
                        const quint32 appId = self->m_queue[idx].appId;
                        const QString title = self->m_queue[idx].title;
                        // Discover EXE + size off-thread so GUI stays responsive!
                        QThreadPool::globalInstance()->start([self, appId, targetDir, title]() {
                            const QString exePath = SteamLibrary::detectMainExecutable(targetDir);
                            const qint64 sz = SteamLibrary::computeDirectorySizeBytes(targetDir);
                            if (!self)
                                return;
                            QMetaObject::invokeMethod(self.data(), [self, appId, targetDir, exePath, sz, title]() {
                                if (!self)
                                    return;
                                if (self->m_lib)
                                    self->m_lib->markGameInstalled(appId, targetDir, exePath, sz, title);
                                Q_EMIT self->queueChanged();
                                Q_EMIT self->downloadCompleted(appId, targetDir, exePath);
                            }, Qt::QueuedConnection);
                        });
                    } else {
                        const QString errCode = self->m_queue[idx].errorCode;
                        qWarning() << "[DuoSteam] DepotDownloader exited non-zero:"
                                   << "app=" << self->m_queue[idx].appId
                                   << "exitCode=" << exitCode
                                   << "errorCode=" << errCode
                                   << "tail=" << self->m_activeJobLogTail.join(QStringLiteral(" | "));
                        const bool nonRetryable = (errCode == QLatin1String("token_rejected") ||
                                                   errCode == QLatin1String("no_subscription") ||
                                                   errCode == QLatin1String("disk_full"));
                        if (!nonRetryable && self->m_queue[idx].retryCount < 3) {
                            const int attempt = ++self->m_queue[idx].retryCount;
                            const int backoffMs = (attempt == 1) ? 3000 : ((attempt == 2) ? 10000 : 30000);
                            self->m_queue[idx].status = QStringLiteral("queued");
                            self->m_queue[idx].speedMBps = 0.0;
                            self->m_queue[idx].errorMsg = QStringLiteral("Retrying (%1/3)...").arg(attempt);
                            self->persistJob(self->m_queue[idx]);
                            Q_EMIT self->queueChanged();
                            QTimer::singleShot(backoffMs, self.data(), [self]() {
                                if (self)
                                    self->startNextQueuedDownload();
                            });
                            return;
                        }

                        self->m_queue[idx].status = QStringLiteral("failed");
                        self->m_queue[idx].speedMBps = 0.0;
                        self->m_queue[idx].etaSeconds = -1;
                        if (self->m_queue[idx].errorMsg.isEmpty()) {
                            if (!self->m_activeJobLastErrorLine.isEmpty())
                                self->m_queue[idx].errorMsg = self->m_activeJobLastErrorLine.left(160);
                            else
                                self->m_queue[idx].errorMsg = QStringLiteral("Download failed (code %1)").arg(exitCode);
                        }
                        self->m_queue[idx].updatedEpochMs = QDateTime::currentMSecsSinceEpoch();
                        self->persistJob(self->m_queue[idx]);

                        const quint32 appId = self->m_queue[idx].appId;
                        const QString err = self->m_queue[idx].errorMsg;
                        Q_EMIT self->queueChanged();
                        Q_EMIT self->downloadFailed(appId, err);

                        // Only force sign-out when Steam CM genuinely rejected the token on a failed exit!
                        if (errCode == QLatin1String("token_rejected")) {
                            self->wipeSessionVaultAndMemory();
                            self->m_sessionNotice = QStringLiteral("Session expired. Sign in again.");
                            if (self->m_lib) {
                                SteamAccountState empty;
                                self->m_lib->setAccount(empty);
                            }
                            Q_EMIT self->sessionExpired(self->m_sessionNotice);
                            Q_EMIT self->signedOut();
                            self->updateKeepAwakeState();
                            return;
                        }
                    }
                }
                self->startNextQueuedDownload();
                self->updateKeepAwakeState();
            });

    m_speedTimer->start();
    proc->start(bin, buildDownloaderArgs(m_queue[nextIdx]));
}

void SteamAuthDepotManager::sampleActiveDownloadSpeed() {
    const int idx = indexOfActiveJob();
    if (idx < 0 || m_speedProbeRunning)
        return;

    const QString targetDir = m_queue[idx].targetDir;
    const QString jobId = m_activeJobId;
    m_speedProbeRunning = true;

    QPointer<SteamAuthDepotManager> self(this);
    QThreadPool::globalInstance()->start([self, targetDir, jobId]() {
        const qint64 bytes = SteamLibrary::computeDirectorySizeBytes(targetDir);
        if (!self)
            return;
        QMetaObject::invokeMethod(self.data(), [self, bytes, jobId]() {
            if (!self)
                return;
            self->m_speedProbeRunning = false;
            if (self->m_activeJobId != jobId)
                return;
            const int i = self->indexOfActiveJob();
            if (i < 0)
                return;
            const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
            const double dtSec = static_cast<double>(nowMs - self->m_lastSpeedSampleMs) / 1000.0;
            if (dtSec >= 0.4 && bytes > self->m_lastSampleBytes) {
                const qint64 delta = bytes - self->m_lastSampleBytes;
                self->m_queue[i].downloadedBytes = std::max(self->m_queue[i].downloadedBytes, bytes);
                self->m_queue[i].speedMBps = (static_cast<double>(delta) / (1024.0 * 1024.0)) / dtSec;
                if (self->m_queue[i].totalBytes > self->m_queue[i].downloadedBytes && self->m_queue[i].speedMBps > 0.05) {
                    const double remMb = static_cast<double>(self->m_queue[i].totalBytes - self->m_queue[i].downloadedBytes) / (1024.0 * 1024.0);
                    self->m_queue[i].etaSeconds = static_cast<qint64>(remMb / self->m_queue[i].speedMBps);
                }
                self->m_lastSpeedSampleMs = nowMs;
                self->m_lastSampleBytes = bytes;
                Q_EMIT self->queueChanged();
            } else if (self->m_lastSampleBytes == 0 && bytes > 0) {
                self->m_lastSampleBytes = bytes;
                self->m_lastSpeedSampleMs = nowMs;
            }
        }, Qt::QueuedConnection);
    });
}

void SteamAuthDepotManager::parseDownloaderOutputLine(const QString &line) {
    const int idx = indexOfActiveJob();
    if (idx < 0 || line.isEmpty())
        return;

    const QString safeLine = sanitizeDownloaderLogLine(line);
    if (!safeLine.isEmpty()) {
        m_activeJobLogTail.append(safeLine);
        while (m_activeJobLogTail.size() > 20)
            m_activeJobLogTail.removeFirst();
    }

    // Structured error classification for real DepotDownloader v3.4.0 output.
    // Match ONLY genuine Steam CM auth rejection messages (never bare "Expired" which could appear in filenames!).
    const bool isSteamAuthRejection =
        safeLine.contains(QLatin1String("Access token was rejected"), Qt::CaseInsensitive) ||
        safeLine.contains(QLatin1String("InvalidPassword"), Qt::CaseInsensitive) ||
        safeLine.contains(QLatin1String("EResult.Expired"), Qt::CaseInsensitive) ||
        safeLine.contains(QLatin1String("Unable to login to Steam: Expired"), Qt::CaseInsensitive) ||
        safeLine.contains(QLatin1String("Unable to login to Steam3: Expired"), Qt::CaseInsensitive) ||
        safeLine.contains(QLatin1String("LogonSessionReplaced"), Qt::CaseInsensitive);

    if (isSteamAuthRejection) {
        m_queue[idx].errorCode = QStringLiteral("token_rejected");
        m_queue[idx].errorMsg = QStringLiteral("Session expired. Sign in again.");
    } else if (safeLine.contains(QLatin1String("No subscription"), Qt::CaseInsensitive) ||
               safeLine.contains(QLatin1String("not owned"), Qt::CaseInsensitive) ||
               safeLine.contains(QLatin1String("App does not have"), Qt::CaseInsensitive) ||
               safeLine.contains(QLatin1String("Insufficient privileges"), Qt::CaseInsensitive)) {
        m_queue[idx].errorCode = QStringLiteral("no_subscription");
        m_queue[idx].errorMsg = QStringLiteral("Game unavailable for this account.");
    } else if (safeLine.contains(QLatin1String("No space left"), Qt::CaseInsensitive) ||
               safeLine.contains(QLatin1String("Disk full"), Qt::CaseInsensitive)) {
        m_queue[idx].errorCode = QStringLiteral("disk_full");
        m_queue[idx].errorMsg = QStringLiteral("Storage full.");
    }

    static const QRegularExpression pctRe(QStringLiteral(R"((\d{1,3}(?:\.\d{1,2})?)\s*%)"));
    static const QRegularExpression speedRe(QStringLiteral(R"((\d+(?:\.\d+)?)\s*(MB/s|MiB/s|KB/s|KiB/s))"),
                                            QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression bytesRe(QStringLiteral(R"(\((\d+)\s*/\s*(\d+)\))"));

    bool changed = false;
    const auto pctMatch = pctRe.match(safeLine);
    if (pctMatch.hasMatch()) {
        m_queue[idx].progressPct = std::clamp(pctMatch.captured(1).toDouble(), 0.0, 100.0);
        changed = true;
    } else if (!safeLine.isEmpty() &&
               (safeLine.contains(QLatin1String("error"), Qt::CaseInsensitive) ||
                safeLine.contains(QLatin1String("failed"), Qt::CaseInsensitive) ||
                safeLine.contains(QLatin1String("unable to"), Qt::CaseInsensitive) ||
                safeLine.contains(QLatin1String("rejected"), Qt::CaseInsensitive) ||
                safeLine.contains(QLatin1String("denied"), Qt::CaseInsensitive) ||
                safeLine.contains(QLatin1String("exception"), Qt::CaseInsensitive) ||
                safeLine.contains(QLatin1String("app does not"), Qt::CaseInsensitive))) {
        m_activeJobLastErrorLine = safeLine;
    }

    const auto speedMatch = speedRe.match(line);
    if (speedMatch.hasMatch()) {
        double val = speedMatch.captured(1).toDouble();
        if (speedMatch.captured(2).toLower().startsWith(QLatin1Char('k')))
            val /= 1024.0;
        m_queue[idx].speedMBps = val;
        changed = true;
    }

    const auto bytesMatch = bytesRe.match(line);
    if (bytesMatch.hasMatch()) {
        const qint64 doneB = bytesMatch.captured(1).toLongLong();
        const qint64 totB = bytesMatch.captured(2).toLongLong();
        m_queue[idx].downloadedBytes = doneB;
        m_queue[idx].totalBytes = totB;
        if (totB > 0 && !pctMatch.hasMatch())
            m_queue[idx].progressPct = std::clamp(100.0 * static_cast<double>(doneB) / static_cast<double>(totB), 0.0, 100.0);
        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - m_lastSpeedSampleMs >= 250 && !speedMatch.hasMatch()) {
            const double dtSec = static_cast<double>(nowMs - m_lastSpeedSampleMs) / 1000.0;
            const qint64 dBytes = std::max<qint64>(0, doneB - m_lastSampleBytes);
            m_queue[idx].speedMBps = (static_cast<double>(dBytes) / (1024.0 * 1024.0)) / std::max(0.05, dtSec);
            m_lastSpeedSampleMs = nowMs;
            m_lastSampleBytes = doneB;
        }
        if (totB > doneB && m_queue[idx].speedMBps > 0.05) {
            const double remMb = static_cast<double>(totB - doneB) / (1024.0 * 1024.0);
            m_queue[idx].etaSeconds = static_cast<qint64>(remMb / m_queue[idx].speedMBps);
        }
        changed = true;
    }

    if (changed)
        Q_EMIT queueChanged();
}

} // namespace duosteam
