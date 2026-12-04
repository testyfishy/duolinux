/*
 * DuoLinux KWin 6 Script: Global Automatic Fullscreen NightLight Guard
 *
 * Event-driven, zero-polling, 0.00% idle CPU guard that inhibits KWin's
 * NightLight full-screen GLES2 color-matrix shader pass whenever ANY eligible
 * application window is actively fullscreen (Wayland native, XWayland, games,
 * emulators, browsers, video players).
 *
 * Delegates actual org.kde.KWin.NightLight.inhibit()/uninhibit(uint32) calls
 * to the D-Bus-activated RAII helper org.duolinux.NightLightGuard
 * (/usr/local/bin/duo-fullscreen-nightlightd) because:
 *   1. KWin JS callDBus() marshals JS numbers as int32/double rather than
 *      D-Bus uint32 ('u'), which NightLight.uninhibit(u) requires.
 *   2. Holding the inhibit cookie on a dedicated private D-Bus client guarantees
 *      automatic KWin QDBusServiceWatcher cleanup if the helper stops or crashes,
 *      and stacks cleanly with per-app duo-nightlight-inhibit refcounting.
 */

var DBUS_SERVICE = "org.duolinux.NightLightGuard";
var DBUS_PATH = "/org/duolinux/NightLightGuard";
var DBUS_INTERFACE = "org.duolinux.NightLightGuard";

var attachedWindows = {};
var lastInhibitDesired = false;

function windowKey(w) {
    if (!w) {
        return "";
    }
    return String(w.internalId || "");
}

function isEligibleWindow(w) {
    if (!w) {
        return false;
    }
    if (w.desktopWindow || w.dock || w.notification || w.criticalNotification ||
        w.popupWindow || w.specialWindow || w.splash || w.onScreenDisplay ||
        w.tooltip || w.dropdownMenu || w.popupMenu || w.comboBox ||
        w.dndIcon || w.appletPopup || w.utility) {
        return false;
    }
    return true;
}

function isActiveFullscreen(w) {
    if (!isEligibleWindow(w)) {
        return false;
    }
    if (w.deleted) {
        return false;
    }
    return Boolean(w.fullScreen) && !Boolean(w.minimized);
}

function reconcile(excludingKey) {
    var desired = false;
    var list = workspace.windowList();
    for (var i = 0; i < list.length; i++) {
        var win = list[i];
        if (!win) {
            continue;
        }
        if (excludingKey && windowKey(win) === excludingKey) {
            continue;
        }
        if (isActiveFullscreen(win)) {
            desired = true;
            break;
        }
    }

    if (desired !== lastInhibitDesired) {
        lastInhibitDesired = desired;
        callDBus(DBUS_SERVICE, DBUS_PATH, DBUS_INTERFACE, "SetFullscreen", desired);
    }
}

function attachWindow(w) {
    if (!isEligibleWindow(w)) {
        return;
    }

    var key = windowKey(w);
    if (key.length > 0) {
        if (attachedWindows[key]) {
            reconcile("");
            return;
        }
        attachedWindows[key] = true;
    }

    if (w.fullScreenChanged) {
        w.fullScreenChanged.connect(function () {
            reconcile("");
        });
    }

    if (w.minimizedChanged) {
        w.minimizedChanged.connect(function () {
            reconcile("");
        });
    }

    if (w.closed) {
        w.closed.connect(function () {
            if (key.length > 0) {
                delete attachedWindows[key];
            }
            reconcile(key);
        });
    }

    reconcile("");
}

workspace.windowAdded.connect(attachWindow);

if (workspace.windowRemoved) {
    workspace.windowRemoved.connect(function (w) {
        var key = windowKey(w);
        if (key.length > 0) {
            delete attachedWindows[key];
        }
        reconcile(key);
    });
}

var existing = workspace.windowList();
for (var i = 0; i < existing.length; i++) {
    attachWindow(existing[i]);
}
reconcile("");
