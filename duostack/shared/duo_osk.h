#pragma once

#include "duo_theme.h"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QWidget>
#include <optional>

class QFileSystemWatcher;
class QLabel;
class QLayout;
class QPushButton;
class QTimer;
class QVBoxLayout;

namespace duoshared {

QStringList buildServerUrlCandidates(const QString &rawInput);

class DuoOskWatcher : public QObject {
    Q_OBJECT
public:
    explicit DuoOskWatcher(QObject *parent = nullptr);

    void attachBottomWindow(QWidget *bottomWindow);
    bool isKeyboardOpen() const { return m_open; }
    void setSimulatedOpen(std::optional<bool> simulated);

    static bool isOskScriptAvailable();
    static bool isStateFileActive();
    static void showOsk();
    static void hideOsk();
    static void toggleOsk();

Q_SIGNALS:
    void keyboardVisibilityChanged(bool open);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private Q_SLOTS:
    void evaluate();

private:
    QString m_stateFile;
    QWidget *m_bottomWindow = nullptr;
    QFileSystemWatcher *m_dirWatcher = nullptr;
    QTimer *m_pollTimer = nullptr;
    std::optional<bool> m_simulated;
    bool m_open = false;
};

class DuoKeyboardMirrorWidget : public QWidget {
    Q_OBJECT
public:
    explicit DuoKeyboardMirrorWidget(AppId appId, QWidget *parent = nullptr);

    void applyTheme(ThemeMode mode);
    void setMirrorState(const QString &contextTitle,
                        const QString &fieldLabel,
                        const QString &valueText,
                        bool isPassword,
                        const QString &statusText,
                        const QString &errorText = {},
                        const QStringList &contextLines = {});

private:
    AppId m_appId = AppId::DuoFin;
    QLabel *m_iconLabel = nullptr;
    QLabel *m_contextTitleLabel = nullptr;
    QLabel *m_kbdPillLabel = nullptr;
    QLabel *m_fieldLabel = nullptr;
    QLabel *m_valueLabel = nullptr;
    QLabel *m_lenLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_errorLabel = nullptr;
    QLabel *m_contextLinesLabel = nullptr;
};

// Interactive top-screen (DSI-1) OSK docking host: reparents the live Deck root widget onto DSI-1
// whenever duo-kbd opens on DP-1, keeping every input/button directly tappable alongside a Hide ⌨ pill.
class DuoOskDockHost : public QWidget {
    Q_OBJECT
public:
    explicit DuoOskDockHost(AppId appId, QWidget *parent = nullptr);

    void applyTheme(ThemeMode mode);
    void dockWidget(QWidget *deckContent);
    void undockWidget(QLayout *originalParentLayout, QWidget *originalParent);
    bool isDocked() const { return !m_dockedWidget.isNull(); }
    QWidget *dockedWidget() const { return m_dockedWidget.data(); }

Q_SIGNALS:
    void hideKeyboardRequested();

private:
    AppId m_appId = AppId::DuoFin;
    QLabel *m_bannerLabel = nullptr;
    QPushButton *m_hideBtn = nullptr;
    QVBoxLayout *m_slotLayout = nullptr;
    QPointer<QWidget> m_dockedWidget;
};

// Clean Midnight Slate backdrop shown on DP-1 behind duo-kbd while the Deck is docked on DSI-1.
class DuoOskDeckPlaceholder : public QWidget {
    Q_OBJECT
public:
    explicit DuoOskDeckPlaceholder(const QString &appName, QWidget *parent = nullptr);

Q_SIGNALS:
    void hideKeyboardRequested();

private:
    QPushButton *m_hideBtn = nullptr;
};

} // namespace duoshared
