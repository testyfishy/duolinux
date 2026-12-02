#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "setup_store.h"

#include <QMap>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLayout;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
class DuoOskDeckPlaceholder;
class DuoOskDockHost;
class DuoOskWatcher;
} // namespace duoshared

namespace duosetup {

class SuiteAccountManager;

class SetupStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoSetupSelfTest;
public:
    explicit SetupStageWindow(QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void updateOverview(const QMap<QString, bool> &enabledMap,
                        const QVector<AppAccountSummary> &summaries,
                        const QString &statusText,
                        const QString &highlightAppId = {});
    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDeckDocked() const;

Q_SIGNALS:
    void themeToggleRequested();
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QStackedWidget *m_stack = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QPushButton *m_themeBtn = nullptr;
    QLabel *m_statusLabel = nullptr;
    QListWidget *m_overviewList = nullptr;
    duoshared::DuoOskDockHost *m_oskDockHost = nullptr;
    QString m_lastStatus;

    void buildUi();
};

class SetupDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoSetupSelfTest;
public:
    explicit SetupDeckWindow(SetupStageWindow *stage, QWidget *parent = nullptr);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);

Q_SIGNALS:
    void quitRequested();
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onApplyClicked();
    void onEnableAllClicked();
    void onMinimalClicked();
    void onAppComboChanged(int index);
    void onModeComboChanged(int index);
    void onTestAndSaveClicked();
    void onSaveOfflineClicked();
    void onClearCredsClicked();
    void onQuickConnectClicked();

private:
    SetupStageWindow *m_stage = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    SuiteAccountManager *m_accounts = nullptr;

    QString m_themeMode = QStringLiteral("midnight");
    QVector<SuiteAppEntry> m_catalog;
    QMap<QString, bool> m_enabled;
    QVector<AppAccountSummary> m_summaries;

    QStackedWidget *m_tabStack = nullptr;
    QVBoxLayout *m_outerLayout = nullptr;
    QWidget *m_deckBody = nullptr;
    duoshared::DuoOskDeckPlaceholder *m_oskPlaceholder = nullptr;
    QTimer *m_telemetryTimer = nullptr;
    bool m_lastDualScreen = true;

    // Tab 0: Apps / Status checklist
    QMap<QString, QCheckBox *> m_checks;
    QMap<QString, QLabel *> m_credBadges;
    QMap<QString, QPushButton *> m_cfgBtns;
    QMap<QString, QPushButton *> m_launchBtns;
    QPushButton *m_enableAllBtn = nullptr;
    QPushButton *m_minimalBtn = nullptr;
    QPushButton *m_applyBtn = nullptr;
    QLabel *m_statusLabel = nullptr;

    // Tab 1: Unified Credential Setup
    QWidget *m_cfgSelectorBar = nullptr;
    QPushButton *m_prevAppBtn = nullptr;
    QComboBox *m_appCombo = nullptr;
    QPushButton *m_nextAppBtn = nullptr;
    QPushButton *m_oskToggleBtn = nullptr;

    QWidget *m_modeRow = nullptr;
    QComboBox *m_modeCombo = nullptr;
    QWidget *m_regionRow = nullptr;
    QLineEdit *m_regionEdit = nullptr;

    QWidget *m_profileRow = nullptr;
    QLineEdit *m_profileEdit = nullptr;

    QWidget *m_serverRow = nullptr;
    QLabel *m_serverLabel = nullptr;
    QLineEdit *m_serverEdit = nullptr;

    QWidget *m_userRow = nullptr;
    QLabel *m_userLabel = nullptr;
    QLineEdit *m_userEdit = nullptr;

    QWidget *m_secretRow = nullptr;
    QLabel *m_secretLabel = nullptr;
    QLineEdit *m_secretEdit = nullptr;
    QPushButton *m_showSecretBtn = nullptr;

    QWidget *m_qcRow = nullptr;
    QPushButton *m_qcBtn = nullptr;
    QLabel *m_qcCodeLabel = nullptr;

    QLabel *m_cfgStatusLabel = nullptr;
    QLabel *m_cfgErrorLabel = nullptr;
    QPushButton *m_clearCredBtn = nullptr;
    QPushButton *m_saveOfflineBtn = nullptr;
    QPushButton *m_testSaveBtn = nullptr;

    QString m_currentAppId;
    QString m_editingExtraId;
    bool m_loadingForm = false;

    void buildUi();
    void applyTheme(duoshared::ThemeMode mode);
    void refreshSummaries();
    void syncChecklistUi();
    void selectAppForConfig(const QString &appId, bool switchToTab);
    void updateFormVisibility();
    AppCredentialDraft collectFormDraft() const;
    void setBusyState(bool busy);
    void resetSecretVisibility();
    void toggleTheme();
    void syncOskUiState();
};

} // namespace duosetup
