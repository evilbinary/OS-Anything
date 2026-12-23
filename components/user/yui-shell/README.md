# yui-shell

YUI desktop shell application for `profiles/yui-shell-qemu`, written as a
JSON UI + JavaScript application on the ported YUI runtime.

- `resources/ui.json`: 1280×720 iOS-inspired dark desktop — bright wallpaper,
  black-glass top menu bar, right status icons (Wi-Fi / Bluetooth / volume /
  battery + clock), frosted transparent Dock (513×68, 48px icons) and a hidden
  Control Center quick panel.
- `resources/registry.js`: `ShellAppRegistry` — scans
  `/apps/yui-shell/apps/*/app.json` metadata at `onLoad`, registers apps and
  dock slots dynamically, reads the local store catalog and installs packages
  for the EL0 session (same pattern as upstream watch-os).
- `resources/shell.js`: desktop JS logic — dock click routing through the
  registry (`shellDockClick` / `shellOpenApp` / `shellCloseApp`), app window
  chrome updates, quick panel toggle and menu logging.
- `resources/apps/<id>/app.json` + `app.js`: seven built-in apps loaded on
  demand with `YUI.renderFromJson` into `app_outlet`:
  - **Files** — real `YUI.listDir` / `YUI.readFile` browser with navigation,
    selection, metadata and text preview.
  - **Terminal** — command engine (`help`, `ls`, `uname`, `date`, `echo`,
    `apps`, `about`, `clear`) with editable input and quick chips.
  - **Editor** — multiline `Text` editor with line numbers, JSON syntax
    highlighting, samples, live line/char stats and JS JSON pretty-printer.
  - **Browser** — local `yui://` pages with bookmarks, URL bar, back/home,
    reload and document text view.
  - **Music** — playlist player UI with play/pause, prev/next, track select,
    shuffle/repeat toggles, progress and shared volume control.
  - **Gallery** — six local photos, thumbnail grid, preview pane with
    prev/next, captions and favorites.
  - **Settings** — connectivity toggles, volume/brightness controls, device
    info, reset defaults and shared state (`Shell.volume` / quick panel).
  - **App Store** — local catalog with install/open flow and session registry.
- `resources/store/catalog.json` + `resources/store/packages/*`: installable
  Calculator and Notes packages (own `app.json` + `app.js`) opened from the
  store via the same app registry and window outlet.
- `resources/assets/`: wallpaper, tray/dock icons (including Store), gallery
  photos, music covers, YUI logo and Roboto Regular/Bold fonts.
- `src/main.c`: thin EL0 launcher/verification — initializes YUI + mquickjs,
  checks layers/assets/JS callbacks, exercises every app and the App Store,
  and captures PNG screenshots.

Run:

```bash
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet
```
