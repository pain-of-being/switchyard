"""Integration check for the native optional recorder; run from repo root with the path to a built arena."""
import csv
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile


def verify(path, csvrow):
    damage = {}
    emissions = {}
    deaths = set()
    spawned, finished = {}, {}
    counts = {}
    last_time = 0.
    with path.open() as file:
        for i, line in enumerate(file, 1):
            row = json.loads(line)
            kind, t = row['type'], row['t']
            assert t >= last_time, (i,kind,t,last_time)
            last_time = t
            counts[kind] = counts.get(kind,0) + 1
            if kind == 'fire':
                emissions[row['seat'], row['mount'], row['t']] = row
            if kind in ('hit', 'world_impact'):
                origin = emissions[row['seat'], row['mount'], row['released_at']]
                assert origin['weapon'] == row['weapon']
                assert origin['airborne'] == row['airborne_at_release']
                assert row['released_at'] <= row['t']
            if kind == 'match':
                assert i == 1 and row['schema'] == 1 and row['elite']
                assert row['seed'] == csvrow['seed'] and row['fixture_hash'] == csvrow['fixture_hash']
                assert {a['role'] for a in row['assets']} >= {'arena','geometry','map','actor_b'}
            elif kind == 'spawn':
                spawned[row['seat']] = row
            elif kind == 'decision':
                s = row['seat']
                assert s not in deaths
                assert set(row['clear_guns']) <= set(row['ready_guns'])
                assert not row['clear_guns'] or row['direct']
                # A new visual cue can precede the delayed track's very first range sample.
                assert (row['range_m'] is None) == (row['track_age_s'] is None)
                assert all(math.isfinite(x) for x in [*row['pos'], row['floor_m']])
                if spawned[s]['pilot'] == 'neural':
                    assert row['reason'] is None and len(row['observation']) == 99
                else:
                    assert isinstance(row['reason'], str) and 'observation' not in row
                f = row['fire_control']
                if f['gate'] == 'checked_mounts':
                    assert 0 <= f['arm_error_deg'] <= 180 and 0 < f['aim_tolerance_deg']
                    assert f['post_heat_budget_groups'] == (row['motor']['trigger'] | row['motor']['tapped'])
                else:
                    assert 'arm_error_deg' not in f
            elif kind == 'hit':
                assert row['damage'] > 0 and row['friendly'] == (spawned[row['seat']]['team'] == spawned[row['victim']]['team'])
                key = row['seat'],row['friendly']
                damage[key] = damage.get(key,0.) + row['damage']
            elif kind == 'death':
                assert row['seat'] not in deaths
                deaths.add(row['seat'])
            elif kind == 'seat_result':
                s = row['seat']
                finished[s] = row
                assert row['alive'] == (s not in deaths)
                for friendly,key in [(True,'friendly_damage'),(False,'damage')]:
                    assert math.isclose(damage.get((s,friendly),0.),row[key],rel_tol=1.e-7,abs_tol=1.e-7)
            elif kind == 'result':
                assert row['winner'] == {'win':'A','loss':'B','draw':'draw'}[csvrow['result']]
                assert row['timeout'] == bool(int(csvrow['timeout']))
                assert math.isclose(t,float(csvrow['seconds']),abs_tol=0.001)
    assert kind == 'result' and set(finished) == set(spawned) == set(range(2 * int(csvrow['size'])))
    assert counts['hit'] and counts['fire'] and counts['decision']



def verify_airborne_terrain_contacts(arena, tmp):
    # Use both mirrors of a Canyon fixture with close physical terrain strikes.
    traces = tmp / 'ridge'
    totals = tmp / 'ridge-precision.csv'
    subprocess.run([
        str(arena), 'Content/CanyonAI/canyon_tactical_map.bin', 'Content/CanyonAI/canyon_geometry.bin',
        '8', '1', '202497613', '1',
        'v2:@tools/mech-ai/doctrines/canyon-steady-fire-ridge.txt',
        'v2:@tools/mech-ai/doctrines/canyon-steady-fire.txt',
        '--seconds=600', f'--record-dir={traces}', f'--precision-csv={totals}',
    ], check=True, stdout=subprocess.DEVNULL)
    with totals.open() as file:
        measured = {(int(row['slot_of_a']), int(row['side'])): int(row['actual_air_clip_bolts'])
                    for row in csv.DictReader(file)}
    found = 0
    for path in sorted(traces.glob('*.jsonl')):
        alive, jumping = set(), set()
        positions, releases = {}, {}
        contacts = [0, 0]
        for line in path.read_text().splitlines():
            row = json.loads(line)
            kind, now = row['type'], row['t']
            if kind == 'match':
                size, slot = row['size'], row['a_slot']
                continue
            seat = row.get('seat')
            if kind == 'spawn':
                alive.add(seat)
            elif kind == 'death':
                alive.remove(seat)
            elif kind == 'takeoff':
                jumping.add(seat)
            elif kind == 'land':
                jumping.discard(seat)
            elif kind == 'decision':
                positions[seat] = (now, row['pos'])
            elif kind == 'fire' and row['rounds'] and row['airborne'] and seat in jumping:
                target = row['target']
                if target not in alive or target not in positions or seat not in positions:
                    continue
                if not any(name in row['weapon'].lower() for name in ('ppc', 'gauss')):
                    continue
                if now - min(positions[seat][0], positions[target][0]) < .6:
                    releases[seat, row['mount'], now] = math.dist(positions[seat][1], positions[target][1])
            elif kind == 'world_impact':
                distance = releases.get((seat, row['mount'], row['released_at']))
                # A generous 70 m margin covers motion since the last half-second sample,
                # local mount and target hitbox offsets, and the observer's 4 m threshold.
                if distance is not None and row['travel_m'] + 70 < distance:
                    contacts[int(seat // size != slot)] += 1
        for side, count in enumerate(contacts):
            assert measured[slot, side] >= count, (path, side, count, measured[slot, side])
        found += sum(contacts)
    assert found > 0, 'Canyon fixture must exercise an actual airborne precision terrain strike'


def main():
    arena = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        base = [str(arena), 'Content/CanyonAI/canyon_tactical_map.bin', 'Content/CanyonAI/canyon_geometry.bin',
                '8', '2', '3709123', '2', 'v2', 'netm=Content/CanyonAI/pilot.bin',
                '--seconds=100', '--fixture-start=1', '--behavior']
        traces = tmp/'traces'
        seat_path = tmp/'seats.csv'
        on, off = tmp/'on.csv', tmp/'off.csv'
        subprocess.run([*base, f'--record-dir={traces}', '--record-count=1', f'--csv={on}', f'--seat-csv={seat_path}', f'--precision-csv={tmp / "precision.csv"}'], check=True, stdout=subprocess.DEVNULL)
        subprocess.run([*base,f'--csv={off}'],check=True,stdout=subprocess.DEVNULL)
        assert on.read_bytes() == off.read_bytes()
        with seat_path.open() as stream:
            seats = list(csv.DictReader(stream))
        assert len(seats) == 4 * 16
        with (tmp/'precision.csv').open() as stream:
            precision = list(csv.DictReader(stream))
        assert len(precision) == 8
        assert all(0 <= float(r['air_prec_dmg']) <= float(r['total_dmg']) + .01 for r in precision)
        assert all(int(r['actual_air_clip_bolts']) <= int(r['air_ppc_bolts']) + int(r['air_gauss_bolts']) for r in precision)
        with on.open() as stream:
            for game in csv.DictReader(stream):
                match = [r for r in seats if (r['seed'], r['a_slot']) == (game['seed'], game['a_slot'])]
                assert len({r['seat'] for r in match}) == 16
                for controller in ['A', 'B']:
                    team = [r for r in match if r['controller'] == controller]
                    classes = sorted(r['class'] for r in team)
                    assert classes == sorted(['light', 'medium', 'heavy', 'assault'] * 2)
                    assert all(r['fixture_hash'] == game['fixture_hash'] for r in team)
                    expected = game['result'] if controller == 'A' else {'win':'loss','loss':'win','draw':'draw'}[game['result']]
                    assert all(r['team_result'] == expected for r in team)
                    total = sum(float(r['damage']) for r in team)
                    assert math.isclose(total, float(game[controller.lower() + '_damage']), rel_tol=1.e-5)
        assert sorted(p.name for p in traces.iterdir()) == ['8v8-f1-a0.jsonl', '8v8-f1-a1.jsonl']
        with on.open() as file:
            for r in csv.DictReader(file):
                if int(r['fixture']) != 1: continue
                path = traces/f"8v8-f1-a{r['a_slot']}.jsonl"
                verify(path,r)
        subprocess.run([sys.executable,'tools/mech-ai/replay_canyon_match.py',str(arena),str(traces/'8v8-f1-a1.jsonl')],check=True)
        failed = subprocess.run([*base,f'--record-dir={traces}'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
        assert failed.returncode != 0
        verify_airborne_terrain_contacts(arena, tmp)
        print("PASS: identical CSV with/without recording; verified both mirrors, real hits, actor inputs, motor provenance and exact replay.")


if __name__ == "__main__":
    main()
