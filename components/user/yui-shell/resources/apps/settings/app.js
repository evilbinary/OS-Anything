/* Settings app: system preferences driven by JSON updates. */

var SETTINGS_DEFAULTS = {
  volume: 70,
  brightness: 80,
  wifiOn: true,
  btOn: true,
  battery: 82
};

var Settings = {
  themeMode: "dark",
  volume: 70,
  brightness: 80,
  wifiOn: true,
  btOn: true,
  battery: 82,
  aboutOpen: false
};

var SETTINGS_THEME_DIR = "/apps/yui-shell/themes";
function settingsActiveUser() {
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
var SETTINGS_CONFIG_PATH = "/users/" + settingsActiveUser() + "/yui-shell-config.json";

function settingsLoadThemeMode() {
  if (typeof YUI.readFile !== "function") {
    return "dark";
  }
  var raw = YUI.readFile(SETTINGS_CONFIG_PATH);
  if (!raw) {
    return "dark";
  }
  try {
    var cfg = JSON.parse(raw);
    if (cfg.themeMode === "light" || cfg.themeMode === "dark") {
      return cfg.themeMode;
    }
  } catch (e) {
    YUI.log("[settings] config parse error: " + e);
  }
  return "dark";
}

function settingsInitTheme() {
  Settings.themeMode = settingsLoadThemeMode();
  if (typeof Theme === "undefined") {
    return;
  }
  if (!Theme.isLoaded(Settings.themeMode)) {
    Theme.load(SETTINGS_THEME_DIR + "/" + Settings.themeMode + ".json",
               Settings.themeMode);
  }
  Theme.setCurrent(Settings.themeMode);
}

function settingsToggleTheme() {
  var next = Settings.themeMode === "dark" ? "light" : "dark";
  if (typeof Theme !== "undefined") {
    if (!Theme.isLoaded(next)) {
      Theme.load(SETTINGS_THEME_DIR + "/" + next + ".json", next);
    }
    Theme.setCurrent(next);
    Theme.apply();
  }
  Settings.themeMode = next;
  YUI.log("[settings] theme " + Settings.themeMode);
}

function settingsSyncFromShell() {
  if (typeof Shell === "undefined" || !Shell) {
    return;
  }
  if (typeof Shell.volume === "number") Settings.volume = Shell.volume;
  if (typeof Shell.brightness === "number") Settings.brightness = Shell.brightness;
  if (typeof Shell.battery === "number") Settings.battery = Shell.battery;
  Settings.wifiOn = !!Shell.wifi;
  Settings.btOn = !!Shell.bluetooth;
}

function settingsLoad() {
  settingsSyncFromShell();
  Settings.aboutOpen = false;
  settingsInitTheme();
  YUI.log("[settings] onLoad");
  settingsRender();
}

function settingsRender() {
  var volW = Math.round(180 * Settings.volume / 100);
  var brightW = Math.round(180 * Settings.brightness / 100);
  var battW = Math.round(292 * Settings.battery / 100);
  var updates = [
    { target: "settings_battery_value", change: { text: Settings.battery + "%" } },
    { target: "settings_battery_fill", change: { size: [battW, 6] } },
    { target: "settings_wifi_btn", change: {
        text: Settings.wifiOn ? "ON" : "OFF",
        variant: "toggle-btn" + (Settings.wifiOn ? " toggle-on" : "") } },
    { target: "settings_wifi_state", change: { text: Settings.wifiOn ? "YUI-5G" + " · Connected" : "Off" } },
    { target: "settings_bt_btn", change: {
        text: Settings.btOn ? "ON" : "OFF",
        variant: "toggle-btn" + (Settings.btOn ? " toggle-on" : "") } },
    { target: "settings_bt_state", change: { text: Settings.btOn ? "On · 2 devices" : "Off" } },
    { target: "settings_vol_value", change: { text: Settings.volume + "%" } },
    { target: "settings_vol_fill", change: { size: [volW, 6] } },
    { target: "settings_bright_value", change: { text: Settings.brightness + "%" } },
    { target: "settings_bright_fill", change: { size: [brightW, 6] } },
    { target: "settings_theme_btn", change: {
        text: "Theme: " + (Settings.themeMode === "light" ? "Light" : "Dark") } }
  ];
  YUI.update(updates);
}

function settingsPushShell() {
  if (typeof Shell === "undefined" || !Shell) {
    return;
  }
  Shell.volume = Settings.volume;
  Shell.brightness = Settings.brightness;
  Shell.wifi = Settings.wifiOn ? "YUI-5G" : "";
  Shell.bluetooth = Settings.btOn;
}

function settingsClick(layerId) {
  if (layerId === "settings_wifi_btn") {
    Settings.wifiOn = !Settings.wifiOn;
    YUI.log("[settings] wifi " + (Settings.wifiOn ? "on" : "off"));
  } else if (layerId === "settings_bt_btn") {
    Settings.btOn = !Settings.btOn;
    YUI.log("[settings] bluetooth " + (Settings.btOn ? "on" : "off"));
  } else if (layerId === "settings_vol_down") {
    Settings.volume = Math.max(0, Settings.volume - 10);
  } else if (layerId === "settings_vol_up") {
    Settings.volume = Math.min(100, Settings.volume + 10);
  } else if (layerId === "settings_bright_down") {
    Settings.brightness = Math.max(10, Settings.brightness - 10);
  } else if (layerId === "settings_bright_up") {
    Settings.brightness = Math.min(100, Settings.brightness + 10);
  } else if (layerId === "settings_reset_btn") {
    Settings.volume = SETTINGS_DEFAULTS.volume;
    Settings.brightness = SETTINGS_DEFAULTS.brightness;
    Settings.wifiOn = SETTINGS_DEFAULTS.wifiOn;
    Settings.btOn = SETTINGS_DEFAULTS.btOn;
    Settings.aboutOpen = false;
    YUI.setText("settings_status", "Defaults restored");
    YUI.log("[settings] reset defaults");
  } else if (layerId === "settings_about_btn") {
    Settings.aboutOpen = !Settings.aboutOpen;
    YUI.setText("settings_status", Settings.aboutOpen
      ? "YUI Shell 0.1.0 · JSON UI + mquickjs JS · EL0"
      : "All changes apply instantly");
    return;
  } else if (layerId === "settings_theme_btn") {
    settingsToggleTheme();
    settingsRender();
    YUI.setText("settings_status", "Theme: " + (Settings.themeMode === "light" ? "Light" : "Dark"));
    return;
  } else {
    return;
  }
  if (layerId !== "settings_reset_btn") {
    YUI.setText("settings_status", "All changes apply instantly");
  }
  settingsPushShell();
  settingsRender();
}
