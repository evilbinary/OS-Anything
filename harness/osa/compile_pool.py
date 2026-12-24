# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-20

from __future__ import annotations

import hashlib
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


def _compile_cache_paths(
    command: Sequence[str], cwd: Path
) -> tuple[Path, Path, Path, Path] | None:
    """Return (source, object, depfile, marker) for cacheable C compiles."""
    try:
        source_index = command.index("-c")
        output_index = command.index("-o")
    except ValueError:
        return None
    if source_index + 1 >= len(command) or output_index + 1 >= len(command):
        return None
    source = Path(command[source_index + 1])
    output = Path(command[output_index + 1])
    if not source.is_absolute():
        source = cwd / source
    if not output.is_absolute():
        output = cwd / output
    if source.suffix.lower() != ".c" or output.suffix.lower() not in (".o", ".obj"):
        return None
    depfile = Path(str(output) + ".d")
    marker = Path(str(output) + ".cmd")
    return source, output, depfile, marker


def _command_signature(command: Sequence[str]) -> str:
    digest = hashlib.sha256()
    for arg in command:
        digest.update(str(arg).encode("utf-8"))
        digest.update(b"\0")
    try:
        compiler = Path(command[0])
        stat = compiler.stat()
        digest.update(f"{compiler}:{stat.st_size}:{stat.st_mtime_ns}".encode("utf-8"))
    except (OSError, IndexError):
        pass
    return digest.hexdigest()


def _depfile_dependencies(depfile: Path, cwd: Path) -> list[Path] | None:
    try:
        text = depfile.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return None
    text = text.replace("\\\r\n", " ").replace("\\\n", " ")
    separator = -1
    for index in range(len(text)):
        if text[index] == ":" and (index + 1 >= len(text) or text[index + 1].isspace()):
            # Skip a Windows drive letter colon at index 1 ("C:\...") unless
            # followed by whitespace (target separator is ": ").
            separator = index
            break
    if separator < 0:
        return None
    body = text[separator + 1 :]
    tokens: list[str] = []
    current: list[str] = []
    i = 0
    while i < len(body):
        ch = body[i]
        if ch == "\\" and i + 1 < len(body):
            nxt = body[i + 1]
            if nxt in " \t":
                current.append(nxt)
                i += 2
                continue
            if nxt in "\r\n":
                i += 2
                continue
        if ch.isspace():
            if current:
                tokens.append("".join(current))
                current = []
        else:
            current.append(ch)
        i += 1
    if current:
        tokens.append("".join(current))
    deps: list[Path] = []
    for token in tokens:
        path = Path(token)
        if not path.is_absolute():
            path = cwd / path
        deps.append(path)
    return deps or None


def _compile_cache_hit(
    cache: tuple[Path, Path, Path, Path], signature: str, cwd: Path
) -> bool:
    source, output, depfile, marker = cache
    try:
        if not output.is_file() or output.stat().st_size == 0:
            return False
        if marker.read_text(encoding="utf-8").strip() != signature:
            return False
        output_mtime = output.stat().st_mtime_ns
    except OSError:
        return False
    deps = _depfile_dependencies(depfile, cwd)
    if not deps:
        return False
    if source not in deps and source.resolve() not in deps:
        deps.append(source)
    for dep in deps:
        try:
            if dep.stat().st_mtime_ns > output_mtime:
                return False
        except OSError:
            return False
    return True


def _run_one(job: CompileJob, cwd: Path, env: dict) -> CompileResult:
    command = list(job.command)
    cache = _compile_cache_paths(command, cwd)
    signature = ""
    depfile: Path | None = None
    marker: Path | None = None
    if cache is not None:
        source, output, depfile, marker = cache
        signature = _command_signature(command)
        if _compile_cache_hit(cache, signature, cwd):
            return CompileResult(job, 0, "")
        command += ["-MMD", "-MF", str(depfile)]
    try:
        proc = subprocess.run(
            command,
            cwd=cwd,
            capture_output=True,
            text=True,
            env=env,
        )
        if (
            cache is not None
            and proc.returncode == 0
            and depfile is not None
            and marker is not None
            and depfile.is_file()
        ):
            try:
                marker.write_text(signature + "\n", encoding="utf-8")
            except OSError:
                pass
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
