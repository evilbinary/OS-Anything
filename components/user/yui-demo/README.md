# yui-demo

Full 26-component YUI desktop demo and verification app for the
`profiles/yui-microkernel-qemu` profile.

- `src/main.c` loads `/apps/yui-demo/ui.json`, verifies component discovery,
  TTF/PNG loading, pointer/keyboard events, tabs, dialog and screenshots.
- `resources/mocha.json` is the upstream Catppuccin Mocha theme.
- `resources/ui.json` lays out the 760x540 desktop using the Mocha palette.
- `resources/assets/Roboto-Regular.ttf` and `Roboto-Bold.ttf` are subsets of
  Roboto (Apache-2.0) used by the general UI; bold text uses the real Bold
  cut when present (synthetic emboldening remains a fallback).
- `resources/assets/JetBrainsMono-Regular.ttf` is an ASCII subset of JetBrains
  Mono Regular (SIL Open Font License 1.1); see `JetBrainsMono-OFL.txt`.

Run:

```bash
PYTHONPATH=harness python -m osa run --system yui-microkernel-qemu -j 8 --quiet
```
