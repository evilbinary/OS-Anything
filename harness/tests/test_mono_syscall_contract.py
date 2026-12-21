# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import compose, interface_verifier, spec

ROOT = Path(__file__).resolve().parents[2]


class MonoSyscallContractTest(unittest.TestCase):
    def test_mono_syscall_interface_contract(self) -> None:
        iface = spec.load_interface(ROOT, "mono.syscall.v1")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertEqual(methods, {
            "mono_syscall_init",
            "mono_syscall_register",
            "mono_syscall_dispatch",
        })
        numbers = ((iface.get("types") or {}).get("mono_syscall_number")
                   or {}).get("values") or []
        for required in (
            "OA_MONO_SYS_WRITE",
            "OA_MONO_SYS_OPEN",
            "OA_MONO_SYS_READ",
            "OA_MONO_SYS_CLOSE",
            "OA_MONO_SYS_MMAP",
            "OA_MONO_SYS_TICKS",
            "OA_MONO_SYS_LSEEK",
            "OA_MONO_SYS_UNLINK",
            "OA_MONO_SYS_MKDIR",
            "OA_MONO_SYS_STAT",
            "OA_MONO_SYS_GETDENTS",
            "OA_MONO_SYS_RMDIR",
            "OA_MONO_SYS_CHDIR",
            "OA_MONO_SYS_GETCWD",
            "OA_MONO_SYS_GETPID",
            "OA_MONO_SYS_MUNMAP",
            "OA_MONO_SYS_DUP",
            "OA_MONO_SYS_DUP2",
            "OA_MONO_SYS_MPROTECT",
            "OA_MONO_SYS_FSTAT",
            "OA_MONO_SYS_BRK",
            "OA_MONO_SYS_FTRUNCATE",
            "OA_MONO_SYS_RENAME",
            "OA_MONO_SYS_EXIT",
            "OA_MONO_SYS_GETTID",
            "OA_MONO_SYS_EXIT_GROUP",
            "OA_MONO_SYS_SET_TLS",
            "OA_MONO_SYS_GET_TLS",
            "OA_MONO_SYS_CLONE",
            "OA_MONO_SYS_FUTEX",
        ):
            self.assertIn(required, numbers)
        self.assertEqual(iface.get("version"), "1.5.0")

    def test_syscall_mono_component_matches_abi(self) -> None:
        doc = spec.load_component(ROOT, "syscall-mono")
        self.assertIn("mono.syscall.v1", doc.get("provides") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        requires = set(doc.get("requires") or [])
        self.assertIn("process-mt.v1", requires)
        self.assertIn("thread.v1", requires)
        self.assertIn("futex.v1", requires)
        self.assertIn("usercopy.v1", requires)
        families = spec.normalize_compatibility(doc)["families"]
        self.assertIn("monolithic", families)
        self.assertNotIn("baremetal", families)
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "syscall-mono") / impl["source"]
        self.assertTrue(source.is_file())
        text = source.read_text(encoding="utf-8")
        for symbol in (
            "process_mt_current",
            "process_mt_thread_current",
            "process_mt_thread_exit",
            "process_mt_exit",
            "process_mt_thread_set_tls",
            "process_mt_thread_tls",
            "process_mt_thread_create_user",
            "futex_wait",
            "futex_wake",
            "futex_wait_until",
            "futex_remove_tid",
            "futex_remove_pid",
            "user_range_ok",
            "copy_from_user",
            "thread_info",
        ):
            self.assertIn(symbol, text)
        result = interface_verifier.verify_interface(ROOT, "mono.syscall.v1")
        self.assertTrue(result["ok"], result.get("error"))
        data = result["data"]
        self.assertIn("3/3 methods", data["summary"])
        self.assertIn("1/1 providers", data["summary"])

    def test_kernel_pro_uses_syscall_mono(self) -> None:
        doc = spec.load_component(ROOT, "kernel-pro")
        self.assertIn("mono.syscall.v1", doc.get("requires") or [])
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "kernel-pro") / impl["source"]
        text = source.read_text(encoding="utf-8")
        self.assertIn("mono_syscall_init", text)
        self.assertIn("mono_syscall_dispatch", text)
        self.assertIn("mono_posix_init", text)
        self.assertIn("sync_entry", text)
        self.assertIn("futex_wake_expired", text)
        futex_iface = spec.load_interface(ROOT, "futex.v1")
        self.assertEqual(futex_iface.get("version"), "1.1.0")
        futex_methods = {m["name"] for m in futex_iface.get("methods") or []}
        self.assertIn("futex_wait_until", futex_methods)
        self.assertIn("futex_wake_expired", futex_methods)

    def test_process_mt_profile_includes_syscall_mono(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "process-mt-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["syscall-mono"]["component"],
                         "syscall-mono@0.1.0")
        self.assertEqual(instances["futex"]["component"], "futex@0.1.0")
        self.assertEqual(instances["usercopy"]["component"],
                         "usercopy@0.1.0")
        self.assertNotIn("syscall-posix", instances)

    def test_mono_user_profile_runs_el0_image(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "mono-user-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "monolithic")
        self.assertEqual(plan["platform"]["id"], "raspi3-qemu")
        self.assertEqual(plan["toolchain"].split("@", 1)[0],
                         "aarch64-none-elf")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["kernel"]["component"], "kernel-pro@0.1.0")
        self.assertEqual(instances["aspace"]["component"],
                         "aspace-arm64@0.1.0")
        self.assertEqual(instances["loader"]["component"],
                         "loader-elf@0.1.0")
        self.assertEqual(instances["user-loader"]["component"],
                         "mono-user-loader@0.1.0")
        self.assertEqual(instances["init"]["component"],
                         "mono-user-demo@0.1.0")
        self.assertEqual(instances["init"]["domain"], "init")
        self.assertEqual(instances["init"]["config"].get("embed"), True)
        self.assertEqual(instances["usercopy"]["component"],
                         "usercopy@0.1.0")
        self.assertNotIn("syscall-posix", instances)

        loader = spec.load_component(ROOT, "mono-user-loader")
        loader_impl = (loader.get("implementations") or {}).get("default") or {}
        loader_src = (spec.component_dir(ROOT, "mono-user-loader") /
                      loader_impl["source"]).read_text(encoding="utf-8")
        for symbol in (
            "aspace_create",
            "loader_load",
            "aspace_protect_code",
            "process_mt_create_user",
        ):
            self.assertIn(symbol, loader_src)

        demo = spec.load_component(ROOT, "mono-user-demo")
        demo_impl = (demo.get("implementations") or {}).get("default") or {}
        demo_src = (spec.component_dir(ROOT, "mono-user-demo") /
                    demo_impl["source"]).read_text(encoding="utf-8")
        self.assertIn("libuser.h", demo_src)
        self.assertIn("OA_MONO_SYS_CLONE", demo_src)
        self.assertIn("OA_MONO_SYS_FUTEX", demo_src)

        usercopy = spec.load_component(ROOT, "usercopy")
        families = spec.normalize_compatibility(usercopy)["families"]
        self.assertIn("monolithic", families)
        self.assertIn("arm64", usercopy.get("architectures") or [])

    def test_mono_posix_memory_personality(self) -> None:
        iface = spec.load_interface(ROOT, "mono.posix.v1")
        self.assertEqual(iface.get("status"), "experimental")
        self.assertEqual(iface.get("version"), "0.5.0")
        methods = {m["name"] for m in iface.get("methods") or []}
        self.assertEqual(methods, {"mono_posix_init"})
        doc = spec.load_component(ROOT, "syscall-mono-posix")
        self.assertEqual(doc.get("status"), "experimental")
        self.assertIn("mono.posix.v1", doc.get("provides") or [])
        requires = set(doc.get("requires") or [])
        self.assertIn("mono.syscall.v1", requires)
        self.assertIn("aspace.v1", requires)
        self.assertIn("pmm.v1", requires)
        self.assertIn("usercopy.v1", requires)
        self.assertIn("serial.v1", requires)
        impl = (doc.get("implementations") or {}).get("default") or {}
        self.assertIn("../vfs/src/vfs.c", impl.get("sources") or [])
        source = (spec.component_dir(ROOT, "syscall-mono-posix") /
                  impl["source"])
        self.assertTrue(source.is_file())
        text = source.read_text(encoding="utf-8")
        for symbol in (
            "mono_posix_init",
            "mono_syscall_register",
            "aspace_mmap_alloc",
            "aspace_mmap_private",
            "aspace_protect",
            "aspace_unmap",
            "OA_MONO_SYS_MMAP",
            "OA_MONO_SYS_MUNMAP",
            "OA_MONO_SYS_MPROTECT",
            "OA_MONO_SYS_OPEN",
            "OA_MONO_SYS_READ",
            "OA_MONO_SYS_WRITE",
            "OA_MONO_SYS_STAT",
            "OA_MONO_SYS_FSTAT",
            "OA_MONO_SYS_GETDENTS",
            "OA_MONO_SYS_DUP",
            "OA_MONO_SYS_DUP2",
            "OA_MONO_SYS_FTRUNCATE",
            "OA_MONO_SYS_RENAME",
            "OA_MONO_SYS_BRK",
            "mono_posix_brk",
            "mono_posix_open",
            "mono_posix_getdents",
            "mono_posix_ftruncate",
            "mono_posix_rename",
            "vfs_open",
            "vfs_read",
            "vfs_write",
            "vfs_getcwd",
            "vfs_ftruncate",
            "vfs_rename",
            "runtime_default",
            "OA_IFACE_MEM",
        ):
            self.assertIn(symbol, text)
        result = interface_verifier.verify_interface(ROOT, "mono.posix.v1")
        self.assertTrue(result["ok"], result.get("error"))
        data = result["data"]
        self.assertIn("1/1 methods", data["summary"])
        self.assertIn("1/1 providers", data["summary"])

    def test_mono_posix_profile_runs_musl(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "mono-posix-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "monolithic")
        self.assertEqual(plan["platform"]["id"], "raspi3-qemu")
        self.assertEqual(plan["toolchain"].split("@", 1)[0],
                         "aarch64-none-elf")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["posix"]["component"],
                         "syscall-mono-posix@0.1.0")
        self.assertEqual(instances["init"]["component"],
                         "musl-test@0.1.0")
        self.assertEqual(instances["init"]["domain"], "init")
        self.assertEqual(instances["init"]["config"].get("embed"), True)
        self.assertEqual(instances["user-loader"]["component"],
                         "mono-user-loader@0.1.0")

        musl = spec.load_component(ROOT, "musl")
        families = spec.normalize_compatibility(musl)["families"]
        self.assertIn("monolithic", families)
        musl_test = spec.load_component(ROOT, "musl-test")
        families = spec.normalize_compatibility(musl_test)["families"]
        self.assertIn("monolithic", families)
        posix_src = (spec.component_dir(ROOT, "syscall-mono-posix") /
                     "src" / "mono_posix.c").read_text(encoding="utf-8")
        self.assertIn("aspace_mmap_alloc", posix_src)
        musl_port = (spec.component_dir(ROOT, "musl") /
                     "port" / "musl_port.c").read_text(encoding="utf-8")
        self.assertIn("oa_mmap", musl_port)
        self.assertIn("oa_munmap", musl_port)
        self.assertIn("oa_mprotect", musl_port)
        self.assertIn("oa_brk", musl_port)

    def test_mono_pthread_profile_runs_musl_threads(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "mono-pthread-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "monolithic")
        self.assertEqual(plan["platform"]["id"], "raspi3-qemu")
        self.assertEqual(plan["toolchain"].split("@", 1)[0],
                         "aarch64-none-elf")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["syscall-mono"]["component"],
                         "syscall-mono@0.1.0")
        self.assertEqual(instances["posix"]["component"],
                         "syscall-mono-posix@0.1.0")
        self.assertEqual(instances["init"]["component"],
                         "musl-pthread-test@0.1.0")
        self.assertEqual(instances["init"]["config"].get("embed"), True)

        libuser_dir = spec.component_dir(ROOT, "libuser")
        header = (libuser_dir / "include" / "libuser.h").read_text(
            encoding="utf-8"
        )
        for symbol in (
            "OA_SYS_CLONE",
            "OA_SYS_FUTEX",
            "OA_SYS_SET_TLS",
            "OA_SYS_GET_TLS",
            "oa_clone",
            "oa_futex_wait",
            "oa_futex_wake",
            "oa_set_tls",
        ):
            self.assertIn(symbol, header)
        backend = (libuser_dir / "backend" / "syscall" / "src" /
                   "syscall.c").read_text(encoding="utf-8")
        for symbol in ("OA_SYS_CLONE", "OA_SYS_FUTEX", "OA_SYS_SET_TLS"):
            self.assertIn(symbol, backend)

        musl = spec.load_component(ROOT, "musl")
        impl = (musl.get("implementations") or {}).get("default") or {}
        self.assertIn("port/pthread_port.c", impl.get("sources") or [])
        pthread_src = (spec.component_dir(ROOT, "musl") /
                       "port" / "pthread_port.c").read_text(encoding="utf-8")
        for symbol in (
            "pthread_create",
            "pthread_join",
            "pthread_detach",
            "pthread_mutex_lock",
            "pthread_cond_wait",
            "pthread_cond_timedwait",
            "pthread_mutex_timedlock",
            "pthread_rwlock_rdlock",
            "pthread_barrier_wait",
            "pthread_spin_lock",
            "pthread_once",
            "pthread_setspecific",
            "oa_clone",
            "oa_futex_wait",
            "oa_futex_wait_timeout",
            "oa_futex_wake",
            "oa_set_tls",
            "oa_musl_pthread_exit_finish",
            "oa_munmap",
        ):
            self.assertIn(symbol, pthread_src)
        self.assertIn("port/time_port.c", impl.get("sources") or [])
        time_src = (spec.component_dir(ROOT, "musl") /
                    "port" / "time_port.c").read_text(encoding="utf-8")
        for symbol in ("clock_gettime", "nanosleep", "oa_sleep_ms"):
            self.assertIn(symbol, time_src)
        self.assertIn("port/libc_port.c", impl.get("sources") or [])
        libc_src = (spec.component_dir(ROOT, "musl") /
                    "port" / "libc_port.c").read_text(encoding="utf-8")
        for symbol in ("mmap", "munmap", "mprotect", "getpid",
                       "gettid", "exit", "atexit"):
            self.assertIn(symbol, libc_src)
        self.assertIn("port/threads_port.c", impl.get("sources") or [])
        threads_src = (spec.component_dir(ROOT, "musl") /
                       "port" / "threads_port.c").read_text(encoding="utf-8")
        for symbol in ("thrd_create", "mtx_init", "cnd_wait",
                       "call_once", "tss_create", "sem_init",
                       "sem_wait", "sem_timedwait", "sem_post"):
            self.assertIn(symbol, threads_src)
        header = (libuser_dir / "include" / "libuser.h").read_text(
            encoding="utf-8"
        )
        self.assertIn("oa_futex_wait_timeout", header)
        self.assertIn("oa_brk", header)
        pthread_test = spec.load_component(ROOT, "musl-pthread-test")
        families = spec.normalize_compatibility(pthread_test)["families"]
        self.assertIn("monolithic", families)
        test_impl = (pthread_test.get("implementations") or {}).get("default") or {}
        test_src = (spec.component_dir(ROOT, "musl-pthread-test") /
                    test_impl["source"]).read_text(encoding="utf-8")
        for symbol in ("reclaim", "heap", "detach", "pthread_mutex_lock",
                       "pthread_cond_wait", "pthread_setspecific",
                       "thrd_create", "sem_wait"):
            self.assertIn(symbol, test_src)

    def test_mono_musl_profile_runs_full_posix(self) -> None:
        result = compose.compose(
            ROOT, ROOT / "profiles" / "mono-musl-qemu" / "system.yml",
            persist=False,
        )
        self.assertTrue(result["ok"], result.get("error"))
        plan = result["data"]["plan"]
        self.assertEqual(plan["family"].split("@", 1)[0], "monolithic")
        self.assertEqual(plan["platform"]["id"], "raspi3-qemu")
        self.assertEqual(plan["toolchain"].split("@", 1)[0],
                         "aarch64-none-elf")
        instances = plan["assembly"]["instances"]
        self.assertEqual(instances["syscall-mono"]["component"],
                         "syscall-mono@0.1.0")
        self.assertEqual(instances["posix"]["component"],
                         "syscall-mono-posix@0.1.0")
        self.assertEqual(instances["init"]["component"],
                         "musl-posix-test@0.1.0")
        self.assertEqual(instances["init"]["domain"], "init")
        self.assertEqual(instances["init"]["config"].get("embed"), True)
        self.assertEqual(instances["user-loader"]["component"],
                         "mono-user-loader@0.1.0")

        musl = spec.load_component(ROOT, "musl")
        impl = (musl.get("implementations") or {}).get("default") or {}
        self.assertEqual(impl.get("source"), "port/musl_port.c")
        sources = impl.get("sources") or []
        for expected in (
            "port/scanf_port.c",
            "port/stdio_port.c",
            "$third_party/src/stdio/fopen.c",
            "$third_party/src/unistd/getcwd.c",
            "$third_party/src/dirent/readdir.c",
            "$third_party/src/stat/fstat.c",
            "$third_party/src/fcntl/fcntl.c",
        ):
            self.assertIn(expected, sources)
        musl_port = (spec.component_dir(ROOT, "musl") /
                     "port" / "musl_port.c").read_text(encoding="utf-8")
        for symbol in (
            "SYS_getdents64",
            "SYS_unlinkat",
            "SYS_dup3",
            "SYS_fcntl",
            "SYS_readv",
            "SYS_writev",
            "oa_getdents",
            "oa_rmdir",
        ):
            self.assertIn(symbol, musl_port)
        scanf_src = (spec.component_dir(ROOT, "musl") /
                     "port" / "scanf_port.c").read_text(encoding="utf-8")
        for symbol in ("vsscanf", "vfscanf", "sscanf", "fscanf", "scanf"):
            self.assertIn(symbol, scanf_src)
        libc_src = (spec.component_dir(ROOT, "musl") /
                    "port" / "libc_port.c").read_text(encoding="utf-8")
        for symbol in ("__stdio_exit", "atexit", "getenv", "setenv",
                       "unsetenv", "putenv", "clearenv"):
            self.assertIn(symbol, libc_src)

        libuser_dir = spec.component_dir(ROOT, "libuser")
        header = (libuser_dir / "include" / "libuser.h").read_text(
            encoding="utf-8"
        )
        for symbol in ("oa_rmdir", "oa_getdents", "oa_sleep_ms"):
            self.assertIn(symbol, header)
        syscall_backend = (libuser_dir / "backend" / "syscall" / "src" /
                           "syscall.c").read_text(encoding="utf-8")
        for symbol in ("OA_SYS_RMDIR", "OA_SYS_GETDENTS", "oa_sleep_ms",
                       "oa_futex_wait_timeout"):
            self.assertIn(symbol, syscall_backend)

        test = spec.load_component(ROOT, "musl-posix-test")
        families = spec.normalize_compatibility(test)["families"]
        self.assertIn("monolithic", families)
        self.assertIn("microkernel", families)
        test_impl = (test.get("implementations") or {}).get("default") or {}
        test_src = (spec.component_dir(ROOT, "musl-posix-test") /
                    test_impl["source"]).read_text(encoding="utf-8")
        for symbol in ("fopen", "fread", "fgets", "sscanf", "opendir",
                       "readdir", "fstat", "dup2", "mmap", "nanosleep",
                       "atexit", "ftruncate", "truncate", "rename",
                       "pread", "pwrite", "access", "setenv", "pipe2",
                       "clearenv", "uname", "sysconf"):
            self.assertIn(symbol, test_src)
        lib_sources = (spec.load_component(ROOT, "libuser")
                       .get("implementations") or {})
        for impl_name in ("default", "syscall", "ipc", "direct"):
            impl_doc = lib_sources.get(impl_name) or {}
            self.assertIn("src/pipe.c", impl_doc.get("sources") or [])


if __name__ == "__main__":
    unittest.main()
