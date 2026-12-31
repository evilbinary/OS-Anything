# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-31

from __future__ import annotations

import json
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

from osa import compose, system_verifier, util
from osa.families import wasm_bundle

ROOT = Path(__file__).resolve().parents[2]
RUNTIME_JS = ROOT / "harness" / "osa" / "web_runtime" / "runtime.js"
NODE = shutil.which("node") or shutil.which("node.exe")


class WasmWebContractTest(unittest.TestCase):
    def test_entry_source_matches_main_signatures(self) -> None:
        source0 = wasm_bundle._entry_source("demo", 0)
        self.assertIn("extern int oa_app_demo_main(void);", source0)
        self.assertIn("oa_app_demo_main()", source0)
        self.assertIn("__oa_musl_init", source0)
        self.assertIn("oa_exit(rc)", source0)
        self.assertIn(
            "extern int oa_app_demo_main(int, char **);",
            wasm_bundle._entry_source("demo", 2),
        )
        self.assertIn(
            "oa_app_demo_main(argc, argv)",
            wasm_bundle._entry_source("demo", 2),
        )
        self.assertIn(
            "extern int oa_app_demo_main(int, char **, char **);",
            wasm_bundle._entry_source("demo", 3),
        )
        self.assertIn(
            "oa_app_demo_main(argc, argv, envp)",
            wasm_bundle._entry_source("demo", 3),
        )

    def test_musl_sim_web_profile_plans(self) -> None:
        profile = ROOT / "profiles" / "musl-sim-web" / "system.yml"
        result = compose.compose(ROOT, profile, do_build=False, persist=False)
        self.assertTrue(result.get("ok"), result)
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"], "wasm@0.1.0")
        self.assertEqual(plan["build"], "wasm-bundle")
        self.assertEqual(plan["family_build"]["user_backend"], "wasm")
        self.assertIn("musl-test", plan["assembly"]["domains"])
        self.assertIn("ping-musl", plan["assembly"]["domains"])
        components = plan["components"]
        sources = {
            str(info.get("source") or "").rsplit("/", 1)[-1]
            for info in components.values()
        }
        for name in (
            "boot-wasm",
            "loader-wasm",
            "kernel-posix",
            "process",
            "posix-core",
            "posix-fs",
            "posix-pipe",
            "posix-mmap",
            "posix-signal",
            "posix-proc",
            "posix-net",
            "syscall-posix",
            "vfs",
            "oafs",
            "block-wasm",
            "net-wasm",
            "serial-wasm",
            "exception-wasm",
            "context-wasm",
            "cpu-wasm",
            "pmm-wasm",
            "aspace-wasm",
            "mmu-wasm",
            "timer-wasm",
            "smp-wasm",
            "intc-wasm",
        ):
            self.assertIn(name, sources, name)
        instances = plan["assembly"]["instances"]
        for name in ("sh", "musl-test", "ping-musl", "lwip"):
            self.assertIn(name, instances, name)
        profile_text = profile.read_text(encoding="utf-8")
        self.assertNotIn("poweroff", profile_text)
        self.assertIn("musl-test", profile_text)
        self.assertIn("ping-musl -c 1 127.0.0.1", profile_text)

    def test_no_js_banner_or_host_api_in_libuser(self) -> None:
        # Boot/startup/banner must come from repository components, not the
        # builder JS/Python, and libuser must be a plain syscall client.
        self.assertFalse(hasattr(wasm_bundle, "_bundle_banner"))
        libuser_wasm = (
            ROOT / "components" / "runtime" / "libuser" / "backend" / "wasm"
        )
        self.assertFalse((libuser_wasm / "include" / "oa_wasm.h").exists())
        syscall_c = (libuser_wasm / "src" / "syscall.c").read_text(encoding="utf-8")
        self.assertNotIn("oa_host_", syscall_c)
        self.assertIn("oa_wasm_syscall_trap", syscall_c)

    def test_boot_banner_lives_in_component(self) -> None:
        header = (
            ROOT / "components" / "boot" / "common" / "include" / "boot_banner.h"
        ).read_text(encoding="utf-8")
        self.assertIn("OA_BOOT_LOGO", header)
        self.assertIn("oa_boot_banner", header)
        boot = (
            ROOT / "components" / "boot" / "boot-wasm" / "src" / "boot_wasm.c"
        ).read_text(encoding="utf-8")
        self.assertIn("oa_boot_banner(", boot)
        runtime = RUNTIME_JS.read_text(encoding="utf-8")
        self.assertNotIn("oa_boot_banner", runtime)
        self.assertNotIn("BOOT-BANNER", runtime)
        self.assertNotIn("boot_script", runtime)


@unittest.skipUnless(NODE, "node is required for wasm-bundle runtime tests")
class WasmWebRuntimeTest(unittest.TestCase):
    def _run_node(self, script: str, cwd: Path) -> subprocess.CompletedProcess:
        path = cwd / "test.mjs"
        path.write_text(script, encoding="utf-8")
        return subprocess.run(
            [NODE, str(path)],
            cwd=cwd,
            capture_output=True,
            text=True,
            timeout=60,
        )

    def test_runtime_is_wasm_loader_without_js_shell(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            script = f"""
import {{ createRequire }} from 'node:module';
const require = createRequire(import.meta.url);
const runtime = require({json.dumps(str(RUNTIME_JS))});
if (typeof runtime.parseLine !== 'undefined') throw new Error('JS command parser still present');
if (typeof runtime.runCommand !== 'undefined') throw new Error('JS shell builtins still present');
let reads = [];
let captured = '';
const session = runtime.createSession({{
  wasm: 'os.wasm',
  stack_top: 0x48200000,
  boot_script: 'echo should-not-run\\npoweroff\\n'
}}, {{
  readFile: async (rel) => {{
    reads.push(rel);
    return new Uint8Array([0, 97, 115, 109, 1, 0, 0, 0]);
  }},
  onOutput: (text) => {{ captured += text; }}
}});
const first = await session.runBoot();
const second = await session.runBoot();
if (reads.length !== 1) throw new Error('module must load once');
if (first.ok) throw new Error('empty wasm must fail (missing oa_wasm_main)');
if (!captured.includes('oa_wasm_main')) throw new Error('missing error output: ' + captured);
if (captured.includes('echo should-not-run')) throw new Error('JS must not parse boot_script');
if (!second.ok) throw new Error('second run must be a no-op');
const wasmBytes = new Uint8Array([
  0,97,115,109,1,0,0,0,
  1,5,1,96,0,1,127,
  3,3,2,0,0,
  7,39,2,12,111,97,95,119,97,115,109,95,109,97,105,110,0,0,
  20,111,97,95,119,97,115,109,95,114,101,115,117,109,101,95,105,110,112,117,116,0,1,
  10,11,2,4,0,65,3,11,4,0,65,2,11
]);
const shellSession = runtime.createSession({{ wasm: 'os.wasm' }}, {{
  readFile: async () => wasmBytes
}});
const booted = await shellSession.runBoot();
if (!booted.ok || !booted.waiting) throw new Error('expected waiting state');
const resumed = shellSession.sendLine('poweroff');
if (!resumed.ok || resumed.waiting || !resumed.stopped) throw new Error('expected stopped after resume');
console.log('runtime-ok');
"""
            proc = self._run_node(script, tmp)
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            self.assertIn("runtime-ok", proc.stdout)

    def test_verify_wasm_bundle_markers(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            web = tmp / "web"
            web.mkdir()
            manifest = {
                "apiVersion": "osa/v0",
                "kind": "WasmBundle",
                "system": "demo-web",
                "version": "0.1.0",
                "target": "host",
                "arch": "wasm32",
                "launcher": {
                    "ok": True,
                    "kind": "wasm-web",
                    "entry": "index.html",
                    "runner": "run.cjs",
                },
                "expect": ["[musl-test] done", "[ping-musl] done"],
            }
            util.save_yaml(web / "manifest.yml", manifest)
            (web / "run.cjs").write_text(
                "console.log('[musl-test] done');\n"
                "console.log('[ping-musl] done');\n",
                encoding="utf-8",
            )
            ok_result = system_verifier.verify_system(web)
            self.assertTrue(ok_result.get("ok"), ok_result)
            self.assertTrue((web / "verify.json").is_file())
            self.assertTrue((web / "verify" / "logs" / "web-boot.log").is_file())

            (web / "run.cjs").write_text(
                "console.log('[musl-test] done');\n", encoding="utf-8"
            )
            bad_result = system_verifier.verify_system(web)
            self.assertFalse(bad_result.get("ok"))
            self.assertIn("[ping-musl] done", bad_result["data"]["missing"])


if __name__ == "__main__":
    unittest.main()
