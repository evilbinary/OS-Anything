# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20

from __future__ import annotations

import os
import subprocess
from collections.abc import Callable, Sequence
from concurrent.futures import ThreadPoolExecutor, as_completed
from dataclasses import dataclass
from pathlib import Path


def default_jobs() -> int:
    """Return the default compile worker count (available CPU cores)."""
    try:
        count = len(os.sched_getaffinity(0))
    except (AttributeError, OSError, NotImplementedError):
        count = os.cpu_count() or 1
    return max(1, int(count))


def resolve_jobs(jobs: int | None) -> int:
    if jobs is None:
        return default_jobs()
    if isinstance(jobs, bool) or not isinstance(jobs, int) or jobs < 1:
        raise ValueError("compile jobs must be a positive integer (>= 1)")
    return jobs


@dataclass(frozen=True)
class CompileJob:
    command: list[str]
    label: str
    error: str


@dataclass(frozen=True)
class CompileResult:
    job: CompileJob
    returncode: int
    output: str


def _run_one(job: CompileJob, cwd: Path, env: dict) -> CompileResult:
    try:
        proc = subprocess.run(
            job.command,
            cwd=cwd,
            capture_output=True,
            text=True,
            env=env,
        )
        output = (proc.stdout or "") + (proc.stderr or "")
        return CompileResult(job, proc.returncode, output)
    except OSError as exc:
        return CompileResult(job, 127, f"{exc}\n")


def run_compiles(
    jobs: Sequence[CompileJob],
    *,
    workers: int,
    cwd: Path,
    env: dict,
    on_complete: Callable[[CompileResult, int], None] | None = None,
) -> list[CompileResult]:
    """Run compile jobs concurrently, returning results in submission order.

    ``on_complete`` is always invoked on the calling thread with the result and
    the 1-based completion count, keeping progress callbacks thread-safe.
    """
    job_list = list(jobs)
    if not job_list:
        return []
    if workers <= 1 or len(job_list) == 1:
        results = []
        for index, job in enumerate(job_list, start=1):
            result = _run_one(job, cwd, env)
            results.append(result)
            if on_complete:
                on_complete(result, index)
        return results

    ordered: list[CompileResult | None] = [None] * len(job_list)
    completed = 0
    with ThreadPoolExecutor(
        max_workers=workers, thread_name_prefix="osa-compile"
    ) as pool:
        futures = {
            pool.submit(_run_one, job, cwd, env): index
            for index, job in enumerate(job_list)
        }
        for future in as_completed(futures):
            index = futures[future]
            result = future.result()
            ordered[index] = result
            completed += 1
            if on_complete:
                on_complete(result, completed)
    return [result for result in ordered if result is not None]
