"""Build read-only review candidates. Never write to the source checkout."""
from __future__ import annotations

import difflib
from hashlib import sha256
import json
from pathlib import Path
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
TUXI_COMMIT = '8598ced6d54932bd70b16ea19528d0092e10e5ca'
# Protect locally authored changes inside the old decision, including comments.
TUXI_RESPONSE = '3be78ff7065c56b2bf7ed5164314b2f819ba3c21eb92b4cfe18bddcdeab14f07'


def unique(source, anchor):
    if source.count(anchor) != 1:
        raise ValueError(f'無法唯一定位 {anchor.strip()[:65]}')
    return source.index(anchor)


def between(source, start, stop):
    i, j = unique(source, start), unique(source, stop)
    if j <= i:
        raise ValueError(f'區段順序有變動 {start}')
    return source[i:j]


def materialize(path, source, blocks):
    """Apply non-overlapping, whole-line edits in memory. Preserve source EOL on export."""
    original = (ROOT / path).read_bytes()
    eol = '\r\n' if b'\r\n' in original else '\n'
    bom = '\ufeff' if original.startswith(b'\xef\xbb\xbf') else ''

    def encode(text):
        return (bom + text.replace('\n', eol)).encode()

    if encode(source) != original or not source.endswith('\n'):
        raise ValueError(f'{path} 內容或換行已變動，請重新確認檔案。')
    edits, parts = [], []
    for rank, (label, old, new) in enumerate(blocks):
        start = unique(source, old)
        if (start and source[start - 1] != '\n') or not old.endswith('\n') or (new and not new.endswith('\n')):
            raise ValueError(f'區段未涵蓋完整行 {label}')
        edits.append((start, rank, label, old, new))
    cursor, after = 0, ''
    for start, rank, label, old, new in sorted(edits):
        if cursor > start:
            raise ValueError(f'變更範圍重疊 {label}')
        after += source[cursor:start]
        a, b = old.splitlines(), new.splitlines()
        # Align on substantive statements. Unrelated blank lines and isolated
        # "end" tokens split rewritten Lua functions into misleading fragments.
        ops = difflib.SequenceMatcher(lambda line: line.strip() in ('', 'do', 'end', '{', '}'),
                                      a, b, autojunk=False).get_opcodes()
        parts.append(dict(rank=rank, label=label, start=source.count('\n', 0, start) + 1,
                          next=after.count('\n') + 1, count=len(a), size=len(b), ops=ops))
        after += new
        cursor = start + len(old)
    after += source[cursor:]
    patch = ''.join(difflib.unified_diff(source.splitlines(True), after.splitlines(True),
                                         'a/' + path, 'b/' + path))
    return dict(path=path, before=source, after=after, eol=eol, bom=bom, patch=patch,
                original=sha256(original).hexdigest(), candidate=sha256(encode(after)).hexdigest(),
                sections=sorted(parts, key=lambda p:p['rank']))


def historical(path, revision):
    return subprocess.check_output(['git', 'show', revision + ':' + path], cwd=ROOT,
                                   stderr=subprocess.PIPE).decode('utf-8-sig').replace('\r\n', '\n')


def reference_file(root, path, name, sha):
    blob = subprocess.check_output(['git', 'show', sha + ':' + path], cwd=root,
                                   stderr=subprocess.PIPE, timeout=10)
    return dict(path=path, name=name, sha=sha, text=blob.decode('utf-8'), hash=sha256(blob).hexdigest())


def tuxi_native(path, source):
    # Transplant exactly the historical implementation of this skill, never the
    # entire historical package. Unrelated working-tree changes stay on both sides.
    parent = historical(path, TUXI_COMMIT + '^')
    reference = historical(path, TUXI_COMMIT)
    card = 'TuxiCard::TuxiCard()'
    if path.endswith('.h'):
        blocks = [('技能牌宣告', between(parent, 'class TuxiCard :', 'class FanjianCard :'), '')]
    else:
        start = 'class Tuxi : public TriggerSkillV2'
        stop = 'class Tiandu : public TriggerSkillV2'
        registration = '    zhangliao->addSkill(new Tuxi);\n'
        blocks = [
            ('觸發、選人與逐目標結算', between(parent, start, stop), between(reference, start, stop)),
            ('選人輔助與視為技', between(parent, '// Selection, candidate count and settlement share canGet', start), ''),
            ('技能牌實作', between(parent, card, 'FanjianCard::FanjianCard()'), ''),
            ('技能牌註冊', '    addMetaObject<TuxiCard>();\n', ''),
            ('張遼掛載技能', registration, registration),
        ]
    check = parent
    for _, old, new in blocks:
        unique(check, old)
        check = check.replace(old, new)
    if check != reference:
        raise ValueError(f'未能完整重建 {TUXI_COMMIT[:8]} 的 {path} 變動。')
    return materialize(path, source, blocks)


def tuxi_ai(path, source):
    mapping = between(source, 'local skill_classes={', 'local function skill_card(')
    binding = 'TuxiCard="tuxi",'
    unique(mapping, binding)
    intent = between(source, 'sgs.ai_card_intention.TuxiCard = function', 'ai_skill_invoke.luoyi = function')
    pos = unique(source, 'local tuxi_mark = self.player:getStrategyMark("tuxi")')
    start = source.rindex('\ndo\n', 0, pos) + 1
    end = source.index('\nend\n', unique(source, 'ai_skill_use["@@tuxi"]')) + len('\nend\n')
    old = source[start:end]
    if sha256(old.encode()).hexdigest() != TUXI_RESPONSE:
        raise ValueError('本機 @@tuxi 策略已變更，請先對照新原稿。')
    replacement = (HERE / 'candidates/tuxi.lua').read_text(encoding='utf-8-sig').rstrip() + '\n'
    for name in ('ai_skill_playerschosen.tuxi', 'sgs.ai_playerchosen_intention.tuxi',
                 'sgs.ai_playerschosen_intention.tuxi'):
        unique(replacement, name)
        if name in source:
            raise ValueError(f'已存在 {name}，請核對重複登記。')
    return materialize(path, source, [
        ('選人策略與意圖入口', old, replacement),
        ('共用意圖判斷 · 巧變也會呼叫', intent, intent),
        ('技能牌類別映射', mapping, mapping.replace(binding, '')),
    ])


def tuxi(raw, cpp, ai, native_refs, ai_ref):
    try:
        header = Path(cpp).with_suffix('.h').as_posix()
        files = {'skill': [tuxi_native(p, raw[p]) for p in (cpp, header)],
                 'ai': [tuxi_ai(ai, raw[ai])]}
        for file, ref in zip(files['skill'], native_refs, strict=True):
            file['ref'] = ref
        files['ai'][0]['ref'] = ai_ref
        ref_cpp = native_refs[0]['text'].replace('\r\n', '\n')
        versions = [(f['path'], f['original'], f['candidate']) for group in files.values() for f in group]
        key = sha256(json.dumps(versions).encode()).hexdigest()
        body = between(files['skill'][0]['after'], 'class Tuxi : public TriggerSkillV2',
                       'class Tiandu : public TriggerSkillV2')
        return dict(
            key=key, commit=TUXI_COMMIT, files=files, matchesRef=ref_cpp.count(body) == 1,
            contract='C++ 從 @@tuxi 改為直接選人，AI 要同時改用 players_chosen。兩邊可以分開評，但須配套才能啟用。',
            notes={
                'skill': [
                    '技能沿用提交 ' + TUXI_COMMIT[:8] + '。摸牌階段由 cost 選人，人數上限取可選角色數與摸牌數的較小值，可取消。移除視為技、技能牌和註冊。',
                    '選人時檢查手牌數與可獲得性。抽取前一次核對全部目標，避免先拿一張後，第二名因張遼手牌增加而失效。',
                    '每次檢查牌仍在目標手中且可取得，呼叫 obtainCard 後才扣一張摸牌。尚待實戰檢查中途失牌、移動被攔截與額外效果次數。',
                ],
                'ai': [
                    '新擬 isolated 策略。只從伺服器名單選人，按共用推薦調整分數。允許少選或放棄，取消隨機補位、長技能名單與北伐專屬分支。',
                    '敵方優先看首輪主公和已知的桃、無懈可擊、酒，避開受益於空城或屯田的對手。友方保留志繼、鑿險、空城、連營等配合。',
                    '單選及多選都沿用巧變也會呼叫的 TuxiCard 意圖函式。移除舊技能牌產生流程。評分權重、意圖與配合時機尚待實戰。',
                ],
            })
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        # Fail closed for this pair only. Other generals and the working tree
        # remain available even on a checkout without the historical revision.
        return dict(error=f'候選已暫停，請重新核對來源。{exc}')


def code_review(snapshot, name):
    """Portable source review for an editor. Use the exact same ranges as the desk."""
    proposal = snapshot['proposals'][name]
    rows = ['# 界張遼【突襲】代碼對照', '']
    if proposal.get('error'):
        return '\n'.join([*rows, proposal['error'], ''])
    revision = snapshot['aiRevision']
    rows += [
        '[技能修改前](#技能修改前) · [技能修改後](#技能修改後) · '
        '[AI 修改前](#ai-修改前) · [AI 修改後](#ai-修改後)',
        '', proposal['contract'], '',
        f"- 修改前採用 `{snapshot['branch']}` 工作樹，HEAD 為 `{snapshot['head'][:8]}`，包含未提交內容。",
        f"- 技能取自 `{proposal['commit'][:8]}`，保留工作樹中其他技能的改動。"
        f"【突襲】類別與 `{snapshot['refName']}` 的 `{snapshot['ref'][:8]}` "
        + ('一致。' if proposal['matchesRef'] else '有差異。'),
    ]
    if revision:
        rows.append(f"- 外部 AI `origin/main` 為 `{revision['ref'][:8]}`，`standard-ai.lua` "
                    + ('與本機相同。' if revision['matches'] else '與本機有差異。'))
    rows += [f"- 候選識別碼 `{proposal['key']}`。僅供審閱，尚未套用或實戰驗收。", '']
    for kind, title, language in [('skill', '技能', 'cpp'), ('ai', 'AI ', 'lua')]:
        rows += [f"## {title.strip()}取捨", '', *['- ' + n for n in proposal['notes'][kind]], '']
        for side, action, key, count in [('before', '修改前', 'start', 'count'), ('after', '修改後', 'next', 'size')]:
            rows += [f'## {title}{action}', '']
            for file in proposal['files'][kind]:
                lines = file[side].splitlines(keepends=True)
                for block in file['sections']:
                    first, length = block[key], block[count]
                    rows += ['### ' + block['label'], '']
                    if not length:
                        rows += [f"`{file['path']}` 中的此區段已移除。", '']
                        continue
                    source = ''.join(lines[first-1:first-1+length])
                    rows += [f"`{file['path']}` · L{first}–{first+length-1}", '',
                             '```' + language + '\n' + source + '```', '']
    return '\n'.join(rows)
