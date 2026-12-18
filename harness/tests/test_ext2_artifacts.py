# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-18

from __future__ import annotations

import shutil
import tempfile
import unittest
from pathlib import Path

from osa import ext2_image, image_verifier


class Ext2ArtifactTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = Path(tempfile.mkdtemp(prefix="osa-ext2-"))
        self.addCleanup(lambda: shutil.rmtree(self.tmp, ignore_errors=True))
        self.disk = self.tmp / "disk.img"
        self.base_lba = 2048
        ext2_image.format_disk(self.disk, self.base_lba)

    def test_read_file_returns_installed_small_and_indirect_files(self) -> None:
        small = b"PNG-like screenshot bytes\n" * 16
        large = bytes(range(256)) * 600  # > 12 direct blocks
        ext2_image.install_file(self.disk, "ui.ppm", small, self.base_lba)
        ext2_image.install_file(self.disk, "big.bin", large, self.base_lba)

        self.assertEqual(
            ext2_image.read_file(self.disk, "/ext2/ui.ppm", self.base_lba), small
        )
        self.assertEqual(
            ext2_image.read_file(self.disk, "/ext2/big.bin", self.base_lba), large
        )
        self.assertEqual(
            ext2_image.read_file(self.disk, "/ext2/hello.txt", self.base_lba),
            b"hello from ext2\n",
        )

    def test_read_file_missing_path_fails(self) -> None:
        with self.assertRaises(FileNotFoundError):
            ext2_image.read_file(self.disk, "/ext2/missing.png", self.base_lba)

    def test_export_artifacts_copies_guest_file_to_image_dir(self) -> None:
        payload = b"P6\n320 180\n255\n" + bytes([1, 2, 3]) * 16
        ext2_image.install_file(self.disk, "yui-ui.ppm", payload, self.base_lba)
        manifest = {
            "run_config": {
                "disks": [
                    {
                        "id": "blk",
                        "file": "disk.img",
                        "formats": [
                            {"type": "oafs2", "lba": 1024},
                            {"type": "ext2", "lba": self.base_lba},
                        ],
                    }
                ]
            }
        }
        verify = {
            "artifacts": [
                {"path": "/ext2/yui-ui.ppm", "output": "shots/yui-preview.ppm"}
            ]
        }
        exported = image_verifier._export_artifacts(self.tmp, manifest, verify)
        self.assertEqual(len(exported), 1)
        self.assertEqual(exported[0]["bytes"], len(payload))
        out = self.tmp / "shots" / "yui-preview.ppm"
        self.assertEqual(out.read_bytes(), payload)

    def test_export_artifacts_rejects_unsafe_output(self) -> None:
        manifest = {
            "run_config": {
                "disks": [
                    {
                        "file": "disk.img",
                        "formats": [{"type": "ext2", "lba": self.base_lba}],
                    }
                ]
            }
        }
        verify = {
            "artifacts": [
                {"path": "/ext2/hello.txt", "output": "../escape.txt"},
            ]
        }
        with self.assertRaises(RuntimeError):
            image_verifier._export_artifacts(self.tmp, manifest, verify)


if __name__ == "__main__":
    unittest.main()
