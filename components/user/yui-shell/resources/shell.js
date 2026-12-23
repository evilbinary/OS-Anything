/* YUI Shell desktop logic (mquickjs, compiled by YUI's JS module). */

var Shell = {
  activeApp: "Desktop",
  battery: 82,
  volume: 70,
  wifi: "YUI-5G",
  quickPanelOpen: false
};

var SHELL_APPS = {
  dock_files: "Files",
  dock_terminal: "Terminal",
  dock_editor: "Editor",
  dock_browser: "Browser",
  dock_music: "Music",
  dock_gallery: "Gallery",
  dock_settings: "Settings"
};

function shellOnLoad(layerId) {
  YUI.log("[yui-js] onLoad " + layerId);
  YUI.setText("brand_app", "YUI Desktop");
  YUI.setText("tray_battery_text", Shell.battery + "%");
  YUI.hide("quick_panel");
  Shell.quickPanelOpen = false;
}

function shellDockClick(layerId) {
  var name = SHELL_APPS[layerId];
  if (!name) {
    return;
  }
  Shell.activeApp = name;
  YUI.setText("brand_app", name);
  YUI.log("[yui-js] dock " + layerId + " -> " + name);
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
