#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_screen_router.h"
#include "duo_theme.h"
#include "duo_ui.h"
#include "duosetup_app.h"
#include "setup_store.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSaveFile>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QThread>
#include <QUrl>

#include <clocale>
#include <cstdio>
#include <functional>

namespace duosetup {

namespace {

void pumpEvents(int ms = 200) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 30);
        QThread::msleep(10);
    }
}

bool waitUntil(const std::function<bool()> &pred, int timeoutMs = 12000) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        if (pred())
            return true;
        QThread::msleep(20);
    }
    QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
    return pred();
}

bool desktopEntryHasNoDisplayBeforeActions(const QString &path, bool expectedNoDisplay) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QString txt = QString::fromUtf8(f.readAll());
    if (txt.contains(QLatin1String("Hidden=")))
        return false;
    const int mainIdx = txt.indexOf(QLatin1String("[Desktop Entry]"));
    const QString needle = QStringLiteral("NoDisplay=%1").arg(expectedNoDisplay ? QStringLiteral("true") : QStringLiteral("false"));
    const int ndIdx = txt.indexOf(needle);
    const int actIdx = txt.indexOf(QLatin1String("[Desktop Action"));
    if (mainIdx < 0 || ndIdx < mainIdx)
        return false;
    if (actIdx >= 0 && ndIdx > actIdx)
        return false;
    return true;
}

QJsonObject readJsonObj(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

QJsonArray readJsonArr(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).array();
}

bool writeRawJson(const QString &path, const QJsonDocument &doc) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(doc.toJson(QJsonDocument::Indented));
    return f.commit();
}

bool isOwnerOnly0600(const QString &path) {
    const QFile::Permissions p = QFileInfo(path).permissions();
    const bool ownerOk = p.testFlag(QFileDevice::ReadOwner) && p.testFlag(QFileDevice::WriteOwner);
    const bool othersLeak = p.testFlag(QFileDevice::ReadGroup) || p.testFlag(QFileDevice::WriteGroup) ||
                            p.testFlag(QFileDevice::ReadOther) || p.testFlag(QFileDevice::WriteOther);
    return QFileInfo::exists(path) && ownerOk && !othersLeak;
}

QJsonObject fetchAudit(const QString &serverUrl) {
    QNetworkAccessManager nam;
    QNetworkRequest req{QUrl(serverUrl + QStringLiteral("/__audit"))};
    req.setTransferTimeout(5000);
    QNetworkReply *reply = nam.get(req);
    QEventLoop loop;
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    const QByteArray bytes = reply->readAll();
    reply->deleteLater();
    return QJsonDocument::fromJson(bytes).object();
}

} // namespace

class DuoSetupSelfTest {
public:
    static int run(const QString &serverUrl, const QString &shotDir, bool forceSingle) {
        auto fail = [](const QString &msg) -> int {
            std::fprintf(stderr, "DUOSETUP_SELFTEST_FAIL: %s\n", qPrintable(msg));
            return 1;
        };

        qputenv("DUOSETUP_SKIP_SYCOCA", "1");

        // Pre-seed non-auth settings & secondary DuoGuac profile BEFORE constructing windows when testing with server
        if (!serverUrl.isEmpty()) {
            QJsonObject finSeed;
            finSeed.insert(QStringLiteral("maxBitrateMbps"), 20);
            finSeed.insert(QStringLiteral("themeMode"), QStringLiteral("amoled"));
            if (!writeRawJson(SetupStore::appConfigPath(QStringLiteral("duofin")), QJsonDocument(finSeed)))
                return fail(QStringLiteral("Failed to seed duofin config.json"));

            QJsonObject otherProf;
            otherProf.insert(QStringLiteral("id"), QStringLiteral("existing-other"));
            otherProf.insert(QStringLiteral("name"), QStringLiteral("Backup Lab"));
            otherProf.insert(QStringLiteral("baseUrl"), QStringLiteral("https://other.example.com/guacamole/"));
            otherProf.insert(QStringLiteral("username"), QStringLiteral("otheruser"));
            otherProf.insert(QStringLiteral("rememberPassword"), false);
            otherProf.insert(QStringLiteral("createdAtMs"), static_cast<qint64>(1000));
            QJsonArray profArr;
            profArr.append(otherProf);
            if (!writeRawJson(SetupStore::duoGuacProfilesPath(), QJsonDocument(profArr)))
                return fail(QStringLiteral("Failed to seed DuoGuac profiles.json"));
        }

        SetupStageWindow stage;
        SetupDeckWindow deck(&stage);

        duoshared::DuoScreenRouter router(
            QStringLiteral("duosetup"),
            QStringLiteral("DuoSetup Overview"),
            QStringLiteral("DuoSetup Checklist"),
            true,
            false);
        QObject::connect(&router, &duoshared::DuoScreenRouter::screensChanged,
                         &deck, &SetupDeckWindow::onScreensChanged);
        router.attach(&stage, &deck, forceSingle);
        router.applyPlacement();
        pumpEvents(350);

        // 1. Default state: ALL 7 Duo apps (including DuoGuac) checked ON
        if (deck.m_checks.size() != 7 || !deck.m_checks.contains(QStringLiteral("duoguac")))
            return fail(QStringLiteral("Expected 7 apps including duoguac, got %1").arg(deck.m_checks.size()));
        for (auto it = deck.m_checks.constBegin(); it != deck.m_checks.constEnd(); ++it) {
            if (!it.value()->isChecked())
                return fail(QStringLiteral("App %1 not checked ON by default").arg(it.key()));
        }

        // Seed duofin.desktop with a [Desktop Action] block to prove NoDisplay= goes inside [Desktop Entry]
        {
            const QString finDesktop = SetupStore::desktopFilePath(QStringLiteral("duofin"));
            QDir().mkpath(QFileInfo(finDesktop).absolutePath());
            QSaveFile df(finDesktop);
            if (!df.open(QIODevice::WriteOnly))
                return fail(QStringLiteral("Failed to seed duofin.desktop"));
            df.write("[Desktop Entry]\nType=Application\nName=DuoFin\nExec=/usr/local/bin/duofin\n\n"
                     "[Desktop Action Play]\nName=Play Recent\nExec=/usr/local/bin/duofin\n");
            if (!df.commit())
                return fail(QStringLiteral("Failed to commit seeded duofin.desktop"));
        }

        // 2. Toggle subset OFF -> Apply -> verify .desktop NoDisplay= inside [Desktop Entry] -> Enable All restores
        deck.m_checks.value(QStringLiteral("duofin"))->setChecked(false);
        deck.m_checks.value(QStringLiteral("duotube"))->setChecked(false);
        deck.m_checks.value(QStringLiteral("duospot"))->setChecked(false);
        deck.m_checks.value(QStringLiteral("duoguac"))->setChecked(false);
        deck.m_applyBtn->click();
        pumpEvents(150);

        const QMap<QString, bool> reloaded = SetupStore::loadEnabledMap();
        if (reloaded.value(QStringLiteral("duofin"), true) ||
            reloaded.value(QStringLiteral("duotube"), true) ||
            reloaded.value(QStringLiteral("duospot"), true) ||
            reloaded.value(QStringLiteral("duoguac"), true)) {
            return fail(QStringLiteral("enabled.json did not persist disabled subset"));
        }
        if (!desktopEntryHasNoDisplayBeforeActions(SetupStore::desktopFilePath(QStringLiteral("duofin")), true))
            return fail(QStringLiteral("duofin.desktop NoDisplay=true missing or placed after [Desktop Action]"));
        if (QFileInfo::exists(SetupStore::resolveExecPath(QStringLiteral("duoguac"), QStringLiteral("/usr/local/bin/duoguac"))) &&
            !desktopEntryHasNoDisplayBeforeActions(SetupStore::desktopFilePath(QStringLiteral("duoguac")), true)) {
            return fail(QStringLiteral("duoguac.desktop NoDisplay=true mismatch"));
        }

        deck.m_enableAllBtn->click();
        deck.m_applyBtn->click();
        pumpEvents(150);
        if (!desktopEntryHasNoDisplayBeforeActions(SetupStore::desktopFilePath(QStringLiteral("duofin")), false))
            return fail(QStringLiteral("Enable All did not restore NoDisplay=false in duofin.desktop"));
        std::printf("PASS: DuoSetup 7-app default-all-ON, toggle OFF, and Enable All (.desktop NoDisplay) verified\n");

        if (!shotDir.isEmpty()) {
            QDir().mkpath(shotDir);
            pumpEvents(120);
            deck.grab().save(shotDir + QStringLiteral("/duosetup_deck_list.png"));
        }

        // 3. Offline save + OSK mirror test with secret masking + Show toggle reset on app switch
        deck.selectAppForConfig(QStringLiteral("duoguac"), true);
        pumpEvents(150);
        deck.m_showSecretBtn->setChecked(true);
        if (deck.m_secretEdit->echoMode() != QLineEdit::Normal)
            return fail(QStringLiteral("Show button did not reveal secret field"));
        // Switch app -> Show button and EchoMode must reset to Password immediately
        deck.selectAppForConfig(QStringLiteral("duofin"), false);
        if (deck.m_showSecretBtn->isChecked() || deck.m_secretEdit->echoMode() != QLineEdit::Password)
            return fail(QStringLiteral("Secret Show toggle bled across app switch"));

        // Hidden server field check: DuoTube ytdlp mode must not mirror hidden "Server URL" to Stage
        deck.selectAppForConfig(QStringLiteral("duotube"), true);
        if (deck.m_modeCombo->count() >= 2) {
            deck.m_modeCombo->setCurrentIndex(1); // ytdlp
            pumpEvents(80);
            deck.m_oskWatcher->setSimulatedOpen(true);
            pumpEvents(120);
            for (QLabel *lbl : stage.findChildren<QLabel *>()) {
                if (lbl->isVisible() && lbl->text() == QLatin1String("Server URL"))
                    return fail(QStringLiteral("OSK dock showed hidden Server URL in DuoTube ytdlp mode"));
            }
            deck.m_oskWatcher->setSimulatedOpen(false);
            pumpEvents(80);
            deck.m_modeCombo->setCurrentIndex(0);
        }

        deck.selectAppForConfig(QStringLiteral("duoguac"), true);
        pumpEvents(120);
        deck.m_oskWatcher->setSimulatedOpen(true);
        deck.m_secretEdit->setFocus();
        deck.m_secretEdit->setText(QStringLiteral("guacpass"));
        pumpEvents(180);
        if (stage.m_stack->currentIndex() != 1)
            return fail(QStringLiteral("Opening OSK did not switch Stage to DuoKeyboardMirrorWidget"));
        bool leakedInLabels = false;
        for (QLabel *lbl : stage.findChildren<QLabel *>()) {
            if (lbl->text().contains(QStringLiteral("guacpass")))
                leakedInLabels = true;
        }
        if (leakedInLabels)
            return fail(QStringLiteral("Plaintext secret appeared in Stage keyboard mirror"));
        deck.m_oskWatcher->setSimulatedOpen(false);
        pumpEvents(150);
        if (stage.m_stack->currentIndex() != 0)
            return fail(QStringLiteral("Closing OSK did not restore Stage dashboard"));
        deck.m_oskWatcher->setSimulatedOpen(std::nullopt);
        std::printf("PASS: DuoSetup OSK mirror, secret masking, and Show reset verified\n");

        if (serverUrl.isEmpty()) {
            deck.m_serverEdit->setText(QStringLiteral("guac.example.local:8080"));
            deck.m_userEdit->setText(QStringLiteral("guacadmin"));
            deck.m_secretEdit->setText(QStringLiteral("guacpass"));
            deck.m_saveOfflineBtn->click();
            pumpEvents(150);
            if (!isOwnerOnly0600(SetupStore::duoGuacCredentialsPath()))
                return fail(QStringLiteral("DuoGuac offline save did not set 0600 permissions"));
            std::printf("PASS: DuoSetup offline config test completed\n");
            return 0;
        }

        // 4. Full live Test + Save across ALL 7 backends against mock_suite_server.py
        const QUrl parsed(serverUrl);
        const QString bareHostPort = parsed.host() + QLatin1Char(':') + QString::number(parsed.port());
        const QString wrongHttps = QStringLiteral("https://") + bareHostPort;

        auto waitSaveOk = [&](const QString &appName, const QString &expectedSubstr) -> bool {
            const bool ok = waitUntil([&]() {
                return !deck.m_cfgErrorLabel->isVisible() &&
                       deck.m_cfgStatusLabel->text().contains(expectedSubstr, Qt::CaseSensitive);
            });
            if (!ok) {
                std::fprintf(stderr, "%s failure: status='%s' error='%s'\n",
                             qPrintable(appName),
                             qPrintable(deck.m_cfgStatusLabel->text()),
                             qPrintable(deck.m_cfgErrorLabel->text()));
            }
            return ok;
        };

        // 4a. DuoFin (deviceId parity + wrong https fallback + Quick Connect cancel recovery + Quick Connect pair)
        deck.selectAppForConfig(QStringLiteral("duofin"), true);
        deck.m_serverEdit->setText(wrongHttps);
        deck.m_userEdit->setText(QStringLiteral("finuser"));
        deck.m_secretEdit->setText(QStringLiteral("finpass"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duofin_pw"), QStringLiteral("Verified & saved DuoFin")))
            return 1;
        const QJsonObject finCfg = readJsonObj(SetupStore::appConfigPath(QStringLiteral("duofin")));
        if (finCfg.value(QStringLiteral("accessToken")).toString() != QLatin1String("fin-tok-1") ||
            finCfg.value(QStringLiteral("deviceId")).toString().isEmpty() ||
            finCfg.value(QStringLiteral("maxBitrateMbps")).toInt() != 20 ||
            !isOwnerOnly0600(SetupStore::appConfigPath(QStringLiteral("duofin")))) {
            return fail(QStringLiteral("DuoFin config/deviceId mismatch or lost maxBitrateMbps"));
        }

        // Quick Connect initiate -> Cancel -> must re-enable Test+Save/SaveOffline/Clear immediately!
        deck.m_qcBtn->click();
        if (!waitUntil([&]() { return deck.m_qcBtn->text() == QLatin1String("Cancel Code"); }, 6000))
            return fail(QStringLiteral("Quick Connect did not reach Cancel Code state"));
        deck.m_qcBtn->click();
        pumpEvents(100);
        if (!deck.m_testSaveBtn->isEnabled() || !deck.m_saveOfflineBtn->isEnabled() || !deck.m_clearCredBtn->isEnabled())
            return fail(QStringLiteral("Quick Connect Cancel left action buttons disabled"));

        // Quick Connect full completion
        deck.m_qcBtn->click();
        if (!waitUntil([&]() {
                return deck.m_cfgStatusLabel->text().contains(QStringLiteral("Quick Connect paired & saved DuoFin"));
            })) {
            return fail(QStringLiteral("DuoFin Quick Connect pairing did not finish"));
        }
        const QJsonObject finQcCfg = readJsonObj(SetupStore::appConfigPath(QStringLiteral("duofin")));
        if (finQcCfg.value(QStringLiteral("accessToken")).toString() != QLatin1String("fin-qc-tok") ||
            finQcCfg.value(QStringLiteral("maxBitrateMbps")).toInt() != 20) {
            return fail(QStringLiteral("DuoFin Quick Connect config mismatch"));
        }

        // 4b. DuoBooks (bare host:port + Save Offline stale token clear on changed URL + re-auth)
        deck.selectAppForConfig(QStringLiteral("duobooks"), true);
        deck.m_serverEdit->setText(bareHostPort);
        deck.m_userEdit->setText(QStringLiteral("bookuser"));
        deck.m_secretEdit->setText(QStringLiteral("bookpass"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duobooks"), QStringLiteral("Verified & saved DuoBooks")))
            return 1;
        deck.m_serverEdit->setText(serverUrl + QStringLiteral("/other-books"));
        deck.m_saveOfflineBtn->click();
        pumpEvents(120);
        if (!readJsonObj(SetupStore::appConfigPath(QStringLiteral("duobooks"))).value(QStringLiteral("token")).toString().isEmpty())
            return fail(QStringLiteral("Save Offline on changed URL did not clear stale DuoBooks token"));
        deck.m_serverEdit->setText(bareHostPort);
        deck.m_secretEdit->setText(QStringLiteral("bookpass"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duobooks"), QStringLiteral("Verified & saved DuoBooks")))
            return 1;
        if (readJsonObj(SetupStore::appConfigPath(QStringLiteral("duobooks"))).value(QStringLiteral("token")).toString() != QLatin1String("abs-tok-1") ||
            !isOwnerOnly0600(SetupStore::appConfigPath(QStringLiteral("duobooks")))) {
            return fail(QStringLiteral("DuoBooks config/perms mismatch"));
        }

        // 4c. DuoManga (REST mode, bare host:port)
        deck.selectAppForConfig(QStringLiteral("duomanga"), true);
        deck.m_modeCombo->setCurrentIndex(0);
        deck.m_serverEdit->setText(bareHostPort);
        deck.m_userEdit->setText(QStringLiteral("mangauser"));
        deck.m_secretEdit->setText(QStringLiteral("mangapass"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duomanga"), QStringLiteral("Verified & saved DuoManga")))
            return 1;
        const QJsonObject mangaCfg = readJsonObj(SetupStore::appConfigPath(QStringLiteral("duomanga")));
        if (mangaCfg.value(QStringLiteral("token")).toString() != QLatin1String("kav-jwt-1") ||
            mangaCfg.value(QStringLiteral("apiKey")).toString() != QLatin1String("kav-api-1") ||
            !isOwnerOnly0600(SetupStore::appConfigPath(QStringLiteral("duomanga")))) {
            return fail(QStringLiteral("DuoManga config/perms mismatch"));
        }

        // 4d. DuoRead (wrong https:// + Basic Auth)
        deck.selectAppForConfig(QStringLiteral("duoread"), true);
        deck.m_serverEdit->setText(wrongHttps);
        deck.m_userEdit->setText(QStringLiteral("reader"));
        deck.m_secretEdit->setText(QStringLiteral("readpass"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duoread"), QStringLiteral("Verified & saved DuoRead")))
            return 1;
        const QJsonObject readCfg = readJsonObj(SetupStore::appConfigPath(QStringLiteral("duoread")));
        if (readCfg.value(QStringLiteral("username")).toString() != QLatin1String("reader") ||
            readCfg.value(QStringLiteral("password")).toString() != QLatin1String("readpass") ||
            !isOwnerOnly0600(SetupStore::appConfigPath(QStringLiteral("duoread")))) {
            return fail(QStringLiteral("DuoRead config/perms mismatch"));
        }

        // 4e. DuoTube (Piped backend + Invidious apiFlavor persistence + YouTube + Music label)
        deck.selectAppForConfig(QStringLiteral("duotube"), true);
        deck.m_modeCombo->setCurrentIndex(0); // piped
        deck.m_serverEdit->setText(serverUrl + QStringLiteral("/invidious"));
        deck.m_regionEdit->setText(QStringLiteral("US"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duotube_inv"), QStringLiteral("Verified & saved Invidious")))
            return 1;
        const QJsonObject tubeInvCfg = readJsonObj(SetupStore::appConfigPath(QStringLiteral("duotube")));
        if (tubeInvCfg.value(QStringLiteral("apiFlavor")).toString() != QLatin1String("invidious") ||
            tubeInvCfg.value(QStringLiteral("profileLabel")).toString() != QLatin1String("YouTube + Music")) {
            return fail(QStringLiteral("DuoTube Invidious apiFlavor or profileLabel mismatch"));
        }
        deck.m_serverEdit->setText(bareHostPort);
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duotube"), QStringLiteral("Verified & saved Piped")))
            return 1;
        if (readJsonObj(SetupStore::appConfigPath(QStringLiteral("duotube"))).value(QStringLiteral("apiFlavor")).toString() != QLatin1String("piped") ||
            !isOwnerOnly0600(SetupStore::appConfigPath(QStringLiteral("duotube")))) {
            return fail(QStringLiteral("DuoTube Piped config/perms mismatch"));
        }

        // 4f. DuoSpot (Bearer token verification)
        deck.selectAppForConfig(QStringLiteral("duospot"), true);
        deck.m_serverEdit->setText(bareHostPort);
        deck.m_secretEdit->setText(QStringLiteral("spot-tok-123"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duospot"), QStringLiteral("Verified & saved DuoSpot")))
            return 1;
        const QJsonObject spotCfg = readJsonObj(SetupStore::appConfigPath(QStringLiteral("duospot")));
        if (spotCfg.value(QStringLiteral("accessToken")).toString() != QLatin1String("spot-tok-123") ||
            spotCfg.value(QStringLiteral("userDisplayName")).toString() != QLatin1String("SpotTester") ||
            !isOwnerOnly0600(SetupStore::appConfigPath(QStringLiteral("duospot")))) {
            return fail(QStringLiteral("DuoSpot config/perms mismatch"));
        }

        // 4g. DuoGuac (Test+Save -> edit extraId + blank password via Save Offline -> preserves ID, credentials, normalizes URL)
        deck.selectAppForConfig(QStringLiteral("duoguac"), true);
        deck.m_profileEdit->setText(QStringLiteral("Home Guacamole"));
        deck.m_serverEdit->setText(bareHostPort);
        deck.m_userEdit->setText(QStringLiteral("guacadmin"));
        deck.m_secretEdit->setText(QStringLiteral("guacpass"));
        deck.m_testSaveBtn->click();
        if (!waitSaveOk(QStringLiteral("duoguac"), QStringLiteral("Verified & saved DuoGuac")))
            return 1;

        const QString savedGuacId = deck.m_editingExtraId;
        if (savedGuacId.isEmpty())
            return fail(QStringLiteral("DuoGuac editingExtraId empty after Test+Save"));

        // Rename & clear secret box -> Save Offline must preserve savedGuacId (count stays 2) & keep "guacpass"!
        deck.m_profileEdit->setText(QStringLiteral("Home Guac Edited"));
        deck.m_secretEdit->clear();
        deck.m_saveOfflineBtn->click();
        pumpEvents(150);

        const QJsonArray guacProfs = readJsonArr(SetupStore::duoGuacProfilesPath());
        const QJsonObject guacCreds = readJsonObj(SetupStore::duoGuacCredentialsPath());
        if (guacProfs.size() != 2 ||
            !isOwnerOnly0600(SetupStore::duoGuacProfilesPath()) ||
            !isOwnerOnly0600(SetupStore::duoGuacCredentialsPath())) {
            return fail(QStringLiteral("DuoGuac profiles/credentials file count or 0600 permissions failed"));
        }
        bool foundSeed = false;
        QString newProfId;
        for (const QJsonValue &v : guacProfs) {
            const QJsonObject o = v.toObject();
            if (o.value(QStringLiteral("id")).toString() == QLatin1String("existing-other")) {
                foundSeed = (o.value(QStringLiteral("baseUrl")).toString() == QLatin1String("https://other.example.com/guacamole/"));
            } else if (o.value(QStringLiteral("id")).toString() == savedGuacId) {
                newProfId = savedGuacId;
                if (o.value(QStringLiteral("name")).toString() != QLatin1String("Home Guac Edited") ||
                    o.value(QStringLiteral("baseUrl")).toString() != (serverUrl + QStringLiteral("/guacamole/")) ||
                    !o.value(QStringLiteral("rememberPassword")).toBool(false)) {
                    return fail(QStringLiteral("Edited DuoGuac profile fields mismatch"));
                }
            }
        }
        if (!foundSeed || newProfId.isEmpty() ||
            guacCreds.value(newProfId).toObject().value(QStringLiteral("password")).toString() != QLatin1String("guacpass")) {
            return fail(QStringLiteral("DuoGuac existing-other profile lost or saved password wiped"));
        }

        // Verify Stage shows 7 / 7 Ready and NEVER displays any plaintext secret/token
        if (!stage.m_summaryLabel->text().contains(QStringLiteral("7 / 7 Enabled")) ||
            !stage.m_summaryLabel->text().contains(QStringLiteral("7 / 7 Ready"))) {
            return fail(QStringLiteral("Unexpected Stage summary label: %1").arg(stage.m_summaryLabel->text()));
        }
        for (int r = 0; r < stage.m_overviewList->count(); ++r) {
            const QString txt = stage.m_overviewList->item(r)->text();
            for (const char *sec : {"finpass", "bookpass", "mangapass", "readpass", "spot-tok-123", "guacpass"}) {
                if (txt.contains(QLatin1String(sec)))
                    return fail(QStringLiteral("Secret leaked on Stage overview list"));
            }
        }

        if (!shotDir.isEmpty()) {
            pumpEvents(150);
            stage.grab().save(shotDir + QStringLiteral("/duosetup_stage.png"));
            deck.grab().save(shotDir + QStringLiteral("/duosetup_deck_config.png"));
            deck.m_tabStack->setCurrentIndex(0);
            deck.m_header->setActiveTab(0);
            deck.syncChecklistUi();
            pumpEvents(150);
            deck.grab().save(shotDir + QStringLiteral("/duosetup_deck_list.png"));
        }

        const QJsonObject audit = fetchAudit(serverUrl);
        const QJsonArray finDevIds = audit.value(QStringLiteral("jellyfin_device_ids")).toArray();
        bool deviceIdMatched = false;
        const QString savedDevId = finCfg.value(QStringLiteral("deviceId")).toString();
        for (const auto &v : finDevIds) {
            if (v.toString() == savedDevId)
                deviceIdMatched = true;
        }
        if (!deviceIdMatched ||
            audit.value(QStringLiteral("jellyfin_pw")).toInt() < 1 ||
            audit.value(QStringLiteral("jellyfin_qc")).toInt() < 1 ||
            audit.value(QStringLiteral("abs_login")).toInt() < 1 ||
            audit.value(QStringLiteral("kavita_login")).toInt() < 1 ||
            audit.value(QStringLiteral("calibre_opds")).toInt() < 1 ||
            audit.value(QStringLiteral("piped_trending")).toInt() < 1 ||
            audit.value(QStringLiteral("invidious_trending")).toInt() < 1 ||
            audit.value(QStringLiteral("spotify_me")).toInt() < 1 ||
            audit.value(QStringLiteral("guac_tokens")).toInt() < 1) {
            return fail(QStringLiteral("Server audit missing expected hits or deviceId parity: %1")
                            .arg(QString::fromUtf8(QJsonDocument(audit).toJson(QJsonDocument::Compact))));
        }

        std::printf("PASS: Live Test + Save verified across all 7 apps (DuoFin+QC, DuoBooks, DuoManga, DuoRead, DuoTube, DuoSpot, DuoGuac)\n");
        std::printf("Audit: %s\n", QJsonDocument(audit).toJson(QJsonDocument::Compact).constData());
        return 0;
    }
};

} // namespace duosetup

int main(int argc, char *argv[]) {
    QGuiApplication::setDesktopFileName(QStringLiteral("duosetup"));
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("duosetup"));
    app.setApplicationDisplayName(QStringLiteral("Duo Suite Setup"));
    app.setApplicationVersion(QStringLiteral(DUOSETUP_VERSION));
    duoshared::installDuoCheckBoxStyle(&app, duoshared::AppId::DuoSetup);
    app.setWindowIcon(duoshared::createDualScreenAppIcon(duoshared::AppId::DuoSetup));
    std::setlocale(LC_NUMERIC, "C");

    QCommandLineParser parser;
    QCommandLineOption serverOpt(QStringLiteral("server"), QStringLiteral("Unified mock server URL"), QStringLiteral("url"));
    QCommandLineOption shotDirOpt(QStringLiteral("shot-dir"), QStringLiteral("Save PNG screenshots"), QStringLiteral("dir"));
    QCommandLineOption singleOpt(QStringLiteral("single-screen"), QStringLiteral("Force single-screen"));
    parser.addOption(serverOpt);
    parser.addOption(shotDirOpt);
    parser.addOption(singleOpt);
    parser.process(app);

    return duosetup::DuoSetupSelfTest::run(
        parser.value(serverOpt),
        parser.value(shotDirOpt),
        parser.isSet(singleOpt));
}
