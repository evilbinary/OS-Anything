/* YUI Shell desktop logic (mquickjs, compiled by YUI's JS module). */

var Shell = {
  activeApp: "Desktop",
  activeAppId: null,
  quickPanelOpen: false,
  themeMode: "dark",
  battery: 82,
  volume: 70,
  brightness: 80,
  wifi: "YUI-5G",
  bluetooth: true,
  installedCount: 0
};

function shellActiveUser() {
  if (typeof YUI.readFile !== "function") {
    return "";
  }
  try {
    var name = YUI.readFile("/etc/active-user") || "";
    return String(name).replace(/\s+/g, "");
  } catch (e) {
    return "";
  }
}
var SHELL_CONFIG_PATH = "/users/" + shellActiveUser() + "/yui-shell-config.json";
var SHELL_THEME_DIR = "/apps/yui-shell/themes";

function loadShellConfig() {
  var cfg = { themeMode: "dark" };
  if (typeof YUI.readFile !== "function") {
    return cfg;
  }
  var raw = YUI.readFile(SHELL_CONFIG_PATH);
  if (!raw) {
    return cfg;
  }
  try {
    var parsed = JSON.parse(raw);
    if (parsed.themeMode === "dark" || parsed.themeMode === "light") {
      cfg.themeMode = parsed.themeMode;
    }
  } catch (e) {
    YUI.log("[shell] config parse error: " + e);
  }
  return cfg;
}

function saveShellConfig() {
  if (typeof YUI.writeFile !== "function") {
    return false;
  }
  return YUI.writeFile(SHELL_CONFIG_PATH, JSON.stringify({
    themeMode: Shell.themeMode
  }, null, 2));
}

function ensureShellTheme(mode) {
  mode = mode || Shell.themeMode;
  if (typeof Theme === "undefined") {
    return false;
  }
  if (Theme.isLoaded(mode)) {
    return true;
  }
  var old = ThemeManager && ThemeManager.currentTheme;
  Theme.load(SHELL_THEME_DIR + "/" + mode + ".json", mode);
  var loaded = Theme.isLoaded(mode);
  if (loaded && old && old !== mode && Theme.isLoaded(old)) {
    Theme.unload(old);
  }
  return loaded;
}

function applyShellTheme() {
  if (!ensureShellTheme(Shell.themeMode)) {
    return false;
  }
  Theme.setCurrent(Shell.themeMode);
  Theme.apply();
  return true;
}

function updateShellThemeButton() {
  YUI.setText("shell_theme_btn", "Theme: " + (Shell.themeMode === "light" ? "Light" : "Dark"));
}

function initShellThemes() {
  var cfg = loadShellConfig();
  Shell.themeMode = cfg.themeMode;
  applyShellTheme();
  updateShellThemeButton();
}

function shellThemeClick() {
  Shell.themeMode = Shell.themeMode === "dark" ? "light" : "dark";
  applyShellTheme();
  saveShellConfig();
  updateShellThemeButton();
  YUI.log("[shell] theme " + Shell.themeMode);
}

/* Dock slot layout (position of each static dock icon in the dock layer). */
var SHELL_DOCK_SLOTS = {
  dock_files: { x: 24, index: 0 },
  dock_terminal: { x: 82, index: 1 },
  dock_editor: { x: 140, index: 2 },
  dock_browser: { x: 198, index: 3 },
  dock_music: { x: 256, index: 4 },
  dock_gallery: { x: 314, index: 5 },
  dock_store: { x: 372, index: 6 },
  dock_tasks: { x: 427, index: 7 },
  dock_settings: { x: 496, index: 8 }
};

function shellOnLoad(layerId) {
  YUI.log("[yui-js] onLoad " + layerId);
  if (typeof ShellAppRegistry !== "undefined") {
    ShellAppRegistry.init();
  }
  YUI.setText("brand_app", "YUI Desktop");
  YUI.setText("tray_battery_text", Shell.battery + "%");
  initShellThemes();
  YUI.hide("quick_panel");
  YUI.hide("app_window");
  YUI.hide("dock_active_bg");
  YUI.hide("lock_screen");
  shellHideDots();
  Shell.quickPanelOpen = false;
  Shell.activeApp = "Desktop";
  Shell.activeAppId = null;
}

function shellHideDots() {
  var updates = [];
  for (var i = 0; i < 9; i++) {
    updates.push({ target: "dock_dot_" + i, change: { visible: false } });
  }
  YUI.update(updates);
}

function shellCloseQuickPanel() {
  if (Shell.quickPanelOpen) {
    YUI.hide("quick_panel");
    Shell.quickPanelOpen = false;
  }
}

/* Dock clicks launch a separate yui-app process (handled by osa_click in
 * yui-shell main.c); this JS handler only updates shell chrome state. */
function shellDockClick(layerId) {
  if (typeof ShellAppRegistry === "undefined") {
    return;
  }
  var app = ShellAppRegistry.findByDockId(layerId);
  if (!app) {
    YUI.log("[yui-js] no app for " + layerId);
    return;
  }
  Shell.activeApp = app.title;
  Shell.activeAppId = app.id;
  YUI.setText("brand_app", app.title);
  var slot = SHELL_DOCK_SLOTS[layerId];
  if (slot) {
    YUI.update([
      {
        target: "dock_active_bg",
        change: { position: [slot.x - 3, 5], visible: true }
      },
      {
        target: "dock_dot_" + slot.index,
        change: { visible: true }
      }
    ]);
  }
  YUI.log("[yui-js] dock " + layerId + " -> " + app.title);
}

function shellTrayClick(layerId) {
  Shell.quickPanelOpen = !Shell.quickPanelOpen;
  if (Shell.quickPanelOpen) {
    YUI.show("quick_panel");
    YUI.log("[yui-js] quick panel open via " + layerId);
  } else {
    YUI.hide("quick_panel");
    YUI.log("[yui-js] quick panel close via " + layerId);
  }
}

function shellMenuClick(layerId) {
  YUI.log("[yui-js] menu " + layerId);
}

function shellShowLock() {
  Shell.quickPanelOpen = false;
  YUI.hide("quick_panel");
  YUI.hide("app_window");
  YUI.setText("lock_pin", "");
  YUI.setText("lock_hint", "Enter PIN to unlock");
  YUI.show("lock_screen");
  YUI.log("[yui-js] lock screen shown");
}

function shellHideLock() {
  YUI.hide("lock_screen");
  YUI.setText("lock_hint", "");
  if (typeof YUI.focusClear === "function") {
    YUI.focusClear();
  }
  YUI.log("[yui-js] lock screen hidden");
}

function shellLockError() {
  YUI.setText("lock_hint", "Invalid PIN");
  YUI.setText("lock_pin", "");
  YUI.log("[yui-js] invalid PIN");
}
