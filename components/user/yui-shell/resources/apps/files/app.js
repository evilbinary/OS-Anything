/* Files app — macOS Finder inspired layout and style. */

var FILES_NAV = {
  assets: "/apps/yui-shell/assets",
  apps: "/apps/yui-shell/apps",
  shell: "/apps/yui-shell",
  root: "/"
};

var FILES_NAV_KEYS = ["assets", "apps", "shell", "root"];
var FILES_ROW_COUNT = 10;

var FILES_ACCENT = "#0A84FF";

var FILES_FALLBACK = {
  assets: [
    { name: "gallery", isDir: true },
    { name: "music_cover_1.png", isDir: false },
    { name: "music_cover_2.png", isDir: false },
    { name: "music_cover_3.png", isDir: false },
    { name: "Roboto-Bold.ttf", isDir: false },
    { name: "Roboto-Regular.ttf", isDir: false },
    { name: "dock_browser.png", isDir: false },
    { name: "dock_editor.png", isDir: false },
    { name: "dock_files.png", isDir: false },
    { name: "dock_gallery.png", isDir: false },
    { name: "dock_music.png", isDir: false },
    { name: "dock_settings.png", isDir: false },
    { name: "dock_store.png", isDir: false },
    { name: "dock_tasks.png", isDir: false },
    { name: "dock_terminal.png", isDir: false },
    { name: "tray_battery.png", isDir: false },
    { name: "tray_bluetooth.png", isDir: false },
    { name: "tray_volume.png", isDir: false },
    { name: "tray_wifi.png", isDir: false },
    { name: "wallpaper.jpg", isDir: false },
    { name: "yui-logo.png", isDir: false }
  ],
  apps: [
    { name: "browser", isDir: true },
    { name: "editor", isDir: true },
    { name: "files", isDir: true },
    { name: "gallery", isDir: true },
    { name: "music", isDir: true },
    { name: "settings", isDir: true },
    { name: "store", isDir: true },
    { name: "tasks", isDir: true },
    { name: "terminal", isDir: true }
  ],
  shell: [
    { name: "apps", isDir: true },
    { name: "assets", isDir: true },
    { name: "store", isDir: true },
    { name: "mocha.json", isDir: false },
    { name: "registry.js", isDir: false },
    { name: "shell.js", isDir: false },
    { name: "ui.json", isDir: false }
  ],
  root: [
    { name: "apps", isDir: true },
    { name: "bin", isDir: true },
    { name: "ext2", isDir: true }
  ]
};

var FilesState = {
  nav: "assets",
  path: "/apps/yui-shell/assets",
  entries: [],
  visible: [],
  selected: -1,
  query: "",
  history: [],
  historyIndex: -1,
  sizeCache: {}
};

function filesLoad() {
  YUI.log("[files] onLoad");
  FilesState.query = "";
  FilesState.history = [];
  FilesState.historyIndex = -1;
  FilesState.sizeCache = {};
  YUI.setText("files_search", "");
  filesNavigate("assets");
}

function filesJoin(base, name) {
  if (base === "/" || !base) {
    return "/" + name;
  }
  return base + "/" + name;
}

function filesParent(path) {
  if (!path || path === "/") {
    return "/";
  }
  var i = path.lastIndexOf("/");
  if (i <= 0) {
    return "/";
  }
  return path.substring(0, i);
}

function filesTrim(s) {
  if (!s) {
    return "";
  }
  var a = 0;
  var b = s.length;
  while (a < b && (s.charAt(a) === " " || s.charAt(a) === "\t")) {
    a++;
  }
  while (b > a && (s.charAt(b - 1) === " " || s.charAt(b - 1) === "\t")) {
    b--;
  }
  return s.substring(a, b);
}

function filesEndsWith(s, suffix) {
  return s.length >= suffix.length &&
         s.substring(s.length - suffix.length) === suffix;
}

function filesSort(list) {
  for (var i = 0; i < list.length; i++) {
    for (var j = i + 1; j < list.length; j++) {
      var swap = false;
      var a = list[i];
      var b = list[j];
      if (!!a.isDir !== !!b.isDir) {
        if (b.isDir) {
          swap = true;
        }
      } else {
        var an = String(a.name).toLowerCase();
        var bn = String(b.name).toLowerCase();
        if (an > bn) {
          swap = true;
        }
      }
      if (swap) {
        list[i] = list[j];
        list[j] = a;
      }
    }
  }
  return list;
}

function filesKind(name, isDir) {
  if (isDir) {
    return { label: "Folder", letter: "F", color: "#FF9F0A", token: "folder" };
  }
  var s = String(name).toLowerCase();
  if (filesEndsWith(s, ".json")) {
    return { label: "JSON", letter: "J", color: "#64D2FF", token: "json" };
  }
  if (filesEndsWith(s, ".js")) {
    return { label: "Script", letter: "S", color: "#30D158", token: "script" };
  }
  if (filesEndsWith(s, ".md") || filesEndsWith(s, ".txt")) {
    return { label: "Text", letter: "T", color: "#FFD60A", token: "text" };
  }
  if (filesEndsWith(s, ".png") || filesEndsWith(s, ".jpg") ||
      filesEndsWith(s, ".jpeg") || filesEndsWith(s, ".gif")) {
    return { label: "Image", letter: "I", color: "#BF5AF2", token: "image" };
  }
  if (filesEndsWith(s, ".ttf") || filesEndsWith(s, ".otf")) {
    return { label: "Font", letter: "A", color: "#FF375F", token: "font" };
  }
  return { label: "File", letter: "F", color: "#8E8E93", token: "file" };
}

function filesIsText(name) {
  var s = String(name).toLowerCase();
  return filesEndsWith(s, ".json") || filesEndsWith(s, ".js") ||
         filesEndsWith(s, ".md") || filesEndsWith(s, ".txt") ||
         filesEndsWith(s, ".c") || filesEndsWith(s, ".h") ||
         filesEndsWith(s, ".css") || filesEndsWith(s, ".html");
}

function filesFormatSize(bytes) {
  if (bytes < 1024) {
    return bytes + " B";
  }
  return (Math.round(bytes / 102.4) / 10) + " KB";
}

function filesSizeText(e, full) {
  if (e.isDir || !filesIsText(e.name)) {
    return "—";
  }
  if (typeof FilesState.sizeCache[full] === "number") {
    return filesFormatSize(FilesState.sizeCache[full]);
  }
  var raw = YUI.readFile(full);
  if (raw === null || typeof raw === "undefined") {
    return "—";
  }
  var len = String(raw).length;
  FilesState.sizeCache[full] = len;
  return filesFormatSize(len);
}

function filesNavKeyForPath(path) {
  for (var i = 0; i < FILES_NAV_KEYS.length; i++) {
    var k = FILES_NAV_KEYS[i];
    if (FILES_NAV[k] === path) {
      return k;
    }
  }
  return "";
}

function filesPathBarText(path) {
  if (!path || path === "/") {
    return "/";
  }
  var parts = path.split("/");
  var out = "";
  for (var i = 0; i < parts.length; i++) {
    if (!parts[i]) {
      continue;
    }
    out += (out ? " > " : "/ > ") + parts[i];
  }
  return out || "/";
}

function filesHistoryPush(path) {
  if (FilesState.historyIndex >= 0 &&
      FilesState.history[FilesState.historyIndex] === path) {
    return;
  }
  FilesState.history = FilesState.history.slice(0, FilesState.historyIndex + 1);
  FilesState.history.push(path);
  FilesState.historyIndex = FilesState.history.length - 1;
}

function filesSetPath(path, navKey, pushHistory) {
  FilesState.path = path || "/";
  FilesState.nav = navKey || "";
  FilesState.selected = -1;
  FilesState.query = "";
  if (pushHistory) {
    filesHistoryPush(FilesState.path);
  }
  YUI.setText("files_search", "");
  filesRefresh();
}

function filesNavigate(navKey) {
  var path = FILES_NAV[navKey];
  if (!path) {
    return;
  }
  filesSetPath(path, navKey, true);
}

function filesNavigatePath(path) {
  var p = path || "/";
  filesSetPath(p, filesNavKeyForPath(p), true);
}

function filesBackClick() {
  if (FilesState.historyIndex <= 0) {
    return;
  }
  FilesState.historyIndex--;
  var path = FilesState.history[FilesState.historyIndex];
  filesSetPath(path, filesNavKeyForPath(path), false);
  YUI.log("[files] back " + path);
}

function filesFwdClick() {
  if (FilesState.historyIndex < 0 ||
      FilesState.historyIndex >= FilesState.history.length - 1) {
    return;
  }
  FilesState.historyIndex++;
  var path = FilesState.history[FilesState.historyIndex];
  filesSetPath(path, filesNavKeyForPath(path), false);
  YUI.log("[files] forward " + path);
}

function filesResetPreview(text) {
  YUI.update([
    { target: "files_preview_icon_tile", change: { variant: "preview-icon" } },
    { target: "files_preview_icon", change: { text: "?" } },
    { target: "files_preview_name", change: { text: "Select a file" } },
    { target: "files_preview_kind", change: { text: "—" } },
    { target: "files_preview_size", change: { text: "Size: —" } },
    { target: "files_preview_path", change: { text: "Path: —" } },
    { target: "files_preview_excerpt", change: { text: text || "Choose a file from the list to inspect its content." } }
  ]);
}

function filesRowVariant(i) {
  if (i === FilesState.selected) {
    return "file-row file-row-sel";
  }
  if (i % 2 === 0) {
    return "file-row file-row-alt";
  }
  return "file-row";
}

function filesCellVariant(base, i) {
  return base + (i === FilesState.selected ? " file-row-sel" : "");
}

function filesUpdateNav() {
  var updates = [];
  for (var i = 0; i < FILES_NAV_KEYS.length; i++) {
    var k = FILES_NAV_KEYS[i];
    var active = k === FilesState.nav;
    var suffix = active ? " nav-on" : "";
    updates.push({
      target: "files_nav_" + k,
      change: { variant: "nav-row" + suffix }
    });
    updates.push({
      target: "files_nav_" + k + "_label",
      change: { variant: "nav-label" + suffix }
    });
  }
  YUI.update(updates);
}

function filesUpdateRows() {
  var updates = [];
  var vis = FilesState.visible;
  var total = FilesState.entries.length;
  var query = FilesState.query;
  var countText = total + (total === 1 ? " item" : " items");
  if (query) {
    countText = vis.length + " of " + total + (total === 1 ? " item" : " items");
  } else if (total > FILES_ROW_COUNT) {
    countText += " · showing " + FILES_ROW_COUNT;
  }
  updates.push({ target: "files_path_title", change: { text: FilesState.path } });
  updates.push({ target: "files_count_label", change: { text: countText } });
  updates.push({
    target: "files_pathbar_text",
    change: { text: filesPathBarText(FilesState.path) }
  });
  for (var r = 0; r < FILES_ROW_COUNT; r++) {
    var rowId = "files_row_" + r;
    if (r < vis.length) {
      var e = vis[r];
      var k = filesKind(e.name, e.isDir);
      var full = filesJoin(FilesState.path, e.name);
      updates.push({
        target: rowId,
        change: { visible: true, variant: filesRowVariant(r) }
      });
      updates.push({
        target: rowId + "_tile",
        change: { variant: "file-tile tile-" + k.token }
      });
      updates.push({ target: rowId + "_icon", change: { text: k.letter } });
      updates.push({
        target: rowId + "_name",
        change: { text: e.name, variant: filesCellVariant("file-cell file-name", r) }
      });
      updates.push({
        target: rowId + "_type",
        change: { text: k.label, variant: filesCellVariant("file-cell file-type", r) }
      });
      updates.push({
        target: rowId + "_size",
        change: {
          text: filesSizeText(e, full),
          variant: filesCellVariant("file-cell file-size", r)
        }
      });
      updates.push({
        target: rowId + "_arrow",
        change: {
          text: e.isDir ? ">" : "",
          variant: filesCellVariant("file-cell file-arrow", r)
        }
      });
    } else {
      updates.push({ target: rowId, change: { visible: false } });
    }
  }
  var emptyText = query ? "No items match your search." :
                  (total === 0 ? "Folder is empty." : "");
  updates.push({
    target: "files_empty_label",
    change: { visible: vis.length === 0, text: emptyText || "Folder is empty." }
  });
  YUI.update(updates);
}

function filesApplyFilter(resetSelection) {
  if (resetSelection) {
    FilesState.selected = -1;
  }
  var q = FilesState.query;
  var vis = [];
  for (var i = 0; i < FilesState.entries.length; i++) {
    var e = FilesState.entries[i];
    if (!q) {
      vis.push(e);
      continue;
    }
    var k = filesKind(e.name, e.isDir);
    if (String(e.name).toLowerCase().indexOf(q) >= 0 ||
        k.label.toLowerCase().indexOf(q) >= 0) {
      vis.push(e);
    }
  }
  FilesState.visible = vis;
  filesUpdateRows();
}

function filesRefresh() {
  var raw = YUI.listDir(FilesState.path);
  var entries = [];
  if (raw && raw.length) {
    for (var i = 0; i < raw.length; i++) {
      entries.push({ name: String(raw[i].name), isDir: !!raw[i].isDir });
    }
  } else if (FILES_FALLBACK[FilesState.nav]) {
    entries = FILES_FALLBACK[FilesState.nav].slice();
  }
  entries = filesSort(entries);
  FilesState.entries = entries;
  FilesState.selected = -1;
  filesUpdateNav();
  filesApplyFilter(true);
  filesResetPreview("Choose a file from the list to inspect its content.");
  YUI.log("[files] " + FilesState.path + " items=" + entries.length);
}

function filesSelectRow(index) {
  if (index < 0 || index >= FilesState.visible.length) {
    return;
  }
  FilesState.selected = index;
  var e = FilesState.visible[index];
  var full = filesJoin(FilesState.path, e.name);
  var k = filesKind(e.name, e.isDir);
  var updates = [
    { target: "files_preview_icon_tile", change: { variant: "preview-icon preview-" + k.token } },
    { target: "files_preview_icon", change: { text: k.letter } },
    { target: "files_preview_name", change: { text: e.name } },
    { target: "files_preview_kind", change: { text: k.label } },
    { target: "files_preview_path", change: { text: "Path: " + full } }
  ];
  var excerpt = "";
  if (e.isDir) {
    updates.push({ target: "files_preview_size", change: { text: "Size: —" } });
    excerpt = "Folder — click the row to open it.";
  } else if (filesIsText(e.name)) {
    var raw = YUI.readFile(full);
    if (raw === null || typeof raw === "undefined") {
      updates.push({ target: "files_preview_size", change: { text: "Size: —" } });
      excerpt = "Cannot read file.";
    } else {
      var text = String(raw);
      FilesState.sizeCache[full] = text.length;
      updates.push({
        target: "files_preview_size",
        change: { text: "Size: " + filesFormatSize(text.length) }
      });
      excerpt = text.substring(0, 240);
    }
  } else {
    updates.push({ target: "files_preview_size", change: { text: "Size: —" } });
    excerpt = "Binary asset — no text preview.";
  }
  updates.push({ target: "files_preview_excerpt", change: { text: excerpt } });
  YUI.update(updates);
  filesUpdateRows();
  YUI.log("[files] select " + e.name);
}

function filesRowClick(layerId) {
  if (!layerId || layerId.indexOf("files_row_") !== 0) {
    return;
  }
  var ch = layerId.charAt(10);
  if (ch < "0" || ch > "9") {
    return;
  }
  var index = ch - "0";
  if (index >= FilesState.visible.length) {
    return;
  }
  var e = FilesState.visible[index];
  if (e.isDir) {
    filesNavigatePath(filesJoin(FilesState.path, e.name));
  } else {
    filesSelectRow(index);
  }
}

function filesNavClick(layerId) {
  if (!layerId) {
    return;
  }
  for (var i = 0; i < FILES_NAV_KEYS.length; i++) {
    var k = FILES_NAV_KEYS[i];
    if (layerId.indexOf("files_nav_" + k) === 0) {
      filesNavigate(k);
      return;
    }
  }
}

function filesUpClick() {
  filesNavigatePath(filesParent(FilesState.path));
}

function filesRefreshClick() {
  filesRefresh();
}

function filesSearchChange() {
  var raw = YUI.getText("files_search");
  FilesState.query = filesTrim(String(raw || "")).toLowerCase();
  FilesState.selected = -1;
  filesApplyFilter(true);
  filesResetPreview("Choose a file from the list to inspect its content.");
  YUI.log("[files] search=" + FilesState.query);
}

function filesReadClick() {
  if (FilesState.selected >= 0) {
    filesSelectRow(FilesState.selected);
  } else {
    filesResetPreview("Select a file first, then press Read.");
  }
}

function filesClearClick() {
  FilesState.selected = -1;
  filesUpdateRows();
  filesResetPreview("Choose a file from the list to inspect its content.");
  YUI.log("[files] clear selection");
}
