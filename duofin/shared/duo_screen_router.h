#pragma once

#include <QObject>
#include <QPointer>
#include <QString>

class QScreen;
class QWidget;

namespace duoshared {

struct ScreenAssignment {
    QScreen *topScreen = nullptr;
    QScreen *bottomScreen = nullptr;
    bool dualScreen = false;
    QString summary;
};

class DuoScreenRouter : public QObject {
    Q_OBJECT
public:
    explicit DuoScreenRouter(QString appClass,
                             QString topTitle,
                             QString bottomTitle,
                             bool topFullScreen = true,
                             bool topKeepAbove = false,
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
    bool m_forceSingleScreen = false;
    bool m_reapplyScheduled = false;

    void scheduleReapply();
    void routeViaKWinDbus();
};

} // namespace duoshared
