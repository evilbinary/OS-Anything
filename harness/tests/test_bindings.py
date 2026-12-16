# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-14

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from osa import bindings

ROOT = Path(__file__).resolve().parents[2]


class BindingTests(unittest.TestCase):
    def test_fs_dispatch_is_generated(self) -> None:
        spec = ROOT / "system/shared/bindings/fs.ipc.yml"
        target = ROOT / "components/system/vfs/src/fs_ipc_dispatch.generated.h"
        doc = bindings.load_binding(spec)
        text = bindings.generate_dispatch(doc)
        self.assertEqual(target.read_text(encoding="utf-8"), text)

    def test_fs_wire_is_generated(self) -> None:
        spec = ROOT / "system/shared/bindings/fs.ipc.yml"
        target = (
            ROOT
            / "components/runtime/libuser/backend/ipc/include/"
            "fs_ipc_wire.generated.h"
        )
        doc = bindings.load_binding(spec)
        text = bindings.generate_codec(doc)
        self.assertEqual(target.read_text(encoding="utf-8"), text)

    def test_fs_client_is_generated(self) -> None:
        spec = ROOT / "system/shared/bindings/fs.ipc.yml"
        target = (
            ROOT
            / "components/runtime/libuser/backend/ipc/include/"
            "fs_ipc_client.generated.h"
        )
        doc = bindings.load_binding(spec)
        text = bindings.generate_client(doc)
        self.assertEqual(target.read_text(encoding="utf-8"), text)

    def test_block_dispatch_is_generated(self) -> None:
        spec = ROOT / "system/shared/bindings/block.ipc.yml"
        target = ROOT / "components/services/block/src/block_ipc_dispatch.generated.h"
        doc = bindings.load_binding(spec)
        text = bindings.generate_dispatch(doc)
        self.assertEqual(target.read_text(encoding="utf-8"), text)

    def test_block_wire_is_generated(self) -> None:
        spec = ROOT / "system/shared/bindings/block.ipc.yml"
        target = (
            ROOT
            / "components/runtime/libuser/backend/ipc/include/"
            "block_ipc_wire.generated.h"
        )
        doc = bindings.load_binding(spec)
        text = bindings.generate_codec(doc)
        self.assertEqual(target.read_text(encoding="utf-8"), text)
        self.assertIn("msg->cap = (unsigned int)(cap);", text)

    def test_block_client_is_generated(self) -> None:
        spec = ROOT / "system/shared/bindings/block.ipc.yml"
        target = (
            ROOT
            / "components/runtime/libuser/backend/ipc/include/"
            "block_ipc_client.generated.h"
        )
        doc = bindings.load_binding(spec)
        text = bindings.generate_client(doc)
        self.assertEqual(target.read_text(encoding="utf-8"), text)
        self.assertIn("block_ipc_encode_attach(&msg, magic, version, device_id, cap)", text)
        self.assertIn("block_ipc_read(unsigned int device_id, unsigned long lba, unsigned int count)", text)

    def test_all_bindings_load(self) -> None:
        for path in sorted((ROOT / "system/shared/bindings").glob("*.yml")):
            with self.subTest(path=path.name):
                bindings.load_binding(path)

    def test_duplicate_opcode_rejected(self) -> None:
        text = """
apiVersion: osa/v0
kind: Binding
id: test.ipc
interface: test.v1
binding: ipc
operations:
  - { name: a, op: OP_A, handler: op_a }
  - { name: b, op: OP_A, handler: op_b }
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "test.ipc.yml"
            path.write_text(text, encoding="utf-8")
            with self.assertRaises(ValueError):
                bindings.load_binding(path)

    def test_duplicate_word_rejected(self) -> None:
        text = """
apiVersion: osa/v0
kind: Binding
id: test.ipc
interface: test.v1
binding: ipc
operations:
  - name: a
    op: 1
    args:
      - { name: x, type: i32, word: 1 }
      - { name: y, type: i32, word: 1 }
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "test.ipc.yml"
            path.write_text(text, encoding="utf-8")
            with self.assertRaises(bindings.BindingError):
                bindings.load_binding(path)

    def test_string_must_fit_message(self) -> None:
        text = """
apiVersion: osa/v0
kind: Binding
id: test.ipc
interface: test.v1
binding: ipc
operations:
  - name: a
    op: 1
    args:
      - { name: text, type: string, word: 5, max: 64 }
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "test.ipc.yml"
            path.write_text(text, encoding="utf-8")
            with self.assertRaises(bindings.BindingError):
                bindings.load_binding(path)

    def _load(self, name: str) -> dict:
        return bindings.load_binding(ROOT / f"system/shared/bindings/{name}")

    def test_direct_client(self) -> None:
        code = bindings.generate_client(self._load("ping.direct.yml"))
        self.assertIn("ops->ping", code)
        self.assertIn("ping_ops_t", code)

    def test_ipc_client(self) -> None:
        code = bindings.generate_client(self._load("ping.ipc.yml"))
        self.assertIn("mk_ipc_call(MK_EP_PING", code)
        self.assertIn("msg.words[0]", code)

    def test_ipc_string_client(self) -> None:
        code = bindings.generate_client(self._load("ping.echo.ipc.yml"))
        self.assertIn("ping_echo_ipc_put_string(msg, 0, text, 24UL)", code)
        self.assertIn("ping_echo_ipc_get_string(&msg, 0, out, out_max)", code)

    def test_ipc_bytes_client(self) -> None:
        code = bindings.generate_client(self._load("fs.ipc.yml"))
        self.assertIn('#include "fs_ipc_wire.generated.h"', code)
        self.assertIn("fs_ipc_encode_write(&msg, fd, want,", code)
        self.assertIn("fs_ipc_encode_open(&msg, flags, abs)", code)

    def test_syscall_client(self) -> None:
        code = bindings.generate_client(self._load("ping.syscall.yml"))
        self.assertIn("oa_syscall6((long)(200)", code)

    def test_void_ipc_result(self) -> None:
        text = """
apiVersion: osa/v0
kind: Binding
id: test.void.ipc
interface: test.v1
binding: ipc
endpoint: MK_EP_TEST
include: [mk.h]
operations:
  - name: notify
    op: 1
    args:
      - { name: value, type: i32, word: 0, c_type: int }
    result: { type: void }
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "test.void.ipc.yml"
            path.write_text(text, encoding="utf-8")
            doc = bindings.load_binding(path)
            code = bindings.generate_client(doc)
            self.assertIn("void notify(int value)", code)
            self.assertIn("(void)mk_ipc_call(MK_EP_TEST, &msg);", code)


    def test_rpc_binding_generates_and_roundtrips_loopback(self) -> None:
        import shutil
        import subprocess

        doc = self._load("ping.rpc.yml")
        codec = bindings.generate_codec(doc)
        client = bindings.generate_client(doc)
        dispatch = bindings.generate_dispatch(doc)
        self.assertIn("ping_rpc_put_u64", codec)
        self.assertIn("ping_rpc_encode_ping", codec)
        self.assertIn("ping_rpc_bind", client)
        self.assertIn("g_ping_rpc_transport->call", client)
        self.assertIn("ping_rpc_dispatch", dispatch)
        self.assertIn("OA_RPC_ENODEV", dispatch)

        compiler = (
            shutil.which("clang")
            or shutil.which("gcc")
            or shutil.which("cc")
        )
        if not compiler:
            return
        with tempfile.TemporaryDirectory() as tmp:
            work = Path(tmp)
            (work / "ping_rpc_wire.generated.h").write_text(
                codec, encoding="utf-8"
            )
            (work / "ping_rpc_client.generated.h").write_text(
                client, encoding="utf-8"
            )
            (work / "ping_rpc_dispatch.generated.h").write_text(
                dispatch, encoding="utf-8"
            )
            (work / "test.c").write_text(
                r"""
#include "rpc.h"
#include "ping_rpc_wire.generated.h"
static long ping_impl(int value) { return (long)value + 1; }
static long echo_impl(const char *text, char *out, unsigned long out_max) {
    unsigned long n = 0;
    while (text[n] && n + 1 < out_max) {
        out[n] = text[n];
        n++;
    }
    out[n] = 0;
    return (long)n;
}
#include "ping_rpc_dispatch.generated.h"
#include "ping_rpc_client.generated.h"
static int loop_dispatch(void *ctx, unsigned int endpoint, unsigned int op,
                         const void *req, unsigned long req_len,
                         void *resp, unsigned long resp_max,
                         unsigned long *resp_len) {
    (void)endpoint;
    (void)ctx;
    return ping_rpc_dispatch(op, (const unsigned char *)req, req_len,
                             (unsigned char *)resp, resp_max, resp_len);
}
int main(void) {
    oa_rpc_loopback_t lb;
    oa_rpc_loopback_init(&lb, loop_dispatch, 0, 500);
    ping_rpc_bind(&lb.ops, &lb, 100);
    if (ping(41) != 42) return 1;
    char out[40];
    if (echo("hello rpc", out, sizeof(out)) != 9) return 2;
    if (out[0] != 'h' || out[8] != 'c' || out[9] != 0) return 3;
    lb.fail_code = OA_RPC_ETIMEDOUT;
    if (ping(1) != OA_RPC_ETIMEDOUT) return 4;
    if (ping(1) != 2) return 5;
    ping_rpc_bind(&lb.ops, &lb, 600);
    if (ping(1) != OA_RPC_ETIMEDOUT) return 6;
    ping_rpc_bind(&lb.ops, &lb, 100);
    if (ping(2) != 3) return 7;
    if (lb.call_count < 4) return 8;
    return 0;
}
""",
                encoding="utf-8",
            )
            binary = work / "test"
            compile_result = subprocess.run(
                [
                    compiler,
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-I",
                    str(work),
                    "-I",
                    str(ROOT / "system" / "shared" / "bindings"),
                    str(work / "test.c"),
                    "-o",
                    str(binary),
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(
                compile_result.returncode,
                0,
                compile_result.stdout + compile_result.stderr,
            )
            run_result = subprocess.run(
                [str(binary)], capture_output=True, text=True
            )
            self.assertEqual(
                run_result.returncode,
                0,
                run_result.stdout + run_result.stderr,
            )

    def test_reserved_binding_and_language(self) -> None:
        base = """
apiVersion: osa/v0
kind: Binding
id: test
interface: test.v1
binding: {binding}
language: {language}
toolchain: {toolchain}
operations:
  - {{ name: ping, op: 1 }}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "test.yml"
            for binding, language, toolchain in [
                ("wasm", "c", "c"),
                ("ipc", "rust", "c"),
                ("ipc", "c", "rust"),
            ]:
                path.write_text(
                    base.format(
                        binding=binding, language=language, toolchain=toolchain
                    ),
                    encoding="utf-8",
                )
                with self.assertRaises(bindings.BindingError):
                    bindings.load_binding(path)


if __name__ == "__main__":
    unittest.main()
