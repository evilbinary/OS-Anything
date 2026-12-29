# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20

from __future__ import annotations

import copy
import os
import shutil
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

import yaml

from osa import image_verifier, run_config, spec, util
from osa.families import firmware_image

ROOT = Path(__file__).resolve().parents[2]


class RunConfigTest(unittest.TestCase):
    def test_resolve_merges_named_configs_and_appends_extra_args(self) -> None:
        run = {
            "machine": "virt,gic-version=2",
            "cpu": "cortex-a7",
            "display": "none",
            "extra_args": ["-global", "virtio-mmio.force-legacy=false"],
            "disks": [{"id": "blk", "file": "disk.img", "size": "96M"}],
            "configs": {
                "serial": {"display": "none"},
                "gui": {"display": "cocoa"},
                "debug": {"display": "cocoa", "extra_args": ["-s", "-S"]},
            },
        }
        configs = run_config.resolve_run_configs(run)
        self.assertEqual(set(configs), {"default", "serial", "gui", "debug"})
        self.assertNotIn("configs", configs["default"])
        self.assertEqual(configs["default"]["display"], "none")
        self.assertEqual(configs["gui"]["display"], "cocoa")
        self.assertEqual(configs["gui"]["cpu"], "cortex-a7")
        self.assertEqual(
            configs["debug"]["extra_args"],
            ["-global", "virtio-mmio.force-legacy=false", "-s", "-S"],
        )
        self.assertEqual(configs["gui"]["disks"], run["disks"])

    def test_resolve_rejects_invalid_config_shapes(self) -> None:
        bad_cases = [
            ({"configs": {"default": {"display": "none"}}}, "reserved"),
            ({"configs": {"bad name": {"display": "none"}}}, "invalid config name"),
            ({"configs": {"gui": {"unknown": 1}}}, "unsupported key"),
            ({"configs": {"gui": {"display": "wayland"}}}, "display must be"),
            ({"configs": {"gui": {"serial": "tcp"}}}, "serial must be"),
            ({"configs": {"gui": {"disks": []}}}, "unsupported key"),
        ]
        for run, message in bad_cases:
            with self.subTest(run=run):
                with self.assertRaisesRegex(ValueError, message):
                    run_config.resolve_run_configs(run)

    def test_cli_overrides_win_and_qemu_argv_is_direct(self) -> None:
        configs = run_config.resolve_run_configs(
            {
                "machine": "virt,gic-version=2",
                "cpu": "cortex-a7",
                "memory": "64M",
                "kernel": "firmware.elf",
                "serial": "stdio",
                "display": "none",
                "extra_args": ["-global", "virtio-mmio.force-legacy=false"],
                "disks": [
                    {
                        "id": "blk",
                        "file": "disk.img",
                        "size": "96M",
                        "interface": "virtio",
                        "cache": "writethrough",
                    }
                ],
                "configs": {
                    "gui": {"display": "cocoa"},
                    "debug": {"extra_args": ["-s", "-S"]},
                },
            }
        )
        _, selected = run_config.select_run_config(configs, "gui")
        overridden = run_config.apply_run_overrides(
            selected,
            display="curses",
            serial="none",
            qemu_args=["-d", "int"],
        )
        argv = run_config.qemu_argv(
            Path("/tmp/image"), "/usr/bin/qemu-system-arm", overridden, arch="arm"
        )
        self.assertEqual(argv[0], "/usr/bin/qemu-system-arm")
        self.assertIn("-display", argv)
        self.assertEqual(argv[argv.index("-display") + 1], "curses")
        self.assertEqual(argv[argv.index("-serial") + 1], "none")
        self.assertEqual(
            argv[-4:],
            ["-global", "virtio-mmio.force-legacy=false", "-d", "int"],
        )
        drive = argv[argv.index("-drive") + 1]
        self.assertIn("file=/tmp/image/disk.img", drive.replace("\\", "/"))
        self.assertIn("cache=writethrough", drive)
        self.assertEqual(
            argv[argv.index("-kernel") + 1].replace("\\", "/"),
            "/tmp/image/firmware.elf",
        )
        _, debug = run_config.select_run_config(configs, "debug")
        debug_argv = run_config.qemu_argv(
            Path("/tmp/image"), "qemu-system-arm", debug, arch="arm"
        )
        self.assertEqual(debug_argv[-2:], ["-s", "-S"])

    def test_unknown_run_config_lists_available(self) -> None:
        configs = run_config.resolve_run_configs({"configs": {"gui": {}}})
        with self.assertRaisesRegex(ValueError, "available run configs: default, gui"):
            run_config.select_run_config(configs, "missing")

    def test_schema_accepts_profile_configs_and_rejects_bad_display(self) -> None:
        profile = ROOT / "profiles" / "armv7a-microkernel-qemu" / "system.yml"
        doc = util.load_yaml(profile)
        spec.validate_doc(ROOT, doc)
        self.assertEqual(doc["run"]["configs"]["gui"]["display"], "cocoa")

        bad = copy.deepcopy(doc)
        bad["run"]["configs"]["gui"]["display"] = "wayland"
        with self.assertRaises(RuntimeError):
            spec.validate_doc(ROOT, bad)

        bad_mount = copy.deepcopy(doc)
        bad_mount["run"]["configs"]["gui"]["mounts"] = []
        with self.assertRaises(RuntimeError):
            spec.validate_doc(ROOT, bad_mount)

    def test_write_run_scripts_generates_named_scripts(self) -> None:
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        run = {
            "machine": "virt,gic-version=2",
            "cpu": "cortex-a7",
            "memory": "64M",
            "kernel": "firmware.elf",
            "serial": "stdio",
            "display": "none",
            "configs": {
                "serial": {"display": "none"},
                "gui": {"display": "cocoa"},
            },
        }
        default, scripts, configs = firmware_image._write_run_scripts(
            tmp, "qemu-system-arm", run, arch="arm"
        )
        expected_script = "run-qemu.cmd" if os.name == "nt" else "run-qemu.sh"
        self.assertEqual(default, expected_script)
        self.assertEqual(
            set(scripts), {"default", "serial", "gui"}
        )
        self.assertEqual(set(configs), {"default", "serial", "gui"})
        self.assertIn("-display none", (tmp / "run-qemu.sh").read_text())
        self.assertIn(
            "-display cocoa", (tmp / "run-qemu-gui.sh").read_text()
        )
        self.assertIn("-display none", (tmp / "run-qemu-serial.sh").read_text())

    def test_run_interactive_selects_config_and_applies_cli_overrides(self) -> None:
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        configs = run_config.resolve_run_configs(
            {
                "machine": "virt,gic-version=2",
                "cpu": "cortex-a7",
                "memory": "64M",
                "kernel": "firmware.elf",
                "serial": "stdio",
                "display": "none",
                "configs": {
                    "gui": {"display": "cocoa"},
                    "debug": {"extra_args": ["-s"]},
                },
            }
        )
        manifest = {
            "apiVersion": "osa/v0",
            "kind": "FirmwareImage",
            "system": "demo",
            "version": "0.1.0",
            "target": "qemu",
            "arch": "arm",
            "run": "run-qemu.sh",
            "run_config": configs["default"],
            "run_configs": configs,
            "run_scripts": {"default": "run-qemu.sh"},
            "qemu": "/usr/bin/qemu-system-arm",
        }
        (tmp / "manifest.yml").write_text(
            yaml.safe_dump(manifest, sort_keys=False), encoding="utf-8"
        )
        completed = SimpleNamespace(returncode=0)
        with mock.patch(
            "osa.image_verifier.subprocess.run", return_value=completed
        ) as run_mock:
            result = image_verifier.run_interactive(
                tmp,
                run_config="gui",
                display="curses",
                serial="none",
                qemu_args=("-s", "-S"),
            )
        self.assertTrue(result["ok"])
        self.assertEqual(result["data"]["run_config"], "gui")
        argv = run_mock.call_args.args[0]
        self.assertEqual(argv[argv.index("-display") + 1], "curses")
        self.assertEqual(argv[argv.index("-serial") + 1], "none")
        self.assertEqual(argv[-2:], ["-s", "-S"])

        with mock.patch(
            "osa.image_verifier.subprocess.run", return_value=completed
        ) as run_mock:
            bad = image_verifier.run_interactive(tmp, run_config="missing")
        self.assertFalse(bad["ok"])
        self.assertEqual(bad["error"]["code"], "OA_INVALID")
        run_mock.assert_not_called()


if __name__ == "__main__":
    unittest.main()
