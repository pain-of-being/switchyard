"""Export Forest Colony's visible deferred projectors from October 2017 terrain.dat."""

import struct

import numpy as np

from scene import asset_name, forest_scene, key_for, retail_scenery, unreal_transform


def export(data, tree, origin, library):
    _, material_table = retail_scenery.asset_tables(data)
    finishes, projectors, omitted = {}, [], []
    for pos in forest_scene.records(data, tree)[7]:
        flags = struct.unpack_from("<I", data, pos + 32)[0]
        projection, deferred = struct.unpack_from("<HB", data, pos + 44)
        centre, normal = np.frombuffer(data, "<f4", 6, pos + 48).reshape(2, 3)
        basis = np.frombuffer(data, "<f4", 9, pos + 72).reshape(3, 3).astype(float)
        radius, material, order = struct.unpack_from("<fii", data, pos + 108)
        path = key_for(material_table[material])
        if flags & (1 << 8):
            reason = "hidden"
        elif not deferred:
            reason = "forward planar card" if projection == 0 else "terrain/static receiver"
        else:
            reason = None
        if reason:
            omitted.append(dict(source_offset=pos, material=path, reason=reason))
            continue
        if projection != 0 or radius <= 0:
            raise ValueError(f"Unsupported deferred Forest Colony decal at {pos}")

        basis *= radius
        if not np.allclose(basis[:, 2], normal, atol=1e-5):
            raise ValueError(f"Native decal front disagrees with its stored normal at {pos}")
        # The compiled planar culling volume is +/- one textured half-width/height, +/- half the front axis.
        # The actor's X faces into the surface. DeferredDecal.usf maps local Z to texture U and Y to V.
        box = np.frombuffer(data, "<f4", 6, pos + 4).reshape(2, 3)
        half = np.abs(basis) @ [1.0, 1.0, 0.5]
        if not np.allclose([centre - half, centre + half], box, rtol=0, atol=0.0005):
            raise ValueError(f"Native Forest Colony decal bounds disagree at {pos}")
        axes = basis[:, [1, 2, 0]] * [-1.0, -0.5, 1.0]
        transform = unreal_transform(axes, centre, origin)
        label = asset_name("MI_ForestDecal", path)
        if label not in finishes:
            entries = library.material(path)
            if not entries or len(entries) != 1:
                raise ValueError(f"Unresolved Forest Colony decal material {path}")
            entry = entries[0]
            diffuse = library.texture(entry["maps"].get("Diffuse", ""))
            if not diffuse:
                raise ValueError(f"Missing Forest Colony decal diffuse for {path}")
            finishes[label] = dict(
                source=path,
                texture_source=diffuse,
                image=library.export_texture(diffuse),
                tint=entry["tint"],
                opacity=entry["opacity"],
            )
        projectors.append(
            dict(
                source_offset=pos,
                material=label,
                centre_cm=transform[:3],
                rotation=transform[3:7],
                half_size_cm=[round(k * 100, 5) for k in transform[7:]],
                sort_order=order,
            )
        )
    return dict(materials=finishes, projectors=projectors, omitted=omitted)
