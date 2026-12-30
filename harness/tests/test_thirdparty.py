# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-18

from __future__ import annotations

import hashlib
import io
import shutil
import tarfile
import tempfile
import threading
import unittest
import zipfile
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from osa import spec, thirdparty

ROOT = Path(__file__).resolve().parents[2]


def _sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _make_zip(path: Path, top: str, files: dict[str, bytes]) -> None:
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for rel, data in files.items():
            archive.writestr(f"{top}/{rel}" if top else rel, data)


def _make_tar_gz(path: Path, top: str, files: dict[str, bytes]) -> None:
    with tarfile.open(path, "w:gz") as archive:
        for rel, data in files.items():
            name = f"{top}/{rel}" if top else rel
            info = tarfile.TarInfo(name)
            info.size = len(data)
            info.mode = 0o644
            archive.addfile(info, io.BytesIO(data))


def _component(urls: list, sha256: str = "", strip: int = 1) -> dict:
    doc = {
        "third_party": {
            "urls": urls,
            "strip": strip,
        }
    }
    if sha256:
        doc["third_party"]["sha256"] = sha256
    return doc


class ThirdPartyTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="osa-thirdparty-"))
        self.addCleanup(lambda: shutil.rmtree(self.tmp, ignore_errors=True))
        self.component_dir = self.tmp / "components" / "thirdparty" / "demo"

    def test_schema_accepts_multiple_urls(self) -> None:
        doc = {
            "apiVersion": "osa/v0",
            "kind": "Component",
            "id": "demo",
            "role": "service",
            "version": "1.0.0",
            "description": "third-party demo",
            "author": "test",
            "license": "BSD-3-Clause",
            "language": "c",
            "targets": ["host"],
            "provides": [],
            "requires": [],
            "third_party": {
                "urls": [
                    "https://example.invalid/demo.zip",
                    {
                        "url": "https://mirror.invalid/demo.tar.gz",
                        "sha256": "a" * 64,
                        "strip": 0,
                    },
                ],
                "sha256": "b" * 64,
                "strip": 1,
                "patches": ["port/fix.patch"],
            },
            "implementations": {
                "default": {"source": "src/demo.c"},
            },
        }
        spec.validate_doc(ROOT, doc)

        doc["third_party"].pop("urls")
        with self.assertRaises(RuntimeError):
            spec.validate_doc(ROOT, doc)

    def test_fetch_zip_falls_back_to_second_url_and_caches(self) -> None:
        archive = self.tmp / "demo-1.0.zip"
        _make_zip(archive, "demo-1.0", {"hello.txt": b"hello third party\n"})
        sha = _sha256(archive)
        comp = _component(
            [
                (self.tmp / "missing.zip").as_uri(),
                {"url": archive.as_uri(), "sha256": sha},
            ]
        )
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual((extracted / "hello.txt").read_bytes(),
                         b"hello third party\n")
        marker = extracted / ".osa_third_party.json"
        self.assertTrue(marker.is_file())

        # Cache hit must not need the download source any more.
        archive.unlink()
        again = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual(again, extracted)
        resolved = spec.resolve_component_path(
            self.tmp,
            self.component_dir,
            comp,
            "$third_party/hello.txt",
        )
        self.assertEqual(resolved, extracted / "hello.txt")

    def test_fetch_falls_back_with_per_url_strip(self) -> None:
        # First mirror is missing, second zip has no top-level directory and
        # overrides the top-level strip=1 with strip=0.
        archive = self.tmp / "demo-flat.zip"
        _make_zip(archive, "", {"hello.txt": b"flat zip\n"})
        comp = _component(
            [
                (self.tmp / "missing.tar.gz").as_uri(),
                {
                    "url": archive.as_uri(),
                    "sha256": _sha256(archive),
                    "strip": 0,
                },
            ],
            strip=1,
        )
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual((extracted / "hello.txt").read_bytes(), b"flat zip\n")
        marker = extracted / ".osa_third_party.json"
        self.assertIn('"strip": 0', marker.read_text(encoding="utf-8"))

        # The cache key must depend on the per-URL strip as well.
        comp_strip = _component(
            [
                (self.tmp / "missing.tar.gz").as_uri(),
                {
                    "url": archive.as_uri(),
                    "sha256": _sha256(archive),
                    "strip": 1,
                },
            ],
            strip=1,
        )
        self.assertNotEqual(
            thirdparty._cache_dir(self.tmp, self.component_dir, comp),
            thirdparty._cache_dir(self.tmp, self.component_dir, comp_strip),
        )

    def test_fetch_applies_unified_patch(self) -> None:
        archive = self.tmp / "demo-patch.zip"
        _make_zip(archive, "demo-1.0", {"hello.txt": b"old line\n"})
        patch_dir = self.component_dir
        patch_dir.mkdir(parents=True, exist_ok=True)
        (patch_dir / "fix.patch").write_text(
            "--- a/hello.txt\n"
            "+++ b/hello.txt\n"
            "@@ -1 +1 @@\n"
            "-old line\n"
            "+patched line\n",
            encoding="utf-8",
        )
        comp = _component([archive.as_uri()], sha256=_sha256(archive))
        comp["third_party"]["patches"] = ["fix.patch"]
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual(
            (extracted / "hello.txt").read_text(encoding="utf-8"),
            "patched line\n",
        )

    def test_fetch_tar_gz_and_strip(self) -> None:
        archive = self.tmp / "demo.tar.gz"
        _make_tar_gz(
            archive,
            "demo-release",
            {"src/core/a.c": b"int a(void) { return 1; }\n"},
        )
        comp = _component([archive.as_uri()], sha256=_sha256(archive))
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertTrue((extracted / "src/core/a.c").is_file())

    def test_fetch_tar_ignores_symlink_members(self) -> None:
        archive = self.tmp / "symlink.tar.gz"
        with tarfile.open(archive, "w:gz") as tf:
            data = b"int ok(void) { return 1; }\n"
            info = tarfile.TarInfo("demo-1.0/src/ok.c")
            info.size = len(data)
            info.mode = 0o644
            tf.addfile(info, io.BytesIO(data))
            link = tarfile.TarInfo("demo-1.0/RELEASE-NOTES")
            link.type = tarfile.SYMTYPE
            link.linkname = "README"
            tf.addfile(link)
        comp = _component([archive.as_uri()], sha256=_sha256(archive))
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertTrue((extracted / "src" / "ok.c").is_file())
        self.assertFalse((extracted / "RELEASE-NOTES").exists())

    def test_fetch_overlay_merges_generated_files(self) -> None:
        archive = self.tmp / "overlay.tar.gz"
        _make_tar_gz(archive, "demo-1.0", {"src/keep.c": b"int keep;\n"})
        overlay = self.component_dir / "port" / "overlay"
        (overlay / "src" / "gen").mkdir(parents=True)
        (overlay / "src" / "gen" / "parser.c").write_text(
            "int generated;\n", encoding="utf-8"
        )
        comp = _component([archive.as_uri()], sha256=_sha256(archive))
        comp["third_party"]["overlay"] = ["port/overlay"]
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertTrue((extracted / "src" / "keep.c").is_file())
        self.assertEqual(
            (extracted / "src" / "gen" / "parser.c").read_text(encoding="utf-8"),
            "int generated;\n",
        )

    def test_fetch_over_http(self) -> None:
        archive = self.tmp / "http-demo.zip"
        _make_zip(archive, "http-demo", {"data.txt": b"via http\n"})

        class QuietHandler(SimpleHTTPRequestHandler):
            def log_message(self, fmt, *args):
                return

        handler = partial(QuietHandler, directory=str(self.tmp))
        server = ThreadingHTTPServer(("127.0.0.1", 0), handler)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(server.shutdown)
        self.addCleanup(server.server_close)
        url = f"http://127.0.0.1:{server.server_port}/{archive.name}"
        comp = _component([url], sha256=_sha256(archive))
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual((extracted / "data.txt").read_bytes(), b"via http\n")

    def test_sha_mismatch_reports_error(self) -> None:
        archive = self.tmp / "bad.zip"
        _make_zip(archive, "bad-1.0", {"x.txt": b"x"})
        comp = _component([archive.as_uri()], sha256="0" * 64)
        with self.assertRaises(RuntimeError) as ctx:
            thirdparty.ensure_component_source(
                self.tmp, comp, self.component_dir
            )
        self.assertIn("sha256 mismatch", str(ctx.exception))

    def test_fetch_local_directory_applies_patch_and_caches(self) -> None:
        source = self.tmp / "local-demo"
        (source / "src").mkdir(parents=True)
        (source / "src" / "hello.c").write_text(
            "int old(void) { return 0; }\n", encoding="utf-8"
        )
        (source / ".git").mkdir()
        (source / ".git" / "HEAD").write_text("ref: refs/heads/main\n")
        (source / "build").mkdir()
        (source / "build" / "artifact.o").write_bytes(b"obj")
        self.component_dir.mkdir(parents=True, exist_ok=True)
        (self.component_dir / "fix.patch").write_text(
            "--- a/src/hello.c\n"
            "+++ b/src/hello.c\n"
            "@@ -1 +1 @@\n"
            "-int old(void) { return 0; }\n"
            "+int patched(void) { return 1; }\n",
            encoding="utf-8",
        )
        comp = _component([str(source)], strip=1)
        comp["third_party"]["patches"] = ["fix.patch"]
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertIn(
            "int patched(void)",
            (extracted / "src" / "hello.c").read_text(encoding="utf-8"),
        )
        self.assertFalse((extracted / ".git").exists())
        self.assertFalse((extracted / "build").exists())
        marker = (extracted / ".osa_third_party.json").read_text(encoding="utf-8")
        self.assertIn('"local_dir"', marker)

        shutil.rmtree(source)
        again = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual(again, extracted)

    def test_relative_local_directory_resolves_against_root(self) -> None:
        source = self.tmp / "components" / "thirdparty" / "demo" / "source"
        source.mkdir(parents=True)
        (source / "hello.txt").write_text("relative local dir\n", encoding="utf-8")
        comp = _component(["components/thirdparty/demo/source"], strip=0)
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual(
            (extracted / "hello.txt").read_text(encoding="utf-8"),
            "relative local dir\n",
        )

    def test_local_directory_missing_falls_back_to_archive(self) -> None:
        archive = self.tmp / "fallback.zip"
        _make_zip(archive, "fallback-1.0", {"data.txt": b"archive\n"})
        comp = _component(
            [
                str(self.tmp / "missing-local-dir"),
                {"url": archive.as_uri(), "sha256": _sha256(archive)},
            ]
        )
        extracted = thirdparty.ensure_component_source(
            self.tmp, comp, self.component_dir
        )
        self.assertEqual((extracted / "data.txt").read_bytes(), b"archive\n")

    def test_local_directory_rejects_sha256(self) -> None:
        source = self.tmp / "local-sha"
        source.mkdir()
        (source / "data.txt").write_bytes(b"x")
        comp = _component([source.as_uri()], sha256="a" * 64)
        with self.assertRaises(RuntimeError) as ctx:
            thirdparty.ensure_component_source(
                self.tmp, comp, self.component_dir
            )
        self.assertIn("local directory", str(ctx.exception))


if __name__ == "__main__":
    unittest.main()
