/*
 * OS-Anything web host for the original upstream ewokos-desktop NSH apps.
 *
 * The original NSH TSX apps (desktop, finder, settings, ...) are compiled by
 * the upstream nsh-bundler into browser ES modules and run on the browser's
 * JavaScript engine through the upstream nsh-platform-web runtime.  This file
 * supplies the EwokOS `ewok.*` host services and a small DOM window manager
 * over the wasm desktop display panel.
 */

(function (global) {
  "use strict";

  var BASE = new URL("./nsh/", document.baseURI).href;
  var APPS = {
    finder: { name: "Finder", title: "Finder", width: 880, height: 580 },
    terminal: { name: "Terminal", title: "Terminal", width: 820, height: 540 },
    music: { name: "Music", title: "Music", width: 940, height: 620 },
    video: { name: "Video", title: "Video", width: 940, height: 620 },
    studio3d: { name: "Studio 3D", title: "Studio 3D", width: 940, height: 620 },
    prism: { name: "Prism", title: "Prism", width: 940, height: 620 },
    weather: { name: "Weather", title: "Weather", width: 220, height: 220, widget: true },
    settings: { name: "Settings", title: "Settings", width: 960, height: 650 },
    hello: { name: "Hello EwokOS", title: "Hello EwokOS", width: 840, height: 560 },
    taskmgr: { name: "Task Manager", title: "Task Manager", width: 720, height: 460, native: true },
  };
  var DESKTOP = { name: "EwokOS Desktop", title: "EwokOS", bundle: "desktop" };

  var STYLE_ID = "osa-nsh-host-style";
  var STYLE = [
    ".osa-nsh-layer{position:absolute;inset:0;pointer-events:none;z-index:20;overflow:hidden;}",
    ".osa-nsh-desktop{position:absolute;inset:0;z-index:1;overflow:hidden;background:#0b0f14;}",
    ".osa-nsh-desktop .nsh-root{position:absolute;inset:0;}",
    ".nsh-root{text-rendering:optimizeLegibility;-webkit-font-smoothing:antialiased;}",
    ".osa-nsh-win{position:absolute;pointer-events:auto;display:flex;flex-direction:column;background:#1a1d24;border:1px solid rgba(255,255,255,.2);border-radius:11px;overflow:hidden;box-shadow:0 18px 48px rgba(0,0,0,.55);color:#f5f7fa;font:13px -apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;}",
    ".osa-nsh-win.inactive{border-color:rgba(255,255,255,.12);box-shadow:0 10px 28px rgba(0,0,0,.42);}",
    ".osa-nsh-win.widget{border-radius:40px;background:transparent;box-shadow:0 12px 30px rgba(0,0,0,.45);}",
    ".osa-nsh-bar{position:relative;flex:0 0 32px;height:32px;display:flex;align-items:center;justify-content:center;background:#2b2f38;border-bottom:1px solid rgba(255,255,255,.1);user-select:none;cursor:grab;}",
    ".osa-nsh-win.inactive .osa-nsh-bar{background:#22252c;}",
    ".osa-nsh-lights{position:absolute;left:12px;top:0;bottom:0;display:flex;align-items:center;gap:8px;}",
    ".osa-nsh-light{width:12px;height:12px;border-radius:50%;border:0;padding:0;cursor:pointer;}",
    ".osa-nsh-light.close{background:#ff5f57;}",
    ".osa-nsh-light.min{background:#febc2e;}",
    ".osa-nsh-light.max{background:#28c840;}",
    ".osa-nsh-title{font-size:12px;font-weight:600;color:#dbe4f0;max-width:62%;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;pointer-events:none;}",
    ".osa-nsh-content{position:relative;flex:1 1 auto;min-height:0;overflow:hidden;background:#14171d;}",
    ".osa-nsh-content>.nsh-root{position:absolute;inset:0;width:100%;height:100%;}",
    ".osa-nsh-win.widget .osa-nsh-bar{display:none;}",
    ".osa-nsh-win.widget .osa-nsh-content{border-radius:40px;overflow:hidden;background:transparent;}",
    ".osa-nsh-widget-close{position:absolute;right:8px;top:8px;z-index:5;width:22px;height:22px;border-radius:50%;border:1px solid rgba(255,255,255,.4);background:rgba(0,0,0,.45);color:#fff;font:14px/20px sans-serif;cursor:pointer;display:none;}",
    ".osa-nsh-win.widget .osa-nsh-widget-close{display:block;}",
    ".osa-nsh-fallback{padding:16px;color:#cbd5e1;font:13px/1.5 -apple-system,sans-serif;}",
    ".osa-nsh-fallback h3{margin:0 0 8px;font-size:15px;color:#fff;}",
    ".osa-nsh-fallback button{border:1px solid rgba(255,255,255,.2);background:#2563eb;color:#fff;border-radius:6px;padding:5px 10px;margin-top:10px;cursor:pointer;}",
    ".osa-nsh-taskrows{list-style:none;margin:8px 0 0;padding:0;}",
    ".osa-nsh-taskrows li{padding:6px 8px;border-bottom:1px solid rgba(255,255,255,.08);display:flex;gap:10px;}",
    ".osa-nsh-taskrows li span{flex:1;}",
  ].join("\n");

  function injectStyle() {
    if (document.getElementById(STYLE_ID)) return;
    var style = document.createElement("style");
    style.id = STYLE_ID;
    style.textContent = STYLE;
    document.head.appendChild(style);
  }

  function create(options) {
    options = options || {};
    var panel = options.panel;
    if (!panel) throw new Error("OsaNshDesktop.create requires options.panel");
    injectStyle();

    var state = {
      panel: panel,
      layer: null,
      desktopHost: null,
      shell: null,
      players: new Set(),
      windows: new Map(),
      nextWinId: 100,
      nextPid: 2000,
      focusedId: null,
      zTop: 30,
      files: new Map(),
      dirs: new Map(),
      manifests: {},
      prefs: {},
      theme: "macos-dark",
      userFiles: [],
      fontFaces: [],
      subs: new Map(),
      terms: new Map(),
      nextSub: 1,
      nextTerm: 1,
      displayListener: null,
      stopped: false,
      createPlayerFn: null,
    };

    function log() {
      if (typeof options.onLog === "function") {
        options.onLog.apply(null, arguments);
      } else if (global.console) {
        console.log.apply(console, ["[nsh-host]"].concat(Array.prototype.slice.call(arguments)));
      }
    }

    function url(rel) {
      return new URL(rel, BASE).href;
    }

    function fetchText(rel) {
      return fetch(url(rel), { cache: "no-store" }).then(function (res) {
        if (!res.ok) throw new Error(rel + ": HTTP " + res.status);
        return res.text();
      });
    }

    function fetchOptional(rel) {
      return fetchText(rel).catch(function () { return null; });
    }

    /* ---- virtual EwokOS filesystem ------------------------------------ */

    function addDir(path) {
      var norm = normalizePath(path);
      if (!norm || state.dirs.has(norm)) return;
      state.dirs.set(norm, new Map());
      var parent = parentPath(norm);
      if (parent !== norm) {
        addDir(parent);
        var pmap = state.dirs.get(parent);
        var name = basename(norm);
        if (pmap && !pmap.has(name)) pmap.set(name, { kind: "dir", size: 0, mode: 0o755 });
      }
    }

    function addFile(path, content, mode) {
      var norm = normalizePath(path);
      var parent = parentPath(norm);
      var name = basename(norm);
      addDir(parent);
      var text = typeof content === "string" ? content : String(content == null ? "" : content);
      state.files.set(norm, text);
      var pmap = state.dirs.get(parent);
      if (pmap) {
        pmap.set(name, {
          kind: "file",
          size: utf8Length(text),
          mode: typeof mode === "number" ? mode : 0o644,
        });
      }
      var dmap = state.dirs.get(norm);
      if (dmap) {
        dmap.set(".", { kind: "dir", size: 0, mode: 0o755 });
      }
    }

    function normalizePath(path) {
      if (typeof path !== "string" || !path) return "/";
      var parts = [];
      var bits = path.replace(/\\/g, "/").split("/");
      for (var i = 0; i < bits.length; i++) {
        var b = bits[i];
        if (!b || b === ".") continue;
        if (b === "..") { parts.pop(); continue; }
        parts.push(b);
      }
      return "/" + parts.join("/");
    }

    function parentPath(path) {
      var norm = normalizePath(path);
      var idx = norm.lastIndexOf("/");
      if (idx <= 0) return "/";
      return norm.slice(0, idx);
    }

    function basename(path) {
      var norm = normalizePath(path);
      var idx = norm.lastIndexOf("/");
      return idx < 0 ? norm : norm.slice(idx + 1);
    }

    function joinPath(a, b) {
      if (b && b[0] === "/") return normalizePath(b);
      return normalizePath(a + "/" + b);
    }

    function utf8Length(text) {
      try {
        return new TextEncoder().encode(text).length;
      } catch (e) {
        return text.length;
      }
    }

    function dirEntries(path) {
      var norm = normalizePath(path);
      var map = state.dirs.get(norm);
      if (!map) return null;
      var list = [];
      map.forEach(function (meta, name) {
        if (name === ".") return;
        list.push({ name: name, kind: meta.kind, size: meta.size, mode: meta.mode });
      });
      list.sort(function (a, b) {
        if (a.kind !== b.kind) return a.kind === "dir" ? -1 : 1;
        return a.name.localeCompare(b.name);
      });
      return list;
    }

    /* ---- display ------------------------------------------------------ */

    function displayInfo() {
      var rect = panel.getBoundingClientRect();
      var width = Math.max(320, Math.round(rect.width || panel.clientWidth || 1280));
      var height = Math.max(240, Math.round(rect.height || panel.clientHeight || 800));
      return {
        width: width,
        height: height,
        physicalWidth: width,
        physicalHeight: height,
        scale: 1,
        rotation: 0,
        shape: "rect",
        radius: 0,
        safe: { x: 0, y: 0, width: width, height: height },
      };
    }

    /* ---- players ------------------------------------------------------ */

    function loadRuntime() {
      if (state.createPlayerFn) return Promise.resolve(state.createPlayerFn);
      return import(url("nsh.js")).then(function (mod) {
        if (!mod || typeof mod.createPlayer !== "function") {
          throw new Error("nsh runtime did not export createPlayer");
        }
        state.createPlayerFn = mod.createPlayer;
        return state.createPlayerFn;
      });
    }

    function sendTo(rec, event, payload) {
      if (!rec || !rec.player || rec.dead) return;
      try {
        rec.player.hostEvent(event, payload == null ? null : payload);
      } catch (err) {
        log("hostEvent failed", event, err);
      }
    }

    function broadcast(event, payload) {
      state.players.forEach(function (rec) {
        sendTo(rec, event, payload);
      });
    }

    function announce(rec) {
      sendTo(rec, "ewok.connected", { display: displayInfo() });
      sendTo(rec, "ewok.wm.windows", { windows: windowInfos() });
      if (Object.keys(state.prefs).length) {
        sendTo(rec, "ewok.settings.changed", state.prefs);
      }
      sendTo(rec, "ewok.session.changed", { mode: "desktop", shell: "/apps/desktop" });
      if (rec.kind === "app" && rec.win) {
        var saved = readSavedState(rec.appId);
        if (saved !== null) sendTo(rec, "ewok.state.restored", { state: saved });
      }
    }

    function spawnPlayer(container, kind, appId, win) {
      return loadRuntime().then(function (createPlayer) {
        var rec = {
          player: null,
          kind: kind,
          appId: appId,
          win: win || null,
          dead: false,
          container: container,
        };
        var host = {
          call: function (name, args) {
            return handleCall(rec, name, args || {});
          },
          post: function (name, args) {
            Promise.resolve(handleCall(rec, name, args || {})).catch(function () {});
          },
        };
        return createPlayer(container, {
          wasm: url("nsh.wasm"),
          host: host,
          embedded: true,
          assetBase: url("assets/"),
          dark: true,
          idiom: "desktop",
          onError: function (message) { log(kind, appId, "error:", message); },
          onLog: function (level, message) { log(kind, appId, level + ":", message); },
        }).then(function (player) {
          rec.player = player;
          state.players.add(rec);
          return rec;
        });
      });
    }

    function runApp(rec) {
      var bundle = rec.kind === "shell" ? DESKTOP.bundle : rec.appId;
      var manifest = state.manifests[rec.kind === "shell" ? "desktop" : rec.appId] || {};
      var caps = Object.assign({}, manifest.capabilities || {});
      caps.host = ["ewok.*"];
      if (caps.windows === undefined) caps.windows = true;
      var options = {
        appId: manifest.id || ("com.ewokos." + (rec.kind === "shell" ? "desktop" : rec.appId)),
        capabilities: JSON.stringify(caps),
      };
      return rec.player.runModule(url("apps/" + bundle + ".js"), options).then(function () {
        announce(rec);
        setTimeout(function () {
          if (!rec.dead) announce(rec);
        }, 0);
        return rec;
      });
    }

    /* ---- window manager ----------------------------------------------- */

    function windowInfos() {
      var out = [];
      state.windows.forEach(function (win) {
        out.push({
          id: win.id,
          title: win.title,
          app: win.app,
          state: win.state,
          focused: !!win.focused,
          mapped: true,
          hibernated: false,
        });
      });
      return out;
    }

    function notifyWindows() {
      broadcast("ewok.wm.windows", { windows: windowInfos() });
    }

    function updateWindowChrome() {
      state.windows.forEach(function (win) {
        win.el.classList.toggle("inactive", !win.focused);
      });
    }

    function focusWindow(win) {
      if (!win || !state.windows.has(win.id)) return;
      if (win.state === "minimized") return;
      state.windows.forEach(function (w) { w.focused = w === win; });
      state.focusedId = win.id;
      win.z = ++state.zTop;
      win.el.style.zIndex = String(win.z);
      updateWindowChrome();
      notifyWindows();
    }

    function panelBounds() {
      var r = panel.getBoundingClientRect();
      return { width: Math.max(320, Math.round(r.width)), height: Math.max(240, Math.round(r.height)) };
    }

    function clampWindow(win) {
      var b = panelBounds();
      var minTop = 30;
      var maxH = b.height - minTop - 8;
      if (win.w > b.width - 16) win.w = Math.max(240, b.width - 16);
      if (win.h > maxH) win.h = Math.max(160, maxH);
      if (win.x < 4) win.x = 4;
      if (win.y < minTop) win.y = minTop;
      if (win.x + win.w > b.width - 4) win.x = Math.max(4, b.width - 4 - win.w);
      if (win.y + win.h > b.height - 4) win.y = Math.max(minTop, b.height - 4 - win.h);
    }

    function layoutWindow(win) {
      win.el.style.left = win.x + "px";
      win.el.style.top = win.y + "px";
      win.el.style.width = win.w + "px";
      win.el.style.height = win.h + "px";
    }

    function setWindowState(win, next) {
      if (next === "minimized") {
        win.state = "minimized";
        win.focused = false;
        win.el.style.display = "none";
      } else {
        if (win.state === "minimized") {
          win.el.style.display = "";
        }
        win.state = next;
      }
      updateWindowChrome();
      notifyWindows();
    }

    function closeWindow(win) {
      if (!win || !state.windows.has(win.id)) return;
      state.windows.delete(win.id);
      if (win.rec) {
        win.rec.dead = true;
        state.players.delete(win.rec);
        try { win.rec.player.stop(); } catch (e) {}
      }
      if (win.cleanup) win.cleanup();
      win.el.remove();
      if (state.focusedId === win.id) {
        state.focusedId = null;
        var top = null;
        state.windows.forEach(function (w) {
          if (w.state !== "minimized" && (!top || w.z > top.z)) top = w;
        });
        if (top) focusWindow(top);
      }
      notifyWindows();
    }

    function createChrome(win, spec) {
      var el = document.createElement("div");
      el.className = "osa-nsh-win" + (spec.widget ? " widget" : "");
      el.style.zIndex = String(win.z);
      if (!spec.widget) {
        var bar = document.createElement("div");
        bar.className = "osa-nsh-bar";
        var lights = document.createElement("div");
        lights.className = "osa-nsh-lights";
        var mk = function (cls, title, fn) {
          var b = document.createElement("button");
          b.type = "button";
          b.className = "osa-nsh-light " + cls;
          b.title = title;
          b.addEventListener("pointerdown", function (ev) { ev.stopPropagation(); });
          b.addEventListener("click", function (ev) { ev.stopPropagation(); fn(); });
          lights.appendChild(b);
        };
        mk("close", "Close", function () { closeWindow(win); });
        mk("min", "Minimize", function () { setWindowState(win, "minimized"); });
        mk("max", "Zoom", function () {
          var b = panelBounds();
          if (win.state === "maximized") {
            win.x = win.saved.x; win.y = win.saved.y;
            win.w = win.saved.w; win.h = win.saved.h;
            win.saved = null;
            setWindowState(win, "normal");
            layoutWindow(win);
          } else {
            win.saved = { x: win.x, y: win.y, w: win.w, h: win.h };
            win.x = 8;
            win.y = 34;
            win.w = b.width - 16;
            win.h = b.height - 42;
            setWindowState(win, "maximized");
            layoutWindow(win);
          }
        });
        bar.appendChild(lights);
        var t = document.createElement("div");
        t.className = "osa-nsh-title";
        t.textContent = win.title;
        bar.appendChild(t);
        bar.addEventListener("pointerdown", function (ev) {
          if (ev.button !== undefined && ev.button !== 0) return;
          if (win.state === "maximized") return;
          ev.preventDefault();
          var sx = ev.clientX, sy = ev.clientY, ox = win.x, oy = win.y;
          bar.setPointerCapture && bar.setPointerCapture(ev.pointerId);
          function move(me) {
            var b = panelBounds();
            win.x = Math.max(0, Math.min(b.width - 40, ox + me.clientX - sx));
            win.y = Math.max(30, Math.min(b.height - 32, oy + me.clientY - sy));
            layoutWindow(win);
          }
          function up() {
            global.removeEventListener("pointermove", move);
            global.removeEventListener("pointerup", up);
            try { bar.releasePointerCapture && bar.releasePointerCapture(ev.pointerId); } catch (e) {}
          }
          global.addEventListener("pointermove", move);
          global.addEventListener("pointerup", up);
        });
        bar.addEventListener("dblclick", function () { /* double click title bar toggles zoom */ });
        el.appendChild(bar);
      } else {
        var wc = document.createElement("button");
        wc.type = "button";
        wc.className = "osa-nsh-widget-close";
        wc.textContent = "\u00d7";
        wc.addEventListener("click", function (ev) { ev.stopPropagation(); closeWindow(win); });
        el.appendChild(wc);
        var wdrag = function (ev) {
          if (spec.widget && ev.target === wc) return;
          if (ev.button !== undefined && ev.button !== 0) return;
          if (win.state === "minimized") return;
          var sx = ev.clientX, sy = ev.clientY, ox = win.x, oy = win.y;
          var started = false;
          function move(me) {
            var dx = me.clientX - sx, dy = me.clientY - sy;
            if (!started && Math.abs(dx) + Math.abs(dy) < 4) return;
            started = true;
            var b = panelBounds();
            win.x = Math.max(0, Math.min(b.width - win.w, ox + dx));
            win.y = Math.max(30, Math.min(b.height - win.h, oy + dy));
            layoutWindow(win);
          }
          function up() {
            global.removeEventListener("pointermove", move);
            global.removeEventListener("pointerup", up);
          }
          global.addEventListener("pointermove", move);
          global.addEventListener("pointerup", up);
        };
        el.addEventListener("pointerdown", wdrag, true);
      }
      var content = document.createElement("div");
      content.className = "osa-nsh-content";
      el.appendChild(content);
      el.addEventListener("pointerdown", function () { focusWindow(win); }, true);
      return { el: el, content: content };
    }

    function openApp(appId) {
      if (!appId) return;
      appId = String(appId).toLowerCase();
      var spec = APPS[appId];
      if (!spec) {
        var alt = appId.replace(/^com\.ewokos\./, "");
        if (APPS[alt]) { appId = alt; spec = APPS[alt]; }
      }
      if (!spec) {
        log("unknown app", appId);
        return;
      }
      var existing = null;
      state.windows.forEach(function (w) {
        if (w.app === appId) existing = w;
      });
      if (existing) {
        if (existing.state === "minimized") setWindowState(existing, "normal");
        focusWindow(existing);
        return;
      }
      ensureLayers();
      var b = panelBounds();
      var w = Math.min(spec.width, b.width - 16);
      var h = Math.min(spec.height, b.height - 46);
      var count = state.windows.size;
      var x = Math.round((b.width - w) / 2) + (count % 5) * 24 - 48;
      var y = Math.min(b.height - h - 8, 42 + (count % 5) * 22);
      var win = {
        id: state.nextWinId++,
        app: appId,
        title: spec.title || spec.name,
        state: "normal",
        focused: true,
        mapped: true,
        x: Math.max(4, x),
        y: Math.max(30, y),
        w: w,
        h: h,
        z: ++state.zTop,
        saved: null,
        rec: null,
        el: null,
        content: null,
      };
      state.windows.forEach(function (other) { other.focused = false; });
      var chrome = createChrome(win, spec);
      win.el = chrome.el;
      win.content = chrome.content;
      clampWindow(win);
      layoutWindow(win);
      state.layer.appendChild(win.el);
      state.windows.set(win.id, win);
      state.focusedId = win.id;
      updateWindowChrome();
      notifyWindows();
      if (spec.native) {
        renderNativeTaskManager(win);
        return;
      }
      spawnPlayer(win.content, "app", appId, win).then(function (rec) {
        if (!state.windows.has(win.id)) {
          rec.dead = true;
          try { rec.player.stop(); } catch (e) {}
          return;
        }
        win.rec = rec;
        return runApp(rec).catch(function (err) {
          log("app failed", appId, err);
          win.content.innerHTML = "";
          var box = document.createElement("div");
          box.className = "osa-nsh-fallback";
          box.textContent = "Failed to run original " + (spec.name || appId) + " app: " + (err && err.message ? err.message : String(err));
          win.content.appendChild(box);
        });
      }).catch(function (err) {
        log("player failed", appId, err);
        win.content.innerHTML = "";
        var box = document.createElement("div");
        box.className = "osa-nsh-fallback";
        box.textContent = "Failed to start NSH runtime: " + (err && err.message ? err.message : String(err));
        win.content.appendChild(box);
      });
    }

    function renderNativeTaskManager(win) {
      win.content.innerHTML = "";
      var box = document.createElement("div");
      box.className = "osa-nsh-fallback";
      var h = document.createElement("h3");
      h.textContent = "Task Manager";
      box.appendChild(h);
      var p = document.createElement("div");
      p.textContent = "The original EwokOS task manager is a native binary (/bin/taskmgr); this browser session lists the NSH windows instead.";
      box.appendChild(p);
      var list = document.createElement("ul");
      list.className = "osa-nsh-taskrows";
      function render() {
        list.innerHTML = "";
        var row = document.createElement("li");
        row.innerHTML = "<span>desktop</span><span>runnable</span><span>NSH shell</span>";
        list.appendChild(row);
        state.windows.forEach(function (w) {
          var li = document.createElement("li");
          var s1 = document.createElement("span");
          s1.textContent = w.app + " #" + w.id;
          var s2 = document.createElement("span");
          s2.textContent = w.state === "minimized" ? "minimized" : "runnable";
          var s3 = document.createElement("span");
          s3.textContent = w.title;
          li.appendChild(s1); li.appendChild(s2); li.appendChild(s3);
          list.appendChild(li);
        });
      }
      render();
      var btn = document.createElement("button");
      btn.type = "button";
      btn.textContent = "Refresh";
      btn.addEventListener("click", render);
      box.appendChild(list);
      box.appendChild(btn);
      win.content.appendChild(box);
      win.cleanup = function () {};
    }

    function ensureLayers() {
      if (state.layer) return;
      state.layer = document.createElement("div");
      state.layer.className = "osa-nsh-layer";
      panel.appendChild(state.layer);
      if (state.desktopHost) {
        panel.insertBefore(state.desktopHost, state.layer);
      }
    }

    /* ---- virtual filesystem bootstrap --------------------------------- */

    function setupFs() {
      addDir("/");
      addDir("/etc"); addDir("/etc/desk"); addDir("/etc/desk/themes");
      addDir("/tmp"); addDir("/apps"); addDir("/usr");
      addDir("/usr/system"); addDir("/usr/system/fonts"); addDir("/usr/system/wallpapers");
      addDir("/usr/media"); addDir("/usr/media/audio"); addDir("/usr/media/video");
      addFile("/etc/desk/session.json", JSON.stringify({ shell: "/apps/desktop", mode: "desktop" }));
      addFile("/tmp/desk-settings.json", JSON.stringify({}));
      addFile("/tmp/desk-theme.txt", "macos-dark");
      var audio = [
        "01-Sleepy-Cat-Alejandro-Magana.mp3",
        "02-Sweet-September-Arulo.mp3",
        "03-Lo-Fi-01-Lily-J.mp3",
        "04-Smooth-Meditation-Arulo.mp3",
        "05-You-Got-Jazz-Diego-Nava.mp3",
        "06-Forest-Walk-Eugenio-Mininni.mp3",
      ];
      audio.forEach(function (name) {
        addFile("/usr/media/audio/" + name, "", 0o644);
      });
      addFile("/usr/media/video/01-Remotion-120fps.avi", "", 0o644);
      addFile("/usr/media/video/02-BigBuckBunny-60fps.avi", "", 0o644);
    }

    function fontFamilyForFile(name) {
      var stem = String(name).replace(/\.[^.]+$/, "");
      stem = stem.replace(/[-_](Regular|Bold|Light|Medium|Italic|BoldItalic|SemiBold)$/i, "");
      if (/^Roboto/i.test(stem)) return "Roboto";
      if (/^SarasaMono/i.test(stem) || /^Sarasa/i.test(stem)) return "Sarasa Mono SC";
      if (/^JetBrainsMono/i.test(stem)) return "JetBrains Mono";
      if (/^Hack/i.test(stem)) return "Hack";
      return stem.replace(/[-_]/g, " ");
    }

    function withTimeout(promise, ms, fallback) {
      return Promise.race([
        Promise.resolve(promise).catch(function () { return fallback; }),
        new Promise(function (resolve) { setTimeout(function () { resolve(fallback); }, ms); }),
      ]);
    }

    function loadPackagedFonts() {
      var fonts = state.userFiles.filter(function (name) {
        return /\.(ttf|otf|woff2?)$/i.test(name);
      });
      if (!fonts.length || typeof FontFace !== "function" || !document.fonts) {
        return Promise.resolve();
      }
      var tasks = fonts.map(function (name) {
        var family = fontFamilyForFile(name);
        var source = 'url("' + url("assets/" + encodeURIComponent(name)) + '")';
        var face;
        try {
          face = new FontFace(family, source, { style: "normal", weight: "400" });
        } catch (e) {
          return Promise.resolve();
        }
        return withTimeout(face.load().then(function (loaded) {
          document.fonts.add(loaded);
          state.fontFaces.push({ name: name, family: family });
          if (family !== "Roboto") {
            try {
              var alias = new FontFace("Roboto", source, { style: "normal", weight: "400" });
              return withTimeout(alias.load().then(function (al) { document.fonts.add(al); }), 1500);
            } catch (e) {}
          }
          return loaded;
        }).catch(function (err) {
          log("font load failed", name, err);
        }), 1500);
      });
      return Promise.all(tasks).then(function () {
        return withTimeout(document.fonts.ready, 1500);
      });
    }

    function loadConfigFiles() {
      setupFs();
      return fetchOptional("assets/user_files.json").then(function (text) {
        if (text) {
          try {
            var list = JSON.parse(text);
            if (Array.isArray(list)) state.userFiles = list.map(String);
          } catch (e) {}
        }
        var configs = {};
        var stagedConfigs = {
          "/etc/desk/shell.json": "shell.json",
          "/etc/desk/fonts.json": "fonts.json",
          "/etc/desk/theme.json": "theme.json",
          "/etc/desk/settings.json": "settings.json",
          "/etc/display.json": "display.json",
        };
        Object.keys(stagedConfigs).forEach(function (dest) {
          var name = stagedConfigs[dest];
          if (state.userFiles.indexOf(name) >= 0) {
            configs[dest] = "assets/" + name;
          }
        });
        var ids = Object.keys(APPS).concat(["desktop"]);
        var tasks = [];
        Object.keys(configs).forEach(function (dest) {
          tasks.push(fetchOptional(configs[dest]).then(function (value) {
            if (value != null) addFile(dest, value);
          }));
        });
        ids.forEach(function (id) {
          tasks.push(fetchOptional("manifests/" + id + ".json").then(function (value) {
            if (value == null) return;
            try { state.manifests[id] = JSON.parse(value); } catch (e) {}
            addFile("/apps/" + id + "/nsh.json", value);
            addFile("/apps/" + id + "/bundle.js", "// bundled by OS-Anything\n");
          }));
        });
        return Promise.all(tasks).then(function () {
          var themeText = state.files.get("/etc/desk/theme.json");
          if (themeText) {
            try {
              var tj = JSON.parse(themeText);
              if (tj && typeof tj.theme === "string") state.theme = tj.theme;
            } catch (e) {}
          }
          var settingsText = state.files.get("/etc/desk/settings.json");
          if (settingsText) {
            try {
              var sj = JSON.parse(settingsText);
              if (sj && typeof sj === "object") state.prefs = sj;
            } catch (e) {}
          }
          return loadPackagedFonts();
        });
      });
    }

    /* ---- ewok.* host calls -------------------------------------------- */

    function stateKey(appId) {
      return "osa.nsh.state." + (appId || "default");
    }

    function readSavedState(appId) {
      try {
        var raw = global.localStorage.getItem(stateKey(appId));
        return raw ? JSON.parse(raw) : null;
      } catch (e) {
        return null;
      }
    }

    function saveState(appId, st) {
      try {
        global.localStorage.setItem(stateKey(appId), JSON.stringify(st));
      } catch (e) {}
    }

    function termData(rec, sid, data) {
      var ev = { sid: sid, data: data };
      if (rec && !rec.dead) {
        sendTo(rec, "ewok.term.data", ev);
      } else {
        broadcast("ewok.term.data", ev);
      }
    }

    function processTermLine(rec, term, line) {
      var out = "";
      var parts = String(line || "").trim().split(/\s+/);
      var cmd = parts[0] || "";
      if (!cmd) {
        out = "";
      } else if (cmd === "help") {
        out = "Commands: help ls cat echo uname ps pwd date clear poweroff";
      } else if (cmd === "ls") {
        var target = parts[1] || "/";
        if (target === "ext2") target = "/ext2";
        var entries = dirEntries(target);
        if (!entries && target === "/ext2") {
          out = "sh  desktop  shell.json  starwars.jpg  Roboto-Regular.ttf";
        } else if (!entries) {
          out = "ls: " + target + ": No such file or directory";
        } else {
          out = entries.map(function (e) { return e.name; }).join("  ");
        }
      } else if (cmd === "pwd") {
        out = "/";
      } else if (cmd === "uname") {
        out = "EwokOS wasm32 OS-Anything 0.1.0";
      } else if (cmd === "echo") {
        out = parts.slice(1).join(" ");
      } else if (cmd === "ps") {
        out = "PID PPID STATE    NAME\n1   0    runnable init\n2   1    blocked  desktop\n3   1    runnable nsh";
      } else if (cmd === "date") {
        out = new Date().toString();
      } else if (cmd === "cat") {
        var content = parts[1] ? state.files.get(normalizePath(parts[1])) : null;
        out = content != null ? content : "cat: " + (parts[1] || "") + ": No such file or directory";
      } else if (cmd === "clear") {
        out = "\u001b[2J\u001b[H";
      } else if (cmd === "poweroff" || cmd === "exit") {
        out = "Use the web page terminal to power off the wasm system.";
      } else {
        out = cmd + ": command not found";
      }
      var text = "\r\n" + (out ? out.replace(/\n/g, "\r\n") + "\r\n" : "") + "oa> ";
      setTimeout(function () {
        if (term.closed) return;
        broadcast("ewok.term.data", { sid: term.sid, data: text });
      }, 0);
    }

    function handleTermWrite(rec, args) {
      var sid = args.sid;
      var data = String(args.data == null ? "" : args.data);
      var term = state.terms.get(sid);
      if (!term) return null;
      var echo = "";
      for (var i = 0; i < data.length; i++) {
        var ch = data[i];
        if (ch === "\r" || ch === "\n") {
          if (ch === "\n" && i > 0 && data[i - 1] === "\r") continue;
          echo += "\r\n";
          var line = term.line;
          term.line = "";
          termData(rec, sid, echo);
          echo = "";
          processTermLine(rec, term, line);
          continue;
        }
        if (ch === "\u007f" || ch === "\b") {
          if (term.line.length > 0) {
            term.line = term.line.slice(0, -1);
            echo += "\b \b";
          }
          continue;
        }
        if (ch === "\u0003") {
          term.line = "";
          echo += "^C\r\noa> ";
          continue;
        }
        if (ch >= " " && ch !== "\u001b") {
          term.line += ch;
          echo += ch;
        }
      }
      if (echo) {
        setTimeout(function () {
          if (!term.closed) termData(rec, sid, echo);
        }, 0);
      }
      return { ok: true };
    }

    function attachSubsurface(args) {
      var id = "sub" + state.nextSub++;
      var sub = {
        id: id,
        kind: args.kind || "scene3d",
        x: args.x | 0,
        y: args.y | 0,
        width: args.width | 0,
        height: args.height | 0,
        media: args.media || "",
        playing: false,
        muted: false,
        volume: 72,
        mode: 0,
        scene: 0,
        shade: 0,
        light: 0,
        autoRotate: true,
        zoom: 420,
        targetFps: 120,
        positionMs: 0,
        durationMs: 240000,
        last: Date.now(),
      };
      state.subs.set(id, sub);
      return { ok: true, id: id };
    }

    function subElapsed(sub) {
      var now = Date.now();
      var dt = Math.max(0, now - sub.last);
      sub.last = now;
      if (sub.playing) {
        sub.positionMs += dt;
        if (sub.positionMs > sub.durationMs) sub.positionMs = 0;
      }
    }

    function subCmd(sub, cmd) {
      var s = String(cmd || "").trim();
      var parts = s.split(/\s+/);
      var op = parts[0];
      if (op === "load") {
        sub.media = parts.slice(1).join(" ");
        sub.positionMs = 0;
      } else if (op === "play") {
        sub.playing = true;
      } else if (op === "pause") {
        sub.playing = false;
      } else if (op === "seek") {
        var v = parseInt(parts[1], 10);
        if (isFinite(v)) sub.positionMs = Math.max(0, Math.min(sub.durationMs, v));
      } else if (op === "volume") {
        var vol = parseInt(parts[1], 10);
        if (isFinite(vol)) sub.volume = Math.max(0, Math.min(100, vol));
      } else if (op === "mode") {
        var m = parseInt(parts[1], 10);
        if (isFinite(m)) sub.mode = m;
      } else if (op === "mute") {
        sub.muted = parts[1] === "1";
      } else if (op === "rect") {
        sub.x = parseInt(parts[1], 10) || 0;
        sub.y = parseInt(parts[2], 10) || 0;
        sub.width = parseInt(parts[3], 10) || 0;
        sub.height = parseInt(parts[4], 10) || 0;
      } else if (op === "scene") {
        var sc = parseInt(parts[1], 10);
        if (isFinite(sc)) sub.scene = sc;
      } else if (op === "shade") {
        var sh = parseInt(parts[1], 10);
        if (isFinite(sh)) sub.shade = sh;
      } else if (op === "light") {
        var li = parseInt(parts[1], 10);
        if (isFinite(li)) sub.light = li;
      } else if (op === "auto") {
        sub.autoRotate = parts[1] !== "0";
      } else if (op === "zoom") {
        var z = parseInt(parts[1], 10);
        if (isFinite(z)) sub.zoom = z;
      } else if (op === "fps") {
        var f = parseInt(parts[1], 10);
        if (isFinite(f)) sub.targetFps = f;
      }
    }

    function subStatus(sub) {
      subElapsed(sub);
      if (sub.kind === "audio") {
        return {
          ok: true,
          playing: sub.playing,
          mode: sub.mode,
          volume: sub.volume,
          positionMs: Math.round(sub.positionMs),
          durationMs: sub.durationMs,
          sampleRate: 44100,
          channels: 2,
          bitrateKbps: 320,
          fps: 60,
          soundDev: true,
          path: sub.media,
        };
      }
      if (sub.kind === "video") {
        return {
          ok: true,
          playing: sub.playing,
          muted: sub.muted,
          volume: sub.volume,
          positionMs: Math.round(sub.positionMs),
          durationMs: sub.durationMs,
          width: 1280,
          height: 720,
          frameIdx: Math.round(sub.positionMs / 16.6),
          frameCount: Math.round(sub.durationMs / 16.6),
          fps: 60,
          sourceFps: 120,
          hasAudio: true,
          path: sub.media,
        };
      }
      return {
        ok: true,
        fps: sub.playing ? 60 : 60,
        drawMs: 1.2,
        triangles: 12480,
        vertices: 6240,
        scene: sub.scene,
        shade: sub.shade,
        light: sub.light,
        autoRotate: sub.autoRotate,
        zoom: sub.zoom,
        targetFps: sub.targetFps,
        g2d: false,
        pgl3d: true,
      };
    }

    function appEntries() {
      var order = { finder: 10, terminal: 15, music: 20, video: 30, settings: 40, studio3d: 50, prism: 60, weather: 70, hello: 80, taskmgr: 45 };
      return Object.keys(APPS).map(function (id) {
        var m = state.manifests[id] || {};
        return {
          id: m.id || ("com.ewokos." + id),
          shortId: id,
          name: m.name || APPS[id].name,
          role: "app",
          path: "/apps/" + id,
          icon: m.icon || id,
          category: m.category || "utilities",
          formFactors: m.formFactors || ["desktop", "tablet", "mobile"],
          orientation: m.orientation || "any",
          launchMode: m.launchMode || "singleInstance",
          dockOrder: typeof m.dockOrder === "number" ? m.dockOrder : (order[id] || 100),
          pinned: !!m.pinned,
          accent: m.accent || "#2563eb",
          native: !!APPS[id].native,
          xapp: false,
        };
      });
    }

    function resolveLaunchApp(args) {
      var path = String(args.path || "");
      var argv = Array.isArray(args.args) ? args.args : [];
      for (var i = 0; i < argv.length; i++) {
        if (argv[i] === "--app-id" && argv[i + 1]) return String(argv[i + 1]).toLowerCase();
      }
      if (path.indexOf("nsh:") === 0) path = path.slice(4);
      if (path.indexOf("/apps/") >= 0) {
        var rest = path.slice(path.indexOf("/apps/") + 6);
        return rest.split("/")[0].toLowerCase();
      }
      if (path.indexOf("/bin/taskmgr") >= 0) return "taskmgr";
      var base = path.split("/").pop();
      base = base.replace(/^com\.ewokos\./, "").toLowerCase();
      if (APPS[base]) return base;
      for (var k = 0; k < argv.length; k++) {
        var a = String(argv[k]);
        if (a.indexOf("/apps/") >= 0) {
          var r = a.slice(a.indexOf("/apps/") + 6);
          var id = r.split("/")[0].toLowerCase();
          if (APPS[id]) return id;
        }
      }
      return base || "";
    }

    function wallpaperUrl(imagePath) {
      if (!imagePath) return "";
      var base = String(imagePath).split("/").pop();
      if (state.userFiles.indexOf(base) >= 0) {
        return url("assets/" + encodeURIComponent(base));
      }
      var map = {
        "starwars.jpg": "starwars.jpg",
        "a_h.jpeg": "wp_pastoral_h.jpg", "a_v.jpeg": "wp_pastoral_v.jpg",
        "b_h.jpeg": "wp_metropolis_h.jpg", "b_v.jpeg": "wp_metropolis_v.jpg",
        "c_h.jpeg": "wp_endor_h.jpg", "c_v.jpeg": "wp_endor_v.jpg",
        "d_h.jpeg": "wp_mecha_h.jpg", "d_v.jpeg": "wp_mecha_v.jpg",
        "e_h.jpeg": "wp_coast_h.jpg", "e_v.jpeg": "wp_coast_v.jpg",
        "f_h.jpeg": "wp_cove_h.jpg", "f_v.jpeg": "wp_cove_v.jpg",
      };
      var file = map[base] || base;
      return url("assets/" + encodeURIComponent(file));
    }

    function applyDesktopBackground(args) {
      var target = state.desktopHost || panel;
      var bg = args && args.image ? wallpaperUrl(args.image) : "";
      var fit = args && args.fit === "contain" ? "contain" : args && args.fit === "fill" ? "fill" : "cover";
      if (bg) {
        target.style.backgroundImage = 'url("' + bg + '")';
        target.style.backgroundSize = fit === "fill" ? "100% 100%" : fit;
        target.style.backgroundPosition = "center";
        target.style.backgroundRepeat = "no-repeat";
      } else {
        target.style.backgroundImage = "none";
      }
      return null;
    }

    function handleCall(rec, name, args) {
      args = args || {};
      var win = rec.win;
      switch (name) {
        case "ewok.display.info":
          return Promise.resolve(displayInfo());
        case "ewok.display.setMode":
          return Promise.resolve({
            ok: true,
            width: args.width | 0,
            height: args.height | 0,
            physicalWidth: args.width | 0,
            physicalHeight: args.height | 0,
            scale: 1,
          });
        case "ewok.display.setConfig":
        case "ewok.display.setPower":
        case "ewok.display.setInsets":
          return Promise.resolve({ ok: true });
        case "ewok.gpu.info":
          return Promise.resolve({
            ok: true,
            fps: 60,
            g2dAvailable: true,
            backdropBlurSupported: true,
            transformSupported: true,
            regionsSupported: false,
            captureSupported: false,
            subsurfaceSupported: true,
            swapchainSupported: true,
            deskVersion: "1.3",
          });
        case "ewok.gesture.grab":
          return Promise.resolve({ ok: true, grabId: 1 });
        case "ewok.gesture.ungrab":
          return Promise.resolve({ ok: true });
        case "ewok.wm.subscribe":
        case "ewok.wm.list": {
          var selfWinId = win ? win.id : 0;
          return Promise.resolve({ windows: windowInfos(), selfWinId: selfWinId });
        }
        case "ewok.wm.activate":
        case "ewok.wm.minimize":
        case "ewok.wm.maximize":
        case "ewok.wm.restore":
        case "ewok.wm.close": {
          var target = state.windows.get(args.id);
          if (target) {
            if (name === "ewok.wm.activate") {
              if (target.state === "minimized") setWindowState(target, "normal");
              focusWindow(target);
            } else if (name === "ewok.wm.minimize") {
              setWindowState(target, "minimized");
            } else if (name === "ewok.wm.maximize") {
              if (target.state !== "maximized") {
                var pb = panelBounds();
                target.saved = { x: target.x, y: target.y, w: target.w, h: target.h };
                target.x = 8; target.y = 34;
                target.w = pb.width - 16; target.h = pb.height - 42;
                setWindowState(target, "maximized");
                layoutWindow(target);
              }
            } else if (name === "ewok.wm.restore") {
              if (target.state === "maximized" && target.saved) {
                target.x = target.saved.x; target.y = target.saved.y;
                target.w = target.saved.w; target.h = target.saved.h;
                target.saved = null;
                setWindowState(target, "normal");
                layoutWindow(target);
              } else if (target.state === "minimized") {
                setWindowState(target, "normal");
              }
            } else if (name === "ewok.wm.close") {
              closeWindow(target);
            }
          }
          return Promise.resolve(null);
        }
        case "ewok.wm.setGeometry": {
          var g = state.windows.get(args.id);
          if (g) {
            g.x = args.x | 0;
            g.y = args.y | 0;
            g.w = args.width | 0;
            g.h = args.height | 0;
            layoutWindow(g);
          }
          return Promise.resolve({ ok: true });
        }
        case "ewok.wm.setPolicy":
          return Promise.resolve({ ok: true });
        case "ewok.apps.list":
          return Promise.resolve({ ok: true, apps: appEntries() });
        case "ewok.sys.launch": {
          var id = resolveLaunchApp(args);
          if (id) openApp(id);
          return Promise.resolve({ pid: state.nextPid++ });
        }
        case "ewok.fs.read": {
          var path = normalizePath(args.path || "");
          if (state.files.has(path)) {
            var text = state.files.get(path);
            return Promise.resolve({ ok: true, path: path, text: text, size: utf8Length(text), mode: 0o644, kind: "file" });
          }
          return Promise.resolve({ ok: false, path: path, error: "No such file or directory" });
        }
        case "ewok.fs.list": {
          var p = normalizePath(args.path || "/");
          var entries = dirEntries(p);
          if (!entries) return Promise.resolve({ ok: false, path: p, error: "No such directory", entries: [] });
          return Promise.resolve({ ok: true, path: p, entries: entries });
        }
        case "ewok.fs.write": {
          var wp = normalizePath(args.path || "");
          if (wp && typeof args.text === "string") {
            addFile(wp, args.text);
            return Promise.resolve({ ok: true, path: wp });
          }
          return Promise.resolve({ ok: false, error: "invalid write" });
        }
        case "ewok.window.background": {
          if (args.window === "desktop") {
            return Promise.resolve(applyDesktopBackground(args));
          }
          if (win && args.image) {
            var bg = wallpaperUrl(args.image);
            win.content.style.backgroundImage = 'url("' + bg + '")';
            win.content.style.backgroundSize = args.fit === "contain" ? "contain" : args.fit === "fill" ? "100% 100%" : "cover";
            win.content.style.backgroundPosition = "center";
          }
          return Promise.resolve(null);
        }
        case "ewok.window.setBackdrop": {
          if (win && win.el) {
            if (args.style && args.style !== "none") {
              win.el.style.backdropFilter = "blur(" + Math.max(0, args.radius | 0) + "px)";
            } else {
              win.el.style.backdropFilter = "";
            }
          }
          return Promise.resolve({ ok: true });
        }
        case "ewok.window.setTransform": {
          if (win && win.el) {
            var tx = typeof args.tx === "number" ? args.tx : 0;
            var ty = typeof args.ty === "number" ? args.ty : 0;
            var sx = typeof args.scaleX === "number" ? args.scaleX : 1;
            var sy = typeof args.scaleY === "number" ? args.scaleY : 1;
            var op = typeof args.opacity === "number" ? args.opacity / 255 : 1;
            win.el.style.transform = "translate(" + tx + "px," + ty + "px) scale(" + sx + "," + sy + ")";
            win.el.style.opacity = String(op);
          }
          return Promise.resolve({ ok: true });
        }
        case "ewok.window.selfId":
          return Promise.resolve({ winId: win ? win.id : 0 });
        case "ewok.window.setRegions":
        case "ewok.window.setCapturePreview":
        case "ewok.window.setCursor":
        case "ewok.window.setSizeHints":
        case "ewok.window.startMove":
        case "ewok.window.startResize":
          return Promise.resolve({ ok: true });
        case "ewok.settings.broadcast": {
          var patch = args && typeof args === "object" ? args : {};
          if (patch && typeof patch === "object" && !Array.isArray(patch)) {
            state.prefs = Object.assign({}, state.prefs, patch);
            if (patch.theme) state.theme = patch.theme;
            var settingsText = JSON.stringify(state.prefs, null, 2) + "\n";
            addFile("/etc/desk/settings.json", settingsText);
            addFile("/tmp/desk-settings.json", settingsText);
            if (patch.theme) addFile("/etc/desk/theme.json", JSON.stringify({ theme: patch.theme }) + "\n");
            broadcast("ewok.settings.changed", state.prefs);
          }
          return Promise.resolve({ ok: true });
        }
        case "ewok.theme.get":
          return Promise.resolve({ ok: true, generation: 1, colorScheme: "dark", accentArgb: 0xFF0A84FF, theme: state.theme });
        case "ewok.theme.set": {
          if (args.theme) {
            state.theme = args.theme;
            addFile("/etc/desk/theme.json", JSON.stringify({ version: 1, theme: args.theme, accent: args.accent, arTint: args.arTint }) + "\n");
            addFile("/tmp/desk-theme.txt", args.theme);
          }
          return Promise.resolve({ ok: true });
        }
        case "ewok.session.info":
          return Promise.resolve({ ok: true, mode: "desktop", shell: "/apps/desktop" });
        case "ewok.session.switchShell":
          return Promise.resolve({ ok: false, error: "shell switching is unavailable in the web runtime" });
        case "ewok.state.save":
          saveState(rec.appId, args.state);
          return Promise.resolve({ ok: true });
        case "ewok.state.load": {
          var saved = readSavedState(rec.appId);
          return Promise.resolve(saved != null ? { ok: true, state: saved } : { ok: false });
        }
        case "ewok.lifecycle.setKeepAlive":
          return Promise.resolve({ ok: true });
        case "ewok.input.key":
        case "ewok.input.text":
          return Promise.resolve({ ok: true });
        case "ewok.subsurface.attach":
          return Promise.resolve(attachSubsurface(args));
        case "ewok.subsurface.cmd": {
          var sub = state.subs.get(args.id);
          if (sub) subCmd(sub, args.cmd);
          return Promise.resolve({ ok: true });
        }
        case "ewok.subsurface.status": {
          var s2 = state.subs.get(args.id);
          return Promise.resolve(s2 ? subStatus(s2) : { ok: false });
        }
        case "ewok.subsurface.detach":
          state.subs.delete(args.id);
          return Promise.resolve({ ok: true });
        case "ewok.term.spawn": {
          var sid = state.nextTerm++;
          var term = { sid: sid, cols: args.cols | 0 || 80, rows: args.rows | 0 || 24, line: "", closed: false };
          state.terms.set(sid, term);
          setTimeout(function () {
            if (!term.closed) {
              termData(rec, sid, "\u001b[1;32mEwokOS wasm32 NSH terminal\u001b[0m\r\nType 'help' for commands.\r\noa> ");
            }
          }, 50);
          return Promise.resolve({
            ok: true,
            sid: sid,
            pid: state.nextPid++,
            dev: "/dev/term" + sid,
            cols: term.cols,
            rows: term.rows,
          });
        }
        case "ewok.term.write":
          return Promise.resolve(handleTermWrite(rec, args));
        case "ewok.term.resize": {
          var t2 = state.terms.get(args.sid);
          if (t2) { t2.cols = args.cols | 0 || t2.cols; t2.rows = args.rows | 0 || t2.rows; }
          return Promise.resolve({ ok: true });
        }
        case "ewok.term.close": {
          var t3 = state.terms.get(args.sid);
          if (t3) { t3.closed = true; state.terms.delete(args.sid); }
          return Promise.resolve({ ok: true });
        }
        default:
          log("unhandled host call", name, args);
          return Promise.resolve(null);
      }
    }

    /* ---- startup ------------------------------------------------------ */

    function startShell() {
      state.desktopHost = document.createElement("div");
      state.desktopHost.className = "osa-nsh-desktop";
      panel.appendChild(state.desktopHost);
      ensureLayers();
      // default wallpaper until the desktop app requests one
      applyDesktopBackground({ image: "/usr/system/wallpapers/starwars.jpg", fit: "cover" });
      return spawnPlayer(state.desktopHost, "shell", "desktop", null).then(function (rec) {
        state.shell = rec;
        return runApp(rec);
      });
    }

    function observePanel() {
      if (typeof ResizeObserver !== "function" || state.resizeObserver) return;
      var lastW = 0, lastH = 0, timer = null;
      state.resizeObserver = new ResizeObserver(function () {
        var d = displayInfo();
        if (d.width === lastW && d.height === lastH) return;
        lastW = d.width;
        lastH = d.height;
        if (timer) clearTimeout(timer);
        timer = setTimeout(function () {
          broadcast("ewok.display.changed", { display: d, width: d.width, height: d.height });
        }, 80);
      });
      state.resizeObserver.observe(panel);
    }

    function start() {
      return loadConfigFiles().then(function () {
        injectStyle();
        observePanel();
        if (options.shell !== false) {
          return startShell().then(function () {
            if (options.overlay !== false) {
              state.panel.classList.add("osa-nsh-active");
            }
            return controller;
          });
        }
        ensureLayers();
        return controller;
      });
    }

    function stop() {
      if (state.stopped) return;
      state.stopped = true;
      Array.from(state.windows.keys()).forEach(function (id) {
        var w = state.windows.get(id);
        if (w) closeWindow(w);
      });
      state.players.forEach(function (rec) {
        rec.dead = true;
        try { rec.player.stop(); } catch (e) {}
      });
      state.players.clear();
      if (state.resizeObserver) {
        try { state.resizeObserver.disconnect(); } catch (e) {}
        state.resizeObserver = null;
      }
      if (state.layer) state.layer.remove();
      if (state.desktopHost) state.desktopHost.remove();
    }

    var controller = {
      openApp: openApp,
      stop: stop,
      displayInfo: displayInfo,
      hasWindow: function (app) { return Array.from(state.windows.values()).some(function (w) { return w.app === app; }); },
      state: state,
    };

    return start();
  }

  global.OsaNshDesktop = { create: create, apps: APPS };
})(typeof globalThis !== "undefined" ? globalThis : window);
