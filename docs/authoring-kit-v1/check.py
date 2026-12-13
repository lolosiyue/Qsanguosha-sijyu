#!/usr/bin/env python3
"""Offline authoring checks. Lua is compiled for syntax only and never loaded."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

KIT = Path(__file__).resolve().parent


class Invalid(ValueError):
    def __init__(self, message, code=None):
        super().__init__(message)
        self.code = code


def need(condition, message, code=None):
    if not condition:
        raise Invalid(message, code)


def read_json(path):
    def unique(pairs):
        result = {}
        for key, value in pairs:
            need(key not in result, f"{path}: duplicate key {key}")
            result[key] = value
        return result

    def bad_number(value):
        raise Invalid(f"{path}: invalid JSON number {value}")

    return json.loads(path.read_text(encoding="utf-8"), object_pairs_hook=unique,
                      parse_constant=bad_number)


def validate(value, schema, root, label):
    """Evaluate the JSON Schema keywords used by this kit."""
    if "$ref" in schema:
        target = schema["$ref"].removeprefix("#/$defs/")
        validate(value, root["$defs"][target], root, label)
        return
    if "oneOf" in schema:
        matches = 0
        for choice in schema["oneOf"]:
            try:
                validate(value, choice, root, label)
            except Invalid:
                continue
            matches += 1
        need(matches == 1, f"{label}: expected exactly one permitted shape")
        return
    for keyword, operation in [
        ("const", lambda x: type(value) is type(x) and value == x),
        ("enum", lambda x: any(type(value) is type(item) and value == item for item in x)),
        ("type", lambda x: type(value) is {
            "object": dict, "array": list, "string": str, "integer": int,
            "boolean": bool, "null": type(None),
        }[x]),
    ]:
        if keyword in schema:
            need(operation(schema[keyword]), f"{label}: violates {keyword} {schema[keyword]}")
    if isinstance(value, dict):
        required = set(schema.get("required", []))
        properties = schema.get("properties", {})
        need(required <= value.keys(), f"{label}: missing {sorted(required - value.keys())}")
        if schema.get("additionalProperties") is False:
            need(value.keys() <= properties.keys(),
                 f"{label}: unexpected fields {sorted(value.keys() - properties.keys())}")
        for key in value.keys() & properties.keys():
            validate(value[key], properties[key], root, f"{label}.{key}")
    if isinstance(value, list):
        for keyword, actual in (("minItems", len(value)), ("maxItems", len(value))):
            if keyword in schema:
                valid = (actual >= schema[keyword] if keyword == "minItems"
                         else actual <= schema[keyword])
                need(valid, f"{label}: violates {keyword}")
        if schema.get("uniqueItems"):
            need(len(value) == len({json.dumps(x, sort_keys=True) for x in value}),
                 f"{label}: duplicate array member")
        if "items" in schema:
            for index, item in enumerate(value):
                validate(item, schema["items"], root, f"{label}[{index}]")
    if isinstance(value, str):
        need(len(value) >= schema.get("minLength", 0), f"{label}: empty string")
        if "pattern" in schema:
            need(re.search(schema["pattern"], value) is not None, f"{label}: wrong format")
    if type(value) is int:
        need(value >= schema.get("minimum", value), f"{label}: below minimum")
        need(value <= schema.get("maximum", value), f"{label}: above maximum")


def apply_schema(value, name):
    schema = read_json(KIT / "schema" / f"{name}.schema.json")
    validate(value, schema, schema, name)


def index(items, kind):
    result = {entry["id"]: entry for entry in items}
    need(len(result) == len(items), f"duplicate {kind} ID")
    return result


FACT_PHASES = {
    "actual_recover": {"CardFinished"},
    "actual_damage": {"CardFinished", "DamageComplete"},
    "move": {"CardFinished", "PostCardResponded", "CardsMoveOneTime"},
    "use_card": {"CardFinished"},
    "respond_card": {"PostCardResponded"},
}


def public_definition(value):
    apply_schema(value, "character")
    identity = value["id"]
    need(identity.startswith(value["packageID"] + "_"), "character ID needs package prefix")
    skills = index(value["skills"], "skill")
    routes = index(value["routes"], "route")
    implementations = set()
    for skill in skills.values():
        need(skill["id"].startswith(identity + "_"), "skill ID needs character prefix")
        effects = index(skill["effects"], f"{skill['id']} effect")
        need(sum(e["kind"] in {"active", "viewas"} for e in effects.values()) <= 1,
             "each skill permits at most one active/viewas")
        current = {"data" if "operation" in e else "lua" for e in effects.values()}
        need(len(current) == 1, "each skill uses one effect implementation")
        implementations.update(current)
    declared = "hybrid" if len(implementations) == 2 else next(iter(implementations))
    need(value["implementation"] == declared, "character implementation disagrees with skills")
    links = set(value["startSkills"])
    need(links <= skills.keys(), "unknown starting skill")
    for route in routes.values():
        criterion = route["criterion"]
        need(criterion["timing"] in FACT_PHASES[criterion["factKind"]],
             "result fact is incompatible with settlement timing")
        for reward in route["choices"]:
            skill_id = reward["skillID"]
            need(skill_id in skills, f"unknown reward skill {skill_id}")
            need(skill_id not in links, f"duplicate grant or starting skill {skill_id}")
            need(reward["effectID"] in {e["id"] for e in skills[skill_id]["effects"]},
                 f"unknown effectRef in reward {skill_id}")
            links.add(skill_id)
    need(links == skills.keys(), "unreferenced skill")


def safe_path(root, relative):
    parts = relative.split("/")
    need(all(re.fullmatch(r"[a-z0-9][a-z0-9_.-]*", part) and not part.endswith(".")
             and part.split(".")[0] not in {"con", "prn", "aux", "nul",
                                              *[f"com{i}" for i in range(1, 10)],
                                              *[f"lpt{i}" for i in range(1, 10)]}
             for part in parts), f"invalid portable path {relative}")
    path = root
    for part in parts:
        path = path / part
        need(not path.is_symlink() and path.resolve() == path.absolute(),
             f"redirected path {relative}")
    need(path.is_file(), f"missing package file {relative}")
    return path


def lua_string(value):
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"').replace(
        "\n", "\\n").replace("\r", "\\r").replace("\t", "\\t") + '"'


def expected_entry(character):
    """Package entry is metadata; custom callbacks belong to the declared module."""
    package = character["packageID"]
    lines = [
        f'local extension = sgs.Package("{package}")',
        f'local skills = sgs.RequirePackage("{package}", "skills")',
        f'local general = sgs.General(extension, "{character["id"]}", "{character["kingdom"]}",',
        f'    {character["maxHP"]}, {str(character["gender"] == "male").lower()}, false, false, {character["startHP"]}, {character["armor"]})',
    ]
    for position, skill in enumerate(lua_skills(character), 1):
        owner = ", general" if skill["id"] in character["startSkills"] else ""
        lines.append(f"skills[{position}]:register(extension{owner})")
    lines.extend(["", "sgs.LoadTranslationTable {"])
    titles = [(package, character["name"]), (character["id"], character["name"])]
    for skill in lua_skills(character):
        titles.extend([(skill["id"], skill["name"]), (":" + skill["id"], skill["description"])])
    for key, title in titles:
        lines.append(f"    [{lua_string(key)}] = {lua_string(title)},")
    return "\n".join(lines + ["}", "", "return extension", ""])


def lua_skills(character):
    return [skill for skill in character["skills"] if "implementation" in skill["effects"][0]]


def package_files(root, character, seal):
    manifest_path = root / "manifest.json"
    if character["implementation"] == "data":
        need(not seal, "data character has no Lua manifest to seal")
        need(not manifest_path.exists() and not manifest_path.is_symlink()
             and not (root / "lua").exists() and not (root / "lua").is_symlink(),
             "data character must not contain a Lua package")
        return (), None
    expected = ("lua/character.lua", "lua/skills.lua")
    manifest = {
        "schema_version": 1, "engine_api": 1, "id": character["packageID"],
        "version": character["version"], "dependencies": [], "assets": {},
        "extensions": [{"name": character["packageID"], "script": "lua/character.lua",
                        "dependencies": [], "libs": ["lua/skills.lua"], "lang": [], "ai": []}],
        "files": [],
    }
    for relative in expected:
        path = safe_path(root, relative)
        source = path.read_bytes()
        manifest["files"].append({"path": relative, "role": "rules", "size": len(source),
                                  "sha256": hashlib.sha256(source).hexdigest()})
    declared = {safe_path(root, relative) for relative in expected}
    for item in (root / "lua").rglob("*"):
        need(not item.is_symlink() and item.resolve() == item.absolute(), f"redirected file {item}")
        need(item.is_dir() or item in declared, f"undeclared Lua package file {item}")
    if seal:
        if manifest_path.exists() or manifest_path.is_symlink():
            safe_path(root, "manifest.json")
        return expected, manifest
    actual = read_json(safe_path(root, "manifest.json"))
    need(isinstance(actual, dict), "package manifest must be an object")
    if isinstance(actual.get("files"), list) and all(
        isinstance(item, dict) and isinstance(item.get("path"), str)
        for item in actual["files"]
    ):
        actual["files"].sort(key=lambda item: item["path"])
    need(json.dumps(actual, sort_keys=True) == json.dumps(manifest, sort_keys=True),
         "manifest identity, declarations, inventory, size or SHA-256 mismatch", "E_HASH")
    return expected, None


def run_compiler(expected, root, executable):
    if not expected:
        return None
    compiler = shutil.which(executable)
    if compiler is None:
        return "找不到 Lua 5.4.x luac"
    try:
        version = subprocess.run([compiler, "-v"], capture_output=True, text=True, timeout=10)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return f"無法辨識 Lua compiler 版本 ({exc})"
    banner = version.stdout + version.stderr
    if version.returncode or not re.match(r"^Lua 5\.4\.\d+(?:\s|$)", banner.strip()):
        return f"需要 Lua 5.4.x luac，探測輸出 {banner.strip()!r}"
    for relative in expected:
        try:
            result = subprocess.run([compiler, "-p", "--", str(root / relative)],
                                    capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.TimeoutExpired) as exc:
            return f"無法完成 Lua 語法檢查 ({exc})"
        need(result.returncode == 0, f"{relative}: {result.stderr.strip() or 'luac -p failed'}",
             "E_LUA_SYNTAX")
    return None


TOKEN = re.compile(
    r'(?P<space>[ \t\r\n]+)|(?P<comment>--(?!\[=*\[)[^\r\n]*)|'
    r'(?P<string>"(?:[^"\\\r\n]|\\["\\nrt])*")|(?P<name>[A-Za-z_][A-Za-z_0-9]*)|'
    r'(?P<int>0|[1-9][0-9]*)|(?P<symbol>==|~=|<=|>=|[{}(),.=<>:+*/%#;\[\]-])'
)
LUA_KEYWORDS = set("and break do else elseif end false for function if in local nil not or "
                   "repeat return then true until while".split())


def tokens(source):
    result = []
    cursor = 0
    while cursor < len(source):
        token = TOKEN.match(source, cursor)
        need(token is not None, f"unsupported Lua token at offset {cursor}")
        cursor = token.end()
        if token.lastgroup not in {"space", "comment"}:
            result.append(token.group())
    return result


class Module:
    """Read literal Assembly declarations; scan callbacks against the portable API."""
    def __init__(self, source, api):
        self.stream = iter(tokens(source))
        self.token = next(self.stream, None)
        self.api = api

    def take(self, *expected):
        for value in expected:
            need(self.token == value, f"Lua module: expected {value!r}, got {self.token!r}")
            self.token = next(self.stream, None)

    def optional(self, value):
        if self.token == value:
            self.take(value)

    def callback(self, parameters):
        self.take("function", "(")
        names = set(parameters)
        for index, name in enumerate(parameters):
            if index:
                self.take(",")
            self.take(name)
        self.take(")")
        open_blocks = 1
        previous = None
        while open_blocks:
            name = self.token
            need(name is not None, "Lua callback is missing end")
            self.take(name)
            if previous == ":":
                need(name in self.api["methods"] and self.token == "(",
                     f"unknown Lua method {name}")
            elif previous == ".":
                namespace = self.member_namespace
                need(name in self.api["members"].get(namespace, []),
                     f"unknown Lua field {namespace}.{name}")
            elif previous == "local":
                need(re.fullmatch("[a-z][a-z0-9_]*", name) and name not in
                     LUA_BLOCKED_NAMES and self.token == "=", "use 'local name = expression'")
                names.add(name)
            elif re.fullmatch("[A-Za-z_][A-Za-z_0-9]*", name) and name not in LUA_KEYWORDS:
                need(name in names, f"unknown Lua identifier {name}")
                need(self.token not in {"=", "(", "[", "{"},
                     f"Lua names are local values, not dynamic APIs: {name}")
                if self.token == ".":
                    self.member_namespace = name
            elif name == ".":
                need(previous in names, "computed API fields are outside the portable subset")
            elif name == ":":
                need(previous in names or previous in sum(self.api["members"].values(), []),
                     "dynamic Lua method receiver")
            elif name in {"function", "while", "for", "do", "repeat", "until", "break",
                          "[", "]", "{", "}", ";"}:
                raise Invalid(f"unsupported callback token {name}")
            elif name == "if":
                open_blocks += 1
            elif name == "end":
                open_blocks -= 1
            previous = name

    def effect(self, definition):
        self.take("{")
        fields = set()
        contract = self.api["effects"][definition["kind"]]
        while self.token != "}":
            key = self.token
            need(key in contract and key not in fields, f"unknown or duplicate effect field {key!r}")
            fields.add(key)
            self.take(key, "=")
            value = contract[key]
            if value == "id":
                self.take(lua_string(definition["id"]))
            elif value == "kind":
                self.take(lua_string(definition["kind"]))
            elif value == "amount":
                self.take(str(definition["amount"]))
            elif value == "frequency":
                self.take("sgs", ".", "Skill_Compulsory")
            elif value == "events":
                self.take("{")
                known = set(self.api["events"])
                while True:
                    self.take("sgs", ".")
                    need(self.token in known, f"unknown or duplicate Lua event {self.token!r}")
                    known.remove(self.token)
                    self.take(self.token)
                    if self.token != ",":
                        break
                    self.take(",")
                    if self.token == "}":
                        break
                self.take("}")
            else:
                self.callback(value)
            if self.token != "}":
                self.take(",")
        need(fields == contract.keys(), f"missing effect fields {sorted(contract.keys() - fields)}")
        self.take("}")
        self.optional(",")

    def check(self, character):
        self.take("local", "Assembly", "=", "require", "(", '"lua.skill_assembly"', ")", "return", "{")
        for skill in lua_skills(character):
            self.take("Assembly", ".", "create", "{", "name", "=", lua_string(skill["id"]), ",",
                      "effects", "=", "{")
            for effect in skill["effects"]:
                self.effect(effect)
            self.take("}")
            self.optional(",")
            self.take("}")
            self.optional(",")
        self.take("}")
        need(self.token is None, "extraneous Lua module content")


LUA_BLOCKED_NAMES = LUA_KEYWORDS | {"sgs", "require", "self", "event", "room", "player", "data", "ctx"}


def check_lua_surface(root, character):
    entry = (root / "lua/character.lua").read_text(encoding="utf-8")
    need(tokens(entry) == tokens(expected_entry(character)), "Lua package entry disagrees with metadata")
    api = read_json(KIT / "portable-api.json")
    module = (root / "lua/skills.lua").read_text(encoding="utf-8")
    Module(module, api).check(character)


def check_private(value, character):
    apply_schema(value, "private")
    binding = value["binding"]
    need(binding["characterID"] == character["id"], "private character ID mismatch", "E_BINDING")
    need(binding["definitionVersion"] == character["version"], "private definition version mismatch",
         "E_BINDING")
    routes = index(character["routes"], "route")
    matches = {route_id: set() for route_id in routes}
    observations = set()
    for evidence in value["evidence"]:
        decision = evidence["decision"]
        settlement = evidence["settlement"]
        fact = evidence["fact"]
        options = index(decision["legalOptions"], "frozen option")
        key = evidence["matchID"], decision["decisionID"]
        need(key not in observations, "duplicate match/decision evidence")
        observations.add(key)
        need(decision["selectedOptionID"] in options, "selected option absent at decision")
        need(settlement["timing"] in FACT_PHASES[fact["kind"]], "invalid timing/fact pair")
        need(decision["watermark"] <= settlement["watermark"], "watermark moved backwards")
        need(fact["sequence"] <= settlement["watermark"], "result exceeds settlement watermark")
        selected = options[decision["selectedOptionID"]]
        if fact["kind"] == "respond_card":
            performer = recipient = fact["responderPlayerID"]
        else:
            performer = fact["fromPlayerID"]
            recipient = fact["toPlayerID"]
        eligible = (
            evidence["complete"] and evidence["matchFinalized"] and evidence["eligibleMatch"]
            and evidence["characterID"] == binding["characterID"]
            and decision["actorProfileID"] == binding["profileID"]
            and decision["controllerPlayerID"] == decision["controlledPlayerID"]
            and decision["startedAsBoundPlayer"]
            and decision["origin"] == "human" and decision["voluntary"]
            and any((o["action"], o["targetPlayerID"]) !=
                    (selected["action"], selected["targetPlayerID"]) for o in options.values())
            and settlement["attributionComplete"]
            and settlement["causeDecisionID"] == decision["decisionID"]
            and fact["causeEventID"] == settlement["causeEventID"]
            and performer == decision["controlledPlayerID"]
            and decision["watermark"] < fact["sequence"]
        )
        if not eligible:
            continue
        for route_id, route in routes.items():
            criterion = route["criterion"]
            condition = criterion["actorCondition"]
            if (selected["action"] == criterion["action"]
                    and selected["targetPlayerID"] == recipient
                    and (condition == "any" or decision["actorWounded"] is (condition == "wounded"))
                    and settlement["timing"] == criterion["timing"]
                    and fact["kind"] == criterion["factKind"]
                    and fact["amount"] >= criterion["minimumAmount"]
                    and ("self" if recipient == decision["controlledPlayerID"]
                         else "other") == criterion["recipient"]):
                matches[route_id].add(evidence["matchID"])
    unlocked = {route_id for route_id, route in routes.items()
                if len(matches[route_id]) >= route["matchThreshold"]}
    if "candidateRoutes" in value:
        need(set(value["candidateRoutes"]) == unlocked, "candidate routes disagree with evidence")
    selections = {}
    for selection in value.get("selections", []):
        route_id = selection["routeID"]
        need(route_id not in selections, "duplicate route selection")
        need(route_id in unlocked and selection["actorProfileID"] == binding["profileID"]
             and selection["origin"] == "human", "selection lacks eligible owner/candidate")
        choices = {reward["skillID"] for reward in routes[route_id]["choices"]}
        need(set(selection["presentedSkillIDs"]) == choices and selection["skillID"] in choices,
             "selection does not match the frozen candidate choice set")
        selections[route_id] = selection["skillID"]
    return routes, matches, unlocked, selections


def main():
    command = argparse.ArgumentParser(description=__doc__)
    command.add_argument("character", type=Path, help="directory containing character.json")
    command.add_argument("--private", type=Path, help="optional portable private progress JSON")
    command.add_argument("--luac", default="luac")
    command.add_argument("--seal", action="store_true",
                         help="generate or replace the package manifest after verification")
    command.add_argument("--print-entry", action="store_true",
                         help="print UTF-8 Lua package metadata scaffold only")
    args = command.parse_args()
    phase = "E_SCHEMA"
    try:
        root = args.character.resolve(strict=True)
        character = read_json(safe_path(root, "character.json"))
        public_definition(character)
        need(character["startHP"] <= character["maxHP"], "startHP exceeds maxHP")
        if args.print_entry:
            need(not args.private and not args.seal, "--print-entry is a separate operation")
            need(bool(lua_skills(character)), "data character has no Lua entry")
            sys.stdout.buffer.write(expected_entry(character).encode("utf-8"))
            return 0
        phase = "E_MANIFEST"
        sources, manifest = package_files(root, character, args.seal)
        unverified = run_compiler(sources, root, args.luac)
        if sources:
            phase = "E_API"
            check_lua_surface(root, character)
        if args.private:
            phase = "E_SCHEMA"
            check_private(read_json(args.private), character)
        if unverified:
            print(f"UNVERIFIED {character['id']}: {unverified}")
            return 2
        if manifest is not None:
            phase = "E_MANIFEST"
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=root,
                                             delete=False) as output:
                temporary = Path(output.name)
                try:
                    json.dump(manifest, output, ensure_ascii=False, indent=2)
                    output.write("\n")
                    output.close()
                    temporary.replace(root / "manifest.json")
                finally:
                    temporary.unlink(missing_ok=True)
        print(f"PASS {character['id']}")
        return 0
    except (ValueError, OSError) as exc:
        print(f"FAIL {getattr(exc, 'code', None) or phase} {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
