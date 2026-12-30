"""Contracts for the product-tree case-content check.

Run: python3 -m unittest discover -s tools/ci/tests -p 'test_check_no_case_content.py'
"""
from __future__ import annotations

import importlib.util
import io
import json
from contextlib import redirect_stdout
from pathlib import Path
import sys
import tempfile
import unittest

CHECK = Path(__file__).resolve().parents[1] / "check-no-case-content.py"
spec = importlib.util.spec_from_file_location("check_no_case_content", CHECK)
check = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = check
spec.loader.exec_module(check)


class NoCaseContentTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write(self, name: str, text: str) -> str:
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text, encoding="utf-8")
        return name

    def run_check(self, *paths: str) -> tuple[int, str]:
        out = io.StringIO()
        with redirect_stdout(out):
            code = check.main(["--root", str(self.root), *paths])
        return code, out.getvalue()

    def test_self_test_passes(self) -> None:
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertEqual(check.main(["--self-test"]), 0, out.getvalue())

    def test_product_paths_pass(self) -> None:
        names = [self.write("src/scenario/zombie-scenario.cpp", "// mode"),
                 self.write("lang/zh_CN/ZombieScenario.lua", "return {}"),
                 self.write("tools/ci/fixtures/a.json", json.dumps({"seats": 2, "expect": 1}))]
        code, out = self.run_check(*names)
        self.assertEqual(code, 0, out)

    def test_case_json_fails_and_names_fix(self) -> None:
        name = self.write("tools/autotest/longdan.json",
                          json.dumps({"seats": [{"general": "x"}], "trigger": "t", "expect": {}}))
        code, out = self.run_check(name)
        self.assertEqual(code, 1, out)
        self.assertIn("tools/autotest/longdan.json: no-case-content[case_json]", out)
        self.assertIn("/workspace/evidence", out)

    def test_evidence_and_cases_dirs_fail(self) -> None:
        names = [self.write("tools/GU-fire-full-20261113/STATUS.md", "x"),
                 self.write("tools/autotest/cases/a.lua", "x")]
        code, out = self.run_check(*names)
        self.assertEqual(code, 1, out)
        self.assertIn("[evidence_path]", out)
        self.assertIn("[cases_dir]", out)


if __name__ == "__main__":
    unittest.main()
