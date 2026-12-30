"""Character preferences over complete, seat-visible native choices."""
from functools import lru_cache
import json
from pathlib import Path
import re


def valid_playbook(book):
    """Validate all values used by the router and keep author typos local."""
    required_scores = ('default_value', 'heal_value', 'urgent_heal_value',
                       'rescue_value', 'decisive_value')
    optional = {'attack_outputs', 'urgent_attack_value', 'reserve'}
    required = {*required_scores, 'guidance', 'card_values', 'color_values', 'healing_outputs'}
    if not isinstance(book, dict) or not required <= book.keys() <= required | optional:
        return False

    def score(value):
        # Integers are exact across material totals and exclude JSON booleans.
        return type(value) is int and value >= 0

    def name(value):
        if not isinstance(value, str) or not value.strip():
            return False
        try:
            value.encode('utf-8')
        except UnicodeEncodeError:
            return False
        return True

    def names(values):
        return isinstance(values, list) and all(name(value) for value in values)

    def scores(values):
        return isinstance(values, dict) and all(name(key) and score(value)
                                                for key, value in values.items())

    if (not name(book['guidance']) or not all(score(book[key]) for key in required_scores)
            or not scores(book['card_values']) or not scores(book['color_values'])
            or not book['color_values'].keys() <= {'red', 'black'}
            or not names(book['healing_outputs']) or not names(book.get('attack_outputs', []))
            or ('attack_outputs' in book and book['attack_outputs'] and 'urgent_attack_value' not in book)
            or ('urgent_attack_value' in book and not score(book['urgent_attack_value']))):
        return False
    if 'reserve' in book:
        reserve = book['reserve']
        if (not isinstance(reserve, dict) or reserve.keys() != {'skill', 'color', 'last_value'}
                or not name(reserve['skill']) or reserve['color'] not in ('red', 'black')
                or not score(reserve['last_value'])):
            return False
    return True


@lru_cache(maxsize=256)
def read_playbook(path):
    try:
        book = json.loads(path.read_text(encoding='utf-8'))
    except (OSError, ValueError, RecursionError):
        return None
    return book if valid_playbook(book) else None


def load(general):
    if not isinstance(general, str) or not re.fullmatch(r'[A-Za-z0-9_]{1,80}', general):
        return None
    return read_playbook(Path(__file__).with_name('playbooks') / (general + '.json'))


def for_request(request):
    view = request.get('worldView', {})
    if view.get('modeId') == '50p':
        return load(view.get('self', {}).get('generalName'))
    return None


def material_values(book, request):
    view = request['worldView']
    values, evidenced, potential = {}, set(), set()
    prior = set(request.get('priorRescueMaterialIds', []))
    by_card, by_color = book['card_values'], book['color_values']
    active = {skill['skillName'] for skill in view['self'].get('skills', []) if not skill.get('invalid')}
    rescue = book.get('reserve', {})
    hand_ids = {card['cardId'] for card in view['handCards']}
    for card in view['handCards'] + view['self'].get('equips', []):
        color = {0: 'black', 1: 'black', 2: 'red', 3: 'red',
                 4: 'black', 5: 'red'}.get(card['suit'])
        values[card['cardId']] = (by_card.get(card['objectName'], book['default_value'])
                                  + by_color.get(color, 0))
        restricted = (card.get('limits', {}).get('1')
                      or (card['cardId'] in hand_ids and card.get('limitsHand', {}).get('1')))
        printed = card.get('ownerRulesKnown') and card['objectName'] == 'peach' and not restricted
        convertible = (rescue.get('skill') in active and color == rescue.get('color')
                       and not (card['objectName'] == 'peach' and restricted))
        if (card.get('ownerStateKnown') and not card.get('usingCard')
                and not card.get('locked')):
            if printed or card['cardId'] in prior:
                evidenced.add(card['cardId'])
            elif convertible:
                potential.add(card['cardId'])
    return values, evidenced, potential


def relation(own, other):
    if other['objectName'] == own['objectName']:
        return 'ally'
    if not other.get('roleVisible'):
        return 'unknown'
    own_side = {'lord': 'court', 'loyalist': 'court', 'rebel': 'rebel'}
    my_side, their_side = own_side.get(own.get('role')), own_side.get(other.get('role'))
    if my_side and their_side:
        return 'ally' if my_side == their_side else 'enemy'
    return 'unknown'


def choose(book, request, outcomes):
    """Return a complete native answer when the visible trade-off is decisive.

    Outcome entries hold the exact result, output name and consumed material IDs.
    A missing local judgment leaves the complete choice for the existing router.
    """
    view = request['worldView']
    own = view['self']
    players = {v['objectName']: v for v in [own] + view['players']}
    values, evidenced, potential = material_values(book, request)
    reserve = evidenced or potential
    kind = request['kind']
    if kind == 13:
        recipient = request['choiceOptions']['context']['dying']['who']
        target = players[recipient]
        rescue_side = relation(own, target)
        immediate = {material[0] for result, _, material, _ in outcomes
                     if result['kind'] != 'pass' and len(material) == 1}
        can_rescue = len(immediate) >= 1 - target['hp'] or target['hp'] == 0
    scored = []
    for result, output, material, _ in outcomes:
        if any(card not in values for card in material):
            return None
        cost = sum(values[card] for card in material)
        if reserve and reserve.issubset(material) and kind != 13:
            cost += book.get('reserve', {}).get('last_value', 0)
        if result['kind'] == 'pass':
            score = 0
        elif kind == 7:
            score = -cost
        elif kind == 13:
            if rescue_side == 'ally' and can_rescue:
                score = book['rescue_value'] - cost
            elif rescue_side == 'enemy':
                score = -cost
            else:
                score = None
        elif output in book['healing_outputs']:
            targets = result['action'].get('selectedTargetNames') or [own['objectName']]
            target = players.get(targets[0]) if len(targets) == 1 else None
            side = relation(own, target) if target else 'unknown'
            if side == 'ally' and target['hp'] < target['maxHp']:
                score = (book['urgent_heal_value'] if target['hp'] <= 1
                         else book['heal_value']) - cost
            elif side == 'enemy':
                score = -cost
            else:
                score = None
        elif output in book.get('attack_outputs', []):
            targets = result['action'].get('selectedTargetNames', [])
            target = players.get(targets[0]) if len(targets) == 1 else None
            if (target and relation(own, target) == 'enemy' and target['hp'] == 1
                    and target['handcardCount'] == 0 and not target.get('equips') and not target.get('hujia')
                    and not any(not s.get('invalid') for s in target.get('skills', []))):
                score = book['urgent_attack_value'] - cost
            else:
                score = None
        else:
            score = None
        scored.append((score, result))
    known = [(score, result) for score, result in scored if score is not None]
    if not known:
        return None
    score, result = max(known, key=lambda entry: entry[0])
    if len(known) == len(scored) or (kind in (0, 1) and score >= book['decisive_value']):
        return result
    return None
