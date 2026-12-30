#!/usr/bin/env python3
"""Pref E1 lint: every skill Room::askForChoice call fills except_choices and tip.

Room::askForChoice(player, skill_name, choices, data, except_choices, tip) has
six positional arguments; the last three have defaults, so the compiler accepts
calls that silently drop the disabled-option list and the prompt tip. This lint
rejects such calls in skill code (C++ under src/package, Lua skills by pattern).

Exit codes: 0 clean, 1 findings, 2 checker/allowlist error (fail-closed).
"""
from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys
from dataclasses import dataclass
from enum import StrEnum
from pathlib import Path
from typing import Final, TypeAlias

JsonValue: TypeAlias = str | int | float | bool | None | list["JsonValue"] | dict[str, "JsonValue"]

TAG: Final = "askforchoice-pref-e1"
ROOM_ARITY: Final = 6
AI_ARITY: Final = 3
DEFAULT_PATHS: Final = ("src/package", "lua")
DEFAULT_ALLOWLIST: Final = Path(__file__).with_name("askforchoice-pref-e1-allowlist.json")
CPP_SUFFIXES: Final = frozenset({".c", ".cc", ".cpp", ".cxx", ".h", ".hpp"})
LUA_SUFFIXES: Final = frozenset({".lua"})
FIX: Final = ("fill except_choices and tip: Room::askForChoice(player, skill_name, choices, data, "
              "except_choices, tip); pass QString()/\"\" as except_choices when nothing is disabled "
              "and a translation key as tip (e.g. \":\" + objectName())")
CALL: Final = re.compile(r"\baskForChoice\s*\(")
CPP_MEMBER: Final = re.compile(r"(?:->|\.)\s*$")
LUA_MEMBER: Final = re.compile(r"[:.]\s*$")
AI_RECEIVER: Final = re.compile(r"(?:\bai|\bAI|\bself|getAI\s*\(\s*\)|getSmartAI\s*\(\s*\))\s*(?:->|\.|:)\s*$")
EMPTY_LITERAL: Final = re.compile(r'^(?:""|\'\'|QString\s*\(\s*\)|nil)$')


class Category(StrEnum):
    MISSING_BOTH = "missing_both"; MISSING_TIP = "missing_tip"; EMPTY_TIP = "empty_tip"
    UNPARSED = "unparsed"


MESSAGES: Final = {
    Category.MISSING_BOTH: "askForChoice omits except_choices and tip",
    Category.MISSING_TIP: "askForChoice omits tip",
    Category.EMPTY_TIP: "askForChoice passes an empty tip",
    Category.UNPARSED: "askForChoice call could not be parsed (unbalanced or bare call)",
}


@dataclass(frozen=True, slots=True)
class Finding:
    path: str; line: int; category: Category; arity: int; call: str

    @property
    def location(self) -> str:
        return f"{self.path}:{self.line}"

    def render(self) -> str:
        arity = f" ({self.arity} of {ROOM_ARITY} args)" if self.arity >= 0 else ""
        return f"{self.location}: {TAG}[{self.category.value}]: {MESSAGES[self.category]}{arity}; {FIX}: {self.call}"


@dataclass(frozen=True, slots=True)
class Rule:
    site: str; category: Category; reason: str


@dataclass(slots=True)
class Stats:
    room_calls: int = 0; ai_calls: int = 0; files: int = 0


class CheckerError(Exception): pass


def mask_non_code(text: str, lua: bool) -> str:
    """Blank comments and string contents (keeping quotes and newlines) so offsets match text."""
    out: list[str] = []
    index = 0
    length = len(text)

    def blank(segment: str) -> str:
        return "".join("\n" if ch == "\n" else " " for ch in segment)

    while index < length:
        if lua and text.startswith("--", index):
            long_open = re.match(r"--\[(=*)\[", text[index:])
            if long_open:
                close = "]" + long_open.group(1) + "]"
                end = text.find(close, index + long_open.end())
                end = length if end < 0 else end + len(close)
            else:
                end = text.find("\n", index)
                end = length if end < 0 else end
            out.append(blank(text[index:end])); index = end
            continue
        if lua and text[index] == "[":
            long_open = re.match(r"\[(=*)\[", text[index:])
            if long_open:
                close = "]" + long_open.group(1) + "]"
                end = text.find(close, index + long_open.end())
                end = length if end < 0 else end + len(close)
                out.append('"' + blank(text[index + 1:end - 1]) + '"'); index = end
                continue
        if not lua and text.startswith("//", index):
            end = text.find("\n", index)
            end = length if end < 0 else end
            out.append(blank(text[index:end])); index = end
            continue
        if not lua and text.startswith("/*", index):
            end = text.find("*/", index + 2)
            end = length if end < 0 else end + 2
            out.append(blank(text[index:end])); index = end
            continue
        if text[index] in {'"', "'"}:
            quote = text[index]
            cursor = index + 1
            while cursor < length and text[cursor] != quote and text[cursor] != "\n":
                cursor += 2 if text[cursor] == "\\" else 1
            end = min(cursor + 1, length)
            out.append(quote + blank(text[index + 1:end - 1]) + (text[end - 1] if end - 1 > index else ""))
            index = end
            continue
        out.append(text[index]); index += 1
    return "".join(out)


def split_args(masked: str, text: str, open_paren: int) -> tuple[list[str], int] | None:
    """Split the argument list starting after open_paren; returns raw args and the close offset."""
    start = open_paren + 1
    args: list[str] = []
    pairs = {"(": ")", "[": "]", "{": "}"}
    stack: list[str] = []
    for cursor in range(open_paren + 1, len(masked)):
        ch = masked[cursor]
        if ch in pairs:
            stack.append(pairs[ch])
        elif ch in {")", "]", "}"}:
            if not stack:
                if ch != ")":
                    return None
                last = text[start:cursor].strip()
                if last or args:
                    args.append(last)
                return args, cursor
            if stack.pop() != ch:
                return None
        elif ch == "," and not stack:
            args.append(text[start:cursor].strip()); start = cursor + 1
        elif ch == ";" and not stack:
            return None
    return None


def is_definition(prefix: str) -> bool:
    """`QString Room::askForChoice(` / `virtual QString askForChoice(` / `function X:askForChoice(`."""
    return bool(re.search(r"(?:\b(?:QString|void|virtual|function)\b[\w\s:*&<>,]*|::)\s*$", prefix))


def scan_text(path: str, text: str, stats: Stats | None = None) -> list[Finding]:
    lua = Path(path).suffix in LUA_SUFFIXES
    masked = mask_non_code(text, lua)
    member = LUA_MEMBER if lua else CPP_MEMBER
    findings: list[Finding] = []
    for match in CALL.finditer(masked):
        line_start = masked.rfind("\n", 0, match.start()) + 1
        prefix = masked[line_start:match.start()]
        line = masked.count("\n", 0, match.start()) + 1
        if is_definition(prefix):
            continue
        open_paren = match.end() - 1
        parsed = split_args(masked, text, open_paren)
        call = " ".join(text[match.start():(parsed[1] + 1) if parsed else match.end()].split())
        if not member.search(prefix):
            findings.append(Finding(path, line, Category.UNPARSED, -1, call))
            continue
        if parsed is None:
            findings.append(Finding(path, line, Category.UNPARSED, -1, call))
            continue
        args = parsed[0]
        if AI_RECEIVER.search(prefix) and len(args) == AI_ARITY:
            if stats is not None: stats.ai_calls += 1
            continue
        if stats is not None: stats.room_calls += 1
        if len(args) < 5:
            findings.append(Finding(path, line, Category.MISSING_BOTH, len(args), call))
        elif len(args) == 5:
            findings.append(Finding(path, line, Category.MISSING_TIP, len(args), call))
        elif len(args) == ROOM_ARITY and EMPTY_LITERAL.match(args[5]):
            findings.append(Finding(path, line, Category.EMPTY_TIP, len(args), call))
        elif len(args) > ROOM_ARITY:
            findings.append(Finding(path, line, Category.UNPARSED, len(args), call))
    return findings


def tracked_files(root: Path) -> set[Path] | None:
    """Product tree = tracked + untracked-but-not-ignored files; None when root is not a git checkout."""
    try:
        result = subprocess.run(["git", "-C", str(root), "ls-files", "-z", "--cached", "--others", "--exclude-standard"], capture_output=True, check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    return {(root / name).resolve() for name in result.stdout.decode("utf-8", "replace").split("\0") if name}


def iter_sources(root: Path, targets: list[str], tracked: set[Path] | None) -> list[Path]:
    files: list[Path] = []
    for target in targets:
        base = (root / target).resolve()
        if base.is_file():
            files.append(base)
        elif base.is_dir():
            files.extend(path for path in base.rglob("*") if path.is_file())
        else:
            raise CheckerError(f"scan path does not exist: {target}")
    return sorted({path for path in files if path.suffix in CPP_SUFFIXES | LUA_SUFFIXES and (tracked is None or path in tracked)})


def relative(root: Path, path: Path) -> str:
    try:
        return path.relative_to(root).as_posix()
    except ValueError:
        return path.as_posix()


def scan_paths(root: Path, sources: list[Path], stats: Stats) -> list[Finding]:
    findings: list[Finding] = []
    for path in sources:
        try:
            text = path.read_text(encoding="utf-8", errors="replace")
        except OSError as exc:
            raise CheckerError(f"cannot read source {path}: {exc}") from exc
        stats.files += 1
        findings.extend(scan_text(relative(root, path), text, stats))
    return sorted(findings, key=lambda item: (item.path, item.line, item.category.value))


def load_allowlist(path: Path) -> tuple[Rule, ...]:
    try:
        raw: JsonValue = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        raise CheckerError(f"invalid allowlist {path}: {exc}") from exc
    return parse_allowlist(raw)


def parse_allowlist(raw: JsonValue) -> tuple[Rule, ...]:
    if not isinstance(raw, dict) or set(raw) != {"version", "sites"}:
        raise CheckerError("allowlist must be an object with exactly 'version' and 'sites'")
    if raw["version"] != 1:
        raise CheckerError("allowlist version must be 1")
    sites = raw["sites"]
    if not isinstance(sites, list):
        raise CheckerError("allowlist.sites must be a list")
    rules: list[Rule] = []
    seen: set[str] = set()
    for index, row in enumerate(sites):
        label = f"allowlist.sites[{index}]"
        if not isinstance(row, dict) or set(row) != {"site", "category", "reason"}:
            raise CheckerError(f"{label} must have exactly site, category, reason")
        site, kind, reason = row["site"], row["category"], row["reason"]
        if not isinstance(site, str) or not re.fullmatch(r"[^:\s]+:\d+", site):
            raise CheckerError(f"{label}.site must be 'path:line'")
        if not isinstance(reason, str) or len(reason.strip()) < 10:
            raise CheckerError(f"{label}.reason must explain the exception (>= 10 chars)")
        try:
            category = Category(kind)
        except ValueError as exc:
            raise CheckerError(f"{label}.category {kind!r} is unknown") from exc
        if site in seen:
            raise CheckerError(f"{label} duplicates {site}")
        seen.add(site)
        rules.append(Rule(site, category, reason))
    return tuple(rules)


def apply_allowlist(findings: list[Finding], rules: tuple[Rule, ...], scanned: set[str]) -> tuple[list[Finding], list[Finding], list[Rule]]:
    documented = {(rule.site, rule.category) for rule in rules}
    allowed = [item for item in findings if (item.location, item.category) in documented]
    remaining = [item for item in findings if (item.location, item.category) not in documented]
    used = {item.location for item in allowed}
    stale = [rule for rule in rules if rule.site not in used and rule.site.rsplit(":", 1)[0] in scanned]
    return remaining, allowed, stale


GOOD_SAMPLES: Final = {
    "good/six_args.cpp": 'ctx.choice = room->askForChoice(ctx.owner, objectName(), "a+b", QVariant(), QString(), ":" + objectName());',
    "good/empty_except_literal.cpp": 'room->askForChoice(player, "huantu", choices.join("+"), QVariant::fromValue(ctx.invoker), "", ":huantu");',
    "good/multiline_nested.cpp": (
        "const QString c = room->askForChoice(target, objectName(),\n"
        "    choices.join(\"+\"), QVariant::fromValue(qMakePair(a, b)),\n"
        "    disabled.join(\"+\"),  // greyed options\n"
        "    QString(\":%1\").arg(objectName()));\n"
    ),
    "good/not_calls.cpp": (
        "QString askForChoice(ServerPlayer*player, const QString&skill_name, const QString&choices, const QVariant&data = QVariant());\n"
        "QString Room::askForChoice(ServerPlayer *player, const QString &skill_name, const QString &choices)\n{}\n"
        "// room->askForChoice(player, objectName(), \"a+b\");\n"
        "/* room->askForChoice(player, objectName(), \"a+b\"); */\n"
        "log(\"room->askForChoice(player, x)\");\n"
        "skill_name = ai->askForChoice(\"huashen\", skill_names.join(\"+\"), QVariant());\n"
        "void askForChoice(const QVariant &);\n"
    ),
    "good/lua_six_args.lua": (
        "local c = room:askForChoice(player, self:objectName(), table.concat(choices, \"+\"),\n"
        "    sgs.QVariant(), \"\", \":\" .. self:objectName())\n"
        "-- room:askForChoice(player, 'x', 'a+b')\n"
        "--[[ room:askForChoice(player, 'x', 'a+b') ]]\n"
        "function SmartAI:askForChoice(skill_name, choices, data) end\n"
    ),
}

BAD_SAMPLES: Final = {
    "bad/three_args.cpp": ('room->askForChoice(player, objectName(), "a+b");', Category.MISSING_BOTH),
    "bad/four_args.cpp": ('QString c = room->askForChoice(player, objectName(), choices.join("+"), QVariant::fromValue(target));', Category.MISSING_BOTH),
    "bad/five_args_no_tip.cpp": ('room->askForChoice(player, objectName(), "a+b", QVariant(), "b");', Category.MISSING_TIP),
    "bad/empty_tip.cpp": ('room->askForChoice(player, objectName(), "a+b", QVariant(), QString(), QString());', Category.EMPTY_TIP),
    "bad/multiline_four.cpp": ("if (room->askForChoice(target, objectName(),\n    \"yes+no\",\n    QVariant::fromValue(qMakePair(a, b))) == \"yes\") {}", Category.MISSING_BOTH),
    "bad/lua_three_args.lua": ('local c = room:askForChoice(player, "luaskill", "a+b")', Category.MISSING_BOTH),
    "bad/lua_five_args.lua": ('local c = room:askForChoice(player, "luaskill", "a+b", data, "b")', Category.MISSING_TIP),
}


def self_test() -> list[str]:
    """Returns the rendered BAD-sample errors; raises CheckerError on any contract miss."""
    for path, text in GOOD_SAMPLES.items():
        findings = scan_text(path, text)
        if findings:
            raise CheckerError(f"self-test flagged good sample {path}: " + "; ".join(item.render() for item in findings))
    rendered: list[str] = []
    for path, (text, expected) in BAD_SAMPLES.items():
        findings = scan_text(path, text)
        if [item.category for item in findings] != [expected]:
            raise CheckerError(f"self-test bad sample {path}: expected [{expected.value}], got {[item.category.value for item in findings]}")
        message = findings[0].render()
        if "fill except_choices and tip" not in message or not message.startswith(f"{path}:1: "):
            raise CheckerError(f"self-test bad sample {path}: error does not name file/line and fix: {message}")
        rendered.append(message)
    multiline = scan_text("bad/line.cpp", "\n\nfoo();\n" + BAD_SAMPLES["bad/multiline_four.cpp"][0])
    if [item.line for item in multiline] != [4]:
        raise CheckerError(f"self-test reported wrong line for multi-line call: {[item.line for item in multiline]}")
    allow = parse_allowlist({"version": 1, "sites": [{"site": "bad/three_args.cpp:1", "category": "missing_both", "reason": "self-test documented exception"}]})
    bad = scan_text("bad/three_args.cpp", BAD_SAMPLES["bad/three_args.cpp"][0]) + scan_text("bad/four_args.cpp", BAD_SAMPLES["bad/four_args.cpp"][0])
    remaining, allowed, stale = apply_allowlist(bad, allow, {"bad/three_args.cpp", "bad/four_args.cpp"})
    if len(allowed) != 1 or [item.path for item in remaining] != ["bad/four_args.cpp"] or stale:
        raise CheckerError("self-test allowlist did not suppress exactly the documented site")
    _, _, stale = apply_allowlist([], allow, {"bad/three_args.cpp"})
    if len(stale) != 1:
        raise CheckerError("self-test allowlist did not report a stale entry")
    rejected = 0
    for malformed in (
        {"version": 1, "sites": [{"site": "a.cpp:1", "category": "missing_both"}]},
        {"version": 1, "sites": [{"site": "a.cpp:1", "category": "missing_both", "reason": ""}]},
        {"version": 1, "sites": [{"site": "a.cpp", "category": "missing_both", "reason": "path without line"}]},
        {"version": 1, "sites": [{"site": "a.cpp:1", "category": "nope", "reason": "unknown category here"}]},
    ):
        try:
            parse_allowlist(malformed)
        except CheckerError:
            rejected += 1
    if rejected != 4:
        raise CheckerError(f"self-test allowlist rejected={rejected}, expected=4")
    return rendered


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Pref E1: skill askForChoice must fill except_choices and tip")
    parser.add_argument("paths", nargs="*", help=f"files/dirs relative to --root (default: {' '.join(DEFAULT_PATHS)})")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--allowlist", type=Path, default=DEFAULT_ALLOWLIST)
    parser.add_argument("--self-test", action="store_true", help="run built-in GOOD/BAD samples only")
    parser.add_argument("--summary", action="store_true", help="print per-file counts instead of every finding")
    parser.add_argument("--all-files", action="store_true", help="also scan untracked/ignored files (e.g. extensions/)")
    args = parser.parse_args(argv)
    try:
        if args.self_test:
            rendered = self_test()
            print(f"{TAG}: self-test good={len(GOOD_SAMPLES)} bad={len(BAD_SAMPLES)} allowlist=ok")
            print(f"{TAG}: self-test sample error: {rendered[0]}")
            return 0
        root = args.root.resolve()
        rules = load_allowlist(args.allowlist)
        stats = Stats()
        targets = args.paths or [path for path in DEFAULT_PATHS if (root / path).exists()]
        sources = iter_sources(root, targets, None if args.all_files else tracked_files(root))
        findings = scan_paths(root, sources, stats)
        scanned = {relative(root, path) for path in sources}
        remaining, allowed, stale = apply_allowlist(findings, rules, scanned)
    except CheckerError as exc:
        print(f"{TAG}: ERROR: {exc}")
        return 2
    if args.summary:
        per_file: dict[str, int] = {}
        for item in remaining:
            per_file[item.path] = per_file.get(item.path, 0) + 1
        for path, count in sorted(per_file.items(), key=lambda pair: (-pair[1], pair[0])):
            print(f"{count:6d} {path}")
    else:
        for item in remaining:
            print(item.render())
    for rule in stale:
        print(f"{TAG}: stale allowlist entry {rule.site}[{rule.category.value}]: no matching finding; remove it")
    counts = {kind.value: sum(1 for item in remaining if item.category == kind) for kind in Category}
    print(f"{TAG}: files={stats.files} room_calls={stats.room_calls} ai_calls_skipped={stats.ai_calls} "
          f"findings={len(remaining)} allowlisted={len(allowed)} stale={len(stale)} " +
          " ".join(f"{key}={value}" for key, value in counts.items()))
    return 1 if remaining or stale else 0


if __name__ == "__main__":
    sys.exit(main())
