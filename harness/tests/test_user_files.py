# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-25

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa.families.firmware_image import _expand_user_files


class UserFilesTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="osa-userfiles-"))
        self.addCleanup(lambda: shutil.rmtree(self.tmp, ignore_errors=True))
        self.pkg = self.tmp / "src" / "pkg"
        (self.pkg / "sub").mkdir(parents=True)
        (self.pkg / "a.txt").write_text("a", encoding="utf-8")
        (self.pkg / "sub" / "b.txt").write_text("b", encoding="utf-8")
        self.single = self.tmp / "single.txt"
        self.single.write_text("one", encoding="utf-8")

    def test_source_dir_and_source_folder_expand_recursively(self) -> None:
        files = [
            {"path": "apps/pkg", "source_dir": str(self.pkg)},
            {"path": "apps/auto", "source": str(self.pkg)},
            {"path": "apps/one.txt", "source": str(self.single)},
            {"path": "tmp/.keep", "text": ""},
        ]
        out = dict(_expand_user_files(self.tmp, {}, files))
        self.assertEqual(
            out,
            {
                "apps/pkg/a.txt": b"a",
                "apps/pkg/sub/b.txt": b"b",
                "apps/auto/a.txt": b"a",
                "apps/auto/sub/b.txt": b"b",
                "apps/one.txt": b"one",
                "tmp/.keep": b"",
            },
        )

    def test_relative_source_dir_resolves_against_root(self) -> None:
        out = dict(
            _expand_user_files(
                self.tmp,
                {},
                [
                    {"path": "apps/pkg", "source_dir": "src/pkg"},
                    {"path": "apps/file.txt", "source": "single.txt"},
                ],
            )
        )
        self.assertEqual(
            out,
            {
                "apps/pkg/a.txt": b"a",
                "apps/pkg/sub/b.txt": b"b",
                "apps/file.txt": b"one",
            },
        )

    def test_missing_source_raises(self) -> None:
        with self.assertRaisesRegex(RuntimeError, "user_files source not found"):
            _expand_user_files(
                self.tmp, {}, [{"path": "x", "source": "missing-path"}]
            )
        with self.assertRaisesRegex(
            RuntimeError, "user_files source_dir not found"
        ):
            _expand_user_files(
                self.tmp, {}, [{"path": "x", "source_dir": "missing-dir"}]
            )


if __name__ == "__main__":
    unittest.main()
