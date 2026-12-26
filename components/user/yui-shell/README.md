# yui-shell

YUI desktop shell application for `profiles/yui-shell-qemu`, written as a
JSON UI + JavaScript application on the ported YUI runtime.

- `resources/ui.json`: 1280×720 iOS-inspired desktop — bright wallpaper,
  glass top menu bar, right status icons (Wi-Fi / Bluetooth / volume /
  battery + clock), frosted transparent Dock (571×68, 48px icons) and a hidden
  Control Center quick panel. UI JSON contains layout/content/events only —
  no inline `style` blocks.
- `resources/themes/dark.json` / `resources/themes/light.json`: YUI selector
  themes (`styles: [{selector, style}]`) with `Type`, `Type.variant`,
  `#id` and state/variant compounds styling the shell and every app. Theme
  palette also drives the native `yui-app` window header (dark/light chrome).
- `resources/lib/theme.js` + `resources/config.json`: watch-os style Theme
  API (`Theme.load / setCurrent / apply`) and persisted `themeMode`; switch
  themes from Control Center (desktop) or Settings (app window). `yui-app`
  and `yui-shell` read `config.json` at startup and load the matching theme.
- `resources/registry.js`: `ShellAppRegistry` — scans
  `/apps/yui-shell/apps/*/app.json` metadata at `onLoad`, registers apps and
  dock slots dynamically, reads the local store catalog and installs packages
  for the EL0 session (same pattern as upstream watch-os).
- `resources/shell.js`: desktop JS logic — theme init/toggle, dock state/chrome
  updates (`shellDockClick`), quick panel toggle and menu logging.
- `resources/apps/<id>/app.json` + `app.js`: nine built-in apps. Each is
  launched by `src/main.c` as an independent `yui-app` process with its own
  xclient window (direct `xclient_window_create` + YUI memory backend), so
  the desktop and multiple app windows coexist under xserver compositing:
  - **Files** — macOS Finder-style layout (unified toolbar, translucent
    sidebar, list view with columns, preview inspector, path bar) with real
    `YUI.listDir` / `YUI.readFile` navigation, search, selection and preview.
  - **Task Manager** — macOS Activity Monitor-style live process monitor
    reading `/proc/ps` (`oa_ps`), summary cards for CPU/memory/tasks/kernel,
    sortable process table, row details, All/User/Kernel filters and refresh.
  - **Terminal** — command engine (`help`, `ls`, `uname`, `who`, `date`,
    `echo`, `apps`, `about`, `clear`) with editable input and quick chips.
  - **Editor** — multiline `Text` editor with line numbers, JSON syntax
    highlighting, samples, live line/char stats and JS JSON pretty-printer.
  - **Browser** — local `yui://` pages with bookmarks, URL bar, back/home,
    reload and document text view.
  - **Music** — playlist player UI with play/pause, prev/next, track select,
    shuffle/repeat toggles, progress and shared volume control.
  - **Gallery** — six local photos, thumbnail grid, preview pane with
    prev/next, captions and favorites.
  - **Settings** — connectivity toggles, volume/brightness controls, device
    info and reset defaults (per-window state in multi-process mode).
  - **App Store** — local catalog with install/open flow and session registry.
- `resources/store/catalog.json` + `resources/store/packages/*`: installable
  Calculator and Notes packages (own `app.json` + `app.js`) spawned by the
  Store window as additional `yui-app` child processes/windows.
- `resources/assets/`: wallpaper, tray/dock icons (including Store and Task Manager), gallery
  photos, music covers, YUI logo and Roboto Regular/Bold fonts.
- `src/main.c`: EL0 desktop shell + verification — initializes YUI + mquickjs
  in a fullscreen borderless xclient window whose size comes from the root
  `size` in `ui.json`, attaches C dock/theme click hooks that fork/exec
  `/bin/yui-app`, verifies concurrent multi-window launch + dark/light theme
  switching, and captures desktop/app PNG screenshots. The multi-window
  composite screenshot maps the xserver-reported scanout framebuffer from
  `xclient` and encodes it locally (`xclient_screen_screenshot`), keeping
  screenshot IPC out of xserver.

Run:

```bash
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet
```
