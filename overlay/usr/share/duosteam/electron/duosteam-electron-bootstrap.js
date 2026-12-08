// DuoSteam Native ARM64 Electron Legacy & Greenworks Compatibility Bootstrap
// Fixes process.resourcesPath for external app.asar / app dirs, stubs greenworks*.node
// offline on ARM64, preserves legacy nodeIntegration defaults on Electron 35+, and
// wires compositor requestAnimationFrame telemetry when DUOSTEAM_MANGOHUD_CSV is set.
'use strict';
const fs = require('fs');
const path = require('path');
const Module = require('module');
const electron = require('electron');

const target = process.env.DUOSTEAM_ELECTRON_TARGET || '';
const resDir = process.env.DUOSTEAM_ELECTRON_RESOURCES || (target ? path.dirname(target) : process.resourcesPath);
const preloadPath = path.join(__dirname, 'duosteam-electron-preload.js');

if (resDir) {
  try {
    Object.defineProperty(process, 'resourcesPath', { value: resDir, configurable: true });
  } catch (_) {}
}

// IPC helpers for legacy electron.remote polyfill
electron.ipcMain.on('duosteam-app-getpath', (ev, name) => {
  try {
    ev.returnValue = electron.app.getPath(name);
  } catch (_) {
    ev.returnValue = process.env.HOME || '/home/duo';
  }
});
electron.ipcMain.on('duosteam-app-quit', () => electron.app.quit());
electron.ipcMain.on('duosteam-win-fullscreen', (ev, v) => {
  const w = electron.BrowserWindow.fromWebContents(ev.sender);
  if (w) w.setFullScreen(!!v);
});
electron.ipcMain.on('duosteam-win-close', (ev) => {
  const w = electron.BrowserWindow.fromWebContents(ev.sender);
  if (w) w.close();
});

const OrigBW = electron.BrowserWindow;
class DuoBrowserWindow extends OrigBW {
  constructor(opts) {
    const o = Object.assign({}, opts || {});
    const wp = Object.assign({}, o.webPreferences || {});
    if (wp.nodeIntegration === undefined) wp.nodeIntegration = true;
    if (wp.nodeIntegration && wp.contextIsolation === undefined) wp.contextIsolation = false;
    if (wp.nodeIntegration && wp.sandbox === undefined) wp.sandbox = false;
    if (!wp.preload) wp.preload = preloadPath;
    o.webPreferences = wp;
    if (o.autoHideMenuBar === undefined) o.autoHideMenuBar = true;
    super(o);
    this.setMenuBarVisibility(false);
  }
}

const electronProxy = new Proxy(electron, {
  get(t, prop, receiver) {
    if (prop === 'BrowserWindow') return DuoBrowserWindow;
    return Reflect.get(t, prop, receiver);
  }
});

// Intercept greenworks + electron in main process
const origLoad = Module._load;
Module._load = function (request, parent, isMain) {
  if (request === 'electron') return electronProxy;
  if (typeof request === 'string' && /greenworks/i.test(request)) {
    try { return require('/opt/duosteam/arm64-nwjs/node_modules/greenworks'); } catch (_) {}
    return { init: () => true, initAPI: () => true, isSteamRunning: () => false };
  }
  return origLoad.apply(this, arguments);
};

if (!target) {
  console.error('DUOSTEAM_ELECTRON_TARGET not set');
  process.exit(2);
}

let entry = target;
try {
  const pkgPath = path.join(target, 'package.json');
  const pkg = JSON.parse(fs.readFileSync(pkgPath, 'utf8'));
  if (pkg.name) electron.app.setName(String(pkg.name));
  entry = path.join(target, pkg.main || 'index.js');
} catch (_) {}

require(entry);
