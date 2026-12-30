# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import compose, spec

ROOT = Path(__file__).resolve().parents[2]


class MicrokernelMuslContractTest(unittest.TestCase):
    def test_microkernel_musl_profile(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "microkernel-musl-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "microkernel")
        self.assertEqual(plan["platform"]["id"], "arm64-virt-qemu")
        self.assertEqual(plan["toolchain"].split("@", 1)[0],
                         "aarch64-none-elf")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["kernel"]["component"],
                         "microkernel@0.1.0")
        self.assertEqual(instances["syscallmk"]["component"],
                         "syscall-mk@0.1.0")
        self.assertEqual(instances["block"]["component"], "ram-blk@0.1.0")
        self.assertEqual(instances["service-core"]["component"],
                         "service-core@0.1.0")
        self.assertNotIn("syscall-mono", instances)
        self.assertNotIn("posix", instances)

        apps = instances
        self.assertEqual(apps["init"]["component"], "musl-posix-init@0.1.0")
        self.assertEqual(apps["musl-posix-test"]["component"],
                         "musl-posix-test@0.1.0")
        self.assertEqual(apps["musl-posix-test"]["config"].get("embed"), True)
        self.assertEqual(apps["vfs"]["component"], "system/vfs@0.1.0")
        self.assertEqual(apps["console"]["config"].get("boot_uart"), True)

        musl = spec.load_component(ROOT, "musl")
        families = spec.normalize_compatibility(musl)["families"]
        self.assertIn("microkernel", families)
        test = spec.load_component(ROOT, "musl-posix-test")
        families = spec.normalize_compatibility(test)["families"]
        self.assertIn("microkernel", families)
        init = spec.load_component(ROOT, "musl-posix-init")
        families = spec.normalize_compatibility(init)["families"]
        self.assertIn("microkernel", families)

    def test_microkernel_syscall_contract(self) -> None:
        iface = spec.load_interface(ROOT, "mk.syscall.v1")
        self.assertEqual(iface.get("version"), "1.2.0")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertEqual(methods, {"mk_syscall_init", "mk_exit_current"})
        header = (spec.component_dir(ROOT, "syscall-mk") / "include" /
                  "mk_syscall.h").read_text(encoding="utf-8")
        for symbol in (
            "MK_SYS_GETPID",
            "MK_SYS_GETTID",
            "MK_SYS_EXIT_GROUP",
            "MK_SYS_MMAP",
            "MK_SYS_MUNMAP",
            "MK_SYS_MPROTECT",
            "MK_SYS_BRK",
            "MK_SYS_SIGTAKE",
            "MK_SYS_EXEC_TAKE",
            "MK_SYS_EXEC_BEGIN",
            "MK_SYS_EXEC_WRITE",
            "MK_SYS_EXEC_COMMIT",
        ):
            self.assertIn(symbol, header)
        impl = (spec.load_component(ROOT, "syscall-mk").get("implementations")
                or {}).get("default") or {}
        src = (spec.component_dir(ROOT, "syscall-mk") / impl["source"]).read_text(
            encoding="utf-8"
        )
        for symbol in (
            "sys_getpid",
            "sys_gettid",
            "sys_exit_group",
            "sys_mmap",
            "sys_munmap",
            "sys_mprotect",
            "sys_brk",
            "aspace_mmap_alloc",
            "aspace_mmap_private",
            "aspace_protect",
            "aspace_unmap",
            "sys_exec_stream_begin",
            "sys_exec_stream_write",
            "sys_exec_stream_commit",
        ):
            self.assertIn(symbol, src)

        libuser_dir = spec.component_dir(ROOT, "libuser")
        mk_h = (libuser_dir / "backend" / "ipc" / "include" /
                "mk.h").read_text(encoding="utf-8")
        for symbol in ("mk_getpid", "mk_gettid", "mk_exit_group",
                       "mk_mmap", "mk_munmap", "mk_mprotect", "mk_brk"):
            self.assertIn(symbol, mk_h)
        generic = (libuser_dir / "backend" / "ipc" / "src" /
                   "generic.c").read_text(encoding="utf-8")
        for symbol in ("mk_getpid", "mk_exit", "mk_mmap", "mk_munmap",
                       "mk_mprotect", "mk_brk", "fs_dup", "fs_dup2",
                       "fs_rmdir", "fs_readdir", "fs_abs_path",
                       "fs_ftruncate", "fs_rename"):
            self.assertIn(symbol, generic)

    def test_fs_binding_has_dup_rmdir_ops(self) -> None:
        binding = (ROOT / "system/shared/bindings/fs.ipc.yml").read_text(
            encoding="utf-8"
        )
        for symbol in ("FS_IPC_OP_RMDIR", "FS_IPC_OP_DUP", "FS_IPC_OP_DUP2",
                       "FS_IPC_OP_FTRUNCATE", "FS_IPC_OP_RENAME",
                       "FS_IPC_OP_CHMOD", "FS_IPC_OP_FCHMOD",
                       "FS_IPC_OP_CHOWN", "FS_IPC_OP_LCHOWN",
                       "FS_IPC_OP_FCHOWN", "FS_IPC_OP_FSYNC",
                       "fs_rmdir", "fs_dup", "fs_dup2", "fs_ftruncate",
                       "fs_ipc_rename", "fs_chmod", "fs_fchmod",
                       "fs_chown", "fs_lchown", "fs_fchown", "fs_fsync"):
            self.assertIn(symbol, binding)
        fs_iface = spec.load_interface(ROOT, "fs.v1")
        self.assertEqual(fs_iface.get("version"), "1.5.0")
        methods = {m["name"] for m in fs_iface.get("methods") or []}
        for symbol in ("fs_rmdir", "fs_dup", "fs_dup2", "fs_ftruncate",
                       "fs_rename", "fs_chmod", "fs_fchmod",
                       "fs_chown", "fs_lchown", "fs_fchown", "fs_fsync"):
            self.assertIn(symbol, methods)
        vfs_main = (ROOT / "components/system/vfs/src/main.c").read_text(
            encoding="utf-8"
        )
        for symbol in ("op_rmdir", "op_dup", "op_dup2", "op_ftruncate",
                       "op_rename"):
            self.assertIn(symbol, vfs_main)


if __name__ == "__main__":
    unittest.main()
