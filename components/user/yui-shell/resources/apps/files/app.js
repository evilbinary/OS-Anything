var FILES_NAV = {
  assets: "/apps/yui-shell/assets",
  apps: "/apps/yui-shell/apps",
  shell: "/apps/yui-shell",
  root: "/"
};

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
  selected: -1
};

function filesLoad() {
  YUI.log("[files] onLoad");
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

function filesBaseName(path) {
  var i = path.lastIndexOf("/");
  return i >= 0 ? path.substring(i + 1) : path;
}

function filesEndsWith(s, suffix) {
  return s.length >= suffix.length && s.substring(s.length - suffix.length) === suffix;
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
    return { label: "Folder", letter: "D", color: "#f9e2af" };
  }
  var s = String(name).toLowerCase();
  if (filesEndsWith(s, ".json")) {
    return { label: "JSON", letter: "J", color: "#89b4fa" };
  }
  if (filesEndsWith(s, ".js")) {
    return { label: "Script", letter: "S", color: "#a6e3a1" };
  }
  if (filesEndsWith(s, ".md") || filesEndsWith(s, ".txt")) {
    return { label: "Text", letter: "M", color: "#fab387" };
  }
  if (filesEndsWith(s, ".png") || filesEndsWith(s, ".jpg") ||
      filesEndsWith(s, ".jpeg") || filesEndsWith(s, ".gif")) {
    return { label: "Image", letter: "I", color: "#f5c2e7" };
  }
  if (filesEndsWith(s, ".ttf") || filesEndsWith(s, ".otf")) {
    return { label: "Font", letter: "F", color: "#cba6f7" };
  }
  return { label: "File", letter: "·", color: "#94a3b8" };
}

function filesIsText(name) {
  var s = String(name).toLowerCase();
  return filesEndsWith(s, ".json") || filesEndsWith(s, ".js") ||
         filesEndsWith(s, ".md") || filesEndsWith(s, ".txt") ||
         filesEndsWith(s, ".c") || filesEndsWith(s, ".h") ||
         filesEndsWith(s, ".css") || filesEndsWith(s, ".html");
}

function filesResetPreview(text) {
  YUI.update([
    { target: "files_preview_name", change: { text: "Select a file" } },
    { target: "files_preview_kind", change: { text: "—" } },
    { target: "files_preview_size", change: { text: "Size: —" } },
    { target: "files_preview_path", change: { text: "Path: —" } },
    { target: "files_preview_excerpt", change: { text: text || "Choose a file from the list to inspect its content." } }
  ]);
}

function filesNavigate(navKey) {
  var path = FILES_NAV[navKey];
  if (!path) {
    return;
  }
  FilesState.nav = navKey;
  FilesState.path = path;
  filesRefresh();
}

function filesNavigatePath(path) {
  FilesState.nav = "";
  FilesState.path = path || "/";
  filesRefresh();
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

  var countText = entries.length + (entries.length === 1 ? " item" : " items");
  if (entries.length > 9) {
    countText += " · showing 9";
  }
  var updates = [
    { target: "files_path_title", change: { text: FilesState.path } },
    { target: "files_count_label", change: { text: countText } }
  ];
  var navKeys = ["assets", "apps", "shell", "root"];
  for (var n = 0; n < navKeys.length; n++) {
    var active = navKeys[n] === FilesState.nav;
    updates.push({
      target: "files_nav_" + navKeys[n],
      change: {
        bgColor: active ? "#89B4FA45" : "#FFFFFF0A",
        color: active ? "#dbe7ff" : "#aeb7c6"
      }
    });
  }
  for (var r = 0; r < 9; r++) {
    var rowId = "files_row_" + r;
    if (r < entries.length) {
      var e = entries[r];
      var k = filesKind(e.name, e.isDir);
      updates.push({ target: rowId, change: { visible: true, bgColor: "#FFFFFF0A" } });
      updates.push({ target: rowId + "_tile", change: { bgColor: k.color } });
      updates.push({ target: rowId + "_icon", change: { text: k.letter } });
      updates.push({ target: rowId + "_name", change: { text: e.name } });
      updates.push({ target: rowId + "_type", change: { text: k.label } });
    } else {
      updates.push({ target: rowId, change: { visible: false } });
    }
  }
  YUI.update(updates);
  filesResetPreview();
  YUI.log("[files] " + FilesState.path + " items=" + entries.length);
}

function filesSelectRow(index) {
  if (index < 0 || index >= FilesState.entries.length) {
    return;
  }
  FilesState.selected = index;
  var e = FilesState.entries[index];
  var full = filesJoin(FilesState.path, e.name);
  var k = filesKind(e.name, e.isDir);
  var updates = [];
  for (var i = 0; i < 9 && i < FilesState.entries.length; i++) {
    updates.push({
      target: "files_row_" + i,
      change: { bgColor: i === index ? "#89B4FA2E" : "#FFFFFF0A" }
    });
  }
  updates.push({ target: "files_preview_name", change: { text: e.name } });
  updates.push({ target: "files_preview_kind", change: { text: k.label } });
  updates.push({ target: "files_preview_path", change: { text: "Path: " + full } });
  var excerpt = "";
  if (e.isDir) {
    updates.push({ target: "files_preview_size", change: { text: "Type: Directory" } });
    excerpt = "Folder · click the row to open it.";
  } else if (filesIsText(e.name)) {
    var raw = YUI.readFile(full);
    if (raw === null || typeof raw === "undefined") {
      updates.push({ target: "files_preview_size", change: { text: "Size: —" } });
      excerpt = "Cannot read file.";
    } else {
      var text = String(raw);
      updates.push({ target: "files_preview_size", change: { text: "Size: " + text.length + " bytes" } });
      excerpt = text.substring(0, 240);
    }
  } else {
    updates.push({ target: "files_preview_size", change: { text: "Type: Binary asset" } });
    excerpt = "Binary file preview is not available.";
  }
  updates.push({ target: "files_preview_excerpt", change: { text: excerpt } });
  YUI.update(updates);
  YUI.log("[files] select " + e.name);
}

function filesRowClick(layerId) {
  if (!layerId || layerId.length < 11) {
    return;
  }
  var ch = layerId.charAt(10);
  if (ch < "0" || ch > "8") {
    return;
  }
  var index = ch - 0;
  if (index >= FilesState.entries.length) {
    return;
  }
  var e = FilesState.entries[index];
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
  filesNavigate(layerId.substring("files_nav_".length));
}

function filesUpClick() {
  filesNavigatePath(filesParent(FilesState.path));
}

function filesRefreshClick() {
  filesRefresh();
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
  var updates = [];
  for (var i = 0; i < 9; i++) {
    updates.push({ target: "files_row_" + i, change: { bgColor: "#FFFFFF0A" } });
  }
  YUI.update(updates);
  filesResetPreview("Choose a file from the list to inspect its content.");
  YUI.log("[files] clear selection");
}
