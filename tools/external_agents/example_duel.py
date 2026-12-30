"""A small deterministic 02p example for author_pilot; None delegates one ask."""


def aligned_with_me(observation, player):
    me = observation['self']
    if player['objectName'] == me['objectName']:
        return True
    sides = {'lord': 'lord', 'loyalist': 'lord', 'rebel': 'rebel'}
    if me['role'] in sides and player['role'] in sides:
        return sides[me['role']] == sides[player['role']]
    if observation.get('mode') == '02p' and len(observation['players']) == 1:
        return False
    return None


def payment_cost(hand, ids):
    # Equipment can also be offered. Keep an installed card over a spare hand card.
    values = {'peach': 6, 'jink': 2, 'analeptic': 2}
    paid = [hand.get(cid) for cid in ids]
    cost = sum(values.get(name, 2 if name is None else 1) for name in paid)
    if 'jink' in paid and paid.count('jink') == list(hand.values()).count('jink'):
        cost += 3
    return cost


def choose_discard(observation, options, hand):
    payments = [o for o in options if o['kind'] == 'answer']
    decline = next((o for o in options if o['kind'] == 'pass'), None)
    if not payments or (decline and observation['reason'] != 'yj_stabs_slash'):
        return None
    best = min(payments, key=lambda o: (payment_cost(hand, o['cardIds']), sorted(o['cardIds'])))
    # After Jink offsets a Stab Slash, paying prevents the hit. At one HP prioritise survival.
    if decline and observation['self']['hp'] > 1 and payment_cost(hand, best['cardIds']) >= 4:
        return decline['id']
    return best['id']


def choose_removal(observation, options, hand):
    people = {p['objectName']: p for p in [observation['self'], *observation['players']]}
    best, best_score = None, 0
    decline = next((o['id'] for o in options if o['kind'] == 'pass'), None)
    for option in options:
        if option['kind'] == 'pass':
            continue
        targets = option.get('targets', [])
        if len(targets) != 1:
            decline = None
            continue
        target = people[targets[0]]
        ally = aligned_with_me(observation, target)
        if ally is None:
            decline = None
            continue
        rule = option.get('move', {})
        dest = rule.get('destination', observation.get('destination'))
        if dest not in ('discard', 'actorHand'):
            decline = None
            continue
        if rule:
            zones = rule['targetZones']
            faces = [('judge', name) for name in target['judgingArea'] if 'j' in zones]
            faces += [('equip', name) for name in target['equips'] if 'e' in zones]
            if 'h' in zones and target['handcardCount']:
                faces.append(('hand', None))
        else:
            faces = [(option.get('zone'), option.get('card'))]
        scores = []
        for zone, name in faces:
            if ally and zone == 'judge' and name in ('indulgence', 'supply_shortage'):
                scores.append(4)
            elif not ally and zone == 'equip':
                scores.append(3)
            elif not ally and zone == 'hand':
                scores.append(3 if name in ('peach', 'jink') else 2 if name else 1)
        if not scores:
            continue
        score = max(scores) + int(dest == 'actorHand')
        if 'discardOneHandPerTarget' in rule:
            payments = rule['discardOneHandPerTarget']
            if not payments:
                continue
            score -= min(payment_cost(hand, [cid]) for cid in payments)
        if score > best_score:
            best, best_score = option['id'], score
    return best if best is not None else decline


def choose_response(observation, options, hand):
    cards = [o for o in options if o['kind'] != 'pass']
    decline = next((o['id'] for o in options if o['kind'] == 'pass'), None)
    me = observation['self']
    people = {p['objectName']: p for p in [me, *observation['players']]}
    if 'dying' in observation:
        ally = aligned_with_me(observation, people[observation['dying']])
        if ally is None:
            return None
        if not ally:
            return decline
    elif 'judgment' in observation:
        judge = observation['judgment']
        ally = aligned_with_me(observation, people[judge['who']])
        if ally is None or any('judgmentGood' not in o for o in cards):
            return None
        if judge['good'] == ally:
            return decline
        cards = [o for o in cards if o['judgmentGood'] == ally]
    elif observation['pattern'] != 'jink':
        return None
    # Preserve healing and defence when several legal payments do the same job.
    def cost(option):
        ids = option.get('cardIds', [])
        if 'cardId' in option:
            ids = [option['cardId']]
        return (payment_cost(hand, ids), tuple(sorted(ids)))
    return min(cards, key=cost)['id'] if cards else decline


def choose(observation, options):
    me = observation['self']
    hand = {c['cardId']: c['objectName'] for c in observation['hand']}
    if observation['kind'] == 'invoke':
        return next(o['id'] for o in options if o['value'] == 'yes')
    if observation['kind'] in ('response', 'responseUse'):
        return choose_response(observation, options, hand)
    if observation['kind'] == 'discard':
        return choose_discard(observation, options, hand)
    if observation['kind'] == 'cardChosen':
        return choose_removal(observation, options, hand)
    if observation['kind'] != 'play':
        return None
    for card in ('peach', 'ex_nihilo'):
        if card == 'peach' and me['hp'] == me['maxHp']:
            continue
        for o in options:
            if o.get('card') == card and o.get('targets', []) in ([], [me['objectName']]):
                return o['id']
    slots = {'Weapon', 'Armor', 'Treasure', 'DefensiveHorse', 'OffensiveHorse'}
    occupied = {kind for kinds in me.get('equippedKinds', []) for kind in kinds}
    enemies = {p['objectName'] for p in observation['players'] if aligned_with_me(observation, p) is False}
    for o in options:
        kinds = o.get('cardKinds', [])
        if (o.get('cardId') in hand and o.get('targets', []) in ([], [me['objectName']])
                and 'equippedKinds' in me and slots.intersection(kinds) - occupied):
            return o['id']
    for o in options:
        if 'Slash' not in o.get('cardKinds', []) and o.get('card') not in ('slash', 'fire_slash', 'thunder_slash', 'duel'):
            continue
        targets = o.get('targets', [])
        if targets and enemies.issuperset(targets):
            return o['id']
    return choose_removal(observation, options, hand)
