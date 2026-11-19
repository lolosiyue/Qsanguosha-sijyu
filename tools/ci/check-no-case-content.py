#!/usr/bin/env python3
"""Flag acceptance/evidence case content that leaked into the product tree.

Skill-scenario cases, GU-* evidence dumps and cases/ directories belong under
/workspace/evidence, not in product commits. Built-in game modes (src/scenario,
lang/**/*Scenario.lua) and CI smoke assets (tools/ci/fixtures) are product code.

Exit codes: 0 clean, 1 findings, 2 checker error.
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from dataclasses import dataclass
from enum import StrEnum
from pathlib import Path, PurePosixPath
from typing import Final

TAG: Final = "no-case-content"
MAX_JSON_BYTES: Final = 2 * 1024 * 1024
EVIDENCE_DIR: Final = re.compile(r"^(?:evidence|GU-[\w.-]+-\d{8})$")
CASES_DIR: Final = re.compile(r"^(?:cases(?:-[\w-]+)?|scenario[-_]cases?)$")
# Product paths that look case-like by name but are game modes or CI smoke assets.
EXEMPT: Final = {
    "src/scenario/": "built-in game modes",
    "tools/ci/fixtures/": "CI smoke assets",
}
EXEMPT_PATTERN: Final = re.compile(r"^lang/[^/]+/.*Scenario\.lua$")
FIX: Final = "move it to /workspace/evidence/<GU-dir>/ and keep it out of product commits"


class Category(StrEnum):
    EVIDENCE_PATH = "evidence_path"; CASES_DIR = "cases_dir"; CASE_JSON = "case_json"


MESSAGES: Final = {
    Category.EVIDENCE_PATH: "path lives under an evidence/GU-* directory",
    Category.CASES_DIR: "path lives under a cases/ directory",
    Category.CASE_JSON: "JSON has the skill-scenario/protocol case schema (seats+expect or request+expect_*)",
}


@dataclass(frozen=True, slots=True)
class Finding:
    path: str; category: Category

    def render(self) -> str:
        return f"{self.path}: {TAG}[{self.category.value}]: {MESSAGES[self.category]}; {FIX}"


class CheckerError(Exception): pass


def exempt(path: str) -> bool:
    return any(path.startswith(prefix) for prefix in EXEMPT) or bool(EXEMPT_PATTERN.match(path))


def is_case_json(data: object) -> bool:
    if not isinstance(data, dict):
        return False
    keys = set(data)
    return ("seats" in keys and bool(keys & {"expect", "expect_final"})) or ("request" in keys and bool(keys & {"expect_presented", "expect_reply"}))


def classify(path: str, text: str | None) -> list[Finding]:
    if exempt(path):
        return []
    parts = PurePosixPath(path).parts[:-1]
    findings: list[Finding] = []
    if any(EVIDENCE_DIR.match(part) for part in parts):
        findings.append(Finding(path, Category.EVIDENCE_PATH))
    if any(CASES_DIR.match(part) for part in parts):
        findings.append(Finding(path, Category.CASES_DIR))
    if text is not None and path.endswith(".json"):
        try:
            if is_case_json(json.loads(text)):
                findings.append(Finding(path, Category.CASE_JSON))
        except json.JSONDecodeError:
            pass
    return findings


def list_files(root: Path) -> list[str]:
    try:
        result = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                                capture_output=True, check=True)
    except (OSError, subprocess.CalledProcessError) as exc:
        raise CheckerError(f"cannot list files with git: {exc}") from exc
    return sorted(name for name in result.stdout.decode("utf-8", "replace").split("\0") if name)


def scan(root: Path, paths: list[str]) -> list[Finding]:
    findings: list[Finding] = []
    for path in paths:
        full = root / path
        text: str | None = None
        if path.endswith(".json") and full.is_file() and full.stat().st_size <= MAX_JSON_BYTES:
            text = full.read_text(encoding="utf-8", errors="replace")
        findings.extend(classify(path, text))
    return findings


def self_test() -> None:
    case = json.dumps({"seats": [{"general": "x"}], "trigger": "activate()", "expect": {"damage": []}})
    good = {
        "src/scenario/zombie-scenario.cpp": None,
        "lang/zh_CN/ZombieScenario.lua": None,
        "tools/ci/fixtures/effects/manifest.json": json.dumps({"seats": 1, "expect": "smoke"}),
        "tools/autotest/general_acceptance.py": None,
        "excel/acceptance-matrix.json": json.dumps({"rows": []}),
        "src/dialog/scenario-work-examples.cpp": None,
        "docs/showcase.json": json.dumps({"seats": 8, "title": "no expect key"}),
    }
    bad = {
        "tools/evidence/note.md": (None, Category.EVIDENCE_PATH),
        "tools/GU-fire-full-20261113/run.log": (None, Category.EVIDENCE_PATH),
        "tools/autotest/cases/longdan.lua": (None, Category.CASES_DIR),
        "tools/autotest/longdan_jink_as_slash.json": (case, Category.CASE_JSON),
        "src/package/request.json": (json.dumps({"request": {}, "expect_reply": {}}), Category.CASE_JSON),
    }
    for path, text in good.items():
        if classify(path, text):
            raise CheckerError(f"self-test flagged good path {path}")
    for path, (text, expected) in bad.items():
        if expected not in [item.category for item in classify(path, text)]:
            raise CheckerError(f"self-test missed bad path {path} ({expected.value})")
    print(f"{TAG}: self-test good={len(good)} bad={len(bad)}")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Flag evidence/acceptance case content in the product tree")
    parser.add_argument("paths", nargs="*", help="repo-relative files to check (default: tracked + untracked, non-ignored)")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--self-test", action="store_true")
    args = parser.parse_args(argv)
    try:
        if args.self_test:
            self_test()
            return 0
        root = args.root.resolve()
        paths = sorted(args.paths) if args.paths else list_files(root)
        findings = scan(root, paths)
    except (CheckerError, OSError) as exc:
        print(f"{TAG}: ERROR: {exc}")
        return 2
    for item in findings:
        print(item.render())
    exempted = sum(1 for path in paths if exempt(path))
    print(f"{TAG}: files={len(paths)} exempt={exempted} ({', '.join(EXEMPT)}, lang/*/*Scenario.lua) findings={len(findings)}")
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main())
