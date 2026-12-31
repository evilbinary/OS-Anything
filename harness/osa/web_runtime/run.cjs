#!/usr/bin/env node
/*
 * OS-Anything wasm-bundle Node runner / verifier.
 * Instantiates the single system wasm module and lets the system's own boot
 * script run; prints its console output and exits non-zero if the module
 * fails or any expected marker in bundle.json is missing.
 */
"use strict";

const fs = require("node:fs");
const path = require("node:path");
const runtime = require("./runtime.js");

(async () => {
  const dir = __dirname;
  const config = JSON.parse(fs.readFileSync(path.join(dir, "bundle.json"), "utf8"));
  const result = await runtime.runBundle(config, {
    readFile: async (rel) => fs.readFileSync(path.join(dir, rel)),
    onOutput: (text) => {
      process.stdout.write(text);
    },
    // Non-interactive smoke runner: send the shell a terminal `poweroff` line
    // after its boot script completes so verification terminates cleanly.
    inputLines: ["poweroff"]
  });
  const missing = Array.isArray(result.missing) ? result.missing : [];
  const ok = result.ok && missing.length === 0;
  if (!ok) {
    if (!result.ok) {
      process.stderr.write("\n[osa-web-verify] system boot failed (code " + result.code + ")\n");
    }
    if (missing.length) {
      process.stderr.write(
        "\n[osa-web-verify] missing expectations: " + JSON.stringify(missing) + "\n"
      );
    }
  }
  process.exitCode = ok ? 0 : 1;
})().catch((err) => {
  console.error(err && err.stack ? err.stack : err);
  process.exit(1);
});
