#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "setup_store.h"

#include <QMap>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QLabel;
class QListWidget;
class QPushButton;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
} // namespace duoshared

namespace duosetup {

class SetupStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoSetupSelfTest;
public:
    explicit SetupStageWindow(QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void updateOverview(const QMap<QString, bool> &enabledMap, const QString &statusText);

private:
    QLabel *m_summaryLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QListWidget *m_overviewList = nullptr;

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

private Q_SLOTS:
    void onApplyClicked();
    void onEnableAllClicked();
    void onMinimalClicked();

private:
    SetupStageWindow *m_stage = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;

    QString m_themeMode = QStringLiteral("amoled");
    QVector<SuiteAppEntry> m_catalog;
    QMap<QString, bool> m_enabled;
    QMap<QString, QCheckBox *> m_checks;
    QMap<QString, QPushButton *> m_launchBtns;
    QPushButton *m_enableAllBtn = nullptr;
    QPushButton *m_minimalBtn = nullptr;
    QPushButton *m_applyBtn = nullptr;
    QLabel *m_statusLabel = nullptr;

    void buildUi();
    void applyTheme(duoshared::ThemeMode mode);
    void syncUiFromMap();
};

} // namespace duosetup
