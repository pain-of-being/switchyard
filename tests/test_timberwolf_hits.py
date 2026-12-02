"""Check native Timber Wolf body shots against independently measured donor results.

Run with one or more client Game folders (2017 and retail are both supported):
    python3 tests/test_timberwolf_hits.py <Game> [<other-Game>]

The first two rays reproduce opposite head/centre-torso misclassifications from
using the visible body mesh; the limb rays reproduce shots through the left calf and
foot that pass through when the attached armor collision is left out. Coordinates are chassis centimetres, +X forward.
The golden hits were measured directly from each archive's compiled CHR proxy
vertices and per-face material IDs, independently of this exporter.
"""
import argparse
import importlib.util
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('timberwolf_hits', ROOT / 'ArtSource/Chassis/TimberWolf/hitboxes.py')
exporter = importlib.util.module_from_spec(spec)
spec.loader.exec_module(exporter)
import sys
sys.path.insert(0, str(ROOT / 'ArtSource/Chassis/TimberWolf'))
from convert import joint_for

# Y, Z, region, front-facing intersection X. All rays run from X=3000 to -3000.
CASES = (
    (-5., 1255., 0, 365.9417070755006),   # Visible mesh incorrectly reports head.
    (18., 1163.2, 1, 457.23113547045034), # Visible mesh incorrectly reports CT.
    (0., 1190., 1, 443.05975734541227),   # Interior of the real head proxy.
    (0., 1100., 0, 451.06786918863594),   # Interior of the real torso proxy.
)
# Front shots through the left calf and foot. The body proxies alone miss them; the donor
# registers them as left-leg hits on the attached armor collision.
LIMB_CASES = (
    (-212., 633., 4, -179.06283561840587),  # Left calf.
    (-250., 20., 4, 190.86),                # Left foot.
)


def front_hit(data, y, z):
    """Intersect the YZ projection and choose the first face from +X; no backface culling."""
    closest = None
    for part in data['pieces']:
        points, indices = part['vertices'], part['indices']
        for i in range(0, len(indices), 3):
            a, b, c = (points[j] for j in indices[i:i + 3])
            u = [b[k] - a[k] for k in range(3)]
            v = [c[k] - a[k] for k in range(3)]
            det = u[1] * v[2] - u[2] * v[1]
            if abs(det) < 1.e-10:
                continue
            dy, dz = y - a[1], z - a[2]
            beta = (dy * v[2] - dz * v[1]) / det
            gamma = (u[1] * dz - u[2] * dy) / det
            if beta < 0 or gamma < 0 or beta + gamma > 1:
                continue
            x = a[0] + beta * u[0] + gamma * v[0]
            if -3000 <= x <= 3000 and (closest is None or x > closest[0]):
                closest = (x, part['region'], part['rear'])
    return closest


def check(game):
    data = exporter.extract(game, joint_for)
    assert (data['body_proxy_count'], data['body_triangles']) == (13, 1209), data['body_proxy_count']
    assert (data['attached_count'], data['attached_triangles']) == (18, 1480), data['attached_count']
    body = dict(data, pieces=[p for p in data['pieces'] if 'source' not in p])
    for y, z, _, _ in LIMB_CASES:
        assert front_hit(body, y, z) is None, (game, y, z, 'body proxies alone now hit; recheck the limb cases')
    for y, z, region, expected_x in CASES + LIMB_CASES:
        hit = front_hit(data, y, z)
        assert hit is not None, (game, y, z, 'miss')
        x, actual_region, rear = hit
        assert actual_region == region and not rear, (game, y, z, hit)
        assert abs(x - expected_x) < .001, (game, y, z, hit, expected_x)
    # The narrow inverse regression still has a 2.5 mm margin in the donor and
    # visible mesh; this guards against accidentally selecting a triangle edge.
    for y, z, region, _ in CASES[:2]:
        for dy, dz in ((.25, .25), (-.25, -.25), (.25, -.25), (-.25, .25)):
            hit = front_hit(data, y + dy, z + dz)
            assert hit is not None and hit[1:] == (region, False), (game, y, z, hit)
    # The calf shot reproduced 3 cm to either side in the donor.
    y, z, region, _ = LIMB_CASES[0]
    for dy, dz in ((3., 0.), (-3., 0.), (0., 3.), (0., -3.)):
        hit = front_hit(data, y + dy, z + dz)
        assert hit is not None and hit[1:] == (region, False), (game, y, z, hit)
    print(f'{game}: 13 body + 18 attached proxies, 2689 faces, six golden rays and twelve perturbations passed')
    return data


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('game', nargs='+', type=Path)
    args = parser.parse_args()
    first = None
    for game in args.game:
        data = check(game)
        if first is not None:
            assert data == first, 'Compared donor archives have different body collision geometry or labels'
        first = data
