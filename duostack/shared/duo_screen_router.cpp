#include "duo_screen_router.h"
#include "duo_osk.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QLockFile>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <memory>

namespace duoshared {

namespace {

class DualWindowCloseFilter : public QObject {
public:
    DualWindowCloseFilter(QWidget *stage, QWidget *deck, std::function<void()> beforeQuit)
        : QObject(qApp),
          m_stage(stage),
          m_deck(deck),
          m_beforeQuit(std::move(beforeQuit)) {
        if (m_stage)
            m_stage->installEventFilter(this);
        if (m_deck)
            m_deck->installEventFilter(this);
    }

    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::Close && !m_shuttingDown &&
            (watched == m_stage || watched == m_deck)) {
            m_shuttingDown = true;
            DuoOskWatcher::hideOsk();
            if (m_beforeQuit)
                m_beforeQuit();
            if (m_stage)
                m_stage->hide();
            if (m_deck)
                m_deck->hide();
            if (watched != m_deck && m_deck)
                m_deck->close();
            if (watched != m_stage && m_stage)
                m_stage->close();
            QTimer::singleShot(0, qApp, &QCoreApplication::quit);
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QPointer<QWidget> m_stage;
    QPointer<QWidget> m_deck;
    std::function<void()> m_beforeQuit;
    bool m_shuttingDown = false;
};

} // namespace

std::unique_ptr<QLockFile> acquireSingleInstanceLock(const QString &appKey) {
    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty())
        runtimeDir = QDir::tempPath();
    auto lock = std::make_unique<QLockFile>(QStringLiteral("%1/%2.lock").arg(runtimeDir, appKey));
    lock->setStaleLockTime(0);
    if (!lock->tryLock(50))
        return nullptr;
    return lock;
}

void wireDualWindowClose(QWidget *stageWindow,
                         QWidget *deckWindow,
                         std::function<void()> beforeQuit) {
    new DualWindowCloseFilter(stageWindow, deckWindow, std::move(beforeQuit));
}

DuoScreenRouter::DuoScreenRouter(QString appClass,
                                 QString topTitle,
                                 QString bottomTitle,
                                 bool topFullScreen,
                                 bool topKeepAbove,
                                 QObject *parent)
    : QObject(parent),
      m_appClass(std::move(appClass)),
      m_topTitle(std::move(topTitle)),
      m_bottomTitle(std::move(bottomTitle)),
      m_topFullScreen(topFullScreen),
      m_topKeepAbove(topKeepAbove) {
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *) { scheduleReapply(); });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen *) { scheduleReapply(); });
}

ScreenAssignment DuoScreenRouter::detectScreens() {
    ScreenAssignment out;
    const auto screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        out.summary = QStringLiteral("No outputs detected");
        return out;
    }

    for (QScreen *s : screens) {
        if (!out.topScreen && s->name().contains(QStringLiteral("DSI"), Qt::CaseInsensitive))
            out.topScreen = s;
    }

    if (!out.topScreen) {
        out.topScreen = screens.first();
        for (QScreen *s : screens) {
            if (s->geometry().y() < out.topScreen->geometry().y())
                out.topScreen = s;
        }
    }

    for (QScreen *s : screens) {
        if (s != out.topScreen && s->name().contains(QStringLiteral("DP"), Qt::CaseInsensitive)) {
            out.bottomScreen = s;
            break;
        }
    }

    if (!out.bottomScreen) {
        for (QScreen *s : screens) {
            if (s != out.topScreen) {
                out.bottomScreen = s;
                break;
            }
        }
    }

    out.dualScreen = (out.topScreen != nullptr && out.bottomScreen != nullptr &&
                      out.topScreen != out.bottomScreen);
    if (!out.bottomScreen)
        out.bottomScreen = out.topScreen;

    if (out.dualScreen) {
        const QRect sg = out.topScreen->geometry();
        const QRect dg = out.bottomScreen->availableGeometry();
        out.summary = QStringLiteral("Dual-screen: Top -> %1 (%2x%3 @ %4,%5) | Bottom -> %6 (%7x%8 @ %9,%10)")
                          .arg(out.topScreen->name())
                          .arg(sg.width())
                          .arg(sg.height())
                          .arg(sg.x())
                          .arg(sg.y())
                          .arg(out.bottomScreen->name())
                          .arg(dg.width())
                          .arg(dg.height())
                          .arg(dg.x())
                          .arg(dg.y());
    } else {
        const QRect sg = out.topScreen->geometry();
        out.summary = QStringLiteral("Single-screen fallback: %1 (%2x%3)")
                          .arg(out.topScreen->name())
                          .arg(sg.width())
                          .arg(sg.height());
    }
    return out;
}

void DuoScreenRouter::attach(QWidget *topWindow, QWidget *bottomWindow, bool forceSingleScreen) {
    m_topWindow = topWindow;
    m_bottomWindow = bottomWindow;
    m_forceSingleScreen = forceSingleScreen;
}

void DuoScreenRouter::scheduleReapply() {
    if (m_reapplyScheduled)
        return;
    m_reapplyScheduled = true;
    QTimer::singleShot(150, this, [this]() {
        m_reapplyScheduled = false;
        applyPlacement();
    });
}

void DuoScreenRouter::applyPlacement() {
    if (!m_topWindow || !m_bottomWindow)
        return;

    auto assign = detectScreens();
    if (m_forceSingleScreen) {
        assign.dualScreen = false;
        assign.summary += QStringLiteral(" (--single-screen override)");
    }

    m_topWindow->setWindowTitle(m_topTitle);
    m_bottomWindow->setWindowTitle(m_bottomTitle);

    m_topWindow->winId();
    m_bottomWindow->winId();

    if (assign.dualScreen) {
        if (auto *wh = m_topWindow->windowHandle())
            wh->setScreen(assign.topScreen);
        m_topWindow->setGeometry(assign.topScreen->geometry());
        if (m_topFullScreen)
            m_topWindow->showFullScreen();
        else
            m_topWindow->showMaximized();

        if (assign.bottomScreen && m_watchedBottomScreen != assign.bottomScreen) {
            if (m_watchedBottomScreen)
                disconnect(m_watchedBottomScreen, &QScreen::availableGeometryChanged, this, nullptr);
            m_watchedBottomScreen = assign.bottomScreen;
            connect(assign.bottomScreen, &QScreen::availableGeometryChanged, this, [this](const QRect &) {
                scheduleReapply();
            });
        }

        if (auto *wh = m_bottomWindow->windowHandle())
            wh->setScreen(assign.bottomScreen);
        const QRect avail = assign.bottomScreen->availableGeometry();
        if (avail.isValid() && avail.width() >= 320 && avail.height() >= 240)
            m_bottomWindow->setMaximumSize(avail.size());
        m_bottomWindow->setGeometry(avail);
        m_bottomWindow->showMaximized();
        m_bottomWindow->raise();
        m_bottomWindow->activateWindow();

        QTimer::singleShot(200, this, &DuoScreenRouter::routeViaKWinDbus);
        QTimer::singleShot(750, this, &DuoScreenRouter::routeViaKWinDbus);
    } else {
        m_bottomWindow->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
        m_topWindow->showNormal();
        m_topWindow->resize(960, 540);
        m_topWindow->show();
        m_bottomWindow->showNormal();
        m_bottomWindow->resize(800, 520);
        m_bottomWindow->show();
        m_bottomWindow->raise();
        m_bottomWindow->activateWindow();
    }

    Q_EMIT screensChanged(assign);
}

void DuoScreenRouter::routeViaKWinDbus() {
    QDBusInterface scripting(QStringLiteral("org.kde.KWin"),
                             QStringLiteral("/Scripting"),
                             QStringLiteral("org.kde.kwin.Scripting"),
                             QDBusConnection::sessionBus());
    if (!scripting.isValid())
        return;

    QString dirPath = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dirPath.isEmpty())
        dirPath = QDir::tempPath();
    const QString jsPath = QStringLiteral("%1/%2-kwin-route-%3.js")
                               .arg(dirPath, m_appClass)
                               .arg(QCoreApplication::applicationPid());

    QString safeClass = m_appClass;
    safeClass.replace(QLatin1Char('"'), QString());
    QString safeTop = m_topTitle;
    safeTop.replace(QLatin1Char('"'), QString());
    QString safeBottom = m_bottomTitle;
    safeBottom.replace(QLatin1Char('"'), QString());

    const QString script = QStringLiteral(
        "var topScr = null;\n"
        "var botScr = null;\n"
        "for (var i = 0; i < workspace.screens.length; i++) {\n"
        "    var s = workspace.screens[i];\n"
        "    if (!topScr && s.name.indexOf(\"DSI\") !== -1) topScr = s;\n"
        "    if (!botScr && s.name.indexOf(\"DP\") !== -1 && s.name.indexOf(\"DSI\") === -1) botScr = s;\n"
        "}\n"
        "if (!topScr) topScr = workspace.screens[0];\n"
        "if (!botScr) {\n"
        "    for (var i = 0; i < workspace.screens.length; i++) {\n"
        "        if (workspace.screens[i] !== topScr) { botScr = workspace.screens[i]; break; }\n"
        "    }\n"
        "    if (!botScr) botScr = topScr;\n"
        "}\n"
        "var wins = workspace.windowList();\n"
        "for (var i = 0; i < wins.length; i++) {\n"
        "    var w = wins[i];\n"
        "    if (w.resourceClass !== \"%1\") continue;\n"
        "    if (w.caption.indexOf(\"%2\") !== -1) {\n"
        "        workspace.sendClientToScreen(w, topScr);\n"
        "        w.noBorder = true;\n"
        "        if (%4) w.fullScreen = true; else { w.fullScreen = false; w.setMaximize(true, true); }\n"
        "        w.keepAbove = %5;\n"
        "    } else if (w.caption.indexOf(\"%3\") !== -1) {\n"
        "        w.fullScreen = false;\n"
        "        w.keepAbove = false;\n"
        "        workspace.sendClientToScreen(w, botScr);\n"
        "        w.setMaximize(true, true);\n"
        "        workspace.activeWindow = w;\n"
        "    }\n"
        "}\n")
                               .arg(safeClass,
                                    safeTop,
                                    safeBottom,
                                    m_topFullScreen ? QStringLiteral("true") : QStringLiteral("false"),
                                    m_topKeepAbove ? QStringLiteral("true") : QStringLiteral("false"));

    QSaveFile f(jsPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    f.write(script.toUtf8());
    if (!f.commit())
        return;

    const QString pluginName = m_appClass + QStringLiteral("-route");
    scripting.call(QStringLiteral("unloadScript"), pluginName);
    QDBusReply<int> loadReply = scripting.call(QStringLiteral("loadScript"), jsPath, pluginName);
    if (!loadReply.isValid() || loadReply.value() < 0) {
        QFile::remove(jsPath);
        return;
    }

    const int scriptId = loadReply.value();
    QDBusInterface scriptObj(QStringLiteral("org.kde.KWin"),
                             QStringLiteral("/Scripting/Script%1").arg(scriptId),
                             QStringLiteral("org.kde.kwin.Script"),
                             QDBusConnection::sessionBus());
    if (scriptObj.isValid())
        scriptObj.call(QStringLiteral("run"));

    const QString cls = m_appClass;
    QTimer::singleShot(350, this, [jsPath, pluginName, scriptId, cls]() {
        Q_UNUSED(cls);
        QDBusInterface obj(QStringLiteral("org.kde.KWin"),
                           QStringLiteral("/Scripting/Script%1").arg(scriptId),
                           QStringLiteral("org.kde.kwin.Script"),
                           QDBusConnection::sessionBus());
        if (obj.isValid())
            obj.call(QStringLiteral("stop"));
        QDBusInterface scr(QStringLiteral("org.kde.KWin"),
                           QStringLiteral("/Scripting"),
                           QStringLiteral("org.kde.kwin.Scripting"),
                           QDBusConnection::sessionBus());
        if (scr.isValid())
            scr.call(QStringLiteral("unloadScript"), pluginName);
        QFile::remove(jsPath);
    });
}

} // namespace duoshared
