// DuoSteam Electron Renderer Compatibility & Compositor Telemetry Preload
(function () {
  'use strict';
  const Module = require('module');
  const origLoad = Module._load;
  let gwStub = null;
  function getGreenworksStub() {
    if (gwStub) return gwStub;
    try {
      gwStub = require('/opt/duosteam/arm64-nwjs/node_modules/greenworks');
      return gwStub;
    } catch (_) {}
    gwStub = {
      init: () => true,
      initAPI: () => true,
      isSteamRunning: () => false,
      getSteamId: () => ({
        screenName: process.env.DUOSTEAM_ACCOUNT_NAME || 'DuoPlayer',
        steamId: process.env.DUOSTEAM_STEAMID64 || '76561198000000001',
        isValid: () => true,
      }),
      getCurrentGameLanguage: () => 'english',
      getCurrentUILanguage: () => 'english',
      activateAchievement: (_n, ok) => { if (ok) ok(); },
      clearAchievement: (_n, ok) => { if (ok) ok(); },
      getAchievement: (_n, ok) => { if (ok) ok(false); },
      isCloudEnabled: () => false,
      isCloudEnabledForUser: () => false,
      saveTextToFile: (_f, _c, ok) => { if (ok) ok(); },
      readTextFromFile: (_f, _ok, err) => { if (err) err('offline'); },
      getNumberOfPlayers: (ok) => { if (ok) ok(1); },
      on: () => {},
      once: () => {},
      removeListener: () => {},
    };
    return gwStub;
  }

  Module._load = function (request, parent, isMain) {
    if (typeof request === 'string' && /greenworks/i.test(request)) {
      return getGreenworksStub();
    }
    const res = origLoad.apply(this, arguments);
    if (request === 'electron' && res && !res.remote) {
      try {
        const ipc = res.ipcRenderer;
        const fakeWin = {
          setFullScreen: (v) => ipc && ipc.send('duosteam-win-fullscreen', !!v),
          isFullScreen: () => true,
          setSize: () => {},
          center: () => {},
          close: () => ipc && ipc.send('duosteam-win-close'),
          focus: () => {},
          show: () => {},
        };
        res.remote = {
          app: {
            getPath: (name) => ipc ? ipc.sendSync('duosteam-app-getpath', name) : (process.env.HOME || '/home/duo'),
            quit: () => ipc && ipc.send('duosteam-app-quit'),
          },
          getCurrentWindow: () => fakeWin,
          BrowserWindow: { getFocusedWindow: () => fakeWin },
          process: process,
        };
      } catch (_) {}
    }
    return res;
  };

  if (process.env.DUOSTEAM_ELECTRON_RESOURCES) {
    try {
      Object.defineProperty(process, 'resourcesPath', {
        value: process.env.DUOSTEAM_ELECTRON_RESOURCES,
        configurable: true,
      });
    } catch (_) {}
  }

  // Compositor requestAnimationFrame CSV logger (MangoHud v0.7.x schema)
  const fs = require('fs');
  const path = require('path');
  const csvPath = String(process.env.DUOSTEAM_MANGOHUD_CSV || '').trim();
  if (csvPath) {
    try {
      fs.mkdirSync(path.dirname(csvPath), { recursive: true });
      fs.writeFileSync(
        csvPath,
        'os,cpu,gpu,ram,kernel,driver,cpuscheduler\n' +
        'Debian GNU/Linux 13,SM6125,Freedreno Adreno 610,5604596,7.2.11-nf,Mesa Freedreno GLES 3.2,schedutil\n' +
        'fps,frametime,elapsed\n',
        'utf8'
      );
      window.addEventListener('DOMContentLoaded', () => {
        let t0 = performance.now();
        let prev = t0;
        let lastBucket = t0;
        let bucket = [];
        let pending = '';
        let flushing = false;
        function flush() {
          if (flushing || !pending) return;
          flushing = true;
          const chunk = pending;
          pending = '';
          fs.appendFile(csvPath, chunk, 'utf8', () => {
            flushing = false;
            if (pending) flush();
          });
        }
        function tick(now) {
          const dt = now - prev;
          prev = now;
          if (dt > 0.5 && dt < 2000) bucket.push(dt);
          if (now - lastBucket >= 250 && bucket.length > 0) {
            const avgDt = bucket.reduce((a, b) => a + b, 0) / bucket.length;
            const fps = 1000.0 / avgDt;
            const elapsedNs = Math.round((now - t0) * 1e6);
            pending += `${fps.toFixed(4)},${avgDt.toFixed(4)},${elapsedNs}\n`;
            bucket = [];
            lastBucket = now;
            flush();
          }
          requestAnimationFrame(tick);
        }
        requestAnimationFrame(tick);
      });
    } catch (_) {}
  }
})();
