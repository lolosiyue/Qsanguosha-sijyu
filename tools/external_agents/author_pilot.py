"""Run local strategies in a native duel or a fixed skill scenario (Linux)."""
import argparse
from collections import Counter
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
from queue import Empty, Queue
import secrets
import subprocess
import tempfile
import threading
import time

import hybrid50
from game_client import Client
from external_agent_driver import action_sig, max_seq

KINDS = {0: "play", 1: "responseUse", 2: "invoke", 7: "discard", 9: "cardChosen",
         11: "player", 13: "response"}
RUN_POLICY = """
import json, resource, runpy, sys
for key, limit in [(resource.RLIMIT_AS, 128 << 20), (resource.RLIMIT_CPU, 1),
                   (resource.RLIMIT_FSIZE, 4096), (resource.RLIMIT_NOFILE, 32),
                   (resource.RLIMIT_NPROC, 1), (resource.RLIMIT_CORE, 0)]:
    resource.setrlimit(key, (limit, limit))
request = json.load(sys.stdin)
choose = runpy.run_path('/strategy.py')['choose']
print(json.dumps(choose(request['observation'], request['options'])))
"""


def read_bootstraps(stream, messages):
    try:
        for line in stream:
            if line.startswith(b'QSAN_AGENT_BOOTSTRAP '):
                messages.put(json.loads(line.split(b' ', 1)[1]))
    finally:
        messages.put(None)


def card_choices(q, world):
    offered = q['choiceOptions']
    context = offered['context']
    target = context['target']
    players = [world['self'], *world['players']]
    who = next(p for p in players if p['objectName'] == target)
    hand = world['handCards'] if who is world['self'] else who['knownCards']
    zones = {card['effectiveId']: zone for zone, cards in
             [('hand', hand), ('equip', who['equips']), ('judge', who['judgingArea'])]
             for card in cards}
    options, answers = [], {}

    def add(kind, action, **fields):
        key = f'action_{len(options)}'
        options.append(dict(id=key, kind=kind, targets=[target], **fields))
        answers[key] = dict(decisionId=q['decisionId'], stateRevision=q['stateRevision'],
                            kind='pass' if kind == 'pass' else 'answer', action=action)

    if offered['optional']:
        add('pass', {})
    cards = {c['effectiveId']: c for c in offered['cards']}
    for cid in offered['cardIds']:
        if cid not in cards or cid not in zones:
            raise hybrid50.LocalRequired('unknown_card_zone')
        add('chooseCard', {'selectedCardIds': [cid]}, card=cards[cid]['objectName'],
            cardId=cid, zone=zones[cid])
    if not offered['candidatesComplete']:
        domain = context.get('random_card_choices', {}).get('h', {})
        if not domain.get('complete') or domain.get('original_full_domain') is not False:
            raise hybrid50.LocalRequired('incomplete_card_choice')
        visible = set(domain['visible_card_indices'].values())
        hidden = [i for i in range(1, domain['count'] + 1) if i not in visible]
        if hidden:
            # The policy can pick a card back, never an identity or a hand position.
            add('blindHand', {'randomCardChoice': {'token': domain['token'],
                                                   'index': secrets.choice(hidden)}}, zone='hand')
    return options, answers


def author_input(q):
    kind = q['kind']
    if kind not in KINDS:
        raise hybrid50.LocalRequired('unsupported_kind')
    world = q['worldView']
    if world['self']['objectName'] != q['viewerObjectName'] or world['modeId'] not in ('02p', 'skill_scenario'):
        raise ValueError('unexpected_viewer_or_mode')
    if kind == 9:
        options, answers = card_choices(q, world)
    else:
        if kind == 13 and q['choiceOptions']['question'] not in ('askForCard', 'askForSinglePeach'):
            raise hybrid50.LocalRequired('unsupported_response_question')
        options, answers = standard_choices(q, world)
    if not options:
        raise hybrid50.LocalRequired('empty_options')

    def player_view(player):
        view = {k: player[k] for k in ('objectName', 'seat', 'hp', 'maxHp', 'alive', 'handcardCount',
                                        'phase', 'generalName', 'attackRange')}
        view['role'] = player['role'] if player['roleVisible'] else None
        view['equips'] = [card['objectName'] for card in player['equips']]
        view['judgingArea'] = [card['objectName'] for card in player['judgingArea']]
        view['skills'] = [skill['skillName'] for skill in player['skills'] if not skill['invalid']]
        return view

    observation = {
        'schema': 1, 'mode': world['modeId'], 'kind': KINDS[kind], 'reason': q['choiceOptions']['reason'],
        'turn': world['turnCount'], 'self': player_view(world['self']),
        'players': [player_view(p) for p in world['players']],
        'aliveOrder': world['alivePlayerOrder'],
        'recentEvents': [{k: event[k] for k in ('sequence', 'triggerEvent', 'kind', 'from',
                                                'to', 'targets', 'cardName', 'amount')}
                         for event in world['events'] if not event['privateEvent']
                         and event['kind'] in ('card_use', 'damage', 'recover', 'death')][-32:],
        'hand': [{k: c[k] for k in ('cardId', 'objectName', 'suit', 'number')}
                 for c in world['handCards']],
    }
    if kind == 0:
        observation['self']['equippedKinds'] = [c['kindOfNames'] for c in world['self']['equips']]
    if kind == 9:
        # Card::HandlingMethod at askForCardChosen; other methods remain unspecified.
        destination = {3: 'discard', 10: 'actorHand'}.get(q['handlingMethod'])
        if destination:
            observation['destination'] = destination
    if kind in (1, 13):
        offered = q['choiceOptions']
        context = offered['context']
        observation.update(question=offered['question'] or 'askForUseCard',
                           pattern=q['pattern'], prompt=q['prompt'], method=q['handlingMethod'])
        if 'dying' in context:
            observation['dying'] = context['dying']['who']
        if 'judge' in context:
            judge = context['judge']
            observation['judgment'] = {k: judge[k] for k in ('who', 'reason', 'good')}
            if judge['outcomes_complete']:
                for option in options:
                    key = str(option.get('cardId'))
                    if key in judge['outcome_by_id']:
                        option['judgmentGood'] = judge['outcome_by_id'][key]
        if 'effect' in context:
            observation['effect'] = {k: context['effect'][k] for k in ('from', 'to', 'card_name')}
    return {'observation': observation, 'options': options}, answers


def standard_choices(q, world):
    answers, _ = hybrid50.actions(q, describe_cards=False, author_cards=True)
    moves = q['choiceOptions']['context'].get('chosenCardMoves', {})
    own = {c['cardId']: c for c in world['handCards'] + world['self']['equips']}
    response_faces = {c['effectiveId']: c for c in q['choiceOptions']['cards']} if q['kind'] == 13 else {}
    options = []
    for key, answer in answers.items():
        action = answer['action']
        if q['kind'] == 2 and answer['kind'] == 'pass':
            continue  # The offered "no" already represents declining the invocation.
        option = {'id': key, 'kind': answer['kind']}
        if 'userString' in action:
            option['value'] = action['userString']
        if 'selectedTargetNames' in action:
            option['targets'] = action['selectedTargetNames']
        if 'selectedCardIds' in action:
            option['cardIds'] = action['selectedCardIds']
            if q['kind'] == 13:
                cid, = action['selectedCardIds']
                option.update(kind='respondCard', cardId=cid, card=response_faces[cid]['objectName'])
        if 'cardSpec' in action:
            spec = action['cardSpec']
            option.update(card=spec['name'], skill=spec['skillName'], cardIds=spec['subcardIds'])
            if q['kind'] == 13:
                option['kind'] = 'respondCard'
        if 'useCardId' in action:
            card = own[action['useCardId']]
            option.update(card=card['objectName'], cardId=card['cardId'])
            if q['kind'] == 0:
                option['cardKinds'] = card['kindOfNames']
            if str(card['cardId']) in moves:
                option['move'] = moves[str(card['cardId'])]
        options.append(option)
    return options, answers


def run_policy(policy, request):
    # A fresh process per decision gives authors a stateless interface. Only the
    # interpreter and this seat's strategy are mounted inside the namespace.
    command = ['bwrap', '--unshare-all', '--new-session', '--die-with-parent', '--clearenv',
               '--ro-bind', '/usr', '/usr', '--symlink', 'usr/lib', '/lib',
               '--symlink', 'usr/lib64', '/lib64', '--ro-bind', str(policy), '/strategy.py',
               '--', '/usr/bin/python3', '-IS', '-c', RUN_POLICY]
    with tempfile.TemporaryFile() as output:
        result = subprocess.run(command, input=json.dumps(request).encode(), stdout=output,
                                stderr=subprocess.DEVNULL, timeout=3)
        if result.returncode:
            raise ValueError(f'policy_exit_{result.returncode}')
        output.seek(0)
        return json.loads(output.read(4097))


def decision(client, q, policy, log):
    stamp = {k: q[k] for k in ('decisionId', 'stateRevision')}
    row = dict(stamp, seat=q['viewerObjectName'], kind=q['kind'])
    message = dict(stamp, op='local')
    route = 'native'
    try:
        if policy is None:
            raise hybrid50.LocalRequired('baseline')
        request, answers = author_input(q)
        row.update(request)
        options = request['options']
        if len(options) == 1:
            choice, route = options[0]['id'], 'forced'
        else:
            choice, route = run_policy(policy, request), 'author'
        if choice is None:
            raise hybrid50.LocalRequired('author_delegate')
        if choice not in [opt['id'] for opt in options]:
            raise ValueError('invalid_option_id')
        row['choice'] = choice
        message = {'op': 'submit', 'result': answers[choice]}
    except hybrid50.LocalRequired as err:
        route = 'native'
        row['reason'] = str(err)
    except (ValueError, subprocess.TimeoutExpired) as err:
        # Do not copy untrusted policy output to the audit.
        row.update(route='error', reason=type(err).__name__)
        print(json.dumps(row), file=log, flush=True)
        raise RuntimeError(f"policy failure at {stamp}") from err
    reply = client.call(message)
    row.update(route=route, queued=bool(reply.get('ok') and reply.get('queued')))
    print(json.dumps(row), file=log, flush=True)
    if not row['queued']:
        raise RuntimeError(f"host rejected decision {stamp}: {reply.get('error')}")
    return route


def verify_external(out):
    # Transport acknowledgements alone cannot distinguish a queued card from
    # a card that passed the native use-time validator.
    with (out / 'decisions.jsonl').open() as audit:
        pending = {(r['seat'], r['decisionId'], r['stateRevision'])
                   for r in map(json.loads, audit) if r['route'] in ('author', 'forced')}
    verified = Counter()
    with (out / 'host.log').open(errors='replace') as native:
        for line in native:
            if not line.startswith('[AI_DECISION_TRACE] '):
                continue
            event = json.loads(line.partition(' ')[2])
            key = (event['player'], event['decision_id'], event['revision'])
            if key not in pending:
                continue
            if event['actual_source'] != 'external_agent' or not event['accepted']:
                raise RuntimeError(f'external decision failed native validation: {key}')
            pending.remove(key)
            verified[event['player']] += 1
    if pending:
        raise RuntimeError(f'missing native validation for {len(pending)} external decisions')
    return verified


def run(args):
    seat_count = 1 if args.case else 2
    if len(args.seats) != seat_count:
        raise ValueError(f'expected {seat_count} strategies for this host')
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False, mode=0o700)
    policies, hashes = [], []
    for i, path in enumerate(args.seats):
        if path == 'native':
            policies.append(None)
            hashes.append(None)
        else:
            data = Path(path).read_bytes()
            copy = out / f'seat-{i + 1}.py'
            copy.write_bytes(data)
            policies.append(copy)
            hashes.append(hashlib.sha256(data).hexdigest())
    userdata = out / 'userdata'
    userdata.mkdir()
    env = dict(os.environ, QSAN_ASSET_ROOT=str(args.assets.resolve()),
               QSAN_USER_DATA_ROOT=str(userdata), QSAN_DECISION_TRACE="1")
    command = [str(args.host.resolve()), '--seed', str(args.seed)]
    if args.case:
        case = out / 'case.json'
        case.write_bytes(args.case.read_bytes())
        command += ['--case', str(case), '--external-first', '--report', str(out / 'board.json'),
                    '--timeout', str(args.seconds)]
    else:
        command += ['--mode', '02p', '--external-seats', '2']
    deadline = time.monotonic() + args.seconds
    with ExitStack() as stack:
        error_log = stack.enter_context((out / 'host.log').open('wb'))
        audit = stack.enter_context((out / 'decisions.jsonl').open('w'))
        proc = subprocess.Popen(command, cwd=args.assets.resolve(), stdout=subprocess.PIPE,
                                stderr=error_log, env=env)
        try:
            messages = Queue()
            threading.Thread(target=read_bootstraps, args=(proc.stdout, messages), daemon=True).start()
            clients = []
            for policy in policies:
                try:
                    info = messages.get(timeout=max(0, min(60, deadline - time.monotonic())))
                except Empty:
                    raise RuntimeError('timed out waiting for seat bootstrap') from None
                if info is None:
                    raise RuntimeError('host exited before providing the requested seats')
                client = Client(info)
                stack.callback(client.close)
                if not client.hello.get('ok'):
                    raise RuntimeError('seat authentication failed')
                clients.append((info['objectName'], client, policy))
            counts = {name: Counter() for name, _, _ in clients}
            if len(counts) != seat_count:
                raise RuntimeError('duplicate seat identity')
            last = {}
            winners = {}
            while time.monotonic() < deadline and len(winners) < seat_count:
                busy = False
                for name, client, policy in clients:
                    if name in winners:
                        continue
                    state = client.call({'op': 'poll'})
                    if state.get('lastError'):
                        raise RuntimeError(f"{name}: {state['lastError']}")
                    if state['status'] == 'finished':
                        winners[name] = state['winner']
                    q = state.get('request')
                    if q is None:
                        continue
                    if q['viewerObjectName'] != name:
                        raise RuntimeError(f'{name}: unexpected viewer')
                    signature = (q['stateRevision'], max_seq(q['worldView']), action_sig(q))
                    if q['kind'] == 0 and last.get(name) == signature:
                        raise RuntimeError(f"{name}: repeated external play at {q['decisionId']}")
                    route = decision(client, q, policy, audit)
                    last[name] = signature if route != 'native' else None
                    counts[name][route] += 1
                    busy = True
                if not busy:
                    time.sleep(.005)
            if len(winners) != seat_count or len(set(winners.values())) != 1 or not all(winners.values()):
                raise RuntimeError('game did not finish with a common winner')
            if proc.wait(timeout=10) or not all(counts.values()):
                raise RuntimeError('host failed or a seat received no decisions')
            verified = verify_external(out)
            if args.case:
                board = json.loads((out / 'board.json').read_text())
                if board.get('error') or not board.get('seats'):
                    raise RuntimeError(f"scenario failed: {board.get('error')}")
            summary = dict(schema=1, seed=args.seed, winner=next(iter(winners.values())),
                           seats=[dict(name=name, policy_sha256=sha, routes=counts[name],
                                       verified_external=verified[name])
                                  for (name, _, _), sha in zip(clients, hashes)])
            (out / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
            print(json.dumps(summary))
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.wait()
            proc.stdout.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host', type=Path, required=True)
    parser.add_argument('--assets', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True, help='fresh run directory')
    parser.add_argument('--case', type=Path, help='fixed JSON case for the skill scenario host')
    parser.add_argument('--seats', nargs='+', required=True, metavar='STRATEGY',
                        help='strategy.py or native for each external seat')
    parser.add_argument('--seed', type=int, default=20261125)
    parser.add_argument('--seconds', type=int, default=180)
    run(parser.parse_args())
