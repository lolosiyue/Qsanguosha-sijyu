"""A loyalist's example for the public-role dismantlement scenarios."""


def choose(observation, options):
    players = {p['objectName']: p for p in observation['players']}
    order = observation['aliveOrder']
    me = observation['self']
    if me['role'] != 'loyalist':
        return None
    next_seat = order[(order.index(me['objectName']) + 1) % len(order)]

    def priority(target, card):
        if target['role'] == 'lord' and card == 'indulgence':
            # An imminent play phase can spend the lord's saved hand plus drawn cards.
            return target['handcardCount'] + (2 if target['objectName'] == next_seat else 0)
        if target['role'] == 'rebel' and card == 'crossbow':
            return 1 + target['handcardCount']
        return 0

    best_id, best_score = None, 0
    for option in options:
        targets = option.get('targets', [])
        if len(targets) != 1 or targets[0] not in players:
            continue
        target = players[targets[0]]
        if option['kind'] == 'useCard' and option['card'] == 'dismantlement':
            cards = target['equips'] + target['judgingArea']
        elif observation['reason'] == 'dismantlement' and option['kind'] == 'chooseCard':
            cards = [option['card']] if option['zone'] in ('equip', 'judge') else []
        else:
            continue
        score = max((priority(target, card) for card in cards), default=0)
        if score > best_score:
            best_score, best_id = score, option['id']
    return best_id
