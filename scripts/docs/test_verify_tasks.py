# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Gneiss contributors

import json
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

from verify_tasks import ROOT, validate, verify


class TaskTests(unittest.TestCase):
    def setUp(self):
        self.data = json.loads((ROOT / "tasks.json").read_bytes())
        self.rows = {int(t["id"][7:]): t for t in self.data["tasks"]}

    def reject(self, pattern):
        with self.assertRaisesRegex(ValueError, pattern):
            validate(self.data)

    def test_repository(self):
        verify(ROOT)

    def test_duplicate(self):
        self.data["tasks"].append(self.rows[0])
        self.reject("重复")

    def test_unknown_dependency(self):
        self.rows[680]["requires"].append(999)
        self.reject("未知前置")

    def test_cycle_across_edge_types(self):
        self.rows[28]["requires"].append(21)
        self.reject("cycle")

    def test_missing_evidence(self):
        self.rows[680]["evidence"].remove(676)
        self.reject("候选覆盖差异.*676")

    def test_optional_dependency(self):
        self.rows[680]["requires"].append(639)
        self.reject("候选覆盖差异.*639")

    def test_ambiguous_check(self):
        self.rows[43]["contract"] = "AS/CI06"
        self.reject("未映射 CI06")

    def test_missing_mapping(self):
        self.rows[240]["checks"].remove("GP03")
        self.reject("未映射 GP03")

    def test_wrong_family(self):
        self.rows[26]["families"] = ["GRL/MLA"]
        self.reject("缺契约族 GWP")

    def test_shutdown(self):
        self.rows[679]["checks"].append("GP08")
        self.reject("跨域退出")

    def test_headless(self):
        self.rows[670]["requires"].append(350)
        self.reject("无设备路径")

    def test_stale_index(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "tasks.json").write_bytes((ROOT / "tasks.json").read_bytes())
            verify(root, write=True)
            (root / "coverage.md").write_bytes(b"")
            with self.assertRaisesRegex(ValueError, "coverage.md"):
                verify(root)


if __name__ == "__main__":
    unittest.main()
