#pragma once

#include "setup_store.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace duosetup {

class SuiteAccountManager : public QObject {
    Q_OBJECT
public:
    explicit SuiteAccountManager(QObject *parent = nullptr);
    ~SuiteAccountManager() override;

    bool isBusy() const;
    bool isQuickConnectActive() const;

    void cancelPending();
    void testAndSave(const AppCredentialDraft &draft);
    bool saveOffline(const AppCredentialDraft &draft, QString *statusOut = nullptr);
    void startJellyfinQuickConnect(const QString &rawServerUrl);

Q_SIGNALS:
    void operationStatus(const QString &appId, const QString &message);
    void operationFinished(const QString &appId, bool ok, const QString &message);
    void jellyfinQuickConnectCode(const QString &code, const QString &resolvedServerUrl);

private Q_SLOTS:
    void onQuickConnectPollTick();

private:
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_activeReply;
    QTimer *m_qcPollTimer = nullptr;
    QString m_activeAppId;
    QString m_qcServerUrl;
    QString m_qcSecret;
    QString m_jellyfinDeviceId;
    bool m_qcInFlight = false;

    void trackReply(QNetworkReply *reply);
    void finishOp(const QString &appId, bool ok, const QString &message);

    // Per-app probe/auth chains
    void probeFin(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);
    void authFinPassword(const AppCredentialDraft &draft, const QString &resolvedUrl);

    void probeFinQuickConnect(const QStringList &cands, int idx, const QString &firstErr);
    void initiateFinQuickConnect(const QString &resolvedUrl);
    void completeFinQuickConnect();

    void probeBooks(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);
    void authBooks(const AppCredentialDraft &draft, const QString &resolvedUrl);

    void probeManga(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);
    void authMangaRest(const AppCredentialDraft &draft, const QString &resolvedUrl);

    void probeRead(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);
    void authRead(const AppCredentialDraft &draft, const QString &resolvedUrl);

    void probeTubePiped(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);

    void probeSpot(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);
    void authSpot(const AppCredentialDraft &draft, const QString &resolvedBaseUrl);

    void probeGuac(const AppCredentialDraft &draft, const QStringList &cands, int idx, const QString &firstErr);
    void authGuac(const AppCredentialDraft &draft, const QString &resolvedBaseUrl);

    QString ensureJellyfinDeviceId();
    QString jellyfinAuthHeader(const QString &token = {}) const;
};

} // namespace duosetup
