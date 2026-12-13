#!/usr/bin/env python3
"""Rebuild the portable authoring API JSON from tracked blobs at a Git revision."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[2]
BASELINE = "cb7f04ec4437c4c8dd65d2afc871388a8b110669"
OUTPUT = ROOT / "docs/authoring-kit-v1/portable-api.json"

SWIG = "swig/sanguosha.i"
ASSEMBLY = "lua/skill_assembly.lua"
HELPERS = "lua/sgs_ex.lua"
LOADER = "lua/sanguosha.lua"
DIY = "src/dialog/authoring/context.json"

REFERENCES = {
    "Assembly.create": (ASSEMBLY, "function M.create(spec)"),
    "assembly:register": (ASSEMBLY, "function Assembly:register(extension, general)"),
    "assembly:effectRef": (ASSEMBLY, "function Assembly:effectRef(owner, rootInstanceID, id)"),
    "require": (LOADER, 'rawset(env, "require", function(name)'),
    "sgs.RequirePackage": (LOADER, "function sgs.RequirePackage(id, name)"),
    "sgs.Package": (SWIG, "Package(const char*name, Type pack_type = GeneralPack);"),
    "sgs.General": (SWIG, "explicit General(Package*package, const char*name, const char*kingdom,"),
    "sgs.LoadTranslationTable": (HELPERS, "function sgs.LoadTranslationTable(t)"),
    "sgs.Skill_Compulsory": (HELPERS, "local skill = sgs.LuaMaxCardsSkillV2(spec.name, spec.frequency or sgs.Skill_Compulsory)"),
    "CreateTriggerSkillV2": (HELPERS, "function sgs.CreateTriggerSkillV2(spec)"),
    "CreateMaxCardsSkillV2": (HELPERS, "function sgs.CreateMaxCardsSkillV2(spec)"),
    "isAlive": (SWIG, "bool isAlive() const;"),
    "hasSkill": (SWIG, "bool hasSkill(const char*skill_name, bool include_lose = false) const;"),
    "objectName": (SWIG, "QString objectName() const;"),
    "getEffectiveAmount": (SWIG, "int getEffectiveAmount(const SkillContext&ctx) const;"),
    "drawCards": (SWIG, "void drawCards(int n, const char*reason = nullptr, bool isTop = true, bool visible = false);"),
    "isWounded": (SWIG, "bool isWounded() const;"),
    "getHp": (SWIG, "int getHp() const;"),
    "toDamage": ("swig/qvariant.i", "DamageStruct toDamage() const{"),
    "ctx.original_data": (SWIG, "QVariant* original_data;"),
    "damage.to": (SWIG, "ServerPlayer*to;", "struct DamageStruct {"),
    "Damage": (SWIG, "Damage,"),
    "Damaged": (SWIG, "Damaged,"),
    "PostCardResponded": (SWIG, "PostCardResponded,"),
    "CardFinished": (SWIG, "CardFinished,"),
    "DamageComplete": (SWIG, "DamageComplete,"),
    "CardsMoveOneTime": (SWIG, "CardsMoveOneTime,"),
    "owner_deals_damage": ("src/server/damage-resolution-service.cpp",
                           "m_room.thread->trigger(Damage, &m_room, damage.from, data);"),
    "owner_takes_damage": ("src/server/damage-resolution-service.cpp",
                           "m_room.thread->trigger(Damaged, &m_room, damage.to, data);"),
    "owner_responds": ("src/server/player-decision-service.cpp",
                       "m_eventDispatcher.dispatch(PostCardResponded, player, askedData);"),
    "response_initiator": ("src/server/player-decision-service.cpp",
                           'responseFact.insert(QStringLiteral("from"),'),
    "response_performer": ("src/server/player-decision-service.cpp",
                           'responseFact.insert(QStringLiteral("player"),'),
    "single_peach_uses_card": ("src/server/gamerule.cpp",
                              "room->useCard(CardUseStruct(peach,player,dying.who))"),
}


def git(*args):
    return subprocess.check_output(["git", "-C", str(ROOT), *args])


def build(revision):
    commit = git("rev-parse", revision).decode().strip()
    paths = sorted({value[0] for value in REFERENCES.values()})
    blobs = {path: git("cat-file", "blob", f"{commit}:{path}") for path in paths}
    files = {path: source.decode("utf-8-sig").splitlines() for path, source in blobs.items()}
    references = {}
    for symbol, (path, needle, *anchor) in REFERENCES.items():
        start = next(i for i, line in enumerate(files[path]) if anchor[0] in line) if anchor else 0
        match = next((i for i in range(start, len(files[path])) if needle in files[path][i]), None)
        if match is None:
            raise ValueError(f"{symbol}: source citation vanished at {commit}:{path}")
        references[symbol] = {"path": path, "line": match + 1, "text": files[path][match].strip()}
    diy_blob = git("cat-file", "blob", f"{commit}:{DIY}")
    diy = json.loads(diy_blob)
    return {
        "schemaVersion": 1,
        "sourceCommit": commit,
        "rebuild": "python tools/authoring/build_portable_authoring_api.py",
        "sources": {path: hashlib.sha256(blob).hexdigest() for path, blob in blobs.items()},
        "references": references,
        "diyWorkbenchReferenceOnly": {
            "path": DIY,
            "sha256": hashlib.sha256(diy_blob).hexdigest(),
            "scope": diy["scope"],
            "globals": diy["globals"],
            "methods": diy["methods"],
        },
        "events": ["Damage", "Damaged", "PostCardResponded"],
        "methods": ["isAlive", "hasSkill", "objectName", "getEffectiveAmount", "drawCards",
                    "isWounded", "getHp", "toDamage"],
        "members": {"ctx": ["original_data"], "damage": ["to"]},
        "effects": {
            "trigger": {"id": "id", "kind": "kind", "base_amount": "amount", "frequency": "frequency",
                        "events": "events", "can_trigger": ["self", "event", "room", "player", "data"],
                        "on_effect": ["self", "event", "room", "player", "ctx"]},
            "maxcards": {"id": "id", "kind": "kind", "base_amount": "amount",
                         "correct_func": ["self", "ctx"]},
        },
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--revision", default=BASELINE)
    parser.add_argument("--output", type=Path, default=OUTPUT)
    args = parser.parse_args()
    args.output.write_bytes((json.dumps(build(args.revision), indent=2) + "\n").encode("utf-8"))


if __name__ == "__main__":
    main()
