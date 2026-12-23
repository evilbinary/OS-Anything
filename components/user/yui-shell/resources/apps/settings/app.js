/* Settings app: system preferences driven by JSON updates. */

var SETTINGS_DEFAULTS = {
  volume: 70,
  brightness: 80,
  wifiOn: true,
  btOn: true,
  battery: 82
};

var Settings = {
  volume: 70,
  brightness: 80,
  wifiOn: true,
  btOn: true,
  battery: 82,
  aboutOpen: false
};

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
  YUI.log("[settings] onLoad");
  settingsRender();
}

function settingsOnOffStyle(on) {
  return {
    bgColor: on ? "#89b4fa" : "#FFFFFF14",
    color: on ? "#0b0c13" : "#b6c0d0"
  };
}

function settingsRender() {
  var volW = Math.round(180 * Settings.volume / 100);
  var brightW = Math.round(180 * Settings.brightness / 100);
  var battW = Math.round(292 * Settings.battery / 100);
  var wifiStyle = settingsOnOffStyle(Settings.wifiOn);
  var btStyle = settingsOnOffStyle(Settings.btOn);
  var updates = [
    { target: "settings_battery_value", change: { text: Settings.battery + "%" } },
    { target: "settings_battery_fill", change: { size: [battW, 6] } },
    { target: "settings_wifi_btn", change: { text: Settings.wifiOn ? "ON" : "OFF", bgColor: wifiStyle.bgColor, color: wifiStyle.color } },
    { target: "settings_wifi_state", change: { text: Settings.wifiOn ? (Shell.wifi || "YUI-5G") + " · Connected" : "Off" } },
    { target: "settings_bt_btn", change: { text: Settings.btOn ? "ON" : "OFF", bgColor: btStyle.bgColor, color: btStyle.color } },
    { target: "settings_bt_state", change: { text: Settings.btOn ? "On · 2 devices" : "Off" } },
    { target: "settings_vol_value", change: { text: Settings.volume + "%" } },
    { target: "settings_vol_fill", change: { size: [volW, 6] } },
    { target: "settings_bright_value", change: { text: Settings.brightness + "%" } },
    { target: "settings_bright_fill", change: { size: [brightW, 6] } },
    { target: "quick_value_wifi", change: { text: Settings.wifiOn ? (Shell.wifi || "YUI-5G") : "Off" } },
    { target: "quick_value_volume", change: { text: Settings.volume + "%" } },
    { target: "quick_value_bluetooth", change: { text: Settings.btOn ? "On" : "Off" } }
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
  } else {
    return;
  }
  if (layerId !== "settings_reset_btn") {
    YUI.setText("settings_status", "All changes apply instantly");
  }
  settingsPushShell();
  settingsRender();
}
