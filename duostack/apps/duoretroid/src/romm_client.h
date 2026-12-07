#pragma once

#include "romm_models.h"

#include <QJsonArray>
#include <QNetworkRequest>
#include <QObject>
#include <QSet>
#include <QUrl>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;

namespace duoretroid {

class RommClient : public QObject {
    Q_OBJECT
public:
    explicit RommClient(QObject *parent = nullptr);

    void configure(const RommConfig &cfg, const QString &bearerToken);
    const RommConfig &config() const { return m_cfg; }
    bool hasToken() const { return !m_token.trimmed().isEmpty(); }
    bool isConfigured() const { return m_cfg.enabled && !activeBaseUrl().isEmpty(); }
    bool isOnline() const { return m_online; }
    QString activeBaseUrl() const;
    QNetworkAccessManager *networkManager() const { return m_nam; }

    static QString coverCacheDir();
    static QString normalizeBaseUrl(QString url);

    // Request builders (shared with RommDownloadManager for zero-RAM streaming)
    QUrl buildApiUrl(const QString &pathAndQuery, const QString &overrideBase = {}) const;
    QUrl buildSingleFileDownloadUrl(int romId, const QString &fileName) const;
    QUrl buildMultiFileDownloadUrl(int romFileId, const QString &fileName) const;
    QNetworkRequest makeAuthorizedRequest(const QUrl &url, int timeoutMs = 15000) const;
    void attachSslHandlerIfAllowed(QNetworkReply *reply, const QUrl &url) const;

    // 1. Health & Auth
    void checkHeartbeat(std::function<void(const RommHeartbeatInfo &)> cb, int timeoutMs = 6000);
    void verifyCurrentUser(std::function<void(bool ok, const RommUserInfo &user, const QString &err)> cb);
    void beginDevicePairing(const QString &deviceIdentifier,
                            const QString &deviceName,
                            std::function<void(bool ok, const RommDevicePairingInit &init, const QString &err)> cb);
    void pollDevicePairing(const QString &deviceCode,
                           std::function<void(const RommDevicePairingToken &tok)> cb);
    void exchangePairCode(const QString &code,
                          std::function<void(bool ok, const QString &rawToken, const QString &deviceId, const QString &err)> cb);

    // 2. Catalog & Metadata
    void fetchPlatforms(const QString &updatedAfter,
                        std::function<void(bool ok, const QVector<RommPlatform> &platforms, const QString &err)> cb);
    void fetchRomsPage(const QVector<int> &platformIds,
                       int limit,
                       int offset,
                       const QString &searchTerm,
                       const QString &updatedAfter,
                       bool withFiles,
                       std::function<void(bool ok, const QVector<RommRomItem> &items, int total, const QString &err)> cb);
    void fetchAllRoms(const QVector<int> &platformIds,
                      const QString &updatedAfter,
                      std::function<void(int fetched, int total)> progressCb,
                      std::function<void(bool ok, const QVector<RommRomItem> &items, const QString &err)> doneCb);
    void fetchRomDetail(int romId,
                        std::function<void(bool ok, const RommRomItem &rom, const QString &err)> cb);
    void matchRomByHash(const QString &sha1,
                        const QString &md5,
                        const QString &crc,
                        std::function<void(bool ok, const RommRomItem &rom, const QString &err)> cb);
    void updateRomUserProps(int romId,
                            bool updateLastPlayed,
                            std::function<void(bool ok, const QString &err)> cb = {});

    // 3. Firmware / BIOS
    void fetchFirmware(int platformId,
                       std::function<void(bool ok, const QVector<RommFirmware> &items, const QString &err)> cb);
    void downloadFirmware(int firmwareId,
                          const QString &fileName,
                          const QString &destPath,
                          std::function<void(bool ok, const QString &savedPath, const QString &err)> cb);

    // 4. Covers (same-origin Bearer guard + disk cache)
    void downloadCover(int romId,
                       const QString &coverPathOrUrl,
                       bool isLarge,
                       std::function<void(bool ok, const QString &localPath)> cb);

    // 5. Devices, Saves, States & 3-Way Save Sync
    void registerDevice(const QString &deviceName,
                        std::function<void(bool ok, const QString &deviceId, const QString &err)> cb);
    void negotiateSaveSync(const QString &deviceId,
                           const QVector<int> &romIds,
                           const QJsonArray &clientSaves,
                           const QStringList &emulators,
                           std::function<void(const RommSyncNegotiateResult &res)> cb,
                           int timeoutMs = 10000);
    void listSaves(int romId,
                   const QString &slot,
                   std::function<void(bool ok, const QVector<RommSaveItem> &saves, const QString &err)> cb,
                   int timeoutMs = 6000);
    void uploadSave(int romId,
                    const QString &localFilePath,
                    const QString &emulator,
                    const QString &slot,
                    const QString &deviceId,
                    const QString &contentHash,
                    const QString &sessionId,
                    const QString &screenshotPath,
                    bool overwrite,
                    std::function<void(bool ok, const RommSaveItem &saved, const QString &err)> cb);
    void downloadSave(int saveId,
                      const QString &deviceId,
                      const QString &sessionId,
                      const QString &destPath,
                      std::function<void(bool ok, const QString &savedPath, const QString &err)> cb,
                      int timeoutMs = 10000);
    void confirmSaveDownloaded(int saveId,
                               const QString &deviceId,
                               const QString &contentHash,
                               std::function<void(bool ok, const QString &err)> cb = {});
    void completeSyncSession(const QString &sessionId,
                             int operationsCompleted,
                             int operationsFailed,
                             const QJsonArray &playSessions,
                             std::function<void(bool ok, const QString &err)> cb = {});
    void listStates(int romId,
                    std::function<void(bool ok, const QVector<RommStateItem> &states, const QString &err)> cb,
                    int timeoutMs = 6000);
    void uploadState(int romId,
                     const QString &localFilePath,
                     const QString &emulator,
                     const QString &screenshotPath,
                     std::function<void(bool ok, const RommStateItem &saved, const QString &err)> cb);
    void downloadState(int stateId,
                       const QString &destPath,
                       std::function<void(bool ok, const QString &savedPath, const QString &err)> cb,
                       int timeoutMs = 10000);

    // JSON parsing helpers (reusable in unit tests)
    static RommPlatform parsePlatform(const QJsonObject &o);
    static RommFile parseRomFile(const QJsonObject &o);
    static RommRomItem parseRomItem(const QJsonObject &o);
    static RommSaveItem parseSaveItem(const QJsonObject &o);
    static RommStateItem parseStateItem(const QJsonObject &o);
    static RommFirmware parseFirmwareItem(const QJsonObject &o);

Q_SIGNALS:
    void onlineStateChanged(bool online, const QString &activeUrl);

private:
    RommConfig m_cfg;
    QString m_token;
    QString m_activeBaseUrl;
    bool m_online = false;
    QNetworkAccessManager *m_nam = nullptr;
    QHash<QString, QVector<std::function<void(bool, const QString &)>>> m_inflightCovers;

    bool isSameOrigin(const QUrl &url) const;
    void setOnlineState(bool online);
    void checkHeartbeatOnBase(const QString &baseUrl,
                              bool allowFallback,
                              int timeoutMs,
                              std::function<void(const RommHeartbeatInfo &)> cb);
};

} // namespace duoretroid
