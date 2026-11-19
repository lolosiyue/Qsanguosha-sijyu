"""Contracts for the Pref E1 askForChoice lint.

Run: python3 -m unittest discover -s tools/ci/tests -p 'test_check_askforchoice_pref_e1.py'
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

LINT = Path(__file__).resolve().parents[1] / "check-askforchoice-pref-e1.py"
spec = importlib.util.spec_from_file_location("check_askforchoice_pref_e1", LINT)
lint = importlib.util.module_from_spec(spec)
sys.modules[spec.name] = lint
spec.loader.exec_module(lint)

GOOD = 'room->askForChoice(player, objectName(), "a+b", QVariant(), QString(), ":" + objectName());\n'
BAD = 'room->askForChoice(player, objectName(), "a+b");\n'
BAD_NO_TIP = 'room->askForChoice(player, objectName(), "a+b", QVariant(), "b");\n'


class PrefE1LintTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        (self.root / "src/package").mkdir(parents=True)
        self.allowlist = self.root / "allow.json"
        self.write_allowlist([])

    def tearDown(self) -> None:
        self.temp.cleanup()

    def write_allowlist(self, sites: list[dict]) -> None:
        self.allowlist.write_text(json.dumps({"version": 1, "sites": sites}), encoding="utf-8")

    def run_lint(self, *extra: str) -> tuple[int, str]:
        out = io.StringIO()
        with redirect_stdout(out):
            code = lint.main(["--root", str(self.root), "--allowlist", str(self.allowlist), *extra])
        return code, out.getvalue()

    def test_self_test_passes(self) -> None:
        code, out = self.run_lint("--self-test")
        self.assertEqual(code, 0, out)
        self.assertIn("fill except_choices and tip", out)

    def test_good_sample_passes(self) -> None:
        (self.root / "src/package/good.cpp").write_text(GOOD, encoding="utf-8")
        code, out = self.run_lint("src/package")
        self.assertEqual(code, 0, out)
        self.assertIn("findings=0", out)

    def test_bad_sample_fails_and_names_fix(self) -> None:
        (self.root / "src/package/bad.cpp").write_text("\n" + BAD, encoding="utf-8")
        code, out = self.run_lint("src/package")
        self.assertEqual(code, 1, out)
        self.assertIn("src/package/bad.cpp:2: ", out)
        self.assertIn("[missing_both]", out)
        self.assertIn("fill except_choices and tip", out)

    def test_five_args_without_tip_fails(self) -> None:
        (self.root / "src/package/bad.cpp").write_text(BAD_NO_TIP, encoding="utf-8")
        code, out = self.run_lint("src/package")
        self.assertEqual(code, 1, out)
        self.assertIn("[missing_tip]", out)
        self.assertIn("fill except_choices and tip", out)

    def test_documented_exception_passes_and_stale_entry_fails(self) -> None:
        (self.root / "src/package/bad.cpp").write_text(BAD, encoding="utf-8")
        self.write_allowlist([{"site": "src/package/bad.cpp:1", "category": "missing_both", "reason": "unit-test documented exception"}])
        code, out = self.run_lint("src/package")
        self.assertEqual(code, 0, out)
        self.assertIn("allowlisted=1", out)
        (self.root / "src/package/bad.cpp").write_text(GOOD, encoding="utf-8")
        code, out = self.run_lint("src/package")
        self.assertEqual(code, 1, out)
        self.assertIn("stale allowlist entry src/package/bad.cpp:1", out)

    def test_exception_without_reason_is_rejected(self) -> None:
        (self.root / "src/package/bad.cpp").write_text(BAD, encoding="utf-8")
        self.write_allowlist([{"site": "src/package/bad.cpp:1", "category": "missing_both", "reason": ""}])
        code, out = self.run_lint("src/package")
        self.assertEqual(code, 2, out)
        self.assertIn("reason", out)

    def test_missing_scan_path_is_an_error(self) -> None:
        code, out = self.run_lint("src/nowhere")
        self.assertEqual(code, 2, out)


if __name__ == "__main__":
    unittest.main()
