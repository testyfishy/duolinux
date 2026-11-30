#pragma once

#include <QLockFile>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>
#include <memory>

class QScreen;
class QWidget;

namespace duoshared {

struct ScreenAssignment {
    QScreen *topScreen = nullptr;
    QScreen *bottomScreen = nullptr;
    bool dualScreen = false;
    QString summary;
};

// Acquires `$XDG_RUNTIME_DIR/<appKey>.lock` so duplicate launches never stack windows.
// Returns nullptr if another instance already owns the lock.
std::unique_ptr<QLockFile> acquireSingleInstanceLock(const QString &appKey);

// Atomically hides & closes both Stage and Deck windows on the same frame with a shuttingDown
// re-entrancy guard, hides the OSK if active, invokes optional cleanup, and quits cleanly.
void wireDualWindowClose(QWidget *stageWindow,
                         QWidget *deckWindow,
                         std::function<void()> beforeQuit = {});

class DuoScreenRouter : public QObject {
    Q_OBJECT
public:
    explicit DuoScreenRouter(QString appClass,
                             QString topTitle,
                             QString bottomTitle,
                             bool topFullScreen = true,
                             bool topKeepAbove = true,
                             QObject *parent = nullptr);

    static ScreenAssignment detectScreens();

    void attach(QWidget *topWindow, QWidget *bottomWindow, bool forceSingleScreen = false);
    void applyPlacement();

Q_SIGNALS:
    void screensChanged(const duoshared::ScreenAssignment &assignment);

private:
    QString m_appClass;
    QString m_topTitle;
    QString m_bottomTitle;
    bool m_topFullScreen = true;
    bool m_topKeepAbove = false;

    QPointer<QWidget> m_topWindow;
    QPointer<QWidget> m_bottomWindow;
    QPointer<QScreen> m_watchedBottomScreen;
    bool m_forceSingleScreen = false;
    bool m_reapplyScheduled = false;

    void scheduleReapply();
    void routeViaKWinDbus();
};

} // namespace duoshared
