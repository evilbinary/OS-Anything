# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-16

from __future__ import annotations

import hashlib
import io
import json
import os
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from osa import hub, packager, screenshot

ROOT = Path(__file__).resolve().parents[2]


class PackagerTest(unittest.TestCase):
    def _env(self) -> dict:
        env = os.environ.copy()
        harness = str(ROOT / "harness")
        env["PYTHONPATH"] = harness + os.pathsep + env.get("PYTHONPATH", "")
        env.pop("OA_ROOT", None)
        return env

    def test_directory_package_and_rebuild(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            bundle = tmp / "learning-os-src"
            result = packager.package_system(
                ROOT,
                ROOT / "profiles" / "learning-os-host" / "system.yml",
                bundle,
            )
            self.assertEqual(result["format"], "directory")
            self.assertEqual(result["profile"], "profiles/learning-os-host/system.yml")
            self.assertIn("core/sched", result["components"])
            self.assertIn("core/paging", result["components"])
            self.assertFalse((bundle / "package.yml").exists())
            self.assertTrue((bundle / "profiles" / "learning-os-host" / "system.yml").is_file())
            self.assertFalse((bundle / "components" / "user" / "args").exists())

            proc = subprocess.run(
                [
                    sys.executable,
                    "-m",
                    "osa",
                    "build",
                    "--system",
                    str(bundle / "profiles" / "learning-os-host" / "system.yml"),
                    "--json",
                ],
                cwd=tmp,
                env=self._env(),
                capture_output=True,
                text=True,
                timeout=180,
            )
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            payload = json.loads(proc.stdout)
            self.assertTrue(payload["ok"])
            build = payload["data"]["build"]
            self.assertTrue(build["ok"])
            self.assertTrue((Path(build["sim_dir"]) / "manifest.yml").is_file())

            batch_hub = tmp / "batch-hub"
            batch = packager.package_all(bundle, "all", output_dir=batch_hub)
            self.assertTrue(batch["ok"], batch.get("errors"))
            self.assertEqual(batch["count"], 4)
            self.assertEqual(len(list(batch_hub.glob("*.tar.gz"))), 4)
            self.assertEqual(len(list(batch_hub.glob("*.sha256"))), 4)

    def test_archive_and_hub_listing(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            hub_dir = tmp / "hub"
            hub_dir.mkdir()
            archive = hub_dir / "learning-os-0.1.0-src.tar.gz"
            result = packager.package_system(
                ROOT,
                ROOT / "profiles" / "learning-os-host" / "system.yml",
                archive,
            )
            self.assertEqual(result["format"], "tar.gz")
            self.assertTrue(archive.is_file())
            with tarfile.open(archive, "r:gz") as tar:
                names = tar.getnames()
            self.assertIn(
                "learning-os-0.1.0-src/profiles/learning-os-host/system.yml",
                names,
            )
            self.assertFalse(any(name.endswith("/package.yml") for name in names))
            self.assertTrue(any("/components/core/sched/component.yml" in name for name in names))

            listing = hub.list_hub(tmp)
            self.assertEqual(listing["count"], 1)
            item = listing["packages"][0]
            self.assertEqual(item["kind"], "System")
            self.assertEqual(item["system"], "learning-os")
            self.assertEqual(item["version"], "0.1.0")
            self.assertEqual(item["target"], "host")
            self.assertIn("只读论文", item["description"])
            self.assertIn("profiles/learning-os-host/system.yml", item["profile"])
            self.assertGreater(item["size"], 0)
            self.assertIn("learning-os@0.1.0", listing["summary"])
            self.assertEqual(
                hub.list_hub(tmp, query="只读", kind="component")["count"], 0
            )
            self.assertEqual(
                hub.list_hub(tmp, query="learning", kind="system")["count"], 1
            )
            info = hub.package_info(tmp, "learning-os-0.1.0-src.tar.gz")
            self.assertEqual(info["package"]["kind"], "System")
            self.assertTrue(info["checksum"]["ok"])
            verified = hub.verify_hub(tmp)
            self.assertTrue(verified["ok"])
            self.assertEqual(verified["count"], 1)

            default = packager.default_output_path(
                ROOT, ROOT / "profiles" / "learning-os-host" / "system.yml"
            )
            self.assertEqual(default, ROOT / "hub" / "learning-os-0.1.0-src.tar.gz")

    def test_hub_index_for_static_site(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            hub_dir = tmp / "hub"
            hub_dir.mkdir()
            system_archive = hub_dir / "learning-os-0.1.0-src.tar.gz"
            component_archive = hub_dir / "hello-service-0.1.0-src.tar.gz"
            packager.package_system(
                ROOT,
                ROOT / "profiles" / "learning-os-host" / "system.yml",
                system_archive,
            )
            packager.package_component(ROOT, "hello-service", component_archive)

            index = hub.build_index(tmp)
            self.assertEqual(index["schema"], 1)
            self.assertEqual(index["repository"], hub.DEFAULT_HUB_REPO)
            self.assertEqual(
                index["source_repository"], hub.DEFAULT_SOURCE_REPO
            )
            self.assertEqual(
                index["counts"], {"total": 2, "system": 1, "component": 1}
            )
            with mock.patch.dict(
                os.environ,
                {
                    "OSA_HUB_REPO": "https://example.test/hub.git",
                    "OSA_SOURCE_REPO": "https://example.test/source.git",
                },
            ):
                from_env = hub.build_index(tmp)
                self.assertEqual(
                    from_env["repository"], "https://example.test/hub.git"
                )
                self.assertEqual(
                    from_env["source_repository"],
                    "https://example.test/source.git",
                )
                explicit = hub.build_index(
                    tmp,
                    repo="https://example.test/explicit.git",
                    source_repo="https://example.test/explicit-src.git",
                )
                self.assertEqual(
                    explicit["repository"], "https://example.test/explicit.git"
                )
                self.assertEqual(
                    explicit["source_repository"],
                    "https://example.test/explicit-src.git",
                )
            by_package = {item["package"]: item for item in index["packages"]}
            system = by_package["learning-os-0.1.0-src.tar.gz"]
            self.assertEqual(system["name"], "learning-os")
            self.assertEqual(system["version"], "0.1.0")
            self.assertEqual(system["target"], "host")
            self.assertEqual(system["download"], "learning-os-0.1.0-src.tar.gz")
            self.assertEqual(
                system["checksum"], "learning-os-0.1.0-src.tar.gz.sha256"
            )
            self.assertTrue(system["checksum_ok"])
            self.assertEqual(len(system["sha256"]), 64)
            self.assertEqual(system["profile"], "profiles/learning-os-host/system.yml")
            self.assertEqual(system["source_path"], "profiles/learning-os-host")
            self.assertEqual(system["binaries"], [])

            component = by_package["hello-service-0.1.0-src.tar.gz"]
            self.assertEqual(component["component"], "hello-service")
            self.assertEqual(component["provides"], ["hello.v1"])
            self.assertEqual(
                component["source_path"], "components/services/hello-service"
            )
            self.assertEqual(
                component["install_command"], "osa install hello-service@0.1.0"
            )
            self.assertIn("host", component["targets"])
            self.assertTrue(component["checksum_ok"])

            written = hub.write_index(tmp)
            index_path = hub_dir / "index.json"
            self.assertEqual(Path(written["output"]), index_path)
            self.assertTrue(index_path.is_file())
            on_disk = json.loads(index_path.read_text(encoding="utf-8"))
            self.assertEqual(on_disk["counts"]["total"], 2)
            # The index itself must not be treated as a package.
            self.assertEqual(hub.list_hub(tmp)["count"], 2)

    def test_hub_index_extracts_preview_images(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            hub_dir = tmp / "hub"
            package = hub_dir / "demo-0.1.0-src"
            profile = package / "profiles" / "demo"
            (profile / "images").mkdir(parents=True)
            (profile / "system.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: System\n"
                "metadata:\n"
                "  name: demo\n"
                "  version: 0.1.0\n"
                "  description: demo\n"
                "  preview: images/cover.png\n"
                "  author: test\n"
                "  license: Apache-2.0\n"
                "family: microkernel@0.1\n"
                "target: host\n"
                "verify:\n"
                "  kind: sim\n",
                encoding="utf-8",
            )
            image = b"\x89PNG\r\n\x1a\npreview"
            (profile / "images" / "cover.png").write_bytes(image)

            component = hub_dir / "comp-demo"
            component_dir = component / "components" / "demo" / "widget"
            (component_dir / "src").mkdir(parents=True)
            (component_dir / "component.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: Component\n"
                "id: widget\n"
                "role: driver\n"
                "version: 0.1.0\n"
                "description: demo\n"
                "preview: preview.png\n"
                "author: test\n"
                "license: Apache-2.0\n"
                "language: c\n"
                "targets: [host]\n"
                "provides: []\n"
                "requires: []\n"
                "implementations:\n"
                "  default:\n"
                "    source: src/widget.c\n",
                encoding="utf-8",
            )
            (component_dir / "src" / "widget.c").write_text(
                "int widget(void) { return 0; }\n", encoding="utf-8"
            )
            (component_dir / "preview.png").write_bytes(image)

            previews = hub_dir / "previews"
            previews.mkdir()
            (previews / "stale.png").write_bytes(b"old")

            index = hub.build_index(tmp)
            by_package = {item["package"]: item for item in index["packages"]}
            system = by_package["demo-0.1.0-src"]
            self.assertEqual(system["preview"], "previews/demo-0.1.0-src.png")
            self.assertEqual((hub_dir / system["preview"]).read_bytes(), image)
            component_entry = by_package["comp-demo"]
            self.assertEqual(
                component_entry["preview"], "previews/comp-demo.png"
            )
            self.assertEqual(
                (hub_dir / component_entry["preview"]).read_bytes(), image
            )
            self.assertFalse((previews / "stale.png").exists())
            # previews/ must not be listed as a package.
            self.assertEqual(hub.list_hub(tmp)["count"], 2)

    def test_hub_index_extracts_multiple_previews(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            hub_dir = tmp / "hub"

            # Explicit ordered list (local files + external URL) on a system.
            system_pkg = hub_dir / "multi-0.1.0-src"
            profile = system_pkg / "profiles" / "multi"
            (profile / "images").mkdir(parents=True)
            (profile / "system.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: System\n"
                "metadata:\n"
                "  name: multi\n"
                "  version: 0.1.0\n"
                "  description: multi preview\n"
                "  previews:\n"
                "    - images/first.png\n"
                "    - images/second.jpg\n"
                "    - https://example.com/third.webp\n"
                "  author: test\n"
                "  license: Apache-2.0\n"
                "family: baremetal@0.1\n"
                "target: metal\n",
                encoding="utf-8",
            )
            first = b"\x89PNG\r\n\x1a\nfirst"
            second = b"\xff\xd8\xff\xe0second"
            (profile / "images" / "first.png").write_bytes(first)
            (profile / "images" / "second.jpg").write_bytes(second)

            # Auto-discovery from preview*/cover*/screenshot* and previews/.
            component_pkg = hub_dir / "auto-comp"
            component_dir = (
                component_pkg / "components" / "demo" / "widget"
            )
            (component_dir / "previews").mkdir(parents=True)
            (component_dir / "component.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: Component\n"
                "id: widget\n"
                "role: driver\n"
                "version: 0.1.0\n"
                "description: auto preview\n"
                "author: test\n"
                "license: Apache-2.0\n"
                "language: c\n"
                "targets: [metal]\n"
                "provides: []\n"
                "requires: []\n"
                "implementations:\n"
                "  default:\n"
                "    source: src/widget.c\n",
                encoding="utf-8",
            )
            (component_dir / "preview.png").write_bytes(b"p1")
            (component_dir / "preview-2.png").write_bytes(b"p2")
            (component_dir / "cover.jpg").write_bytes(b"cover")
            (component_dir / "screenshot.png").write_bytes(b"shot")
            (component_dir / "previews" / "extra.png").write_bytes(b"extra")
            (component_dir / "notes.txt").write_text("ignored", encoding="utf-8")

            # Archive package with auto-discovered previews.
            archive = hub_dir / "arch-0.1.0-src.tar.gz"
            system_yml = (
                "apiVersion: osa/v0\n"
                "kind: System\n"
                "metadata:\n"
                "  name: arch\n"
                "  version: 0.1.0\n"
                "  description: archive previews\n"
                "  author: test\n"
                "  license: Apache-2.0\n"
                "family: baremetal@0.1\n"
                "target: qemu\n"
            ).encode("utf-8")
            with tarfile.open(archive, "w:gz") as tar:
                for name, data in (
                    ("profiles/arch/system.yml", system_yml),
                    ("profiles/arch/preview-1.png", b"a1"),
                    ("profiles/arch/preview-2.jpg", b"a2"),
                    ("profiles/arch/previews/extra.webp", b"a3"),
                    ("profiles/arch/cover.png", b"ac"),
                ):
                    info = tarfile.TarInfo(name)
                    info.size = len(data)
                    tar.addfile(info, io.BytesIO(data))
            digest = hashlib.sha256(archive.read_bytes()).hexdigest()
            (hub_dir / f"{archive.name}.sha256").write_text(
                f"{digest}  {archive.name}\n", encoding="utf-8"
            )

            previews = hub_dir / "previews"
            previews.mkdir()
            (previews / "stale.png").write_bytes(b"old")

            index = hub.build_index(tmp)
            by_package = {item["package"]: item for item in index["packages"]}

            system = by_package["multi-0.1.0-src"]
            self.assertEqual(
                system["previews"],
                [
                    "previews/multi-0.1.0-src.png",
                    "previews/multi-0.1.0-src-2.jpg",
                    "https://example.com/third.webp",
                ],
            )
            self.assertEqual(system["preview"], system["previews"][0])
            self.assertEqual((hub_dir / system["previews"][0]).read_bytes(), first)
            self.assertEqual((hub_dir / system["previews"][1]).read_bytes(), second)

            component = by_package["auto-comp"]
            self.assertEqual(len(component["previews"]), 5)
            self.assertEqual(component["preview"], component["previews"][0])
            self.assertEqual(
                [ (hub_dir / rel).read_bytes() for rel in component["previews"] ],
                [b"p1", b"p2", b"cover", b"shot", b"extra"],
            )
            self.assertTrue(component["previews"][0].endswith(".png"))
            self.assertTrue(component["previews"][4].endswith(".png"))

            archived = by_package["arch-0.1.0-src.tar.gz"]
            self.assertEqual(len(archived["previews"]), 4)
            self.assertEqual(
                [ (hub_dir / rel).read_bytes() for rel in archived["previews"] ],
                [b"a1", b"a2", b"ac", b"a3"],
            )
            self.assertFalse((previews / "stale.png").exists())

    def test_terminal_screenshot_render(self) -> None:
        try:
            from PIL import Image
        except Exception:
            self.skipTest("Pillow not installed")
        sample = (
            "\n   ____  _____     _    \n"
            "  / __ \\/ ____|   / \\   \n"
            " | |  | | (___   / _ \\  \n"
            " | |__| |\\___ \\ / ___ \\ \n"
            "  \\____/|_____//_/   \\_\\\n"
            "\nOS-Anything 0.1.0\n"
            "system   demo-qemu\n"
            "platform demo-qemu\n"
            "\n[oa] kernel\n"
            "[sh] ready\n"
            "oa> echo ok\n"
            "ok\n"
        )
        with tempfile.TemporaryDirectory() as raw:
            output = Path(raw) / "preview.png"
            ok = screenshot.render_terminal_screenshot(
                "demo-qemu", sample, output, expect=3, missing=0, ok=True
            )
            self.assertTrue(ok)
            self.assertTrue(output.is_file())
            with Image.open(output) as image:
                self.assertEqual(image.size, (1600, 800))
            failed = Path(raw) / "failed.png"
            self.assertTrue(
                screenshot.render_terminal_screenshot(
                    "demo-qemu",
                    sample,
                    failed,
                    expect=3,
                    missing=1,
                    ok=False,
                )
            )
            self.assertTrue(failed.is_file())

    def test_package_verify_auto_generates_preview(self) -> None:
        try:
            import PIL  # noqa: F401
        except Exception:
            self.skipTest("Pillow not installed")
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            profile_dir = tmp / "profiles" / "demo-qemu"
            profile_dir.mkdir(parents=True)
            system_path = profile_dir / "system.yml"
            system_path.write_text("apiVersion: osa/v0\n", encoding="utf-8")
            log_file = tmp / "verify-image.log"
            log_file.write_text(
                "\n   ____  _____     _    \n"
                "  / __ \\/ ____|   / \\   \n"
                " | |  | | (___   / _ \\  \n"
                " | |__| |\\___ \\ / ___ \\ \n"
                "  \\____/|_____//_/   \\_\\\n"
                "\nOS-Anything 0.1.0\n"
                "system   demo-qemu\n"
                "platform demo-qemu\n"
                "\n[oa] kernel\n"
                "oa> \n",
                encoding="utf-8",
            )
            system = {
                "metadata": {"name": "demo-qemu", "version": "0.1.0"},
                "target": "qemu",
                "verify": {"kind": "image", "expect": ["[oa] kernel"]},
            }
            record = {
                "ok": True,
                "status": "passed",
                "summary": "verify-image: 1/1 expectations",
                "log": "[oa] kernel\n",
                "_verify_data": {"log": str(log_file), "missing": []},
            }
            self.assertTrue(
                packager._maybe_generate_system_preview(
                    system_path, system, record, force=False
                )
            )
            preview = profile_dir / "preview.png"
            self.assertTrue(preview.is_file())
            self.assertIn("screenshot: preview.png", record["log"])
            # Existing preview is kept unless --screenshot forces replacement.
            record2 = dict(record, log="")
            self.assertFalse(
                packager._maybe_generate_system_preview(
                    system_path, system, record2, force=False
                )
            )
            self.assertTrue(
                packager._maybe_generate_system_preview(
                    system_path, system, record2, force=True
                )
            )
            record2["preview_generated"] = True
            meta = packager._write_result_sidecar(tmp / "demo.tar.gz", record2)
            self.assertTrue(meta["preview_generated"])
            sidecar = json.loads(
                (tmp / "demo.tar.gz.result.json").read_text(encoding="utf-8")
            )
            self.assertNotIn("_verify_data", sidecar)
            self.assertTrue(sidecar["preview_generated"])

    def test_capture_sim_preview(self) -> None:
        try:
            import PIL  # noqa: F401
        except Exception:
            self.skipTest("Pillow not installed")
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            profile_dir = tmp / "profiles" / "demo-host"
            profile_dir.mkdir(parents=True)
            system_path = profile_dir / "system.yml"
            system_path.write_text("apiVersion: osa/v0\n", encoding="utf-8")
            system = {
                "metadata": {"name": "demo", "version": "0.1.0"},
                "target": "host",
                "verify": {"kind": "sim"},
            }
            verify_data = {
                "summary": "verify-system: 1/1 components, 1/1 suites",
                "components": {
                    "sched": {
                        "component": "core/sched",
                        "ok": True,
                        "suites": [
                            {
                                "id": "correctness",
                                "ok": True,
                                "metrics": {
                                    "tasks": 2,
                                    "completed": 2,
                                    "makespan": 25,
                                    "throughput": 80.0,
                                    "fairness": 0.99,
                                },
                            }
                        ],
                    }
                },
            }
            preview = screenshot.capture_system_preview(
                system_path,
                system,
                verify_data,
                verify_ok=True,
                force=True,
            )
            self.assertEqual(preview, profile_dir / "preview.png")
            self.assertTrue(preview.is_file())
            self.assertFalse(
                screenshot.capture_system_preview(
                    system_path,
                    system,
                    verify_data,
                    verify_ok=True,
                    force=False,
                )
            )

    def test_component_package_verify_sidecar_and_index(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            hub_dir = tmp / "hub"
            hub_dir.mkdir()
            archive = hub_dir / "hello-service-0.1.0-src.tar.gz"
            packaged = packager.package_component(
                ROOT, "hello-service", archive, verify_run=True
            )
            verify = packaged["verify"]
            self.assertTrue(verify["ok"], verify)
            self.assertEqual(verify["status"], "passed")
            self.assertIn("host tests", verify["summary"])
            result_json = Path(str(archive) + ".result.json")
            result_log = Path(str(archive) + ".result.log")
            self.assertTrue(result_json.is_file())
            self.assertTrue(result_log.is_file())
            doc = json.loads(result_json.read_text(encoding="utf-8"))
            self.assertEqual(doc["status"], "passed")
            self.assertTrue(doc["ok"])
            self.assertIn("hello-unit", result_log.read_text(encoding="utf-8"))

            index = hub.build_index(tmp)
            entry = index["packages"][0]
            self.assertIsNotNone(entry["result"])
            self.assertTrue(entry["result"]["ok"])
            self.assertEqual(entry["result"]["status"], "passed")
            self.assertIn("host tests", entry["result"]["summary"])
            self.assertEqual(
                entry["result"]["log"],
                "hello-service-0.1.0-src.tar.gz.result.log",
            )
            self.assertTrue((hub_dir / entry["result"]["log"]).is_file())
            # sidecars must not be treated as packages
            self.assertEqual(hub.list_hub(tmp)["count"], 1)

    def test_component_package_hub_list_and_install(self) -> None:
        import shutil

        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            fake_root = tmp / "repo"
            (fake_root / "components").mkdir(parents=True)
            (fake_root / "toolchains").mkdir()
            shutil.copytree(ROOT / "contracts", fake_root / "contracts")
            hub_dir = fake_root / "hub"
            hub_dir.mkdir()
            archive = hub_dir / "hello-service-0.1.0-src.tar.gz"
            proc = subprocess.run(
                [
                    sys.executable,
                    "-m",
                    "osa",
                    "package",
                    "--component",
                    "hello-service",
                    "--output",
                    str(archive),
                    "--json",
                ],
                cwd=ROOT,
                env=self._env(),
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertEqual(proc.returncode, 0, proc.stdout + proc.stderr)
            packaged = json.loads(proc.stdout)
            self.assertTrue(packaged["ok"])
            self.assertEqual(packaged["data"]["component"], "hello-service")
            self.assertEqual(packaged["data"]["format"], "tar.gz")
            with tarfile.open(archive, "r:gz") as tar:
                names = tar.getnames()
            self.assertIn(
                "hello-service-0.1.0-src/components/services/hello-service/component.yml",
                names,
            )
            self.assertIn(
                "hello-service-0.1.0-src/components/services/hello-service/src/hello_service.c",
                names,
            )
            self.assertFalse(any(name.endswith("/package.yml") for name in names))

            listing = hub.list_hub(fake_root)
            self.assertEqual(listing["count"], 1)
            item = listing["packages"][0]
            self.assertEqual(item["kind"], "Component")
            self.assertEqual(item["component"], "hello-service")
            self.assertEqual(item["version"], "0.1.0")
            self.assertIn("最小示例组件", item["description"])
            self.assertIn("host", item["targets"])
            self.assertIn("hello-service@0.1.0", listing["summary"])

            env = self._env()
            install = subprocess.run(
                [sys.executable, "-m", "osa", "install", "hello-service", "--json"],
                cwd=fake_root,
                env=env,
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertEqual(install.returncode, 0, install.stdout + install.stderr)
            installed = json.loads(install.stdout)
            self.assertTrue(installed["ok"])
            self.assertEqual(
                installed["data"]["path"], "components/services/hello-service"
            )
            self.assertTrue(
                (fake_root / "components" / "services" / "hello-service" / "component.yml").is_file()
            )
            self.assertTrue(
                (
                    fake_root
                    / "components"
                    / "services"
                    / "hello-service"
                    / "src"
                    / "hello_service.c"
                ).is_file()
            )

            again = subprocess.run(
                [sys.executable, "-m", "osa", "install", "hello-service", "--json"],
                cwd=fake_root,
                env=env,
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertNotEqual(again.returncode, 0)
            self.assertIn("already installed", again.stdout + again.stderr)

            local_test = subprocess.run(
                [
                    sys.executable,
                    "-m",
                    "osa",
                    "test",
                    "--component",
                    "hello-service",
                    "--json",
                ],
                cwd=fake_root,
                env=env,
                capture_output=True,
                text=True,
                timeout=120,
            )
            self.assertEqual(
                local_test.returncode, 0, local_test.stdout + local_test.stderr
            )
            test_data = json.loads(local_test.stdout)
            self.assertTrue(test_data["ok"])
            info = hub.package_info(fake_root, "hello-service")
            self.assertEqual(info["package"]["kind"], "Component")
            self.assertTrue(info["checksum"]["ok"])
            self.assertEqual(
                hub.list_hub(fake_root, query="最小示例", kind="component")["count"],
                1,
            )
            self.assertEqual(
                hub.list_hub(fake_root, kind="system")["count"], 0
            )

            removed = hub.uninstall_component(fake_root, "hello-service")
            self.assertTrue(removed["removed"])
            self.assertFalse(
                (fake_root / "components" / "services" / "hello-service").exists()
            )

            external = tmp / "external-hello-service.tar.gz"
            shutil.copy2(archive, external)
            shutil.copy2(
                Path(str(archive) + ".sha256"),
                Path(str(external) + ".sha256"),
            )
            direct = hub.install_component(
                fake_root, None, source_package=external
            )
            self.assertEqual(
                direct["path"], "components/services/hello-service"
            )
            self.assertEqual(direct["sha256"], packaged["data"]["sha256"])
            self.assertTrue(
                (fake_root / "components" / "services" / "hello-service" / "component.yml").is_file()
            )

            with archive.open("ab") as handle:
                handle.write(b"tamper")
            bad_verify = hub.verify_hub(fake_root)
            self.assertFalse(bad_verify["ok"])
            self.assertEqual(bad_verify["failed"], 1)

            self.assertEqual(
                packager.default_component_output_path(ROOT, "hello-service"),
                ROOT / "hub" / "hello-service-0.1.0-src.tar.gz",
            )
            self.assertEqual(
                packager.default_component_output_path(ROOT, "services/hello-service"),
                ROOT / "hub" / "services-hello-service-0.1.0-src.tar.gz",
            )

    def test_binary_system_package_and_hub_index(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            repo = tmp / "repo"
            profile_dir = repo / "profiles" / "demo"
            profile_dir.mkdir(parents=True)
            system_yml = (
                "apiVersion: osa/v0\n"
                "kind: System\n"
                "metadata:\n"
                "  name: demo\n"
                "  version: 0.1.0\n"
                "  description: binary demo\n"
                "  author: test\n"
                "  license: Apache-2.0\n"
                "family: sim@0.1\n"
                "target: host\n"
                "toolchain: native\n"
            )
            profile = profile_dir / "system.yml"
            profile.write_text(system_yml, encoding="utf-8")
            sim_dir = tmp / "out" / "sim"
            (sim_dir / "glue").mkdir(parents=True)
            (sim_dir / "sim.exe").write_bytes(b"MZ-sim")
            (sim_dir / "glue" / "sim_launcher.c").write_text("int main(){}")
            (sim_dir / "verify.json").write_text("{}")
            (sim_dir / "manifest.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: SimBundle\n"
                "system: demo\n"
                "version: 0.1.0\n"
                "target: host\n"
                "family: sim@0.1.0\n"
                "toolchain: native@0.1.0\n"
                "components:\n"
                "  boot:\n"
                "    binary: sim.exe\n"
                "launcher:\n"
                "  ok: true\n"
                "  binary: sim.exe\n",
                encoding="utf-8",
            )
            fake = {
                "ok": True,
                "data": {
                    "plan": {
                        "family": "sim@0.1.0",
                        "toolchain": "native@0.1.0",
                        "platform": None,
                    },
                    "build": {"ok": True, "sim_dir": str(sim_dir)},
                },
            }
            archive = tmp / "hub" / "binaries" / "demo-0.1.0-host-x86_64-bin.tar.gz"
            with mock.patch.object(
                packager.compose, "compose", return_value=fake
            ):
                packaged = packager.package_system(
                    repo, profile, archive, binary=True
                )
            self.assertTrue(packaged["binary"])
            self.assertEqual(packaged["artifact"], "sim")
            self.assertEqual(packaged["entrypoint"], "sim.exe")
            self.assertIn("binary.yml", packaged["files"])
            self.assertNotIn("glue/sim_launcher.c", packaged["files"])
            self.assertNotIn("verify.json", packaged["files"])
            with tarfile.open(archive, "r:gz") as tar:
                names = tar.getnames()
                modes = {member.name: member.mode for member in tar.getmembers()}
            root_name = "demo-0.1.0-host-x86_64-bin"
            self.assertIn(f"{root_name}/manifest.yml", names)
            self.assertIn(f"{root_name}/sim.exe", names)
            self.assertIn(f"{root_name}/binary.yml", names)
            self.assertFalse(any(name.endswith(".c") for name in names))
            self.assertEqual(modes[f"{root_name}/sim.exe"], 0o755)
            digest = hashlib.sha256(archive.read_bytes()).hexdigest()
            self.assertEqual(packaged["sha256"], digest)
            self.assertTrue(Path(str(archive) + ".sha256").is_file())

            # Hub index attaches the binary archive to the matching source
            # package entry.
            src_archive = tmp / "hub" / "demo-0.1.0-src.tar.gz"
            with tarfile.open(src_archive, "w:gz") as tar:
                data = system_yml.encode("utf-8")
                info = tarfile.TarInfo(
                    "demo-0.1.0-src/profiles/demo/system.yml"
                )
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
            src_digest = hashlib.sha256(src_archive.read_bytes()).hexdigest()
            (tmp / "hub" / "demo-0.1.0-src.tar.gz.sha256").write_text(
                f"{src_digest}  {src_archive.name}\n", encoding="utf-8"
            )
            index = hub.build_index(tmp, hub_dir=tmp / "hub")
            by_package = {item["package"]: item for item in index["packages"]}
            source = by_package["demo-0.1.0-src.tar.gz"]
            self.assertEqual(len(source["binaries"]), 1)
            binary = source["binaries"][0]
            self.assertTrue(binary["checksum_ok"])
            self.assertEqual(
                binary["download"],
                "binaries/demo-0.1.0-host-x86_64-bin.tar.gz",
            )
            self.assertEqual(binary["target"], "host")
            self.assertEqual(binary["arch"], "x86_64")

            # Binary-only hub still yields a system entry.
            (tmp / "hub" / "demo-0.1.0-src.tar.gz").unlink()
            (tmp / "hub" / "demo-0.1.0-src.tar.gz.sha256").unlink()
            only = hub.build_index(tmp, hub_dir=tmp / "hub")
            self.assertEqual(only["counts"], {"total": 1, "system": 1, "component": 0})
            self.assertEqual(only["packages"][0]["name"], "demo")
            self.assertEqual(len(only["packages"][0]["binaries"]), 1)

    def test_web_binary_package_and_hub_index(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            repo = tmp / "repo"
            profile_dir = repo / "profiles" / "demo-web"
            profile_dir.mkdir(parents=True)
            system_yml = (
                "apiVersion: osa/v0\n"
                "kind: System\n"
                "metadata:\n"
                "  name: demo-web\n"
                "  version: 0.1.0\n"
                "  description: web demo\n"
                "  author: test\n"
                "  license: Apache-2.0\n"
                "family: wasm@0.1\n"
                "target: host\n"
                "toolchain: native\n"
                "verify:\n"
                "  kind: sim\n"
                "  expect:\n"
                "    - '[web] ok'\n"
            )
            profile = profile_dir / "system.yml"
            profile.write_text(system_yml, encoding="utf-8")
            self.assertEqual(
                packager.default_binary_output_path(repo, profile).name,
                "demo-web-0.1.0-host-wasm32-bin.tar.gz",
            )
            web_dir = tmp / "out" / "web"
            (web_dir / "apps").mkdir(parents=True)
            (web_dir / "index.html").write_text("<html>web</html>", encoding="utf-8")
            (web_dir / "runtime.js").write_text("// runtime", encoding="utf-8")
            (web_dir / "config.js").write_text("// config", encoding="utf-8")
            (web_dir / "bundle.json").write_text("{}", encoding="utf-8")
            (web_dir / "run.cjs").write_text("// runner", encoding="utf-8")
            (web_dir / "apps" / "musl-test.wasm").write_bytes(b"\0asm-web")
            (web_dir / "verify.json").write_text("{}", encoding="utf-8")
            (web_dir / "manifest.yml").write_text(
                "apiVersion: osa/v0\n"
                "kind: WasmBundle\n"
                "system: demo-web\n"
                "version: 0.1.0\n"
                "target: host\n"
                "arch: wasm32\n"
                "family: wasm@0.1.0\n"
                "toolchain: native@0.1.0\n"
                "components:\n"
                "  musl-test:\n"
                "    binary: apps/musl-test.wasm\n"
                "launcher:\n"
                "  ok: true\n"
                "  kind: wasm-web\n"
                "  entry: index.html\n"
                "  runner: run.cjs\n",
                encoding="utf-8",
            )
            fake = {
                "ok": True,
                "data": {
                    "plan": {
                        "family": "wasm@0.1.0",
                        "toolchain": "native@0.1.0",
                        "platform": None,
                    },
                    "build": {"ok": True, "sim_dir": str(web_dir)},
                },
            }
            archive = (
                tmp
                / "hub"
                / "binaries"
                / "demo-web-0.1.0-host-wasm32-bin.tar.gz"
            )
            with mock.patch.object(
                packager.compose, "compose", return_value=fake
            ):
                packaged = packager.package_system(
                    repo, profile, archive, binary=True
                )
            self.assertTrue(packaged["binary"])
            self.assertEqual(packaged["artifact"], "web")
            self.assertEqual(packaged["entrypoint"], "index.html")
            self.assertEqual(packaged["arch"], "wasm32")
            self.assertIn("index.html", packaged["files"])
            self.assertIn("apps/musl-test.wasm", packaged["files"])
            self.assertNotIn("verify.json", packaged["files"])
            root_name = "demo-web-0.1.0-host-wasm32-bin"
            with tarfile.open(archive, "r:gz") as tar:
                names = tar.getnames()
                binary_yml = tar.extractfile(f"{root_name}/binary.yml").read().decode("utf-8")
            self.assertIn(f"{root_name}/index.html", names)
            self.assertIn(f"{root_name}/apps/musl-test.wasm", names)
            self.assertIn("artifact: web", binary_yml)
            self.assertIn("entrypoint: index.html", binary_yml)
            self.assertIn("online: online/demo-web-0.1.0/index.html", binary_yml)
            self.assertEqual(
                packaged["online"], "online/demo-web-0.1.0/index.html"
            )
            online_index = (
                tmp / "hub" / "online" / "demo-web-0.1.0" / "index.html"
            )
            self.assertTrue(online_index.is_file())
            self.assertTrue(
                (
                    tmp
                    / "hub"
                    / "online"
                    / "demo-web-0.1.0"
                    / "apps"
                    / "musl-test.wasm"
                ).is_file()
            )

            index = hub.build_index(tmp, hub_dir=tmp / "hub")
            entry = index["packages"][0]
            binary = entry["binaries"][0]
            self.assertTrue(binary["checksum_ok"])
            self.assertEqual(binary["artifact"], "web")
            self.assertEqual(binary["entrypoint"], "index.html")
            self.assertEqual(binary["arch"], "wasm32")
            self.assertEqual(binary["online"], "online/demo-web-0.1.0/index.html")
            self.assertEqual(entry["online"], "online/demo-web-0.1.0/index.html")

    def test_reproducible_archives_and_checksum(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            tmp = Path(raw)
            first = tmp / "a" / "hello-service-0.1.0-src.tar.gz"
            second = tmp / "b" / "hello-service-0.1.0-src.tar.gz"
            first_result = packager.package_component(ROOT, "hello-service", first)
            second_result = packager.package_component(ROOT, "hello-service", second)
            self.assertEqual(first.read_bytes(), second.read_bytes())
            self.assertEqual(first_result["sha256"], second_result["sha256"])
            self.assertEqual(
                hashlib.sha256(first.read_bytes()).hexdigest(),
                first_result["sha256"],
            )
            sidecar = Path(str(first) + ".sha256")
            self.assertEqual(
                sidecar.read_text(encoding="utf-8").split()[0],
                first_result["sha256"],
            )

            zip_first = tmp / "c" / "hello-service-0.1.0-src.zip"
            zip_second = tmp / "d" / "hello-service-0.1.0-src.zip"
            packager.package_component(ROOT, "hello-service", zip_first)
            packager.package_component(ROOT, "hello-service", zip_second)
            self.assertEqual(zip_first.read_bytes(), zip_second.read_bytes())

    def test_component_dependency_closure(self) -> None:
        with tempfile.TemporaryDirectory() as raw:
            bundle = Path(raw) / "mk-src"
            result = packager.package_system(
                ROOT,
                ROOT
                / "profiles"
                / "arm64-microkernel-userdrivers-qemu"
                / "system.yml",
                bundle,
            )
            components = set(result["components"])
            for expected in (
                "kernel/microkernel",
                "kernel/kernel",
                "kernel/task-factory",
                "services/syscall-mk",
                "runtime/libuser",
                "runtime/runtime-c",
                "boot/boot-arm64-virt",
                "system/block",
                "services/block",
                "system/vfs",
                "services/vfs",
            ):
                self.assertIn(expected, components)
            self.assertNotIn("user/args", components)
            self.assertTrue((bundle / "components" / "common" / "include").is_dir())
            self.assertTrue((bundle / "components" / "boot" / "common" / "include").is_dir())
            self.assertTrue((bundle / "system" / "platforms" / "arm64-virt-qemu" / "platform.yml").is_file())
            self.assertTrue((bundle / "toolchains" / "aarch64-none-elf" / "toolchain.yml").is_file())
            self.assertFalse((bundle / "package.yml").exists())


if __name__ == "__main__":
    unittest.main()
