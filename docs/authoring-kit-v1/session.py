#!/usr/bin/env python3
"""Manage a local author-kit profile and derive progress from supplied evidence."""
import argparse
from contextlib import contextmanager
import importlib.util
import json
import os
from pathlib import Path
import sys
import tempfile
import uuid

sys.dont_write_bytecode = True

KIT = Path(__file__).resolve().parent
CHECK_SPEC = importlib.util.spec_from_file_location("_authoring_kit_check", KIT / "check.py")
if CHECK_SPEC is None or CHECK_SPEC.loader is None:
    raise ImportError("cannot load the bundled authoring kit checker")
check = importlib.util.module_from_spec(CHECK_SPEC)
CHECK_SPEC.loader.exec_module(check)


@contextmanager
def profile_lock(profile):
    """Serialize local writers. An abandoned lock requires manual recovery."""
    lock = profile.with_name(profile.name + ".lock")
    try:
        handle = lock.open("x", encoding="ascii")
    except FileExistsError as exc:
        raise check.Invalid("private profile has another writer or an abandoned lock", "E_CONFLICT") from exc
    try:
        with handle:
            handle.write(f"{os.getpid()}\n")
        yield
    finally:
        lock.unlink()


def write_profile(path, state):
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=path.parent,
                                     prefix=".authoring-private-", delete=False) as output:
        temporary = Path(output.name)
        try:
            json.dump(state, output, ensure_ascii=False, indent=2)
            output.write("\n")
            output.close()
            temporary.replace(path)
        finally:
            temporary.unlink(missing_ok=True)


def evidence_key(record):
    return record["matchID"], record["decision"]["decisionID"]


def observe(state, record, character):
    schema = check.read_json(KIT / "schema" / "private.schema.json")
    check.validate(record, schema["$defs"]["evidence"], schema, "observation")
    binding = state["binding"]
    check.need(record["characterID"] == binding["characterID"], "foreign character evidence", "E_BINDING")
    actor = record["decision"]["actorProfileID"]
    check.need(actor is None or actor == binding["profileID"], "foreign profile evidence", "E_BINDING")
    for existing in state["evidence"]:
        if evidence_key(existing) != evidence_key(record):
            continue
        check.need(existing == record, "conflicting evidence for the same match and decision", "E_CONFLICT")
        return False
    had_cache = "candidateRoutes" in state
    state.pop("candidateRoutes", None)
    state["evidence"].append(record)
    _, _, unlocked, _ = check.check_private(state, character)
    if had_cache:
        state["candidateRoutes"] = sorted(unlocked)
    return True


def choose(state, actor_id, route_id, skill_id, progress):
    routes, _, unlocked, chosen = progress
    check.need(actor_id == state["binding"]["profileID"], "choice owner differs from binding", "E_BINDING")
    check.need(route_id in unlocked, "route has not reached its threshold", "E_CHOICE")
    original = chosen.get(route_id)
    if original is not None:
        check.need(original == skill_id, "this route already has a different choice", "E_CONFLICT")
        return False
    presented = [choice["skillID"] for choice in routes[route_id]["choices"]]
    check.need(skill_id in presented, "skill was not one of this route's candidates", "E_CHOICE")
    state.setdefault("selections", []).append({
        "routeID": route_id,
        "actorProfileID": actor_id,
        "origin": "human",
        "presentedSkillIDs": presented,
        "skillID": skill_id,
    })
    return True


def report(state, character, progress):
    routes, matches, unlocked, selections = progress
    skills = {skill["id"]: skill for skill in character["skills"]}
    result = []
    for route_id, route in routes.items():
        counted = sorted(matches[route_id])
        status = "observing"
        if route_id in unlocked:
            status = "ready"
        if route_id in selections:
            status = "chosen"
        result.append({
            "routeID": route_id,
            "name": route["name"],
            "reason": route["description"],
            "criterion": route["criterion"],
            "countedMatchIDs": counted,
            "matches": len(counted),
            "threshold": route["matchThreshold"],
            "status": status,
            "opportunityCoverage": "unknown",
            "candidates": [
                {**choice, "name": skills[choice["skillID"]]["name"],
                 "description": skills[choice["skillID"]]["description"]}
                for choice in route["choices"] if route_id in unlocked
            ],
            "chosenSkillID": selections.get(route_id),
        })
    return {
        "binding": {key: state["binding"][key] for key in ("profileID", "characterID",
                                                         "definitionVersion")},
        "observations": len(state["evidence"]),
        "styles": result,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--private", type=Path, required=True, help="profile JSON outside the public kit")
    parser.add_argument("--character", type=Path, default=KIT / "neutral",
                        help="character directory, defaults to the neutral character")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("bind", help="create a new private profile")
    observation = commands.add_parser("observe", help="import one local evidence record")
    observation.add_argument("evidence", type=Path)
    commands.add_parser("report", help="derive progress and candidate skills")
    selection = commands.add_parser("choose", help="record one owner's candidate choice")
    selection.add_argument("route")
    selection.add_argument("skill")
    selection.add_argument("--actor-profile-id", required=True)
    args = parser.parse_args()

    try:
        character = check.read_json(check.safe_path(args.character.resolve(strict=True), "character.json"))
        check.public_definition(character)
        check.need(character["startHP"] <= character["maxHP"], "startHP exceeds maxHP")
        profile = args.private.absolute()
        check.need(not profile.is_symlink(), "private profile cannot be a symbolic link", "E_BINDING")
        check.need(not profile.resolve().is_relative_to(KIT), "place the private profile outside the kit",
             "E_BINDING")
        if args.command == "report":
            state = check.read_json(profile)
            progress = check.check_private(state, character)
        else:
            with profile_lock(profile):
                if args.command == "bind":
                    check.need(not profile.exists() and not profile.is_symlink(),
                         "private profile already exists", "E_CONFLICT")
                    state = {
                        "schemaVersion": 1,
                        "binding": {
                            "profileID": str(uuid.uuid4()),
                            "characterID": character["id"],
                            "definitionVersion": character["version"],
                            "verifiedAccount": None,
                        },
                        "evidence": [],
                    }
                    changed = True
                else:
                    state = check.read_json(profile)
                    previous = check.check_private(state, character)
                    if args.command == "observe":
                        changed = observe(state, check.read_json(args.evidence), character)
                    else:
                        changed = choose(state, args.actor_profile_id, args.route, args.skill, previous)
                progress = check.check_private(state, character)
                if changed:
                    write_profile(profile, state)
        sys.stdout.buffer.write((json.dumps(report(state, character, progress), ensure_ascii=False, indent=2)
                                 + "\n").encode("utf-8"))
        return 0
    except (ValueError, OSError) as exc:
        print(f"FAIL {getattr(exc, 'code', None) or 'E_SCHEMA'} {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
