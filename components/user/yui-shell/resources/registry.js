/*
 * YUI Shell App Registry — scans /apps/yui-shell/apps for app.json metadata
 * and reads the local App Store catalog.  Ported from watch-os registry idea.
 */

var ShellAppRegistry = {
  root: "/apps/yui-shell",
  appsRoot: "/apps/yui-shell/apps",
  storeCatalog: "/apps/yui-shell/store/catalog.json",
  apps: [],
  byId: {},
  dockById: {},
  installedApps: [],

  init: function() {
    this.apps = [];
    this.byId = {};
    this.dockById = {};
    var scanned = this._scanRoot(this.appsRoot, false);
    for (var i = 0; i < this.installedApps.length; i++) {
      this._register(this.installedApps[i]);
    }
    var dockCount = this.getDockApps().length;
    YUI.log("ShellAppRegistry: " + this.apps.length + " apps registered (" +
            scanned + " scanned, " + this.installedApps.length +
            " installed, " + dockCount + " dock)");
    return this.apps;
  },

  _readFile: function(path) {
    try {
      return YUI.readFile(path);
    } catch (e) {
      return null;
    }
  },

  _loadMeta: function(dirPath, isInstalled) {
    var jsonPath = dirPath + "/app.json";
    var raw = this._readFile(jsonPath);
    if (!raw) {
      return null;
    }
    var page;
    try {
      page = JSON.parse(raw);
    } catch (e) {
      YUI.log("ShellAppRegistry: bad json " + jsonPath);
      return null;
    }
    var sa = page.shellApp || {};
    if (!sa.id) {
      return null;
    }
    var title = sa.title || page.title || sa.id;
    return {
      id: sa.id,
      layerId: page.id || (sa.id + "_app"),
      title: title,
      subtitle: sa.subtitle || "",
      badge: sa.badge || title.charAt(0),
      color: sa.color || "#89b4fa",
      dock: sa.dock === true,
      dockId: sa.dockId || "",
      order: (sa.order !== null && typeof sa.order !== "undefined") ? sa.order : 100,
      json: jsonPath,
      source: dirPath,
      installed: !!isInstalled
    };
  },

  _register: function(app) {
    if (!app) {
      return false;
    }
    var replaced = false;
    for (var i = 0; i < this.apps.length; i++) {
      if (this.apps[i].id === app.id) {
        this.apps[i] = app;
        replaced = true;
        break;
      }
    }
    if (!replaced) {
      this.apps.push(app);
    }
    this.byId[app.id] = app;
    if (app.dock && app.dockId) {
      this.dockById[app.dockId] = app;
    }
    return true;
  },

  _scanRoot: function(root, isInstalled) {
    var entries = null;
    try {
      entries = YUI.listDir(root);
    } catch (e) {
      entries = null;
    }
    var dirNames = [];
    if (entries && entries.length) {
      for (var i = 0; i < entries.length; i++) {
        if (entries[i] && entries[i].isDir) {
          var n = String(entries[i].name);
          if (n.charAt(0) !== ".") {
            dirNames.push(n);
          }
        }
      }
    } else {
      dirNames = ["files", "terminal", "editor", "browser", "music",
                  "gallery", "store", "settings", "tasks"];
    }
    var count = 0;
    for (var j = 0; j < dirNames.length; j++) {
      var meta = this._loadMeta(root + "/" + dirNames[j], isInstalled);
      if (meta && this._register(meta)) {
        count++;
      }
    }
    return count;
  },

  getAll: function() {
    return this.apps;
  },

  findById: function(id) {
    return this.byId[id] || null;
  },

  findByDockId: function(dockId) {
    return this.dockById[dockId] || null;
  },

  getDockApps: function() {
    var list = [];
    for (var i = 0; i < this.apps.length; i++) {
      if (this.apps[i].dock) {
        list.push(this.apps[i]);
      }
    }
    for (var a = 0; a < list.length; a++) {
      for (var b = a + 1; b < list.length; b++) {
        if ((list[a].order || 100) > (list[b].order || 100)) {
          var t = list[a];
          list[a] = list[b];
          list[b] = t;
        }
      }
    }
    return list;
  },

  getStoreCatalog: function() {
    var raw = this._readFile(this.storeCatalog);
    if (!raw) {
      return [];
    }
    try {
      var data = JSON.parse(raw);
      return data.packages || [];
    } catch (e) {
      YUI.log("ShellAppRegistry: bad store catalog");
      return [];
    }
  },

  installPackage: function(sourceRoot, appId) {
    var meta = this._loadMeta(sourceRoot, true);
    if (!meta) {
      YUI.log("ShellAppRegistry: invalid package " + sourceRoot);
      return null;
    }
    meta.id = appId || meta.id;
    meta.installed = true;
    var existing = false;
    for (var i = 0; i < this.installedApps.length; i++) {
      if (this.installedApps[i].id === meta.id) {
        this.installedApps[i] = meta;
        existing = true;
        break;
      }
    }
    if (!existing) {
      this.installedApps.push(meta);
    }
    this._register(meta);
    YUI.log("ShellAppRegistry: installed " + meta.id + " from " + sourceRoot);
    return meta;
  },

  isInstalled: function(appId) {
    var app = this.findById(appId);
    return !!(app && app.installed);
  }
};
