/* YUI Shell desktop logic (mquickjs, compiled by YUI's JS module). */

var Shell = {
  activeApp: "Desktop",
  activeAppId: null,
  quickPanelOpen: false,
  battery: 82,
  volume: 70,
  brightness: 80,
  wifi: "YUI-5G",
  bluetooth: true,
  installedCount: 0
};

/* Dock slot layout (position of each static dock icon in the dock layer). */
var SHELL_DOCK_SLOTS = {
  dock_files: { x: 24, index: 0 },
  dock_terminal: { x: 82, index: 1 },
  dock_editor: { x: 140, index: 2 },
  dock_browser: { x: 198, index: 3 },
  dock_music: { x: 256, index: 4 },
  dock_gallery: { x: 314, index: 5 },
  dock_store: { x: 372, index: 6 },
  dock_settings: { x: 441, index: 7 }
};

function shellOnLoad(layerId) {
  YUI.log("[yui-js] onLoad " + layerId);
  if (typeof ShellAppRegistry !== "undefined") {
    ShellAppRegistry.init();
  }
  YUI.setText("brand_app", "YUI Desktop");
  YUI.setText("tray_battery_text", Shell.battery + "%");
  YUI.hide("quick_panel");
  YUI.hide("app_window");
  YUI.hide("dock_active_bg");
  shellHideDots();
  Shell.quickPanelOpen = false;
  Shell.activeApp = "Desktop";
  Shell.activeAppId = null;
}

function shellHideDots() {
  var updates = [];
  for (var i = 0; i < 8; i++) {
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

function shellOpenApp(appId, keepOld) {
  if (typeof ShellAppRegistry === "undefined") {
    return;
  }
  var app = ShellAppRegistry.findById(appId);
  if (!app) {
    YUI.log("[yui-js] unknown app " + appId);
    return;
  }
  var raw = YUI.readFile(app.json);
  if (!raw) {
    YUI.log("[yui-js] app json missing " + app.json);
    return;
  }
  shellCloseQuickPanel();
  if (keepOld && Shell.activeAppId) {
    var oldApp = ShellAppRegistry.findById(Shell.activeAppId);
    if (oldApp) {
      YUI.hide(oldApp.layerId);
    }
  }
  Shell.activeApp = app.title;
  Shell.activeAppId = app.id;
  YUI.setText("brand_app", app.title);
  YUI.setText("win_title", app.title);
  YUI.setText("win_subtitle", app.subtitle);

  var badgeUpdate = {
    target: "win_badge",
    change: { bgColor: app.color }
  };
  var badgeTextUpdate = {
    target: "win_badge_text",
    change: { text: app.badge }
  };
  var updates = [badgeUpdate, badgeTextUpdate];
  var slot = SHELL_DOCK_SLOTS[app.dockId || ""];
  if (slot) {
    updates.push({
      target: "dock_active_bg",
      change: { position: [slot.x - 3, 5], visible: true }
    });
  } else {
    updates.push({
      target: "dock_active_bg",
      change: { visible: false }
    });
  }
  YUI.update(updates);
  shellHideDots();
  if (slot) {
    YUI.update({ target: "dock_dot_" + slot.index, change: { visible: true } });
  }

  YUI.show("app_window");
  YUI.show("app_outlet");
  YUI.renderFromJson("app_outlet", raw, keepOld ? true : false, app.json);
  YUI.show(app.layerId);
}

function shellDockClick(layerId) {
  if (typeof ShellAppRegistry === "undefined") {
    return;
  }
  var app = ShellAppRegistry.findByDockId(layerId);
  if (!app) {
    YUI.log("[yui-js] no app for " + layerId);
    return;
  }
  if (Shell.activeAppId === app.id) {
    shellCloseApp();
    return;
  }
  shellOpenApp(app.id);
  YUI.log("[yui-js] dock " + layerId + " -> " + app.title);
}

function shellCloseApp() {
  var id = Shell.activeAppId;
  if (!id) {
    return;
  }
  YUI.update({ target: "app_outlet", change: { children: null } });
  YUI.hide("app_window");
  YUI.hide("dock_active_bg");
  shellHideDots();
  Shell.activeApp = "Desktop";
  Shell.activeAppId = null;
  YUI.setText("brand_app", "YUI Desktop");
  YUI.log("[yui-js] close app " + id);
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
