"""Compare the three example play styles on the same synthetic Snatch target choice."""
import argparse
import json
import os
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools' / 'external_agents'))
import providers as p


OPTIONS = {
    'target_a': 'Target enemy A, who has one unknown hand card and no cards in other zones.',
    'target_b': 'Target enemy B, who has a Crossbow equipped.',
    'target_c': 'Target ally C, who has Indulgence in the judgment area.',
}
STATE = {
    'synthetic': True, 'seat_visible': True,
    'rules': 'Snatch takes one card from a legal target. For an unknown hand card the '
             'identity remains unknown until taken. A judgment or equipment card can be '
             'chosen later. Crossbow permits repeated Slash. Indulgence can skip Play.',
    'observation': {
        'self': {'objectName': 'actor', 'hp': 3, 'own_hand_after_snatch': ['slash', 'jink']},
        'prompt': 'Choose the target of your Snatch. All three targets are legal. You '
                  'can still Slash A afterward. No known lethal attack is available.',
        'enemies': {'A': {'hp': 2, 'hand_count': 1},
                    'B': {'hp': 4, 'hand_count': 4, 'can_slash_actor': True}},
        'ally': {'C': {'hand_count': 4, 'can_use_play_phase_if_indulgence_removed': True}},
        'next_to_act': ['B', 'C', 'A'],
    },
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--live', action='store_true', help='Ask JEV six times using the configured paid ledger.')
    args = parser.parse_args()
    if args.live and not os.environ.get(p.POLICY['jev']['secret']):
        raise p.DecisionError('secret_missing')
    folder = ROOT / 'docs' / 'jev-souls'
    os.environ['QSAN_JEV_STRATEGY_MD'] = str(folder)
    profiles = tuple((folder / f'{n}.md').read_text(encoding='utf-8') for n in (1, 2, 3))
    mismatches = 0
    for slot, expected in enumerate(OPTIONS):
        adapter = p.ProviderAdapters(allowed_providers=('jev',), game_id='style-comparison-snatch',
                                     use_strategy_md=True)
        # Register the same actor in a different slot on each run so even the
        # visible actor name stays identical across all three profiles.
        for i in range(slot):
            adapter.register_seat(f'other_{i}')
        adapter.register_seat('actor')
        for order, options in [('forward', OPTIONS), ('reverse', dict(reversed(OPTIONS.items())))]:
            body = adapter.prepare_payload('jev', STATE, options)
            wire = json.loads(body)
            assert wire['state']['strategy_markdown'] == profiles[slot]
            assert wire['state']['observation'] == STATE['observation']
            assert list(wire['questions']['decision']['criteria'].items()) == list(options.items())
            row = {'profile': slot + 1, 'order': order, 'expected': expected, 'bytes': len(body)}
            if args.live:
                row['actual'] = adapter.choose('jev', STATE, options)
                mismatches += row['actual'] != expected
            print(json.dumps(row), flush=True)
    if not args.live:
        print('Verified six request payloads offline. No model choices were sampled.')
    return int(mismatches > 0)


if __name__ == '__main__':
    try:
        sys.exit(main())
    except p.DecisionError as error:
        sys.exit(str(error))
