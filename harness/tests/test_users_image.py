# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-25

from __future__ import annotations

import json
import unittest

from osa.families.firmware_image import (
    _fstab_text,
    _identity_pin_hash,
    _identity_store_dir,
    _users_json_bytes,
)


def sample_users() -> dict:
    return {
        "users": [
            {
                "uid": 1000,
                "name": "yui",
                "display": "evil",
                "pin": "1234",
                "role": "admin",
                "auto_login": True,
                "avatar": "plant",
            },
            {
                "uid": 1001,
                "name": "alice",
                "display": "alice",
                "pin": "2468",
                "role": "standard",
                "avatar": "bird",
            },
        ]
    }


class UsersImageTest(unittest.TestCase):
    def test_users_json_fields_and_pin_hash(self) -> None:
        data = _users_json_bytes(sample_users())
        self.assertIsNotNone(data)
        self.assertNotIn(b"1234", data)
        self.assertNotIn(b"2468", data)
        doc = json.loads(data)
        self.assertEqual(doc["version"], 1)
        self.assertEqual(doc["default_uid"], 1000)
        self.assertEqual(doc["next_uid"], 1002)
        self.assertEqual([u["name"] for u in doc["users"]], ["yui", "alice"])
        admin = doc["users"][0]
        self.assertEqual(admin["display"], "evil")
        self.assertEqual(admin["role"], "admin")
        self.assertTrue(admin["auto_login"])
        self.assertEqual(admin["avatar"], "plant")
        self.assertEqual(len(admin["pin_salt"]), 16)
        self.assertEqual(
            admin["pin_hash"],
            _identity_pin_hash("1234", admin["pin_salt"], 1000),
        )
        self.assertEqual(doc["users"][1]["avatar"], "bird")
        self.assertFalse(doc["users"][1]["auto_login"])

    def test_users_json_validation(self) -> None:
        bad = sample_users()
        bad["users"][1]["uid"] = 1000
        with self.assertRaisesRegex(RuntimeError, "duplicate uid"):
            _users_json_bytes(bad)
        bad = sample_users()
        bad["users"][1]["name"] = "yui"
        with self.assertRaisesRegex(RuntimeError, "duplicate name"):
            _users_json_bytes(bad)
        bad = sample_users()
        bad["users"][0]["role"] = "root"
        with self.assertRaisesRegex(RuntimeError, "invalid role"):
            _users_json_bytes(bad)
        self.assertIsNone(_users_json_bytes({}))

    def test_fstab_binds_generated_system_mount(self) -> None:
        text = _fstab_text(
            {"mounts": [{"path": "/bin", "source": "/ext2/bin"}]},
            {},
            sample_users(),
        )
        self.assertIsNotNone(text)
        self.assertIn("/bin /ext2/bin", text)
        self.assertIn("/etc /ext2/etc", text)
        custom = _fstab_text(
            {"mounts": [{"path": "/etc", "source": "/custom/etc"}]},
            {},
            sample_users(),
        )
        self.assertIn("/etc /custom/etc", custom)
        self.assertNotIn("/etc /ext2/etc", custom)

    def test_store_dir_config(self) -> None:
        plan = {"instances": {"identity": {
            "config": {"config": {"store_dir": "/data/accounts"}}
        }}}
        self.assertEqual(_identity_store_dir(plan), "/data/accounts")
        self.assertEqual(_identity_store_dir({"instances": {
            "identity": {"config": {"store_dir": "/var/accounts/"}}
        }}), "/var/accounts")
        self.assertEqual(_identity_store_dir({"instances": {
            "identity": {"config": {"config": {"store_dir": "../bad"}}}
        }}), "/etc")
        text = _fstab_text(
            {"mounts": []}, {}, sample_users(), "/data/accounts"
        )
        self.assertIn("/data/accounts /ext2/data/accounts", text)
        self.assertNotIn("/etc /ext2/etc", text)


if __name__ == "__main__":
    unittest.main()
