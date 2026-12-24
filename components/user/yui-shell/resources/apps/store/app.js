var StoreState = {
  catalog: [],
  status: "Select a package to install"
};

function storeLoad() {
  YUI.log("[store] onLoad");
  storeReloadCatalog();
  storeRender();
}

function storeReloadCatalog() {
  StoreState.catalog = ShellAppRegistry.getStoreCatalog();
  }

function storeRender() {
  var installed = 0;
  for (var i = 0; i < 2; i++) {
    if (i < StoreState.catalog.length) {
      var pkg = StoreState.catalog[i];
      var app = ShellAppRegistry.findById(pkg.id);
      var isInst = ShellAppRegistry.isInstalled(pkg.id);
      if (isInst) installed++;
      YUI.update({ target: "store_pkg_" + i, change: { visible: true } });
      YUI.setText("store_pkg_" + i + "_title", pkg.title || pkg.id);
      YUI.setText("store_pkg_" + i + "_desc", pkg.description || "");
      YUI.setText("store_pkg_" + i + "_meta", pkg.meta || "local package");
      YUI.setText("store_pkg_" + i + "_icon", pkg.badge || "?");
      YUI.update({
        target: "store_pkg_" + i + "_btn",
        change: {
          text: isInst ? "Open" : "Install",
          bgColor: "#89b4fa",
          color: "#0b0c12"
        }
      });
    } else {
      YUI.update({ target: "store_pkg_" + i, change: { visible: false } });
    }
  }
  YUI.setText("store_summary", StoreState.catalog.length + " packages available · local catalog");
  YUI.setText("store_installed_label", "Installed: " + installed);
  YUI.setText("store_status", StoreState.status);
  if (typeof Shell !== "undefined" && Shell) {
    Shell.installedCount = installed;
  }
}

function storeClick(layerId) {
  if (!layerId || layerId.indexOf("store_pkg_") !== 0) return;
  var idx = layerId.charAt(10) - 0;
  if (idx < 0 || idx >= StoreState.catalog.length) return;
  var pkg = StoreState.catalog[idx];
  if (ShellAppRegistry.isInstalled(pkg.id)) {
    StoreState.status = "Opening " + pkg.title + " ...";
    YUI.log("[store] open " + pkg.id);
    storeRender();
    if (typeof shellOpenApp === "function") {
      shellOpenApp(pkg.id, true);
    }
    return;
  }
  var app = ShellAppRegistry.installPackage(pkg.source, pkg.id);
  if (app) {
    StoreState.status = pkg.title + " installed · package registered";
    YUI.log("[store] installed " + pkg.id + " (" + app.layerId + ")");
  } else {
    StoreState.status = "Install failed: " + pkg.id;
    YUI.log("[store] install failed " + pkg.id);
  }
  storeRender();
}
