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
                ("rpc", "c", "c"),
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
