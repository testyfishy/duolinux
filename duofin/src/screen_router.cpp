#include "screen_router.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QSaveFile>
#include <QScreen>
#include <QStandardPaths>
#include <QTimer>
#include <QWidget>
#include <QWindow>
#include <QtGlobal>

namespace duofin {

ScreenRouter::ScreenRouter(QObject *parent) : QObject(parent) {
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *) { scheduleReapply(); });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this](QScreen *) { scheduleReapply(); });
}

ScreenAssignment ScreenRouter::detectScreens() {
    ScreenAssignment out;
    const auto screens = QGuiApplication::screens();
    if (screens.isEmpty()) {
        out.summary = QStringLiteral("No outputs detected");
        return out;
    }

    for (QScreen *s : screens) {
        if (!out.stageScreen && s->name().contains(QStringLiteral("DSI"), Qt::CaseInsensitive))
            out.stageScreen = s;
    }

    if (!out.stageScreen) {
        out.stageScreen = screens.first();
        for (QScreen *s : screens) {
            if (s->geometry().y() < out.stageScreen->geometry().y())
                out.stageScreen = s;
        }
    }

    for (QScreen *s : screens) {
        if (s != out.stageScreen && s->name().contains(QStringLiteral("DP"), Qt::CaseInsensitive)) {
            out.deckScreen = s;
            break;
        }
    }

    if (!out.deckScreen) {
        for (QScreen *s : screens) {
            if (s != out.stageScreen) {
                out.deckScreen = s;
                break;
            }
        }
    }

    out.dualScreen = (out.stageScreen != nullptr && out.deckScreen != nullptr &&
                      out.stageScreen != out.deckScreen);
    if (!out.deckScreen)
        out.deckScreen = out.stageScreen;

    if (out.dualScreen) {
        const QRect sg = out.stageScreen->geometry();
        const QRect dg = out.deckScreen->availableGeometry();
        out.summary = QStringLiteral("Dual-screen: Stage -> %1 (%2x%3 @ %4,%5) | Deck -> %6 (%7x%8 @ %9,%10)")
                          .arg(out.stageScreen->name())
                          .arg(sg.width())
                          .arg(sg.height())
                          .arg(sg.x())
                          .arg(sg.y())
                          .arg(out.deckScreen->name())
                          .arg(dg.width())
                          .arg(dg.height())
                          .arg(dg.x())
                          .arg(dg.y());
    } else {
        const QRect sg = out.stageScreen->geometry();
        out.summary = QStringLiteral("Single-screen fallback: %1 (%2x%3)")
                          .arg(out.stageScreen->name())
                          .arg(sg.width())
                          .arg(sg.height());
    }
    return out;
}

void ScreenRouter::attach(QWidget *stageWindow, QWidget *deckWindow, bool forceSingleScreen) {
    m_stageWindow = stageWindow;
    m_deckWindow = deckWindow;
    m_forceSingleScreen = forceSingleScreen;
}

void ScreenRouter::scheduleReapply() {
    if (m_reapplyScheduled)
        return;
    m_reapplyScheduled = true;
    QTimer::singleShot(150, this, [this]() {
        m_reapplyScheduled = false;
        applyPlacement();
    });
}

void ScreenRouter::applyPlacement() {
    if (!m_stageWindow || !m_deckWindow)
        return;

    auto assign = detectScreens();
    if (m_forceSingleScreen) {
        assign.dualScreen = false;
        assign.summary += QStringLiteral(" (--single-screen override)");
    }

    m_stageWindow->setWindowTitle(QStringLiteral("DuoFin Stage"));
    m_deckWindow->setWindowTitle(QStringLiteral("DuoFin Deck"));

    m_stageWindow->winId();
    m_deckWindow->winId();

    if (assign.dualScreen) {
        if (auto *wh = m_stageWindow->windowHandle())
            wh->setScreen(assign.stageScreen);
        m_stageWindow->setGeometry(assign.stageScreen->geometry());
        m_stageWindow->showFullScreen();

        if (auto *wh = m_deckWindow->windowHandle())
            wh->setScreen(assign.deckScreen);
        m_deckWindow->setGeometry(assign.deckScreen->availableGeometry());
        m_deckWindow->showMaximized();
        m_deckWindow->raise();
        m_deckWindow->activateWindow();

        QTimer::singleShot(200, this, &ScreenRouter::routeViaKWinDbus);
        QTimer::singleShot(750, this, &ScreenRouter::routeViaKWinDbus);
    } else {
        m_stageWindow->showNormal();
        m_stageWindow->resize(960, 540);
        m_stageWindow->show();
        m_deckWindow->showNormal();
        m_deckWindow->resize(800, 540);
        m_deckWindow->show();
        m_deckWindow->raise();
        m_deckWindow->activateWindow();
    }

    qInfo("duofin: screen routing: %s", qPrintable(assign.summary));
    Q_EMIT screensChanged(assign);
}

void ScreenRouter::routeViaKWinDbus() {
    QDBusInterface scripting(QStringLiteral("org.kde.KWin"),
                             QStringLiteral("/Scripting"),
                             QStringLiteral("org.kde.kwin.Scripting"),
                             QDBusConnection::sessionBus());
    if (!scripting.isValid())
        return;

    QString dirPath = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (dirPath.isEmpty())
        dirPath = QDir::tempPath();
    const QString jsPath = QStringLiteral("%1/duofin-kwin-route-%2.js")
                               .arg(dirPath)
                               .arg(QCoreApplication::applicationPid());

    const QByteArray script =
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
        "    if (w.resourceClass !== \"duofin\") continue;\n"
        "    if (w.caption.indexOf(\"DuoFin Stage\") !== -1) {\n"
        "        workspace.sendClientToScreen(w, topScr);\n"
        "        w.fullScreen = true;\n"
        "        w.keepAbove = false;\n"
        "    } else if (w.caption.indexOf(\"DuoFin Deck\") !== -1) {\n"
        "        w.fullScreen = false;\n"
        "        w.keepAbove = false;\n"
        "        workspace.sendClientToScreen(w, botScr);\n"
        "        w.setMaximize(true, true);\n"
        "        workspace.activeWindow = w;\n"
        "    }\n"
        "}\n";

    QSaveFile f(jsPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    f.write(script);
    if (!f.commit())
        return;

    const QString pluginName = QStringLiteral("duofin-route");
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

    QTimer::singleShot(350, this, [jsPath, pluginName, scriptId]() {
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

} // namespace duofin
