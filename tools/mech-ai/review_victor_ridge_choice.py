"""Produce a self-contained blind timeline from the raw matched trials and fitted choices."""
import argparse
import csv
import hashlib
import json
from collections import defaultdict
from pathlib import Path


def order(s):
    return hashlib.sha256(s.encode()).digest()


def render(trials, policy, out):
    with (policy / 'decisions.csv').open(newline='') as f:
        decisions = list(csv.DictReader(f))
    # Cover both radio duties on each test ridge. Choose different contact/readiness
    # combinations by site, using only the start features to select the examples.
    cases = []
    sites = sorted({r['site'] for r in decisions})
    for i, site in enumerate(sites):
        candidates = [r for r in decisions if r['site'] == site]
        for cover in [False, True]:
            cohort = [r for r in candidates if bool(float(r['wing_cover'])) == cover]
            if not cohort:
                cohort = candidates
            already_selected = {c['start'] for c in cases}
            cohort = [r for r in cohort if r['start'] not in already_selected]
            ages = sorted({float(r['track_age']) for r in cohort})
            ready = sorted({float(r['ready_in']) for r in cohort})
            age = ages[-1] if (i + cover) % 2 else ages[0]
            cycle = ready[-1] if (i // 2 + cover) % 2 else ready[0]
            cases.append(min(cohort, key=lambda r: (abs(float(r['track_age']) - age) +
                                                    abs(float(r['ready_in']) - cycle), order(r['start']))))
    selected_starts = {c['start'] for c in cases}
    with (trials / 'decisions.csv').open(newline='') as f:
        rows = {r['trial_id']: r for r in csv.DictReader(f) if r['start_id'] in selected_starts}
    tracks, emissions, clips = defaultdict(list), defaultdict(list), defaultdict(list)
    with (trials / 'ticks.csv').open(newline='') as f:
        for r in csv.DictReader(f):
            key = r['trial_id']
            if key not in rows:
                continue
            tracks[key].append({'t': round(float(r['t']), 4), 'air': not bool(int(r['grounded'])),
                                'seen': bool(int(r['sees_any'])), 'charge': bool(int(r['gauss_charging'])),
                                'detected': bool(int(r['seen'])), 'exposed': bool(int(r['exposed']))})
    incoming = defaultdict(set)
    enemy_hits = defaultdict(set)
    with (trials / 'events.jsonl').open() as f:
        for line in f:
            if 'emission' not in line and 'impact' not in line:
                continue
            r = json.loads(line)
            key = r['trial']
            if key not in rows:
                continue
            if r['k'] == 'impact' and r['dmg'] > 0:
                focal = 2 * int(rows[key]['side'])
                if r['shooter'] == focal and r['victim'] not in (focal, focal + 1):
                    enemy_hits[key].add(float(r['t']))
                if r['victim'] in (focal, focal + 1):
                    who = 'Victor' if r['victim'] == focal else 'Wingmate'
                    incoming[(key, who)].add(float(r['t']))
            if r['k'] == 'emission' and r['rounds']:
                emissions[key].append((float(r['t']), ('Gauss' if r['weapon'] == 'ISGaussRifle' else r['weapon']) + ' → ' + r['target_role']))
            if r['k'] == 'world_impact' and r['clipped']:
                clips[key].append(float(r['t']))
    payload, blind = [], []
    for i, c in enumerate(cases):
        matches = [(tid, r) for tid, r in rows.items() if r['start_id'] == c['start']]
        matches.sort(key=lambda match: order(f"review-25/{match[0]}"))
        if len(matches) != 3:
            raise ValueError('Expected three alternatives per start')
        cue = (f"Report age {float(c['track_age']):.1f} s · reported distance {float(c['range_m']):.0f} m · "
               f"wingmate {'covering' if float(c['wing_cover']) else 'withdrawing'} · "
               f"full weapon group ready in {float(c['ready_in']):.1f} s.")
        options = []
        notes = [f"Decision {i+1}. {cue}"]
        chosen = None
        for code, (tid, r) in zip('ABC', matches):
            frames = tracks[tid]
            if not frames:
                raise ValueError(f'Missing ticks: {tid}')
            end = frames[-1]['t']
            at = defaultdict(list)
            for t, gun in emissions[tid]:
                at[t].append(gun)
            shots = [{'t': t, 'label': ' + '.join(guns)} for t, guns in sorted(at.items())]
            action = 'peek' if r['arm'] == 'ridge' else r['arm']
            if action == c['choice']:
                chosen = code
            options.append({'code': code, 'action': action, 'frames': frames, 'shots': shots, 'clips': clips[tid],
                            'incoming': {who:sorted(incoming[(tid, who)]) for who in ('Victor','Wingmate')},
                            'enemy_hits': sorted(enemy_hits[tid]),
                            'exposed': float(r['exposed_s']), 'own_loss': float(r['dmg_taken']),
                            'wing_loss': float(r['wing_dmg_taken']), 'damage': float(r['dmg_dealt'])})
            notes.append(f"  Run {code}:")
            for field in ('air', 'charge', 'exposed', 'detected', 'seen'):
                spans = []
                since = None
                for frame in frames:
                    if frame[field] and since is None:
                        since = frame['t']
                    if not frame[field] and since is not None:
                        spans.append((since, frame['t']))
                        since = None
                if since is not None:
                    spans.append((since, end))
                notes.append('    '+field+': '+(', '.join(f'{a:.2f}–{b:.2f}' for a,b in spans) or 'none'))
            for who in ('Victor','Wingmate'):
                seconds = sorted({int(t) for t in incoming[(tid, who)]})
                notes.append('    '+who+' took hits during seconds '+(', '.join(str(v) for v in seconds) or 'none'))
            notes.append('    Victor hits on enemy: '+(', '.join(f'{t:.2f} s' for t in sorted(enemy_hits[tid])) or 'none'))
            notes.append('    terrain clips: '+(', '.join(f'{t:.2f} s' for t in clips[tid]) or 'none'))
            notes.append('    releases: '+(', '.join(f"{s['t']:.2f} {s['label']}" for s in shots) or 'none'))
        if chosen is None:
            raise ValueError('Selector did not choose a recorded action')
        payload.append({'label': f"{i+1} · {c['site'].replace('_',' ')}", 'cue': cue, 'arms': options,
                        'chosen': chosen, 'start': c['start'], 'rise_m': float(c['rise_m']), 'step_m': float(c['trade_step_m']),
                        'gain': {a: float(c['predicted_'+a+'_gain']) for a in ('peek','trade')},
                        'duration': max(a['frames'][-1]['t'] for a in options)})
        blind.append('\n'.join(notes))
    if len(payload) != 2 * len(sites):
        raise ValueError('Missing held-out sites')
    template = Path(__file__).with_name('victor_ridge_review.html').read_text()
    out.mkdir(exist_ok=True, parents=True)
    (out / 'Victor ridge review.html').write_text(template.replace('RIDGE_REVIEW_DATA', json.dumps(
        payload, separators=(',', ':')).replace('<', r'\u003c')))
    (out / 'blind-timelines.txt').write_text('Times in seconds. Exposed means the enemy has an open line. Detected means an enemy cockpit saw the Victor. Seen means the Victor personally saw an enemy. Hits on enemy are actual impacts from the Victor.\n\n' + '\n\n'.join(blind)+'\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trials', type=Path)
    parser.add_argument('policy', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    render(args.trials, args.policy, args.out)
