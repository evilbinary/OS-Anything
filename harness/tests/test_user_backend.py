from pathlib import Path
import unittest

from osa import spec

ROOT = Path(__file__).resolve().parents[2]


class UserBackendTest(unittest.TestCase):
    def test_resolve_from_family_shape(self):
        cases = {
            "microkernel": "ipc",
            "baremetal": "syscall",
            "unikernel": "direct",
            "sim": "none",
        }
        for family_id, expected in cases.items():
            family = spec.load_family(ROOT, family_id)
            self.assertEqual(spec.resolve_user_backend(family), expected, family_id)

    def test_explicit_backend_wins(self):
        family = {
            "build": {
                "kind": "firmware-image",
                "binding": "ipc",
                "user_backend": "syscall",
            },
            "interfaces": {"ipc": "ipc.v1"},
        }
        self.assertEqual(spec.resolve_user_backend(family), "syscall")

    def test_boot_message_passing_uses_ipc(self):
        family = {
            "build": {"kind": "boot-image", "binding": "message-passing"},
        }
        self.assertEqual(spec.resolve_user_backend(family), "ipc")

    def test_user_libs_adds_libuser(self):
        build = {"user_apps": ["args"]}
        self.assertEqual(spec.resolve_user_libs(build), ["libuser"])
        build = {"user_apps": ["args"], "user_libs": ["cap"]}
        self.assertEqual(spec.resolve_user_libs(build), ["libuser", "cap"])
        build = {"user_libs": ["cap"]}
        self.assertEqual(spec.resolve_user_libs(build), ["cap"])


if __name__ == "__main__":
    unittest.main()
