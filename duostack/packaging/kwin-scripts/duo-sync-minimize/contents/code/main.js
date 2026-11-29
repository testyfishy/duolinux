/*
 * DuoLinux KWin 6 Script: Synchronized Dual-Screen Minimize & Restore
 *
 * Keeps both Stage (DSI-1) and Deck (DP-1) windows of dual-screen Duo apps
 * minimized and restored in lockstep whether triggered by the Select button
 * (duo-backkey -> Window Minimize), taskbar clicks, titlebar buttons, or
 * in-app Background Play / Launch flows.
 */

var DUAL_CLASSES = {
    "duofin": true,
    "duobooks": true,
    "duomanga": true,
    "duoread": true,
    "duotube": true,
    "duospot": true,
    "duosetup": true,
    "duoguac": true,
    "openmobileguac": true
};

var syncing = false;
var connectedWindows = {};

function normalizedClass(w) {
    if (!w) {
        return "";
    }
    var cls = String(w.resourceClass || "").toLowerCase();
    if (cls.length > 0) {
        return cls;
    }
    return String(w.resourceName || "").toLowerCase();
}

function isDualWindow(w) {
    if (!w || !w.normalWindow || w.popupWindow || w.specialWindow) {
        return false;
    }
    return !!DUAL_CLASSES[normalizedClass(w)];
}

function syncSiblings(sourceWindow) {
    if (syncing || !isDualWindow(sourceWindow)) {
        return;
    }
    syncing = true;
    try {
        var targetMinimized = !!sourceWindow.minimized;
        var srcClass = normalizedClass(sourceWindow);
        var srcPid = sourceWindow.pid || 0;
        var wins = workspace.windowList();

        for (var i = 0; i < wins.length; i++) {
            var s = wins[i];
            if (!s || s === sourceWindow || !isDualWindow(s)) {
                continue;
            }
            var sameApp = (srcPid > 0 && s.pid === srcPid) ||
                          (normalizedClass(s) === srcClass);
            if (!sameApp) {
                continue;
            }
            if (!!s.minimized !== targetMinimized) {
                s.minimized = targetMinimized;
            }
        }

        // Keep the user-restored window focused when unminimizing
        if (!targetMinimized && !sourceWindow.minimized) {
            workspace.activeWindow = sourceWindow;
        }
    } finally {
        syncing = false;
    }
}

function attachWindow(w) {
    if (!w || !w.normalWindow || w.popupWindow || w.specialWindow) {
        return;
    }
    var key = String(w.internalId || "");
    if (key.length > 0 && connectedWindows[key]) {
        return;
    }
    if (key.length > 0) {
        connectedWindows[key] = true;
    }
    w.minimizedChanged.connect(function () {
        syncSiblings(w);
    });
    if (w.closed) {
        w.closed.connect(function () {
            if (key.length > 0) {
                delete connectedWindows[key];
            }
        });
    }
}

workspace.windowAdded.connect(attachWindow);

var existing = workspace.windowList();
for (var i = 0; i < existing.length; i++) {
    attachWindow(existing[i]);
}
