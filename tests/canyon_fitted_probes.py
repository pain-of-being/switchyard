"""Measured proxy-only shots from the shipped replacement-weapon assets, fired through the native probe."""
import json
import math


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def placed(part, seat):
    xyz = seat["rotation_xyzw"][:3]
    v = [2*x for x in cross(xyz, part)]
    w = cross(xyz, v)
    return tuple(o + p + seat["rotation_xyzw"][3]*a + b for o,p,a,b in zip(seat["position_cm"], part, v, w))


def check_fitted_proxies(root, builds, probe):
    report = json.loads((root / "Saved/StockWeapons/StockWeapons.json").read_bytes())
    ids = {build["chassis"]: index for index, build in enumerate(builds)}
    count = 0
    for gun in report["weapons"]:
        item = {1020: "AutoCannon10", 1028: "ISLRM15"}[gun["item"]]
        seats = [(ids["VTR-DS"], seat) for seat in gun["stations"]]
        # A transplanted AC/10 on a Hunchback's stock AC/20 port exercises the stock-chassis path.
        if gun["item"] == 1020:
            data = json.loads((root / "Saved/RosterBatch-1.4.343.0/BHBK4G/BHBK4G.json").read_bytes())
            seats.append((ids["HBK-4G"], dict(mesh="SM_AutoCannon10", mount=2, position_cm=data["ports"]["2"]["position_cm"],
                                               rotation_xyzw=[0., 0., 0., 1.])))
        for build, seat in seats:
            mount = seat["mount"]
            model = gun["meshes"][seat["mesh"]]
            reference = model["collision"]["probe"]
            def at(distance):
                return placed([v + distance*d for v,d in zip(reference["start_cm"], reference["direction"])], seat)
            # The reference crosses physical collision here while the visible LOD is elsewhere.
            origin = at(reference["proxy_cm"] - 1.)
            end = at(reference["proxy_cm"] + 1.)
            probe.edit(f"H {build}")
            probe.edit(f"F {build} {mount} {item}")
            hit = probe.ray(build, 0., origin, end)
            if not isinstance(hit, tuple) or hit[1] != 0 or abs(hit[2] - .5) > .002:
                raise AssertionError(f"{seat['mesh']} fitted proxy ray returned {hit}")
            sockets = model["fitting"]["sockets"]
            for i, key in enumerate(sorted(k for k in sockets if k.startswith("Tube_"))):
                mouth = probe.point(f"M {build} 0 {mount} {i}")
                if not isinstance(mouth, tuple) or math.dist(mouth, placed(sockets[key], seat)) > .002:
                    raise AssertionError(f"{seat['mesh']} {key}: measured {sockets[key]}, got {mouth}")
            probe.edit(f"F {build} {mount} NONE")
            removed = probe.ray(build, 0., origin, end)
            if isinstance(removed, tuple) and removed[1] == 0 and abs(removed[2] - .5) < .002:
                raise AssertionError(f"{seat['mesh']} still intercepted its measured ray after removal")
            count += 1
    return count
