"""Build a local general review desk from a native catalog and source snapshots."""
from __future__ import annotations

import argparse
import difflib
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from datetime import datetime

import proposals

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
OUT = ROOT / 'builds/general-review'
sys.path.insert(0, str(ROOT / 'tools/autotest'))
from runner_common import isolated_settings_env

CPP = 'src/package/standard-generals.cpp'
LANG = 'lang/zh_CN/Package/StandardGeneralPackage.lua'
AI = 'lua/ai/isolated/standard-ai.lua'
CACHE = OUT / 'catalog.json'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read(file):
    return Path(file).read_text(encoding='utf-8-sig')


def git(*args):
    return subprocess.check_output(['git', *args], cwd=ROOT).decode('utf-8-sig').strip()


def catalog(server, refresh):
    if refresh or not CACHE.is_file():
        userdata = OUT / 'catalog-userdata'
        env = isolated_settings_env(os.environ, userdata)
        env['QSAN_USER_DATA_ROOT'] = str(userdata)
        qt = Path(os.environ.get('QT_ROOT', 'H:/Qt6111/6.11.1/msvc2022_64'))
        env['PATH'] = os.pathsep.join([str(qt / 'bin'), str(ROOT / 'TODO/anime'), env['PATH']])
        env['QT_QPA_PLATFORM_PLUGIN_PATH'] = str(qt / 'plugins/platforms')
        proc = subprocess.run([str(server), '--asset-root', str(ROOT), '--acceptance-catalog'],
                              cwd=ROOT, env=env, capture_output=True, timeout=60)
        if proc.returncode:
            raise RuntimeError(f'catalog exit {proc.returncode}: {proc.stderr[-800:]!r}')
        raw = json.loads(proc.stdout)
        if raw.get('schema') != 1 or not raw.get('generals'):
            raise ValueError('Empty or unsupported native catalog')
        raw['source'] = dict(server=str(server.relative_to(ROOT)), sha=digest(server.read_bytes()),
                             time=datetime.now().isoformat(timespec='seconds'))
        data = compact(raw)
        temp = CACHE.with_suffix('.tmp')
        temp.write_text(json.dumps(data, ensure_ascii=False), encoding='utf-8')
        temp.replace(CACHE)
    return json.loads(read(CACHE))


def compact(data):
    # Many extensions attach the same invisible global triggers to every seat.
    # Keep visible direct definitions; keep the original registry identity.
    rows = []
    for g in data['generals']:
        row = {key: g[key] for key in ('name', 'translation', 'package', 'kingdom')}
        row['skills'] = [{key: s[key] for key in ('name', 'translation', 'description', 'v2', 'lord')}
                         for s in g['skills'] if s['direct'] and s['visible']]
        rows.append(row)
    return dict(generals=rows, schema=1, source=data['source'],
                code_identity=data['code_identity'], compact=True)


def code_blocks(source):
    # Index top-level declarations only. A helper name that merely shares a
    # prefix is not enough evidence to attribute it to the same skill.
    found = {}
    start = re.compile(r'^(?:class\s+(\w+)\s+(?:final\s+)?:\s*public\s+\w+|'
                       r'Skill \*(companionSkill)\(|'
                       r'static void ((?:save|forget)YijiGifts|giveYijiCards)\(|'
                       r'(?:[\w:*<>]+\s+)*\**(\w+)::\w+\s*\()', re.M)
    end = re.compile(r'^};?\s*$', re.M)
    for m in start.finditer(source):
        line_end = source.find('\n', m.start())
        key = next(v for v in m.groups() if v).lower()
        if not m[1] and source[m.start():line_end].rstrip().endswith('}'):
            found.setdefault(key, []).append([source.count('\n', 0, m.start()) + 1,
                                                       source[m.start():line_end].strip()])
            continue
        stop = end.search(source, m.end())
        if stop:
            part = source[m.start():stop.end()].rstrip()
            found.setdefault(key, []).append([source.count('\n', 0, m.start()) + 1, part])
    return found


def sources(sid, index):
    key = {'xcx_wusheng':'wusheng', 'xiaoxin_jijiu':'jijiu', 'xiaoxin_qingnang':'qingnang',
           'table_companion_hero_base':'companionskill'}.get(
        sid, sid.replace('_', '').lower())
    helpers = ['saveyijigifts','forgetyijigifts','giveyijicards'] if sid == 'yiji' else []
    return [block for suffix in ('', 'viewasskill', 'card', 'effect', 'buff', 'obtain',
                                 'clear', 'limit', 'maxcards', 'targetmod', 'redslash')
            for block in index.get(key + suffix, [])] + index.get(sid.replace('_', '') + 'peach', []) + [
                block for name in helpers for block in index.get(name, [])]


def texts(lua):
    return {m[1]:m[2] for m in re.finditer(r'^\s*\["([^"]+)"\]\s*=\s*"([^"\n]*)"', lua, re.M)}


def inspect_skill(sid, current, reference, ai_lines, lang, ref_lang):
    local, other = sources(sid, current), sources(sid, reference)
    code = '\n'.join(x[1] for x in local)
    remote = '\n'.join(x[1] for x in other)
    pattern = re.compile(r'(?<![\w])' + re.escape(sid) + r'(?![\w])', re.I)
    hooks = [[n, line.strip()] for n, line in ai_lines if pattern.search(line)]
    changes = '\n'.join(difflib.unified_diff(code.splitlines(), remote.splitlines(),
                                            'working', 'reference', n=2, lineterm=''))
    words = [[k, lang.get(k, ''), ref_lang.get(k, '')] for k in sorted(lang.keys() | ref_lang.keys())
             if pattern.search(k) and k != sid and not k.startswith(('illustrator:', 'designer:'))]
    calls = sorted(set(re.findall(r'\b(askFor\w+)\s*\(', code)))
    events = sorted(set(re.findall(r'<<\s*([A-Z][A-Za-z0-9_]+)\b', '\n'.join(
        line for line in code.splitlines() if 'events' in line))))
    return dict(local=local, other=other, changes=changes, hooks=hooks, words=words,
                marks=sorted(set(re.findall(r'"(&[\w-]+)"', code))),
                piles=sorted(set(re.findall(r'addToPile\("([\w-]+)"', code))),
                calls=calls, events=events, manual='ctx.manual_effect = true' in code)


def interface_sources(sha):
    """Collect navigable source excerpts, never infer a rendered result from a match."""
    container = 'src/ui/generic-cardcontainer-ui.cpp'
    tui = 'src/tui/tui-application-controller.cpp'
    renderer = 'src/tui/tui-renderer.cpp'
    sheet = 'google-sheets/apps-script/Table.gs'
    web = 'web/src/ui-room.ts'
    groups = {
        'qt': {
            'role': (container, 'void PlayerCardContainer::updateAvatar('),
            'hover': (container, 'void PlayerCardContainer::updateAvatarTooltip('),
            'mark': (container, 'void PlayerCardContainer::updateMark('),
            'pile': (container, 'void PlayerCardContainer::updatePile('),
            'hand': ('src/ui/dashboard.cpp', 'void Dashboard::addHandCards('),
            'equip': (container, 'void PlayerCardContainer::_updateEquips('),
            'fx': ('src/ui/roomscene.cpp', 'void RoomScene::doAnimation('),
        },
        'tui': {
            'role': (renderer, 'QString TuiRenderer::renderPlayers('),
            'hover': (tui, 'QString TuiApplicationController::resolveSkillHint('),
            'mark': (renderer, 'const QVariantMap markValues ='),
            'pile': (renderer, 'pileSummary <<'),
            'hand': ('src/tui/tui-board-view.cpp', 'void drawHand('),
            'equip': (tui, 'QString TuiApplicationController::renderEquipment('),
            'fx': (tui, 'QString TuiApplicationController::renderLog('),
        },
        'sheet': {key:(sheet,marker) for key,marker in [
            ('role','function roomSeatText_('), ('hover','function detailsFromSheet('),
            ('mark','function marksSummary_('), ('pile','function detailValues_('),
            ('hand','const hand = view.hand'), ('equip','function equipLabels_('),
            ('fx',"writeBlock_('QSAN Log'")]},
        'web': {key:(web,marker) for key,marker in [
            ('role','function photoCard('), ('hover','button.title = [playerHandLabel'),
            ('mark','const stateMarks = '), ('pile','const pileValue = '),
            ('hand','function handView('), ('equip','function dashboardEquips('),
            ('fx','const panel = el("section", { class: "log-panel"')]},
    }
    files = {path:read(ROOT / path) for group in groups.values() for path,_ in group.values()}
    files['ref/'+container] = git('show', sha+':'+container)
    groups['qt']['refPile'] = ('ref/'+container, 'QString PlayerCardContainer::yijiTooltip(')
    groups['qt']['clientMark'] = ('src/client/clientplayer.cpp', 'else if (mark.startsWith("&"))')
    files['src/client/clientplayer.cpp'] = read(ROOT / 'src/client/clientplayer.cpp')
    result = {}
    for platform, areas in groups.items():
        result[platform] = {}
        for area, (path, anchor) in areas.items():
            lines = files[path].splitlines()
            line = next((i for i,s in enumerate(lines) if anchor in s), None)
            if line is not None:
                result[platform][area] = [path, line+1, '\n'.join(lines[line:line+12])]
    versions = {}
    for key, entries in groups.items():
        paths = sorted({p for p, _ in entries.values() if not p.startswith('ref/')})
        versions[key] = digest(json.dumps([files[p] for p in paths], ensure_ascii=False).encode())[:20]
    return result, {p:versions[k] for k,clients in {
        'qt':('gui','linux','phone','old','xp','tv'), 'sheet':('sheet',), 'web':('web',), 'tui':('tui',)
    }.items() for p in clients}


def search_traditional(value):
    if sys.platform != 'win32':
        return ''
    import ctypes
    buf = ctypes.create_unicode_buffer(2 * len(value) + 8)
    # Windows traditional Chinese conversion is used only for search aliases.
    ctypes.windll.kernel32.LCMapStringW(0x0404, 0x04000000, value, -1, buf, len(buf))
    return buf.value


def archived_prompts(generals):
    """Index existing GUI prompt captures by directory and exact request key."""
    pairs = {(g['name'], s['name']) for g in generals for s in g['skills']}
    items = []
    for path in sorted((ROOT / 'builds').glob('acceptance-*/*/*/ui*/invoke_*/report.json')):
        general = path.parents[3].name
        skill = path.parent.name.removeprefix('invoke_')
        if (general, skill) not in pairs or not path.resolve().is_relative_to(ROOT):
            continue
        try:
            doc = json.loads(read(path))
        except (ValueError, OSError):
            continue
        if not isinstance(doc, dict) or doc.get('case') != path.parent.name:
            continue
        request = doc.get('request')
        body = request.get('body') if isinstance(request, dict) else None
        if not isinstance(body, list) or not body or body[0] != skill:
            continue
        images = {}
        for phase in ('presented', 'prompt', 'after_invoke', 'failed'):
            image = path.with_name(phase+'.png')
            if image.is_file() and image.resolve().is_relative_to(ROOT):
                images[phase] = image.relative_to(ROOT).as_posix()
        if images:
            items.append(dict(general=general, skill=skill, images=images,
                              file=path.relative_to(ROOT).as_posix(), result=str(doc.get('result', '')),
                              time=datetime.fromtimestamp(path.stat().st_mtime).isoformat(timespec='seconds')))
    return sorted(items, key=lambda item:item['time'], reverse=True)


def external_ai_revision(local):
    # The AI is versioned separately. Only inspect the local tracking branch,
    # never run an implicit pull or use the game repository's SHA for Lua.
    root = Path(os.environ.get('QSGS_EXTENSIONS_REPO', 'H:/Program file/Game/sgs/Qsgs/working/extensions'))
    if not (root / '.git').exists():
        return None
    try:
        sha = subprocess.check_output(['git', 'rev-parse', '--verify', 'refs/remotes/origin/main'],
                                      cwd=root, stderr=subprocess.PIPE, timeout=8).decode().strip()
        file = proposals.reference_file(root, 'ai/isolated/standard-ai.lua', 'origin/main', sha)
        text = file['text'].removeprefix('\ufeff').replace('\r\n', '\n')
        return dict(ref=sha, file=file, matches=text == local, oldHook='ai_skill_use["@@tuxi"]' in text,
                    newHook='ai_skill_playerschosen.tuxi' in text)
    except (OSError, subprocess.SubprocessError, UnicodeError):
        return None


def snapshot(data, ref):
    sha = git('rev-parse', '--verify', '--end-of-options', ref + '^{commit}')
    head = git('rev-parse', 'HEAD')
    ahead, behind = map(int, git('rev-list', '--left-right', '--count', head + '...' + sha).split())
    raw = {p:read(ROOT / p) for p in [CPP, 'src/package/standard-generals.h', LANG, AI, 'lua/ai/isolated/guanxing.lua',
                                      'lua/ai/isolated/ask-for-choice.lua', 'src/package/sp.cpp']}
    current = code_blocks(raw[CPP])
    native_refs = [proposals.reference_file(ROOT, path, ref, sha)
                   for path in (CPP, 'src/package/standard-generals.h')]
    reference = code_blocks(native_refs[0]['text'].removeprefix('\ufeff').replace('\r\n', '\n'))
    current['yicong'] = code_blocks(raw['src/package/sp.cpp']).get('yicong', [])
    reference['yicong'] = code_blocks(git('show', sha + ':src/package/sp.cpp')).get('yicong', [])
    lang, ref_lang = texts(raw[LANG]), texts(git('show', sha + ':' + LANG))
    hooks = [(i, line) for i, line in enumerate(raw[AI].splitlines(), 1)
             if re.search(r'\b(?:ai_\w+|register\w+)[.\[(]', line) and not line.lstrip().startswith('--')]
    pics = {p.stem.lower():p.name for p in (ROOT / 'image/generals/card').glob('*.jpg')}
    details = {}
    for g in data['generals']:
        g['image'] = pics.get(g['name'].lower())
        g['alias'] = search_traditional(' '.join([g['translation']] + [s['translation'] for s in g['skills']]))
        if g['package'] in ('standard', 'strengthen'):
            for s in g['skills']:
                sid = s['name']
                if sid not in details:
                    entry = inspect_skill(sid, current, reference, hooks, lang, ref_lang)
                    entry['file'] = 'src/package/sp.cpp' if sid == 'yicong' else CPP
                    if sid == 'guanxing':
                        entry['module'] = raw['lua/ai/isolated/guanxing.lua']
                    details[sid] = entry
    policy = digest((raw[AI]+raw['lua/ai/isolated/ask-for-choice.lua']).encode())
    for g in data['generals']:
        for skill in g['skills']:
            d = details.get(skill['name']) if g['package'] in ('standard','strengthen') else None
            skill['stamp'] = digest(json.dumps([g['name'], skill, d, data['code_identity'].get('code_id'),
                                                 policy if d else None],
                                                sort_keys=True, ensure_ascii=False).encode())[:20]
    routes, versions = interface_sources(sha)
    revision = external_ai_revision(raw[AI])
    candidate = proposals.tuxi(raw, CPP, AI, native_refs, revision.pop('file') if revision else None)
    return dict(generals=data['generals'], details=details, catalog=data['source'], routes=routes, uiVersions=versions,
                proposals={'zhangliao/tuxi': candidate},
                aiRevision=revision, refName=ref, ahead=ahead, behind=behind,
                standardAI=raw[AI].splitlines(), archive=archived_prompts(data['generals']),
                codeId=data['code_identity'].get('code_id', ''), ref=sha,
                head=head, branch=git('branch', '--show-current'),
                files={p:digest(raw[p].encode()) for p in raw}, generated=datetime.now().isoformat(timespec='seconds'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--refresh', action='store_true', help='Reload the native registry without starting a game')
    parser.add_argument('--server', type=Path, default=Path('release/qsanguosha_server.exe'))
    parser.add_argument('--ref', default='origin/debug', help='Local reference to compare with the working tree')
    parser.add_argument('--open', action='store_true')
    parser.add_argument('--proposal', nargs='?', const='zhangliao/tuxi', metavar='GENERAL/SKILL',
                        help='Open a proposal directly (default: zhangliao/tuxi)')
    args = parser.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    server = (ROOT / args.server).resolve()
    data = catalog(server, args.refresh)
    if not data.get('compact'):
        raise ValueError('Registry cache format changed. Run review-generals.bat --refresh.')
    snap = snapshot(data, args.ref)
    snap['serverChanged'] = not server.is_file() or digest(server.read_bytes()) != snap['catalog']['sha']
    if args.proposal and args.proposal not in snap['proposals']:
        parser.error('Unknown proposal. Available: ' + ', '.join(snap['proposals']))
    for name, proposal in snap['proposals'].items():
        print(name, proposal.get('error') or f"candidate {proposal['key'][:12]} (review only)")
        report = OUT / (name.replace('/', '-') + '.md')
        pending = report.with_suffix('.md.tmp')
        pending.write_text(proposals.code_review(snap, name), encoding='utf-8')
        pending.replace(report)
    page = read(HERE / 'index.html').replace('/*STYLE*/', read(HERE / 'desk.css') + '\n' + read(HERE / 'proposal.css'))
    payload = json.dumps(snap, ensure_ascii=False, separators=(',', ':')).replace('<', r'\u003c')
    script = read(HERE / 'proposal.js') + '\n' + read(HERE / 'desk.js')
    page = page.replace('/*SCRIPT*/', script).replace('<!--DATA-->', payload)
    path = OUT / 'index.html'
    tmp = path.with_suffix('.tmp')
    tmp.write_text(page, encoding='utf-8')
    tmp.replace(path)
    print(f"{path} | {len(snap['generals'])} generals | {len(snap['details'])} standard skill IDs")
    if args.open:
        import webbrowser
        webbrowser.open(path.as_uri() + ('#' + args.proposal + '/proposal' if args.proposal else ''))


if __name__ == '__main__':
    main()

