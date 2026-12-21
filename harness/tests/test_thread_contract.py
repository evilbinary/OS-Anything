# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-21

from __future__ import annotations

import unittest
from pathlib import Path

from osa import interface_verifier, spec

ROOT = Path(__file__).resolve().parents[2]


class ThreadContractTest(unittest.TestCase):
    def test_thread_interface_contract(self) -> None:
        iface = spec.load_interface(ROOT, "thread.v1")
        methods = {m["name"] for m in iface.get("methods") or []}
        for required in (
            "thread_init",
            "thread_create",
            "thread_create_user",
            "thread_clone",
            "thread_clone_user",
            "thread_exit",
            "thread_exit_group",
            "thread_detach",
            "thread_join",
            "thread_reap",
            "thread_current",
            "thread_self",
            "thread_set_current",
            "thread_switch_to",
            "thread_set_frame",
            "thread_context",
            "thread_set_tls",
            "thread_tls",
            "thread_info",
            "thread_next_runnable",
        ):
            self.assertIn(required, methods)
        self.assertEqual(iface.get("version"), "1.1.0")

    def test_thread_component_is_active_and_matches_abi(self) -> None:
        doc = spec.load_component(ROOT, "thread")
        self.assertIn("thread.v1", doc.get("provides") or [])
        self.assertNotEqual(doc.get("status"), "planned")
        impl = (doc.get("implementations") or {}).get("default") or {}
        source = spec.component_dir(ROOT, "thread") / impl["source"]
        self.assertTrue(source.is_file())
        result = interface_verifier.verify_interface(ROOT, "thread.v1")
        self.assertTrue(result["ok"], result.get("error"))
        data = result["data"]
        self.assertEqual(data["summary"].split(", ")[0],
                         f"verify-interface thread.v1: "
                         f"{len(data['methods'])}/{len(data['methods'])} methods")


if __name__ == "__main__":
    unittest.main()
