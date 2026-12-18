# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

from __future__ import annotations

import json
import os
import signal
import subprocess
import threading
import time
from pathlib import Path

from . import ext2_image, util


def _kill_tree(proc: subprocess.Popen) -> None:
    if os.name == "nt":
        subprocess.run(
            ["taskkill", "/PID", str(proc.pid), "/T", "/F"],
            capture_output=True,
            text=True,
        )
        return
    # The run script starts QEMU as a child.  Kill the whole process group so
    # QEMU releases the captured stdout pipe; terminating only the shell would
    # leave the pipe open and the follow-up communicate() would block forever.
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        proc.wait(timeout=5)


def _run_script(
    script: Path,
    cwd: Path,
    timeout: int,
    stdin_text: str | None = None,
    input_delay: float = 0.0,
) -> str:
    if os.name == "nt":
        command = ["cmd", "/c", str(script)]
    else:
        command = ["sh", str(script)]
    proc = subprocess.Popen(
        command,
        cwd=cwd,
        stdin=subprocess.PIPE if stdin_text else subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        start_new_session=os.name != "nt",
    )
    chunks: list[bytes] = []

    def drain_output() -> None:
        stream = proc.stdout
        if stream is None:
            return
        fd = stream.fileno()
        while True:
            try:
                data = os.read(fd, 4096)
            except OSError:
                break
            if not data:
                break
            chunks.append(data)

    reader = threading.Thread(target=drain_output, daemon=True)
    reader.start()
    if stdin_text:
        time.sleep(input_delay)
        closed = False
        for line in stdin_text.splitlines():
            # Trickle characters below the PL011 16-byte RX FIFO depth.  A
            # whole-line write can overflow the UART FIFO when the guest
            # console task is busy with other IPC and drop input bytes.
            for ch in line + "\n":
                try:
                    proc.stdin.write(ch.encode("utf-8"))
                    proc.stdin.flush()
                except (BrokenPipeError, OSError):
                    closed = True
                    break
                time.sleep(0.01)
            if closed:
                break
            time.sleep(0.05)
    try:
        proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        _kill_tree(proc)
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            pass
    reader.join(timeout=5)
    output = b"".join(chunks).decode("utf-8", errors="replace")
    return output.replace("\r\n", "\n").replace("\r", "\n")


def _run_command(script: Path) -> list[str]:
    if os.name == "nt":
        return ["cmd", "/c", str(script)]
    return ["sh", str(script)]


def run_interactive(image_dir: Path) -> dict:
    """Build image session that keeps the caller's terminal attached.

    Unlike verify_image(), this does not capture QEMU output and does not
    impose a verification timeout. The generated run script uses
    ``-serial mon:stdio`` so the QEMU escape sequence (Ctrl-A x) can quit.
    """
    image_dir = Path(image_dir).resolve()
    manifest_path = image_dir / "manifest.yml"
    if not manifest_path.is_file():
        return util.fail(
            "run", "OA_NOT_FOUND", f"manifest not found: {manifest_path}"
        )

    manifest = util.load_yaml(manifest_path)
    script_name = manifest.get("run") or "run-qemu.sh"
    script = image_dir / str(script_name).replace("\\", "/")
    if not script.is_file():
        return util.fail("run", "OA_NOT_FOUND", f"run script not found: {script}")

    try:
        code = subprocess.run(_run_command(script), cwd=image_dir).returncode
    except KeyboardInterrupt:
        code = 130

    data = {
        "summary": f"interactive image session ended (exit {code})",
        "code": code,
        "image_dir": str(image_dir),
        "run": str(script),
    }
    if code == 0:
        return util.envelope(True, "run", data=data)
    return util.envelope(
        False,
        "run",
        data=data,
        error={
            "code": "OA_RUN_FAILED",
            "message": f"interactive image session ended with exit code {code}",
            "fix": "run the image script directly to see the shell exit status",
        },
    )


def _export_artifacts(image_dir: Path, manifest: dict, verify: dict) -> list[dict]:
    specs = verify.get("artifacts") or []
    exported: list[dict] = []
    if not specs:
        return exported
    run_cfg = manifest.get("run_config") or {}
    disks = run_cfg.get("disks") or []
    root = image_dir.resolve()
    for spec in specs:
        if not isinstance(spec, dict):
            continue
        guest_path = str(spec.get("path") or "")
        output = str(spec.get("output") or "")
        if not guest_path or not output:
            continue
        disk_id = spec.get("disk")
        chosen = None
        base_lba = ext2_image.BASE_LBA
        for disk in disks:
            if not isinstance(disk, dict):
                continue
            if disk_id and str(disk.get("id")) != str(disk_id):
                continue
            for fmt in disk.get("formats") or []:
                if isinstance(fmt, dict) and str(fmt.get("type")) == "ext2":
                    chosen = disk
                    base_lba = int(fmt.get("lba") or base_lba)
                    break
            if chosen is not None:
                break
        if chosen is None:
            raise RuntimeError(
                f"artifact {guest_path}: system has no ext2 disk format"
            )
        disk_path = (image_dir / str(chosen.get("file") or "disk.img")).resolve()
        try:
            disk_path.relative_to(root)
        except ValueError as exc:
            raise RuntimeError(f"artifact disk escapes image dir: {disk_path}") from exc
        rel = Path(output.replace("\\", "/"))
        if rel.is_absolute() or ".." in rel.parts:
            raise RuntimeError(f"artifact output path is unsafe: {output}")
        out_path = (image_dir / rel).resolve()
        try:
            out_path.relative_to(root)
        except ValueError as exc:
            raise RuntimeError(f"artifact output escapes image dir: {output}") from exc
        data = ext2_image.read_file(disk_path, guest_path, base_lba)
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_bytes(data)
        exported.append(
            {
                "path": guest_path,
                "output": rel.as_posix(),
                "file": str(out_path),
                "bytes": len(data),
            }
        )
    return exported


def verify_image(image_dir: Path) -> dict:
    image_dir = Path(image_dir).resolve()
    manifest_path = image_dir / "manifest.yml"
    if not manifest_path.is_file():
        return util.fail("verify-image", "OA_NOT_FOUND", f"manifest not found: {manifest_path}")

    manifest = util.load_yaml(manifest_path)
    verify = manifest.get("verify") or {}
    if verify.get("kind") != "image":
        root = util.repo_root(image_dir)
        profile = root / "profiles" / str(manifest.get("system") or "") / "system.yml"
        if profile.is_file():
            verify = util.load_yaml(profile).get("verify") or {}
    if verify.get("kind") != "image":
        return util.fail(
            "verify-image",
            "OA_TEST_REQUIRED",
            "system verify.kind is not image",
            "add verify: { kind: image, expect: [...] } to the profile",
        )
    expect = verify.get("expect") or []
    if not expect:
        return util.fail("verify-image", "OA_TEST_REQUIRED", "verify.expect is empty")

    script_name = manifest.get("run") or "run-qemu.sh"
    script = image_dir / str(script_name).replace("\\", "/")
    if not script.is_file():
        return util.fail("verify-image", "OA_NOT_FOUND", f"run script not found: {script}")

    timeout = int(verify.get("timeout") or 45)
    stdin_text = verify.get("input")
    input_delay = float(verify.get("input_delay") or 3.0)
    output = _run_script(
        script,
        image_dir,
        timeout,
        stdin_text=stdin_text if isinstance(stdin_text, str) and stdin_text else None,
        input_delay=input_delay,
    )
    log_path = image_dir / "verify-image.log"
    log_path.write_text(output, encoding="utf-8")

    missing = [pattern for pattern in expect if pattern not in output]
    artifacts: list[dict] = []
    artifact_error = ""
    if not missing:
        try:
            artifacts = _export_artifacts(image_dir, manifest, verify)
        except Exception as exc:
            artifact_error = str(exc)
    ok = not missing and not artifact_error
    suites = [
        {
            "id": "system/image",
            "kind": "boot",
            "ok": ok,
            "metrics": {
                "expect": len(expect),
                "missing": len(missing),
                "artifacts": len(artifacts),
            },
            "evidence": [log_path.name],
            "message": "passed"
            if ok
            else (
                "artifact export failed: " + artifact_error
                if artifact_error
                else "missing: " + ", ".join(missing)
            ),
        }
    ]
    doc = {
        "apiVersion": "osa/v0",
        "run_id": util.new_run_id(),
        "seed": manifest.get("system"),
        "ok": ok,
        "suites": suites,
        "artifacts": artifacts,
        "verify": str(image_dir / "verify-image.json"),
    }
    (image_dir / "verify-image.json").write_text(
        json.dumps(doc, ensure_ascii=False, indent=2), encoding="utf-8"
    )

    data = {
        "summary": f"verify-image: {len(expect) - len(missing)}/{len(expect)} expectations",
        "ok": ok,
        "missing": missing,
        "artifacts": artifacts,
        "log": str(log_path),
        "verify": doc["verify"],
        "suites": suites,
    }
    if ok:
        return util.envelope(True, "verify-image", run_id=doc["run_id"], data=data)
    return util.envelope(
        False,
        "verify-image",
        run_id=doc["run_id"],
        data=data,
        error={
            "code": "OA_VERIFY_FAILED",
            "message": (
                "artifact export failed: " + artifact_error
                if artifact_error
                else "missing output: " + ", ".join(missing)
            ),
            "fix": "inspect verify-image.log",
        },
    )
