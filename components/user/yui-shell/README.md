# yui-shell

YUI desktop shell application for `profiles/yui-shell-qemu`, written as a
JSON UI + JavaScript application on the ported YUI runtime.

- `resources/ui.json`: desktop layout — wallpaper, top menu bar, right status
  icons (Wi-Fi / Bluetooth / volume / battery + clock), bottom dock and a
  hidden quick-settings panel.
- `resources/shell.js`: JavaScript logic loaded by YUI's JS module; handles
  `onLoad`, dock app clicks, tray quick-panel toggle and menu clicks via
  `YUI.setText`, `YUI.show`, `YUI.hide`, `YUI.log`.
- `resources/mocha.json`: upstream Catppuccin Mocha theme.
- `resources/assets/`: wallpaper, tray icons, dock icons, YUI logo and
  Roboto Regular/Bold subsets.
- `src/main.c`: thin EL0 launcher/verification — initializes YUI + JS, checks
  layers/assets/JS callbacks, drives clicks, and captures PNG screenshots.

Run:

```bash
PYTHONPATH=harness python -m osa run --system yui-shell-qemu -j 8 --quiet
```
