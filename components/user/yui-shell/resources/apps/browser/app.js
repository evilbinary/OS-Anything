var BROWSER_PAGES = {
  "yui://docs": {
    title: "YUI Runtime",
    tag: "DOCUMENTATION",
    body: [
      "YUI is a declarative JSON UI engine with JavaScript logic.",
      "The OS-Anything port runs the full 26-component runtime on AArch64 EL0.",
      "",
      "RUNTIME STACK",
      "  · mquickjs JavaScript engine (per-app JS controllers)",
      "  · YUI JSON layer tree + incremental YUI.update()",
      "  · Software raster backend with TTF text, PNG images and blurred shadows",
      "  · EL0 xclient window connected to the OS-Anything xserver",
      "",
      "DESKTOP SHELL",
      "  · Menubar, Control Center, transparent Dock and dynamically registered apps",
      "  · Every app is loaded from its own app.json + app.js into app_outlet",
      "  · Apps call YUI.renderFromJson, YUI.update, YUI.setText and YUI.readFile",
      "",
      "This page is rendered locally by the Browser app in JavaScript."
    ].join("\n")
  },
  "yui://components": {
    title: "Component Library",
    tag: "REFERENCE",
    body: [
      "26 BUILT-IN JSON UI COMPONENTS",
      "",
      "Layout & containers   View · Grid · List · Table · Treeview · Tab · Sash · Dialog",
      "Controls & input      Button · Input · Checkbox · Radiobox · Slider · Select",
      "                      Pagination · Menu · Draggable · Connector",
      "Display & feedback    Label · Image · Progress · Loading · Clock · Scrollbar",
      "Text editing          Text (multiline, line numbers, JSON/SQL/Markdown highlight)",
      "Terminal              Terminal (libtsm VT emulator)",
      "",
      "Every widget is described in JSON, styled inline or by theme (mocha),",
      "and driven by JavaScript callbacks such as onClick / onChange / onLoad.",
      "",
      "The Desktop shell itself is built from the same component set."
    ].join("\n")
  },
  "yui://platform": {
    title: "EL0 Platform",
    tag: "PLATFORM NOTES",
    body: [
      "OS-ANYTHING · EL0 PLATFORM NOTES",
      "",
      "Kernel        AArch64 microkernel (QEMU raspi3b / cortex-a53)",
      "User runtime  EL0 processes with musl libc + libuser syscalls",
      "Display       1280 × 720 display.v1 -> xserver -> xclient window",
      "Storage       ext2 root image, assets under /apps/yui-shell",
      "Audio / Net   Offline demo: Socket/Game JS APIs are stubbed in EL0",
      "",
      "The shell boots through init, launches xserver and yui-shell,",
      "then every Dock app is rendered on demand from its own JSON page.",
      "",
      "Dynamic app registration scans apps/*/app.json metadata at onLoad,",
      "and the App Store can install local packages for the current session."
    ].join("\n")
  }
};

var BrowserState = {
  history: [],
  current: "yui://home"
};

function browserLoad() {
  BrowserState.history = [];
  YUI.log("[browser] onLoad");
  browserNavigate("yui://home", true);
}

function browserShowError(url) {
  YUI.setText("browser_page_tag", "ERROR");
  YUI.setText("browser_page_title", "Page not found");
  YUI.setText("browser_page_meta", url + " · local pages only");
  YUI.setText("browser_page_body",
    "The address \"" + url + "\" is not a local YUI page.\n\n" +
    "Available pages:\n" +
    "  yui://home        Start page with bookmarks\n" +
    "  yui://docs        YUI runtime documentation\n" +
    "  yui://components  Component library reference\n" +
    "  yui://platform    EL0 platform notes\n\n" +
    "Use the Home button or one of the bookmark cards to continue.");
  YUI.hide("browser_home_view");
  YUI.show("browser_article_view");
}

function browserNormalize(url) {
  var s = url === null || typeof url === "undefined" ? "" : String(url);
  var a = 0;
  var b = s.length;
  while (a < b && s.charAt(a) === " ") a++;
  while (b > a && s.charAt(b - 1) === " ") b--;
  s = s.substring(a, b);
  if (!s) return "yui://home";
  if (s === "home" || s === "yui://home") return "yui://home";
  if (s === "docs" || s === "yui://docs") return "yui://docs";
  if (s === "components" || s === "yui://components") return "yui://components";
  if (s === "platform" || s === "yui://platform") return "yui://platform";
  return s;
}

function browserNavigate(url, push) {
  var normalized = browserNormalize(url);
  BrowserState.current = normalized;
  YUI.setText("browser_url", normalized);
  if (normalized === "yui://home") {
    YUI.hide("browser_article_view");
    YUI.show("browser_home_view");
    YUI.setText("browser_status", "Start");
  } else {
    var page = BROWSER_PAGES[normalized];
    if (page) {
      YUI.setText("browser_page_tag", page.tag);
      YUI.setText("browser_page_title", page.title);
      YUI.setText("browser_page_meta", normalized + " · local page");
      YUI.setText("browser_page_body", page.body);
      YUI.show("browser_article_view");
      YUI.hide("browser_home_view");
      YUI.setText("browser_status", "Local");
    } else {
      browserShowError(normalized);
      YUI.setText("browser_status", "Error");
    }
  }
  if (push) {
    BrowserState.history.push(normalized);
  }
  YUI.log("[browser] " + normalized);
}

function browserBack() {
  if (BrowserState.history.length > 1) {
    BrowserState.history.pop();
    var prev = BrowserState.history[BrowserState.history.length - 1];
    browserNavigate(prev, false);
  } else {
    browserNavigate("yui://home", true);
  }
}

function browserOpenCard(layerId) {
  var prefix = "browser_card_";
  if (layerId.length <= prefix.length) return;
  var ch = layerId.charAt(prefix.length);
  if (ch === "0") browserNavigate("yui://docs", true);
  else if (ch === "1") browserNavigate("yui://components", true);
  else if (ch === "2") browserNavigate("yui://platform", true);
}

function browserClick(layerId) {
  if (!layerId) return;
  if (layerId === "browser_back_btn") {
    browserBack();
  } else if (layerId === "browser_home_btn") {
    browserNavigate("yui://home", true);
  } else if (layerId === "browser_go_btn") {
    var raw = YUI.getText("browser_url");
    browserNavigate(raw, true);
  } else if (layerId === "browser_reload_btn") {
    browserNavigate(BrowserState.current, false);
  } else if (layerId.indexOf("browser_card_") === 0) {
    browserOpenCard(layerId);
  }
}
