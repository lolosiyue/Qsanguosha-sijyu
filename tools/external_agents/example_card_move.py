"""Value a removable card and its payment separately in public-role scenarios."""


def choose(observation, options):
    hand = {card['cardId']: card for card in observation['hand']}
    targets = {p['objectName']: p for p in observation['players']}
    jinks = sum(card['objectName'] == 'jink' for card in hand.values())

    def keep_value(card_id):
        return 5 if hand[card_id]['objectName'] == 'jink' and jinks == 1 else 1

    def removal_value(target, zone, name):
        if target['role'] == 'lord' and zone == 'judge' and name == 'indulgence':
            return min(4, target['handcardCount'])
        if target['role'] == 'rebel' and zone == 'equip':
            return 2
        return 0

    def value(option):
        if option['kind'] == 'pass':
            return 0
        if observation['kind'] == 'discard' and 'cardIds' in option:
            return -sum(keep_value(i) for i in option['cardIds'] if i in hand)
        names = option.get('targets', [])
        if len(names) != 1 or names[0] not in targets:
            return float('-inf')
        target = targets[names[0]]
        if option['kind'] in ('chooseCard', 'blindHand'):
            return removal_value(target, option['zone'], option.get('card'))
        rule = option.get('move')
        if not rule:
            return float('-inf')
        values = [removal_value(target, zone, name)
                  for flag, zone, field in [('j', 'judge', 'judgingArea'), ('e', 'equip', 'equips')]
                  if flag in rule['targetZones'] for name in target[field]]
        score = max(values, default=0)
        if score and rule['destination'] == 'actorHand':
            score += 1
        if 'discardOneHandPerTarget' in rule:
            payments = rule['discardOneHandPerTarget']
            if not payments:
                return float('-inf')
            score -= min(keep_value(i) for i in payments)
        return score

    if observation['self']['role'] != 'loyalist':
        return None
    best = max(options, key=lambda opt: (value(opt), opt['kind'] == 'pass'))
    return best['id'] if value(best) != float('-inf') else None
