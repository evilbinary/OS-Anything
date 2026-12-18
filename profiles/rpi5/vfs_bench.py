#!/usr/bin/env python3
# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-19
"""Benchmark VFS read/write throughput through the rpi5 dev HTTP service.

Examples:
  python3 profiles/rpi5/vfs_bench.py
  python3 profiles/rpi5/vfs_bench.py --host 192.168.1.250 --sizes 4096,65536,1048576
  python3 profiles/rpi5/vfs_bench.py --file /fat/vfs_bench.bin --new-file
"""

from __future__ import annotations

import argparse
import hashlib
import http.client
import os
import sys
import time


def http_request(host: str, port: int, method: str, path: str,
                 body: bytes | None = None, timeout: float = 120.0):
    conn = http.client.HTTPConnection(host, port, timeout=timeout)
    headers = {}
    if body is not None:
        headers["Content-Length"] = str(len(body))
        headers["Content-Type"] = "application/octet-stream"
    t0 = time.perf_counter()
    try:
        conn.request(method, path, body=body, headers=headers)
        resp = conn.getresponse()
        data = resp.read()
        status = resp.status
    finally:
        conn.close()
    elapsed = time.perf_counter() - t0
    return status, data, elapsed


def format_rate(nbytes: int, seconds: float) -> str:
    if seconds <= 0:
        seconds = 1e-9
    return f"{nbytes / 1024.0 / 1024.0 / seconds:.2f} MiB/s"


def parse_sizes(text: str) -> list[int]:
    sizes = []
    for item in text.split(","):
        item = item.strip().lower()
        if not item:
            continue
        scale = 1
        if item.endswith("k"):
            scale = 1024
            item = item[:-1]
        elif item.endswith("m"):
            scale = 1024 * 1024
            item = item[:-1]
        sizes.append(int(item, 0) * scale)
    return sizes


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", default="192.168.1.250")
    parser.add_argument("--port", type=int, default=9004)
    parser.add_argument("--file", default="/fat/vfs_bench.bin")
    parser.add_argument("--sizes", default="4096,65536,262144,1048576")
    parser.add_argument("--timeout", type=float, default=120.0)
    parser.add_argument("--new-file", action="store_true",
                        help="use a new path per size (tests FAT create)")
    parser.add_argument("--keep", action="store_true",
                        help="keep the last uploaded file on the target")
    args = parser.parse_args()

    sizes = parse_sizes(args.sizes)
    if not sizes:
        print("no sizes given", file=sys.stderr)
        return 2

    print(f"target http://{args.host}:{args.port}{args.file}")
    failures = 0
    failed_sizes = 0
    for size in sizes:
        data = os.urandom(size)
        digest = hashlib.md5(data).hexdigest()
        path = args.file
        if args.new_file:
            stem, ext = os.path.splitext(args.file)
            path = f"{stem}_{size}{ext}"

        status, body, elapsed = http_request(
            args.host, args.port, "PUT", path, data, args.timeout)
        put_ok = status == 200 and digest.encode() in body
        print(f"PUT {size:>9d} B  status={status}  {elapsed:8.3f}s  "
              f"{format_rate(size, elapsed)}  md5={digest}")
        size_failed = False
        if not put_ok:
            failures += 1
            size_failed = True
            print(f"  error: response={body[:120]!r}")

        status, body, elapsed = http_request(
            args.host, args.port, "GET", path, None, args.timeout)
        recv_digest = hashlib.md5(body).hexdigest() if status == 200 else "-"
        get_ok = status == 200 and recv_digest == digest
        print(f"GET {size:>9d} B  status={status}  {elapsed:8.3f}s  "
              f"{format_rate(len(body), elapsed)}  md5={recv_digest}")
        if not get_ok:
            failures += 1
            size_failed = True
            print(f"  error: got {len(body)} bytes")

        md5_path = "/md5/" + (path if path.startswith("/") else "/" + path)
        status, body, elapsed = http_request(
            args.host, args.port, "GET", md5_path, None, args.timeout)
        text = body.decode("utf-8", "replace")
        endpoint_ok = status == 200 and f"md5={digest}" in text
        print(f"MD5 {size:>9d} B  status={status}  {elapsed:8.3f}s  "
              f"{text.strip().replace(chr(10), ' ')}")
        if not endpoint_ok:
            failures += 1
            size_failed = True
        if size_failed:
            failed_sizes += 1

    if not args.keep and not args.new_file:
        try:
            data = b"x"
            http_request(args.host, args.port, "PUT", args.file, data,
                         args.timeout)
        except Exception:
            pass
    print(f"done: {len(sizes) - failed_sizes}/{len(sizes)} sizes passed, "
          f"failed_checks={failures}")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
