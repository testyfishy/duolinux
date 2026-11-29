#include "duosetup_app.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_ui.h"

#include <QCheckBox>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QProcess>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace duosetup {

// ---------------------------------------------------------------------------
// SetupStageWindow (Top Screen DSI-1 1200x675 — Suite Overview)
// ---------------------------------------------------------------------------

SetupStageWindow::SetupStageWindow(QWidget *parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSetup Overview"));
    buildUi();
    applyTheme(duoshared::parseThemeMode(SetupStore::loadThemeMode()));
}

void SetupStageWindow::buildUi() {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(36, 26, 36, 26);
    lay->setSpacing(14);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(16);
    auto *iconLbl = new QLabel(this);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(60, duoshared::AppId::DuoSetup));

    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(4);
    auto *titleLbl = new QLabel(QStringLiteral("Duo Suite  ·  First-Time Setup"), this);
    titleLbl->setObjectName(QStringLiteral("HeroTitle"));
    auto *subLbl = new QLabel(QStringLiteral("All 6 dual-screen C++20/Qt6 applications are enabled by default. Uncheck any you do not need on the bottom screen."), this);
    subLbl->setObjectName(QStringLiteral("SecondaryText"));
    subLbl->setWordWrap(true);
    titleCol->addWidget(titleLbl);
    titleCol->addWidget(subLbl);

    m_summaryLabel = new QLabel(QStringLiteral("6 / 6 Enabled"), this);
    m_summaryLabel->setObjectName(QStringLiteral("UserPill"));

    hdrRow->addWidget(iconLbl);
    hdrRow->addLayout(titleCol, 1);
    hdrRow->addWidget(m_summaryLabel);
    lay->addLayout(hdrRow);

    m_overviewList = new QListWidget(this);
    m_overviewList->setIconSize(QSize(48, 48));
    duoshared::enableTouchScroll(m_overviewList);
    lay->addWidget(m_overviewList, 1);

    m_statusLabel = new QLabel(QStringLiteral("Changes update app menu visibility (.desktop Hidden flag) cleanly per user."), this);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_statusLabel);
}

void SetupStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSetup));
}

void SetupStageWindow::updateOverview(const QMap<QString, bool> &enabledMap, const QString &statusText) {
    const auto apps = SetupStore::catalog();
    int onCount = 0;
    m_overviewList->clear();
    for (const auto &a : apps) {
        const bool on = enabledMap.value(a.id, a.enabledByDefault);
        if (on) ++onCount;
        const QString badge = on ? QStringLiteral("[ENABLED]") : QStringLiteral("[HIDDEN]");
        auto *it = new QListWidgetItem(
            QIcon(duoshared::renderDualScreenAppIconPixmap(48, a.brandId)),
            QStringLiteral("%1 (%2)  %3\n%4").arg(a.name, a.role, badge, a.description),
            m_overviewList);
        it->setSizeHint(QSize(0, 72));
    }
    m_summaryLabel->setText(QStringLiteral("%1 / %2 Enabled").arg(onCount).arg(apps.size()));
    if (!statusText.isEmpty())
        m_statusLabel->setText(statusText);
}

// ---------------------------------------------------------------------------
// SetupDeckWindow (Bottom Screen DP-1 800x600 — Interactive Checklist)
// ---------------------------------------------------------------------------

SetupDeckWindow::SetupDeckWindow(SetupStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSetup Checklist"));

    m_themeMode = SetupStore::loadThemeMode();
    m_catalog = SetupStore::catalog();
    m_enabled = SetupStore::loadEnabledMap();

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_themeMode));
    syncUiFromMap();

    m_gamepad = new duoshared::DuoGamepad(this);
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button b) {
        if (b == duoshared::DuoGamepad::Button::Start)
            onApplyClicked();
    });
}

void SetupDeckWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(12, 8, 12, 10);
    outer->setSpacing(6);

    m_header = new duoshared::DuoHeaderBar(this);
    m_header->addTab(0, QStringLiteral("Apps Checklist"));
    m_header->setActiveTab(0);
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_themeMode);
        const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
        m_themeMode = duoshared::themeModeKey(next);
        SetupStore::saveEnabledMap(m_enabled, m_themeMode);
        applyTheme(next);
    });
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &SetupDeckWindow::quitRequested);
    outer->addWidget(m_header);

    auto *listLay = new QVBoxLayout();
    listLay->setContentsMargins(0, 0, 0, 0);
    listLay->setSpacing(6);

    for (const auto &app : m_catalog) {
        auto *card = new QFrame(this);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *row = new QHBoxLayout(card);
        row->setContentsMargins(10, 4, 10, 4);
        row->setSpacing(10);

        auto *iconLbl = new QLabel(card);
        iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(32, app.brandId));

        auto *cb = new QCheckBox(QStringLiteral("%1  (%2)").arg(app.name, app.role), card);
        cb->setMinimumHeight(34);
        cb->setChecked(m_enabled.value(app.id, app.enabledByDefault));
        connect(cb, &QCheckBox::toggled, this, [this, id = app.id](bool checked) {
            m_enabled[id] = checked;
            if (auto *lb = m_launchBtns.value(id, nullptr))
                lb->setEnabled(checked && QFileInfo::exists(QStringLiteral("/usr/local/bin/") + id));
            if (m_stage)
                m_stage->updateOverview(m_enabled, QStringLiteral("Unsaved changes — tap Apply Selection"));
        });
        m_checks.insert(app.id, cb);

        auto *launchBtn = new QPushButton(QStringLiteral("Launch"), card);
        launchBtn->setMinimumHeight(34);
        launchBtn->setStyleSheet(QStringLiteral("padding: 4px 12px;"));
        launchBtn->setEnabled(cb->isChecked() && QFileInfo::exists(app.execPath));
        connect(launchBtn, &QPushButton::clicked, this, [execPath = app.execPath]() {
            if (QFileInfo::exists(execPath))
                QProcess::startDetached(execPath, {});
        });
        m_launchBtns.insert(app.id, launchBtn);

        row->addWidget(iconLbl);
        row->addWidget(cb, 1);
        row->addWidget(launchBtn);
        listLay->addWidget(card);
    }
    listLay->addStretch(1);
    outer->addLayout(listLay, 1);

    m_statusLabel = new QLabel(QStringLiteral("All 6 Duo Suite apps are selected by default."), this);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    outer->addWidget(m_statusLabel);

    auto *foot = new QHBoxLayout();
    foot->setSpacing(8);

    m_enableAllBtn = new QPushButton(QStringLiteral("Enable All"), this);
    m_enableAllBtn->setMinimumHeight(46);
    connect(m_enableAllBtn, &QPushButton::clicked, this, &SetupDeckWindow::onEnableAllClicked);

    m_minimalBtn = new QPushButton(QStringLiteral("Minimal"), this);
    m_minimalBtn->setMinimumHeight(46);
    connect(m_minimalBtn, &QPushButton::clicked, this, &SetupDeckWindow::onMinimalClicked);

    m_applyBtn = new QPushButton(QStringLiteral("Apply Selection"), this);
    m_applyBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_applyBtn->setMinimumHeight(46);
    connect(m_applyBtn, &QPushButton::clicked, this, &SetupDeckWindow::onApplyClicked);

    foot->addWidget(m_enableAllBtn);
    foot->addWidget(m_minimalBtn);
    foot->addWidget(m_applyBtn, 1);
    outer->addLayout(foot);
}

void SetupDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSetup));
    if (m_header) m_header->setThemeMode(mode);
    if (m_stage) m_stage->applyTheme(mode);
}

void SetupDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    if (m_header) {
        m_header->setUserText(duoshared::readDeviceTelemetry(
            {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    }
}

void SetupDeckWindow::syncUiFromMap() {
    for (const auto &app : m_catalog) {
        const bool on = m_enabled.value(app.id, app.enabledByDefault);
        if (auto *cb = m_checks.value(app.id, nullptr)) {
            QSignalBlocker b(cb);
            cb->setChecked(on);
        }
        if (auto *lb = m_launchBtns.value(app.id, nullptr)) {
            lb->setEnabled(on && QFileInfo::exists(app.execPath));
        }
    }
    if (m_stage)
        m_stage->updateOverview(m_enabled, m_statusLabel->text());
}

void SetupDeckWindow::onEnableAllClicked() {
    for (const auto &app : m_catalog)
        m_enabled[app.id] = true;
    m_statusLabel->setText(QStringLiteral("All 6 apps selected — tap Apply Selection to update launcher."));
    syncUiFromMap();
}

void SetupDeckWindow::onMinimalClicked() {
    for (const auto &app : m_catalog)
        m_enabled[app.id] = (app.id == QLatin1String("duofin") || app.id == QLatin1String("duoread"));
    m_statusLabel->setText(QStringLiteral("Minimal profile selected (DuoFin + DuoRead)."));
    syncUiFromMap();
}

void SetupDeckWindow::onApplyClicked() {
    if (!SetupStore::saveEnabledMap(m_enabled, m_themeMode)) {
        m_statusLabel->setText(QStringLiteral("Error saving enabled.json"));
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
    const QString msg = QStringLiteral("Saved! %1 / %2 Duo apps enabled in app launcher.").arg(count).arg(m_catalog.size());
    m_statusLabel->setText(msg);
    if (m_stage)
        m_stage->updateOverview(m_enabled, msg);
}

} // namespace duosetup
