"""Room-owned JEV adapter. Receives seat capabilities only via private stdin.

The Qt room owns the game ID and process lifetime. A lost worker causes the
native endpoint's SmartAI fallback; this process never retries a paid request.
"""
import json
import os
from pathlib import Path
import queue
import re
import socket
import sys
import threading
import time

import hybrid50 as h
import providers as p


def read_persona():
    # Take one immutable snapshot for every seat in this room.
    with Path(__file__).with_name('persona.md').open('rb') as source:
        raw = source.read(p.MAX_PERSONA_BYTES + 1)
    if len(raw) > p.MAX_PERSONA_BYTES:
        raise ValueError('persona_document')
    text = raw.decode('utf-8-sig')
    if not text.strip():
        raise ValueError('persona_document')
    return text


def notice(code):
    if code in ('budget', 'provider', 'persona_document', 'persona_unsupported', 'persona_seat',
                'bootstrap_input', 'bootstrap_protocol',
                'bootstrap_timeout', 'bootstrap_socket', 'bootstrap_rejected'):
        sys.stdout.write('NOTICE ' + code + '\n')
        sys.stdout.flush()


def local(client, request):
    return client.call({'op': 'local', 'decisionId': request['decisionId'],
                        'stateRevision': request['stateRevision']})


def route_diagnostic(request, route, reason):
    """Bounded routing metadata; never include cards, roles, or packet contents."""
    def name(value):
        return value if isinstance(value, str) and re.fullmatch(r'[A-Za-z0-9_#-]{1,80}', value) else 'unknown'
    own = request.get('worldView', {}).get('self', {})
    skills = sorted({name(s.get('skillName')) for s in own.get('skills', [])
                     if isinstance(s, dict) and not s.get('invalid')})
    return {'route': name(route), 'reason': name(reason),
            'conversions_enumerated': bool(request.get('conversionsEnumerated')),
            'staged_actions_complete': bool(request.get('stagedActionsComplete')),
            'has_skill_action_context': bool(request.get('hasSkillActionContext')),
            'skill_action_count': min(len(request.get('skillActions', [])), 65535),
            'conversion_count': min(len(request.get('cardConversions', [])), 65535),
            'candidate_count': min(len(request.get('cardCandidates', [])), 65535),
            'viewer_skills': skills[:64], 'viewer_skills_truncated': len(skills) > 64}


def decide(client, request, adapter, paid_disabled, observe=None):
    """Queue one exact native ticket; return (ack, route, disable_paid, notice)."""
    trace = p._TRACE.get()
    def set_source(source, reason='planned'):
        canonical = 'jev' if source in ('jev', 'jev_staged') else source
        if trace is not None:
            trace['provider'] = canonical
        p._trace_write('route', provider=canonical, reason=reason)
    def local_result(reason):
        set_source('local_native', reason)
        ack = local(client, request)
        p._trace_write('queued' if ack.get('ok') and ack.get('queued') else 'rejected',
                       submitted=True, reason='ack_ok_queued' if ack.get('ok') and ack.get('queued') else reason)
        return ack
    def submit_result(result, source):
        set_source(source)
        ack = client.call({'op': 'submit', 'result': result})
        p._trace_write('queued' if ack.get('ok') and ack.get('queued') else 'rejected',
                       submitted=True, reason='ack_ok_queued' if ack.get('ok') and ack.get('queued') else 'native_rejected')
        return ack
    def report(route, reason):
        if observe is not None:
            # Optional diagnostics cannot change native routing or authority.
            try:
                observe(route_diagnostic(request, route, reason))
            except Exception:
                pass
    if hasattr(adapter, 'persona_text'):
        import persona
        def decline(reason, disable, notification=None):
            report('local_native', reason)
            return local_result(reason), 'local_native', disable, notification
        if adapter.persona_text is None:
            return decline('persona_document', paid_disabled)
        if paid_disabled:
            return decline('paid_disabled', True)
        try:
            result, judged = persona.choose(request, adapter, adapter.persona_text, client=client)
        except h.staged.Invalidated:
            raise
        except persona.Unsupported as error:
            return decline(str(error), False, 'persona_unsupported')
        except p.BudgetExhausted:
            return decline('budget', True, 'budget')
        except (p.DecisionError, OSError) as error:
            reason = str(error) if isinstance(error, p.DecisionError) else 'provider'
            return decline(reason, True, 'provider')
        source = 'jev' if judged else 'local_forced'
        report(source, 'persona_judgment' if judged else 'sole_legal_choice')
        return submit_result(result, source), source, False, None
    if getattr(adapter, 'native_opening_pending', False):
        if request['kind'] == 0:  # Native Activate starts the ordinary Play policy.
            adapter.native_opening_pending = False
        else:
            report('local_native', 'native_opening_preamble')
            return local_result('native_opening_preamble'), 'local_native', paid_disabled, None
    route, reason, answers, data = h.route(request, adapter, paid=not paid_disabled)
    set_source(route)
    report(route, reason)
    if route == 'local_native':
        return local_result(reason), 'local_native', paid_disabled, None
    if route in ('local_forced', 'local_playbook'):
        choice = next(iter(answers))
    else:
        try:
            if route == 'jev_staged':
                result = data.choose(client, adapter)
                # Singleton plan continuations can finish without a paid call;
                # only provider-backed plans count as provider contributions.
                source = 'jev' if trace is not None and trace['provider_call_count'] else 'local_forced'
                return submit_result(result, source), route, paid_disabled, None
            choice = adapter.choose('jev', *data)
        except h.staged.Invalidated:
            raise  # The caller closes this seat; never restamp or submit Local to a stale plan.
        except h.staged.Unsupported as error:
            report('local_native', str(error))
            return local_result(str(error)), 'local_native', paid_disabled, None
        except p.BudgetExhausted:
            report('local_native', 'budget')
            return local_result('budget'), 'local_native', True, 'budget'
        except (OSError, p.DecisionError):
            report('local_native', 'provider')
            return local_result('provider'), 'local_native', True, 'provider'
    # Exact result produced from native legal candidates. No stale re-stamping.
    return submit_result(answers[choice], route), route, paid_disabled, None


def read_bootstrap(fd, incoming):
    """Read private stdin separately from socket polling on Windows and POSIX."""
    pending = bytearray()
    try:
        while True:
            part = os.read(fd, 65536)
            if not part:
                incoming.put((2 if pending else 0, None))
                return
            pending.extend(part)
            while b'\n' in pending:
                line, _, pending = pending.partition(b'\n')
                if len(line) >= 262144:
                    incoming.put((2, None))
                    return
                incoming.put((None, line))
            if len(pending) >= 262144:
                break
    except OSError:
        pass
    incoming.put((2, None))


def main():
    incoming = queue.Queue(maxsize=51)
    threading.Thread(target=read_bootstrap, args=(sys.stdin.fileno(), incoming), daemon=True).start()
    clients = {}
    seats_seen = set()
    pending = {}
    adapter = None
    seat_limit = 50
    paid_disabled = False
    while True:
        exit_code = None
        for _ in range(51):
            try:
                exit_code, line = incoming.get_nowait()
            except queue.Empty:
                break
            if exit_code is not None:
                if exit_code:
                    notice('bootstrap_input')
                break
            try:
                message = json.loads(line)
                if message.get('op') == 'init' and adapter is None:
                    game_id = message['game_id']
                    paid_enabled = message.get('paid_enabled', True)
                    policy = message.get('policy', 'hybrid50')
                    seat_limit = message.get('seat_count', 50)
                    if (not isinstance(game_id, str) or not game_id or type(paid_enabled) is not bool
                            or policy not in ('hybrid50', 'persona')
                            or type(seat_limit) is not int or seat_limit <= 0):
                        raise ValueError('invalid_hybrid_init')
                    paid_disabled = not paid_enabled
                    if not paid_disabled:
                        try:
                            adapter = p.ProviderAdapters(
                                p.BudgetLedger(max_requests=h.POLICY['max_requests']),
                                allowed_providers=('jev',), game_id=game_id,
                                use_strategy_md=policy == 'hybrid50' and message.get('use_strategy_md') is True)
                        except OSError:
                            paid_disabled = True
                            notice('provider')
                    if paid_disabled:
                        adapter = p.ProviderAdapters(allowed_providers=(), game_id=game_id)
                    # General selection, native initial draws and start/turn
                    # prompts run once through native AI before the first Play
                    # ticket. All fifty capabilities remain connected.
                    if policy == 'persona':
                        try:
                            adapter.persona_text = read_persona()
                        except (OSError, ValueError):
                            adapter.persona_text = None
                            notice('persona_document')
                    else:
                        adapter.native_opening_pending = True
                elif message.get('op') == 'seat' and adapter is not None:
                    seat = message['bootstrap']
                    name = seat['objectName']
                    if name in seats_seen or len(seats_seen) >= seat_limit:
                        raise ValueError('duplicate_seat')
                    seats_seen.add(name)
                    try:
                        client = h.g.Client(seat)
                    except socket.timeout:
                        notice('bootstrap_timeout')
                    except OSError:
                        notice('bootstrap_socket')
                    else:
                        if client.hello.get('ok'):
                            adapter.register_seat(name)
                            clients[name] = client
                        else:
                            client.close()
                            notice('bootstrap_rejected')
                else:
                    raise ValueError('invalid_bootstrap_operation')
            except (AssertionError, ValueError, KeyError, TypeError, OSError, p.DecisionError):
                # A malformed private bootstrap is a setup failure. Exiting
                # disconnects every endpoint into native SmartAI.
                notice('bootstrap_protocol')
                return 2
        if exit_code is not None:
            break
        if adapter is None or not clients:
            time.sleep(.01)
            continue
        for name, client in list(clients.items()):
            try:
                state = client.call({'op': 'poll'})
                if state.get('status') == 'finished':
                    return 0
                if state.get('status') in ('smart-ai-fallback', 'cancelled'):
                    # The authority has already moved this seat to native AI.
                    # A late model result must never be sent to that ticket.
                    raise ValueError('native_fallback')
                request = state.get('request')
                old = pending.get(name)
                if not request:
                    if state.get('status') == 'idle':
                        pending.pop(name, None)
                    continue
                if request.get('viewerObjectName') != name:
                    raise ValueError('viewer_mismatch')
                ticket = (request['decisionId'], request['stateRevision'])
                if ticket == old:
                    if state.get('lastError'):
                        raise ValueError('native_rejected')
                    continue
                with p.decision_trace(request) as trace:
                    ack, _, paid_disabled, code = decide(client, request, adapter, paid_disabled)
                if code:
                    notice(code)
                if not (ack.get('ok') and ack.get('queued')):
                    # Native authority rejected this ticket; disconnect atomically
                    # to its SmartAI fallback. Never retry or restamp the result.
                    raise ValueError('native_rejected')
                pending[name] = ticket
            except (OSError, ValueError, KeyError, TypeError, p.DecisionError) as error:
                if isinstance(error, h.staged.Invalidated) and hasattr(adapter, 'persona_text'):
                    # The server owns the new ticket; discard this old plan.
                    pending[name] = ticket
                    continue
                # A lost seat or stale ticket does not disable JEV for the
                # other persona seats. Shared billing/service faults are
                # already handled in decide().
                if not hasattr(adapter, 'persona_text'):
                    paid_disabled = True
                try:
                    client.close()
                except OSError:
                    pass
                clients.pop(name, None)
                pending.pop(name, None)
                notice('persona_seat' if hasattr(adapter, 'persona_text') else 'provider')
        time.sleep(.005)
    for client in clients.values():
        try:
            client.close()
        except OSError:
            pass
    return exit_code


if __name__ == '__main__':
    raise SystemExit(main())
