#include "duosetup_app.h"
#include "account_manager.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace duosetup {

namespace {

int appIndexForId(const QVector<SuiteAppEntry> &catalog, const QString &id) {
    for (int i = 0; i < catalog.size(); ++i) {
        if (catalog[i].id == id)
            return i;
    }
    return 0;
}

AppAccountSummary summaryForId(const QVector<AppAccountSummary> &summaries, const QString &id) {
    for (const auto &s : summaries) {
        if (s.appId == id)
            return s;
    }
    return {};
}

} // namespace

// ---------------------------------------------------------------------------
// SetupStageWindow (Top Screen DSI-1 1200x675 — Unified Overview + OSK Mirror)
// ---------------------------------------------------------------------------

SetupStageWindow::SetupStageWindow(QWidget *parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSetup Overview"));
    buildUi();
    applyTheme(duoshared::parseThemeMode(SetupStore::loadThemeMode()));
}

void SetupStageWindow::buildUi() {
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_stack = new QStackedWidget(this);
    rootLay->addWidget(m_stack);

    auto *dashPage = new QWidget(m_stack);
    dashPage->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(dashPage);
    lay->setContentsMargins(32, 16, 32, 16);
    lay->setSpacing(10);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(16);
    auto *iconLbl = new QLabel(dashPage);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(58, duoshared::AppId::DuoSetup));

    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(3);
    auto *titleLbl = new QLabel(QStringLiteral("Duo Setup"), dashPage);
    titleLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *subLbl = new QLabel(QStringLiteral("Apps and accounts"), dashPage);
    subLbl->setObjectName(QStringLiteral("SecondaryText"));
    subLbl->setWordWrap(true);
    titleCol->addWidget(titleLbl);
    titleCol->addWidget(subLbl);

    m_summaryLabel = new QLabel(QStringLiteral("7 / 7 Enabled  ·  0 / 7 Ready"), dashPage);
    m_summaryLabel->setObjectName(QStringLiteral("UserPill"));

    m_themeBtn = new QPushButton(QStringLiteral("Theme"), dashPage);
    m_themeBtn->setMinimumHeight(40);
    connect(m_themeBtn, &QPushButton::clicked, this, &SetupStageWindow::themeToggleRequested);

    hdrRow->addWidget(iconLbl);
    hdrRow->addLayout(titleCol, 1);
    hdrRow->addWidget(m_summaryLabel);
    hdrRow->addWidget(m_themeBtn);
    lay->addLayout(hdrRow);

    m_overviewList = new QListWidget(dashPage);
    m_overviewList->setIconSize(QSize(44, 44));
    duoshared::enableTouchScroll(m_overviewList);
    lay->addWidget(m_overviewList, 1);

    m_statusLabel = new QLabel(QStringLiteral("Select an app to configure"), dashPage);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_statusLabel);

    m_stack->addWidget(dashPage);

    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoSetup, m_stack);
    m_stack->addWidget(m_oskDockHost);
}

void SetupStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSetup));
    if (m_themeBtn)
        m_themeBtn->setText(duoshared::themeModeDisplayName(mode));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
}

void SetupStageWindow::updateOverview(const QMap<QString, bool> &enabledMap,
                                      const QVector<AppAccountSummary> &summaries,
                                      const QString &statusText,
                                      const QString &highlightAppId) {
    const auto apps = SetupStore::catalog();
    int onCount = 0;
    int readyCount = 0;
    int highlightRow = -1;
    m_overviewList->clear();

    for (int i = 0; i < apps.size(); ++i) {
        const auto &a = apps[i];
        const bool on = enabledMap.value(a.id, a.enabledByDefault);
        if (on) ++onCount;
        const AppAccountSummary sum = summaryForId(summaries, a.id);
        if (sum.configured) ++readyCount;
        if (a.id == highlightAppId)
            highlightRow = i;

        const QString visBadge = on ? QStringLiteral("[ENABLED]") : QStringLiteral("[HIDDEN]");
        const QString line1 = QStringLiteral("%1 (%2)  %3").arg(a.name, a.role, visBadge);
        const QString line2 = sum.statusSummary.isEmpty() ? a.description : sum.statusSummary;
        auto *it = new QListWidgetItem(
            QIcon(duoshared::renderDualScreenAppIconPixmap(44, a.brandId)),
            QStringLiteral("%1\n%2").arg(line1, line2),
            m_overviewList);
        it->setSizeHint(QSize(0, 68));
    }

    if (highlightRow >= 0 && highlightRow < m_overviewList->count())
        m_overviewList->setCurrentRow(highlightRow);

    m_summaryLabel->setText(QStringLiteral("%1 / %2 Enabled  ·  %3 / %2 Ready")
                                .arg(onCount)
                                .arg(apps.size())
                                .arg(readyCount));
    if (!statusText.isEmpty()) {
        m_lastStatus = statusText;
        m_statusLabel->setText(statusText);
    }
}

void SetupStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !m_stack || !deckContent)
        return;
    m_oskDockHost->dockWidget(deckContent);
    m_stack->setCurrentIndex(1);
}

void SetupStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost || !m_stack)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    m_stack->setCurrentIndex(0);
}

bool SetupStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

void SetupStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

// ---------------------------------------------------------------------------
// SetupDeckWindow (Bottom Screen DP-1 800x600 — Checklist + Unified Auth)
// ---------------------------------------------------------------------------

SetupDeckWindow::SetupDeckWindow(SetupStageWindow *stage, QWidget *parent)
    : QWidget(parent),
      m_stage(stage),
      m_oskWatcher(new duoshared::DuoOskWatcher(this)),
      m_accounts(new SuiteAccountManager(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSetup Checklist"));

    m_themeMode = SetupStore::loadThemeMode();
    m_catalog = SetupStore::catalog();
    m_enabled = SetupStore::loadEnabledMap();
    m_summaries = SetupStore::loadAllSummaries();

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_themeMode));
    syncChecklistUi();
    selectAppForConfig(m_catalog.first().id, false);

    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskUiState();
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *) {
        syncOskUiState();
    });
    for (QLineEdit *le : {m_profileEdit, m_serverEdit, m_userEdit, m_secretEdit, m_regionEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }

    connect(m_accounts, &SuiteAccountManager::operationStatus, this, [this](const QString &appId, const QString &msg) {
        if (appId == m_currentAppId) {
            m_cfgErrorLabel->hide();
            m_cfgStatusLabel->setText(msg);
            syncOskUiState();
        }
    });
    connect(m_accounts, &SuiteAccountManager::jellyfinQuickConnectCode, this, [this](const QString &code, const QString &resolvedUrl) {
        if (m_currentAppId != QLatin1String("duofin"))
            return;
        if (!resolvedUrl.isEmpty()) {
            QSignalBlocker b(m_serverEdit);
            m_serverEdit->setText(resolvedUrl);
        }
        QString formatted = code;
        if (formatted.size() == 6)
            formatted = formatted.left(3) + QLatin1Char(' ') + formatted.mid(3);
        m_qcCodeLabel->setText(formatted);
        m_qcBtn->setText(QStringLiteral("Cancel Code"));
        syncOskUiState();
    });
    connect(m_accounts, &SuiteAccountManager::operationFinished, this, [this](const QString &appId, bool ok, const QString &msg) {
        setBusyState(false);
        m_qcBtn->setText(QStringLiteral("Quick Connect"));
        if (ok) {
            m_qcCodeLabel->setText(QStringLiteral("--- ---"));
            m_cfgErrorLabel->hide();
            m_cfgStatusLabel->setText(msg);
            m_statusLabel->setText(msg);
            refreshSummaries();
            // Reload saved draft so secret/token/resolved URL stay synced cleanly
            if (appId == m_currentAppId)
                selectAppForConfig(appId, false);
            // Keep confirmation status visible after draft reload
            m_cfgStatusLabel->setText(msg);
        } else {
            m_cfgStatusLabel->setText(QStringLiteral("Verification failed"));
            m_cfgErrorLabel->setText(msg);
            m_cfgErrorLabel->show();
        }
        syncOskUiState();
    });

    m_gamepad = new duoshared::DuoGamepad(this);
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button b) {
        if (b == duoshared::DuoGamepad::Button::Start) {
            if (m_tabStack->currentIndex() == 0)
                onApplyClicked();
            else
                onTestAndSaveClicked();
        } else if (b == duoshared::DuoGamepad::Button::L1 && m_tabStack->currentIndex() == 1) {
            const int cur = appIndexForId(m_catalog, m_currentAppId);
            const int next = (cur + m_catalog.size() - 1) % m_catalog.size();
            selectAppForConfig(m_catalog[next].id, false);
        } else if (b == duoshared::DuoGamepad::Button::R1 && m_tabStack->currentIndex() == 1) {
            const int cur = appIndexForId(m_catalog, m_currentAppId);
            const int next = (cur + 1) % m_catalog.size();
            selectAppForConfig(m_catalog[next].id, false);
        }
    });

    if (m_stage)
        connect(m_stage, &SetupStageWindow::themeToggleRequested, this, &SetupDeckWindow::toggleTheme);

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(15000);
    connect(m_telemetryTimer, &QTimer::timeout, this, [this]() {
        if (m_header) {
            m_header->setUserText(duoshared::readDeviceTelemetry(
                {m_lastDualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
        }
    });
    m_telemetryTimer->start();
}

void SetupDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    duoshared::DuoOskWatcher::hideOsk();
    if (m_accounts)
        m_accounts->cancelPending();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SetupDeckWindow::toggleTheme() {
    const auto cur = duoshared::parseThemeMode(m_themeMode);
    const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
    m_themeMode = duoshared::themeModeKey(next);
    SetupStore::saveEnabledMap(m_enabled, m_themeMode);
    applyTheme(next);
}

void SetupDeckWindow::resetSecretVisibility() {
    if (m_showSecretBtn) {
        QSignalBlocker b(m_showSecretBtn);
        m_showSecretBtn->setChecked(false);
        m_showSecretBtn->setText(QStringLiteral("Show"));
    }
    if (m_secretEdit)
        m_secretEdit->setEchoMode(QLineEdit::Password);
}

void SetupDeckWindow::buildUi() {
    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(0, 0, 0, 0);
    m_outerLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoSetup"), this);
    m_oskPlaceholder->hide();
    m_outerLayout->addWidget(m_oskPlaceholder);

    m_deckBody = new QWidget(this);
    m_deckBody->setObjectName(QStringLiteral("DuoRoot"));
    auto *outer = new QVBoxLayout(m_deckBody);
    outer->setContentsMargins(12, 8, 12, 8);
    outer->setSpacing(6);

    m_header = new duoshared::DuoHeaderBar(m_deckBody);
    m_header->addTab(0, QStringLiteral("Apps / Status"));
    m_header->addTab(1, QStringLiteral("Configure Accounts"));
    m_header->setActiveTab(0);
    m_header->setThemeButtonVisible(true);
    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, [this](int id) {
        if (m_tabStack)
            m_tabStack->setCurrentIndex(id);
        m_header->setActiveTab(id);
        syncChecklistUi();
        syncOskUiState();
    });
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, &SetupDeckWindow::toggleTheme);
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &SetupDeckWindow::quitRequested);
    outer->addWidget(m_header);

    m_tabStack = new QStackedWidget(m_deckBody);
    outer->addWidget(m_tabStack, 1);
    m_outerLayout->addWidget(m_deckBody, 1);

    // =========================================================================
    // Page 0: Scrollable Apps / Status checklist (all 7 Duo apps + DuoGuac)
    // =========================================================================
    auto *page0 = new QWidget(m_tabStack);
    page0->setObjectName(QStringLiteral("PageContainer"));
    auto *p0Lay = new QVBoxLayout(page0);
    p0Lay->setContentsMargins(0, 0, 0, 0);
    p0Lay->setSpacing(6);

    auto *appsScroll = new QScrollArea(page0);
    appsScroll->setWidgetResizable(true);
    appsScroll->setFrameShape(QFrame::NoFrame);
    duoshared::enableTouchScroll(appsScroll);
    auto *appsContent = new QWidget(appsScroll);
    appsContent->setObjectName(QStringLiteral("ScrollContent"));
    auto *listLay = new QVBoxLayout(appsContent);
    listLay->setContentsMargins(0, 0, 2, 0);
    listLay->setSpacing(6);

    for (const auto &app : m_catalog) {
        auto *card = new QFrame(appsContent);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(10, 6, 10, 6);
        row->setSpacing(8);

        auto *iconLbl = new QLabel(card);
        iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(34, app.brandId));

        auto *cb = new QCheckBox(QStringLiteral("%1 (%2)").arg(app.name, app.role), card);
        cb->setMinimumHeight(44);
        cb->setChecked(m_enabled.value(app.id, app.enabledByDefault));
        connect(cb, &QCheckBox::toggled, this, [this, id = app.id, defExec = app.execPath](bool checked) {
            m_enabled[id] = checked;
            if (auto *lb = m_launchBtns.value(id, nullptr))
                lb->setEnabled(checked && QFileInfo::exists(SetupStore::resolveExecPath(id, defExec)));
            if (m_stage)
                m_stage->updateOverview(m_enabled, m_summaries, QStringLiteral("Unsaved changes"));
        });
        m_checks.insert(app.id, cb);

        auto *badge = new QLabel(QStringLiteral("Setup"), card);
        badge->setMinimumWidth(58);
        badge->setAlignment(Qt::AlignCenter);
        badge->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 700; color: #8B95A7;"));
        m_credBadges.insert(app.id, badge);

        auto *cfgBtn = new QPushButton(QStringLiteral("Configure"), card);
        cfgBtn->setMinimumHeight(44);
        connect(cfgBtn, &QPushButton::clicked, this, [this, id = app.id]() {
            selectAppForConfig(id, true);
        });
        m_cfgBtns.insert(app.id, cfgBtn);

        const QString resolvedExec = SetupStore::resolveExecPath(app.id, app.execPath);
        auto *launchBtn = new QPushButton(QStringLiteral("Launch"), card);
        launchBtn->setMinimumHeight(44);
        launchBtn->setEnabled(cb->isChecked() && QFileInfo::exists(resolvedExec));
        connect(launchBtn, &QPushButton::clicked, this, [this, id = app.id, defExec = app.execPath]() {
            const QString targetExec = SetupStore::resolveExecPath(id, defExec);
            if (QFileInfo::exists(targetExec)) {
                QProcess::startDetached(targetExec, {});
                // Minimize DuoSetup so its keepAbove Stage does not obscure the launched app
                if (m_stage) m_stage->showMinimized();
                showMinimized();
            }
        });
        m_launchBtns.insert(app.id, launchBtn);

        row->addWidget(iconLbl);
        row->addWidget(cb, 1);
        row->addWidget(badge);
        row->addWidget(cfgBtn);
        row->addWidget(launchBtn);
        listLay->addWidget(card);
    }
    listLay->addStretch(1);
    appsScroll->setWidget(appsContent);
    p0Lay->addWidget(appsScroll, 1);

    m_statusLabel = new QLabel(QStringLiteral("Ready"), page0);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    p0Lay->addWidget(m_statusLabel);

    auto *foot = new QHBoxLayout();
    foot->setSpacing(8);
    m_enableAllBtn = new QPushButton(QStringLiteral("Enable All"), page0);
    m_enableAllBtn->setMinimumHeight(44);
    connect(m_enableAllBtn, &QPushButton::clicked, this, &SetupDeckWindow::onEnableAllClicked);

    m_minimalBtn = new QPushButton(QStringLiteral("Minimal"), page0);
    m_minimalBtn->setMinimumHeight(44);
    connect(m_minimalBtn, &QPushButton::clicked, this, &SetupDeckWindow::onMinimalClicked);

    m_applyBtn = new QPushButton(QStringLiteral("Apply Launcher"), page0);
    m_applyBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_applyBtn->setMinimumHeight(44);
    connect(m_applyBtn, &QPushButton::clicked, this, &SetupDeckWindow::onApplyClicked);

    foot->addWidget(m_enableAllBtn);
    foot->addWidget(m_minimalBtn);
    foot->addWidget(m_applyBtn, 1);
    p0Lay->addLayout(foot);

    m_tabStack->addWidget(page0);

    // =========================================================================
    // Page 1: Unified Credential Setup (inputs positioned cleanly above OSK)
    // =========================================================================
    auto *page1 = new QWidget(m_tabStack);
    page1->setObjectName(QStringLiteral("PageContainer"));
    auto *p1Lay = new QVBoxLayout(page1);
    p1Lay->setContentsMargins(0, 0, 0, 0);
    p1Lay->setSpacing(8);

    // App selector strip
    m_cfgSelectorBar = new QWidget(page1);
    auto *selRow = new QHBoxLayout(m_cfgSelectorBar);
    selRow->setContentsMargins(0, 0, 0, 0);
    selRow->setSpacing(8);

    m_prevAppBtn = new QPushButton(QStringLiteral("< Prev"), m_cfgSelectorBar);
    connect(m_prevAppBtn, &QPushButton::clicked, this, [this]() {
        const int cur = appIndexForId(m_catalog, m_currentAppId);
        const int prev = (cur + m_catalog.size() - 1) % m_catalog.size();
        selectAppForConfig(m_catalog[prev].id, false);
    });

    m_appCombo = new QComboBox(m_cfgSelectorBar);
    for (const auto &app : m_catalog)
        m_appCombo->addItem(QStringLiteral("%1 (%2)").arg(app.name, app.role), app.id);
    duoshared::enableTouchCombo(m_appCombo);
    connect(m_appCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &SetupDeckWindow::onAppComboChanged);

    m_nextAppBtn = new QPushButton(QStringLiteral("Next >"), m_cfgSelectorBar);
    connect(m_nextAppBtn, &QPushButton::clicked, this, [this]() {
        const int cur = appIndexForId(m_catalog, m_currentAppId);
        const int next = (cur + 1) % m_catalog.size();
        selectAppForConfig(m_catalog[next].id, false);
    });

    m_oskToggleBtn = new QPushButton(QStringLiteral("Keyboard"), m_cfgSelectorBar);
    connect(m_oskToggleBtn, &QPushButton::clicked, this, []() { duoshared::DuoOskWatcher::toggleOsk(); });

    selRow->addWidget(m_prevAppBtn);
    selRow->addWidget(m_appCombo, 1);
    selRow->addWidget(m_nextAppBtn);
    selRow->addWidget(m_oskToggleBtn);
    p1Lay->addWidget(m_cfgSelectorBar);

    // Compact scrollable adaptive credentials card at top of Page 1 (keeps all inputs reachable under OSK)
    auto *formScroll = new QScrollArea(page1);
    formScroll->setFrameShape(QFrame::NoFrame);
    formScroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(formScroll);

    auto *formCard = new QFrame(formScroll);
    formCard->setObjectName(QStringLiteral("CardFrame"));
    auto *fLay = new QVBoxLayout(formCard);
    fLay->setContentsMargins(14, 10, 14, 10);
    fLay->setSpacing(8);

    // Mode + Region row (for DuoTube / DuoManga)
    m_modeRow = new QWidget(formCard);
    auto *modeLay = new QHBoxLayout(m_modeRow);
    modeLay->setContentsMargins(0, 0, 0, 0);
    modeLay->setSpacing(8);
    auto *modeLbl = new QLabel(QStringLiteral("Mode"), m_modeRow);
    modeLbl->setMinimumWidth(118);
    m_modeCombo = new QComboBox(m_modeRow);
    duoshared::enableTouchCombo(m_modeCombo);
    connect(m_modeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, &SetupDeckWindow::onModeComboChanged);
    modeLay->addWidget(modeLbl);
    modeLay->addWidget(m_modeCombo, 1);

    m_regionRow = new QWidget(m_modeRow);
    auto *regLay = new QHBoxLayout(m_regionRow);
    regLay->setContentsMargins(0, 0, 0, 0);
    regLay->setSpacing(6);
    auto *regLbl = new QLabel(QStringLiteral("Region"), m_regionRow);
    m_regionEdit = new QLineEdit(QStringLiteral("US"), m_regionRow);
    m_regionEdit->setMaximumWidth(90);
    regLay->addWidget(regLbl);
    regLay->addWidget(m_regionEdit);
    modeLay->addWidget(m_regionRow);
    fLay->addWidget(m_modeRow);

    // Profile name row (DuoGuac)
    m_profileRow = new QWidget(formCard);
    auto *profLay = new QHBoxLayout(m_profileRow);
    profLay->setContentsMargins(0, 0, 0, 0);
    profLay->setSpacing(8);
    auto *profLbl = new QLabel(QStringLiteral("Profile Name"), m_profileRow);
    profLbl->setMinimumWidth(118);
    m_profileEdit = new QLineEdit(m_profileRow);
    m_profileEdit->setPlaceholderText(QStringLiteral("Home Guacamole"));
    profLay->addWidget(profLbl);
    profLay->addWidget(m_profileEdit, 1);
    fLay->addWidget(m_profileRow);

    // Server URL row
    m_serverRow = new QWidget(formCard);
    auto *srvLay = new QHBoxLayout(m_serverRow);
    srvLay->setContentsMargins(0, 0, 0, 0);
    srvLay->setSpacing(8);
    m_serverLabel = new QLabel(QStringLiteral("Server URL"), m_serverRow);
    m_serverLabel->setMinimumWidth(118);
    m_serverEdit = new QLineEdit(m_serverRow);
    m_serverEdit->setPlaceholderText(QStringLiteral("server:port"));
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &SetupDeckWindow::onTestAndSaveClicked);
    srvLay->addWidget(m_serverLabel);
    srvLay->addWidget(m_serverEdit, 1);
    fLay->addWidget(m_serverRow);

    // Username row
    m_userRow = new QWidget(formCard);
    auto *usrLay = new QHBoxLayout(m_userRow);
    usrLay->setContentsMargins(0, 0, 0, 0);
    usrLay->setSpacing(8);
    m_userLabel = new QLabel(QStringLiteral("Username"), m_userRow);
    m_userLabel->setMinimumWidth(118);
    m_userEdit = new QLineEdit(m_userRow);
    m_userEdit->setPlaceholderText(QStringLiteral("Account username"));
    usrLay->addWidget(m_userLabel);
    usrLay->addWidget(m_userEdit, 1);
    fLay->addWidget(m_userRow);

    // Secret / Token row
    m_secretRow = new QWidget(formCard);
    auto *secLay = new QHBoxLayout(m_secretRow);
    secLay->setContentsMargins(0, 0, 0, 0);
    secLay->setSpacing(8);
    m_secretLabel = new QLabel(QStringLiteral("Password"), m_secretRow);
    m_secretLabel->setMinimumWidth(118);
    m_secretEdit = new QLineEdit(m_secretRow);
    m_secretEdit->setEchoMode(QLineEdit::Password);
    m_secretEdit->setPlaceholderText(QStringLiteral("Password"));
    connect(m_secretEdit, &QLineEdit::returnPressed, this, &SetupDeckWindow::onTestAndSaveClicked);
    m_showSecretBtn = new QPushButton(QStringLiteral("Show"), m_secretRow);
    m_showSecretBtn->setCheckable(true);
    m_showSecretBtn->setMinimumWidth(78);
    connect(m_showSecretBtn, &QPushButton::toggled, this, [this](bool shown) {
        m_secretEdit->setEchoMode(shown ? QLineEdit::Normal : QLineEdit::Password);
        m_showSecretBtn->setText(shown ? QStringLiteral("Hide") : QStringLiteral("Show"));
        syncOskUiState();
    });
    secLay->addWidget(m_secretLabel);
    secLay->addWidget(m_secretEdit, 1);
    secLay->addWidget(m_showSecretBtn);
    fLay->addWidget(m_secretRow);

    // Jellyfin Quick Connect row
    m_qcRow = new QWidget(formCard);
    auto *qcLay = new QHBoxLayout(m_qcRow);
    qcLay->setContentsMargins(0, 0, 0, 0);
    qcLay->setSpacing(10);
    m_qcBtn = new QPushButton(QStringLiteral("Quick Connect"), m_qcRow);
    connect(m_qcBtn, &QPushButton::clicked, this, &SetupDeckWindow::onQuickConnectClicked);
    m_qcCodeLabel = new QLabel(QStringLiteral("--- ---"), m_qcRow);
    m_qcCodeLabel->setObjectName(QStringLiteral("AccentText"));
    qcLay->addWidget(m_qcBtn);
    qcLay->addWidget(m_qcCodeLabel, 1);
    fLay->addWidget(m_qcRow);

    formScroll->setWidget(formCard);
    p1Lay->addWidget(formScroll, 1);

    m_cfgStatusLabel = new QLabel(QStringLiteral("Ready"), page1);
    m_cfgStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_cfgStatusLabel->setWordWrap(true);
    p1Lay->addWidget(m_cfgStatusLabel);

    m_cfgErrorLabel = new QLabel(page1);
    m_cfgErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_cfgErrorLabel->setWordWrap(true);
    m_cfgErrorLabel->hide();
    p1Lay->addWidget(m_cfgErrorLabel);

    auto *cfgFoot = new QHBoxLayout();
    cfgFoot->setSpacing(8);
    m_clearCredBtn = new QPushButton(QStringLiteral("Clear"), page1);
    m_clearCredBtn->setObjectName(QStringLiteral("DangerButton"));
    m_clearCredBtn->setMinimumHeight(44);
    connect(m_clearCredBtn, &QPushButton::clicked, this, &SetupDeckWindow::onClearCredsClicked);

    m_saveOfflineBtn = new QPushButton(QStringLiteral("Save Offline"), page1);
    m_saveOfflineBtn->setMinimumHeight(44);
    connect(m_saveOfflineBtn, &QPushButton::clicked, this, &SetupDeckWindow::onSaveOfflineClicked);

    m_testSaveBtn = new QPushButton(QStringLiteral("Test + Save"), page1);
    m_testSaveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_testSaveBtn->setMinimumHeight(44);
    connect(m_testSaveBtn, &QPushButton::clicked, this, &SetupDeckWindow::onTestAndSaveClicked);

    auto *aboutBtn = new QPushButton(QStringLiteral("About"), page1);
    aboutBtn->setMinimumHeight(44);
    connect(aboutBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("About DuoSetup"));
        dlg.setModal(true);
        dlg.resize(680, 440);
        dlg.setStyleSheet(duoshared::duoAppStyleSheet(
            duoshared::parseThemeMode(m_themeMode), duoshared::AppId::DuoSetup));
        auto *dLay = new QVBoxLayout(&dlg);
        dLay->setContentsMargins(18, 16, 18, 14);
        dLay->setSpacing(10);

        auto *hdr = new QLabel(QStringLiteral("DuoSetup v%1").arg(QStringLiteral(DUOSETUP_VERSION)), &dlg);
        hdr->setObjectName(QStringLiteral("PageTitle"));
        auto *summary = new QLabel(
            QStringLiteral("Unified launcher and account setup manager for the Duo Suite."), &dlg);
        summary->setObjectName(QStringLiteral("SecondaryText"));
        summary->setWordWrap(true);
        dLay->addWidget(hdr);
        dLay->addWidget(summary);

        auto *sa = new QScrollArea(&dlg);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        duoshared::enableTouchScroll(sa);
        auto *card = new QFrame(sa);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(14, 12, 14, 12);
        cLay->setSpacing(8);

        auto *techHdr = new QLabel(QStringLiteral("Technical Details"), card);
        techHdr->setObjectName(QStringLiteral("SectionHeading"));
        auto *techBody = new QLabel(
            QStringLiteral(
                "• Runtime: Native Qt6 / C++20 (Zero-Electron)\n"
                "• Launcher Integration: XDG .desktop NoDisplay visibility control & kbuildsycoca6 refresh\n"
                "• Credential Storage: Atomic QSaveFile JSON with owner-only 0600 permissions\n"
                "• Supported Backends: Jellyfin, Audiobookshelf, Kavita (REST/OPDS), Calibre-Web, Piped/Invidious/yt-dlp, Spotify, Apache Guacamole\n"
                "• Display Routing: Wayland dual-screen (DSI-1 Overview + DP-1 Deck) with OSK docking"),
            card);
        techBody->setObjectName(QStringLiteral("SecondaryText"));
        techBody->setWordWrap(true);
        cLay->addWidget(techHdr);
        cLay->addWidget(techBody);
        cLay->addStretch(1);
        sa->setWidget(card);
        dLay->addWidget(sa, 1);

        auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
        closeBtn->setObjectName(QStringLiteral("PrimaryButton"));
        closeBtn->setMinimumHeight(44);
        connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        dLay->addWidget(closeBtn);
        dlg.exec();
    });

    cfgFoot->addWidget(m_clearCredBtn);
    cfgFoot->addWidget(m_saveOfflineBtn);
    cfgFoot->addWidget(m_testSaveBtn, 1);
    cfgFoot->addWidget(aboutBtn);
    p1Lay->addLayout(cfgFoot);

    m_tabStack->addWidget(page1);
}

void SetupDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSetup));
    if (m_header) m_header->setThemeMode(mode);
    if (m_stage) m_stage->applyTheme(mode);
}

void SetupDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_lastDualScreen = assignment.dualScreen;
    if (m_header) {
        m_header->setUserText(duoshared::readDeviceTelemetry(
            {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    }
}

void SetupDeckWindow::refreshSummaries() {
    m_summaries = SetupStore::loadAllSummaries();
    syncChecklistUi();
}

void SetupDeckWindow::syncChecklistUi() {
    for (const auto &app : m_catalog) {
        const bool on = m_enabled.value(app.id, app.enabledByDefault);
        if (auto *cb = m_checks.value(app.id, nullptr)) {
            QSignalBlocker b(cb);
            cb->setChecked(on);
        }
        if (auto *lb = m_launchBtns.value(app.id, nullptr)) {
            lb->setEnabled(on && QFileInfo::exists(SetupStore::resolveExecPath(app.id, app.execPath)));
        }
        if (auto *badge = m_credBadges.value(app.id, nullptr)) {
            const auto sum = summaryForId(m_summaries, app.id);
            badge->setText(sum.configured ? QStringLiteral("Ready") : QStringLiteral("Setup"));
            badge->setStyleSheet(sum.configured
                                     ? QStringLiteral("font-size: 12px; font-weight: 700; color: #34D399;")
                                     : QStringLiteral("font-size: 12px; font-weight: 600; color: #8B95A7;"));
        }
    }
    if (m_stage) {
        const QString highlight = (m_tabStack && m_tabStack->currentIndex() == 1) ? m_currentAppId : QString();
        m_stage->updateOverview(m_enabled, m_summaries, m_statusLabel->text(), highlight);
    }
}

void SetupDeckWindow::selectAppForConfig(const QString &appId, bool switchToTab) {
    m_loadingForm = true;
    m_currentAppId = appId;
    m_accounts->cancelPending();
    setBusyState(false);
    resetSecretVisibility();

    const int idx = appIndexForId(m_catalog, appId);
    if (m_appCombo) {
        QSignalBlocker b(m_appCombo);
        m_appCombo->setCurrentIndex(idx);
    }

    const AppCredentialDraft d = SetupStore::loadDraft(appId);
    m_editingExtraId = d.extraId;

    // Populate mode combo according to selected app
    if (m_modeCombo) {
        QSignalBlocker bm(m_modeCombo);
        m_modeCombo->clear();
        if (appId == QLatin1String("duomanga")) {
            m_modeCombo->addItem(QStringLiteral("Account Login (Recommended)"), QStringLiteral("rest"));
            m_modeCombo->addItem(QStringLiteral("Feed URL"), QStringLiteral("opds"));
            const int mIdx = (d.mode.compare(QLatin1String("opds"), Qt::CaseInsensitive) == 0) ? 1 : 0;
            m_modeCombo->setCurrentIndex(mIdx);
        } else if (appId == QLatin1String("duotube")) {
            m_modeCombo->addItem(QStringLiteral("Custom Server"), QStringLiteral("piped"));
            m_modeCombo->addItem(QStringLiteral("Built-In Mode"), QStringLiteral("ytdlp"));
            const int mIdx = (d.mode.compare(QLatin1String("ytdlp"), Qt::CaseInsensitive) == 0) ? 1 : 0;
            m_modeCombo->setCurrentIndex(mIdx);
        }
    }

    m_profileEdit->setText(d.profileName);
    m_serverEdit->setText(d.serverUrl);
    m_userEdit->setText(d.username);
    m_secretEdit->setText(d.secret);
    m_regionEdit->setText(d.region.isEmpty() ? QStringLiteral("US") : d.region);
    m_qcCodeLabel->setText(QStringLiteral("--- ---"));
    m_qcBtn->setText(QStringLiteral("Quick Connect"));
    m_cfgErrorLabel->hide();

    const AppAccountSummary sum = summaryForId(m_summaries, appId);
    m_cfgStatusLabel->setText(sum.statusSummary);
    m_loadingForm = false;

    updateFormVisibility();

    if (switchToTab && m_tabStack) {
        m_tabStack->setCurrentIndex(1);
        if (m_header) m_header->setActiveTab(1);
    }
    syncChecklistUi();
    syncOskUiState();
}

void SetupDeckWindow::updateFormVisibility() {
    const QString &id = m_currentAppId;
    const QString modeKey = m_modeCombo->currentData().toString();

    const bool showMode = (id == QLatin1String("duomanga") || id == QLatin1String("duotube"));
    const bool showRegion = (id == QLatin1String("duotube"));
    const bool showProfile = (id == QLatin1String("duoguac"));
    const bool showServer = !(id == QLatin1String("duotube") && modeKey == QLatin1String("ytdlp"));
    const bool showUser = (id == QLatin1String("duofin") ||
                           id == QLatin1String("duobooks") ||
                           (id == QLatin1String("duomanga") && modeKey != QLatin1String("opds")) ||
                           id == QLatin1String("duoread") ||
                           id == QLatin1String("duoguac"));
    const bool showSecret = (id == QLatin1String("duofin") ||
                             id == QLatin1String("duobooks") ||
                             (id == QLatin1String("duomanga") && modeKey != QLatin1String("opds")) ||
                             id == QLatin1String("duoread") ||
                             id == QLatin1String("duospot") ||
                             id == QLatin1String("duoguac"));
    const bool showQc = (id == QLatin1String("duofin"));

    m_modeRow->setVisible(showMode);
    m_regionRow->setVisible(showRegion);
    m_profileRow->setVisible(showProfile);
    m_serverRow->setVisible(showServer);
    m_userRow->setVisible(showUser);
    m_secretRow->setVisible(showSecret);
    m_qcRow->setVisible(showQc);

    if (id == QLatin1String("duospot")) {
        m_serverLabel->setText(QStringLiteral("Server URL"));
        m_serverEdit->setPlaceholderText(QStringLiteral("https://api.spotify.com/v1"));
        if (m_serverEdit->text().trimmed().isEmpty())
            m_serverEdit->setText(QStringLiteral("https://api.spotify.com/v1"));
        m_secretLabel->setText(QStringLiteral("Access Token"));
        m_secretEdit->setPlaceholderText(QStringLiteral("Access token"));
    } else if (id == QLatin1String("duoguac")) {
        m_serverLabel->setText(QStringLiteral("Server URL"));
        m_serverEdit->setPlaceholderText(QStringLiteral("server/guacamole"));
        m_secretLabel->setText(QStringLiteral("Password"));
        m_secretEdit->setPlaceholderText(QStringLiteral("Password"));
    } else if (id == QLatin1String("duomanga") && modeKey == QLatin1String("opds")) {
        m_serverLabel->setText(QStringLiteral("Feed URL"));
        m_serverEdit->setPlaceholderText(QStringLiteral("server/feed-url"));
    } else {
        m_serverLabel->setText(QStringLiteral("Server URL"));
        m_serverEdit->setPlaceholderText(QStringLiteral("server:port"));
        m_secretLabel->setText(QStringLiteral("Password"));
        m_secretEdit->setPlaceholderText(QStringLiteral("Password"));
    }

    const bool hasSaveOffline = showServer || showMode;
    m_saveOfflineBtn->setEnabled(hasSaveOffline);
}

AppCredentialDraft SetupDeckWindow::collectFormDraft() const {
    AppCredentialDraft d;
    d.appId = m_currentAppId;
    d.mode = m_modeCombo->currentData().toString();
    d.profileName = m_profileEdit->text().trimmed();
    d.serverUrl = m_serverEdit->text().trimmed();
    d.username = m_userEdit->text().trimmed();
    d.secret = m_secretEdit->text();
    d.region = m_regionEdit->text().trimmed();
    d.extraId = m_editingExtraId;
    if (d.appId == QLatin1String("duospot"))
        d.token = d.secret.trimmed();
    return d;
}

void SetupDeckWindow::setBusyState(bool busy) {
    m_testSaveBtn->setEnabled(!busy);
    m_saveOfflineBtn->setEnabled(!busy);
    m_clearCredBtn->setEnabled(!busy);
}

void SetupDeckWindow::syncOskUiState() {
    if (!m_oskWatcher || !m_stage || !m_tabStack || !m_deckBody || !m_outerLayout)
        return;

    const bool onConfigTab = (m_tabStack->currentIndex() == 1);
    const bool oskOpen = m_oskWatcher->isKeyboardOpen();

    if (onConfigTab && oskOpen) {
        if (!m_stage->isDeckDocked()) {
            m_stage->dockInteractiveDeck(m_deckBody);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_stage->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    }
}

void SetupDeckWindow::onAppComboChanged(int index) {
    if (m_loadingForm || index < 0 || index >= m_catalog.size())
        return;
    selectAppForConfig(m_catalog[index].id, false);
}

void SetupDeckWindow::onModeComboChanged(int) {
    if (m_loadingForm)
        return;
    updateFormVisibility();
    syncOskUiState();
}

void SetupDeckWindow::onTestAndSaveClicked() {
    m_cfgErrorLabel->hide();
    setBusyState(true);
    m_accounts->testAndSave(collectFormDraft());
}

void SetupDeckWindow::onSaveOfflineClicked() {
    m_cfgErrorLabel->hide();
    QString msg;
    if (m_accounts->saveOffline(collectFormDraft(), &msg)) {
        m_cfgStatusLabel->setText(msg);
        m_statusLabel->setText(msg);
        refreshSummaries();
    } else {
        m_cfgErrorLabel->setText(msg);
        m_cfgErrorLabel->show();
    }
    syncOskUiState();
}

void SetupDeckWindow::onClearCredsClicked() {
    m_accounts->cancelPending();
    QString err;
    if (!SetupStore::clearAppCredentials(m_currentAppId, &err)) {
        m_cfgErrorLabel->setText(err);
        m_cfgErrorLabel->show();
        return;
    }
    refreshSummaries();
    selectAppForConfig(m_currentAppId, false);
    m_cfgStatusLabel->setText(QStringLiteral("Cleared saved credentials for %1.").arg(m_currentAppId));
    syncOskUiState();
}

void SetupDeckWindow::onQuickConnectClicked() {
    if (m_accounts->isQuickConnectActive()) {
        m_accounts->cancelPending();
        setBusyState(false);
        m_qcBtn->setText(QStringLiteral("Quick Connect"));
        m_qcCodeLabel->setText(QStringLiteral("--- ---"));
        m_cfgStatusLabel->setText(QStringLiteral("Quick Connect cancelled."));
        syncOskUiState();
        return;
    }
    m_cfgErrorLabel->hide();
    setBusyState(true);
    m_accounts->startJellyfinQuickConnect(m_serverEdit->text());
}

void SetupDeckWindow::onEnableAllClicked() {
    for (const auto &app : m_catalog)
        m_enabled[app.id] = true;
    m_statusLabel->setText(QStringLiteral("All apps selected"));
    syncChecklistUi();
}

void SetupDeckWindow::onMinimalClicked() {
    for (const auto &app : m_catalog)
        m_enabled[app.id] = (app.id == QLatin1String("duofin") || app.id == QLatin1String("duoread"));
    m_statusLabel->setText(QStringLiteral("Minimal profile selected"));
    syncChecklistUi();
}

void SetupDeckWindow::onApplyClicked() {
    if (!SetupStore::saveEnabledMap(m_enabled, m_themeMode)) {
        m_statusLabel->setText(QStringLiteral("Failed to save settings"));
        return;
    }
    QString err;
    if (!SetupStore::applyDesktopVisibility(m_enabled, &err)) {
        m_statusLabel->setText(err);
        return;
    }
    SetupStore::refreshSycocaIfAllowed();
    int count = 0;
    for (auto it = m_enabled.constBegin(); it != m_enabled.constEnd(); ++it) {
        if (it.value()) ++count;
    }
    const QString msg = QStringLiteral("Saved · %1 / %2 apps enabled").arg(count).arg(m_catalog.size());
    m_statusLabel->setText(msg);
    syncChecklistUi();
}

} // namespace duosetup
