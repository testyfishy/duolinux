#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

class QScreen;
class QWidget;

namespace duofin {

struct ScreenAssignment {
    QScreen *stageScreen = nullptr;
    QScreen *deckScreen = nullptr;
    bool dualScreen = false;
    QString summary;
};

class ScreenRouter : public QObject {
    Q_OBJECT
public:
    explicit ScreenRouter(QObject *parent = nullptr);

    static ScreenAssignment detectScreens();

    void attach(QWidget *stageWindow, QWidget *deckWindow, bool forceSingleScreen = false);
    void applyPlacement();

Q_SIGNALS:
    void screensChanged(const duofin::ScreenAssignment &assignment);

private:
    QPointer<QWidget> m_stageWindow;
    QPointer<QWidget> m_deckWindow;
    bool m_forceSingleScreen = false;
    bool m_reapplyScheduled = false;

    void scheduleReapply();
    void routeViaKWinDbus();
};

} // namespace duofin
