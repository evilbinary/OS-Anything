# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20

from __future__ import annotations

import threading
import time
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from osa import compile_pool, system_builder
from osa.families import boot_image, firmware_image


class CompilePoolTest(unittest.TestCase):
    def test_default_jobs_tracks_cpu_count_and_validates_override(self) -> None:
        with (
            mock.patch.object(compile_pool.os, "cpu_count", return_value=6),
            mock.patch.object(
                compile_pool.os,
                "sched_getaffinity",
                side_effect=AttributeError,
                create=True,
            ),
        ):
            self.assertEqual(compile_pool.default_jobs(), 6)
            self.assertEqual(compile_pool.resolve_jobs(None), 6)
        self.assertEqual(compile_pool.resolve_jobs(3), 3)
        for bad in (0, -1, True):
            with self.subTest(bad=bad):
                with self.assertRaises(ValueError):
                    compile_pool.resolve_jobs(bad)

    def test_run_compiles_runs_concurrently_but_orders_results(self) -> None:
        lock = threading.Lock()
        active = 0
        max_active = 0

        def fake_run(command, **kwargs):
            nonlocal active, max_active
            with lock:
                active += 1
                max_active = max(max_active, active)
            time.sleep(0.05)
            with lock:
                active -= 1
            return SimpleNamespace(
                returncode=0,
                stdout=f"out-{command[0]}",
                stderr="",
            )

        jobs = [
            compile_pool.CompileJob([str(index)], f"job {index}", f"failed {index}")
            for index in range(4)
        ]
        completed_counts: list[int] = []
        with mock.patch.object(
            compile_pool.subprocess, "run", side_effect=fake_run
        ):
            results = compile_pool.run_compiles(
                jobs,
                workers=3,
                cwd=Path("."),
                env={},
                on_complete=lambda result, completed: completed_counts.append(
                    completed
                ),
            )
        self.assertGreater(max_active, 1)
        self.assertEqual([r.job.command for r in results], [j.command for j in jobs])
        self.assertEqual([r.output for r in results], [f"out-{i}" for i in range(4)])
        self.assertEqual(completed_counts, [1, 2, 3, 4])

    def test_run_compiles_worker_limit_and_deterministic_failure(self) -> None:
        lock = threading.Lock()
        active = 0
        max_active = 0

        def fake_run(command, **kwargs):
            nonlocal active, max_active
            index = int(command[0])
            with lock:
                active += 1
                max_active = max(max_active, active)
            time.sleep(0.03 if index == 1 else 0.005)
            with lock:
                active -= 1
            return SimpleNamespace(
                returncode=1 if index in (1, 3) else 0,
                stdout="",
                stderr=f"err-{index}",
            )

        jobs = [
            compile_pool.CompileJob([str(index)], f"job {index}", f"failed {index}")
            for index in range(4)
        ]
        with mock.patch.object(
            compile_pool.subprocess, "run", side_effect=fake_run
        ):
            results = compile_pool.run_compiles(
                jobs, workers=1, cwd=Path("."), env={}
            )
        self.assertEqual(max_active, 1)
        self.assertEqual([r.returncode for r in results], [0, 1, 0, 1])
        failure = firmware_image._first_compile_failure(results)
        self.assertIsNotNone(failure)
        assert failure is not None
        self.assertEqual(failure.job.command, ["1"])
        log: list[str] = []
        firmware_image._append_compile_log(log, results)
        self.assertEqual(log, [
            "$ 0", "err-0",
            "$ 1", "err-1",
            "$ 2", "err-2",
            "$ 3", "err-3",
        ])

    def test_run_compiles_reports_start_failure_without_raising(self) -> None:
        job = compile_pool.CompileJob(["missing-cc"], "compile", "compile failed")
        with mock.patch.object(
            compile_pool.subprocess,
            "run",
            side_effect=FileNotFoundError("missing-cc"),
        ):
            results = compile_pool.run_compiles(
                [job], workers=2, cwd=Path("."), env={}
            )
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0].returncode, 127)
        self.assertIn("missing-cc", results[0].output)

    def test_adapters_reject_invalid_jobs(self) -> None:
        result = firmware_image.build(
            Path("."), {}, {}, {}, {}, Path("."), jobs=0
        )
        self.assertFalse(result["ok"])
        self.assertIn("positive integer", result["errors"][0])
        result = boot_image.build(Path("."), {}, {}, {}, {}, Path("."), jobs=0)
        self.assertFalse(result["ok"])
        self.assertIn("positive integer", result["errors"][0])

    def test_system_builder_forwards_jobs_to_adapter(self) -> None:
        captured: dict = {}

        def fake_build(*args, **kwargs):
            captured.update(kwargs)
            return {"ok": True}

        adapter = SimpleNamespace(build=fake_build)
        with mock.patch.object(
            system_builder, "get_builder", return_value=adapter
        ):
            result = system_builder.build_system(
                Path("."),
                {"id": "demo", "build": {"kind": "firmware-image"}},
                {},
                {},
                {},
                Path("out"),
                jobs=5,
            )
        self.assertTrue(result["ok"])
        self.assertEqual(captured["jobs"], 5)


if __name__ == "__main__":
    unittest.main()
