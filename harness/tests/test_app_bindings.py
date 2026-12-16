# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16

from __future__ import annotations

import copy
import shutil
import tempfile
import unittest
from pathlib import Path

from osa import binding_plan, codegen_c, compose

ROOT = Path(__file__).resolve().parents[2]

_LAYOUT_CACHE: dict[str, dict] = {}
_PLAN_CACHE: dict[str, dict] = {}


def _plan(profile: str) -> dict:
    if profile not in _PLAN_CACHE:
        result = compose.compose(
            ROOT, ROOT / "profiles" / profile / "system.yml", persist=False
        )
        if not result["ok"]:
            raise AssertionError(result.get("error"))
        _PLAN_CACHE[profile] = copy.deepcopy(
            result["data"]["plan"]["assembly"]
        )
    return copy.deepcopy(_PLAN_CACHE[profile])


def _layout(profile: str) -> dict:
    if profile not in _LAYOUT_CACHE:
        result = compose.compose(
            ROOT, ROOT / "profiles" / profile / "system.yml", persist=False
        )
        if not result["ok"]:
            raise AssertionError(result.get("error"))
        plan = result["data"]["plan"]["assembly"]
        _LAYOUT_CACHE[profile] = binding_plan.collect_layout(ROOT, plan)
    return _LAYOUT_CACHE[profile]


class AppBindingsTest(unittest.TestCase):

    def test_multi_device_profile_layout(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        apps = layout["apps"]
        iface_id = "block.v1"

        vfs = apps["vfs"]
        self.assertEqual(
            [
                (d["name"], d["binding"], d["instance"], d["endpoint"],
                 d["device_id"], d["service"])
                for d in vfs["interfaces"][iface_id]["devices"]
            ],
            [
                ("root", "direct", 0, 0, 0, None),
                ("data0", "ipc", 0, 8, 0, "block"),
                ("raw0", "ipc", 0, 8, 1, "block"),
                ("extra0", "ipc", 0, 9, 0, "block2"),
            ],
        )
        self.assertEqual(vfs["root_mount"]["device"], "root")
        self.assertEqual(vfs["root_mount"]["path"], "/ext2")
        self.assertEqual(vfs["root_mount"]["fs"], "ext2")
        self.assertEqual(
            [m["device"] for m in vfs["mounts"]],
            ["data0", "extra0"],
        )
        self.assertTrue(vfs["needs_mmio"])
        self.assertEqual(vfs["grants"], [1, 2, 5, 8, 9])
        self.assertEqual(vfs["service_endpoint"], 0)
        self.assertEqual(vfs["endpoint"], 4)

        block = apps["block"]
        self.assertEqual(
            [(d["name"], d["instance"])
             for d in block["interfaces"][iface_id]["devices"]],
            [("data0", 1), ("raw0", 2)],
        )
        service = block["interfaces"][iface_id]["service"]
        self.assertEqual(service["name"], "block")
        self.assertEqual(service["endpoint"], 8)
        self.assertEqual(service["devices"], ["data0", "raw0"])
        self.assertEqual(block["service_endpoint"], 8)
        self.assertTrue(block["is_service"])
        self.assertEqual(block["grants"], [1, 5])
        self.assertEqual(block["endpoint"], 8)

        block2 = apps["block2"]
        self.assertEqual(
            [(d["name"], d["instance"])
             for d in block2["interfaces"][iface_id]["devices"]],
            [("extra0", 3)],
        )
        self.assertEqual(
            block2["interfaces"][iface_id]["service"]["endpoint"], 9
        )
        self.assertEqual(
            block2["interfaces"][iface_id]["service"]["devices"], ["extra0"]
        )

        probe = apps["blk-test"]
        self.assertEqual(
            [(d["name"], d["endpoint"], d["device_id"])
             for d in probe["interfaces"][iface_id]["devices"]],
            [("data0", 8, 0), ("raw0", 8, 1), ("extra0", 9, 0)],
        )
        self.assertFalse(probe["needs_mmio"])
        self.assertEqual(probe["grants"], [1, 4, 5, 8, 9])

    def test_single_device_layouts(self) -> None:
        iface_id = "block.v1"
        direct = _layout("raspi5-microkernel-qemu")["apps"]
        self.assertEqual(
            [(d["name"], d["binding"], d["instance"])
             for d in direct["vfs"]["interfaces"][iface_id]["devices"]],
            [("block", "direct", 0)],
        )
        self.assertTrue(direct["vfs"]["needs_mmio"])

        ipc = _layout("raspi5-microkernel-userdrivers-qemu")["apps"]
        self.assertEqual(
            [(d["name"], d["binding"], d["endpoint"], d["device_id"],
              d["service"])
             for d in ipc["vfs"]["interfaces"][iface_id]["devices"]],
            [("blk", "ipc", 8, 0, "block")],
        )
        self.assertEqual(ipc["vfs"]["grants"], [1, 2, 5, 8])
        self.assertFalse(ipc["vfs"]["needs_mmio"])
        self.assertEqual(
            [(d["name"], d["binding"], d["instance"])
             for d in ipc["block"]["interfaces"][iface_id]["devices"]],
            [("blk", "direct", 0)],
        )
        self.assertTrue(ipc["block"]["needs_mmio"])
        self.assertEqual(
            ipc["block"]["interfaces"][iface_id]["service"]["devices"],
            ["blk"],
        )
        self.assertEqual(
            ipc["block"]["interfaces"][iface_id]["service"]["endpoint"], 8
        )
        self.assertEqual(ipc["block"]["grants"], [1, 5])

    def test_generated_app_tables(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        files = codegen_c.write_apps(tmp, layout)
        common = (tmp / "oa_block_app.generated.h").read_text(encoding="utf-8")
        self.assertIn("g_oa_block_app_config", common)
        self.assertIn("OA_BLOCK_BINDING_IPC", common)

        vfs_header = (
            files["vfs"]["include_dir"] / "oa_app_config.generated.h"
        ).read_text(encoding="utf-8")
        self.assertIn('#define OA_APP_ROOT_DEVICE "root"', vfs_header)
        self.assertIn('#define OA_APP_ROOT_FS "ext2"', vfs_header)
        self.assertIn('#define OA_APP_ROOT_PATH "/ext2"', vfs_header)
        self.assertNotIn("oa_app_mount_t", vfs_header)
        self.assertNotIn("OA_APP_MOUNT_COUNT", vfs_header)

        def block_source(app_id: str) -> str:
            for path in files[app_id]["sources"]:
                if path.name == "oa_block_app.c":
                    return path.read_text(encoding="utf-8")
            raise AssertionError("missing oa_block_app.c")

        vfs_source = block_source("vfs")
        self.assertIn(
            '{"root", OA_BLOCK_BINDING_DIRECT, &virtio_blk_ops, 0', vfs_source
        )
        self.assertIn('{"extra0", OA_BLOCK_BINDING_IPC, 0, 0, 9, 0, "block2"}',
                      vfs_source)

        block_source_text = block_source("block")
        self.assertIn('"data0",\n    "raw0",', block_source_text)
        self.assertIn("    8,", block_source_text)

        probe_source = block_source("blk-test")
        self.assertIn('{"raw0", OA_BLOCK_BINDING_IPC, 0, 0, 8, 1, "block"}',
                      probe_source)

    def test_kernel_app_descriptor_fields(self) -> None:
        from osa.families import firmware_image

        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        path = tmp / "oa_kernel_apps.generated.h"
        apps = [{"id": app_id} for app_id in layout["apps"]]
        firmware_image._write_kernel_apps_header(
            path, apps, False, set(), layout["apps"]
        )
        text = path.read_text(encoding="utf-8")
        self.assertNotIn("device_service", text)
        self.assertIn(
            '{"console", 0, 0, 1, 1, 0, 0, 0, g_oa_app_console_grants, 1}',
            text,
        )
        self.assertIn(
            '{"vfs", 0, 0, 4, 0, 0x0A000000UL, 0x48600000UL, 0x4000UL, '
            'g_oa_app_vfs_grants, 5}',
            text,
        )

    def test_fstab_contains_bind_and_device_mounts(self) -> None:
        from osa.families import firmware_image

        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        layout = _layout("raspi5-microkernel-devices-qemu")
        text = firmware_image._fstab_text(
            {"mounts": [{"path": "/bin", "source": "/ext2/bin"}]}, layout
        )
        self.assertIsNotNone(text)
        self.assertIn("# target source\n/bin /ext2/bin", text)
        self.assertIn("# device mountpoint fs\ndata0 /mnt oafs2", text)
        self.assertIn("extra0 /fat fat32", text)
        self.assertNotIn("root /ext2 ext2", text)

    def test_app_descriptor_validation(self) -> None:
        from osa import binding_plan

        plan = _plan("raspi5-microkernel-devices-qemu")

        plan_dup = copy.deepcopy(plan)
        plan_dup["instances"]["clock"]["config"]["endpoint"] = 1
        with self.assertRaisesRegex(binding_plan.BindingPlanError,
                                    "duplicate app endpoint 1"):
            binding_plan.collect_layout(ROOT, plan_dup)

        plan_grant = copy.deepcopy(plan)
        plan_grant["instances"]["worker"].setdefault("config", {})[
            "grants"
        ] = [99]
        with self.assertRaisesRegex(binding_plan.BindingPlanError,
                                    "grant endpoint 99 is not defined"):
            binding_plan.collect_layout(ROOT, plan_grant)

        plan_uart = copy.deepcopy(plan)
        plan_uart["instances"]["clock"]["config"]["boot_uart"] = True
        with self.assertRaisesRegex(binding_plan.BindingPlanError,
                                    "boot_uart can only be assigned to one app"):
            binding_plan.collect_layout(ROOT, plan_uart)

        plan_startup = copy.deepcopy(plan)
        plan_startup["instances"]["vfs"]["config"]["startup"] = {"cpu": -2}
        with self.assertRaisesRegex(binding_plan.BindingPlanError,
                                    "startup.cpu"):
            binding_plan.collect_layout(ROOT, plan_startup)

        plan_root = copy.deepcopy(plan)
        del plan_root["instances"]["vfs"]["config"]["root"]
        with self.assertRaisesRegex(binding_plan.BindingPlanError,
                                    "requires an explicit config.root"):
            binding_plan.collect_layout(ROOT, plan_root)

        plan_mount = copy.deepcopy(plan)
        plan_mount["instances"]["vfs"]["config"]["mounts"][0]["path"] = "/mnt"
        plan_mount["instances"]["vfs"]["config"]["mounts"][1]["path"] = "/mnt"
        with self.assertRaisesRegex(binding_plan.BindingPlanError,
                                    "duplicate mountpoint /mnt"):
            binding_plan.collect_layout(ROOT, plan_mount)

    def test_default_grants_come_from_assembly_plan(self) -> None:
        plan = _plan("raspi5-microkernel-userdrivers-qemu")
        layout = binding_plan.collect_layout(ROOT, plan)
        self.assertEqual(layout["apps"]["worker"]["grants"], [1, 4, 5])
        plan = copy.deepcopy(plan)
        plan["defaults"]["app_grants"] = [4, 5]
        layout = binding_plan.collect_layout(ROOT, plan)
        self.assertEqual(layout["apps"]["worker"]["grants"], [4, 5])

    def test_startup_table_rejects_unknown_app(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        layout["apps"]["vfs"]["config"]["startup"] = True
        order = [name for name in layout["apps"] if name != "vfs"]
        with self.assertRaisesRegex(ValueError, "unknown app: vfs"):
            codegen_c.write_startup_header(tmp, layout, order)

    def test_startup_table_default_and_config(self) -> None:
        layout = _layout("raspi5-microkernel-devices-qemu")
        tmp = Path(tempfile.mkdtemp())
        self.addCleanup(lambda: shutil.rmtree(tmp, ignore_errors=True))
        order = list(layout["apps"].keys())
        header = codegen_c.write_startup_header(tmp, layout, order)
        text = header.read_text(encoding="utf-8")
        for name in ("block", "block2", "vfs", "worker", "shell", "captest"):
            self.assertIn(f'"{name}"', text)
        self.assertNotIn('"hello"', text)

        layout["apps"]["vfs"]["config"]["startup"] = True
        layout["apps"]["shell"]["config"]["startup"] = {"cpu": 1}
        header = codegen_c.write_startup_header(tmp, layout, order)
        text = header.read_text(encoding="utf-8")
        self.assertIn('{"vfs", -1}', text)
        self.assertIn('{"shell", 1}', text)
        self.assertIn("#define OA_STARTUP_APP_COUNT 2", text)


if __name__ == "__main__":
    unittest.main()
