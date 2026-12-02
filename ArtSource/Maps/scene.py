"""Export reusable CryEngine static geometry, original material assignments and placed instances."""

from collections import Counter, defaultdict
import hashlib
from io import BytesIO
from pathlib import Path, PurePosixPath
import re
import sys
from zipfile import ZipFile

import numpy as np
from PIL import Image

from archive import index

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "Canyon"))
import retail_dressing
import retail_materials
import retail_scenery
import forest_scene


def key_for(name):
    return name.lower().replace("\\", "/")


def asset_name(prefix, source):
    stem = re.sub(r"[^a-zA-Z0-9]+", "_", PurePosixPath(source.split("|")[0]).stem)[:45]
    return f"{prefix}_{stem}_{hashlib.sha256(source.encode()).hexdigest()[:12]}"


class Library(retail_materials.Library):
    def __init__(self, game, level, folder, stack):
        self.files, self.materials, self.images, self.finishes = {}, {}, {}, {}
        self.folder = folder
        self.level_slug = Path(level.filename).parent.name.lower()
        archives = [
            game / "GameData.pak",
            game / "Objects.pak",
            game / "Textures.pak",
            game / "GameModeAssets.pak",
            *sorted(game.glob("*_ig.pak")),
        ]
        if self.level_slug == "forestcolony":
            # Three authored solid brushes use the engine's default material.
            archives.append(game.parent / "Engine" / "Engine.pak")
        for path in archives:
            if not path.is_file():
                continue
            archive = stack.enter_context(ZipFile(path))
            for key, name in index(archive).items():
                if key.endswith((".mtl", ".dds", ".cgf", ".cga")):
                    self.files.setdefault(key, (archive, name))
        for key, name in index(level).items():
            if key.endswith((".cgf", ".cga", ".dds", ".mtl")):
                self.files["%level%/" + key] = level, name

    def raw(self, key):
        archive, name = self.files[key]
        return archive.read(name)

    def export_texture(self, key):
        if not key:
            return None
        if key not in self.images:
            name = asset_name("T", key)
            with Image.open(BytesIO(self.raw(key))) as im:
                # Keep source resolution and alpha, also when another material later needs its mask.
                im.convert("RGBA").save(self.folder / "Textures" / (name + ".png"), compress_level=2)
            self.images[key] = name
        return self.images[key]

    def finish(self, path, mat, default):
        entries = self.material(path)
        entry = (
            (entries[mat] if 0 <= mat < len(entries) else entries[0] if len(entries) == 1 else None)
            if entries
            else None
        )
        shader = (entry or {}).get("shader", "").lower()
        if any(
            w in (path + " " + default).lower()
            for w in ("collision_proxy", "occluder", "nodraw", "objects/visualization")
        ) or shader in ("nodraw", "sky", "decal", "water", "glass", "beam"):
            return None
        label = asset_name("MI", path + "|" + str(mat))
        if label not in self.finishes:
            source = self.texture(entry["maps"].get("Diffuse", "")) if entry else None
            record = dict(
                source_material=path,
                submaterial=mat,
                shader=shader,
                image=self.export_texture(source),
                source_diffuse=source,
                tint=entry["tint"] if entry else [0.48, 0.46, 0.43],
                tile=entry["tile"] if entry else [1, 1],
                alpha_test=entry["alpha_test"] if entry else 0.0,
                opacity=entry["opacity"] if entry else 1.0,
                resolved=bool(entry),
            )
            self.finishes[label] = record
        return label


def vector(text):
    return np.array([float(n) for n in text.split(",")])


def unreal_transform(linear, position, origin):
    permutation = [1, 0, 2]
    a = np.asarray(linear)[permutation][:, permutation]
    scale = np.linalg.norm(a, axis=0)
    if np.min(scale) < 1.0e-7:
        raise ValueError("zero placement scale")
    if np.linalg.det(a) < 0:
        scale[0] *= -1
    rotation = a / scale
    if not np.allclose(rotation.T @ rotation, np.eye(3), atol=0.004):
        raise ValueError("sheared placement")
    # The eigenvector of this symmetric matrix gives the quaternion (x,y,z,w), including 180-degree rotations.
    xx, xy, xz = rotation[0]
    yx, yy, yz = rotation[1]
    zx, zy, zz = rotation[2]
    k = [
        [xx - yy - zz, xy + yx, xz + zx, zy - yz],
        [xy + yx, yy - xx - zz, yz + zy, xz - zx],
        [xz + zx, yz + zy, zz - xx - yy, yx - xy],
        [zy - yz, xz - zx, yx - xy, xx + yy + zz],
    ]
    q = np.linalg.eigh(k)[1][:, -1]
    return np.round(np.r_[((np.asarray(position) - origin) * 100)[permutation], q, scale], 7).tolist()


def placements(mission, data, tree, forest_objects=None):
    rows = []
    for brush in retail_scenery.read_placements(data, tree):
        matrix = brush["matrix"]
        rows.append(
            ("brush", key_for(brush["model"]), key_for(brush["material"]), matrix[:, :3], matrix[:, 3], False)
        )
    for ent in mission.findall("./Objects/Entity"):
        if (
            ent.get("Layer", "").lower() not in ("main", "traininggrounds")
            or ent.get("HiddenInGame") == "1"
            or not ent.get("Pos")
        ):
            continue
        model = next(
            (e.get(key) for e in ent.iter() for key in retail_dressing.MODEL_KEYS if e.get(key)), None
        )
        if model and model.lower().endswith((".cgf", ".cga")):
            rotation = retail_dressing.quaternion_matrix(*vector(ent.get("Rotate", "1,0,0,0")))
            scale = vector(ent.get("Scale", "1,1,1"))
            props = ent.find("Properties")
            pass_shots = (
                forest_objects is not None
                and ent.get("EntityClass") == "MWBreakable"
                and props is not None
                and props.get("bRaycastWeapons") == "0"
            )
            rows.append(
                (
                    "entity",
                    key_for(model),
                    key_for(ent.get("Material", "")),
                    rotation * scale,
                    vector(ent.get("Pos")),
                    pass_shots,
                )
            )
    if forest_objects is not None:
        _, mats = retail_scenery.asset_tables(data)
        rows.extend(forest_scene.vegetation(data, forest_objects[2], mats))
    else:
        for plant in retail_dressing.groundcover_placements(data, tree):
            rows.append(
                ("vegetation", key_for(plant["model"]), "", plant["rotation"], plant["position"], False)
            )
    return rows


def scenery(mission, data, terrain, origin, library, folder):
    models = defaultdict(lambda: defaultdict(list))
    categories = Counter()
    errors = defaultdict(dict)
    forest_objects = (
        forest_scene.records(data, terrain.object_tree) if library.level_slug == "forestcolony" else None
    )
    for category, path, override, linear, at, pass_shots in placements(
        mission, data, terrain.object_tree, forest_objects
    ):
        categories[category] += 1
        try:
            transform = unreal_transform(linear, at, origin)
        except ValueError as exc:
            errors["transforms"][path] = str(exc)
            continue
        models[path, override][pass_shots].append(transform)
    prototypes, mesh_batches, batch = [], [], {}
    batch_index = 0

    def flush():
        nonlocal batch_index
        if not batch:
            return
        groups = {"Scenery": batch}
        if forest_objects is not None:
            # Interchange applies render build settings per file. Keep invisible collision
            # separate so the cook can omit its distance fields and Lumen surface cards.
            groups = {
                "Scenery": {k: v for k, v in batch.items() if not k.endswith("_Physics")},
                "Physics": {k: v for k, v in batch.items() if k.endswith("_Physics")},
            }
        for prefix, pieces in groups.items():
            if pieces:
                name = f"{prefix}_{batch_index:02d}.glb"
                retail_scenery.write_glb(
                    folder / "Geometry" / name, pieces, {s: {} for parts in pieces.values() for s in parts}
                )
                mesh_batches.append(name)
        batch_index += 1
        batch.clear()

    for (path, override), policies in sorted(models.items()):
        if path not in library.files:
            errors["missing_models"][path] = sum(map(len, policies.values()))
            continue
        raw = library.raw(path)
        name = asset_name("SM", path + "|" + override)
        item = dict(model=path, override=override, visual=None, collision=None, pawn_only=False)
        physical_frame = None
        try:
            if True in policies:
                default, parts, physical_frame = forest_scene.breakable_parts(raw)
            else:
                default, parts = retail_materials.read_model(raw)
            material = key_for(
                override
                or (
                    default
                    if "/" in default or "\\" in default
                    else str(PurePosixPath(path).parent / default)
                )
            )
            item["pawn_only"] = "entitiesonly" in material or "entities_only" in material
            drawn = defaultdict(retail_scenery.Soup)
            for mat, (label, pos, nrm, uv, tri) in parts.items():
                if not len(tri):
                    continue
                slot = library.finish(material, mat, label)
                if slot:
                    drawn[slot].add(pos[:, [1, 2, 0]], tri, nrm[:, [1, 2, 0]], uv)
            if drawn:
                batch[name] = {s: soup.part() for s, soup in drawn.items()}
                item["visual"] = name
        except (
            ValueError,
            AssertionError,
            KeyError,
            IndexError,
            AttributeError,
            TypeError,
            StopIteration,
            NotImplementedError,
        ) as exc:
            errors["render_models"][path] = f"{type(exc).__name__}: {exc}"
        try:
            if (
                forest_objects is not None
                and path == "objects/environments/mech_factory/mf_round_tank_a/mf_round_tank_a.cgf"
            ):
                collision = forest_scene.cylinder_collision(raw)
            else:
                collision = retail_scenery.read_model(raw)["collision"]
            if collision is not None and len(collision[1]):
                p, t = collision
                if physical_frame is not None:
                    matrix, offset = physical_frame
                    p = p @ matrix + offset
                shape = name + "_Physics"
                batch[shape] = {"Physics": dict(pos=p[:, [1, 2, 0]], tri=t)}
                item["collision"] = shape
        except (
            ValueError,
            AssertionError,
            KeyError,
            IndexError,
            AttributeError,
            TypeError,
            StopIteration,
            NotImplementedError,
        ) as exc:
            errors["physics_models"][path] = f"{type(exc).__name__}: {exc}"
        if item["visual"] or item["collision"]:
            for pass_shots, instances in policies.items():
                prototypes.append(dict(item, instances=instances, pawn_only=item["pawn_only"] or pass_shots))
        if len(batch) >= 28:
            flush()
    if forest_objects is not None:
        _, mats = retail_scenery.asset_tables(data)
        road_meshes, road_counts = forest_scene.roads(
            data, forest_objects[11], mats, terrain, origin, library
        )
        categories["road"] = sum(road_counts.values())
        for name, parts in road_meshes.items():
            batch[name] = parts
            prototypes.append(
                dict(
                    model="terrain.dat:road",
                    visual=name,
                    collision=None,
                    pawn_only=False,
                    override="",
                    instances=[[0, 0, 0, 0, 0, 0, 1, 1, 1, 1]],
                )
            )
            if len(batch) >= 28:
                flush()
    flush()
    return dict(
        mesh_files=mesh_batches,
        prototypes=prototypes,
        materials=library.finishes,
        source_counts=dict(categories),
        omissions=dict(errors),
    )
