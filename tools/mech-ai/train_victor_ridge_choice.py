"""Fit a single covered-start decision from matched Victor ridge trials."""
import argparse
import csv
import json
from collections import Counter, defaultdict
from pathlib import Path

import numpy as np
from sklearn.tree import DecisionTreeRegressor, export_text


ACTIONS = ('hold', 'peek', 'trade')
MIN_GAIN = 2.0
# Explicit pre-commit whitelist. Fixture IDs, enemy truth, future traces and outcomes
# may be recorded for auditing but cannot become model inputs.
FEATURES = ('track_age', 'wing_cover', 'ready_in', 'range_m', 'rise_m', 'trade_step_m',
            'ground_lane_mounts', 'heat', 'fuel')
MEASURES = ('damage', 'own_loss', 'wing_loss', 'exposed_s', 'clipped',
            'alpha', 'end_exposed', 'returned', 'precharge', 'seen_s', 'wing_dealt', 'peeks', 'arrived', 'focal_alive')


def utility(r):
    return (min(r['damage'], 35) - r['own_loss'] - r['wing_loss']
            - 3 * r['exposed_s'] - 2 * r['clipped'] - 6 * r['end_exposed']
            + 5 * (r['alpha'] > 0 and r['damage'] > 0))


def normalize(src):
    def number(name):
        return float(src[name])
    row = {
        'site': src['site'], 'split': src['split'], 'track_age': number('contact_age_s'),
        'wing_cover': float(src['wing_duty'] == 'cover'),
        'ready_in': max(number('gauss_ready_s'), number('ppc_ready_s')),
        'range_m': number('reported_range_m'), 'rise_m': number('est_rise_m'),
        'trade_step_m': number('trade_step_m'), 'ground_lane_mounts': number('ground_lane_mounts'),
        'heat': number('heat_frac'), 'fuel': number('fuel_frac'),
        'damage': number('dmg_dealt'), 'own_loss': number('dmg_taken'), 'wing_loss': number('wing_dmg_taken'),
        'exposed_s': number('exposed_s'), 'seen_s': number('seen_s'), 'clipped': number('clipped_prec_bolts'),
        'alpha': number('alpha_frames'), 'end_exposed': number('end_exposed'),
        'returned': number('covered_return'), 'precharge': number('covered_precharge_s'),
        'wing_dealt': number('wing_dmg_dealt'), 'peeks': number('ridge_launched'),
        'arrived': number('trade_arrived'), 'focal_alive': number('focal_alive'),
    }
    if src['wing_duty'] not in ('cover', 'withdraw'):
        raise ValueError('Unrecognized wingmate duty')
    if abs(utility(row) - number('score')) > 0.04:
        raise ValueError(f"Score does not reproduce from raw measures: {src['trial_id']}")
    return src['start_id'], ('peek' if src['arm'] == 'ridge' else src['arm']), row


def read_trials(path):
    groups = defaultdict(dict)
    with path.open(newline='') as f:
        for source in csv.DictReader(f):
            key, action, row = normalize(source)
            if action not in ACTIONS:
                raise ValueError(f'Unknown action {action}')
            if action in groups[key]:
                raise ValueError(f'Duplicate {key} {action}')
            groups[key][action] = row
    site_splits = defaultdict(set)
    for key, arms in groups.items():
        if set(arms) != set(ACTIONS):
            raise ValueError(f'Incomplete matched set {key}')
        base = arms['hold']
        site_splits[base['site']].add(base['split'])
        for arm in arms.values():
            if base['split'] != arm['split'] or base['site'] != arm['site'] or any(
                    base[c] != arm[c] for c in FEATURES):
                raise ValueError(f'Unmatched pre-commit state: {key}')
            if not all(np.isfinite(arm[c]) for c in (*FEATURES, *MEASURES)):
                raise ValueError(f'Non-finite data: {key}')
    if any(len(splits) != 1 for splits in site_splits.values()):
        raise ValueError('A physical site appears in both splits')
    return dict(groups)


def fit(groups, keys, features=FEATURES):
    x = [[groups[k]['hold'][f] for f in features] for k in keys]
    trees = {}
    for a in ACTIONS[1:]:
        gains = [utility(groups[k][a]) - utility(groups[k]['hold']) for k in keys]
        model = DecisionTreeRegressor(max_depth=3, min_samples_leaf=max(8, len(keys) // 30),
                                      random_state=257)
        model.fit(x, gains)
        trees[a] = model
    return trees


def pack(model, node=0, features=FEATURES):
    t = model.tree_
    if t.children_left[node] == t.children_right[node]:
        return {'gain': float(t.value[node].item()), 'training_rows': int(t.n_node_samples[node])}
    return {'feature': features[t.feature[node]], 'threshold': float(t.threshold[node]),
            'left': pack(model, t.children_left[node], features), 'right': pack(model, t.children_right[node], features)}


def predict(model, obs):
    def gain(node):
        while 'gain' not in node:
            node = node['left'] if np.float32(obs[node['feature']]) <= node['threshold'] else node['right']
        return node['gain']
    gains = {a: gain(model['trees'][a]) for a in ACTIONS[1:]}
    best = max(gains, key=gains.get)
    return (best if gains[best] > model['minimum_gain'] else 'hold'), gains


def describe(groups, keys, choices):
    rows = [groups[k][choices[k]] for k in keys]
    return {'starts': len(rows), 'choices': dict(Counter(choices[k] for k in keys)),
            'mean_score': float(np.mean([utility(r) for r in rows])),
            **{col: float(np.mean([r[col] for r in rows])) for col in MEASURES}}


def run(args):
    groups = read_trials(args.trials)
    train = [k for k in groups if groups[k]['hold']['split'] == 'train']
    test = [k for k in groups if groups[k]['hold']['split'] == 'test']
    if not train or not test or len(train) + len(test) != len(groups):
        raise ValueError('Expected nonempty train and test site splits')
    features = tuple(f for f in FEATURES if f not in {'rise_m', 'trade_step_m', 'ground_lane_mounts'}) if args.cockpit_only else FEATURES
    trees = fit(groups, train, features)
    model = {'features': list(features), 'minimum_gain': MIN_GAIN,
             'trees': {a: pack(t, features=features) for a, t in trees.items()}}
    args.out.mkdir(exist_ok=True, parents=True)
    (args.out / 'policy.json').write_text(json.dumps(model, indent=2) + '\n')
    gains = {k: predict(model, groups[k]['hold']) for k in test}
    for a, tree in trees.items():
        x = [[groups[k]['hold'][f] for f in features] for k in test]
        if not np.allclose(tree.predict(x), [gains[k][1][a] for k in test]):
            raise RuntimeError('Portable policy diverged from fitted model')
    options = {a: {k: a for k in test} for a in ACTIONS}
    best_constant = max(ACTIONS, key=lambda a: sum(utility(groups[k][a]) for k in train))
    options['learned'] = {k: gains[k][0] for k in test}
    options['hindsight'] = {k: max(ACTIONS, key=lambda a: utility(groups[k][a])) for k in test}
    scores = {name: describe(groups, test, choices) for name, choices in options.items()}
    sites = sorted({groups[k]['hold']['site'] for k in test})
    by_site = {}
    for s in sites:
        subset = [k for k in test if groups[k]['hold']['site'] == s]
        by_site[s] = {name: describe(groups, subset, choices) for name, choices in options.items()}
    report = {'train_starts': len(train), 'test_starts': len(test),
              'train_sites': sorted({groups[k]['hold']['site'] for k in train}),
              'test_sites': sites, 'best_training_constant': best_constant, 'results': scores,
              'results_by_site': by_site, 'tree_rules': {a: export_text(t, feature_names=list(features))
                                                         for a, t in trees.items()}}
    # Assess dependence on the stated values without changing the trained policy.
    baseline = options[best_constant]
    chosen = options['learned']
    sensitivity = {}
    for exposure_cost, ally_cost in [(1.5, 1.), (3., .5), (3., 1.), (3., 2.), (6., 1.)]:
        def evaluate(r):
            return utility(r) - (exposure_cost - 3.) * r['exposed_s'] - (ally_cost - 1.) * r['wing_loss']
        deltas = [evaluate(groups[k][chosen[k]]) - evaluate(groups[k][baseline[k]]) for k in test]
        sensitivity[f'exposure_{exposure_cost:g}_wing_{ally_cost:g}'] = float(np.mean(deltas))
    report['gain_over_training_constant_at_alternative_weights'] = sensitivity
    (args.out / 'results.json').write_text(json.dumps(report, indent=2) + '\n')
    with (args.out / 'decisions.csv').open('w', newline='') as f:
        out = csv.writer(f)
        out.writerow(['start', 'site', *features, 'choice', 'predicted_peek_gain',
                      'predicted_trade_gain', *(a + '_score' for a in ACTIONS)])
        for k in test:
            arms = groups[k]
            out.writerow([k, arms['hold']['site'], *(arms['hold'][f] for f in features),
                          gains[k][0], *(gains[k][1][a] for a in ACTIONS[1:]),
                          *(utility(arms[a]) for a in ACTIONS)])
    print(json.dumps({k: v for k, v in report.items() if k not in ('results_by_site', 'tree_rules')}, indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    trainer = commands.add_parser('fit', help='Fit from complete matched trials and evaluate on held-out sites')
    trainer.add_argument('--cockpit-only', action='store_true', help='Exclude surveyed terrain and hypothetical muzzle lanes from the selector inputs')
    trainer.add_argument('trials', type=Path)
    trainer.add_argument('--out', type=Path, required=True)
    chooser = commands.add_parser('choose', help='Choose one maneuver using a saved policy and a pre-commit observation')
    chooser.add_argument('policy', type=Path)
    chooser.add_argument('observation', help='JSON object containing the named policy features')
    args = parser.parse_args()
    if args.command == 'fit':
        run(args)
    else:
        policy = json.loads(args.policy.read_text())
        obs = json.loads(args.observation)
        if not all(f in obs and np.isfinite(obs[f]) for f in policy['features']):
            parser.error('Observation must contain finite values for every named feature')
        action, gains = predict(policy, obs)
        print(json.dumps({'action': action, 'predicted_gains_over_hold': gains}))
